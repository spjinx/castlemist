/// @file
/// @brief The Map window under water: where the game has water, and the light and the haze of the env chunk's third slot
///        (docs/research/gw2-day-night.md, "Under water").
///
/// The client asks its collision data for the water's height at the camera, every frame. The camera is under water when
/// it is below that height, and then slot 2 of light, haze, filter and water is used, at once and whole. No Direct3D.
///
/// @warning Not a public header -- internal to `src/render/` (and its tests).

#pragma once

#include <vector>

#include "castlemist/native/gw2model.hpp"
#include "castlemist/world/water_body.h"
#include "castlemist/world/world_scene.h"

#include "world_filter.h"

namespace castlemist::render {

using WorldWaterBody = castlemist::world::WaterBody;

/// @brief What the env chunk's `nightMods` byte @p which leaves of a value under water at day weight @p day (1 by day).
///        0: the lights, 1: the glow, 2: the haze's colours. A block without the byte leaves all.
float night_water_factor(const std::vector<uint8_t>& mods, size_t which, float day);

/// @brief Slot 2's light @p l at day weight @p day.
castlemist::model::Extractor::MapEnvLight under_water_light(castlemist::model::Extractor::MapEnvLight l,
                                                            const std::vector<uint8_t>& mods, float day);
/// @brief Slot 2's haze @p h at day weight @p day.
castlemist::model::Extractor::MapHaze under_water_haze(castlemist::model::Extractor::MapHaze h,
                                                       const std::vector<uint8_t>& mods, float day);

/// @brief The third slot of the blocks @p parts (env_parts) of @p sky, mixed by their weights: a zone without a light of
///        its own has the map's. `present` false: nothing there has one.
castlemist::model::Extractor::MapEnvLight under_water_light(const castlemist::model::Extractor::MapSky& sky,
                                                            const std::vector<EnvPart>& parts, float day);
/// @brief The same for the haze, into @p out. @return false: nothing there has one.
bool under_water_haze(const castlemist::model::Extractor::MapSky& sky, const std::vector<EnvPart>& parts, float day,
                      castlemist::model::Extractor::MapHaze& out);

} // namespace castlemist::render
