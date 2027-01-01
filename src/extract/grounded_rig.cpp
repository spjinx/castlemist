/// @file
/// @brief castlemist/extract/grounded_rig.h.

#include "castlemist/extract/grounded_rig.h"

#include <cmath>
#include <utility>

#include "castlemist/extract/aim_pose.h"
#include "castlemist/native/gw2model.hpp"

namespace castlemist::extract {

void GroundedRig::set_rig(const RigProps& props, std::shared_ptr<const AimIkDoc> groups, const std::vector<castlemist::granny::PoseBone>& bones) {
    std::vector<uint64_t> joints;
    std::vector<int> parents;
    Pose rest;
    for (const castlemist::granny::PoseBone& b : bones) {
        joints.push_back(castlemist::model::tokenizeBoneName(b.name));
        parents.push_back(b.parent);
        rest.push_back(b.invWorld ? bind_pose(b.invWorld) : castlemist::granny::PoseXform{});
    }
    feet_.set_rig(props, std::move(groups), joints, std::move(parents), rest);
    loose_.clear();
    afloat_.clear();
    clip_ = -2;
}

bool off_the_ground(std::string_view n) {
    if (n.size() < 4) return false;
    if (n[1] == 'w') return n[2] == 'm' || n[2] == 't' || n[2] == 'c';
    if (n[1] != 'a' || n[2] != 'm') return false;
    // Other words begin so too: "hammer", "damage".
    for (const std::string_view does : {"jump", "fall", "idle", "evade", "walk", "run"})
        if (n.substr(3).starts_with(does)) return true;
    return false;
}

void GroundedRig::set_clips(const RigProps& props, const std::vector<uint64_t>& tokens, const std::vector<castlemist::granny::Anim>& clips) {
    loose_.clear();
    afloat_.clear();
    clip_ = -2;
    for (const castlemist::granny::Anim& c : clips) afloat_.push_back(off_the_ground(c.name));
    if (!feet_.chains()) return;
    for (const uint64_t t : tokens) {
        const auto it = props.clip_chains.find(t);
        loose_.push_back(it != props.clip_chains.end() ? !it->second : !props.chains);
    }
}

bool GroundedRig::step(const Pose& pose, int clip, float time, bool playing, float seconds, bool pinned) {
    if (!on()) {
        const bool was = feet_.active();
        feet_.release();
        clip_ = -2;
        return was;
    }
    // Another clip, or the playhead was put elsewhere. A clip that starts over is neither.
    const bool jumped = clip != clip_ || (!playing && std::fabs(time - time_) > 0.2f) || (pinned && (time != time_ || !(ground_ == seen_)));
    clip_ = clip;
    time_ = time;
    seen_ = ground_;
    const bool chains = clip < 0 || static_cast<size_t>(clip) >= loose_.size() || !loose_[static_cast<size_t>(clip)];
    const bool feet = clip < 0 || static_cast<size_t>(clip) >= afloat_.size() || !afloat_[static_cast<size_t>(clip)];
    return feet_.advance(pose, [this](float x, float y) { return ground_.at(x, y); }, pinned ? 0.0f : seconds, jumped, chains, feet);
}

} // namespace castlemist::extract
