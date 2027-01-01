/// @file
/// @brief What the ground of a map is made of (docs/research/gw2-engine-legs-and-collision.md section 4.1):
///        each hull triangle names a row of the map's `surf` chunk. Here a row becomes a name and a colour.
/// @ingroup world
#pragma once

#include "castlemist/world/world_scene.h"

#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::world {

/// @brief One kind of ground.
struct GroundKind {
    std::string code;           ///< as the game writes it: "icesliding"; "none" also for a triangle that names no row
    std::string name;           ///< to read: "Sliding ice"
    std::string note;           ///< what is special about it; "" for most
    uint32_t color = 0;         ///< 0xRRGGBB. All kinds stay apart for colour-blind eyes too (a test checks it)
    bool stands_out = false;    ///< it slides, likely hurts, or steers the path finder: drawn with stripes too
};

/// @brief The kind of a name of the game. A name this version does not know: itself, in grey.
GroundKind ground_kind(const std::string& code);
/// @brief Every kind with a colour of its own.
const std::vector<GroundKind>& known_ground_kinds();

/// @brief The kinds of one map.
struct GroundTable {
    std::vector<GroundKind> kinds;          ///< each once, the ones that stand out first; never empty
    std::vector<uint8_t> of_row;            ///< place in `kinds` for each row of MapExtras::surfaces' attributes
    uint8_t none = 0;                       ///< place of "none"
    uint8_t of(uint16_t surface) const { return surface < of_row.size() ? of_row[surface] : none; }
};
GroundTable ground_table(const WorldScene& scene);

/// @brief The surface of triangle @p k of @p m (by its place in `indices`); kNoSurface = not said.
inline uint16_t triangle_surface(const CollisionMesh& m, size_t k) {
    return m.surfaces.size() == 1 ? m.surfaces[0] : k < m.surfaces.size() ? m.surfaces[k] : kNoSurface;
}

/// @brief A wall you can not see: the hulls of the `obsModels` list.
inline bool is_unseen_wall(const CollisionInstance& i) { return i.group == "obs"; }

/// @brief How many placed collision triangles there are of each kind of @p t (same places). The walls you
///        can not see do not count. @p away: 1 for an instance that is not on the map now; null = all are.
std::vector<uint64_t> count_ground(const WorldScene& scene, const GroundTable& t, const std::vector<uint8_t>* away = nullptr);

/// @brief How many walls you can not see the map has, and their triangles.
struct UnseenWalls { uint32_t walls = 0; uint64_t triangles = 0; };
UnseenWalls count_unseen_walls(const WorldScene& scene);

} // namespace castlemist::world
