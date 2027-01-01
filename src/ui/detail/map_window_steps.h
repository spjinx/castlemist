/// @file
/// @brief The dust and the prints under the walker's and the mounts' feet in the Map window, by the kind of ground.
///
/// They come at the clips' own marks (castlemist/extract/trail.h) and stay on the map.
///
/// @warning Not a public header -- internal to `src/ui/`.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "castlemist/extract/ride_trail.h"
#include "castlemist/extract/trail.h"
#include "castlemist/render/world_footsteps.h"
#include "detail/model_textures.h"

struct Gw2Dat;

namespace castlemist::ui {

/// @brief What a kind of the map's ground (world/ground_kinds.h) does under a foot: "dirt", "sand", ...; most do nothing.
castlemist::extract::StepGround dust_ground(const std::string& ground_code);
/// @brief The same in water: the feet are @p deep under it, the body is @p tall. @p ground when there is none.
castlemist::extract::StepGround wet_ground(castlemist::extract::StepGround ground, float deep, float tall);

/// @brief All a body's steps can leave, ready for the card. Never changes.
struct StepSet {
    std::shared_ptr<const castlemist::extract::WornLive> live;
    std::vector<std::shared_ptr<const castlemist::render::StageEffect>> effects;   ///< by those of `live`; null: nothing to draw
    std::shared_ptr<const ModelPreview> picture;                                   ///< of a print
    ModelTextures textures;                                                        ///< their own, numbered
};
/// @brief Reads it, on any thread, with the content map held by the caller. Null when the body leaves nothing.
/// @param race  "HumanMale"
/// @param next  the next free number for a texture, moved on
std::shared_ptr<const StepSet> read_steps(std::shared_ptr<Gw2Dat> dat, const std::string& race, const std::vector<castlemist::granny::PoseBone>& bones,
                                          uint32_t& next, int most);

class MapWinSteps {
public:
    void set(std::shared_ptr<const StepSet> set);
    bool on() const { return set_ != nullptr; }
    void step(const castlemist::extract::Trail::Now& now) { trail_.step(now); }
    /// What lies there goes: the walker is somewhere else.
    void clear();
    /// What lies there now, for WorldView::show_steps.
    void add_to(castlemist::render::WorldFootsteps& out) const;

private:
    std::shared_ptr<const StepSet> set_;
    castlemist::extract::Trail trail_;
};

/// @brief The same of a mount, which has its own list for it (castlemist/extract/ride_trail.h).
struct RideStepSet {
    std::shared_ptr<const castlemist::extract::RideLive> live;
    std::vector<std::shared_ptr<const castlemist::render::StageEffect>> effects;   ///< by those of live->live
    std::shared_ptr<const ModelPreview> picture;                                   ///< of the prints
    ModelTextures textures;
    uint32_t from = 0, to = 0;                                                     ///< their numbers, up to but without `to`
};
std::shared_ptr<const RideStepSet> read_ride_steps(Gw2Dat& dat, const castlemist::extract::RideMarks& marks, const std::vector<castlemist::granny::PoseBone>& bones,
                                                   const std::vector<uint64_t>& clips, uint32_t& next, int most);

class MapWinRideSteps {
public:
    void set(std::shared_ptr<const RideStepSet> set);
    bool on() const { return set_ != nullptr; }
    const RideStepSet* what() const { return set_.get(); }
    void step(const castlemist::extract::RideTrail::Now& now) { trail_.step(now); }
    void rest(double seconds) { trail_.rest(seconds); }
    void clear() { trail_.clear(); }
    void add_to(castlemist::render::WorldFootsteps& out) const;

private:
    std::shared_ptr<const RideStepSet> set_;
    castlemist::extract::RideTrail trail_;
};

}   // namespace castlemist::ui
