/// @file
/// @brief The effects of a stage (castlemist/render/stage_fx.h, stage_fx_run.h).

#include "stage_fx_run.h"

#include "castlemist/extract/clip_material_anim.h"
#include "castlemist/extract/clip_visibility.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/extract/worn_live.h"
#include "castlemist/native/granny_clips.hpp"
#include "castlemist/native/gw2model_types.hpp"
#include "world_camera.h"
#include "world_props.h"

#include <algorithm>
#include <cmath>

namespace castlemist::render {

namespace {

constexpr double kStep = 1.0 / 60;      // of the simulation
constexpr double kLongestRun = 30.0;    // nothing is caught up over more than this
constexpr double kAway = 0.25;          // after so long it did not go there from where it was

bool has_effects(const ModelPreview& m) { return !m.clouds.empty() || !m.lightning.empty() || !m.streaks.empty(); }

castlemist::granny::PoseXform xform(const std::array<float, 16>& m) {
    castlemist::granny::PoseXform x;
    for (int r = 0; r < 3; ++r) {
        x.pos[r] = m[size_t(12 + r)];
        for (int c = 0; c < 3; ++c) x.lin[r * 3 + c] = m[size_t(c * 4 + r)];
    }
    return x;
}

bool finite(const std::array<float, 16>& m) {
    return std::all_of(m.begin(), m.end(), [](float v) { return std::isfinite(v); });
}

std::array<float, 16> place_at(const StageFxDraw& d, double age) {
    std::array<float, 16> at = d.at ? d.at(age) : std::array<float, 16>{};
    if (d.at && finite(at)) return at;
    at = {};
    for (int k = 0; k < 4; ++k) at[size_t(k * 5)] = 1.f;
    return at;
}

}  // namespace

struct StageEffect::Impl {
    std::shared_ptr<const ModelPreview> model;
    struct Clip {
        const castlemist::granny::Anim* anim = nullptr;
        std::unordered_map<std::string, int> tracks;
        castlemist::extract::ClipVisTracks shown;
        std::vector<std::pair<int, const ModelMatConstAnimCPU*>> weak;   // by material: what moves its SpriteLaw::weak
    };
    std::vector<Clip> clips;                         // in the order they play
    std::vector<double> lengths;
    std::vector<castlemist::granny::PoseBone> rig;
    std::vector<uint64_t> tokens;                    // by joint
    fxsim::SimInput input;
    std::vector<int> bones;                          // by emitter
    std::vector<bool> off;                           // the same: it does not work here
    std::vector<FxMaterial> materials;
    std::vector<castlemist::granny::PoseXform> rest;
    int obstacle = -1;                               // the joint a far point is put on
};

double stage_clip_end(const std::vector<double>& lengths, bool loop, double stop) {
    constexpr double kNever = 1e30;
    // The round that runs at `from` goes on to its end; right at the end of one it does not start another.
    const auto round_end = [](double from, double length) { return length > 0 ? std::max(1.0, std::ceil(from / length - 1e-6)) * length : from; };
    if (lengths.empty()) return stop >= 0 ? stop : kNever;
    if (loop && stop < 0) return kNever;
    if (lengths.size() == 1) return loop ? round_end(stop, lengths[0]) : stop >= 0 ? std::min(stop, lengths[0]) : lengths[0];
    const double start = lengths[0], middle = lengths[1];
    if (lengths.size() == 2) {
        if (loop) return stop <= start ? start : start + round_end(stop - start, middle);
        return stop >= 0 ? std::min(stop, start + middle) : start + middle;
    }
    return (loop ? stop : stop >= 0 ? std::min(stop, start + middle) : start + middle) + lengths[2];
}

StageClip stage_clip(const std::vector<double>& lengths, double t, bool loop, double stop) {
    if (lengths.empty()) return {-1, 0.0, stop >= 0 && t >= stop};
    t = std::max(t, 0.0);
    const double end = stage_clip_end(lengths, loop, stop);
    const auto turn = [](double at, double length) { return length > 0 ? std::fmod(at, length) : 0.0; };
    if (lengths.size() == 1) {
        if (t >= end) return {0, loop ? lengths[0] : end, true};
        return {0, loop ? turn(t, lengths[0]) : t, false};
    }
    if (lengths.size() == 2) {
        const double at = std::min(t, end) - lengths[0];
        if (at < 0) return {0, std::min(t, lengths[0]), t >= end};
        if (t >= end) return {1, loop && at > 0 ? lengths[1] : at, true};
        return {1, loop ? turn(at, lengths[1]) : at, false};
    }
    // A start, a middle that may go on, and an end part.
    const double start = lengths[0], middle = lengths[1];
    const double leave = loop ? (stop >= 0 ? stop : 1e30) : std::min(start + middle, stop >= 0 ? stop : 1e30);
    if (t < leave) {
        if (t < start) return {0, t, false};
        return {1, loop ? turn(t - start, middle) : std::min(t - start, middle), false};
    }
    return {2, std::min(t - leave, lengths[2]), t - leave > lengths[2]};
}

StageEffect::StageEffect() = default;
StageEffect::~StageEffect() = default;

std::shared_ptr<const StageEffect> StageEffect::make(std::shared_ptr<const ModelPreview> model, const std::vector<int>& clips, bool under_water) {
    if (!model || !has_effects(*model)) return nullptr;
    auto d = std::make_unique<Impl>();
    d->model = std::move(model);
    const ModelPreview& m = *d->model;
    for (const int c : clips) {
        if (c < 0 || size_t(c) >= m.animClips.size()) continue;
        Impl::Clip k;
        k.anim = &m.animClips[size_t(c)];
        k.tracks = castlemist::granny::trackIndexByName(*k.anim);
        if (size_t(c) < m.animClipVis.size()) k.shown = m.animClipVis[size_t(c)];
        d->lengths.push_back(std::isfinite(k.anim->duration) && k.anim->duration > 0 ? k.anim->duration : 0.0);
        if (size_t(c) < m.animClipConsts.size())
            for (size_t i = 0; i < m.materials.size(); ++i)
                if (const auto& law = m.materials[i].spriteLaw; law.weak_colour || law.weak_solid)
                    if (const auto* moves = castlemist::extract::clip_constant(m.animClipConsts[size_t(c)], m.materials[i].materialId, "diffade"))
                        k.weak.push_back({int(i), moves});
        d->clips.push_back(std::move(k));
    }
    for (const ModelJoint& j : m.joints) {
        d->rig.push_back({j.name.c_str(), j.parent, j.localPos, j.localQuat, j.localScale, j.invWorld});
        d->tokens.push_back(j.name.empty() ? 0 : castlemist::model::tokenizeBoneName(j.name));
        if (d->obstacle < 0 && j.name == "obstacle") d->obstacle = int(d->tokens.size()) - 1;
    }
    castlemist::granny::composePose(d->rig, nullptr, 0.f, d->rest, nullptr);
    d->input = fxsim::make_input(m, !d->clips.empty() ? fxsim::Bones::AllVisible : fxsim::Bones::AtRest);
    d->bones = fxsim::emitter_bones(d->input, m.joints.size(), [&](size_t i) { return m.joints[i].name.c_str(); });
    for (const fxsim::EmitterIn& e : d->input.emitters) d->off.push_back(!fxsim::emits_in(e.e.emitterFlags, under_water));
    d->materials = fx_materials(m);
    std::shared_ptr<StageEffect> out(new StageEffect());
    out->d = std::move(d);
    return out;
}

std::vector<uint32_t> stage_effect_textures(const ModelPreview& model) {
    std::vector<uint32_t> out;
    if (!has_effects(model)) return out;
    for (const FxMaterial& m : fx_materials(model))
        if (m.texture && std::find(out.begin(), out.end(), m.texture) == out.end()) out.push_back(m.texture);
    return out;
}

double stage_effect_tail(const ModelPreview& model) {
    return castlemist::extract::effect_tail(model);
}

StageRun::StageRun(std::shared_ptr<const StageEffect> effect, const std::vector<StageTie>& ties, uint64_t id)
    : effect_(std::move(effect)), luck_(static_cast<uint32_t>(id ^ (id >> 32))) { start(ties); }

void StageRun::start(const std::vector<StageTie>& ties) {
    const StageEffect::Impl& e = *effect_->d;
    sim_.reset();
    if (!e.model->clouds.empty()) sim_.emplace(e.input, 1u, false).set_luck(fxsim::Luck::UntilSeen, luck_);
    bolts_ = fxsim::Lightning(*e.model, 7919, /*from_start=*/true);
    for (const StageTie& t : ties)
        if (t.point >= 0 && t.point < 64) bolts_.tie(t.system, t.node, size_t(t.point));
    streaks_ = fxsim::Streaks(*e.model);
    age_ = -1;
    way_.reset();
    from_.reset();
    passed_ = {0, 0, 0};
}

void StageRun::pass(float part) {
    const fx::Vec3 by{passed_.x * part, passed_.y * part, passed_.z * part};
    if (by.x == 0 && by.y == 0 && by.z == 0) return;
    if (sim_) sim_->drift(by);
    streaks_.drift(by);
}

fxsim::Came StageRun::pose(const StageFxDraw& d, double age, double on, float part) {
    const StageEffect::Impl& e = *effect_->d;
    std::array<float, 16> at = place_at(d, age);
    if (part < 1 && from_)
        for (size_t k = 0; k < at.size(); ++k) at[k] = (*from_)[k] + (at[k] - (*from_)[k]) * part;
    const StageClip c = stage_clip(e.lengths, age * d.speed, d.loop, d.stop >= 0 ? d.stop * d.speed : -1);
    const StageEffect::Impl::Clip* k = c.clip >= 0 ? &e.clips[size_t(c.clip)] : nullptr;
    if (k) castlemist::granny::composePose(e.rig, k->anim, float(c.seconds), world_, &k->tracks);
    else world_ = e.rest;
    if (k)
        for (const auto& [material, moves] : k->weak) {
            float v[4];
            castlemist::extract::sample_clip_track(moves->hasTrack, moves->curve, moves->initial, float(c.seconds), v);
            if (std::isfinite(v[0])) weak_[material] = std::max(v[0], 0.f);
        }
    if (d.points && (d.obstacle >= 0 ? e.obstacle >= 0 || !d.ties.empty() : !d.ties.empty())) {
        const std::vector<std::array<float, 16>> there = d.points(age);
        for (size_t i = 0; i < there.size(); ++i)
            if (finite(there[i])) bolts_.set_tied(i, xform(there[i]));
        if (d.obstacle >= 0 && size_t(d.obstacle) < there.size() && e.obstacle >= 0 && finite(there[size_t(d.obstacle)])) {
            // The joint goes there, and what hangs on it goes along.
            const castlemist::granny::PoseXform old = world_[size_t(e.obstacle)], now = xform(there[size_t(d.obstacle)]);
            std::vector<bool> on(world_.size());
            for (size_t j = 0; j < world_.size() && j < e.rig.size(); ++j) {
                const int up = e.rig[j].parent;
                on[j] = int(j) == e.obstacle || (up >= 0 && size_t(up) < j && on[size_t(up)]);
                if (on[j]) for (int k = 0; k < 3; ++k) world_[j].pos[k] += now.pos[k] - old.pos[k];
            }
            std::copy_n(now.lin, 9, world_[size_t(e.obstacle)].lin);
        }
    }
    const auto hidden = [&](uint64_t bone) {
        return c.over || (k && !castlemist::extract::bone_visible_at(k->shown, bone, float(c.seconds)));
    };
    if (sim_) {
        const auto& emitters = sim_->input().emitters;
        for (size_t i = 0; i < emitters.size(); ++i) {
            if (e.off[i]) sim_->set_hidden(i, true);
            else if (k || c.over) sim_->set_hidden(i, hidden(emitters[i].bone));
            // The emitter's joint through the model's place on the stage.
            const int b = i < e.bones.size() ? e.bones[i] : -1;
            fx::Vec3 pos = emitters[i].origin;
            float lin[9];
            std::copy_n(emitters[i].joint, 9, lin);
            if (b >= 0 && size_t(b) < world_.size()) {
                const auto& w = world_[size_t(b)];
                pos = {w.pos[0], w.pos[1], w.pos[2]};
                std::copy_n(w.lin, 9, lin);
            }
            const float p[3] = {pos.x, pos.y, pos.z};
            float to[3], turned[9];
            for (int r = 0; r < 3; ++r) {
                to[r] = at[size_t(12 + r)];
                for (int j = 0; j < 3; ++j) to[r] += at[size_t(j * 4 + r)] * p[j];
                for (int q = 0; q < 3; ++q) {
                    turned[r * 3 + q] = 0;
                    for (int j = 0; j < 3; ++j) turned[r * 3 + q] += at[size_t(j * 4 + r)] * lin[j * 3 + q];
                }
            }
            sim_->set_joint(i, {to[0], to[1], to[2]}, turned);
        }
    }
    if (!bolts_.empty()) {
        bolts_at_ = at;
        bolts_.set_joints(world_);
        bolts_.set_hidden([&](int j) { return hidden(size_t(j) < e.tokens.size() ? e.tokens[size_t(j)] : 0); });
    }
    if (!streaks_.empty()) {
        streaks_.set_joints(world_, at);
        streaks_.set_hidden(hidden);
    }
    return way_.at(c.clip, c.seconds, on * d.speed);
}

void StageRun::go(const StageFxDraw& d) {
    const double want = std::max(std::isfinite(d.age) ? d.age : 0.0, 0.0);
    if (want < age_) start(d.ties);
    if (want - std::max(age_, 0.0) > kLongestRun) {   // an effect that hangs for hours was not looked at for a while
        start(d.ties);
        age_ = want - kLongestRun;
    }
    if (sim_) sim_->set_wind(wind_);
    if (age_ < 0) {
        age_ = 0;
        pose(d, 0, 0, 1);
        if (sim_) sim_->step(float(kStep) / 4);   // a burst is there from the first picture on
        bolts_.step(float(kStep) / 4);
        streaks_.step(float(kStep) / 4);
    }
    if (!(age_ < want)) {
        pass(1);
        passed_ = {0, 0, 0};
        if (d.between && !from_) from_ = place_at(d, want);
        return;
    }
    // The way of what it hangs on, from the last frame to this one.
    const double start = age_, all = want - start;
    fxsim::Came came = d.came;
    if (d.between && from_ && all > kAway) came = fxsim::Came::Put;
    const bool goes = d.between && from_ && came == fxsim::Came::Moving;
    while (age_ < want) {
        const double dt = std::min(kStep, want - age_);
        age_ += dt;
        const fxsim::Came own = pose(d, age_, dt, goes ? float((age_ - start) / all) : 1.f);
        pass(float(dt / all));
        if (sim_) sim_->step(float(dt), std::max(came, own));
        bolts_.step(float(dt));
        streaks_.step(float(dt));
    }
    passed_ = {0, 0, 0};
    if (d.between) from_ = place_at(d, want);
}

size_t StageRun::live() const { return (sim_ ? sim_->frame().particles.size() : 0) + bolts_.segments() + streaks_.segments(); }

SpriteSet StageRun::sprites(const Vec3& right, const Vec3& up, const Vec3& to_eye, float intensity) const {
    const StageEffect::Impl& e = *effect_->d;
    const auto ink = [&](int i) {
        SpriteInk by = i >= 0 && size_t(i) < e.materials.size() ? e.materials[size_t(i)].ink : SpriteInk();
        if (const auto now = weak_.find(i); now != weak_.end()) by.law.weak = now->second;
        return by;
    };
    const auto ribbon_ink = [&](uint32_t i) { return ink(int(i)); };
    static const std::vector<EffectLightCPU> no_lights;
    SpriteSet out = build_sprites(sim_ ? &*sim_ : nullptr, no_lights, {right.x, right.y, right.z}, {up.x, up.y, up.z}, ink, {}, intensity);
    if (!streaks_.empty()) append_streaks(streaks_, {to_eye.x, to_eye.y, to_eye.z}, ribbon_ink, out);
    if (bolts_.empty()) return out;
    // Bolts are in the model's space.
    const Mat4 world = colmajor_to_rowvec(bolts_at_.data());
    const Vec3 eye = fx_to_model(to_eye, world);
    SpriteSet b;
    append_bolts(bolts_, {eye.x, eye.y, eye.z}, ribbon_ink, b);
    const uint32_t base = uint32_t(out.vtx.size());
    append_sprites(b, world, 1.f, out.vtx);
    for (SpriteSpan s : b.spans) {
        s.start += base;
        out.spans.push_back(s);
    }
    return out;
}

void StageFx::show(const std::vector<StageFxDraw>& runs, const std::vector<StageRing>& rings) {
    rings_ = rings;
    std::map<uint64_t, StageRun> now;
    for (const StageFxDraw& d : runs) {
        if (!d.effect) continue;
        auto old = runs_.extract(d.run);
        if (!old.empty() && &old.mapped().effect() == d.effect.get()) now.insert(std::move(old));
        else now.erase(d.run), now.emplace(d.run, StageRun(d.effect, d.ties, d.run));
        now.at(d.run).set_wind(wind_);
        now.at(d.run).go(d);
    }
    runs_ = std::move(now);
}

size_t StageFx::particles() const {
    size_t n = 0;
    for (const auto& [id, r] : runs_) n += r.live();
    return n;
}

void stage_ring_sprites(const StageRing& r, std::vector<PartVtx>& out) {
    const auto corner = [&](float x, float y, float u, float v) {
        out.push_back({r.at[0] + x, r.at[1] + y, r.at[2], u, v, 0, 0, r.colour[0], r.colour[1], r.colour[2], r.colour[3]});
    };
    if (r.picture) {
        const float c = std::cos(r.turn), s = std::sin(r.turn), high = r.length > 0 ? r.length : r.radius;
        const auto at = [&](float x, float y) {
            corner(x * r.radius * c - y * high * s, x * r.radius * s + y * high * c, (x + 1) / 2, (y + 1) / 2);
        };
        at(-1, -1), at(1, -1), at(1, 1), at(-1, -1), at(1, 1), at(-1, 1);
        return;
    }
    // A line with soft sides, brightest at the radius. Its texture place is the middle of the soft disc, which is white.
    constexpr int kSteps = 128;
    const float half = (r.width > 0 ? r.width : std::max(5.f, r.radius * 0.014f)) / 2;
    for (int i = 0; i < kSteps; ++i) {
        const float a = 6.2831853f * float(i) / kSteps, b = 6.2831853f * float(i + 1) / kSteps;
        for (const float side : {std::max(0.f, r.radius - half), r.radius + half}) {
            const auto at = [&](float angle, float far_out, bool bright) {
                corner(std::cos(angle) * far_out, std::sin(angle) * far_out, 0.5f, 0.5f);
                if (!bright) out.back().a = 0;
            };
            at(a, side, false), at(a, r.radius, true), at(b, r.radius, true);
            at(a, side, false), at(b, r.radius, true), at(b, side, false);
        }
    }
}

int StageFx::draw(const SpritePainter::Target& target, const WorldCamera& camera) {
    if (!any() || !painter_.ready(target.dev)) return 0;
    Vec3 fwd, right, up;
    world_camera_basis(camera, fwd, right, up);
    std::vector<PartVtx> vtx;
    std::vector<FxSpan> spans;
    // The circles lie under all of it. Their pictures mix by their alpha, if no material says it.
    std::vector<FxMaterial> pictures(rings_.size());
    for (size_t i = 0; i < rings_.size(); ++i) {
        FxMaterial& m = pictures[i];
        m.texture = rings_[i].picture;
        m.straight = m.hasRenderState = true;
        m.renderState = rings_[i].blend ? rings_[i].blend : 0x6565ull << 12;   // source alpha, one less source alpha
        const uint32_t start = uint32_t(vtx.size());
        stage_ring_sprites(rings_[i], vtx);
        spans.push_back({&m, start, uint32_t(vtx.size()) - start});
    }
    // Far ones first, by where their first sprite is.
    struct Shown { float depth; SpriteSet set; const StageEffect::Impl* effect; };
    std::vector<Shown> shown;
    for (const auto& [id, r] : runs_) {
        SpriteSet s = r.sprites(right, up, {-fwd.x, -fwd.y, -fwd.z});
        if (s.vtx.empty()) continue;
        float depth = 0;
        for (const PartVtx& v : s.vtx)
            depth += (v.x - camera.pos[0]) * fwd.x + (v.y - camera.pos[1]) * fwd.y + (v.z - camera.pos[2]) * fwd.z;
        shown.push_back({depth / float(s.vtx.size()), std::move(s), r.effect().d.get()});
    }
    std::stable_sort(shown.begin(), shown.end(), [](const Shown& a, const Shown& b) { return a.depth > b.depth; });
    for (const Shown& s : shown) {
        const uint32_t base = uint32_t(vtx.size());
        vtx.insert(vtx.end(), s.set.vtx.begin(), s.set.vtx.end());
        for (const SpriteSpan& sp : s.set.spans)
            spans.push_back({sp.material >= 0 && size_t(sp.material) < s.effect->materials.size() ? &s.effect->materials[size_t(sp.material)] : nullptr,
                             base + sp.start, sp.count, sp.rule});
    }
    return painter_.draw(target, vtx, spans);
}

}  // namespace castlemist::render
