/// @file
/// @brief The feet of one view's model (foot_pose.h) and the ground they stand on, from one frame to the
///        next. The model renderer and Game 1:1 keep one each.
/// @ingroup extract

#pragma once

#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

#include "castlemist/extract/foot_pose.h"
#include "castlemist/native/granny_anim.hpp"

namespace castlemist::extract {

/// A clip of swimming, jumping or falling, by its name: the stance's letter, then `a` for air or `w` for
/// water, then `m` for moves ("uwmswim   f", "uamfall").
bool off_the_ground(std::string_view clip);

class GroundedRig {
public:
    using Pose = FootPose::Pose;

    /// Another model; the ground stays. @p bones in the skeleton's order, with their inverse bind.
    void set_rig(const RigProps& props, std::shared_ptr<const AimIkDoc> groups, const std::vector<castlemist::granny::PoseBone>& bones);
    /// The clips the view plays now, with their token64: some let a creature's legs hang loose, and
    /// nobody stands in a clip off_the_ground().
    void set_clips(const RigProps& props, const std::vector<uint64_t>& tokens, const std::vector<castlemist::granny::Anim>& clips);

    void set_ground(const SlopedGround& ground) { ground_ = ground; }
    const SlopedGround& ground() const { return ground_; }
    bool can_stand() const { return feet_.can_stand(); }
    bool on() const { return ground_.on && feet_.can_stand(); }
    bool active() const { return feet_.active(); }
    bool moving() const { return feet_.moving(); }

    /// One frame on: @p pose as clip @p clip (-1: none) has it at @p time, @p seconds after the last
    /// frame. @p pinned: the view's clock stands still, so a frame that differs shows it done. True when
    /// something moved.
    bool step(const Pose& pose, int clip, float time, bool playing, float seconds, bool pinned);
    void apply(Pose& pose) const { feet_.apply(pose); }                ///< before the turn to the camera
    void apply_chains(Pose& pose) const { feet_.apply_chains(pose); }  ///< after it

private:
    FootPose feet_;
    SlopedGround ground_, seen_;
    std::vector<char> loose_, afloat_;   // one a clip
    int clip_ = -2;
    float time_ = 0;
};

} // namespace castlemist::extract
