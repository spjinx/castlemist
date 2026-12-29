/// @file
/// @brief Which other models are the same thing as one model, share parts with it, or are
///        have nearly the same shape.
/// @ingroup extract
///
/// The index build makes a small fingerprint of every model with meshes (ModelPrint, about
/// 90 bytes, kept in the index's model_shapes table). find_similar() compares one with all
/// the others in memory: a few milliseconds for a retail archive, and nothing is read from
/// Gw2.dat. The method, its thresholds and its measured error rate are in
/// docs/research/gw2-similar-models.md.
///
/// A fingerprint holds:
///   - per mesh, a hash over its triangles that does not depend on the order of vertices,
///     triangles or indices, nor on UVs, normals or split vertices;
///   - for the whole model, a sample of its points (a min-hash): two models' samples agree in
///     about the share of points they have in common, so a small change changes a little;
///   - for the whole model, its size and how its surface is spread inside its bounds. This
///     does not change when the model was moved, and little when it was remade;
///   - its skeleton: a hash of the bone names.
/// Far stand-ins (level-of-detail copies) are left out.

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "castlemist/extract/name_guess.h"

namespace castlemist::extract {

/// One mesh of a fingerprint.
struct MeshPrint {
    uint64_t hash = 0;       ///< 48 bits
    uint32_t triangles = 0;
    bool operator==(const MeshPrint&) const = default;
};

/// @brief A model's fingerprint (see the file comment).
struct ModelPrint {
    std::vector<MeshPrint> meshes;           ///< in the file's order, without far stand-ins
    std::array<uint8_t, 32> points{};        ///< the sample of its points; 0 = an empty place
    std::array<uint8_t, 32> spread{};        ///< 8 slices along x, y and z, then 8 by distance; 255 = all of it
    std::array<uint16_t, 3> size{};          ///< bounds along x, y and z: 1024 steps a doubling
    uint16_t area = 0;                       ///< surface, in the same steps
    uint32_t bones = 0;                      ///< bones of its own skeleton
    uint32_t bone_hash = 0;                  ///< their names, in any order; 0 without
    bool operator==(const ModelPrint&) const = default;
    uint32_t triangles() const;              ///< of all its meshes
};

/// The vertices and triangles of one mesh, as a model file stores them (nothing is copied).
struct MeshBytes {
    const uint8_t* points = nullptr;   ///< the first vertex: three floats, then what else it has
    size_t stride = 0;                 ///< bytes from one vertex to the next, at least 12
    uint32_t vertices = 0;
    const uint8_t* indices = nullptr;  ///< 16-bit, three a triangle
    uint32_t triangles = 0;
};
/// The fingerprint of @p meshes and the skeleton with these bone names. A triangle that names
/// a missing vertex is left out, and so is a mesh without a triangle.
ModelPrint make_model_print(std::span<const MeshBytes> meshes, const std::vector<std::string>& bone_names);

/// The bytes the index keeps, and back. Nothing for bytes of another layout.
std::vector<uint8_t> pack_model_print(const ModelPrint& s);
std::optional<ModelPrint> unpack_model_print(std::span<const uint8_t> bytes);

/// The fingerprint of a decompressed MODL, with the bounded reader of name_guess.h: every
/// read is checked. NoMeshes when it has no mesh of its own to compare.
GuessRead read_model_print(std::span<const uint8_t> modl, const nlohmann::json& tpl, ModelPrint& out,
                           const GuessReadLimits& limits = {});

// ---- comparing

/// What another model is to the one asked about, closest first.
enum class SimilarKind : uint8_t {
    SameModel,     ///< the same meshes and the same textures
    Recolour,      ///< the same meshes with other textures
    SameMesh,      ///< the same meshes; the textures of one or both are not known
    SharesMeshes,  ///< at least one real mesh in common
    NearlySame,    ///< nearly the same shape and size: a remake, or a variant
    Alike,         ///< much alike in size and shape
    SameSkeleton,  ///< only the skeleton is the same
};
inline constexpr int kSimilarKinds = 7;

/// One similar model.
struct SimilarModel {
    uint32_t base_id = 0;
    SimilarKind kind = SimilarKind::Alike;
    float points = 0;            ///< the share of points in common, 0..1 (estimated)
    float spread = 1;            ///< how differently the surface is spread; 0 = the same
    uint32_t shared_meshes = 0;  ///< how many of its meshes the model asked about has too
    uint32_t meshes = 0;         ///< how many it has
    uint32_t file_id = 0;        ///< its lowest file id, 0 = none. Files with a higher one are newer
    bool older = false;          ///< its lowest file id is below the asked model's
};

/// @brief Every fingerprint of an index, in memory.
class ModelPrints {
public:
    /// @p rig_base: the entry that holds the model's skeleton when it is another file, else 0.
    /// False for bytes that are no fingerprint.
    bool add(uint32_t base_id, std::span<const uint8_t> packed, uint32_t rig_base);
    void add(uint32_t base_id, const ModelPrint& shape, uint32_t rig_base);
    size_t size() const { return rows_.size(); }
    uint32_t meshes_of(uint32_t base_id) const;   ///< 0 for a model it does not have

    /// Every model similar to @p base_id by shape and skeleton, closest first. Textures and
    /// file ids are not known here: the same meshes are SameMesh, and file_id is 0.
    std::vector<SimilarModel> find(uint32_t base_id) const;

private:
    struct Row {
        uint32_t base = 0, rig = 0;
        uint32_t first = 0, count = 0;   ///< its meshes in meshes_
        uint32_t triangles = 0;
        uint32_t bones = 0, bone_hash = 0;
        uint64_t all = 0;                ///< its mesh hashes together, in any order
        std::array<uint8_t, 32> points{}, spread{};
        std::array<uint16_t, 3> size{};
        uint16_t area = 0;
    };
    const Row* row_of(uint32_t base_id) const;
    std::vector<Row> rows_;           ///< by base id
    std::vector<MeshPrint> meshes_;
};

/// @brief The similar models of one model, from the open index.
struct SimilarAnswer {
    enum State : uint8_t {
        Ready,       ///< models is the answer (it may be empty)
        NoIndex,     ///< no index is open for this archive
        OldIndex,    ///< the index is from before the fingerprints
        NoMeshes,    ///< the entry is no model, or one without meshes to compare
        Failed,      ///< the index could not be read
    };
    State state = NoIndex;
    std::string why;                      ///< in plain words, for every state but Ready
    std::vector<SimilarModel> models;     ///< closest first, at most the cap asked for
    std::array<size_t, kSimilarKinds> found{};  ///< how many there are of each kind, before the cap
    size_t total = 0;                     ///< of all kinds, before the cap
};

/// Reads the index's fingerprints once per open index (kept in memory after that),
/// compares, and looks up textures and file ids. Any thread but the UI thread; calls wait
/// for each other.
SimilarAnswer similar_models(uint32_t base_id, size_t max = 500);

/// What two models with the same meshes are, by the textures each uses (ascending).
/// Without a known texture on both sides nothing is said about them.
SimilarKind same_mesh_kind(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b);

/// "Same mesh, other textures", "Shares 2 of 5 meshes", "Nearly the same shape, newer file", ...
std::string similar_text(const SimilarModel& m);
/// A word for @p k in the command line's answer: "recolour", "shares-meshes", ...
const char* similar_word(SimilarKind k);

} // namespace castlemist::extract
