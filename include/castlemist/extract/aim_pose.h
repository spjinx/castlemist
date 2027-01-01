/// @file
/// @brief Turns a posed rig toward a point the way the game does it: the clip's pose stays, and
///        the spine, neck and head add their share of the turn (docs/research/gw2-aim-ik.md), and the
///        eyes the rest, as far as they can.
/// @ingroup extract
///
/// Pure: no clock, no renderer. A view calls advance() once a frame, then apply() on every pose
/// it makes of that frame. Off and settled, both leave everything as it is.

#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "castlemist/extract/aim_ik.h"
#include "castlemist/native/granny_pose.hpp"

namespace castlemist::extract {

/// How far and how fast, as the client's code has it (it does not read the file's own frustum,
/// which is wider). Radians and seconds.
struct AimLimits {
    float side = 1.3091017f;       ///< 75 degrees to each side of straight ahead
    float up = 0.5237035f;         ///< 30 degrees up and down
    float fade_from = 1.3351769f;  ///< past this angle to the side the target is let go ...
    float fade_to = 2.0944998f;    ///< ... and past this one the character looks straight ahead
    float turn = 6.0f;             ///< the part of the way left that is made in a second
    float ramp = 4.0f;             ///< how fast a setting comes in and goes out, per second
    float eye_side = 0.52359878f;  ///< the eyes: 30 degrees to each side ...
    float eye_up = 0.17453293f;    ///< ... and 10 up and down
};

class AimPose {
public:
    using Pose = std::vector<castlemist::granny::PoseXform>;

    /// The rig on show: token64 and parent of each joint. @p doc may be null.
    void set_rig(std::shared_ptr<const AimIkDoc> doc, const std::vector<uint64_t>& joints, std::vector<int> parents);

    /// A setting fits this rig and turns its head.
    bool can_aim() const { return fallback_ >= 0; }
    /// The setting for a clip that asks for @p asked (token64; 0: it asks for none). A clip that
    /// asks for one without bones ("disabled") gets none; an unknown one, the rig's own ("idle",
    /// or what fits it). -1: none.
    int setting(uint64_t asked) const;
    const AimConfig* config(int setting) const;

    /// How much of the turn the body makes, 0 to 1. In the game a character that has someone picked as its
    /// target turns all the way (1), and with nobody picked the player's own settles at 0.7. The eyes
    /// always go all the way.
    static constexpr float kNobodyPicked = 0.7f;
    void set_strength(float strength) { strength_ = strength; }

    void set_on(bool on) { on_ = on; }
    bool on() const { return on_; }

    /// One frame on: @p clip is the pose without the turn, @p target a point in the same (model)
    /// space, @p asked the clip's setting. True when something moved.
    bool advance(const Pose& clip, const float target[3], uint64_t asked, float seconds);
    /// The same with no way in between: where it would come to rest.
    void settle(const Pose& clip, const float target[3], uint64_t asked);
    /// Not at rest yet: the view should go on drawing.
    bool moving() const { return moving_; }
    /// The pose is changed at all.
    bool active() const { return !in_use_.empty(); }
    /// Adds the turn to @p pose.
    void apply(Pose& pose) const;

    /// What moves, without the rig: a picture keeps the one it began with.
    struct State {
        struct InUse { int setting = -1; float weight = 0; };
        std::vector<InUse> in_use;
        float dir[3] = {0, 0, 0}, look_at[3] = {0, 0, 0};
        bool has_dir = false, moving = false;
    };
    State state() const { return {in_use_, {dir_[0], dir_[1], dir_[2]}, {look_at_[0], look_at_[1], look_at_[2]}, has_dir_, moving_}; }
    void set_state(const State& s);

private:
    void turn_eyes(Pose& pose) const;

    AimLimits limits_;
    float strength_ = kNobodyPicked;
    int eyes_[2] = {-1, -1};            // `eyel` and `eyer`; -1: the rig has none
    std::shared_ptr<const AimIkDoc> doc_;
    std::vector<int> parents_;
    std::vector<AimFit> fits_;          // one a setting of doc_
    int fallback_ = -1;
    bool on_ = false;
    std::vector<State::InUse> in_use_;  // the one asked for, and those on their way out
    float dir_[3] = {0, 0, 0};          // where it looks now, model space
    float look_at_[3] = {0, 0, 0};      // the point the eyes go for
    bool has_dir_ = false, moving_ = false;
};

/// The rest pose from each joint's bind matrix (`invWorld`): what the skin was made on.
castlemist::granny::PoseXform bind_pose(const float inverse_world[16]);

} // namespace castlemist::extract
