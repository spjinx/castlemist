/// @file
/// @brief TravelFigure: what a body or a mount plays while it gets around on a map, from what the
///        traveler (castlemist/world/travel.h) says it is doing.
/// @ingroup ripper
///
/// The game's animation machine picks the clips, as in the Movement player
/// (castlemist/ripper/move_state.h). What a mount does by a skill (a leap, a dash, a glide) is in no
/// machine: there a clip of the model is named here, and which one is ours, by its name
/// (docs/research/gw2-engine-riding-and-gear.md). Nothing here moves the body.

#pragma once

#include "castlemist/ripper/move_state.h"
#include "castlemist/world/travel.h"

#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::ripper {

/// Puts a state "Own <word>" (doing_name) into @p machine for each move of @p ride of its own that
/// @p clips, the names of all clips of the model, have one for.
void add_own_moves(castlemist::model::AnimMachine& machine, castlemist::world::Ride ride, const std::vector<uint64_t>& clips);
/// The names of the clips add_own_moves looks for, best first: "ummglide f". Empty: the machine's own state.
std::vector<const char*> own_move_clips(castlemist::world::Ride ride, castlemist::world::Doing doing);

/// @brief The state for what is going on. @p way: where it goes, from where it looks; @p moving: a key for it is down
///        (a glider leans with the keys, and in the water a body that drifts is still).
std::string travel_state(const castlemist::model::AnimMachine& machine, const GaitLimits& gaits,
                         const castlemist::world::TravelNow& now, MoveDir way, bool moving);

/// Which clips play and how the body stands. One for each body: the rider's mount, or the walker.
class TravelFigure {
public:
    explicit TravelFigure(MoveSetup setup, uint32_t seed = 1) : runner_(std::move(setup), seed) {}

    /// @p seconds pass; @p mover and @p slope: Traveler::mover(), Traveler::slope().
    void step(const castlemist::world::TravelNow& now, const castlemist::world::TravelInput& in,
              const castlemist::world::MountMover* mover, float slope, float seconds);

    const MoveRunner& runner() const { return runner_; }
    /// Where the figure looks, degrees in the plane as TravelNow::heading. A state's own turn comes on top.
    float facing() const { return facing_; }
    /// Nose up and left side down, degrees, all together.
    float pitch() const { return runner_.pitch() + pitch_; }
    float roll() const { return runner_.roll() + roll_; }

private:
    MoveRunner runner_;
    MoveDir way_ = MoveDir::Forward;
    bool started_ = false, air_ = false;
    float facing_ = 0, pitch_ = 0, roll_ = 0, slope_ = 0;
    float top_ = 0;                       // how high it was since it left the ground
    castlemist::world::Ride ride_ = castlemist::world::Ride::Foot;
};

}  // namespace castlemist::ripper
