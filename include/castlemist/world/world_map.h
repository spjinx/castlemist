/// @file
/// @brief Reads the game's world map (format/world_map.h) out of an open archive, and draws a
///        piece of one floor without a window.
/// @ingroup world
#pragma once

#include "castlemist/format/world_map.h"
#include "castlemist/native/gw2dat.h"

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

namespace castlemist::world {

/// @brief Every floor, its maps, insides and markers, with their names. Reads and unpacks all content
///        packs (some 300 MB, a second or two) on @p threads threads, so call it on a worker.
/// @param stop asked between packs and text files; true gives up and returns nothing.
castlemist::format::WorldMap read_world_map(Gw2Dat& dat, unsigned threads, const std::function<bool()>& stop = {});

/// One shape of a map file's `area` chunk: where a floor or a building is, in the map's own space.
struct MapAreaShape {
    uint64_t token = 0;
    int32_t floor = 0;   ///< of the world map; may be below zero
    uint32_t flags = 0;
    float low = 0, high = 0;   ///< from the ground of the shape to its top, up is larger
    std::vector<std::array<float, 2>> outline;
};
/// The shapes of map file @p map_file; empty when it has none, or the struct file is missing.
std::vector<MapAreaShape> read_map_areas(Gw2Dat& dat, uint32_t map_file);

} // namespace castlemist::world
