/// @file
/// @brief CollisionIndex: map-space collision and terrain triangles in an XY
///        grid, with ray casts (the basis of walking and picking on a map).
/// @ingroup world
#pragma once

#include "castlemist/world/world_scene.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace castlemist::world {

/// @brief Which triangle set a ray hit.
enum class HitSource : uint8_t { Collision = 1, Terrain = 2 };

/// @brief Bit mask selecting triangle sets for a query.
enum HitMask : uint8_t { kHitCollision = 1, kHitTerrain = 2, kHitAll = 3 };

/// @brief The nearest ray hit.
struct RayHit {
    float t = 0;                    ///< distance along the (normalised) ray
    float point[3]{};               ///< hit position, map space
    float normal[3]{};              ///< unit geometric normal, facing the ray origin
    HitSource source = HitSource::Collision;
    uint16_t surface = kNoSurface;  ///< what a collision triangle is made of (CollisionMesh::surfaces)
    uint32_t thing = 0;             ///< which thing was hit (CollisionIndex::thing)
};

/// @brief Triangles of a map in map space (+X east, +Y north, up = -Z), bucketed
///        into a uniform XY grid.
class CollisionIndex {
public:
    /// @brief Collision instances (transformed by `instance.world`) and, if
    ///        `includeTerrain`, two triangles per terrain sample quad.
    static CollisionIndex build(const WorldScene& scene, bool includeTerrain);

    /// @brief Build from raw map-space triangles (9 floats each), for tests and tools.
    ///        @p things: thing() of each; without it all collision is one and all terrain another.
    static CollisionIndex from_triangles(const std::vector<float>& collisionTris,
                                         const std::vector<float>& terrainTris,
                                         const std::vector<uint32_t>& things = {});

    /// @brief Nearest hit within `maxT`; `dir` need not be unit (t is in units of the
    ///        normalised direction). Triangles are hit from both faces. @p through: things this one ray
    ///        goes through, by their number (1 = through), beside those hide_things put away.
    std::optional<RayHit> raycast(const float origin[3], const float dir[3], float maxT,
                                  uint8_t mask = kHitAll, const std::vector<uint8_t>* through = nullptr) const;

    /// @brief The triangles whose box meets the box @p lo..@p hi, each once.
    void triangles_in(const float lo[3], const float hi[3], std::vector<uint32_t>& out) const;
    /// @brief The 9 floats of one of them.
    const float* triangle(uint32_t i) const { return &tris_[static_cast<size_t>(i) * 9]; }
    /// @brief Which thing it is part of: one prop or one terrain chunk has one number.
    uint32_t thing(uint32_t i) const { return i < things_.size() ? things_[i] : i < collisionCount_ ? 0 : 1; }

    /// @brief Things no query finds from now on, by their number (1 = away): a prop that is not on the map
    ///        now. Nothing is built again. Do not call it while another thread asks.
    void hide_things(std::vector<uint8_t> away) { away_ = std::move(away); }

    size_t triangle_count(uint8_t mask = kHitAll) const;
    bool empty() const { return triangle_count() == 0; }

    /// @brief Axis-aligned bounds of all triangles (zeros when empty).
    void bounds(float lo[3], float hi[3]) const;

private:
    std::vector<float> tris_;           ///< collision triangles first, then terrain; 9 floats each
    size_t collisionCount_ = 0;         ///< triangles in the collision set
    std::vector<uint16_t> surfaces_;    ///< per collision triangle; empty from raw triangles
    std::vector<uint32_t> things_;      ///< per triangle; empty from raw triangles without numbers
    std::vector<uint8_t> away_;         ///< per thing: 1 = no query finds it; empty = none
    bool away(uint32_t tri) const { return !away_.empty() && thing(tri) < away_.size() && away_[thing(tri)]; }
    float lo_[3] = {0, 0, 0}, hi_[3] = {0, 0, 0};
    float cell_ = 1;                    ///< grid cell edge
    int nx_ = 0, ny_ = 0;
    std::vector<uint32_t> cellStart_;   ///< nx_*ny_+1 offsets into cellTris_
    std::vector<uint32_t> cellTris_;

    void finish();                      ///< compute bounds and fill the grid
};

} // namespace castlemist::world
