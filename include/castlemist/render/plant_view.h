/// @file
/// @brief Plants of a model on show sway in a light wind, and its effects feel it, by the game's own formulas (docs/research/gw2-plant-wind.md).
///
/// Only how the open model is drawn in a window changes, in the looks with its materials: Materials, Shader and
/// Game 1:1. Pictures that are saved or listed, exports, bounds and clicks keep the plant as it is stored, and so
/// does everything worn.
/// @ingroup render

#pragma once

#include "castlemist/fx/fx_math.h"
#include "castlemist/world/map_wind.h"

namespace castlemist::render {

/// The light wind: number by number the middle one of the 230 maps of the game (of 289) where a wind blows by day in
/// their ordinary weather: 3.2 m/s with gusts of up to 4.4 m/s on top. Only the way it blows is ours: across the view
/// a model opens in.
inline constexpr castlemist::world::WindNumbers kLightWind = {
    45.0f, 0.0f, 36 / 256.0f, 125.0f, 171.875f, 55 * 10 / 256.0f, 1.0f};   // the bytes: 36, 16, 22, 55, 128
/// Where a swaying plant stands on its map, all three as the game's shaders read them: they take the plant's own
/// moment from the sum. The same for every plant and however the view is turned, and far below the sea's level.
inline constexpr float kPlantPlace[3] = {0.0f, 0.0f, -9950.0f};

/// One switch for every view of a single model. On at first. UI thread.
void set_plants_in_wind(bool on);
bool plants_in_wind();
/// The model on show has a material that sways.
bool has_plants();
/// The model on show has an effect that goes by the wind.
bool has_windy_effects();
/// The light wind for the effects of a single model at @p seconds of their clock, in the model's space (fxsim::Sim::set_wind);
/// 0 with the switch off.
fx::Vec3 effects_wind(double seconds);

} // namespace castlemist::render
