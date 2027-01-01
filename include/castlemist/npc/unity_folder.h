/// @file
/// @brief One NPC as the model folder the Unity package's NPC importer reads
///        (Castlemist > Import NPC Model Folder): what `gw2dat_cli npc-folder --fbx`
///        writes under models/<model>/, written straight into a given folder.
/// @ingroup npc

#pragma once

#include "castlemist/core/job_progress.h"
#include "castlemist/exportgltf/texture_issues.h"
#include "castlemist/exportgltf/unity_project.h"
#include "castlemist/npc/catalogue.h"

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

struct Gw2Dat;

namespace castlemist::npc {

/// What export_npc_unity_folder wrote.
struct UnityFolderResult {
    bool ok = false;                   ///< the glb and materials.json were written (the .fbx may still be missing)
    std::string error;                 ///< why not
    std::filesystem::path folder;      ///< the folder written into
    std::string stem;                  ///< "<model fileId>", or "npc<id>" for a dressed body: the files' stem
    bool fbx = false;                  ///< Blender made the .fbx files
    std::string fbxLog;                ///< Blender's log tail, or why it didn't run ("Blender not found")
    size_t clips = 0, emitters = 0;
    size_t farCopies = 0;              ///< far copies left out of the .glb files (exportgltf/far_copies.h)
    std::vector<std::string> notes;    ///< npc_model's notes (a look that could not dress the body, ...)
    std::vector<std::string> warnings; ///< the materials' warnings (materials.json)
    /// Textures that could not be written: the body's and its emitter meshes'.
    std::vector<castlemist::exportgltf::TextureIssue> missingTextures;
};

/// The NPC's body (npc_model, look @p look) into @p folder as a world-model folder: <stem>.glb with its LODs,
/// materials.json, Textures/, _particles.json, its emitters' mesh .glb files, in the world's frame (as a world
/// export writes a model), then, with @p fbx, the .glb files it wrote (and no other) to .fbx in one Blender
/// session (ripper::convert_files_to_fbx; @p progress is told both steps; @p blender empty: found; the textures the .fbx links to in
/// FBX_Images/ beside them). @p whole_body: with the body parts the NPC's armor covers. The Unity importers of an NPC know no far level, so the far copies are left out
/// unless @p keep_far_copies. Files of the same name are overwritten; nothing is removed. Never throws.
UnityFolderResult export_npc_unity_folder(Gw2Dat& dat, const NpcRecord& record, size_t look,
                                          const std::filesystem::path& folder, bool fbx,
                                          const std::string& blender = {},
                                          const std::atomic<bool>* cancel = nullptr, bool whole_body = false,
                                          core::JobProgress* progress = nullptr, bool keep_far_copies = false);

/// @p record as the NPC importer's folder in a Unity project, at target @p t (planned by the caller,
/// exportgltf::plan_unity_export with source unity_npc_source): claimed, written into the staging folder
/// by export_npc_unity_folder, then committed (exportgltf/unity_project.h). The app's and the CLI's
/// export. @p detail, when given, receives the folder export's result. Never throws.
castlemist::exportgltf::UnityExportSummary export_npc_unity(Gw2Dat& dat, const NpcRecord& record, size_t look,
                                                            const castlemist::exportgltf::UnityTarget& t, bool fbx,
                                                            const std::string& blender = {},
                                                            const std::atomic<bool>* cancel = nullptr,
                                                            UnityFolderResult* detail = nullptr,
                                                            bool whole_body = false,
                                                            core::JobProgress* progress = nullptr,
                                                            bool keep_far_copies = false);

/// The marker's source for an NPC export: "npc <id>" ("npc <id> look <k>" for look k > 0).
std::string unity_npc_source(const NpcRecord& record, size_t look);

}  // namespace castlemist::npc
