/// @file
/// @brief The places a spectator of a PvP match looks from, and the map each stands on.
/// @ingroup format
///
/// Content objects of type 334: +0x28 the eye and +0x30 what it looks at, each a type 257 object with its
/// point at +0x48. No object names their map. Each arena has them in a content folder of its own, and what
/// they look at lies on the ground of one map alone: docs/research/gw2-engine-cameras.md, chapter 8.

#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

namespace castlemist::cntc { struct Pack; }

namespace castlemist::format {

struct MapView {
    uint32_t map_id = 0;
    float eye[3] = {}, at[3] = {};   ///< map space (up = -Z)
};

/// The map whose views lie in the content folder @p folder ("lAGe9"); 0 for a folder without a known map.
uint32_t view_folder_map(std::string_view folder);
/// The views of one pack whose map is known, in the pack's order.
std::vector<MapView> views_of_pack(const castlemist::cntc::Pack& pack);
/// The packs' views together, by map, each place once.
std::vector<MapView> join_views(std::vector<std::vector<MapView>> packs);

}  // namespace castlemist::format
