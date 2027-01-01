/// @file
/// @brief How the armor that lives plays (castlemist/extract/worn_live.h).

#include "castlemist/extract/worn_live.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/native/gw2model.hpp"

#include <algorithm>
#include <cmath>
#include <tuple>

namespace castlemist::extract {

namespace gr = castlemist::granny;

namespace {

/// The bits of WornEffect::when (content_map::ArmorEffect's).
constexpr uint8_t kInCombat = 1, kOutOfCombat = 2, kOnce = 4;

/// By how far a clip must be longer than a still pose's to count as one that moves.
constexpr float kStill = 0.05f;

int clip_of(const std::vector<uint64_t>& tokens, uint64_t name) {
    const auto it = std::find(tokens.begin(), tokens.end(), name);
    return it == tokens.end() ? -1 : static_cast<int>(it - tokens.begin());
}

uint64_t combat_name() {
    static const uint64_t name = castlemist::model::tokenizeBoneName("combat");
    return name;
}

/// What a role plays out of a fight: "idle", or how else its file calls a rest.
int calm_clip(const std::vector<uint64_t>& tokens) {
    static const uint64_t names[] = {castlemist::model::tokenizeBoneName("idle"), castlemist::model::tokenizeBoneName("off"),
                                     castlemist::model::tokenizeBoneName("zeropose")};
    for (const uint64_t n : names)
        if (const int c = clip_of(tokens, n); c >= 0) return c;
    return -1;
}

double around(double t, double length) { return length > 1e-6 ? std::fmod(t, length) : 0.0; }

/// Whether two clips put every bone in the same places, as far as five looks at them tell.
bool same_motion(const gr::Anim& a, const gr::Anim& b) {
    if (a.tracks.size() != b.tracks.size()) return false;
    for (const gr::Track& t : a.tracks) {
        const auto o = std::find_if(b.tracks.begin(), b.tracks.end(), [&](const gr::Track& u) { return u.name == t.name; });
        if (o == b.tracks.end()) return false;
        for (int k = 0; k <= 4; ++k) {
            float p[3] = {0, 0, 0}, q[3] = {0, 0, 0}, r[4] = {0, 0, 0, 1}, s[4] = {0, 0, 0, 1};
            float m[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1}, n[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
            const float at = 0.25f * static_cast<float>(k);
            gr::sample(t.pos, at * a.duration, p, 3);
            gr::sample(o->pos, at * b.duration, q, 3);
            gr::sample(t.ori, at * a.duration, r, 4);
            gr::sample(o->ori, at * b.duration, s, 4);
            gr::sample(t.sca, at * a.duration, m, 9);
            gr::sample(o->sca, at * b.duration, n, 9);
            for (int i = 0; i < 3; ++i)
                if (std::abs(p[i] - q[i]) > 0.02f) return false;
            float dot = 0;
            for (int i = 0; i < 4; ++i) dot += r[i] * s[i];
            if (std::abs(dot) < 0.99999f) return false;
            for (int i = 0; i < 9; ++i)
                if (std::abs(m[i] - n[i]) > 0.002f) return false;
        }
    }
    return true;
}

/// One bone from its clip's track (null: as it was bound), on its parent's pose.
void place_bone(const gr::PoseBone& b, const gr::Track* track, float t, const gr::PoseXform* parent, gr::PoseXform& out) {
    float pos[3] = {0, 0, 0}, quat[4] = {0, 0, 0, 1}, size[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    if (b.localPos) std::copy(b.localPos, b.localPos + 3, pos);
    if (b.localQuat) std::copy(b.localQuat, b.localQuat + 4, quat);
    if (b.localScale) std::copy(b.localScale, b.localScale + 9, size);
    if (track) {
        gr::sample(track->pos, t, pos, 3);
        gr::sample(track->ori, t, quat, 4);
        gr::sample(track->sca, t, size, 9);
    }
    float turn[9], own[9];
    gr::detail::poseQuatToM3(quat, turn);
    gr::detail::poseM3Mul(turn, size, own);
    if (!parent) {
        std::copy(own, own + 9, out.lin);
        std::copy(pos, pos + 3, out.pos);
        return;
    }
    float at[3];
    gr::detail::poseM3Vec(parent->lin, pos, at);
    gr::PoseXform placed;
    gr::detail::poseM3Mul(parent->lin, own, placed.lin);
    for (int k = 0; k < 3; ++k) placed.pos[k] = parent->pos[k] + at[k];
    out = placed;
}

auto key_of(const WornEffect& e) { return std::tie(e.by, e.piece, e.file, e.at, e.clip, e.when, e.off_hand, e.ground, e.emote); }

} // namespace

bool same_effect(const WornEffect& a, const WornEffect& b) { return key_of(a) == key_of(b); }
bool plays_clip(uint64_t clip, uint64_t name) { return name && (clip & ~kClipEnd) == name; }

bool WornBeside::follow(const std::shared_ptr<const WornMore>& more, uint64_t clip, bool marks) {
    bool changed = false;
    if (more != more_) {
        more_ = more;
        changed = emote_ || steps_;
        emote_ = steps_ = nullptr;
        clip_ = 0;
    }
    if (!more_) return changed;
    if (marks && !steps_ && more_->steps) changed |= (steps_ = more_->steps()) != nullptr;
    if (clip != clip_) {
        clip_ = clip;
        if (clip && more_->emote)
            if (std::shared_ptr<const WornLive> now = more_->emote(clip & ~kClipEnd); now && now != emote_) {
                emote_ = std::move(now);
                changed = true;
            }
    }
    return changed;
}

std::shared_ptr<const WornLive> WornBeside::with(const std::shared_ptr<const WornLive>& worn) const {
    if (!emote_ && !steps_) return worn;
    auto all = worn ? std::make_shared<WornLive>(*worn) : std::make_shared<WornLive>();
    for (const auto& more : {emote_, steps_}) {
        if (!more) continue;
        all->effects.insert(all->effects.end(), more->effects.begin(), more->effects.end());
        if (more->prints) all->prints = more->prints;
    }
    return all;
}

std::vector<int> clip_parts(const std::vector<uint64_t>& tokens, uint64_t name) {
    const int start = clip_of(tokens, name | kClipStart), loop = clip_of(tokens, name | kClipLoop), end = clip_of(tokens, name | kClipEnd);
    if (start >= 0 && loop >= 0) return end >= 0 ? std::vector<int>{start, loop, end} : std::vector<int>{start, loop};
    if (const int whole = clip_of(tokens, name); whole >= 0) return {whole};
    if (loop >= 0) return {loop};
    return {};
}

bool WornMotion::fights() const {
    const int calm = calm_clip(tokens);
    const std::vector<int> fight = clip_parts(tokens, combat_name());
    if (calm < 0) return !fight.empty();
    // Shackles have a fight's clip that is their rest once more.
    const gr::Anim& rest = clips[static_cast<size_t>(calm)];
    return std::any_of(fight.begin(), fight.end(), [&](int c) { return !same_motion(clips[static_cast<size_t>(c)], rest); });
}
bool WornEffect::once() const { return (when & kOnce) != 0; }

bool WornLive::fights() const {
    return std::any_of(motions.begin(), motions.end(), [](const WornMotion& m) { return m.fights(); }) ||
           std::any_of(effects.begin(), effects.end(), [](const WornEffect& e) { return (e.when & (kInCombat | kOutOfCombat)) != 0; }) ||
           std::any_of(glows.begin(), glows.end(), [](const WornGlow& g) { return g.calm != g.fight; });
}

double effect_tail(const ModelPreview& model) {
    double longest = 0;
    for (const ParticleEmitterCPU& e : model.emitters) {
        const double life = double(e.lifetime[0]) + std::max(0.f, e.lifetime[1]);   // the base and what is added by chance
        if (std::isfinite(life)) longest = std::max(longest, life);
    }
    for (const LightningBoltCPU& b : model.lightning)
        if (const double life = std::max(b.lifetime[0], b.lifetime[1]); std::isfinite(life)) longest = std::max(longest, life);
    for (const StreakAnchorCPU& a : model.streakAnchors)
        if (std::isfinite(a.lifetime)) longest = std::max(longest, double(a.lifetime));
    return std::min(longest, 5.0);
}

void WornPlay::set(std::shared_ptr<const WornLive> live) {
    std::vector<Motion> motions(live ? live->motions.size() : 0);
    std::vector<Effect> effects(live ? live->effects.size() : 0);
    if (live_ && live) {   // the character is built anew at every change of its look: what stays on goes on
        for (size_t i = 0; i < motions.size(); ++i)
            for (size_t k = 0; k < motions_.size(); ++k)
                if (live_->motions[k].file == live->motions[i].file) motions[i] = motions_[k];
        for (size_t i = 0; i < effects.size(); ++i)
            for (size_t k = 0; k < effects_.size(); ++k)
                if (same_effect(live_->effects[k], live->effects[i])) effects[i] = effects_[k];
    }
    live_ = std::move(live);
    motions_ = std::move(motions);
    effects_ = std::move(effects);
}

void WornPlay::step(double seconds, double body_seconds, uint64_t body_clip, bool in_combat) {
    if (!live_) return;
    const bool body_changed = body_clip != body_clip_;
    body_clip_ = body_clip;
    for (size_t i = 0; i < motions_.size(); ++i) {
        const WornMotion& m = live_->motions[i];
        Motion& s = motions_[i];
        const auto length = [&](int c) { return c >= 0 ? static_cast<double>(m.clips[static_cast<size_t>(c)].duration) : 0.0; };
        const std::vector<int> fight = clip_parts(m.tokens, combat_name());
        // It opens and closes even while the body stands still: the switch would seem to do nothing.
        const bool turning = s.phase == Phase::Leaving || (s.phase == Phase::Fight && fight.size() > 1 && s.time < length(fight[0]));
        s.time += turning ? seconds : body_seconds;
        s.body_time = body_changed ? 0.0 : s.body_time + body_seconds;
        if (in_combat && s.phase != Phase::Fight && !fight.empty()) {
            s.phase = Phase::Fight;
            s.time = 0;
        } else if (!in_combat && s.phase == Phase::Fight) {
            s.phase = fight.size() == 3 ? Phase::Leaving : Phase::Calm;
            s.time = 0;
        }
        if (s.phase == Phase::Leaving && (fight.size() != 3 || s.time >= length(fight[2]))) {
            s.time = fight.size() == 3 ? s.time - length(fight[2]) : 0.0;
            s.phase = Phase::Calm;
        }
        // A clip the body plays has one of its name here: that one, from when the body started it.
        const int calm = calm_clip(m.tokens), same = body_clip ? clip_of(m.tokens, body_clip) : -1;
        if (same >= 0 && same != calm && s.phase == Phase::Calm) {
            s.at = {same, static_cast<float>(around(s.body_time, length(same)))};
        } else if (s.phase == Phase::Fight) {
            const double start = fight.size() > 1 ? length(fight[0]) : 0.0;
            if (s.time < start) s.at = {fight[0], static_cast<float>(s.time)};
            else {
                const int loop = fight.size() > 1 ? fight[1] : fight[0];
                s.at = {loop, static_cast<float>(around(s.time - start, length(loop)))};
            }
        } else if (s.phase == Phase::Leaving) {
            s.at = {fight[2], static_cast<float>(s.time)};
        } else {
            s.at = {calm, static_cast<float>(around(s.time, length(calm)))};
        }
    }
    for (size_t i = 0; i < effects_.size(); ++i) {
        const WornEffect& e = live_->effects[i];
        Effect& s = effects_[i];
        if (e.by != WornEffect::By::Worn) continue;   // trail.h starts it
        const bool wanted = !((e.when & kInCombat) && !in_combat) && !((e.when & kOutOfCombat) && in_combat);
        if (s.run.on) s.run.age += seconds;
        if (wanted && !s.wanted) s.run = {++last_id_, true, 0, -1};
        else if (!wanted && s.wanted && s.run.on && !e.once()) s.run.stop = s.run.age;
        s.wanted = wanted;
        if (!s.run.on) continue;
        const double speed = e.speed > 0 ? e.speed : 1.0;
        double end = -1;   // when nothing new comes any more
        if (e.once()) {
            end = 0;
            for (const double l : e.lengths) end += l / speed;
        } else if (s.run.stop >= 0) {
            end = s.run.stop + (e.lengths.size() == 3 ? e.lengths[2] / speed : 0.0);
        }
        if (end >= 0 && s.run.age > end + e.tail) s.run.on = false;
    }
}

bool WornPlay::moving() const {
    if (!live_) return false;
    for (size_t i = 0; i < motions_.size(); ++i)
        if (const int c = motions_[i].at.clip; c >= 0 && live_->motions[i].clips[static_cast<size_t>(c)].duration > kStill) return true;
    return std::any_of(effects_.begin(), effects_.end(), [](const Effect& e) { return e.run.on; });
}

WornPoser::WornPoser(const WornLive& live, const std::vector<gr::PoseBone>& rig) {
    std::vector<std::string> names;
    names.reserve(rig.size());
    for (const gr::PoseBone& b : rig) names.emplace_back(b.name ? b.name : "");
    for (const WornMotion& m : live.motions) {
        Rigged r;
        for (const std::string& bone : m.bones)
            if (const auto it = std::find(names.begin(), names.end(), bone); it != names.end()) r.bones.push_back(static_cast<int>(it - names.begin()));
        std::sort(r.bones.begin(), r.bones.end());   // a rig has a parent before its children
        for (const gr::Anim& clip : m.clips) {
            const std::vector<int> all = gr::boneTracks(rig, clip);
            std::vector<int>& own = r.tracks.emplace_back();
            for (const int b : r.bones) own.push_back(all[static_cast<size_t>(b)]);
        }
        motions_.push_back(std::move(r));
    }
    for (const WornEffect& e : live.effects) {
        const auto it = std::find(names.begin(), names.end(), e.bone);
        effect_bones_.push_back(e.bone.empty() || it == names.end() ? -1 : static_cast<int>(it - names.begin()));
    }
}

bool WornPoser::any() const {
    return std::any_of(motions_.begin(), motions_.end(), [](const Rigged& r) { return !r.bones.empty(); });
}

void WornPoser::apply(const WornPlay& play, const std::vector<gr::PoseBone>& rig, std::vector<gr::PoseXform>& pose) const {
    if (!play.live() || play.live()->motions.size() != motions_.size() || pose.size() != rig.size()) return;
    for (size_t i = 0; i < motions_.size(); ++i) {
        const Rigged& r = motions_[i];
        const WornPlay::At at = play.motion(i);
        const gr::Anim* clip = at.clip >= 0 && static_cast<size_t>(at.clip) < r.tracks.size() ? &play.live()->motions[i].clips[static_cast<size_t>(at.clip)] : nullptr;
        for (size_t k = 0; k < r.bones.size(); ++k) {
            const size_t b = static_cast<size_t>(r.bones[k]);
            if (b >= rig.size()) continue;
            const int track = clip ? r.tracks[static_cast<size_t>(at.clip)][k] : -1, parent = rig[b].parent;
            place_bone(rig[b], track >= 0 ? &clip->tracks[static_cast<size_t>(track)] : nullptr, at.time,
                       parent >= 0 && static_cast<size_t>(parent) < b ? &pose[static_cast<size_t>(parent)] : nullptr, pose[b]);
        }
    }
}

int effect_bone(const std::vector<std::string>& names, uint64_t at) {
    if (!at) return -1;
    for (size_t i = 0; i < names.size(); ++i)
        if (castlemist::model::tokenizeBoneName(names[i]) == at) return static_cast<int>(i);
    return -1;
}

} // namespace castlemist::extract
