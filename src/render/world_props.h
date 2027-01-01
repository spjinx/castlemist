/// @file
/// @brief CPU-side preparation of WorldView's prop models (no Direct3D).
///
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

#include "castlemist/extract/model_types.h"
#include "castlemist/world/prop_swaps.h"
#include "castlemist/world/world_scene.h"

#include "detail/math.h"
#include "detail/mesh_bake.h"

namespace castlemist::render {

/// @brief One mesh ready to upload: a prop model (prepare_world_model:
///        `matVerts`, `subRanges`, optionally `skinVerts`; `verts` empty) or
///        a collision mesh / the water quad (`verts` only).
///
/// Built off the UI thread (prepare_world_model_shared, world_prep.h) and
/// read-only afterwards.
struct PreparedModel {
    std::vector<MapVtx> verts;       ///< collision and water; empty for a prop model
    std::vector<MatVtx> matVerts;    ///< prop models: the flattened vertices with UVs and baked AO
    std::vector<SkinVtx> skinVerts;  ///< parallel to matVerts; only when prepared withSkin
    std::vector<std::array<float, 4>> uv23;   ///< parallel to matVerts, UV sets 2 and 3; only when a colour layer reads one
    std::vector<std::array<uint8_t, 4>> colours;   ///< parallel to matVerts, GVertex::col; only of a model with a plant's material
    std::vector<std::vector<SubRange>> subRanges;   ///< per LOD: one range per non-empty submesh
    std::vector<uint32_t> indices;
    std::vector<std::pair<uint32_t, uint32_t>> lodRanges;   ///< (first index, count) per LOD
    float center[3] = {0, 0, 0};   ///< model-space bounding-sphere centre
    float radius = 0;              ///< model-space bounding-sphere radius
    bool ok = false;
};

/// @brief Flattens every submesh (mesh_bake::flatten, with the per-LOD
///        submesh ranges), bakes AO, then copies the vertices to `matVerts`
///        in the same order with UV0 (GVertex u, v) and UV1 (uv1[0]) and
///        clears `verts`.
///
/// With @p withSkin, `skinVerts` gets each vertex's `bidx` and
/// round(`bwt` * 255); a mesh without `hasSkin` gets weights {0,0,0,0}
/// (identity), and a model with more than kSkinMaxJoints joints gets no `skinVerts`.
///
/// `ok` is false -- and nothing is uploaded or drawn for the model -- when it
/// has no meshes, no triangles at LOD 0, or a non-finite centre or radius. A
/// radius <= 0 is replaced by the farthest vertex from the centre.
PreparedModel prepare_world_model(const ModelPreview& m, bool withSkin = false);

/// @brief One collision mesh as a single-LOD MapVtx mesh: per-vertex normals
///        averaged from the stored winding's face normals (area-weighted),
///        AO 255 (not baked), triangles with an out-of-range index dropped.
///        The sphere is the vertex AABB's centre and the farthest vertex.
///        `ok` is false with no valid triangle or a non-finite vertex.
PreparedModel prepare_collision_mesh(const castlemist::world::CollisionMesh& m);

/// @brief A world/PropInstance/CollisionInstance matrix (column-major,
///        p' = M p, translation in w[12..14]) as the renderer's row-vector
///        Mat4 (p' = p R, translation in m[12..14]).
///
/// R = M^T, and the transpose of a column-major matrix stored as rows is the
/// same 16 floats in the same order: R.m[i*4+j] = M(j,i) = w[i*4+j]. So this
/// is a copy, not a shuffle -- the test pins it with a translation and a turn.
Mat4 colmajor_to_rowvec(const float w[16]);

/// @brief Largest column length of the upper 3x3 of a column-major matrix
///        (w[0..2], w[4..6], w[8..10]): the factor a bounding sphere grows by.
float max_column_length(const float w[16]);

/// @brief Nearest hit of the ray @p o + t @p d with @p m's LOD0 triangles
///        (every mesh's `indices`) placed by @p worldColMajor (column-major,
///        p' = M p, as PropInstance::world).
///
/// The ray goes into model space through the inverse matrix, unnormalized,
/// so t is the same parameter on both sides: in world units when @p d is
/// unit. Triangles are two-sided. Returns t >= 0, or -1 for no hit, a
/// singular or non-finite matrix, or an empty model.
/// The parts in @p hidden (ModelMeshCPU::sourceIndex, ascending) are not hit.
float ray_model_hit(const ModelPreview& m, const float worldColMajor[16], const float o[3], const float d[3],
                    const std::vector<int>& hidden = {});

/// @brief The view's mesh slots for placements with their own textures.
///
/// Slots 0..models-1 are the scene's models as they are (without a clip: a part only another
/// placement's clip shows is left out, hidden()); each distinct swap set
/// (world::prop_swaps) owns one slot after them. A slot past the models draws the
/// same GPU buffers as its model with other textures, so everything that groups by
/// mesh index (buckets, game shader groups) keeps identical placements together.
class PropSwapSlots {
public:
    /// @p told: by model, the clips its placements can be told to play later (world::state_clips): there are spare
    /// slots for the parts those show.
    void reset(const castlemist::world::WorldScene& s, const std::map<uint32_t, std::vector<uint64_t>>& told = {});
    /// Models, swap sets and the spare slots (take()): the size of every per-mesh array.
    size_t size() const { return models_ + swaps_.sets.size(); }
    size_t models() const { return models_; }
    /// The model slot @p slot draws (itself below models()).
    uint32_t model_of(uint32_t slot) const {
        return slot < models_ || slot >= size() ? slot : swaps_.sets[slot - models_].model;
    }
    /// Model @p m is in: settles which slot each of its sets draws with. A set that
    /// changes nothing on @p preview's materials draws as the model; two that change
    /// the same draw with one slot. Returns the slots in use, ascending.
    /// @p hidden: per clip (PropInstance::animSequence, 0: none) the parts it hides that
    /// @p preview still has (WorldModelLoad::hidden).
    std::vector<uint32_t> settle(uint32_t m, const ModelPreview& preview,
                                 const std::map<uint64_t, std::vector<int>>& hidden = {});
    /// The slot that draws as @p base (after settle()) but leaves out the parts @p hidden: one there is, or a spare one,
    /// then with @p fresh set. @p base itself when no spare one is left.
    uint32_t take(uint32_t base, const std::vector<int>& hidden, bool& fresh);
    /// The slot of scene prop @p prop (its model's own before settle()).
    uint32_t slot_of(uint32_t prop, uint32_t model) const;
    /// What slot @p slot changes (after settle(): only what counts); nothing for a model's own slot.
    const castlemist::world::PropSwap& changes(uint32_t slot) const;
    /// The parts slot @p slot leaves out (after settle()), ascending.
    const std::vector<int>& hidden(uint32_t slot) const;

private:
    size_t models_ = 0;
    castlemist::world::PropSwaps swaps_;
    std::vector<uint32_t> slot_;   ///< per set, once settled
    size_t spare_ = 0;             ///< the first set nobody took yet; the ones after it are free
    std::map<uint32_t, std::vector<int>> atRest_;   ///< per settled model that has any: hidden without a clip
};

} // namespace castlemist::render
