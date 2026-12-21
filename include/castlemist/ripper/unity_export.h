#ifndef CASTLEMIST_RIPPER_UNITY_EXPORT_H
#define CASTLEMIST_RIPPER_UNITY_EXPORT_H

// A model or a character's avatar straight into a Unity project (package U3), the same
// steps for the app's "Export to Unity project" and `gw2dat_cli ... --unity-project`:
// claim (a new staging folder, exportgltf/unity_project.h), the VRChat export into it
// with its .fbx (no .blend), then the commit into the export folder, and the summary the
// message after it is built from. The caller plans the target (and asks before a replace).

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "castlemist/character/manifest.h"
#include "castlemist/exportgltf/unity_project.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/vrchat.h"
#include "castlemist/ripper/vrchat_avatar.h"

namespace castlemist::ripper {

/// Plain words for why a Blender step made no .fbx, from the exports' own text
/// ("Blender not found..." -> "Blender wasn't found").
std::string unity_blender_why(const std::string& said);

/// A requested conversion must succeed before any part of a staged export can replace
/// the previous one. Explicit GLB-only exports are still allowed.
void unity_check_fbx(exportgltf::UnityExportSummary& s, bool requested, bool made, const std::string& log);

/// A summary with @p t's kind, folder and names filled in (not ok yet).
exportgltf::UnityExportSummary unity_summary_of(const exportgltf::UnityTarget& t);

/// @p model as the VRChat model folder (<name>.glb, <name>.fbx, materials.json, Textures/) in
/// @p t's folder: export_vrchat_model into the staging folder, then the commit. @p extra, when
/// given, writes more files into the staged export folder before the commit (the CLI's
/// --sounds); @p detail, when given, receives the export's report. Never throws.
exportgltf::UnityExportSummary export_unity_model(const ModelPreview& model, const exportgltf::UnityTarget& t,
                                                  uint32_t fileId, VrchatOptions vrc = {},
                                                  const std::function<void(const std::filesystem::path&)>& extra = {},
                                                  VrchatModelReport* detail = nullptr);

/// May an avatar export be committed? Not when it replaces an earlier export (@p replacing) and
/// its moves were asked but not made (@p animatorMade false, @p animatorError not "not asked"): the
/// new avatar beside the earlier .animator.json would not match. @p why then says so, plainly.
bool unity_avatar_can_commit(bool replacing, bool animatorMade, const std::string& animatorError, std::string& why);

/// The avatar with its GW2 moves (export_vrchat_avatar, stances @p stances) in @p t's folder.
/// When it replaces an earlier export and the moves cannot be made, nothing is committed: the
/// earlier export (with its matching .animator.json) stays as it was, and the summary says so.
/// @p detail, when given, receives the export's report. Never throws.
exportgltf::UnityExportSummary export_unity_avatar(const character::CharacterManifest& manifest,
                                                   const std::string& dat_path, const exportgltf::UnityTarget& t,
                                                   AssemblyOptions options, VrchatOptions vrc = {},
                                                   const std::string& stances = kAvatarStances,
                                                   AvatarExportReport* detail = nullptr);

} // namespace castlemist::ripper

#endif // CASTLEMIST_RIPPER_UNITY_EXPORT_H
