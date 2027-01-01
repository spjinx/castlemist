/// @file
/// @brief The Map window's light, haze and sky above water where the camera is: the map's own block and the zones
///        there, mixed by env_parts' weights (docs/research/gw2-day-night.md, gw2-sky.md); and the second blocks
///        that the game can lay over its zones.
///
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include <vector>

#include "castlemist/native/gw2model.hpp"
#include "castlemist/render/world_sky_live.h"
#include "castlemist/world/map_wind.h"

#include "world_filter.h"

namespace castlemist::render {

/// @brief The light of the blocks @p parts (env_parts) of @p sky at day weight @p day (world_day_weight): each light's
///        colour, strength and direction angles summed by weight, as mix_env_light does for day and night. A zone
///        without a light of its own has the map's. `present` false: nothing there has one.
castlemist::model::Extractor::MapEnvLight place_light(const castlemist::model::Extractor::MapSky& sky,
                                                      const std::vector<EnvPart>& parts, float day);
/// @brief The same for the haze, into @p out. @return false: nothing there has one.
bool place_haze(const castlemist::model::Extractor::MapSky& sky, const std::vector<EnvPart>& parts, float day,
                castlemist::model::Extractor::MapHaze& out);

/// @brief The wind's numbers there: one wind for the whole picture, as in the client. A zone without a wind of its own
///        has the map's; a block without any is still.
castlemist::world::WindNumbers place_wind(const castlemist::model::Extractor::MapSky& sky, const std::vector<EnvPart>& parts,
                                          float day);

/// @brief The sky there. A block without sky numbers, cards or clouds of its own has the map's; one with an empty list
///        of its own shows none. @p have: the picture sets that are ready; a block whose set is missing shows the other.
SkyPlace place_sky(const castlemist::model::Extractor::MapSky& sky, const std::vector<EnvPart>& parts, float day,
                   const std::array<bool, 4>& have);

/// @brief Whether a zone of @p sky names a second block (MapEnvZone::bindTarget) that would change something. The game
///        lays it over the zone while something is going on there: a storm, a battle. Its files do not say when.
bool has_second_weather(const castlemist::model::Extractor::MapSky& sky);
/// @brief @p sky with every such block laid over its zone, as the client does it: part by part (light, haze, filter,
///        wind, sky numbers, cards, clouds, particles), where the second block has that part; and that block's own second one
///        over it in turn (0x140c6d1b0, 0x140c6c8f0). The zones keep their number, place and weight.
castlemist::model::Extractor::MapSky with_second_weather(const castlemist::model::Extractor::MapSky& sky);

} // namespace castlemist::render
