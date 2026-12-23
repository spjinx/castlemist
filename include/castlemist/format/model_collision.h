/// @file
/// @brief A model's collision file (hvkC): the `havk` chunk a cmaC row links a model to.
///
/// The chunk is the map collision chunk (PackMapCollideV16, the layout
/// native/gw2model.hpp parseHavok reads out of a map), holding one model's parts
/// instead of a map's. This reader keeps what a viewer needs and parseHavok drops:
/// each part's surface words, the blockers, and which parts and blockers each
/// animation (a collision state) uses. See docs/research/gw2-model-collision.md.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::format {

/// One `collisions[]` element: a triangle mesh in the file's own units.
struct CollisionPart {
    std::vector<float> vertices;     ///< x, y, z per vertex, as stored.
    /// Triangle list, three per triangle. A triangle that names a vertex the part
    /// does not have is left out and counted in @ref dropped_triangles.
    std::vector<uint16_t> indices;
    std::vector<uint16_t> surfaces;  ///< `surfaces[]`, as stored (meaning not known).
    size_t mopp_bytes = 0;           ///< Size of the Havok MOPP code (not read).
    size_t dropped_triangles = 0;

    size_t triangles() const { return indices.size() / 3; }
};

/// One `blockers[]` element: a run of points, as stored.
struct CollisionBlocker {
    std::vector<float> vertices;     ///< x, y, z per point.
};

/// One `animations[]` element: the parts and blockers in use while the model plays
/// the animation @ref sequence names. Index lists are as stored; a number past the
/// end of its array is kept, and @ref ModelCollision::bad_references counts it.
struct CollisionState {
    uint64_t sequence = 0;           ///< The animation's token, as stored (0 on most files).
    std::vector<uint32_t> parts;     ///< `collisionIndices[]`.
    std::vector<uint32_t> blockers;  ///< `blockerIndices[]`.
};

/// One `geometries[]` element.
struct CollisionGeometry {
    uint8_t quantized_extents = 0;
    std::vector<uint32_t> states;    ///< `animations[]`: indices into ModelCollision::states.
    uint16_t nav_mesh_index = 0;
};

struct ModelCollision {
    int version = 0;                 ///< The havk chunk's version.
    float bounds_min[3] = {};
    float bounds_max[3] = {};
    uint32_t flags = 0;              ///< Root `flags`, as stored.
    float water_surface_z = 0;
    std::vector<CollisionPart> parts;
    std::vector<CollisionBlocker> blockers;
    std::vector<CollisionState> states;
    std::vector<CollisionGeometry> geometries;
    /// Counts of the root arrays a map uses to place models. Not read further.
    size_t obs_models = 0, prop_models = 0, zone_models = 0, water_volumes = 0;
    /// State entries that name a part or blocker the file does not have.
    size_t bad_references = 0;

    size_t triangles() const {
        size_t n = 0;
        for (const CollisionPart& p : parts) n += p.triangles();
        return n;
    }
};

enum class ModelCollisionRead {
    Ok,
    NotCollision,  ///< Not a packfile with a havk chunk.
    Unsupported,   ///< A havk version this reader has no layout for.
    Malformed,     ///< Damaged or cut off.
};

/// Chunk versions with the layout this reader knows.
inline constexpr int kModelCollisionVersionMin = 15;
inline constexpr int kModelCollisionVersionMax = 16;
/// Limits no real file comes near (the largest retail part has under 200,000
/// triangles); past them the file reads as malformed instead of allocating.
inline constexpr size_t kMaxCollisionElements = 1u << 16;   ///< parts, blockers, states, geometries each
inline constexpr size_t kMaxCollisionValues = 48u << 20;    ///< vertices + indices + list entries in all

/// Reads the havk chunk of a decompressed hvkC packfile (or any packfile carrying
/// one, a map included). Every count, pointer and span is checked against the chunk:
/// a damaged or cut-off file gives Malformed and an empty @p out, never a read past
/// the end. @p error, when given, gets one plain sentence for anything but Ok.
ModelCollisionRead read_model_collision(const std::vector<uint8_t>& bytes, ModelCollision& out,
                                        std::string* error = nullptr);

} // namespace castlemist::format
