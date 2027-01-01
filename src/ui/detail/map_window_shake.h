/// @file
/// @brief The view that shakes for the walker of the Map window, with what goes on near it.
///
/// What shakes there: the siege turtle, as it lands after its hop and as it gets into deep water and out.
/// The other effects of the game that shake the view are started by its server, so a map shows none.
/// docs/research/gw2-engine-cameras.md, chapter 3.
///
/// @warning Not a public header -- internal to `src/ui/`.

#pragma once

#include "castlemist/skillfx/body_look.h"
#include "castlemist/world/travel.h"

#include <array>
#include <cstdint>
#include <vector>

namespace castlemist::ui {

/// @brief The push of the view the siege turtle gives, as its effect has it.
castlemist::skillfx::CameraShake turtle_shake();

/// @brief The shakes near one walker.
class WalkShake {
public:
    bool on = false;   ///< the user's switch
    /// @p seconds pass; @p now: where the walker is and how often its mount has shaken the view.
    /// True while the picture moves by itself.
    bool step(const castlemist::world::TravelNow& now, double seconds);
    /// An effect at @p at (map space) shakes the view from now on.
    void start(const castlemist::skillfx::CameraShake& shake, const float at[3]);
    /// How far the eye goes to the side and up, inches.
    std::array<float, 2> eye() const { return eye_; }
    void clear();

private:
    struct One {
        castlemist::skillfx::CameraShake shake;
        std::array<float, 3> at{};
        double age = 0;
        uint32_t seed = 0;
    };
    std::vector<One> going_;
    double time_ = 0;
    uint32_t count_ = 0, seen_ = 0;
    castlemist::world::Ride ride_ = castlemist::world::Ride::Foot;
    std::array<float, 2> eye_{};
};

}  // namespace castlemist::ui
