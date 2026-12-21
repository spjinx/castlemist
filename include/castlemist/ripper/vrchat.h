#ifndef CASTLEMIST_RIPPER_VRCHAT_H
#define CASTLEMIST_RIPPER_VRCHAT_H

// A character as a VRChat-ready avatar: one combined model in metres, meshes
// merged per material (the character atlas becomes a single mesh), bones named
// the way Unity's humanoid auto-mapper expects (Hips, Spine, LeftUpperArm,
// LeftEye, ...; no ':' -- FBX reads it as a namespace), the face-detail blend
// shapes plus VRChat's Blink / Blink_L / Blink_R and vrc.v_* visemes, and a
// setup note listing the bone chains to give PhysBones. Blender (headless, with
// tools/blender/castlemist_vrchat.py) turns the .glb into the .fbx Unity takes.

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

#include "castlemist/character/manifest.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/exportgltf/texture_issues.h"
#include "castlemist/ripper/clip_rebase.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/avatar_manifest.h"

namespace castlemist::ripper {

/// Unity humanoid name for a GW2 race-skeleton joint ("bone:COG" -> "Hips"),
/// or empty when it has none.
std::string humanoid_name(const std::string& gw2_joint);

/// In place: VRChat face keys, meshes merged per material, joints renamed
/// (humanoid names, then every other joint without its "bone:" / ':' prefix,
/// kept unique). Returns the PhysBone chain roots (renamed) -- hair, cloth,
/// stems and back-item bones. `prep`, when given, receives the joint map, the
/// chains with their members, the eyes and the actionpoints (avatar manifest);
/// it changes nothing in the model. `keep_joints` (GW2 names) survive the prune
/// even when unweighted -- e.g. kVrchatActionpoints; empty = the old behaviour.
/// The model's clips are rebased onto the folded skeleton (ripper/clip_rebase.h): every kept
/// joint keeps the world transform the clip gave it; `clips`, when given, receives that report.
/// Tracks of joints the prepared skeleton lacks are then dropped, and the rest renamed with
/// their joints, so every remaining track animates the joint it was authored for.
std::vector<std::string> make_vrchat_ready(ModelPreview& model, VrchatPrep* prep = nullptr,
                                           const std::vector<std::string>& keep_joints = {},
                                           ClipRebaseReport* clips = nullptr);

/// The body's weapon and hand actionpoints (holsters, grips) that
/// AssemblyOptions::vrchat_keep_actionpoints keeps as AP_* joints.
extern const std::vector<std::string> kVrchatActionpoints;

/// Writes the atlas materials' maps as PNGs into "<glb stem> Textures" beside
/// `glb_path` (UTF-8), laid out for Unity / Poiyomi: "<Material> - BaseColor",
/// "- Normal", "- Emission", "- MetallicSmoothness" (R = metal, A = smoothness)
/// and "- Detail". Returns the folder, or empty when nothing was written.
/// `written`, when given, receives (material name, file name) per file written
/// successfully; a file that could not be written is not listed, and `error`, when
/// given, receives the first such failure ("cannot write <path>"); empty = none.
std::string write_vrchat_maps(const ModelPreview& model, const std::string& glb_path,
                              std::vector<std::pair<std::string, std::string>>* written = nullptr,
                              std::string* error = nullptr);

/// Overrides for application exports. Empty paths use automatic executable detection
/// and the bundled scripts. Explicit per-export arguments take precedence.
void set_blender_locations(std::filesystem::path executable, std::filesystem::path scripts);

struct VrchatOptions {
    std::string blender_exe;  // empty: find_blender(); none found -> .glb only
    std::string script;       // empty: the configured or bundled castlemist_vrchat.py
    bool save_blend = true;   // false: no .blend beside the .fbx (an export into a Unity project)
    const std::atomic<bool>* cancel = nullptr;  // stop Blender when closing the app
};

struct VrchatReport {
    bool ok = false;
    std::string error;
    std::string glb, fbx, notes;  // written files (fbx empty when Blender didn't run)
    std::string avatar_manifest;  // <name>.avatar.json (empty when it could not be written: ok is then
                                  // false and error names it)
    std::string blender;          // the Blender used, or why none
    std::vector<std::string> physbone_chains;
    size_t meshes = 0, materials = 0, joints = 0;
    AssemblyReport assembly;
};

/// Writes <out_dir>/<name>.glb (+ .fbx via Blender), <name> VRChat setup.txt and
/// <name>.avatar.json (ripper/avatar_manifest.h).
/// `options` supplies the look (apply_look) and weapons; metres and the VRChat
/// preparation are forced on. `out_dir` is UTF-8.
VrchatReport export_vrchat(const character::CharacterManifest& manifest, const std::string& dat_path,
                           const std::string& out_dir, AssemblyOptions options, const VrchatOptions& vrc = {});

struct VrchatModelReport {
    std::vector<exportgltf::TextureIssue> missingTextures;
    std::string textureLogPath;
    bool ok = false;
    std::string error;
    std::string folder, glb, fbx, blender, blenderLog;  // fbx empty when Blender didn't run or failed
    size_t materials = 0, clips = 0;
    std::vector<std::string> warnings;
};

/// Writes the VRChat folder `<parentDir>/<safe_file_name(name)>` (.glb, Textures,
/// materials.json) and then, via Blender in model mode, `<Name>.fbx` + `.blend`.
/// `vrc.blender_exe == "-"` skips Blender. On a Blender failure the log is kept as
/// `<Name> blender.log` (path in blenderLog); the folder is still written.
VrchatModelReport export_vrchat_model(const ModelPreview& model, const std::string& parentDirUtf8,
                                      const std::string& name, uint32_t modelFileId,
                                      const VrchatOptions& vrc = {});

/// The newest Blender under Program Files\Blender Foundation, or empty.
std::string find_blender();

/// find_blender's order: true when folder name @p a is a newer Blender than
/// @p b, comparing the numbers in the names as numbers (review M4: "Blender
/// 4.10" is newer than "Blender 4.5", which a string compare gets wrong).
bool blender_folder_newer(const std::string& a, const std::string& b);

/// World export (sub-project 4, Task 11): runs `tools/blender/castlemist_world.py
/// --to-fbx <dir>` in one headless Blender session (Blender's output in
/// `<dir>/blender.log`), then exportgltf::set_manifest_fbx, also after a failure
/// part-way, so the manifest names every .fbx that exists. `blenderExe` empty:
/// find_blender(). False + `log` on failure or when Blender is missing
/// ("Blender not found"); `fbxSet`, when given, receives set_manifest_fbx's count.
/// Blender runs in a kill-on-close job object, so it never outlives castlemist;
/// `cancel`, when it becomes true, stops it (false, "export cancelled").
bool convert_world_to_fbx(const std::string& exportDirUtf8, std::string& log, const std::string& blenderExe = {},
                          size_t* fbxSet = nullptr, const std::atomic<bool>* cancel = nullptr);

/// As convert_world_to_fbx for any folder of .glb files (skill effects): every .glb under
/// @p dirUtf8 to an .fbx beside it, no manifest needed or written. Blender's output in
/// `<dir>/blender.log`.
bool convert_folder_to_fbx(const std::string& dirUtf8, std::string& log, const std::string& blenderExe = {},
                           const std::atomic<bool>* cancel = nullptr);
/// As convert_folder_to_fbx for exactly the .glb files @p glbsUtf8 (each to an .fbx beside it,
/// nothing else in the folder touched). Blender's output in `<dir>/blender.log`.
bool convert_files_to_fbx(const std::string& dirUtf8, const std::vector<std::string>& glbsUtf8, std::string& log,
                          const std::string& blenderExe = {}, const std::atomic<bool>* cancel = nullptr);

/// What to do when a world export has no .fbx files (review I3). Both commands
/// convert every .glb and record the .fbx files in manifest.json, which is the
/// only place the Unity importer looks.
inline constexpr const char* kWorldFbxAdvice =
    "Unity needs the .fbx files: with Blender 4.1 or newer, run gw2dat_cli world-fbx --dir <folder>, or "
    "blender -b --factory-startup -P tools/blender/castlemist_world.py -- --to-fbx <folder>; "
    "either records them in manifest.json";

} // namespace castlemist::ripper

#endif // CASTLEMIST_RIPPER_VRCHAT_H
