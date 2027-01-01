/// @file
/// @brief The world export's manifest.json (version 1), the settings it
///        carries and the map-space -> Unity transform of each placement
///        (docs/superpowers/specs/2026-10-15-world-export-design.md
///        "manifest.json (version 1)", D3 "UNPROVEN settings that travel", D5, D7).
///
/// Every Unity value is in the frame the Unity importer sees with
/// ModelImporter.bakeAxisConversion = true (measured by the frame probe, Task 1):
/// world/frame.h's map_to_unity, (x, y, z) -> (x, -z, y), det +1, in map units
/// (unityScale is applied by the importer on the map's root, never here).
///
/// The committed schema is tools/world/castlemist-world.schema.json
/// (`$id` castlemist-world/1); tests/test_exportgltf_world.cpp keeps the writer
/// and the schema in step.
/// @ingroup exportgltf
#pragma once

#include "castlemist/core/job_progress.h"
#include "castlemist/world/frame.h"
#include "castlemist/world/cells.h"
#include "castlemist/world/terrain_blend.h"
#include "castlemist/world/world_scene.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"

namespace castlemist::exportgltf {

/// @brief The manifest's major version (spec "Versioning"): adding an optional
///        field keeps it; renaming, removing or changing a meaning bumps it.
inline constexpr int kWorldManifestVersion = 1;

/// @brief A placement as a Unity local transform under its Cell node: position
///        t in map units relative to the cell origin (Unity axes; unityScale is
///        not applied here, the importer applies it on the map root, ruling W7),
///        rotation quaternion r (x, y, z, w; w >= 0) and one uniform scale s.
struct UnityTrs { float t[3]; float r[4]; float s; };

/// @brief U = world::map_matrix_to_unity(M with its translation minus @p cellOrigin);
///        t = U's translation, s = |U col0|, r = the rotation U3 / s (Shepperd's
///        method, w >= 0). False -- and nothing a caller may write -- when any input
///        or result is not finite, s <= 0, det(U3) <= 0 (a mirror), the column
///        lengths differ by more than 1e-4 relative (non-uniform scale), the
///        columns are not orthogonal within 1e-4 relative (shear), or the bottom
///        row is not (0, 0, 0, 1): none of those is a uniform scale times a
///        rotation, so a quaternion would silently be wrong.
bool unity_trs(const float mapWorld[16], const float cellOrigin[3], UnityTrs& out);

/// @brief Which zone instances become foliage records (world-foliage spec D7, CLI
///        `--foliage off|colliders|all`): none; the Collider-source instances only
///        (flag bit 0); or every instance scene.zones holds (All = whatever
///        scene.zones.mode built). Declared here for WorldFolderOptions;
///        world_foliage.h holds the records.
enum class FoliageExport : uint8_t { Off, Colliders, All };

/// @brief The world folder export's options (spec "Front end"; pinned values in
///        the plan's Global Constraints).
struct WorldFolderOptions {
    int texelsPerChunk = 256, waterTexelsPerChunk = 32, maxTextureSize = 512, threads = 0;   ///< threads 0 = hardware_concurrency
    castlemist::world::CellBudget budget;
    castlemist::world::ChunkRegion region;
    float groundRepeats = castlemist::world::kGroundRepeatsPerChunk;   ///< only for a chunk that stores no repeat (materials note §1.6)
    bool srgbColour = true;
    float unityScale = castlemist::world::kMetresPerMapUnit;   ///< metres per map unit: one map unit is one inch (world/frame.h)
    bool sky = true, collision = true, overwrite = false;
    /// Bake the approximate sky (sky_export.h SkyExportOptions::approximate);
    /// off by default, recorded as the manifest setting skyApproximate.
    bool skyApproximate = false;
    /// "3D stars" (star_export.h): the sky is baked without its stars and they go out as
    /// environment.stars, which the Unity importer builds as a live dome. CLI --stars-3d.
    bool stars3d = false;
    /// Foliage records (world-foliage spec D7). All is also File > Export World (Map)...'s choice.
    FoliageExport foliage = FoliageExport::All;
    /// The unityTerrain tiles (world-foliage spec D7, world_unity_terrain.h); CLI --no-unity-terrain clears it.
    bool unityTerrain = true;
    /// With unityTerrain: the painted ground layers too (world_splats.h), in terrain-splats~/ (Unity skips a folder whose name
    /// ends in ~), for the Unity importer's MicroSplat ground; CLI --no-ground-layers clears it.
    bool groundLayers = true;
    /// Model sounds (2026-10-25, sound_export.h): each model's sound script as a sounds sidecar
    /// and its audio files; CLI --no-sounds clears it.
    bool sounds = true;
    /// "Prop and weather sounds" (map_sound_export.h): the sound scripts the content packs bind to
    /// placed props and to the env blocks' weather words, as audio/map_sounds.json and its sound files;
    /// CLI --no-map-sounds clears it. Needs the map's content read (WorldScene::mapDef.soundsRead).
    bool mapSounds = true;
    /// When set and it becomes true, export_world_folder stops at the next
    /// model, cell or stage with error "export cancelled" and no manifest.json
    /// (review I5: the GUI sets it when the app is closed during an export).
    /// The sky stage gets it too (SkyExportOptions::cancel, R24 M1), so a
    /// sky file another program holds is not waited out after it is set.
    const std::atomic<bool>* cancel = nullptr;
    /// Told each stage as a step, with how many models and cells are done: 3 steps, 4 with the sky.
    core::JobProgress* progress = nullptr;
};

/// @brief One entry of the manifest's `settings`: status is "UNPROVEN",
///        "castlemist's choice" or "measured"; source names the doc section.
struct ManifestSetting { std::string name; nlohmann::json value; std::string status, source; };

/// @brief The spec D3 table, plus texelsPerChunk, waterTexelsPerChunk,
///        maxTextureSize, the three cell budgets, unityScale, ambient and the
///        measured Unity axis setting, then the world-foliage spec D11 rows that
///        apply to the export (every `zone*` and `foliage*` row, and
///        lodCullFovDeg; the terrain rows come with the unityTerrain block).
///        `zoneScatter` and the D5 rule rows follow @p scene's zones.mode
///        (Colliders when @p scene is null). The vector has a fixed order; the
///        manifest's `settings` object is keyed by name, so its JSON is key-sorted.
std::vector<ManifestSetting> world_export_settings(const WorldFolderOptions& o,
                                                   const castlemist::world::WorldScene* scene = nullptr);

/// @brief One model folder as the model stage wrote it. `index` is the
///        scene.models index; empty paths are written as null. meshes,
///        materialCount and wind (true / false / null, world_foliage.h
///        model_wind) feed the manifest's foliage.models (world-foliage spec D7);
///        they are not written into models[].
struct ManifestModel { uint32_t index = 0, fileId = 0; bool ok = false;
                       /// Loaded, but no drawable meshes: `status: "empty"` (not ok, not failed).
                       bool empty = false;
                       std::string error, folder, glb, materials;
                       /// The model's sounds sidecar (sound_export.h), "" = none.
                       std::string sounds;
                       /// The model's own sound script (ModelFileData.soundScript), 0 = none.
                       uint32_t soundScript = 0;
                       uint64_t triangles = 0, textureBytes = 0; std::vector<std::string> clips, darkDecalMaterials;
                       nlohmann::json uvScroll = nlohmann::json::array();
                       int meshes = 0, materialCount = 0; nlohmann::json wind;
                       std::vector<std::string> tintMaterials;   ///< foliage.models[].tintMaterials
                       /// world_lods.h model_lods_json, written as models[].lods; null = left out.
                       nlohmann::json lods;
                       /// Task 15d: per materials.json entry, its material key
                       /// (models[].materialKeys, left out when empty).
                       std::vector<std::string> materialKeys;
                       /// world_looks.h model_looks_json, written as models[].looks; empty = left out.
                       nlohmann::json looks;
                       /// The named set of materials this entry has (world::PropModel::permutation as a
                       /// word), "" = the model's first; written as models[].permutation when set.
                       std::string permutation;
                       /// models[].colorMaterials: the materials that take instances[].color.
                       std::vector<std::string> colorMaterials;
                       /// models[].colorLayers: the materials with more than one colour texture (gw2-map-layers.md).
                       nlohmann::json colorLayers = nlohmann::json::array();
                       /// models[].hiddenParts: clip name ("" = none) -> the mesh nodes it hides; null = left out.
                       nlohmann::json hiddenParts; };

/// @brief One written cell. Empty albedo / water paths are written as null.
///        An empty foliageFile writes `foliage: null`; else {file, records,
///        colliderTrees, triangles, colors when it has any} (world-foliage spec "manifest.json additions").
struct ManifestCell { const castlemist::world::Cell* cell = nullptr; std::string glb, albedo, water; int albedoW = 0, albedoH = 0;
                      size_t colliderParts = 0, colliderTriangles = 0;
                      std::vector<uint32_t> propColliders;   ///< props with their own PropCollider_<prop> node
                      std::string foliageFile, foliageColors; size_t foliageRecords = 0, colliderTrees = 0; uint64_t foliageTriangles = 0; };

/// @brief Everything world_manifest_json needs. `sky` and `spawn` are null or
///        their spec objects; only the schema's keys are copied (sky: json,
///        default, equirect; spawn: map, with unity always recomputed as
///        map_to_unity(map)), and one missing its required keys is written as null;
///        `light` null is built from scene->environment.light (world_light_json);
///        `counts` supplies chunksUnbaked, animated, animatedResolved and
///        clipsFailedDecode (missing ones are 0; the rest are computed), and
///        `counts.foliage` supplies scatter, density, skipped and failedModel.
///        `warnings` are the export's own, written after the scene's.
///        `foliage` is foliage_manifest_json's block (world_foliage.h), or null:
///        then neither `foliage` nor `counts.foliage` is written.
struct WorldManifestInput {
    const castlemist::world::WorldScene* scene = nullptr; const WorldFolderOptions* opts = nullptr;
    std::vector<ManifestModel> models; std::vector<ManifestCell> cells;
    nlohmann::json sky, light, spawn, counts; std::vector<std::string> warnings;
    nlohmann::json foliage;
    /// write_unity_terrain's block (world_unity_terrain.h), or null = left out. When it is an
    /// object, the settings gain unity_terrain_settings()'s rows and counts.foliage (with the
    /// foliage block) gains terrainTrees and detailRecords, the tiles' sums.
    nlohmann::json unityTerrain;
    nlohmann::json textures;   ///< {dir: string, count: integer >= 0} (ruling W8) or null = left out
    /// Task 15d: {generatedMaps: {dir, count, bytes, bytesRequested}, entries: [{key, name,
    /// model, material, slots, models, usedByMeshes}]}, written as sharedMaterials; null = left out.
    nlohmann::json sharedMaterials;
    std::function<std::string(uint32_t propIndex)> clipOf;   ///< "" = null
    /// instances[].look: a prop's position in its model's looks, -1 = the model as it is.
    std::function<int(uint32_t propIndex)> lookOf;
    /// The decoded colour lookup texture: {fileId, path (relative to the folder),
    /// layout} or null; environment.effect.clut is set only when fileId matches.
    nlohmann::json environmentClut;
    /// The particle field textures written: {"<fileId>": path relative to the folder} or null.
    nlohmann::json particleFieldTextures;
    /// The cloud layer textures written: {"<fileId>": path relative to the folder} or null.
    nlohmann::json cloudTextures;
    /// The texture sky cards' textures written: {"<fileId>": path relative to the folder} or null.
    nlohmann::json cardTextures;
    /// environment.stars as write_live_stars() returned it (star_export.h), or null = left out.
    nlohmann::json liveStars;
    /// The water preset's textures written (fileId string -> "environment/water_<fileId>.png"), 2026-10-25.
    nlohmann::json waterTextures;
    /// WP07: the cube chunk's cubemap files written: {"<fileId>": {file: path relative to the folder or null,
    /// format: "dds-cube" | the first four bytes | null}}, or null.
    nlohmann::json cubemapFiles;
};

/// @brief The manifest's `environment` (null without an env chunk): slot
///        @p presetIndex (else 0) of dataGlobal lighting (every light, unityForward
///        = map_to_unity(normalised direction), as light.sun's), haze and effect
///        (each falling back to slot 0), and the dataLocalArray zones that have
///        haze and shapes. Raw GW2 values; colours R, G, B(, A) 0..1. @p clut is
///        WorldManifestInput::environmentClut. particleFields / particleFieldCutouts: dataGlobal's,
///        raw, with each field's texture path from @p fieldTextures. clouds: dataGlobal's
///        cloud layers (docs/research/gw2-sky.md §10), raw, every attribute set, with
///        each layer's texture path from @p cloudTextures. skyCards: dataGlobal's sky cards
///        (gw2-sky.md §9), raw, day and night, each texture's path from @p cardTextures.
nlohmann::json world_environment_json(const castlemist::model::Extractor::MapSky& sky, int presetIndex,
                                      const nlohmann::json& clut, const nlohmann::json& fieldTextures = nullptr,
                                      const nlohmann::json& cloudTextures = nullptr,
                                      const nlohmann::json& cardTextures = nullptr);

/// @brief The manifest's `light` (spec D5, amended in Task 13): MapEnvLight::sunDir
///        as parsed from the env chunk is the direction the light travels (map
///        space, up = -Z: day presets store z > 0), so unityForward =
///        map_to_unity(sunDir), blenderDirection = map_to_blender(sunDir) and
///        sun.toSun = -sunDir (toward the sun); colours and intensities raw,
///        ambient = fillColor * min(fillIntensity, 1) (castlemist's choice).
nlohmann::json world_light_json(const castlemist::model::Extractor::MapEnvLight& l);

/// @brief The manifest of spec "manifest.json (version 1)".
///
/// - `models` is in.models in order; an instance's `model` is its position in
///   that array (the scene index is `models[k].index`).
/// - An instance is written when its model is in in.models with ok set and
///   unity_trs succeeds. Instances whose unity_trs fails are omitted and counted
///   in counts.propsSkipped with a warning "props: <n> placements with a
///   non-uniform or degenerate transform skipped"; those of a failed or missing
///   model likewise ("props: <n> placements of failed or missing models skipped").
/// - counts.props = sum of the cells' props, propsWritten + propsSkipped = props.
/// - Foliage (world-foliage spec "manifest.json additions"), only when in.foliage
///   is an object: `foliage` is in.foliage (null-and-left-out, warned, when it
///   holds a non-finite number); every cell gets `foliage` ({file, records,
///   colliderTrees, triangles} or null; always null without in.foliage);
///   counts.foliage.records / colliderTrees are the cells' sums, modelsFoliageOnly
///   the foliage models no written cell's prop uses, and scatter, density,
///   skipped, failedModel come from in.counts.foliage.
/// - warnings: scene->warnings as is, then in.warnings, then one line per
///   UNPROVEN setting ("settings: <name> ... UNPROVEN ..."), the flat-water note
///   (world_cell.h kFlatWaterNote) when the map has a plane but no preset, and
///   the skip lines above.
/// - Non-finite numbers (ruling W6) are never written, and never as null where
///   the schema wants a number. Each case gets a warning naming the field:
///   a non-finite value in an optional block (light, sky, spawn, water,
///   frameProbe) makes that block null; one in a cell's rect, origin or
///   budget.textureMB drops the cell (its placements count as skipped:
///   "props: <n> placements in dropped cells skipped"); non-finite map bounds
///   make `bounds` null; a non-finite option (unityScale, groundRepeats,
///   budget.maxTextureMB) is replaced by its default; a non-finite water plane z
///   makes the cells' water null; a non-finite chunk size leaves terrain.chunkSize
///   out. The result always validates against the schema.
nlohmann::json world_manifest_json(const WorldManifestInput& in);

/// @brief The "piece" block of an exported piece of a map: `rect` and `mapBounds` (x0, y0, x1, y1) in the map's own
///        numbers, `sizeMetres`, and `moved`: a place in the files plus this is its place in the map.
nlohmann::json map_piece_json(const castlemist::world::MapPiece& p);

/// @brief After the Blender FBX step (Task 11): sets `cells[].fbx`, `models[].fbx`
///        and `frameProbe.fbx` to the relative path of each .fbx that exists next
///        to its .glb (same stem), and to null where none does; rewrites
///        `<exportDir>/manifest.json` atomically (core/write_atomic.h).
///        Returns the count set. 0, and nothing written, when there is no
///        readable manifest or the write fails.
/// @param exportDirUtf8 The export folder, UTF-8.
size_t set_manifest_fbx(const std::string& exportDirUtf8);

} // namespace castlemist::exportgltf
