/// @file
/// @brief One export cell -> one .glb: the cell's welded terrain (baked
///        albedo), its water plane and its collision split into parts
///        (docs/superpowers/specs/2026-10-15-world-export-design.md D1, D3, D4).
///
/// Every mesh is cell-local map space (map position minus Cell::origin); the
/// "Cell" node carries the origin as its translation and the root
/// "GW2_MapToGltf" the map -> glTF axis change (map_to_gltf_root(1)). A
/// triangle faces up when its cross product (b-a)x(c-a) points along map -Z;
/// the root's reflection keeps that face the front one after import
/// (world_export.cpp, world_probe.cpp).
/// @ingroup exportgltf
#pragma once

#include "castlemist/world/cells.h"
#include "castlemist/world/world_scene.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::exportgltf {

/// @brief Texels per chunk side of a cell's water texture (spec D3, castlemist's choice).
inline constexpr int kWaterTexelsPerChunk = 32;

/// @brief The note a flat-colour Water material carries (glTF `extras.note`) and
///        the manifest repeats: the map has a plane but no env water preset.
inline constexpr const char* kFlatWaterNote = "water: no preset; flat colour (note \xc2\xa7" "6)";

/// @brief A triangle mesh: positions (xyz), normals (xyz, may be empty), uvs (may be empty), indices.
struct CellMesh {
    std::vector<float> pos, nrm, uv;
    std::vector<uint32_t> idx;
    size_t vertices() const { return pos.size() / 3; }
};

/// @brief Welded: one vertex per distinct sample of the cell's chunks
///        ((w*seg+1) x (h*seg+1) for a full cell, row-major from the north-west
///        corner), positions minus cell.origin, normals from world::chunk_normals
///        of the owning chunk, uv (0..1 across the cell rect, v = 0 north).
///        Winding as world_export.cpp (cross product along -Z = up). A missing
///        chunk leaves its quads (and the samples only it owns) out. Empty for a
///        cell with no chunks (c_all). A chunk that is present but unusable (no
///        samples, wrong height count) or whose samples per side differ from the
///        cell's first usable chunk is left out too, with one line in @p warnings
///        naming the cell and the chunk (cx, cy).
CellMesh build_cell_terrain(const castlemist::world::Terrain& t, const castlemist::world::Cell& c,
                            std::vector<std::string>* warnings = nullptr);

/// @brief The cell rect's full sample grid at z = planeZ (cell-local), normals
///        up, uv as the terrain. Empty without a plane, when the cell has no
///        chunks (c_all: a known limit), or when !world::water_below_plane at
///        @p waterTexelsPerChunk, the bake's own grid (pass the export's
///        WorldFolderOptions::waterTexelsPerChunk, so the mesh and the bake agree;
///        review M5). A missing env preset does not empty it (spec D3 "No
///        preset"): write_cell_gltf then gives it the flat colour.
CellMesh build_cell_water(const castlemist::world::WorldScene& s, const castlemist::world::Cell& c,
                          int waterTexelsPerChunk = kWaterTexelsPerChunk);

/// @brief The cell's collision instances' triangles (world::collision_instance_triangles),
///        cell-local, unwelded (3 vertices per triangle, no normals or uvs), split
///        into parts of at most floor(maxVertices/3) triangles.
std::vector<CellMesh> build_cell_colliders(const castlemist::world::WorldScene& s, const castlemist::world::Cell& c,
                                           size_t maxVertices = 65535);

/// @brief build_cell_colliders over the collision instances @p instances (scene.collision
///        indices) instead of the cell's own list.
std::vector<CellMesh> build_collider_parts(const castlemist::world::WorldScene& s, const castlemist::world::Cell& c,
                                           const std::vector<uint32_t>& instances, size_t maxVertices = 65535);

/// @brief A cell's collision instances split by owner. An instance of the "prop" group whose
///        placement translation equals one of @p props' (within 0.01 map units) belongs to that
///        prop: a havk prop placement shares its prop's transform (docs/research/gw2-world-frame.md
///        §7). Every other instance stays shared. `props` lists only the props that own any,
///        in @p props order.
struct CellCollisionSplit {
    std::vector<uint32_t> shared;
    std::vector<std::pair<uint32_t, std::vector<uint32_t>>> props;   ///< (scene.props index, its instances)
};
CellCollisionSplit split_cell_collision(const castlemist::world::WorldScene& s, const castlemist::world::Cell& c,
                                        const std::vector<uint32_t>& props);

/// @brief WP13: one map decal (dcal) as a cell node: `node` ("Decal_<id>"), its material name and base-colour
///        image URI (relative to the .glb, "" = untextured) and its cell-local mesh.
struct CellDecal { std::string node, material, textureUri; CellMesh mesh; };

/// @brief WP13: decal @p d's mesh, cell-local: the stored vertices / indices when it has them (map space,
///        UNPROVEN), else a box of +-extents placed by client_world_matrix(position, rotation, 1) as props are
///        (that decals use the prop rotation and half extents is UNPROVEN). uv 0: the box's local x / y over
///        +-extents, times textureScaleUV0 plus textureOffsetUV0 (UNPROVEN). @p stored is set when the stored
///        mesh was used. Empty when the numbers are not finite.
CellMesh build_decal_mesh(const castlemist::model::Extractor::MapDecals::Decal& d, const castlemist::world::Cell& c,
                          bool* stored = nullptr);

/// @brief Image URIs, relative to the .glb. An empty albedoUri leaves Terrain untextured;
///        an empty waterUri (no env preset, so no baked water texture) makes Water the
///        flat colour world::kFlatWaterTint / kFlatWaterAlpha with extras.note kFlatWaterNote.
struct CellImages { std::string albedoUri, waterUri; };

/// @brief Root "GW2_MapToGltf" (map_to_gltf_root(1)) -> "Cell" (translation = origin)
///        -> "Terrain", "Water", "Collider_k", "PropCollider_<prop>" (each only when its mesh
///        has vertices; @p propColliders: a prop's own collision, split_cell_collision).
///        Materials "Terrain" (baseColor albedo), "Water" (baseColor water or the flat colour, BLEND),
///        "Collision" (no texture, double-sided: hull winding is UNPROVEN). WP13: each of @p decals as a
///        node named CellDecal::node under "Cell" (material CellDecal::material, BLEND, double-sided). Indices
///        are 16-bit when a mesh has at most 65535 vertices. Parent directories are created.
bool write_cell_gltf(const std::string& glbPathUtf8, const castlemist::world::Cell& c, const CellMesh& terrain,
                     const CellMesh* water, const std::vector<CellMesh>& colliders, const CellImages& images,
                     std::string* error = nullptr,
                     const std::vector<std::pair<uint32_t, CellMesh>>* propColliders = nullptr,
                     const std::vector<CellDecal>* decals = nullptr);

} // namespace castlemist::exportgltf
