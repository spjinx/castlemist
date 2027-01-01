/// @file
/// @brief A map decal (`dcal`) as a mesh: a box that prints its picture on the ground and the
///        props inside it.
///
/// The rule is the game client's own (Gw2-64.exe, Engine\Map\Decal and Engine\Decal; addresses and
/// the reading in docs/research/gw2-map-decals.md). The map window and the world export both build
/// their decals here, so they agree. No Direct3D, no dat.
/// @ingroup world
#pragma once

#include "castlemist/world/decal_look.h"

#include <cstddef>
#include <cstdint>
#include <vector>

struct ModelMeshCPU;
struct ModelPreview;

namespace castlemist::world {

struct Terrain;
struct WorldScene;

/// @name `flags` bits the client reads
/// @{
constexpr uint32_t kDecalMoves = 0x2;           ///< its picture slides, turns or changes size
constexpr uint32_t kDecalNoTerrain = 0x8;       ///< does not print on the terrain
constexpr uint32_t kDecalNoProps = 0x10;        ///< does not print on props
constexpr uint32_t kDecalStartsHidden = 0x80;   ///< off until the game turns it on
constexpr uint32_t kDecalSmoothNormals = 0x100; ///< the surface's own normals, not the box's
constexpr uint32_t kDecalGrid = 0x2000;         ///< a height grid instead of a cut-out (drawn as a cut-out here)
/// @}

/// @brief Why the map as it loads has nothing to show for a decal.
enum class DecalSkip : uint8_t {
    None,        ///< it is drawn
    NoSurface,   ///< both kDecalNoTerrain and kDecalNoProps: the client gathers no triangle for it
    Hidden,      ///< kDecalStartsHidden
    BadNumbers,  ///< not finite, or an extent that is not positive
    Projection,  ///< a projection other than the flat one (none in the dat, 2026-12-22)
};
DecalSkip decal_skip(const MapDecal& d);

/// @brief The box's axes in map space: @p u and @p v run along the picture's U and V, @p n points
///        out of the surface it prints on (up, map -Z, with no rotation).
struct DecalAxes { float u[3], v[3], n[3]; };
DecalAxes decal_axes(const MapDecal& d);

/// @brief Half the side of the map-space square the client gathers terrain in: the largest extent x sqrt 2.
float decal_reach(const MapDecal& d);

/// @brief A projected decal, map space. `raw` is the picture position, 0..1 across the box.
struct DecalMesh {
    std::vector<float> pos, nrm, raw;   ///< 3, 3 and 2 per vertex
    std::vector<uint32_t> idx;
    size_t vertices() const { return pos.size() / 3; }
};

/// @brief Cuts @p tris (9 floats each: three corners, map space, cross(b - a, c - a) pointing out of
///        the surface) to @p d's box and appends what is left to @p out: triangles that face away from
///        the box's n are dropped, and every point is lifted one unit along n, as in the client.
void project_decal(const MapDecal& d, const std::vector<float>& tris, DecalMesh& out);

/// @brief The terrain triangles within decal_reach of @p d, holes left out, appended to @p tris.
void decal_terrain_triangles(const Terrain& t, const MapDecal& d, std::vector<float>& tris);

/// @brief The LOD 0 triangles of a prop (@p world column-major, as PropInstance::world) that can touch
///        @p d's box, appended to @p tris. Each is turned to agree with its vertex normals. Every mesh
///        of @p m counts: take out what the prop does not show first (exportgltf::keep_placed_parts).
void decal_model_triangles(const ModelPreview& m, const float world[16], const MapDecal& d, std::vector<float>& tris);

/// @brief Every (prop, decal) pair of the drawn decals (decal_skip None, a look that is ok), sorted by
///        model: a decal names its props by `guid`, and every placement with that guid counts.
std::vector<DecalOnProp> decal_props(const WorldScene& s);

/// @brief The client's UV: (raw + offset) x scale per axis, on 1 - raw where the offset is negative.
///        @p set 0 or 1 = the decal's UV0 / UV1; anything else = raw.
void decal_uv(const MapDecal& d, int set, const float raw[2], float uv[2]);

} // namespace castlemist::world
