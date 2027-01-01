/// @file
/// @brief What the Skill preview's stage shows at a moment (detail/skill_poses.h).

#include "detail/skill_poses.h"

#include "castlemist/extract/model_lod_view.h"
#include "castlemist/extract/skill_play.h"
#include "castlemist/native/gw2model_types.hpp"
#include "castlemist/ui/cinematic_player.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace castlemist::ui::shell {

namespace ex = castlemist::extract;
namespace fx = castlemist::skillfx;
namespace rn = castlemist::render;

namespace {

constexpr float kPi = std::numbers::pi_v<float>;
constexpr double kFade = 0.5;           ///< seconds a stopped effect takes to fade (the game's)
constexpr double kBackToStand = 0.25;   ///< seconds from a skill's last pose to the stand

StageMat unit() {
    StageMat m{};
    m[0] = m[5] = m[10] = m[15] = 1.f;
    return m;
}
StageMat sized(float s) {
    StageMat m = unit();
    m[0] = m[5] = m[10] = s;
    return m;
}
StageMat turned(float angle) {   // about the upright axis
    StageMat m = unit();
    m[0] = m[5] = std::cos(angle);
    m[1] = std::sin(angle);
    m[4] = -m[1];
    return m;
}
StageMat of(const float (&m)[16]) {
    StageMat o;
    std::copy_n(m, 16, o.begin());
    return o;
}
/// Only where it is, not how it is turned.
StageMat place_of(const StageMat& m) { return stage_move(m[12], m[13], m[14]); }
/// Where it is and how it is turned, without its size: an effect has a size of its own.
StageMat unsized(StageMat m) {
    for (size_t c = 0; c < 12; c += 4) {
        const float l = std::hypot(m[c], m[c + 1], m[c + 2]);
        for (size_t k = c; k < c + 3; ++k) m[k] = l > 1e-6f ? m[k] / l : (k % 5 == 0 ? 1.f : 0.f);
    }
    return m;
}
uint64_t root_name() {
    static const uint64_t root = castlemist::model::tokenizeBoneName("root");
    return root;
}

std::map<uint64_t, int> joints_of(const ModelPreview& m) {
    std::map<uint64_t, int> out;
    for (size_t i = 0; i < m.joints.size(); ++i)
        if (!m.joints[i].name.empty()) out.emplace(castlemist::model::tokenizeBoneName(m.joints[i].name), static_cast<int>(i));
    return out;
}

double seconds_of(const ModelPreview& m, int clip) {
    if (clip < 0 || static_cast<size_t>(clip) >= m.animClips.size()) return 0;
    const double d = m.animClips[static_cast<size_t>(clip)].duration;
    return std::isfinite(d) && d > 0 ? d : 0;
}
std::vector<double> lengths_of(const ModelPreview& m, const std::vector<int>& clips) {
    std::vector<double> out;
    for (const int c : clips) out.push_back(seconds_of(m, c));
    return out;
}

} // namespace

StageMat stage_mul(const StageMat& a, const StageMat& b) {
    StageMat o{};
    for (size_t c = 0; c < 4; ++c)
        for (size_t r = 0; r < 4; ++r)
            for (size_t k = 0; k < 4; ++k) o[c * 4 + r] += a[k * 4 + r] * b[c * 4 + k];
    return o;
}

StageMat stage_move(float x, float y, float z) {
    StageMat m = unit();
    m[12] = x, m[13] = y, m[14] = z;
    return m;
}

StageMat stage_inverse(const StageMat& m) {
    const float a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], g = m[2], h = m[6], i = m[10];
    const float det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (!std::isfinite(det) || std::abs(det) < 1e-12f) return unit();
    const float k = 1 / det;
    StageMat o = unit();
    o[0] = (e * i - f * h) * k, o[4] = (c * h - b * i) * k, o[8] = (b * f - c * e) * k;
    o[1] = (f * g - d * i) * k, o[5] = (a * i - c * g) * k, o[9] = (c * d - a * f) * k;
    o[2] = (d * h - e * g) * k, o[6] = (b * g - a * h) * k, o[10] = (a * e - b * d) * k;
    for (size_t r = 0; r < 3; ++r) o[12 + r] = -(o[r] * m[12] + o[4 + r] * m[13] + o[8 + r] * m[14]);
    return o;
}

std::vector<uint64_t> stage_idle_names(char stance) {
    std::vector<uint64_t> out;
    // Ready for a fight with this weapon, else just standing, else without one.
    for (const std::string& n : {std::string(1, stance) + "gmalert", std::string(1, stance) + "gmidle", std::string("ugmidle")}) {
        const uint64_t token = castlemist::model::tokenizeBoneName(n);
        if (std::find(out.begin(), out.end(), token) == out.end()) out.push_back(token);
    }
    return out;
}

std::vector<uint64_t> stage_gait_names(StageGait gait) {
    // The letter at the end is the way: forward, to the right.
    const std::vector<std::string> names = gait == StageGait::Run    ? std::vector<std::string>{"ugmrun    f", "ugmwalk   f"}
                                           : gait == StageGait::Walk ? std::vector<std::string>{"ugmwalk   f", "ugmrun    f"}
                                                                     : std::vector<std::string>{"ugmturn   r"};
    std::vector<uint64_t> out;
    for (const std::string& n : names)
        for (const uint64_t part : {4ull, 8ull, 12ull, 0ull}) out.push_back(castlemist::model::tokenizeBoneName(n) | part << 60);
    return out;
}

bool stage_draws(const fx::SkillPart& part) { return part.model != 0; }

void stage_wear(fx::SkillShow& show, const fx::BookSkill& boon, bool foe) {
    constexpr double kLongOn = 4.0;   // seconds before the start: its beginning is over by then
    constexpr uint32_t kMeanwhile = fx::moment::kBuff | fx::moment::kBuffMain | fx::moment::kBuffOff;
    if (show.casts.empty()) return;
    fx::SkillTimeline& line = show.casts.front().line;
    for (const fx::SkillPart& p : boon.parts) {
        if (!(p.moment & kMeanwhile) || !(p.side & (foe ? fx::kFoes : fx::kFriends)) || (foe && p.own_only) || !(stage_draws(p) || fx::glows(p))) continue;
        fx::SkillItem i;
        i.part = static_cast<int>(line.parts.size());
        i.begin = -kLongOn;
        i.end = show.total + 1;
        i.stopped = true;
        line.parts.push_back(p);
        line.items.insert(line.items.begin(), i);
    }
}

WeaponPoints points_in_hand(const ModelPreview& weapon, bool off, const ModelPreview& body) {
    const auto joint = [](const ModelPreview& m, const char* name) {
        for (size_t i = 0; i < m.joints.size(); ++i)
            if (m.joints[i].name == name) return static_cast<int>(i);
        return -1;
    };
    // As the character's builder puts it there (ripper/assemble.cpp).
    WeaponPoints out;
    int grip = off ? joint(weapon, "actionpoint:ShieldGrip") : -1;
    if (grip >= 0) out.hand = joint(body, "actionpoint:Shield");
    else {
        grip = joint(weapon, "actionpoint:RGripHand");
        if (off && grip < 0) grip = joint(weapon, "actionpoint:LGripHand");
        out.hand = joint(body, off ? "actionpoint:LeftHand" : "actionpoint:RightHand");
    }
    if (grip < 0 || out.hand < 0) return {};
    const StageMat to_grip = of(weapon.joints[static_cast<size_t>(grip)].invWorld);
    out.origin = to_grip;
    for (const ModelJoint& j : weapon.joints)
        if (!j.name.empty()) out.at.emplace(castlemist::model::tokenizeBoneName(j.name), stage_mul(to_grip, stage_inverse(of(j.invWorld))));
    return out;
}

// ------------------------------------------------------------- what there is --

std::vector<int> StagePlay::Effect::find(uint64_t clip) const {
    if (!body.model) return {};
    const ModelPreview& m = *body.model;
    if (clip) return cine_find_clips(m.animClipTokens, m.animClipTokens.size(), clip);
    // No name: the only clip that is not its rest pose.
    int only = -1;
    for (size_t i = 0; i < m.animClips.size(); ++i) {
        if (m.animClips[i].name.starts_with("zeropose")) continue;
        if (only >= 0) return {};
        only = static_cast<int>(i);
    }
    return only >= 0 ? std::vector<int>{only} : std::vector<int>{};
}

void StagePlay::add_effect(uint32_t file, std::shared_ptr<ModelPreview> model) {
    Effect e;
    e.body.model = std::move(model);
    // A track without a size means size 1, not the size at rest: a fireball is a dot at rest.
    for (auto& clip : e.body.model->animClips)
        for (auto& track : clip.tracks)
            if (track.sca.fmt == castlemist::granny::F_Identity) {
                track.sca = {};
                track.sca.fmt = castlemist::granny::F_Constant32f;
                track.sca.dim = 9;
                track.sca.controls = {1, 0, 0, 0, 1, 0, 0, 0, 1};
            }
    const ModelPreview& m = *e.body.model;
    for (const ModelMeshCPU& mesh : m.meshes) e.parts.add(static_cast<uint32_t>(mesh.sourceIndex), mesh.visBone, ex::mesh_is_lod_proxy(mesh));
    e.parts.set_clips(m.animClipVis, ex::rest_visibility_clip(m.animClips.size(), [&](size_t i) -> const std::string& { return m.animClips[i].name; }));
    e.tail = rn::stage_effect_tail(m);
    e.joints = joints_of(m);
    for (size_t i = 0; i < m.meshes.size(); ++i) {
        const auto& v = m.meshes[i].vertices;
        if (v.size() < 100) continue;
        float near_most = 1e9f, far_most = 0;
        for (const GVertex& p : v) {
            const float d = std::hypot(p.px, p.py, p.pz);
            near_most = std::min(near_most, d), far_most = std::max(far_most, d);
        }
        if (near_most > 0.95f * far_most) e.balls.push_back({.mesh = i, .radius = far_most, .colour = {1, 1, 1}});
    }
    effects_[file] = std::move(e);
}

void StagePlay::colour_balls(uint32_t file, const std::function<std::array<float, 3>(uint32_t)>& of) {
    const auto at = effects_.find(file);
    if (at == effects_.end()) return;
    const ModelPreview& m = *at->second.body.model;
    for (Ball& b : at->second.balls) {
        const uint32_t which = m.meshes[b.mesh].materialIndex;
        if (which >= m.materials.size()) continue;
        const ModelMaterialCPU& made = m.materials[which];
        std::array<float, 3> c{1, 1, 1};
        if (made.diffuseTex >= 0 && static_cast<size_t>(made.diffuseTex) < m.textures.size()) c = of(m.textures[static_cast<size_t>(made.diffuseTex)].fileId);
        for (size_t k = 0; k < 3; ++k) c[k] *= made.tint[k];
        const float most = std::max({c[0], c[1], c[2]});
        if (most > 0.001f) for (size_t k = 0; k < 3; ++k) b.colour[k] = c[k] / most;   // its line is as bright as it gets
    }
}

const StagePlay::Effect* StagePlay::effect_of(const fx::SkillPart& part) const {
    if (!stage_draws(part)) return nullptr;
    const auto at = effects_.find(part.model);
    return at == effects_.end() ? nullptr : &at->second;
}

ex::SkillClip StagePlay::clip_of(size_t cast) const {
    ex::SkillClip c;
    if (cast >= clips.size() || clips[cast].empty() || !caster.model) return c;
    const std::vector<double> l = lengths_of(*caster.model, clips[cast]);
    for (const double s : l) c.length += s;
    if (l.size() < 2) return c;
    c.start = l[0], c.loop = l[1];
    if (l.size() > 2) c.end = l[2];
    return c;
}

double StagePlay::length_of(const fx::SkillPart& part) const {
    const Effect* e = effect_of(part);
    if (!e) return -1;
    double s = 0;
    for (const int c : e->find(part.clip)) s += seconds_of(*e->body.model, c);
    return s;
}

StagePlay::Course StagePlay::course_of(const Effect& e, const fx::SkillPart& p, const fx::SkillItem& item) const {
    Course c;
    const auto found = e.clips.find(p.clip);
    c.lengths = lengths_of(*e.body.model, found != e.clips.end() ? found->second : e.find(p.clip));
    c.speed = (p.speed > 0 ? p.speed : 1.0) * item.rate;
    // Told to stop, or by its own data; else it runs out with its clip. Without a clip it is over at once.
    c.stop = item.stopped ? item.end - item.begin : p.last_ms ? p.last_ms / 1000.0 / item.rate : c.lengths.empty() ? item.end - item.begin : -1.0;
    c.loop = c.stop >= 0;
    c.over = rn::stage_clip_end(c.lengths, c.loop, c.loop ? c.stop * c.speed : -1.0) / c.speed;
    c.after = std::max(kFade, e.tail);
    if (item.fades && item.stopped) c.over = c.stop, c.after = kFade;
    return c;
}

bool StagePlay::loops(const fx::SkillPart& part) const {
    const Effect* e = effect_of(part);
    return e && e->find(part.clip).size() > 1;
}

double StagePlay::after_of(const fx::SkillPart& part, const fx::SkillItem& item) const {
    if (part.glow) return part.glow->out_ms / 1000.0;
    if (part.shake) return part.shake->out_ms / 1000.0;
    const Effect* e = effect_of(part);
    if (!e) return 0;
    const Course c = course_of(*e, part, item);
    return std::max(0.0, c.over - (item.end - item.begin)) + c.after;
}

std::vector<rn::StageRing> StagePlay::rings(double t) const {
    std::vector<rn::StageRing> out;
    const int n = show_ ? show_->cast_at(t) : -1;
    if (n < 0 || show_->step_at(t)) return out;
    const fx::SkillShow::Cast& c = show_->casts[static_cast<size_t>(n)];
    const fx::SkillAim& aim = c.line.aim;
    if (!aim.any) return out;
    // Just over the floor. From the caster's place at the start: there it was aimed.
    constexpr float kOver = -0.4f;
    const auto line = [&](float radius, float strength) {
        rn::StageRing r;
        r.at = {0, -c.from, kOver};
        r.radius = radius;
        r.colour = {0.75f, 0.8f, 0.85f, strength};
        out.push_back(r);
    };
    if (aim.farthest > 0) line(aim.farthest, 0.75f);
    if (aim.nearest > 0) line(aim.nearest, 0.45f);
    rn::StageRing r;
    r.at = {0, -(c.from + c.line.distance), kOver};
    r.radius = aim.radius;
    r.picture = std::ranges::find(no_ring, aim.picture) == no_ring.end() ? aim.picture : 0;
    // Its picture stands upright for the one who aims: an arrow in it points away from the caster.
    if (!r.picture) r.colour = {0.45f, 0.85f, 0.35f, 0.9f};
    out.push_back(r);
    return out;
}

std::vector<rn::StageRing> StagePlay::home_rings(float sees, float home) {
    std::vector<rn::StageRing> out;
    const auto line = [&](float radius, const std::array<float, 4>& colour) {
        rn::StageRing r;
        r.at = {0, 0, -0.45f};
        r.radius = radius;
        r.colour = colour;
        r.width = std::clamp(radius * 0.008f, 4.f, 30.f);
        if (radius > 0) out.push_back(r);
    };
    if (sees > 0 && std::abs(home - sees) < sees * 0.02f) home = sees * 1.02f;   // else one covers the other
    line(home, {0.35f, 0.62f, 0.95f, 0.85f});
    line(sees, {0.95f, 0.38f, 0.3f, 0.9f});
    return out;
}

void StagePlay::set_show(std::shared_ptr<const fx::SkillShow> show) {
    show_ = std::move(show);
    palettes_.clear();
    if (caster.model) caster_joints_ = joints_of(*caster.model);
    if (dummy.model) dummy_joints_ = joints_of(*dummy.model);
    if (!show_) return;
    for (const auto& cast : show_->casts)
        for (const fx::SkillPart& p : cast.line.parts) {
            const auto at = stage_draws(p) ? effects_.find(p.model) : effects_.end();
            if (at == effects_.end() || at->second.clips.count(p.clip)) continue;
            Effect& e = at->second;
            const std::vector<int> found = e.find(p.clip);
            e.runs[p.clip] = rn::StageEffect::make(e.body.model, found, !skills.empty() && skills.front()->way() == 1);
            e.clips[p.clip] = found;
        }
}

std::vector<fx::EffectClip> clips_of_run(const std::vector<uint64_t>& names, const std::vector<double>& lengths, double begin, double speed, bool loop,
                                         double over, uint32_t script) {
    constexpr size_t kMost = 400;
    std::vector<fx::EffectClip> out;
    if (names.empty() || lengths.size() != names.size() || speed <= 0) return out;
    // From here in seconds of the clip. In parts: a start, a middle that may go round, and an end.
    const auto add = [&](size_t k, double at, double seconds) {
        if (seconds > 0 && names[k] && out.size() < kMost) out.push_back({begin + at / speed, names[k], seconds, speed, script});
    };
    const auto rounds = [&](size_t k, double from, double until) {
        const double length = lengths[k];
        for (double at = from; length > 0 && at < until - 1e-3 && out.size() < kMost; at += length) {
            add(k, at, std::min(length, until - at));
            if (!loop) break;
        }
    };
    if (names.size() == 1) {
        rounds(0, 0, over);
        return out;
    }
    const double leave = names.size() > 2 ? over - lengths[2] : over;
    add(0, 0, std::min(lengths[0], leave));
    rounds(1, lengths[0], leave);
    if (names.size() > 2) add(2, leave, lengths[2]);
    return out;
}

std::vector<fx::EffectClip> StagePlay::clips_heard(const fx::SkillPart& part, const fx::SkillItem& item) const {
    const Effect* e = part.sound ? effect_of(part) : nullptr;
    if (!e) return {};
    const Course c = course_of(*e, part, item);
    std::vector<uint64_t> names;
    for (const int k : e->find(part.clip))
        names.push_back(static_cast<size_t>(k) < e->body.model->animClipTokens.size() ? e->body.model->animClipTokens[static_cast<size_t>(k)] : 0);
    return clips_of_run(names, c.lengths, item.begin, c.speed, c.loop, c.over * c.speed, part.sound);
}

std::vector<fx::EffectClip> StagePlay::clips_heard(const fx::SkillShow& show) const {
    std::vector<fx::EffectClip> out;
    for (const fx::SkillShow::Cast& c : show.casts)
        for (const fx::SkillItem& i : c.line.items)
            for (fx::EffectClip& e : clips_heard(c.line.parts[static_cast<size_t>(i.part)], i)) e.at += c.begin, out.push_back(e);
    return out;
}

std::string StagePlay::inside() const {
    std::string out;
    for (const auto& [file, e] : effects_) {
        const ModelPreview& m = *e.body.model;
        out += std::to_string(file) + ": " + std::to_string(m.meshes.size()) + " meshes, " + std::to_string(m.emitters.size()) + " emitters, " +
               std::to_string(m.lightning.size()) + " bolts";
        for (const auto& [name, parts] : e.clips) {
            out += name ? "; clip" : "; no clip named";
            for (const int c : parts) out += " " + m.animClips[static_cast<size_t>(c)].name;
            if (parts.empty()) out += name ? " missing" : "";
        }
        out += "\n";
    }
    return out;
}

void StagePlay::for_bodies(const std::function<void(StageBody&)>& each) {
    each(caster);
    each(dummy);
    for (auto& [file, e] : effects_) each(e.body);
}

// --------------------------------------------------------------- the caster --

StagePlay::Pose StagePlay::pose(double t) const {
    Pose p;
    if (!show_ || !caster.model) return p;
    const ModelPreview& m = *caster.model;
    const auto stand = [&](double at) -> std::pair<int, double> {
        if (idle.empty()) return {-1, 0.0};
        const double d = seconds_of(m, idle.front());
        return {idle.front(), d > 0 ? std::fmod(std::max(at, 0.0), d) : 0.0};
    };
    // The skill's own clip, @p s seconds into the cast.
    const auto skill = [&](size_t n, double s) -> std::pair<int, double> {
        if (n >= clips.size() || clips[n].empty()) return stand(show_->casts[n].begin + s);
        double at = ex::skill_clip_time(show_->casts[n].line.plan, s);
        for (size_t i = 0; i + 1 < clips[n].size(); ++i) {
            const double d = seconds_of(m, clips[n][i]);
            if (at < d) return {clips[n][i], at};
            at -= d;
        }
        return {clips[n].back(), std::clamp(at, 0.0, seconds_of(m, clips[n].back()))};
    };
    // The pose just before a moment of a fight, to come from.
    const auto from = [&](double at) {
        const Pose old = pose(at - 1e-4);
        std::tie(p.before, p.before_at) = std::pair(old.clip, old.at);
    };
    if (const fx::SkillStep* s = show_->step_at(t)) {
        std::tie(p.clip, p.at) = stand(t);
        const std::vector<int>& gait = gaits[static_cast<size_t>(s->kind == fx::SkillStep::Run ? StageGait::Run : s->kind == fx::SkillStep::Walk ? StageGait::Walk : StageGait::Turn)];
        if (s->kind != fx::SkillStep::Stand && !gait.empty()) {
            p.clip = gait[gait.size() > 1 ? 1 : 0];   // in parts: the middle goes round
            const double d = seconds_of(m, p.clip);
            p.at = d > 0 ? std::fmod(t - s->begin, d) : 0.0;
        }
        if (const double since = t - s->begin; s->begin > 0 && since < kBackToStand) {
            from(s->begin);
            p.weight = static_cast<float>(since / kBackToStand);
            if (p.before == p.clip && s->kind == fx::SkillStep::Stand) p.before = -1, p.weight = 1;
        }
        return p;
    }
    const int n = show_->cast_at(t);
    if (n < 0) {
        std::tie(p.clip, p.at) = stand(t);
        return p;
    }
    const size_t cast = static_cast<size_t>(n);
    const fx::SkillShow::Cast& c = show_->casts[cast];
    const double s = t - c.begin, whole = c.line.plan.total;
    if (clips[cast].empty() || s >= whole) {
        std::tie(p.clip, p.at) = stand(t);
        const double since = s - whole;
        if (!clips[cast].empty() && since < kBackToStand) {
            std::tie(p.before, p.before_at) = skill(cast, whole);
            p.weight = static_cast<float>(since / kBackToStand);
        }
        return p;
    }
    std::tie(p.clip, p.at) = skill(cast, s);
    if (s < blend[cast] && !show_->steps.empty()) {
        from(c.begin);
        p.weight = static_cast<float>(s / blend[cast]);
    } else if (s < blend[cast]) {
        const auto old = cast ? skill(cast - 1, std::min(c.begin - show_->casts[cast - 1].begin, show_->casts[cast - 1].line.plan.total)) : stand(t);
        std::tie(p.before, p.before_at) = old;
        p.weight = static_cast<float>(s / blend[cast]);
    }
    return p;
}

std::shared_ptr<const std::vector<float>> StagePlay::palette(double t) const {
    const long long key = std::llround(std::max(t, 0.0) * 240);
    if (const auto at = palettes_.find(key); at != palettes_.end()) return at->second;
    if (palettes_.size() > 96) palettes_.clear();
    const double when = static_cast<double>(key) / 240;
    const Pose p = pose(when);
    auto made = std::make_shared<const std::vector<float>>(rn::actor_palette(*caster.model, p.clip, p.at, p.weight, p.before, p.before_at));
    palettes_[key] = made;
    return made;
}

StageMat StagePlay::joint(const StageBody& body, int index, const std::vector<float>* palette) const {
    const StageMat rest = stage_inverse(of(body.model->joints[static_cast<size_t>(index)].invWorld));
    const size_t at = static_cast<size_t>(index) * 16;
    if (!palette || palette->size() < at + 16) return rest;
    StageMat skin;
    std::copy_n(palette->begin() + static_cast<std::ptrdiff_t>(at), 16, skin.begin());
    return stage_mul(skin, rest);
}

bool StagePlay::point(uint64_t bone, double t, int weapon, StageMat& out) const {
    if (!caster.model) return false;
    const auto in_hand = [&](const WeaponPoints& w, uint64_t name) {
        const auto at = w.at.find(name);
        if (w.hand < 0 || at == w.at.end()) return false;
        out = stage_mul(joint(caster, w.hand, palette(t).get()), at->second);
        return true;
    };
    if (weapon >= 0 && points[static_cast<size_t>(weapon)].hand >= 0) {
        const WeaponPoints& w = points[static_cast<size_t>(weapon)];
        if ((bone && in_hand(w, bone)) || in_hand(w, root_name())) return true;
        out = stage_mul(joint(caster, w.hand, palette(t).get()), w.origin);
        return true;
    }
    if (!bone) return false;
    const auto on_body = [&](uint64_t name) {
        const auto at = caster_joints_.find(name);
        if (at == caster_joints_.end()) return false;
        out = joint(caster, at->second, palette(t).get());
        for (size_t k = 12; k < 15; ++k) out[k] *= caster.scale;
        return true;
    };
    // A body's effect may name a point only a weapon has: the one in the hands has it then.
    return on_body(bone) || in_hand(points[0], bone) || in_hand(points[1], bone) || on_body(root_name());
}

bool StagePlay::dummy_point(uint64_t bone, StageMat& out) const {
    if (!bone || !dummy.model) return false;
    auto at = dummy_joints_.find(bone);
    if (at == dummy_joints_.end()) at = dummy_joints_.find(root_name());
    if (at == dummy_joints_.end()) return false;
    out = joint(dummy, at->second, nullptr);
    for (size_t k = 12; k < 15; ++k) out[k] *= dummy.scale;
    return true;
}

bool StagePlay::far_has(bool on_dummy, uint64_t bone) const {
    if (on_dummy) return dummy_joints_.count(bone) != 0;
    return caster_joints_.count(bone) != 0 || (points[0].hand >= 0 && points[0].at.count(bone)) || (points[1].hand >= 0 && points[1].at.count(bone));
}

void StagePlay::reach_far(rn::StageFxDraw& d, size_t cast, const fx::SkillItem& item) const {
    const fx::SkillPart& p = show_->casts[cast].line.parts[static_cast<size_t>(item.part)];
    if (!p.to) return;
    // 1 is the body it plays on, 2 the other one. What lies on the ground is the caster's.
    const bool on_dummy = (item.on == fx::On::Target) == (p.to == 1);
    std::vector<uint64_t> names;
    for (const fx::BeamTie& t : p.ties) {
        auto at = std::ranges::find(names, t.point);
        if (at == names.end()) at = names.insert(names.end(), t.point);
        d.ties.push_back({t.system, t.node, static_cast<int>(at - names.begin())});
    }
    // The entry's own point is for the model's joint of that use, of whatever kind the effect is.
    if (p.to_bone && far_has(on_dummy, p.to_bone)) d.obstacle = static_cast<int>(names.size()), names.push_back(p.to_bone);
    if (names.empty()) return;
    d.points = [this, cast, &item, on_dummy, names](double age) {
        const double t = show_->casts[cast].begin + item.begin + age;
        const StageMat back = stage_inverse(item_at(cast, item, age));
        const StageMat body = on_dummy ? stage_mul(stage_move(0, -show_->distance, 0), turned(kPi)) : caster_at(t);
        std::vector<StageMat> out;
        for (const uint64_t name : names) {
            StageMat at = unit();
            if (on_dummy) dummy_point(name ? name : root_name(), at);
            else point(name ? name : root_name(), t, -1, at);
            out.push_back(stage_mul(back, stage_mul(body, at)));
        }
        return out;
    };
}

float StagePlay::lifted() const {
    if (!caster.model || caster.model->joints.empty()) return 0.f;
    const auto top = [&](const std::vector<float>* pose) {
        float z = 0;
        for (size_t i = 0; i < caster.model->joints.size(); ++i) z = std::min(z, joint(caster, static_cast<int>(i), pose)[14]);
        return -z;
    };
    float high = 0;
    const bool fights = show_ && !show_->steps.empty();
    if (show_ && (alone || fights)) {
        const int looks = std::clamp(static_cast<int>(show_->total * 3), 24, 150);
        for (int i = 0; i <= looks; ++i) high = std::max(high, top(palette(show_->total * i / looks).get()));
    } else if (!idle.empty()) {
        const int clip = idle[idle.size() > 1 ? 1 : 0];
        for (const double part : {0.0, 0.25, 0.5, 0.75}) {
            const std::vector<float> pose = rn::actor_palette(*caster.model, clip, part * seconds_of(*caster.model, clip));
            high = std::max(high, top(&pose));
        }
    }
    const float by = (high - top(nullptr)) * caster.scale;
    // One high jump in a fight does not make all of it small.
    return std::isfinite(by) ? std::clamp(by, 0.f, fights ? caster.height * 0.6f : 2000.f) : 0.f;
}

StageMat StagePlay::caster_at(double t) const {
    const StageMat at = stage_move(0, -show_->travelled(t), 0);
    return show_->steps.empty() ? at : stage_mul(at, turned(show_->turned(t)));
}

std::array<rn::ActorGlow, 2> StagePlay::glows(double t) const {
    std::array<rn::ActorGlow, 2> out;
    std::array<uint32_t, 2> best{};
    for (const auto& c : show_->casts)
        for (const fx::SkillItem& item : c.line.items) {
            const fx::SkillPart& p = c.line.parts[static_cast<size_t>(item.part)];
            const double age = t - c.begin - item.begin;
            if (!fx::glows(p) || age < 0 || (item.on != fx::On::Caster && item.on != fx::On::Target)) continue;
            const float strength = fx::glow_strength(*p.glow, age, item.end - item.begin);
            const size_t body = item.on == fx::On::Target;
            // Of two the more important one shows, else the newer.
            if (strength <= 0 || (out[body].way != rn::ActorGlow::Way::None && p.glow->priority < best[body])) continue;
            best[body] = p.glow->priority;
            out[body].way = p.glow->way == fx::GlowWay::Add ? rn::ActorGlow::Way::Add : p.glow->way == fx::GlowWay::Blend ? rn::ActorGlow::Way::Blend : rn::ActorGlow::Way::Twice;
            out[body].color = fx::glow_color(*p.glow, strength);
        }
    return out;
}

std::array<float, 2> StagePlay::shake(double t, float away) const {
    if (!show_) return {};
    fx::ShakeSum sum;
    for (size_t n = 0; n < show_->casts.size(); ++n) {
        const fx::SkillShow::Cast& c = show_->casts[n];
        for (size_t i = 0; i < c.line.items.size(); ++i) {
            const fx::SkillItem& item = c.line.items[i];
            const fx::SkillPart& p = c.line.parts[static_cast<size_t>(item.part)];
            const double age = t - c.begin - item.begin;
            if (!p.shake || age < 0 || (foe && !p.shake->everybody)) continue;
            const StageMat at = item_at(n, item, age);
            const float far_off = std::hypot(at[12], at[13] + (foe ? show_->distance : show_->travelled(t)));
            sum.add(*p.shake, age, far_off, static_cast<uint32_t>(n * 4096 + i), item.stopped ? item.end - item.begin : -1.0);
        }
    }
    return sum.at(t, away);
}

// -------------------------------------------------------------- the effects --

/// Where a shot leaves: level to the side, along the way to the dummy, up.
std::array<float, 3> StagePlay::launch(size_t cast, const fx::SkillFlight& f) const {
    const double t = show_->casts[cast].begin + f.begin;
    const float along = show_->travelled(t);
    const fx::BookSkill& s = *skills[cast];
    StageMat at;
    const int weapon = s.launch_from == 1 ? 0 : s.launch_from == 2 ? 1 : -1;
    if (s.launch_from != fx::BookSkill::kNoLaunch && point(s.launch_bone, t, weapon, at)) return {at[12], along - at[13], -at[14]};
    return {0, along, caster.height / 2};
}

StageMat StagePlay::item_at(size_t cast, const fx::SkillItem& item, double age) const {
    const fx::SkillShow::Cast& c = show_->casts[cast];
    const fx::SkillPart& p = c.line.parts[static_cast<size_t>(item.part)];
    const double start = c.begin + item.begin;
    double t = start + std::max(age, 0.0);
    if (p.let_go_ms) t = std::min(t, start + p.let_go_ms / 1000.0);
    if (p.stays) t = start;

    StageMat o;
    if (item.on == fx::On::Projectile && item.flight >= 0) {
        const fx::SkillFlight& f = c.line.flights[static_cast<size_t>(item.flight)];
        const fx::FlightSpot spot = fx::flight_spot(f, launch(cast, f), {0, show_->distance, dummy.height * 0.8f}, t - c.begin);
        // The model's -Y points along the way, its up stays up.
        const std::array<float, 3> y{-spot.way[0], spot.way[1], spot.way[2]};
        const float level = std::hypot(y[0], y[1]);
        const std::array<float, 3> x = level > 1e-4f ? std::array{y[1] / level, -y[0] / level, 0.f} : std::array{1.f, 0.f, 0.f};
        const std::array<float, 3> z{x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0]};
        o = stage_move(spot.at[0], -spot.at[1], -spot.at[2]);
        for (size_t k = 0; k < 3; ++k) o[k] = x[k], o[4 + k] = y[k], o[8 + k] = z[k];
    } else {
        const fx::ItemSpot spot = fx::item_spot(c.line, item, t - c.begin);
        const bool on_caster = item.on == fx::On::Caster && spot.on_bone;
        const float along = on_caster ? show_->travelled(t) : c.from + spot.along;
        StageMat at = unit();
        if (spot.half_up) at = stage_move(0, 0, -(spot.by_target ? dummy.height : caster.height) * 0.5f);
        else if (on_caster) point(p.bone, t, fx::weapon_of(p.moment), at);
        else if (spot.on_bone) dummy_point(p.bone, at);
        // A streak is a part of what it sits on, its size too.
        if (p.kind != 10) at = spot.turns || spot.half_up ? unsized(at) : place_of(at);
        else if (on_caster) at = stage_mul(at, sized(caster.scale));
        for (size_t k = 0; k < 3; ++k) at[12 + k] += item.from[k];
        o = stage_mul(stage_mul(stage_move(0, -along, 0), turned(spot.turn + (on_caster ? show_->turned(t) : 0.f))), at);
        if (spot.on_ground || p.on_ground) o[14] = 0;
        if (p.place & fx::place::kAnyWay) o = stage_mul(o, turned(static_cast<float>(item.part * 2.4 + item.begin * 7)));
    }
    // Its own size and the body's, each between the limits it names.
    fx::EffectSize is = fx::part_size(p);
    is.with_body = is.with_body && (item.on == fx::On::Caster || item.on == fx::On::Target);
    float size = is.at(item.on == fx::On::Caster ? caster.effects : dummy.effects);
    if (is.by_distance && eye_[2] < 1e8f) size *= fx::size_by_distance(std::hypot(eye_[0] - o[12], eye_[1] - o[13], eye_[2] - o[14]));
    // The way it is moved by is in inches at its point, whatever its size. One put down once is not moved.
    if (!p.stays) o = stage_mul(o, stage_move(p.shift[0], p.shift[1], p.shift[2]));
    StageMat m = stage_mul(o, sized(size));
    // Its own point goes on the body's.
    if (const Effect* e = effect_of(p)) {
        static const uint64_t usual = castlemist::model::tokenizeBoneName("arenaexport");
        if (const auto j = e->joints.find(p.own_bone ? p.own_bone : usual); j != e->joints.end())
            m = stage_mul(m, of(e->body.model->joints[static_cast<size_t>(j->second)].invWorld));
    }
    return m;
}

rn::CineFrame StagePlay::frame(double t, bool effects) const {
    rn::CineFrame f;
    if (!show_ || !caster.model) return f;
    const std::array<rn::ActorGlow, 2> glow = effects ? glows(t) : std::array<rn::ActorGlow, 2>{};
    if (caster.gpu >= 0) {
        rn::CineActorDraw d;
        d.glow = glow[0];
        d.model = caster.gpu;
        d.world = caster_at(t);
        if (caster.scale != 1) d.world = stage_mul(d.world, sized(caster.scale));
        d.palette = *palette(t);
        f.actors.push_back(std::move(d));
    }
    if (dummy.gpu >= 0 && !alone) {
        rn::CineActorDraw d;
        d.glow = glow[1];
        d.model = dummy.gpu;
        d.world = stage_mul(stage_mul(stage_move(0, -show_->distance, 0), turned(kPi)), sized(dummy.scale));
        d.palette = rn::actor_palette(*dummy.model, -1, 0);
        f.actors.push_back(std::move(d));
    }
    if (!effects) return f;
    for (size_t n = 0; n < show_->casts.size(); ++n) {
        const fx::SkillShow::Cast& c = show_->casts[n];
        for (size_t i = 0; i < c.line.items.size(); ++i) {
            const fx::SkillItem& item = c.line.items[i];
            const fx::SkillPart& p = c.line.parts[static_cast<size_t>(item.part)];
            const Effect* e = effect_of(p);
            const double age = t - c.begin - item.begin;
            if (p.picture && age >= 0 && age < p.last_ms / 1000.0 && std::ranges::find(no_ring, p.picture) == no_ring.end()) {
                const StageMat at = item_at(n, item, 0);
                rn::StageRing r;
                r.picture = p.picture;
                r.at = {at[12], at[13], -0.35f};
                r.turn = std::atan2(at[1], at[0]);
                r.radius = p.size[0] / 2 * std::hypot(at[0], at[1], at[2]);
                r.length = p.size[1] / 2 * std::hypot(at[4], at[5], at[6]);
                if (const auto mix = mixes.find(p.picture_material); mix != mixes.end()) r.blend = mix->second;
                if (r.radius > 0 && r.length > 0) f.rings.push_back(r);
            }
            if (!e || age < 0) continue;
            const auto found = e->clips.find(p.clip);
            if (found == e->clips.end()) continue;
            const Course run = course_of(*e, p, item);
            const rn::StageClip at = rn::stage_clip(run.lengths, age * run.speed, run.loop, run.loop ? run.stop * run.speed : -1.0);
            // Past its clips nothing new comes: what is there fades, and the particles live to their end.
            if (age > run.over + run.after) continue;
            const float seen = at.over || age > run.over ? std::clamp(static_cast<float>(1 - (age - run.over) / kFade), 0.f, 1.f) : 1.f;
            const auto place = [this, n, &item](double a) { return item_at(n, item, a); };
            if (e->body.gpu >= 0 && seen > 0.004f) {
                rn::CineActorDraw d;
                d.model = e->body.gpu;
                d.world = place(age);
                d.opacity = seen;
                const int clip = at.clip >= 0 && static_cast<size_t>(at.clip) < found->second.size() ? found->second[static_cast<size_t>(at.clip)] : -1;
                d.palette = rn::actor_palette(*e->body.model, clip, at.seconds);
                d.clip = clip;
                d.clip_seconds = static_cast<float>(at.seconds);
                ex::PartVisibility parts = e->parts;
                parts.update(clip, static_cast<float>(at.seconds));
                for (size_t k = 0; k < parts.size(); ++k)
                    if (!parts.shown(k)) d.hidden.push_back(static_cast<int>(parts.slot(k)));
                if (p.border) {
                    // The game draws such a ball only where it touches the ground. That is a ring here.
                    std::vector<float> drawn;
                    for (const Ball& b : e->balls) {
                        const bool there = parts.shown(b.mesh);
                        d.hidden.push_back(static_cast<int>(parts.slot(b.mesh)));
                        const auto& v = e->body.model->meshes[b.mesh].vertices.front();
                        StageMat posed = d.world;
                        if (const size_t bone = size_t(v.bidx[0]) * 16; bone + 16 <= d.palette.size()) {
                            StageMat joint;
                            std::copy_n(d.palette.begin() + static_cast<std::ptrdiff_t>(bone), 16, joint.begin());
                            posed = stage_mul(d.world, joint);
                        }
                        const float around = b.radius * std::hypot(posed[0], posed[1], posed[2]), high = std::abs(posed[14]);
                        if (!there || around < 5 || high >= around) continue;
                        const float radius = std::sqrt(around * around - high * high);
                        // Its layers lie on each other: one line is enough.
                        if (std::ranges::any_of(drawn, [&](float r) { return std::abs(r - radius) < 0.03f * radius; })) continue;
                        drawn.push_back(radius);
                        rn::StageRing ring;
                        ring.at = {posed[12], posed[13], -0.3f};
                        ring.radius = radius;
                        ring.colour = {b.colour[0], b.colour[1], b.colour[2], 0.8f * seen};
                        ring.width = 9;
                        f.rings.push_back(ring);
                    }
                }
                std::sort(d.hidden.begin(), d.hidden.end());
                d.hidden.erase(std::unique(d.hidden.begin(), d.hidden.end()), d.hidden.end());
                f.actors.push_back(std::move(d));
            }
            if (const auto made = e->runs.find(p.clip); made != e->runs.end() && made->second) {
                rn::StageFxDraw d;
                d.run = n * 4096 + i + 1;
                d.effect = made->second;
                d.age = age;
                d.speed = run.speed;
                d.loop = run.loop;
                d.stop = run.stop;
                d.at = place;
                reach_far(d, n, item);
                f.effects.push_back(std::move(d));
            }
        }
    }
    return f;
}

} // namespace castlemist::ui::shell
