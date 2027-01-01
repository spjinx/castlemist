/// @file
/// @brief One NPC as the Unity NPC importer's model folder (castlemist/npc/unity_folder.h).
///
/// The same steps as `gw2dat_cli npc-folder` (tools/gw2dat_cli/main.cpp), so the app's
/// "Export to Unity project" and the command line give Unity the same folder.

#include "castlemist/core/long_path.h"
#include "castlemist/npc/unity_folder.h"

#include "castlemist/npc/export.h"

#include "castlemist/exportgltf/far_copies.h"
#include "castlemist/exportgltf/gltf_export.h"
#include "castlemist/exportgltf/vrchat_export.h"
#include "castlemist/exportgltf/world_export.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/ripper/unity_export.h"
#include "castlemist/ripper/vrchat.h"

#include <algorithm>
#include <exception>
#include <system_error>

namespace castlemist::npc {

namespace {

std::string utf8(const std::filesystem::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

}  // namespace

UnityFolderResult export_npc_unity_folder(Gw2Dat& dat, const NpcRecord& record, size_t look,
                                          const std::filesystem::path& folder, bool fbx, const std::string& blender,
                                          const std::atomic<bool>* cancel, bool whole_body,
                                          core::JobProgress* progress, bool keep_far_copies) {
    namespace fs = std::filesystem;
    namespace eg = castlemist::exportgltf;
    UnityFolderResult r;
    r.folder = folder;
    if (progress) {
        progress->plan(fbx ? 2 : 1);
        progress->next("Saving the NPC and its textures");
    }
    try {
        NpcModel nm = npc_model(dat, record, look, whole_body);
        r.notes = nm.notes;
        if (!nm.model) {
            r.error = "This NPC has no body to export.";
            return r;
        }
        if (!keep_far_copies) r.farCopies = eg::leave_out_far_copies(*nm.model).meshes;
        // A dressed body has no model fileId: as npc-folder, a key past every fileId names it.
        const uint32_t key = record.model ? record.model : 0x80000000u + record.id;
        r.stem = record.model ? std::to_string(record.model) : "npc" + std::to_string(record.id);
        std::error_code ec;
        core::make_dirs(folder, ec);
        eg::VrchatFolderOptions vo;
        vo.gltf.rootMatrix = eg::map_to_gltf_root(1.0);
        vo.gltf.uv1CopyToUv4 = true;
        vo.gltf.vertexColors = true;
        vo.gltf.exportLods = true;
        const eg::VrchatFolderResult w = eg::write_vrchat_folder(*nm.model, utf8(folder), r.stem, key, vo);
        if (!w.ok) {
            r.error = w.error.empty() ? std::string("The export failed.") : w.error;
            return r;
        }
        r.warnings = w.warnings;
        r.missingTextures = w.missingTextures;
        r.clips = nm.model->animClips.size();
        r.emitters = nm.model->emitters.size();
        std::vector<std::string> glbs{w.glb};   // what Blender converts: this export's files, no other
        // The meshes its particle emitters draw, beside it (ParticleEffects reads them by fileId).
        for (const auto& em : nm.model->emitters) {
            if (!em.hasMesh || !em.meshFileId) continue;
            const fs::path mesh = folder / (std::to_string(em.meshFileId) + ".glb");
            const std::string meshUtf8 = utf8(mesh);
            if (std::find(glbs.begin(), glbs.end(), meshUtf8) != glbs.end()) continue;   // two emitters, one mesh
            if (auto mm = load_model_by_fileid(dat, em.meshFileId)) {
                if (!keep_far_copies) r.farCopies += eg::leave_out_far_copies(*mm).meshes;
                const eg::GltfExportResult er = eg::export_model_gltf(*mm, meshUtf8, {.rootRotation = eg::kHangingRoot});
                r.missingTextures.insert(r.missingTextures.end(), er.missingTextures.begin(), er.missingTextures.end());
                if (er.ok) glbs.push_back(meshUtf8);
            }
        }
        eg::sort_texture_issues(r.missingTextures);
        r.missingTextures.erase(std::unique(r.missingTextures.begin(), r.missingTextures.end()), r.missingTextures.end());
        r.ok = true;
        if (fbx && progress) progress->next("Making the FBX in Blender");
        if (fbx) r.fbx = ripper::convert_files_to_fbx(utf8(folder), glbs, r.fbxLog, blender, cancel, progress);
        else r.fbxLog = "not asked";
    } catch (const std::exception& e) {
        r.ok = false;
        r.error = std::string("The export failed: ") + e.what();
    } catch (...) {
        r.ok = false;
        r.error = "The export failed.";
    }
    return r;
}

std::string unity_npc_source(const NpcRecord& record, size_t look) {
    return "npc " + std::to_string(record.id) + (look ? " look " + std::to_string(look) : std::string());
}

castlemist::exportgltf::UnityExportSummary export_npc_unity(Gw2Dat& dat, const NpcRecord& record, size_t look,
                                                            const castlemist::exportgltf::UnityTarget& t, bool fbx,
                                                            const std::string& blender,
                                                            const std::atomic<bool>* cancel,
                                                            UnityFolderResult* detail, bool whole_body,
                                                            core::JobProgress* progress, bool keep_far_copies) {
    namespace eg = castlemist::exportgltf;
    eg::UnityExportSummary s = ripper::unity_summary_of(t);
    const eg::UnityClaim claim = eg::claim_unity_target(t);
    if (!claim.ok) {
        s.error = claim.why;
        return s;
    }
    UnityFolderResult r = export_npc_unity_folder(dat, record, look, claim.writeTo, fbx, blender, cancel, whole_body, progress,
                                                  keep_far_copies);
    s.ok = r.ok;
    s.error = r.error;
    ripper::unity_check_fbx(s, fbx, r.fbx, r.fbxLog);
    eg::unity_add_texture_issues(s, r.missingTextures);
    if (s.ok) eg::unity_apply_commit(s, eg::commit_unity_export(t, claim));
    else eg::abandon_unity_export(t, claim);
    if (s.ok) eg::unity_add_note(s, eg::far_copies_note(r.farCopies));
    if (!s.ok && !r.fbx && fbx && r.ok) r.fbxLog = s.fbxWhy;
    r.folder = t.folder;
    // Blender's log names the staging folder, which is gone now: name the export folder instead.
    for (const std::string stage = utf8(claim.writeTo); !stage.empty();) {
        const size_t at = r.fbxLog.find(stage);
        if (at == std::string::npos) break;
        r.fbxLog.replace(at, stage.size(), utf8(t.folder));
    }
    if (detail) *detail = std::move(r);
    return s;
}

}  // namespace castlemist::npc
