/// @file
/// @brief The props' particles in WorldView (world_fx.h).

#include "world_fx.h"

#include "castlemist/extract/clip_material_anim.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/extract/shader_recipe.h"
#include "castlemist/native/gw2model_types.hpp"
#include "castlemist/native/granny_clips.hpp"
#include "castlemist/render/world_rest.h"
#include "castlemist/world/anim.h"
#include "world_camera.h"
#include "world_materials.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#include <optional>
#include <set>

namespace castlemist::render {

using Clock = std::chrono::steady_clock;

namespace {

constexpr float kRunInStep = 1.0f / 30;
constexpr int kRunInSteps = 120;            // four seconds
constexpr int kMaxRunInSteps = 450;         // a long clip: fifteen
constexpr size_t kMaxMotions = 16;          // clips of one model; past them, the resting effects
constexpr float kFadeFrom = 0.8f;           // of the reach

bool finite16(const Mat4& m) {
    for (float v : m.m)
        if (!std::isfinite(v)) return false;
    return true;
}

/// How much of @p limit is left after @p used, as a fade over its last fifth.
float room(float used, float limit) { return std::clamp((limit - used) / (limit * (1 - kFadeFrom)), 0.0f, 1.0f); }

uint32_t texture_of(const ModelPreview& m, size_t material) {
    if (material >= m.materials.size()) return 0;
    const int t = m.materials[material].diffuseTex;
    return t >= 0 && static_cast<size_t>(t) < m.textures.size() ? m.textures[static_cast<size_t>(t)].fileId : 0;
}

} // namespace

float fx_reach(float radius, const FxLimits& l) {
    return std::isfinite(radius) ? std::clamp(radius * l.reachPerRadius, l.reachMin, l.reachMax) : 0.0f;
}

std::vector<FxPick> pick_effects(const std::vector<FxPlace>& places, const float eye[3], const float planes[6][4],
                                 float farDist, const std::vector<uint32_t>& liveOf, const FxLimits& limits, const FxKinds& kinds) {
    std::vector<FxPick> found;
    for (size_t i = 0; i < places.size(); ++i) {
        const FxPlace& p = places[i];
        if (p.asleep) continue;
        if (!(p.on == FxPlace::On::Prop ? kinds.props : p.on == FxPlace::On::Plant ? kinds.plants : kinds.plants && kinds.loosePlants)) continue;
        const float at[3] = {p.centre[0] + p.drift[0], p.centre[1] + p.drift[1], p.centre[2] + p.drift[2]}, radius = p.radius + p.spread;
        const float d[3] = {at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
        const float dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        const float edge = dist - radius;   // from inside the smoke it is at hand
        const float reach = p.fadeAway > 0 ? std::min(fx_reach(p.radius, limits), p.fadeAway * kinds.plantScale) : fx_reach(p.radius, limits);
        if (!(edge < reach) || !(edge < farDist)) continue;   // and what is not a number
        bool in = true;
        for (int k = 0; k < 6 && in; ++k)
            in = planes[k][0] * at[0] + planes[k][1] * at[1] + planes[k][2] * at[2] + planes[k][3] > -radius;
        if (!in) continue;
        found.push_back({static_cast<uint32_t>(i), dist, std::clamp((reach - edge) / (reach * (1 - kFadeFrom)), 0.0f, 1.0f)});
    }
    std::sort(found.begin(), found.end(), [](const FxPick& a, const FxPick& b) {
        return a.distance != b.distance ? a.distance < b.distance : a.place < b.place;
    });
    std::vector<FxPick> out;
    size_t total = 0;
    for (FxPick f : found) {
        if (out.size() >= limits.places) break;
        const size_t n = f.place < liveOf.size() ? liveOf[f.place] : 0;
        if (!out.empty()) {
            if (total + n > limits.particles) continue;
            f.fade *= std::min(room(static_cast<float>(out.size()), static_cast<float>(limits.places)),
                               room(static_cast<float>(total + n), static_cast<float>(limits.particles)));
        }
        total += n;
        out.push_back(f);
    }
    return out;
}

float fx_fill(const SpriteSet& s, const Mat4& w, const float eye[3], const Vec3& fwd, float height, float aspect) {
    float total = 0;
    const auto at = [&](const PartVtx& v) { return transformPoint({v.x, v.y, v.z}, w); };
    for (size_t i = 0; i + 5 < s.vtx.size(); i += 6) {   // two triangles: a b c, a c d
        const Vec3 a = at(s.vtx[i]), b = at(s.vtx[i + 1]), c = at(s.vtx[i + 2]);
        const Vec3 n = cross(sub(b, a), sub(c, a));      // the first one's length: the area of both
        const float depth = 0.5f * dot(Vec3{a.x + c.x - 2 * eye[0], a.y + c.y - 2 * eye[1], a.z + c.z - 2 * eye[2]}, fwd);
        const float area = std::sqrt(dot(n, n));
        if (depth <= 0 || !std::isfinite(area)) continue;
        total += std::min(1.0f, area / (depth * depth * height * height * aspect));
    }
    return total;
}

namespace {
/// Takes the ribbons of bolts and streaks as sprites.
auto ribbon_into(const std::function<SpriteInk(uint32_t)>& ink, SpriteSet& out) {
    return [&](uint32_t material, const std::vector<fxsim::BoltCorner>& corners) {
        const SpriteInk by = ink(material);
        if (by.gain < 0) return;   // a distortion
        const SpriteRule rule = sprite_rule(by.law);
        const auto start = static_cast<uint32_t>(out.vtx.size()), count = static_cast<uint32_t>(corners.size());
        for (const fxsim::BoltCorner& c : corners) {
            PartVtx v{c.pos.x, c.pos.y, c.pos.z, c.u, c.v, 0, 0, 0, 0, 0, 0};   // lu, lv 0: no soft rim
            ink_corner(v, by, c.colour, kSpriteIntensity);
            out.vtx.push_back(v);
        }
        if (!out.spans.empty() && out.spans.back().material == static_cast<int>(material) && out.spans.back().rule == rule) out.spans.back().count += count;
        else out.spans.push_back({static_cast<int>(material), start, count, rule});
    };
}
} // namespace

void append_bolts(const fxsim::Lightning& bolts, fx::Vec3 toEye, const std::function<SpriteInk(uint32_t)>& ink, SpriteSet& out) {
    bolts.ribbons(toEye, ribbon_into(ink, out));
}

void append_streaks(const fxsim::Streaks& streaks, fx::Vec3 toEye, const std::function<SpriteInk(uint32_t)>& ink, SpriteSet& out) {
    streaks.ribbons(toEye, ribbon_into(ink, out));
}

void append_sprites(const SpriteSet& s, const Mat4& w, float fade, std::vector<PartVtx>& out) {
    out.reserve(out.size() + s.vtx.size());
    for (const PartVtx& v : s.vtx) {
        PartVtx o = v;
        o.x = v.x * w.m[0] + v.y * w.m[4] + v.z * w.m[8] + w.m[12];
        o.y = v.x * w.m[1] + v.y * w.m[5] + v.z * w.m[9] + w.m[13];
        o.z = v.x * w.m[2] + v.y * w.m[6] + v.z * w.m[10] + w.m[14];
        o.a *= fade;
        out.push_back(o);
    }
}

Vec3 fx_to_model(const Vec3& v, const Mat4& w) {
    float c[3];
    for (int i = 0; i < 3; ++i) {
        const Vec3 axis{w.m[4 * i], w.m[4 * i + 1], w.m[4 * i + 2]};   // where the model's axis i goes
        const float l = std::sqrt(dot(axis, axis));
        c[i] = l > 1e-12f ? dot(v, axis) / l : 0.0f;
    }
    const float l = std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
    return l > 1e-6f ? Vec3{c[0] / l, c[1] / l, c[2] / l} : v;
}

std::vector<uint32_t> world_effect_texture_ids(const ModelPreview& model) {
    std::vector<uint32_t> out;
    const auto add = [&](size_t material) {
        if (const uint32_t t = texture_of(model, material); t && std::find(out.begin(), out.end(), t) == out.end()) out.push_back(t);
    };
    for (const ParticleCloudCPU& c : model.clouds) add(c.materialIndex);
    for (const LightningBoltCPU& b : model.lightning) add(b.materialIndex);
    for (const StreakCPU& s : model.streaks) add(s.materialIndex);
    return out;
}

std::vector<bool> FxRun::emitters_at(float day, const std::vector<bool>& off) const {
    std::vector<bool> out;
    if ((byHour || !off.empty()) && sim)
        for (const fxsim::EmitterIn& e : sim->input().emitters)
            out.push_back(fxsim::emits_at(e.e.emitterFlags, day) && !(out.size() < off.size() && off[out.size()]));
    return out;
}

bool FxRun::shows_at(float day, const std::vector<bool>& off) const {
    if ((!byHour && off.empty()) || !sim || !bolts.empty() || !streaks.empty()) return true;
    const auto& emitters = sim->input().emitters;
    const std::vector<bool> on = emitters_at(day, off);
    for (size_t i = 0; i < on.size(); ++i)
        if (on[i] && !emitters[i].undrawn) return true;
    return false;
}

size_t FxRun::live(float day, const std::vector<bool>& off) const {
    const size_t ribbons = bolts.segments() + streaks.segments();
    if (!sim) return ribbons;
    const auto& all = sim->frame().particles;
    if (!byHour && off.empty()) return all.size() + ribbons;
    const std::vector<bool> on = emitters_at(day, off);
    return static_cast<size_t>(std::count_if(all.begin(), all.end(), [&](const fxsim::Particle& p) { return on[p.emitter]; })) + ribbons;
}

std::vector<bool> FxRun::misplaced(const Mat4& world, const castlemist::world::WaterBody& water) const {
    std::vector<bool> out;
    if (!sim) return out;
    const auto& emitters = sim->input().emitters;
    for (size_t i = 0; i < emitters.size(); ++i) {
        const uint32_t flags = emitters[i].e.emitterFlags;
        if (fxsim::emits_in(flags, false) && fxsim::emits_in(flags, true)) continue;   // it does not ask
        const Vec3 at = transformPoint({emitters[i].origin.x, emitters[i].origin.y, emitters[i].origin.z}, world);
        const float p[3] = {at.x, at.y, at.z};
        if (fxsim::emits_in(flags, water.contains(p))) continue;
        out.resize(emitters.size());
        out[i] = true;
    }
    return out;
}

namespace {

const auto kAnyBone = [](uint64_t) { return true; };

/// The turn and size of a placement, as the simulation reads a matrix.
std::array<float, 9> turn_of(const Mat4& w) {
    return {w.m[0], w.m[4], w.m[8], w.m[1], w.m[5], w.m[9], w.m[2], w.m[6], w.m[10]};
}

bool one_hour(uint32_t emitterFlags) { return fxsim::emits_at(emitterFlags, 1) != fxsim::emits_at(emitterFlags, 0); }

FxRun make_run(const ModelPreview& model, const fxsim::SimInput& in, uint32_t seed) {
    FxRun r;
    if (!model.clouds.empty()) {
        r.sim.emplace(in, seed, false);
        r.sim->set_shared(true);
        if (!r.sim->moving(kAnyBone)) r.sim.reset();
        r.byHour = std::any_of(in.emitters.begin(), in.emitters.end(), [](const fxsim::EmitterIn& e) { return one_hour(e.e.emitterFlags); });
    }
    r.bolts = fxsim::Lightning(model, seed * 7919);
    return r;
}

/// Whether an emitter that goes by its own speed works now: a clip that made it so does it again, though it may stand still
/// at the end of the run in.
bool runs_on(const fxsim::Sim& sim) {
    const auto& all = sim.input().emitters;
    for (size_t i = 0; i < all.size(); ++i)
        if (!all[i].undrawn && (all[i].e.emitterFlags & (fxsim::kSpeedFed | 0x8)) == fxsim::kSpeedFed && sim.rate(i) > 0) return true;
    return false;
}

/// Runs @p r in, and measures where its effects go. @p pose is called before each step with its time. False when
/// nothing shows: a burst that is over by now is never seen, for nothing starts it again. @p again: something does.
template <class Pose>
bool run_in(FxRun& r, int steps, castlemist::world::WindRange wind, FxSphere& sphere, Pose pose, bool again = false) {
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    const auto blowing = [&](float speed) { return fx::Vec3{wind.way[0] * speed, wind.way[1] * speed, wind.way[2] * speed}; };
    const auto grow = [&] {
        r.bolts.grow_box(lo, hi);
        r.streaks.ribbons({0, 0, 1}, [&](uint32_t, const std::vector<fxsim::BoltCorner>& corners) {
            for (const fxsim::BoltCorner& c : corners) {
                const float at[3] = {c.pos.x, c.pos.y, c.pos.z};
                if (!std::isfinite(at[0] + at[1] + at[2])) continue;
                for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], at[k]), hi[k] = std::max(hi[k], at[k]);
            }
        });
        if (!r.sim) return;
        const auto& emitters = r.sim->input().emitters;
        for (const fxsim::Particle& p : r.sim->frame().particles) {   // without what the wind does: draw() adds that
            if (emitters[p.emitter].undrawn) continue;
            const float s = std::hypot(p.size[0], p.size[1]), at[3] = {p.pos.x, p.pos.y, p.pos.z};
            if (!std::isfinite(s + at[0] + at[1] + at[2])) continue;
            for (int k = 0; k < 3; ++k) {
                lo[k] = std::min(lo[k], at[k] - s);
                hi[k] = std::max(hi[k], at[k] + s);
            }
        }
    };
    for (int i = 0; i < steps; ++i) {
        pose(i * kRunInStep);
        r.step(kRunInStep, blowing(wind.most));
        again = again || (r.sim && runs_on(*r.sim));
        if (i % 4 == 0) grow();
    }
    if (r.sim && !again && !r.sim->moving(kAnyBone)) r.sim.reset();
    if (r.empty() || !(lo[0] <= hi[0])) return false;
    // That was the strongest wind. What is over a view's limits is not run there, so it must not stay that thick, or blown
    // that far. Particles that age in the wind live longer now and go further.
    if (r.sim && wind.usual != wind.most && std::any_of(r.sim->input().emitters.begin(), r.sim->input().emitters.end(), [](const fxsim::EmitterIn& e) {
            return fxsim::goes_by_wind(e.e);
        }))
        for (int i = 0; i < kRunInSteps; ++i) {
            pose((steps + i) * kRunInStep), r.step(kRunInStep, blowing(wind.usual));
            if (i % 4 == 0) grow();
        }
    float r2 = 0;
    for (int k = 0; k < 3; ++k) {
        sphere.centre[k] = 0.5f * (lo[k] + hi[k]);
        r2 += 0.25f * (hi[k] - lo[k]) * (hi[k] - lo[k]);
    }
    sphere.radius = std::sqrt(r2);
    return std::isfinite(sphere.radius);
}

} // namespace

FxMotion::FxMotion(const ModelPreview& model, const castlemist::world::PropPlay& play, uint64_t seq)
    : sequence(seq), joints_(model.joints), play_(play) {
    rig_.resize(joints_.size());
    tokens_.resize(joints_.size());
    for (size_t i = 0; i < joints_.size(); ++i) {   // as WorldView's PoseRig
        const ModelJoint& j = joints_[i];
        rig_[i] = {j.name.c_str(), j.parent, j.localPos, j.localQuat, j.localScale, j.invWorld};
        if (!j.name.empty()) tokens_[i] = castlemist::model::tokenizeBoneName(j.name);
    }
    for (int& c : play_.clips) {
        const auto clip = static_cast<size_t>(c);
        Clip k{model.animClips[clip], castlemist::granny::trackIndexByName(model.animClips[clip]), {}};
        if (clip < model.animClipVis.size()) k.shown = model.animClipVis[clip];
        durations_.push_back(k.anim.duration);
        c = static_cast<int>(clips_.size());
        clips_.push_back(std::move(k));
    }
    const fxsim::SimInput in = fxsim::make_input(model);   // the clip says what is hidden, not the rest pose
    emitterBones_ = fxsim::emitter_bones(in, joints_.size(), [&](size_t i) { return joints_[i].name.c_str(); });
    run = make_run(model, in, 1);
    run.streaks = fxsim::Streaks(model);
}

void FxMotion::restart(double seconds) {
    play_.from = seconds;
    if (!play_.once || !run.sim) return;
    fxsim::Sim anew(run.sim->input(), 1, false);
    anew.take_air(*run.sim);
    anew.set_luck(fxsim::Luck::Dice, ++starts);
    run.sim = std::move(anew);
}

void FxMotion::pose(double seconds) {
    const castlemist::world::PropClipAt at = castlemist::world::prop_play_at(play_, durations_, seconds);
    if (at.clip < 0) return;
    const Clip& clip = clips_[static_cast<size_t>(at.clip)];
    const castlemist::extract::ClipVisTracks& shown = clip.shown;
    const float t = static_cast<float>(clip_time(at.seconds, clip.anim.duration));
    castlemist::granny::composePose(rig_, &clip.anim, t, world_, &clip.tracks);
    run.came = way_.at(at.clip, t, seconds - last_);
    run.over = static_cast<float>(std::clamp(seconds - last_, 0.0, 1.0));
    last_ = seconds;
    if (run.sim) {
        const auto& emitters = run.sim->input().emitters;
        for (size_t i = 0; i < emitters.size(); ++i) {
            run.sim->set_hidden(i, !castlemist::extract::bone_visible_at(shown, emitters[i].bone, t));
            const int b = i < emitterBones_.size() ? emitterBones_[i] : -1;
            if (b < 0 || static_cast<size_t>(b) >= world_.size()) continue;
            const auto& w = world_[static_cast<size_t>(b)];
            run.sim->set_joint(i, {w.pos[0], w.pos[1], w.pos[2]}, w.lin);
        }
    }
    if (!run.streaks.empty()) {
        static constexpr std::array<float, 16> kHere = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        run.streaks.set_joints(world_, kHere);
        run.streaks.set_hidden([&](uint64_t bone) { return !castlemist::extract::bone_visible_at(shown, bone, t); });
    }
    if (run.bolts.empty()) return;
    run.bolts.set_joints(world_);
    run.bolts.set_hidden([&](int j) { return !castlemist::extract::bone_visible_at(shown, tokens_[static_cast<size_t>(j)], t); });
}

std::vector<FxMaterial> fx_materials(const ModelPreview& model) {
    std::vector<FxMaterial> out;
    for (size_t i = 0; i < model.materials.size(); ++i) {   // as geometry.cpp fills GpuMaterial's particle half
        const ModelMaterialCPU& m = model.materials[i];
        FxMaterial o;
        o.texture = texture_of(model, i);
        o.soft = m.softFade;
        if (m.hasRenderState) {
            o.hasRenderState = true;
            o.renderState = m.renderState;
            // Chunks of dirt and leaves are solid where their picture is, and mix with nothing.
            if (!((m.renderState >> 12) & 0xffff)) o.renderState |= 0x6565ull << 12;   // source alpha, one less source alpha
            o.straight = ((o.renderState >> 12) & 0xf) == 5;
            o.ink = sprite_ink(m);
        }
        out.push_back(o);
    }
    return out;
}

namespace {

/// The lights of @p model that are on @p seconds into clip @p clip.
std::vector<PropLight> lights_in(const ModelPreview& model, int clip, float seconds) {
    std::vector<PropLight> out;
    if (clip < 0 || static_cast<size_t>(clip) >= model.animClips.size()) {
        for (const EffectLightCPU& l : model.effectLights)
            if (l.intensity > 0) out.push_back(l);
        return out;
    }
    for (EffectLightCPU l : model.effectLights) {
        LightRun run = light_run(model, l, {{clip}, false});
        run.durations[static_cast<size_t>(clip)] = 1e9f;   // at that very time, not round again
        l.intensity = run.strength(seconds);
        if (l.intensity > 0) out.push_back(l);
    }
    return out;
}

/// The lights of @p model while it plays @p play; nothing when that does not change them.
std::optional<std::vector<PropLight>> lights_of(const ModelPreview& model, const castlemist::world::PropPlay& play) {
    std::vector<PropLight> out;
    bool changed = false;
    for (EffectLightCPU l : model.effectLights) {
        auto run = std::make_shared<LightRun>(light_run(model, l, play));
        const bool told = light_changes(*run);
        changed = changed || told;
        const bool goes = light_moves(*run) || run->in.size() > 1;
        if (told) l.intensity = run->mean();
        if (l.intensity > 0) out.emplace_back(l, told && goes ? run : nullptr);
    }
    return changed ? std::optional(std::move(out)) : std::nullopt;
}

/// @p model's lights, at rest and in the clips its props play. @return whether one ever shines.
bool add_lights(PreparedEffects& out, const ModelPreview& model, const std::vector<uint64_t>& sequences, const WorldModelStates& states) {
    PreparedEffects* const fx = &out;
    for (const EffectLightCPU& l : model.effectLights)
        if (l.intensity > 0) fx->lights.push_back(l);
    bool lit = !fx->lights.empty();
    if (!model.effectLights.empty())
        for (const WorldPropState& s : states.list) {
            if (s.loop < 0) continue;
            const float end = model.animClips[static_cast<size_t>(s.loop)].duration;
            auto on = lights_in(model, s.loop, s.repeat || !std::isfinite(end) ? 0.0f : std::nextafter(end, 0.0f));
            lit = lit || !on.empty();
            fx->clipLights.emplace(s.token, std::move(on));
        }
    // The others go by the clip their prop plays, as its bones and materials do.
    if (!model.effectLights.empty())
        for (const uint64_t seq : std::set<uint64_t>(sequences.begin(), sequences.end())) {
            castlemist::world::PropPlay play{castlemist::world::resolve_prop_sequence(model.animClipTokens, seq), false};
            std::erase_if(play.clips, [&](int c) { return c < 0 || static_cast<size_t>(c) >= model.animClips.size(); });
            if (play.clips.empty() || fx->clipLights.count(seq)) continue;
            if (auto on = lights_of(model, play)) {
                lit = lit || !on->empty();
                fx->clipLights.emplace(seq, std::move(*on));
            }
        }
    return lit;
}

} // namespace

std::vector<EffectLightCPU> clip_lights(const ModelPreview& model, int clip, float seconds) {
    const std::vector<PropLight> on = lights_in(model, clip, seconds);
    return {on.begin(), on.end()};
}

std::shared_ptr<PreparedEffects> prepare_world_lights(const ModelPreview& model, const std::vector<uint64_t>& sequences) {
    auto fx = std::make_shared<PreparedEffects>();
    return add_lights(*fx, model, sequences, {}) ? fx : nullptr;
}

std::shared_ptr<PreparedEffects> prepare_world_effects(const ModelPreview& model, size_t placements,
                                                       const std::vector<uint64_t>& sequences, bool decoration,
                                                       castlemist::world::WindRange wind) {
    if (placements == 0) return nullptr;
    auto fx = std::make_shared<PreparedEffects>();
    const WorldModelStates states = decoration ? world_model_states(model) : WorldModelStates{};
    const bool lit = add_lights(*fx, model, sequences, states);
    if (model.clouds.empty() && model.lightning.empty() && model.streaks.empty()) return lit ? fx : nullptr;
    PreparedEffects& out = *fx;
    const auto move = [&](const castlemist::world::PropPlay& play, uint64_t seq) {
        if (play.clips.empty() || out.motions.size() >= kMaxMotions) return false;
        auto m = std::make_unique<FxMotion>(model, play, seq);
        float length = 0;
        for (const int c : play.clips)
            if (std::isfinite(model.animClips[static_cast<size_t>(c)].duration)) length += model.animClips[static_cast<size_t>(c)].duration;
        const int steps = std::clamp(static_cast<int>(std::min(length, 60.0f) / kRunInStep), kRunInSteps, kMaxRunInSteps);
        if (!run_in(m->run, steps, wind, m->sphere, [&](double t) { m->pose(t); }, decoration)) m->run = {};
        if (m->run.sim) m->run.sim->set_luck(fxsim::Luck::Dice);   // it was there to see what the bursts show
        out.motions.push_back(std::move(m));
        return true;
    };
    const auto known = [&](castlemist::world::PropPlay play) {
        std::erase_if(play.clips, [&](int c) { return c < 0 || static_cast<size_t>(c) >= model.animClips.size(); });
        return play;
    };
    // The placements that play a clip, one motion for each clip; the others share the resting runs.
    size_t still = 0;
    const WorldRest rest = world_rest(model);
    std::vector<uint64_t> none;
    if (!rest.effects) none.push_back(castlemist::world::rest_clip_token());
    for (size_t i = 0; i < placements; ++i) {
        const uint64_t seq = i < sequences.size() ? sequences[i] : 0;
        const auto has = [&](uint64_t s) { return std::any_of(out.motions.begin(), out.motions.end(), [&](const auto& m) { return m->sequence == s; }); };
        if (seq == 0 || std::find(none.begin(), none.end(), seq) != none.end()) { ++still; continue; }
        if (has(seq)) continue;
        if (move(known({castlemist::world::resolve_prop_sequence(model.animClipTokens, seq), false}), seq)) continue;
        none.push_back(seq);
        ++still;
    }
    if (states.rest && rest.effects && std::none_of(out.motions.begin(), out.motions.end(), [&](const auto& m) { return m->sequence == states.rest; }))
        move(known({castlemist::world::resolve_prop_sequence(model.animClipTokens, states.rest), false}), states.rest);
    for (const WorldPropState& s : states.list) move(known(state_play(nullptr, s)), s.token);
    if (still > 0) {
        const fxsim::SimInput in = fxsim::make_input(model, fxsim::Bones::AtRest);
        const size_t variants = std::min<size_t>(still, kFxVariants);
        for (size_t v = 0; v < variants; ++v) {
            FxRun r = make_run(model, in, static_cast<uint32_t>(v + 1));
            FxSphere sphere;
            if (!run_in(r, kRunInSteps, wind, sphere, [](double) {})) break;
            if (v == 0) out.sphere = sphere;
            if (r.sim) r.sim->set_luck(fxsim::Luck::Dice, static_cast<uint32_t>(v + 1));
            out.runs.push_back(std::move(r));
        }
    }
    const bool moves = std::any_of(out.motions.begin(), out.motions.end(), [](const auto& m) { return !m->run.empty(); });
    if (out.runs.empty() && !moves) {
        out.motions.clear();
        return lit ? fx : nullptr;
    }
    out.materials = fx_materials(model);
    return fx;
}

// ---- the models --------------------------------------------------------------

void WorldFx::reset() {
    live_.clear();
    places_.clear();
    variant_.clear();
    clock_ = -1;
    stats_ = {};
    painter_.reset();   // the next device may have the same address
}

void WorldFx::add(uint32_t m, std::shared_ptr<PreparedEffects> fx, const std::vector<FxAt>& placements,
                  const castlemist::world::WaterBody* water) {
    static const castlemist::world::WaterBody kDry;
    if (!fx || (fx->runs.empty() && fx->motions.empty())) return;
    if (live_.count(m)) {
        std::vector<FxPlace> places;
        std::vector<uint32_t> variants;
        for (size_t i = 0; i < places_.size(); ++i) {
            if (places_[i].model == m) continue;
            places.push_back(places_[i]);
            variants.push_back(variant_[i]);
        }
        places_ = std::move(places);
        variant_ = std::move(variants);
    }
    std::vector<std::pair<float, int>> sizes(fx->runs.size() + fx->motions.size());   // by run: of its placements, added up
    for (size_t n = 0; n < placements.size(); ++n) {
        const FxAt& at = placements[n];
        const Mat4& world = at.world;
        if (!finite16(world)) continue;
        size_t run = fx->runs.size();
        for (size_t i = 0; at.sequence != 0 && i < fx->motions.size(); ++i)
            if (fx->motions[i]->sequence == at.sequence) run = fx->runs.size() + i;
        const bool moves = at.sequence != 0 && run < fx->runs.size() + fx->motions.size() && !fx->motions.empty() &&
                           fx->motions[run - fx->runs.size()]->sequence == at.sequence;
        if (moves) {
            const FxRun& r = fx->motions[run - fx->runs.size()]->run;
            if (r.empty()) continue;   // its clip shows none
        } else {
            if (fx->runs.empty()) continue;
            run = n % fx->runs.size();   // by its place in the list: another that is switched does not change it
        }
        const FxSphere& sphere = moves ? fx->motions[run - fx->runs.size()]->sphere : fx->sphere;
        FxPlace p;
        p.model = m;
        p.world = world;
        const Vec3 c = transformPoint({sphere.centre[0], sphere.centre[1], sphere.centre[2]}, world);
        p.centre[0] = c.x; p.centre[1] = c.y; p.centre[2] = c.z;
        float scale = 0;
        for (int i = 0; i < 3; ++i)
            scale = std::max(scale, std::sqrt(world.m[4 * i] * world.m[4 * i] + world.m[4 * i + 1] * world.m[4 * i + 1] +
                                              world.m[4 * i + 2] * world.m[4 * i + 2]));
        p.radius = sphere.radius * scale;
        sizes[run].first += scale, ++sizes[run].second;
        p.on = at.on;
        p.fadeAway = at.fadeAway;
        const FxRun& r = moves ? fx->motions[run - fx->runs.size()]->run : fx->runs[run];
        p.off = r.misplaced(world, water ? *water : kDry);
        // A clip can still turn a bone, so there the frame asks.
        const auto turned = r.sim ? r.sim->turned(turn_of(world).data()) : std::vector<fxsim::Sim::Turned>();
        const auto blows = [](const fxsim::EmitterIn& e) { return e.e.windInfluence != 0 && !e.undrawn; };
        p.pulled = r.sim && (moves || !turned.empty() || std::any_of(r.sim->input().emitters.begin(), r.sim->input().emitters.end(), blows));
        if (!turned.empty()) {   // the sphere holds what the run itself shows
            float way = 0;
            for (fxsim::Particle own : r.sim->frame().particles) {
                own.blown = {};   // each picture adds that
                const fx::Vec3 to = turned[own.emitter].pos(own);
                way = std::max(way, std::hypot(to.x - own.pos.x, to.y - own.pos.y, to.z - own.pos.z) +
                                        std::max(0.0f, turned[own.emitter].size - 1) * std::hypot(own.size[0], own.size[1]));
            }
            if (std::isfinite(way)) p.radius += way * scale;
        }
        places_.push_back(p);
        variant_.push_back(static_cast<uint32_t>(run));
    }
    for (size_t i = 0; i < sizes.size(); ++i) {   // they share one: the size between them
        auto& sim = i < fx->runs.size() ? fx->runs[i].sim : fx->motions[i - fx->runs.size()]->run.sim;
        if (sim && sizes[i].second > 0) sim->set_size(sizes[i].first / static_cast<float>(sizes[i].second));
    }
    live_.insert_or_assign(m, std::move(fx));
    stats_.emitters = static_cast<int>(places_.size());
}

void WorldFx::restart(uint32_t m, uint64_t sequence, double clock) {
    const auto it = live_.find(m);
    if (it == live_.end()) return;
    for (const auto& motion : it->second->motions)
        if (motion->sequence == sequence) motion->restart(clock);
}

FxRun& WorldFx::run_of(size_t place) {
    PreparedEffects& l = *live_.at(places_[place].model);
    const size_t v = variant_[place];
    return v < l.runs.size() ? l.runs[v] : l.motions[v - l.runs.size()]->run;
}

bool WorldFx::nearest(const float from[3], int model, float centre[3], float& radius) const {
    const FxPlace* best = nullptr;
    float bestD = 0;
    for (const FxPlace& p : places_) {
        if (model >= 0 && p.model != static_cast<uint32_t>(model)) continue;
        const float d = std::hypot(p.centre[0] - from[0], p.centre[1] - from[1], p.centre[2] - from[2]);
        if (!best || d < bestD) { best = &p; bestD = d; }
    }
    if (!best) return false;
    for (int k = 0; k < 3; ++k) centre[k] = best->centre[k];
    radius = best->radius;
    return true;
}

// ---- drawing -----------------------------------------------------------------

int WorldFx::draw(const Frame& f) {
    if (!on_) return 0;
    const auto t0 = Clock::now();
    ULONG64 c0 = 0, c1 = 0;
    QueryThreadCycleTime(GetCurrentThread(), &c0);
    stats_.places = stats_.particles = 0;
    stats_.ms = stats_.mcycles = 0;
    const float dt = clock_ < 0 ? 0.0f : static_cast<float>(std::clamp(f.clock - clock_, 0.0, 0.05));
    clock_ = f.clock;
    if (places_.empty() || !painter_.ready(f.dev)) return 0;

    std::vector<uint32_t> liveOf(places_.size());   // before this step: a frame old at most
    for (size_t i = 0; i < places_.size(); ++i) {
        const FxRun& r = run_of(i);
        if (r.sim) {
            const fxsim::Sim::Blown& b = r.sim->blown();
            const float lo[3] = {b.lo.x, b.lo.y, b.lo.z}, hi[3] = {b.hi.x, b.hi.y, b.hi.z};
            for (int k = 0; k < 3; ++k) places_[i].drift[k] = 0.5f * (lo[k] + hi[k]);
            places_[i].spread = 0.5f * std::hypot(hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]);
        }
        places_[i].asleep = !r.shows_at(f.day, places_[i].off);
        liveOf[i] = places_[i].asleep ? 0 : static_cast<uint32_t>(r.live(f.day, places_[i].off));
    }
    std::vector<FxPick> picks = pick_effects(places_, f.cam->pos, f.planes, f.cam->farDist, liveOf, limits_, f.kinds);
    if (picks.empty()) return 0;

    // One step for each simulation that is shown.
    if (dt > 0) {
        std::vector<std::pair<uint32_t, uint32_t>> stepped;
        for (const FxPick& p : picks) stepped.emplace_back(places_[p.place].model, variant_[p.place]);
        const auto step = [&](FxRun& r) {
            if (f.still && r.sim) r.sim->calm();
            r.step(dt, f.wind);
        };
        std::sort(stepped.begin(), stepped.end());
        stepped.erase(std::unique(stepped.begin(), stepped.end()), stepped.end());
        for (const auto& [m, v] : stepped) {
            PreparedEffects& l = *live_.at(m);
            if (v < l.runs.size()) { step(l.runs[v]); continue; }
            FxMotion& moving = *l.motions[v - l.runs.size()];
            moving.pose(f.clock);
            step(moving.run);
        }
    }

    std::vector<FxSpan> spans;
    vtx_.clear();
    Vec3 fwd, right, up;
    world_camera_basis(*f.cam, fwd, right, up);
    static const std::vector<EffectLightCPU> kNoLights;
    const auto material_of = [](const PreparedEffects& l, int i) {
        return i >= 0 && static_cast<size_t>(i) < l.materials.size() ? &l.materials[static_cast<size_t>(i)] : nullptr;
    };
    // The sprites, nearest first, as long as they do not cover the screen too often.
    struct Shown { const FxPlace* place; SpriteSet sprites; float fade; };
    std::vector<Shown> shown;
    stats_.fill = 0;
    const float height = 2 * std::tan(0.5f * f.cam->fovY);
    for (const FxPick& pick : picks) {
        const FxPlace& p = places_[pick.place];
        const PreparedEffects& l = *live_.at(p.model);
        const Vec3 r = fx_to_model(right, p.world), u = fx_to_model(up, p.world);
        // Fog: a particle has no colour of its own to turn to the fog's, so it thins out.
        const float fog = f.fogEnd > f.fogStart ? std::clamp((f.fogEnd - pick.distance) / (f.fogEnd - f.fogStart), 0.0f, 1.0f) : 1.0f;
        float fade = pick.fade * fog;
        if (fade <= 0.004f) continue;
        const FxRun& run = run_of(pick.place);
        const auto turned = p.pulled && run.sim ? run.sim->turned(turn_of(p.world).data()) : std::vector<fxsim::Sim::Turned>();
        SpriteSet s = build_sprites(run.sim ? &*run.sim : nullptr, kNoLights, {r.x, r.y, r.z}, {u.x, u.y, u.z},
                                          [&](int i) { const FxMaterial* m = material_of(l, i); return m ? m->ink : SpriteInk(); }, run.emitters_at(f.day, p.off), kSpriteIntensity,
                                          0.0f, &turned);
        const Vec3 eye = fx_to_model(Vec3{-fwd.x, -fwd.y, -fwd.z}, p.world);
        const auto ink = [&](uint32_t i) { const FxMaterial* m = material_of(l, static_cast<int>(i)); return m ? m->ink : SpriteInk(); };
        append_bolts(run.bolts, {eye.x, eye.y, eye.z}, ink, s);
        append_streaks(run.streaks, {eye.x, eye.y, eye.z}, ink, s);
        if (s.vtx.empty()) continue;
        const float fill = fx_fill(s, p.world, f.cam->pos, fwd, height, f.aspect);
        if (!shown.empty()) {
            if (stats_.fill + fill > limits_.fill) continue;
            fade *= room(stats_.fill + fill, limits_.fill);
        }
        stats_.fill += fill;
        shown.push_back({&p, std::move(s), fade});
    }
    // Far ones first: a near smoke lies over what is behind it.
    for (auto it = shown.rbegin(); it != shown.rend(); ++it) {
        const SpriteSet& s = it->sprites;
        const uint32_t base = static_cast<uint32_t>(vtx_.size());
        append_sprites(s, it->place->world, it->fade, vtx_);
        for (const SpriteSpan& sp : s.spans) {
            const FxMaterial* m = material_of(*live_.at(it->place->model), sp.material);
            if (!spans.empty() && spans.back().material == m && spans.back().rule == sp.rule && spans.back().start + spans.back().count == base + sp.start) spans.back().count += sp.count;
            else spans.push_back({m, base + sp.start, sp.count, sp.rule});
        }
        ++stats_.places;
        stats_.particles += static_cast<int>(s.vtx.size() / 6);
    }
    const int draws = painter_.draw({f.dev, f.ctx, f.textures, f.sampler, f.depth, f.raster, f.viewProj}, vtx_, spans);
    stats_.ms = std::chrono::duration<float, std::milli>(Clock::now() - t0).count();
    QueryThreadCycleTime(GetCurrentThread(), &c1);
    stats_.mcycles = static_cast<float>(static_cast<double>(c1 - c0) * 1e-6);
    return draws;
}

} // namespace castlemist::render
