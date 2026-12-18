/// @file
/// @brief The CPU half of the UI atlas bake (gw2bgfx_view.cpp's bake_model_atlas):
///        resampling a texture from a mesh's original UVs into its new atlas UVs,
///        dilating the chart padding, and re-expressing the normal map in the
///        atlas's own tangent frame, which the baked meshes then export.
///
/// Nothing here touches bgfx, so it builds without external/bgfx and the tests
/// exercise exactly what the bake runs.
///
/// @warning Not a public header -- internal to `src/render/`.

#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "castlemist/core/tangent_frame.h"
#include "castlemist/extract/model_types.h"

namespace castlemist::render::atlas_bake {

/// @brief Bilinear-samples @p tex at normalized (@p u, @p v), wrapping both axes.
///
/// GW2 trim sheets tile far outside [0,1] by design (see bake_model_atlas's own
/// doc comment), and a normal map shares whatever addressing its diffuse uses.
void sample_wrap(const ModelTextureCPU& tex, float u, float v, uint8_t out[4]);

/// @brief Resamples @p src (indexed by each vertex's ORIGINAL uv0, @p srcUv) into
///        @p dst (dstW x dstH RGBA8, caller-zeroed).
///
/// Rasterizes every triangle in the NEW atlas UV space (@p dstUv, 0..1 mapped to
/// the dst texel grid) and, for each covered texel, barycentric-interpolates
/// srcUv there and bilinear-samples @p src. This is how the original normal map
/// survives the atlas rebake: there is no bgfx shader in this app that just
/// passes a texture through unlit (every DXBC blob here is a real, fully-lit GW2
/// material), so remapping it into the new UV layout has to happen on the CPU
/// instead of through a GPU pass like the diffuse bake. @p covered (same size as
/// dst, one byte/texel, caller-zeroed) is set non-zero for every texel this
/// touches, so the caller can dilate the chart padding afterward; its value
/// records who owns the texel across calls, so pass the same one for every
/// mesh of an atlas. A texel centre is taken within a small barycentric
/// tolerance of a triangle, so edge texels are not missed, but a texel some
/// triangle has strictly inside is never overwritten through another's
/// tolerance: a neighbouring chart's edge cannot bleed into a chart's
/// interior. A texel only tolerances reach goes to the nearest triangle (to
/// 1/8 texel; a tie to the greater RGBA), whatever order the meshes and
/// triangles come in, so a bilinear read just inside a chart sees that
/// chart's padding.
void raster_uv_transfer(const ModelTextureCPU& src, const std::vector<std::array<float, 2>>& dstUv,
                        const std::vector<std::array<float, 2>>& srcUv, const uint32_t* indices,
                        uint32_t indexCount, std::vector<uint8_t>& dst, std::vector<uint8_t>& covered,
                        int dstW, int dstH);

/// @brief Dilates @p dst's covered texels into their uncovered neighbours, a few
///        passes.
///
/// Fills the chart-padding border xatlas reserved (PackOptions::padding) so
/// bilinear filtering at a chart edge doesn't blend in the atlas's black clear
/// colour. A cheap nearest-neighbour push, not a real distance transform; good
/// enough for a couple of padding pixels.
void dilate(std::vector<uint8_t>& dst, std::vector<uint8_t>& covered, int w, int h, int iterations);

/// @brief Per-corner glTF tangents built from @p uv the way MikkTSpace builds
///        them -- what an importer that ignores TANGENT (Blender's) regenerates.
///
/// A port of mikktspace.c (mmikk/MikkTSpace) at its default 180-degree angular
/// threshold, as Blender 4.5 runs it (intern/mikktspace/mikktspace.hh) on a
/// glTF it imports, fed glTF's flipped-V (s, t) = (u, 1-v):
///  - corners weld when they name the same vertex. MikkTSpace also welds
///    distinct vertices with equal position, normal and (s, t), but Blender's
///    import decodes such twins' normals to different floats, so its
///    MikkTSpace never sees them equal (see merge_identical, which the bake
///    runs first so that no such twins are left where it can help);
///  - a triangle with two corners at one position is degenerate: set aside,
///    each corner copying the first grouped corner on its vertex;
///  - per triangle, the tangent is dP/ds and the handedness its (s, t) winding:
///    w = +1 when (u, 1-v) winds counter-clockwise in index order, i.e. when
///    (u, v) winds clockwise. Like MikkTSpace, the sign comes from the UVs
///    alone, never from the geometric winding, so a reader that takes these
///    tangents and one that regenerates them build the same bitangent,
///    w * (N x T);
///  - the corners around one welded vertex form groups: the ones connected
///    through triangles that share an edge, wound the same way, and have the
///    same handedness. A triangle without UV area (or a dP/ds or dP/dt of no
///    length) adds nothing to a sum and takes the handedness of the first
///    group that reaches it;
///  - a group's tangent is the sum of its triangles' dP/ds, each projected
///    onto the vertex normal, made unit and weighted by the corner angle.
/// So corners that share a vertex can get different tangents: different
/// groups across a fold of the UVs, across faces wound the other way, or
/// where only a vertex and no edge joins them. split_by_tangent gives each
/// one its own vertex. A corner nothing reaches gets MikkTSpace's default,
/// +X with w = -1.
///
/// @param verts   Positions and normals (their u/v are ignored).
/// @param uv      The UV per vertex the tangents follow, parallel to @p verts.
/// @param indices Triangle list into @p verts.
/// @return One tangent per entry of @p indices.
std::vector<castlemist::tangent_frame::GltfTangent>
uv_tangents(const std::vector<GVertex>& verts, const std::vector<std::array<float, 2>>& uv,
            const std::vector<uint32_t>& indices);

/// @brief Merges @p mesh's vertices that export identically apart from their
///        frame: same position, normal and UVs (MikkTSpace's weld, +0 equal to
///        -0), and same colour, skin and blend-shape deltas.
///
/// Such twins are where readers part ways. MikkTSpace welds them, by value;
/// Blender does not: its glTF importer keeps them as separate vertices, and
/// it stores their normals as custom normals encoded per smooth fan, which
/// decode to slightly different floats on each, so its MikkTSpace sees two
/// vertices and groups their corners apart (worm 301282: one corner off by
/// 33 degrees). Merged, every reader sees one vertex. Kept vertices stay in
/// their first order; indices, LOD indices and deltas are remapped.
///
/// @return The original index of every vertex kept.
std::vector<uint32_t> merge_identical(ModelMeshCPU& mesh);

/// @brief Splits @p mesh's vertices so all corners of one vertex share one
///        tangent: the first tangent a vertex's corners name keeps the vertex,
///        each other one (beyond ~0.08 degrees, or of the other handedness)
///        gets a copy, and the corners are re-indexed onto it.
///
/// The copies repeat position, normal and UVs. A MikkTSpace that welds them
/// back by value finds the same groups, and so does one that keeps them
/// apart (Blender): the corners a copy takes were in another group already,
/// joined to the rest by no edge it could have used.
///
/// @param mesh    Its vertices, indices, vertexCount and blend-shape deltas
///                are extended in place.
/// @param corners One tangent per entry of mesh.indices (uv_tangents).
/// @param origin  Filled with the original index of every vertex, copies
///                included, for the caller's parallel arrays.
/// @return One tangent per vertex after the split. A vertex no corner names
///         gets a perpendicular of its normal and w = +1.
std::vector<castlemist::tangent_frame::GltfTangent>
split_by_tangent(ModelMeshCPU& mesh, const std::vector<castlemist::tangent_frame::GltfTangent>& corners,
                 std::vector<uint32_t>& origin);

/// @brief The frame GW2 itself stores, rebuilt from @p uv for a mesh that has
///        none: T along +u and B along +v, as the glTF tangent of each corner
///        (T made unit, w = sign((N x T) . B)).
///
/// T and B are the corner-angle-weighted sums of the UV gradients of the
/// triangles around a corner, projected onto its normal. Corners with equal
/// position, normal and uv share their sums while their triangles' UVs wind
/// the same way, so the two sides of a mirror seam keep their own frames, as
/// MikkTSpace keeps them. A GW2 normal map's green multiplies +v (opposite to
/// glTF's +Y), so this is the frame its texels are expressed in. A triangle
/// without UV area, or without geometric area (three points on a line), adds
/// nothing. See bake_normal_map.
///
/// @return One tangent per entry of @p indices.
std::vector<castlemist::tangent_frame::GltfTangent>
gw2_uv_frame(const std::vector<GVertex>& verts, const std::vector<std::array<float, 2>>& uv,
             const std::vector<uint32_t>& indices);

/// @brief The original UV set @p set of every vertex of a baked mesh: @p uv0
///        (the original uv0, kept aside because u/v now hold the atlas UV) for
///        set 0, else each vertex's uv1[set - 1], which the bake leaves as is.
///        An out-of-range set, or a @p uv0 not parallel to the vertices, gives
///        @p uv0.
std::vector<std::array<float, 2>> source_uv(const ModelMeshCPU& mesh, const std::vector<std::array<float, 2>>& uv0,
                                            uint8_t set);

/// @brief Moves the tangent-space normal map @p src of one material into its
///        new atlas, and gives the material's baked meshes tangents that agree
///        with it: everything bake_model_atlas does to a normal map and its
///        frame once the atlas UVs are in.
///
/// The map's texels are tangent-space vectors in the SOURCE chart's frame; an
/// atlas chart can be any rotation or mirror of it (any linear map of the UVs,
/// in fact), so copying them alone reverses or turns the relief on such a
/// chart for any reader that builds its frame from the atlas UVs. Instead:
///  1. each mesh's twin vertices are merged (merge_identical); the atlas
///     frame is MikkTSpace's, per corner (uv_tangents of the atlas UVs), and
///     the vertices are split where its corners disagree (split_by_tangent),
///     so the exported TANGENT is exactly what a reader regenerating
///     MikkTSpace from TEXCOORD_0 builds;
///  2. for every covered atlas texel, at the same barycentric point of its
///     triangle, the source map is sampled at the source UV and decoded
///     against the basis a reader builds there from the plain export's
///     TANGENT (tangent_frame::gltf_tangent of the stored T/B), giving the
///     plain export's world-space normal;
///  3. that normal is re-encoded against the basis the same reader builds
///     from the atlas frame (the exact inverse), normalized and stored as
///     RGB. Alpha is copied.
/// Each vertex's t and b are then set to that atlas frame (B = w * (N x T),
/// so the writer's w = sign((N x T) . B) reproduces it). The map ends up in
/// glTF's +Y convention on its own: no separate green flip.
///
/// Both bases follow MikkTSpace's own contract (mikktspace.h), the one glTF's
/// tangents are defined by: per vertex unit N, unit T and B = w * (N x T),
/// interpolated without normalizing, the decoded normal normalized at the end
/// (Unity's standard shader builds B so; it is shorter than unit where a
/// stored T leans off the surface, and the Khronos sample viewer may make it
/// unit, which differs only there). For that reader the atlas reproduces the plain export up to
/// sampling and 8-bit rounding. Readers that interpolate differently --
/// Blender's Cycles builds B per pixel from the interpolated, unnormalized N
/// and T; three.js normalizes each interpolated column -- read the same file
/// the same way wherever a triangle's vertex frames agree, and part where
/// they diverge. GW2's stored frames diverge far more inside a face than the
/// atlas frame does, so the plain export is the more reader-dependent of the
/// two: on the worm (row 301282), against the plain export read by this rule,
/// the plain export read by Cycles agrees to a dot of 0.99 at 98.2% of the
/// sample points, and the atlas read by Blender (its own MikkTSpace tangents,
/// Cycles' rule) at 98.8%. The tests show a triangle whose normals spread 147
/// degrees: 0.3 degrees off for this rule, 1.4 for Cycles, 12 for three.js.
///
/// A mesh without a stored frame (hasTangents false) takes gw2_uv_frame of its
/// source UVs as its source frame: the frame GW2's own shader would build, in
/// which the map's green is +v. That is its own reference, not the plain
/// export's: the plain export of such a mesh has no TANGENT, and a reader
/// regenerates MikkTSpace from the plain UVs instead, in which the green is
/// -v. Every baked mesh exports TANGENT afterwards (hasTangents is set), so a
/// reader honouring it and one regenerating it agree on the atlas frame.
///
/// @param src     The source normal map, or null: only the frames are moved.
/// @param meshes  The material's baked meshes: atlas UV in u/v, the source
///                vertex's normal, frame and uv1..uv7 otherwise. Empty ones
///                are skipped. Their vertices may be split, and their t and b
///                are replaced.
/// @param uv0     Per mesh, each vertex's ORIGINAL uv0, parallel to its
///                vertices before the split.
/// @param uvSet   The UV set the source map is bound to (ModelMaterialCPU::
///                normalUv): its texels are sampled, and a missing frame
///                rebuilt, through that set (source_uv).
/// @param w, h    The atlas size in texels.
/// @return The atlas normal map, RGBA8 w x h with the chart padding dilated;
///         empty when @p src is null.
std::vector<uint8_t> bake_normal_map(const ModelTextureCPU* src, std::vector<ModelMeshCPU>& meshes,
                                     const std::vector<std::vector<std::array<float, 2>>>& uv0, uint8_t uvSet,
                                     int w, int h);

} // namespace castlemist::render::atlas_bake
