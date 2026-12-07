/// @file
/// @brief A model's LOD stand-in meshes, and which meshes the model viewer draws at
///        each LOD level it offers (pure: no renderer, no UI).
///
/// A MODL mesh draws LOD0 (`indices`) or one of its `lods[]` index sets over the same
/// vertices. Some models also carry stand-in meshes: low-detail copies of the whole
/// model, flagged in ModelMeshDataV66.flags (kMeshFlagLodProxy, kMeshFlagLodProxy2).
/// Drawn together with the full meshes they sit on top of them. The viewer shows one
/// level at a time instead:
///   * "LOD k" (k = 0, 1, ...): every ordinary mesh at its index set k, clamped to the
///     sets it has (the renderer's packing: LOD0 plus each non-empty `lods[]` entry);
///     no stand-in is drawn;
///   * "Far stand-in": the flag-4 stand-ins, or the flag-1 ones when there are none;
///   * "Far stand-in 2": the flag-1 stand-ins of a model that also has flag-4 ones
///     (3132865, 3132869). The world export never draws these (model_lods_json's
///     hiddenMeshes); the viewer shows them on their own so they can be inspected.
/// The default level is the first one: LOD 0, or "Far stand-in" for a model with no
/// ordinary mesh (3135444), as the export draws it (model_is_standins_only).
/// @ingroup extract
#pragma once

#include "castlemist/extract/model_types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::extract {

/// ModelMeshDataV66.flags bit 2: a LOD stand-in mesh. Measured 2026-10-21 on ten
/// Mists models (3132914, 3132801, 3413761, 3135444, 3132862, 3135004, 3124756,
/// 3132869, 1790913, 3124820, 3133039): every mesh named "lod" (token 0x11EC) has it,
/// no other mesh does; it covers the model's bounds at a fraction of the triangles,
/// textured from a shared 64 x 64 atlas (AMAT 27352). When the client draws it is
/// UNPROVEN (not traced): the world export makes it the model's last level only
/// (exportgltf settings.lodFarMeshes).
inline constexpr uint32_t kMeshFlagLodProxy = 0x4;
/// ModelMeshDataV66.flags bit 0: a second stand-in, named "lod01" (3132865, 3132869:
/// beside a flag-4 "lod", with fewer triangles). Measured 2026-10-21; UNPROVEN like bit 2.
inline constexpr uint32_t kMeshFlagLodProxy2 = 0x1;

/// @brief True for the flags of a stand-in mesh (kMeshFlagLodProxy or kMeshFlagLodProxy2).
inline bool mesh_flags_lod_proxy(uint32_t meshFlags) {
    return (meshFlags & (kMeshFlagLodProxy | kMeshFlagLodProxy2)) != 0;
}

/// @brief True for a stand-in mesh (kMeshFlagLodProxy or kMeshFlagLodProxy2).
inline bool mesh_is_lod_proxy(const ModelMeshCPU& m) { return mesh_flags_lod_proxy(m.meshFlags); }

/// @brief One submesh as the LOD view sees it.
struct LodViewMesh {
    int sets = 1;          ///< Index sets it can draw: LOD0 plus each non-empty `lods[]` entry (>= 1).
    uint32_t flags = 0;    ///< ModelMeshDataV66.flags.
};

/// @brief What a level (or a mesh's role) is.
enum class LodViewKind : uint8_t {
    Detail,     ///< An index-set level / an ordinary mesh.
    StandIn,    ///< "Far stand-in": flag 4, or flag 1 when no mesh has flag 4.
    StandIn2,   ///< "Far stand-in 2": flag 1 beside a flag-4 stand-in.
};

/// @brief One level the viewer offers.
struct LodViewLevel {
    LodViewKind kind = LodViewKind::Detail;
    int set = 0;           ///< Detail: the index set k ("LOD k"); 0 otherwise.
    std::string label;     ///< "LOD 0", "Far stand-in", "Far stand-in 2".
};

/// @brief The submeshes the model viewer makes of @p m, in order: one per mesh whose
///        LOD0 index list is not empty (render::set_model's rule, which the UV map
///        dialog also mirrors).
std::vector<LodViewMesh> lod_view_meshes(const ModelPreview& m);

/// @brief The role of each of @p meshes: Detail for an ordinary mesh, else the
///        stand-in level it is drawn at.
std::vector<LodViewKind> lod_view_roles(const std::vector<LodViewMesh>& meshes);

/// @brief The levels the viewer offers for @p meshes: "LOD 0" .. "LOD n-1" (n the
///        most sets any ordinary mesh has), then "Far stand-in" and "Far stand-in 2"
///        when present. Never empty: no mesh at all gives just "LOD 0". The default
///        level is the first.
std::vector<LodViewLevel> lod_view_levels(const std::vector<LodViewMesh>& meshes);

/// @brief The index set each of @p meshes draws at @p level, or -1 when it is not
///        drawn. Exactly the meshes of one level are drawn, never two levels at once.
std::vector<int> lod_view_select(const std::vector<LodViewMesh>& meshes, const LodViewLevel& level);

/// @brief The meshes of @p meshFlags (one ModelMeshDataV66.flags per mesh, in order) that
///        the model view's default level draws: lod_view_levels' first level over just these
///        meshes, each counted with one index set. True for every ordinary mesh when there
///        is one; otherwise for the meshes of the first stand-in level present. Never all
///        false for a non-empty input.
///
/// The Game 1:1 view passes the flags of the draws it actually built (after vertex
/// layout, material and shader creation), so a geoset that failed to build cannot pick
/// a level nothing is drawn at: with every ordinary geoset failed the stand-in shows, and
/// a flag-1 stand-in whose flag-4 partner failed becomes the stand-in.
std::vector<bool> lod_view_default_shown(const std::vector<uint32_t>& meshFlags);

/// @brief Side by side: the gap between two levels, as a fraction of a copy's bounding
///        diameter.
inline constexpr float kLodViewMargin = 0.25f;

/// @brief Side by side: the x offset of level @p i of @p count, left to right, centred on 0.
///        Neighbours are 2 * @p radius * (1 + kLodViewMargin) apart, so two bounding spheres
///        of @p radius never touch however each copy is turned. @p radius is the radius of
///        the copy as drawn: the model's bounding radius times the object transform's
///        largest scale (lod_view_scaled_radius). 0 for a row of one or less.
float lod_view_offset(int i, int count, float radius);

/// @brief The radius of a sphere of @p radius after the linear part @p m (3 x 3, row-major,
///        row vectors: p' = p * m) of a transform. An upper bound on the largest singular
///        value of @p m (Gershgorin on m m^T), exact for a rotation, a per-axis scale or
///        a scale followed by a rotation -- the object gizmo's matrix.
float lod_view_scaled_radius(float radius, const float m[9]);

/// @brief Side by side camera: how far back from the look-at point the camera sits, and
///        its near and far planes.
struct LodViewCamera {
    float distance = 0.0f;
    float zNear = 0.0f;
    float zFar = 0.0f;
};

/// @brief How far the model view's ground grid reaches from the look-at point, in model
///        radii: a 6 x 6 radius square, turned with the model (corner 3 sqrt 2 = 4.24).
inline constexpr float kLodViewGridReach = 4.5f;

/// @brief Side by side padding: the fitted distance is this much more than the distance at
///        which the outermost sphere touches the frame.
inline constexpr float kLodViewPadding = 1.05f;

/// @brief Side by side: the camera that frames a row of @p count bounding spheres of
///        @p radius, placed at lod_view_offset along x around the centre (@p cx, @p cy,
///        @p cz), given relative to the look-at point in view axes (x right, y up, z away
///        from the camera, which looks along +z).
///
/// A sphere at lateral offset x and depth d lies inside a frustum plane at half-angle h
/// when d sin h - |x| cos h >= r, so the camera must sit at least
/// (|x| cos h + r) / sin h - z back; that is taken over both ends of the row with the
/// horizontal half-FOV h = atan(tan(@p halfFovY) * @p aspect), and over the vertical
/// half-FOV with the centre's y. The distance is that times kLodViewPadding, times
/// @p zoom (1 at the default zoom: then every sphere of the row is in the frame). The
/// near plane sits before every sphere (as the single view's does, 1.5 radii before the
/// nearest centre) and before the ground grid (@p gridRadius: it turns with the model and
/// reaches kLodViewGridReach of those from the look-at point, towards the camera too), at
/// least 0.05 radii from the eye; the far plane past every sphere and the grid.
LodViewCamera lod_view_row_camera(int count, float radius, float cx, float cy, float cz, float halfFovY, float aspect,
                                  float zoom, float gridRadius);

} // namespace castlemist::extract
