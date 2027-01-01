/// @file
/// @brief PathFigure: what a creature plays while it goes along a path on a map (castlemist/world/path_follower.h).
/// @ingroup ripper
///
/// The game's animation machine of the creature picks the clips, as in the Movement player
/// (castlemist/ripper/move_state.h). A model without one plays its own clips for standing, walking and running,
/// found by their names; that is ours. Nothing here moves the body.

#pragma once

#include "castlemist/extract/model_types.h"
#include "castlemist/extract/rig_props.h"
#include "castlemist/ripper/move_data.h"
#include "castlemist/ripper/move_state.h"
#include "castlemist/world/path_follower.h"

#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::ripper {

/// The state of @p machine for what the creature is doing.
std::string path_state(const castlemist::model::AnimMachine& machine, const GaitLimits& gaits, const castlemist::world::PathNow& now);

/// The places of the clips a model without a machine stands, walks and runs with, by their names; -1 = none.
struct NamedMoves {
    int stand = -1, walk = -1, run = -1;
    bool goes() const { return walk >= 0 || run >= 0; }
};
NamedMoves named_moves(const std::vector<uint64_t>& clip_tokens);
/// A machine made of them. MoveModel::error says so when the model has none of the three.
MoveModel named_move_model(const ModelPreview& model);

/// Whether it has something to walk or run with: tried out, as a machine can name clips the model lacks.
bool can_go(const MoveSetup& setup);

class PathFigure {
public:
    /// @p tilt: how far the body tilts with the ground, the model's own (RigProps::tilts).
    PathFigure(MoveSetup setup, const castlemist::extract::RigProps& tilt, uint32_t seed = 1)
        : runner_(std::move(setup), seed), ahead_(tilt.tilts ? tilt.tilt_ahead : 0), back_(tilt.tilts ? tilt.tilt_back : 0), side_(tilt.tilts ? tilt.tilt_side : 0) {}

    /// @p seconds pass; @p came: what the follower said of them.
    void step(const castlemist::world::PathNow& now, const castlemist::world::PathStep& came, float seconds);

    const MoveRunner& runner() const { return runner_; }
    /// Nose up and left side down, degrees.
    float pitch() const { return runner_.pitch() + pitch_; }
    float roll() const { return runner_.roll() + roll_; }

private:
    MoveRunner runner_;
    float ahead_, back_, side_;
    float pitch_ = 0, roll_ = 0;
    bool started_ = false;
};

}  // namespace castlemist::ripper
