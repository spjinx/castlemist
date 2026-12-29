/// @file
/// @brief export_world_folder: one WorldScene -> the world export folder
///        (docs/superpowers/specs/2026-10-15-world-export-design.md,
///        "Architecture", "Output folder", "Error handling").
///
/// Order of work (spec "Order of work" 1-8; Blender --to-fbx is the caller's step 9):
///  1. the cells the region keeps (a first partition without stats), so the
///     needed models are known: their props' models and the models of the zone
///     instances in them that opts.foliage keeps (world-foliage spec D7);
///  2. the model stage: each needed model loaded through ModelSource, its
///     textures filled from ModelSource::texture at the cap, written as a
///     VRChat folder models/<fileId>/ (root map_to_gltf_root(1)), measured
///     (triangles, textures, clips, dark decals, uv scroll) and released -- on
///     a bounded pool. Dat textures go once into the shared pool textures/
///     (<fileId>.png, referenced as ../../textures/<fileId>.png; ruling W8);
///     generated images and the Poiyomi maps go once per content into
///     textures/gen/ (<sha1 of the PNG>[_<Role>].png), and every material
///     gets a content key (Task 15d; the manifest's sharedMaterials). The
///     source's texture cache is then released (ruling W9);
///  3. partition_cells with those measurements;
///  4. the kept cells' terrain textures, on the pool;
///  5. each cell baked (albedo, water) and written (cells/<id>.glb), on the
///     pool; then, unless opts.unityTerrain is false, the unityTerrain tiles
///     (terrain/, world_unity_terrain.h), which set the Terrain trees' flag
///     bit 3; then each cell's foliage records (foliage/<id>.bin,
///     world_foliage.h; only when it has any and opts.foliage is not Off);
///  6. write_skybox into sky/;
///  7. probe.glb and the spawn (a ray down through CollisionIndex);
///  8. manifest.json, written last (atomically, core/write_atomic.h).
///
/// Errors: a model that fails to load or write is counted, marked failed and
/// its placements skipped; it never fails the export. A world::DatIoError from
/// the ModelSource, a folder that may not be written to, and a failed cell,
/// probe or manifest write stop it, and leave no manifest.json.
/// @ingroup exportgltf
#pragma once

#include "castlemist/exportgltf/sky_export.h"
#include "castlemist/exportgltf/texture_issues.h"
#include "castlemist/exportgltf/world_manifest.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/world/world_scene.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"

namespace castlemist::exportgltf {

/// @brief Where the export's models and textures come from.
class ModelSource {
public:
    virtual ~ModelSource() = default;
    /// Model `scene.models[index]`, textures header-only or decoded; null = failed. Thread-safe.
    virtual std::shared_ptr<ModelPreview> load(uint32_t index, uint32_t fileId) = 0;
    /// The same with another named set of its materials (world::PropModel::permutation, never 0).
    virtual std::shared_ptr<ModelPreview> load_permutation(uint32_t index, uint32_t fileId, uint64_t /*permutation*/) {
        return load(index, fileId);
    }
    /// decode_texture_capped result; null or empty mips = failed. Thread-safe.
    virtual std::shared_ptr<const CappedTexture> texture(uint32_t fileId, int maxSize) = 0;
    virtual extract::MissingTextureReason texture_failure(uint32_t) {
        return extract::MissingTextureReason::DecodeFailed;
    }
    /// Drops every cached texture (ruling W9: called after the model stage and
    /// after the terrain textures are fetched, so peak memory does not grow
    /// with the map). Callers keep the shared_ptrs they hold. Not concurrent
    /// with texture().
    virtual void release_textures() {}
    /// A dat file's bytes, decompressed (2026-10-25: model sound scripts and their ASND
    /// sounds); empty = missing or unread. Thread-safe.
    virtual std::vector<uint8_t> file(uint32_t /*fileId*/) { return {}; }
};

/// @brief What one export did. `dir` and `manifest` are UTF-8 paths.
struct WorldFolderReport {
    bool ok = false; std::string error, dir, manifest;
    size_t cells = 0, modelsWritten = 0, modelsFailed = 0, propsWritten = 0, propsSkipped = 0,
           chunksUnbaked = 0, animated = 0, animatedResolved = 0, clipsFailedDecode = 0;
    /// Of modelsFailed, the models with no drawable meshes: empty, not broken
    /// (review M2). The manifest gives them `status: "empty"` and counts them as
    /// counts.modelsEmpty (still inside counts.modelsFailed; final review M1).
    size_t modelsEmpty = 0;
    nlohmann::json foliage;                   ///< the manifest's counts.foliage, or null (no foliage written)
    std::map<std::string, double> seconds;    ///< world-cells, models, terrain-textures, cells, unity-terrain, sky, manifest
    std::map<std::string, uint64_t> bytes;    ///< prop-textures, terrain, geometry, sky, foliage, unity-terrain
    std::vector<std::string> warnings;        ///< the manifest's warnings
    std::vector<TextureIssue> missingTextures;
    /// WP04: the manifest's `materialFacts` rollup (shader facts per material: counts by source, by
    /// how the profile was chosen and by tier, and the default-profile AMATs with their unhandled
    /// lists and the fields their derived profile would change); null when no model was written.
    nlohmann::json materialFacts;
    /// export_world_materials only: models re-exported, and those whose material count differs from
    /// the target export's (a mismatch is also a warning).
    size_t materialsOnlyModels = 0, materialsOnlyCountMismatches = 0;
};

/// @brief Writes the world export folder @p dirUtf8 (see the file comment).
///
/// - Output folder: absent or empty, the export goes ahead; a previous world
///   export (is_world_export_folder) with opts.overwrite set has its contents
///   removed first; anything else is `error = "output folder not empty: <dir>"`
///   (with the reason when manifest.json is there but is not a world export).
/// - Paths past MAX_PATH (a deep folder: relative paths reach about 125
///   characters) are written through extended-length paths (src/exportgltf/
///   long_path.h), so nothing is dropped for its path length (review I4).
/// - @p sky may be null (no sky); so may opts.sky be false. write_skybox's
///   "no sky" (or any failure of its own) gives `sky: null` and a warning.
/// - opts.threads workers (0 = hardware_concurrency) share @p src; results are
///   kept by model / cell index, so the output does not depend on the count.
/// - Never throws: any exception becomes `error`, and leaves no manifest.json.
WorldFolderReport export_world_folder(const castlemist::world::WorldScene& scene, ModelSource& src,
                                      const sky::SkyInputs* sky, const std::string& dirUtf8,
                                      const WorldFolderOptions& opts);

/// @brief world-export --materials-only (WP04): an in-place material refresh's side folder.
///
/// Re-exports the models of the existing world export @p targetDirUtf8 (read only, never written)
/// into @p dirUtf8: models/<fileId>/materials.json, shader_facts.json (WP07: the shaderFacts table) and the textures they name
/// (textures/<fileId>.png, textures/gen/), through the same model stage as export_world_folder, so
/// material keys are computed exactly as there. The glb is built only to compute the keys and is
/// removed again; cells, terrain, foliage, sky, sounds, water, lights and FBX are not written.
///
/// - The models are the target manifest's models[] (status ok), by fileId; the texture cap comes from
///   its settings.maxTextureSize (any other setting does not reach a material).
/// - Writes materials_manifest.json (format "castlemist-world-materials"): models[] {fileId, index,
///   materials, materialKeys, darkDecalMaterials, uvScroll}, sharedMaterials, materialFacts and the
///   material count check against the target (a mismatch is a warning).
/// - @p dirUtf8 must be absent, empty, or a previous materials-only folder (opts.overwrite), and must
///   not be the target. Never throws.
WorldFolderReport export_world_materials(const castlemist::world::WorldScene& scene, ModelSource& src,
                                         const std::string& dirUtf8, const WorldFolderOptions& opts,
                                         const std::string& targetDirUtf8);

/// @brief True when @p dirUtf8/manifest.json parses as a JSON object whose
///        "format" is "castlemist-world" (the Unity postprocessor's test). Only
///        such a folder may be cleared by an overwrite (review I6): manifest.json
///        is a common name, and the clear removes everything.
bool is_world_export_folder(const std::string& dirUtf8);

/// @brief The report as JSON (for the CLI and export.log).
nlohmann::json report_json(const WorldFolderReport& r);

} // namespace castlemist::exportgltf
