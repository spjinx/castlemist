/// @file
/// @brief Model LODs for the world export (Task 15b): the client's switch-distance
///        rules, the LOD levels a model's meshes give, and the manifest's `lods`.
///
/// Research: docs/research/gw2-model-lods.md (amendment 2026-10-17: the client's
/// rule, from static disassembly of Gw2-64.exe). In short:
///   * a MODL mesh has LOD0 (`indices`) plus `lods[]` index sets over the same
///     vertices; the client selects level 0, 1 or 2 (two distances), so at most
///     3 levels are exported (kMaxLodLevels);
///   * the model's distances are 3500 / 7500 model units, each replaced by
///     `ModelFileData.lodOverride[k]` when it is > 0, clamped to 100 000
///     (model ctor 0x140cf8184, model load 0x140cf7b50);
///   * a prop with MapPropFlags bit 16 (OVERRIDE_LOD) and lod1 / lod2 not both 0
///     replaces them with lod1 / lod2, negatives made 0 and clamped to 100 000
///     (PrProp 0x140cb3f05 -> model setter 0x140cfa0e0);
///   * the level is picked from the camera's 3D distance to the model's bounds
///     against distance_k x (the instance's largest axis scale) x a global 1.0
///     (0x140cf9010; the global is .data 0x1425927f8, initial 1.0, UNPROVEN that
///     it stays 1), with a 75-unit hysteresis that Unity's LODGroup has no
///     counterpart for.
/// Because the switch distance scales with the instance, a Unity screen-relative
/// height computed from the prefab's own size and the model distance is the same
/// for every instance (UnityLods.ScreenHeight in the importer).
/// @ingroup exportgltf
#pragma once

#include "castlemist/extract/model_lod_view.h"
#include "castlemist/extract/model_types.h"

#include <cstdint>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"

namespace castlemist::exportgltf {

/// MapPropFlags bit 16, OVERRIDE_LOD (g_MapPropFlagNames[16]; Gw2-64.exe 0x140cb3f05).
inline constexpr uint32_t kPropFlagOverrideLod = 1u << 16;
/// The client's model defaults, model units (Gw2-64.exe 0x141ae20d0, 0x141ee186c).
inline constexpr float kLodDefaultDistance[2] = {3500.0f, 7500.0f};
/// The client's clamp on every switch distance (0x141b991f4).
inline constexpr float kLodMaxDistance = 100000.0f;
/// LOD0..LOD2: the client selects from two distances.
inline constexpr int kMaxLodLevels = 3;
/// The stand-in flags and test live with the mesh type (extract/model_lod_view.h), so the
/// model viewer shares them; re-exported here for the export's callers.
using castlemist::extract::kMeshFlagLodProxy;
using castlemist::extract::kMeshFlagLodProxy2;
using castlemist::extract::mesh_is_lod_proxy;

/// @brief Appends the model's authored cloth pieces (ModelPreview::clothPieces) as static
///        meshes named "cloth" in their rest shape, as the client draws them (a vendor
///        curtain such as 3135444 is cloth plus a "lod" stand-in, nothing else). Normals
///        that disagree with the winding are flipped (the ripper's add_cloth_meshes rule).
///        Cloth that is among the meshes already only gets its wave mask.
///        Returns the meshes added.
int append_cloth_meshes(ModelPreview& m);

/// @brief The parts of @p m (ModelMeshCPU::sourceIndex, ascending) a placement with clip
///        @p animSequence (0: none) never shows. With no clip, or one the model lacks: what its
///        rest pose hides (extract/clip_visibility.h). Playing: what stays hidden for the whole
///        clip, so a part that comes and goes is kept. Far stand-ins are not listed.
std::vector<int> placed_hidden_parts(const ModelPreview& m, uint64_t animSequence);

/// @brief The parts of @p m that none of @p clips (places in ModelPreview::animClips) ever shows, as
///        placed_hidden_parts lists them.
std::vector<int> clips_hidden_parts(const ModelPreview& m, const std::vector<int>& clips);
/// @brief The parts of @p m that are hidden at @p seconds of clip @p clip, as placed_hidden_parts lists them.
std::vector<int> clip_hidden_parts_at(const ModelPreview& m, int clip, float seconds);

/// @brief Leaves @p m with the meshes its placements draw up close: empty ones go, its far stand-ins go (they
///        lie over the real meshes; a model of stand-ins only keeps the nearest), and so do the
///        parts every placement hides. @p sequences: the placements' clips, each once, 0 for
///        a placement without one. Sets ModelPreview::placedHidden. Returns the meshes taken out.
int keep_placed_parts(ModelPreview& m, const std::vector<uint64_t>& sequences);

/// @brief The cloth wave mask of a cloth mesh, in its vertex colour: R = 1 - w, w the vertex's
///        distance across the cloth from the pinned prefix (the first @p lockCount vertices,
///        ClothPieceCPU::lockCount) over the farthest, so 1 at the pins (still) and 0 at the
///        free edge; G, B, A white. A mesh without colours reads white: it never moves. The
///        castlemist shaders' wave block (Castlemist/GW2 _UseWave) displaces by w. False (no
///        colours) without pins or with every vertex pinned.
bool cloth_wave_weights(ModelMeshCPU& mesh, uint32_t lockCount);

/// @brief Appends the model's lightning bolts (ModelPreview::lightning) as meshes named
///        "lightning": per node-tree edge, two crossed strips from the parent node's joint to
///        the child's (bind pose), skinned to both joints (weight along the strip), so they
///        follow the model's animation. castlemist's own reading of a still bolt (variance
///        and noise 0, as the chain bolts of 3442863 store): width = the thickness
///        {min, max} midpoint (stored [5, 5] for a constant), U = distance / texScale +
///        texOffset, V across texRange, vertex colour colorBegin[0] (ARGB) with the opacity
///        midpoint. Jittering bolts are drawn straight.
///        Edges with an unresolved joint are skipped. Returns the meshes added.
int append_lightning_meshes(ModelPreview& m);

/// @brief The glTF node name of model mesh @p i (model_export.cpp): "<meshName>_<i>",
///        or "<stem>_mesh<i>" when the file did not name the mesh.
std::string mesh_node_name(const ModelPreview& m, size_t i, const std::string& stem);

/// @brief The model's switch distances: lodOverride[k] when > 0 (clamped to
///        kLodMaxDistance), else kLodDefaultDistance[k]. @p fromFile[k] says which.
void model_lod_distances(const float lodOverride[2], float out[2], bool fromFile[2]);

/// @brief A placement's own distances: true, with @p out, when @p flags has
///        OVERRIDE_LOD and lod1, lod2 are not both 0; each is then made 0 when
///        negative and clamped to kLodMaxDistance (the client's setter). False
///        (the model's distances apply) otherwise, or when either is not finite.
bool prop_lod_override(float lod1, float lod2, uint32_t flags, float out[2]);

/// @brief A mesh is drawn (and exported) when it has vertices and >= 3 LOD0 indices
///        (write_meshes' rule).
bool mesh_drawable(const ModelMeshCPU& m);

/// @brief The index set mesh @p m draws at @p level: the highest level j <= level
///        whose set has >= 3 indices; -1 = LOD0 (`indices`), else an index into
///        `lodIndices` (j - 1). A mesh without its own level repeats its coarser one,
///        as the map renderer's flatten does (whether the client hides it is UNPROVEN).
int mesh_lod_source(const ModelMeshCPU& m, int level);

/// @brief 1 + the highest level any drawable mesh has its own set for, capped at
///        kMaxLodLevels; 1 = no LODs. Stand-in meshes (kMeshFlagLodProxy) are not counted.
int model_lod_levels(const ModelPreview& m);

/// @brief True when every drawable mesh of @p m is a stand-in (kMeshFlagLodProxy or kMeshFlagLodProxy2) and
///        there is at least one: Unity then draws its far stand-ins as LOD0 (LodGroups.EffectiveFar).
bool model_is_standins_only(const ModelPreview& m);

/// @brief Triangles drawn at each of @p levels levels (mesh_lod_source per mesh),
///        stand-in meshes left out (model_lods_json's farTriangles) -- unless the model is stand-ins only
///        (model_is_standins_only): then every level is its farTriangles, what Unity draws (R13-3).
std::vector<uint64_t> model_lod_triangles(const ModelPreview& m, int levels);

/// @brief False when all far stand-ins of @p m are marked by their name only (kMeshFlagLodByName)
///        and their box falls short of the ordinary meshes' box by more than a tenth of its
///        diagonal on some side: a copy of one part (3135489, one of a gate's 71). As the far
///        level it would make the rest of the model vanish far away.
bool named_far_copies_cover(const ModelPreview& m);

/// @brief The manifest's models[].lods: {levels, distances [2], distanceSource
///        ["lodOverride" | "default"] x2, lodOverride ([2] as stored, or null when
///        the MODL version has no field), triangles [levels], farMeshes [the node
///        names of the stand-in meshes, mesh_node_name with @p stem], farTriangles,
///        hiddenMeshes [the flag-1 stand-ins of a model that also has flag-4 ones: drawn
///        at no level]}. farMeshes are the flag-4 stand-ins, or the flag-1 ones when there
///        are none. Stand-ins that do not cover the model (named_far_copies_cover) are hidden too.
nlohmann::json model_lods_json(const ModelPreview& m, const std::string& stem = std::string());

} // namespace castlemist::exportgltf
