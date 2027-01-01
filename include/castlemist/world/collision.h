/// @file
/// @brief Collision: how a map's havk hulls and placements become
///        WorldScene::collision (docs/research/gw2-world-frame.md §7).
/// @ingroup world
#pragma once

#include "castlemist/native/gw2model.hpp"
#include "castlemist/world/world_scene.h"

namespace castlemist::world {

/// @brief The animation token64 a placement of @p group takes its hulls from, as the game's
///        program picks it: a prop its own @p stored sequence, or "zeropose" for 0; a zone
///        placement always "zoneprop"; an obs one always "zeropose" (gw2-proofs-maps.md section 3).
uint64_t collision_sequence(const std::string& group, uint64_t stored);

/// @brief Fill `out.collision`: one CollisionMesh per havk hull (same index,
///        hull-local), and one CollisionInstance per (placement, collision
///        index) the placement resolves to, placements in `h.placements` order.
///
/// A placement resolves through `geometries[geometryIndex].animations[]` to the one
/// collision_sequence names, and that animation's `collisionIndices[]` (§7.1). Its world matrix is the
/// client's placement transform (props.h, client_world_matrix) with scale
/// `32 * scale` (§7.2), times diag(1, 1, -1) (§7.3): a reflection, so a
/// hull triangle's winding reverses in map space. References out of range
/// are skipped with one aggregated warning in `out.warnings`; so are hull
/// triangles that index past their hull. One warning each also counts
/// placements whose sequence their geometry lacks (no hull, as in the game), geometries with no animations, and scale 0.
/// Never throws for bad data.
/// Replaces anything previously in `out.collision`.
void build_collision(const castlemist::model::Extractor::MapHavok& h, WorldScene& out);

/// @brief Append 9 floats per valid triangle of collision instance @p instance,
///        transformed by instance.world (map space). Triangles indexing past
///        their hull's vertices are skipped; an out-of-range instance or hull
///        appends nothing. The one rule CollisionIndex::build and the exporter share.
/// @param surfaces when given, gets one surface number per triangle appended (CollisionMesh::surfaces).
void collision_instance_triangles(const WorldScene& s, size_t instance, std::vector<float>& out,
                                  std::vector<uint16_t>* surfaces = nullptr);

} // namespace castlemist::world
