/// @file
/// @brief castlemist/extract/aim_pose.h: where to look, how fast, and each bone's share.

#include "castlemist/extract/aim_pose.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "castlemist/native/gw2model_types.hpp"
#include "solver_math.h"

namespace castlemist::extract {
namespace {

using namespace solver_math;

// The game's models look along -Y with -Z up.
constexpr V3 kAhead{0, -1, 0};

/// The angle from straight ahead to the side, and the one up. Unit vectors only.
float side_of(V3 d) { return std::atan2(d.x, -d.y); }
float up_of(V3 d) { return std::asin(std::clamp(-d.z, -1.0f, 1.0f)); }
V3 direction(float side, float up) { return {std::sin(side) * std::cos(up), -std::cos(side) * std::cos(up), -std::sin(up)}; }
V3 within(V3 d, const AimLimits& l) {
    return direction(std::clamp(side_of(d), -l.side, l.side), std::clamp(up_of(d), -l.up, l.up));
}

} // namespace

void AimPose::set_rig(std::shared_ptr<const AimIkDoc> doc, const std::vector<uint64_t>& joints, std::vector<int> parents) {
    doc_ = std::move(doc);
    parents_ = std::move(parents);
    parents_.resize(joints.size(), -1);
    fits_.clear();
    fallback_ = -1;
    set_state({});
    for (int k = 0; k < 2; ++k) {
        const uint64_t want = castlemist::model::tokenizeBoneName(k ? "eyer" : "eyel");
        const auto it = std::find(joints.begin(), joints.end(), want);
        eyes_[k] = it == joints.end() ? -1 : static_cast<int>(it - joints.begin());
    }
    if (!doc_ || !doc_->ok) return;
    for (const AimConfig& c : doc_->aims) fits_.push_back(aim_fit(c, joints));
    // "idle" is what the clips of nearly every rig ask for while it stands and walks. A rig it does
    // not fit (it has no neck) gets the one that turns the most bones; of two alike the first in
    // the file, which turns less. It has to turn the head: a shark's spine leads to its tail.
    const auto turns_the_head = [&](const AimFit& f) {
        int at = f.end;
        for (size_t steps = 0; at >= 0 && steps < joints.size(); ++steps) {
            if (std::find(f.bones.begin(), f.bones.end(), at) != f.bones.end()) return true;
            at = static_cast<size_t>(at) < parents_.size() ? parents_[static_cast<size_t>(at)] : -1;
        }
        return false;
    };
    const uint64_t idle = castlemist::model::tokenizeBoneName("idle");
    for (size_t i = 0; i < fits_.size(); ++i) {
        if (!fits_[i].ok() || !turns_the_head(fits_[i])) continue;
        if (doc_->aims[i].name == idle) {
            fallback_ = static_cast<int>(i);
            break;
        }
        if (fallback_ < 0 || fits_[i].bones.size() > fits_[static_cast<size_t>(fallback_)].bones.size()) fallback_ = static_cast<int>(i);
    }
}

int AimPose::setting(uint64_t asked) const {
    if (!can_aim() || !asked) return fallback_;
    for (size_t i = 0; i < fits_.size(); ++i)
        if (doc_->aims[i].name == asked) return doc_->aims[i].bones.empty() ? -1 : fits_[i].ok() ? static_cast<int>(i) : fallback_;
    return fallback_;
}

const AimConfig* AimPose::config(int setting) const {
    return setting >= 0 && static_cast<size_t>(setting) < fits_.size() ? &doc_->aims[static_cast<size_t>(setting)] : nullptr;
}

void AimPose::set_state(const State& s) {
    in_use_ = s.in_use;
    std::copy(s.dir, s.dir + 3, dir_);
    std::copy(s.look_at, s.look_at + 3, look_at_);
    has_dir_ = s.has_dir;
    moving_ = s.moving;
}

bool AimPose::advance(const Pose& clip, const float target[3], uint64_t asked, float seconds) {
    const int want = on_ && clip.size() == parents_.size() ? setting(asked) : -1;
    if (want < 0 && in_use_.empty()) {
        has_dir_ = moving_ = false;
        return false;
    }
    seconds = std::isfinite(seconds) ? std::clamp(seconds, 0.0f, 1.0f) : 0.0f;
    bool changed = false, rest = true;

    if (want >= 0 && std::none_of(in_use_.begin(), in_use_.end(), [&](const State::InUse& u) { return u.setting == want; }))
        in_use_.push_back({want, 0.0f});
    for (State::InUse& u : in_use_) {
        const float goal = u.setting == want ? 1.0f : 0.0f, step = limits_.ramp * seconds;
        const float now = std::clamp(goal, u.weight - step, u.weight + step);
        changed |= now != u.weight;
        u.weight = now;
        rest &= now == goal;
    }
    std::erase_if(in_use_, [&](const State::InUse& u) { return u.setting != want && u.weight <= 0.0f; });

    if (want >= 0) {
        const AimFit& f = fits_[static_cast<size_t>(want)];
        V3 looks = at(clip[static_cast<size_t>(f.sight)]) - at(clip[static_cast<size_t>(f.eye)]);
        if (!unit(looks)) looks = kAhead;
        V3 goal = V3{target[0], target[1], target[2]} - at(clip[static_cast<size_t>(f.end)]);
        const float far = length(goal);
        if (!unit(goal)) goal = kAhead;
        const V3 straight = goal;
        const float let_go = std::clamp((std::fabs(side_of(goal)) - limits_.fade_from) / (limits_.fade_to - limits_.fade_from), 0.0f, 1.0f);
        goal = kAhead + (within(goal, limits_) - kAhead) * (1 - let_go);
        unit(goal);
        // The eyes go for the point itself, at once; where the body is held back, for one beside it.
        const V3 seen = at(clip[static_cast<size_t>(f.end)]) + (dot(goal, straight) > 0.99999f ? straight : goal) * std::max(far, 1.0f);
        changed |= length(seen - V3{look_at_[0], look_at_[1], look_at_[2]}) > 1e-3f;
        look_at_[0] = seen.x; look_at_[1] = seen.y; look_at_[2] = seen.z;
        V3 held = has_dir_ ? V3{dir_[0], dir_[1], dir_[2]} : within(looks, limits_);
        V3 axis;
        float angle = 0;
        if (turn_between(held, goal, axis, angle)) {
            const float part = std::min(1.0f, limits_.turn * seconds);
            held = part >= 1.0f ? goal : turned(held, axis, angle * part);
            unit(held);
            changed |= part > 0.0f;
            // A thousandth of a radian is a small part of a pixel.
            rest &= angle * (1 - part) < 1e-3f;
        }
        dir_[0] = held.x; dir_[1] = held.y; dir_[2] = held.z;
        has_dir_ = true;
    }
    if (in_use_.empty()) has_dir_ = false;
    moving_ = !rest;
    return changed;
}

void AimPose::settle(const Pose& clip, const float target[3], uint64_t asked) {
    advance(clip, target, asked, 1.0f);   // more than the ramp and the whole way take
}

void AimPose::apply(Pose& pose) const {
    if (in_use_.empty() || !has_dir_ || pose.size() != parents_.size()) return;
    // One turn for all settings in use, seen by the newest one's eyes (the game's settings all have
    // the same ones): so nothing dips while one takes over from another.
    const AimFit& eyes = fits_[static_cast<size_t>(in_use_.back().setting)];
    V3 looks = at(pose[static_cast<size_t>(eyes.sight)]) - at(pose[static_cast<size_t>(eyes.eye)]), axis;
    float angle = 0;
    if (!unit(looks) || !turn_between(within(looks, limits_), V3{dir_[0], dir_[1], dir_[2]}, axis, angle)) return turn_eyes(pose);
    std::vector<float> own(pose.size()), all(pose.size());
    for (const State::InUse& u : in_use_) {
        const std::vector<AimBone>& bones = doc_->aims[static_cast<size_t>(u.setting)].bones;
        // What a bone may not turn, the next one gets on top of its own share.
        float share = 0;
        for (size_t k = 0; k < bones.size(); ++k) {
            share += bones[k].weight * u.weight * strength_;
            const float turn = std::clamp(share * angle, -bones[k].clamp, bones[k].clamp);
            own[static_cast<size_t>(fits_[static_cast<size_t>(u.setting)].bones[k])] += turn;
            share -= turn / angle;
        }
    }
    // All turns are about one axis, so a joint has turned by the sum of those above it. Its place
    // swings with its parent; a parent comes before its children (composePose).
    const Pose before = pose;
    for (size_t i = 0; i < pose.size(); ++i) {
        const int p = parents_[i];
        const bool child = p >= 0 && static_cast<size_t>(p) < i;
        const float above = child ? all[static_cast<size_t>(p)] : 0.0f;
        all[i] = above + own[i];
        if (child) {
            const V3 from = at(before[i]) - at(before[static_cast<size_t>(p)]);
            const V3 moved = at(pose[static_cast<size_t>(p)]) - at(before[static_cast<size_t>(p)]);
            const V3 now = above != 0.0f ? at(pose[static_cast<size_t>(p)]) + turned(from, axis, above) : at(before[i]) + moved;
            pose[i].pos[0] = now.x; pose[i].pos[1] = now.y; pose[i].pos[2] = now.z;
        }
        if (all[i] == 0.0f) continue;
        for (int c = 0; c < 3; ++c) {   // the columns are the bone's axes
            const V3 v = turned({before[i].lin[c], before[i].lin[3 + c], before[i].lin[6 + c]}, axis, all[i]);
            pose[i].lin[c] = v.x; pose[i].lin[3 + c] = v.y; pose[i].lin[6 + c] = v.z;
        }
    }
    turn_eyes(pose);
}

// Both eyes make one turn: the left one's, seen from the middle between them. The bone's own axes: X to
// the side, -Y ahead, -Z up. What they may turn is an oval around straight ahead of the head as it is now.
void AimPose::turn_eyes(Pose& pose) const {
    if (eyes_[0] < 0 || eyes_[1] < 0) return;
    const PoseXform left = pose[static_cast<size_t>(eyes_[0])];
    const V3 middle = (at(left) + at(pose[static_cast<size_t>(eyes_[1])])) * 0.5f;
    V3 side = column(left, 0), ahead = column(left, 1) * -1.0f, up = column(left, 2) * -1.0f;
    V3 to = V3{look_at_[0], look_at_[1], look_at_[2]} - middle;
    if (!unit(side) || !unit(ahead) || !unit(up) || !unit(to)) return;
    const float x = dot(to, side), y = dot(to, up), a = std::tan(limits_.eye_side), b = std::tan(limits_.eye_up);
    if (const float r = std::hypot(b * x, a * y); r > 1e-9f) {
        V3 rim = ahead + side * (a * b / r * x) + up * (a * b / r * y);
        if (unit(rim) && dot(to, ahead) < dot(rim, ahead)) to = rim;
    }
    V3 axis;
    float angle = 0, weight = 0;
    if (!turn_between(ahead, to, axis, angle)) return;
    for (const State::InUse& u : in_use_) weight += u.weight;
    angle *= std::min(weight, 1.0f);
    for (const int eye : eyes_)
        for (int c = 0; c < 3; ++c) {
            PoseXform& e = pose[static_cast<size_t>(eye)];
            put_column(e, c, turned(column(e, c), axis, angle));
        }
}

PoseXform bind_pose(const float m[16]) {
    // `m` is row-major for row vectors: v' = v * L + t. Its inverse, for column vectors.
    const V3 a{m[0], m[1], m[2]}, b{m[4], m[5], m[6]}, c{m[8], m[9], m[10]};
    const V3 bc = cross(b, c), ca = cross(c, a), ab = cross(a, b);
    const float det = dot(a, bc);
    PoseXform out;
    if (!(std::fabs(det) > 1e-12f) || !std::isfinite(det)) return out;
    const float inv = 1.0f / det;
    // The columns of inverse(L) are the rows of a column vector's matrix.
    const V3 rows[3] = {bc * inv, ca * inv, ab * inv};
    const V3 t{m[12], m[13], m[14]};
    for (int r = 0; r < 3; ++r) {
        out.lin[r * 3] = rows[r].x;
        out.lin[r * 3 + 1] = rows[r].y;
        out.lin[r * 3 + 2] = rows[r].z;
        out.pos[r] = -dot(t, rows[r]);
    }
    return out;
}

} // namespace castlemist::extract
