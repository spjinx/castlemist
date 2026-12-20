// A model or avatar straight into a Unity project (castlemist/ripper/unity_export.h).

#include "castlemist/ripper/unity_export.h"

#include <exception>

#include "castlemist/extract/model_types.h"

namespace castlemist::ripper {

namespace {

namespace eg = castlemist::exportgltf;
namespace fs = std::filesystem;

std::string to_utf8(const fs::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

/// The claim failed: a summary saying why.
eg::UnityExportSummary refused(const eg::UnityTarget& t, const std::string& why) {
    eg::UnityExportSummary s = unity_summary_of(t);
    s.error = why;
    return s;
}

} // namespace

std::string unity_blender_why(const std::string& said) {
    if (said.rfind("Blender not found", 0) == 0) return "Blender wasn't found";
    if (said.rfind("conversion script missing", 0) == 0) return "Castlemist's Blender script is missing";
    if (said.rfind("Blender skipped", 0) == 0) return "Blender was turned off";
    if (said == "export cancelled" || said.find("export cancelled") != std::string::npos) return "the export was stopped";
    if (said == "not asked") return "the .fbx step was turned off";
    return "Blender failed (its log is in the folder)";
}

bool unity_avatar_can_commit(bool replacing, bool animatorMade, const std::string& animatorError, std::string& why) {
    if (!replacing || animatorMade || animatorError == "not asked") return true;
    // The new avatar without its moves beside the old export's .animator.json would not
    // match: keep the earlier export whole instead.
    why = "Castlemist couldn't make the GW2 moves (" +
          (animatorError.empty() ? std::string("no animator") : animatorError) + "). Your last export is unchanged.";
    return false;
}

eg::UnityExportSummary unity_summary_of(const eg::UnityTarget& t) {
    eg::UnityExportSummary s;
    s.kind = t.kind;
    s.assetsPath = t.assetsPath;
    s.folder = t.folder;
    s.replaced = t.exists;
    s.renamed = t.renamed;
    return s;
}

eg::UnityExportSummary export_unity_model(const ModelPreview& model, const eg::UnityTarget& t, uint32_t fileId,
                                          VrchatOptions vrc, const std::function<void(const fs::path&)>& extra,
                                          VrchatModelReport* detail) {
    const eg::UnityClaim claim = eg::claim_unity_target(t);
    if (!claim.ok) return refused(t, claim.why);
    eg::UnityExportSummary s = unity_summary_of(t);
    VrchatModelReport r;
    try {
        vrc.save_blend = false;
        r = export_vrchat_model(model, to_utf8(claim.stage), t.name, fileId, vrc);
        if (r.ok && extra) extra(claim.writeTo);
    } catch (const std::exception& e) {
        r.ok = false;
        r.error = std::string("The export failed: ") + e.what();
    }
    s.ok = r.ok;
    s.error = r.error;
    s.fbx = !r.fbx.empty();
    if (!s.fbx) s.fbxWhy = unity_blender_why(r.blender);
    eg::unity_add_texture_issues(s, r.missingTextures);
    if (r.ok) eg::unity_apply_commit(s, eg::commit_unity_export(t, claim));
    else eg::abandon_unity_export(t, claim);
    if (detail) *detail = std::move(r);
    return s;
}

eg::UnityExportSummary export_unity_avatar(const character::CharacterManifest& manifest, const std::string& dat_path,
                                           const eg::UnityTarget& t, AssemblyOptions options, VrchatOptions vrc,
                                           const std::string& stances, AvatarExportReport* detail) {
    const eg::UnityClaim claim = eg::claim_unity_target(t);
    if (!claim.ok) return refused(t, claim.why);
    eg::UnityExportSummary s = unity_summary_of(t);
    vrc.save_blend = false;
    AvatarExportReport r = export_vrchat_avatar(manifest, dat_path, to_utf8(claim.writeTo), options, vrc, stances);
    s.ok = r.vrchat.ok;
    s.error = r.vrchat.error;
    s.fbx = !r.vrchat.fbx.empty();
    if (!s.fbx) s.fbxWhy = unity_blender_why(r.vrchat.blender);
    s.animator = !r.animator.empty();
    s.animatorWhy = r.animator_error;
    if (std::string why; s.ok && !unity_avatar_can_commit(t.exists, s.animator, r.animator_error, why)) {
        s.ok = false;
        s.error = why;
    }
    if (s.ok) eg::unity_apply_commit(s, eg::commit_unity_export(t, claim));
    else eg::abandon_unity_export(t, claim);
    if (detail) *detail = std::move(r);
    return s;
}

} // namespace castlemist::ripper
