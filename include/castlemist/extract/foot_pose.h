/// @file
/// @brief Puts the feet of a posed rig on the ground the way the game does it: first the hips go down
///        or up for the lowest foot, then each leg bends to its own ground and the sole lies down on
///        it (docs/research/gw2-engine-legs-and-collision.md, 2.2 to 2.6).
/// @ingroup extract
///
/// Pure: no clock, no renderer, no map. It is told how high the ground is by a function. A view calls
/// advance() once a frame, then apply() on every pose it makes of that frame, before the turn to the
/// camera, and apply_chains() after it. On flat ground, and off, all of them leave the pose as it is.

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include "castlemist/extract/aim_ik.h"
#include "castlemist/extract/rig_props.h"
#include "castlemist/native/granny_pose.hpp"

namespace castlemist::extract {

/// The ground under one place.
struct GroundAt {
    bool there = false;
    float height = 0;                  ///< above the model's own ground (its z = 0)
    float normal[3] = {0, 0, -1};      ///< away from the ground, model space (up is -Z)
};
/// The ground at @p x, @p y of the model's space.
using GroundFn = std::function<GroundAt(float x, float y)>;
/// The same where there can be several, one over the other: the first one below, from @p over above the model's own
/// ground to @p under below it.
using GroundRayFn = std::function<GroundAt(float x, float y, float over, float under)>;

/// A made-up ground for a viewer: a slope through the model's origin, and a step under its left foot.
struct SlopedGround {
    bool on = false;
    float slope = 0;   ///< degrees
    float turn = 0;    ///< degrees: 0 = uphill ahead of the model, 90 = to its left
    float step = 0;    ///< how much higher it is on the model's left side, in units
    bool operator==(const SlopedGround&) const = default;

    static constexpr float kSteepest = 45.0f, kHighestStep = 20.0f;
    float height(float x, float y) const;
    GroundAt at(float x, float y) const;
};

/// The game's numbers. Units and seconds.
struct FootLimits {
    float smooth = 0.1f;            ///< the part of the way left after a tenth of a second
    float sole = 0.61086524f;       ///< the most a sole turns: 35 degrees
    float ray = 1.2799417f;         ///< tan 52 degrees: how far under and over the foot the ground is looked for
    float bend_from = 0.1f;         ///< a leg this near to straight bends a little more than it has to ...
    float bend_part = 0.9f;         ///< ... so the knee does not jump
};

class FootPose {
public:
    using Pose = std::vector<castlemist::granny::PoseXform>;

    /// The rig on show: token64 and parent of each joint, and its rest pose (bind_pose()).
    /// @p groups holds the chain groups; it may be null.
    void set_rig(const RigProps& props, std::shared_ptr<const AimIkDoc> groups, const std::vector<uint64_t>& joints,
                 std::vector<int> parents, const Pose& rest);
    void clear() { *this = FootPose{}; }

    /// The game puts this rig's feet on the ground: two feet, or a group of leg chains.
    bool can_stand() const { return !legs_.empty() || !chains_.empty(); }
    size_t legs() const { return legs_.size(); }
    size_t chains() const { return chains_.size(); }

    /// One frame on: @p clip is the pose without this, @p seconds since the last frame. @p at_once: no
    /// way in between (another clip, a jump in time, the first frame). @p chains: the clip lets the
    /// chains reach for the ground. @p feet: the body stands on it; false in water and in the air. True
    /// when something moved.
    bool advance(const Pose& clip, const GroundRayFn& ground, float seconds, bool at_once = false, bool chains = true, bool feet = true);
    bool advance(const Pose& clip, const GroundFn& ground, float seconds, bool at_once = false, bool chains = true, bool feet = true);
    /// The feet are let go: at once, as in the game.
    void release();
    void release_feet();                       ///< the same, but the chains go on
    bool moving() const { return moving_; }    ///< not at rest yet: the view should go on drawing
    bool active() const { return feet_active_ || chains_active_; }
    void apply(Pose& pose) const;              ///< the hips, the two legs and the soles
    void apply_chains(Pose& pose) const;       ///< the legs of a creature with more than two

    /// How far the hips are moved now, up.
    float hips() const { return -hips_; }

private:
    /// Three bones from the hip down, and which of them each joint of the rig hangs on (-1: none).
    struct Limb {
        int foot = -1, knee = -1, hip = -1;
        std::vector<int8_t> hangs_on;
    };
    struct Leg : Limb {
        float hinge[3] = {0, 0, 1};    ///< the knee bone's own axis it bends about
        float rest = 0;                ///< the ankle's height in the rest pose
        bool ground = false;           ///< there is some under it
        float need = 0;                ///< how much deeper the ground is than the model's own
        float left = 0;                ///< what the hips do not make up for
        float sole[3] = {0, 0, 0};     ///< the turn of the sole: axis x angle
    };
    struct Chain : Limb {
        float speed = 0, bend_from = 0, bend_part = 0;
        bool keep_sole = false;
        float need = 0;
    };
    bool limb(Limb& out, int foot, int knee, int hip, const std::vector<int>& parents) const;

    FootLimits limits_;
    size_t joints_ = 0;
    std::vector<Leg> legs_;            // none, or two
    std::vector<Chain> chains_;
    float hips_ = 0;                   // down
    bool fresh_ = true, moving_ = false, feet_active_ = false, chains_active_ = false;
};

} // namespace castlemist::extract
