/// @file
/// @brief Export straight into a user's Unity project (package U3).
///
/// The user picks a Unity project once. Every "Export to Unity project" then
/// writes one folder under `<project>/Assets/Castlemist_Exports/`, laid out the
/// way the Castlemist Unity package (tools/unity/Castlemist, CastlemistAvatar)
/// reads it, so Unity imports it on its next refresh:
///
///   Models/<name>/   a model's VRChat folder (.fbx, materials.json, Textures/)
///   NPCs/<name>/     one NPC as an npc-folder model folder (Import NPC Model Folder)
///   Avatars/<name>/  a character's avatar (.fbx, .avatar.json, .animator.json)
///   map_<id>_<name>/ a world export, at the top: Castlemist > Import World and the
///                    tools after it (Music, Optimize Build Size, Homestead lights)
///                    look for `Assets/Castlemist_Exports/map_<id>_*` one level down.
///
/// Safety (the owner's rules): nothing is written outside
/// `Assets/Castlemist_Exports`, and no user file is written over or deleted.
/// - Names become one plain folder name (unity_folder_name): no separator, no
///   `..`, no name Windows or Unity treats specially, at most kUnityNameMax
///   characters. A name held by a folder that is not Castlemist's export of
///   the same thing is left alone: the export gets a number (<name>_2).
/// - No folder on the way down from the project (Assets, Castlemist_Exports, the
///   kind's folder, the export folder and every folder inside it a file goes
///   into) may be a link (junction, symlink): it could point anywhere.
/// - A model, NPC or avatar is written into a staging folder first
///   (`Castlemist_Exports/.c<n>/<name>`, made new by this export, never a longer
///   path than the final one; Unity skips dot folders), Blender runs there on the files this export
///   wrote, and commit_unity_export then moves the files into the export folder.
///   A new export folder is made exclusively: one that appeared after the plan
///   is not used.
/// - Each export folder holds a marker, kUnityMarker (Unity skips dot files),
///   naming the export (kind and source, e.g. "model 12345") and every file
///   Castlemist put there, with its size and SHA-1. Only a folder whose marker
///   names the same export is written into again, and then only the files on
///   that list that are still exactly as Castlemist wrote them: a file the user
///   changed, or the user's own file at a generated path, is kept (the message
///   says so). Nothing is removed, so Unity's .meta files (and every scene link
///   to the assets) survive. A world is never written over: its folder also
///   holds the scene Import World builds, so a second export of the same map
///   gets a new name (map_<id>_<name>_2).
/// - The folder's full path is at most kUnityPathMax characters, and every file
///   path the export writes at most kUnityFilePathMax (Unity and Blender stop
///   at 260).
/// - No .blend is written in a Unity project (Unity would import it again
///   through Blender, as a second copy of the model).
/// @ingroup exportgltf
#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "castlemist/exportgltf/texture_issues.h"

namespace castlemist::exportgltf {

/// The folder every export goes into, under the project.
inline constexpr const char* kUnityExportsDir = "Assets/Castlemist_Exports";
/// The marker file in every folder Castlemist made.
inline constexpr const char* kUnityMarker = ".castlemist-export.json";
/// The longest folder name unity_folder_name gives, in characters.
inline constexpr size_t kUnityNameMax = 60;
/// The longest export folder path, in characters (see the file comment).
inline constexpr size_t kUnityPathMax = 180;
/// The longest path of a file an export writes, in characters.
inline constexpr size_t kUnityFilePathMax = 259;

/// What an export is; decides its folder.
enum class UnityKind { Model, Npc, Avatar, World };

/// "model", "npc", "avatar", "world" (the marker's and the CLI's word).
const char* unity_kind_name(UnityKind kind);
/// "Models", "NPCs", "Avatars"; "" for World (worlds sit at the top).
const char* unity_kind_folder(UnityKind kind);

/// Is @p dir a Unity project?
struct UnityProjectCheck {
    bool ok = false;
    std::string why;                ///< plain words for the user when not ok
    std::filesystem::path root;     ///< the project folder, absolute and normal
};
/// A Unity project has an `Assets` and a `ProjectSettings` folder.
UnityProjectCheck check_unity_project(const std::filesystem::path& dir);

/// @p raw (UTF-8) as one safe folder name: exportgltf::safe_file_name, then no
/// leading dot or trailing '~' (Unity hides those), not "cvs" and no ".tmp"
/// end (Unity skips those too), at most kUnityNameMax characters (whole UTF-8
/// characters). "export" when nothing is left.
std::string unity_folder_name(std::string_view raw);

/// Where an export goes, worked out before anything is written.
struct UnityTarget {
    bool ok = false;
    std::string why;                       ///< plain words for the user when not ok
    UnityKind kind = UnityKind::Model;
    std::string source;                    ///< what is exported ("model 12345"): the marker's identity
    std::string name;                      ///< the folder name used (may differ from the one asked)
    std::filesystem::path project;         ///< the project folder
    std::filesystem::path folder;          ///< the export folder, absolute
    std::string assetsPath;                ///< "Assets/Castlemist_Exports/Models/<name>", as Unity shows it
    bool exists = false;                   ///< the folder holds Castlemist's export of the same source (replace)
    bool renamed = false;                  ///< the name was taken, so it got a number
};

/// The target for an export of @p kind named @p name (made safe) of @p source
/// ("model 12345", "npc 77", "avatar Name", "world 529945") in project @p project.
/// Not ok when the project is not one, a folder on the way is a link, the path is
/// too long, or every name is taken. A folder is reused (exists) only when its
/// marker names the same kind and source. Writes nothing.
UnityTarget plan_unity_export(const std::filesystem::path& project, UnityKind kind, std::string_view name,
                              std::string_view source);

/// A folder a claim made.
struct UnityMadeFolder {
    std::filesystem::path path;
    bool hadMeta = false;                  ///< its .meta was there without it (kept in version control): it stays
};
/// What claim_unity_target made for an export.
struct UnityClaim {
    bool ok = false;
    std::string why;                       ///< plain words when not ok
    std::filesystem::path stage;           ///< model, NPC, avatar: the staging folder (commit/abandon remove it)
    std::filesystem::path writeTo;         ///< the folder the exporter writes: <stage>/<name>, or the world's folder
    std::vector<UnityMadeFolder> made;     ///< the folders above it that were not there before, the outer one first
    bool folderHadMeta = false;            ///< UnityMadeFolder::hadMeta of a world's own folder
};
/// Checks again that no folder on the way is a link, then makes Castlemist_Exports
/// (and the kind's folder) and: for a model, NPC or avatar a new staging folder;
/// for a world its folder, exclusively (it must not exist: export_world_folder
/// wants it absent or empty). Nothing is written into the export folder yet.
UnityClaim claim_unity_target(const UnityTarget& target);

/// What commit_unity_export did.
struct UnityCommit {
    bool ok = false;
    std::string why;                       ///< plain words when not ok
    std::vector<std::string> written;      ///< files put in the export folder, relative, '/' separated
    std::vector<std::string> kept;         ///< files left as they were: the user changed them (or they are the user's)
};
/// Model, NPC, avatar: moves the staged files (not .blend, .blend1 or a marker) into
/// the export folder, then writes its marker and removes the staging folder. Refused
/// (nothing moved) when a file path would pass kUnityFilePathMax, a folder on the way
/// is a link, a new folder already exists, or a reused one is no longer this export's.
/// A world (written in place): lists its files and writes the marker.
UnityCommit commit_unity_export(const UnityTarget& target, const UnityClaim& claim);
/// After a failed export: removes what this export made and nothing else: the staging
/// folder, or a world's folder (claimed new by this export), and the folders above it that it
/// made, when nothing else is in them.
void abandon_unity_export(const UnityTarget& target, const UnityClaim& claim);

/// The marker's source in @p folder ("" when none or not Castlemist's).
std::string unity_marker_source(const std::filesystem::path& folder);
/// The files the marker in @p folder lists (relative, '/' separated).
std::vector<std::string> unity_marker_files(const std::filesystem::path& folder);

/// The name of the one export file the Unity package keys on, as Unity reads
/// it ("<stem>.fbx"), or "" when the folder has none.
std::string unity_find_fbx(const std::filesystem::path& folder);

/// What an export into a Unity project did, for the message after it.
struct UnityExportSummary {
    UnityKind kind = UnityKind::Model;
    bool ok = false;
    std::string error;                     ///< why it failed (when not ok)
    std::string assetsPath;                ///< UnityTarget::assetsPath
    std::filesystem::path folder;          ///< UnityTarget::folder
    bool replaced = false;                 ///< it wrote over its own previous export
    bool renamed = false;                  ///< the name was taken: a new name
    bool fbx = false;                      ///< every .fbx was written (Unity needs them)
    size_t fbxCount = 0;                   ///< World: the .fbx files made (some, when Blender failed part-way)
    std::string fbxWhy;                    ///< why not (Blender missing, Blender failed)
    bool animator = false;                 ///< Avatar: <name>.animator.json was written
    std::string animatorWhy;               ///< Avatar: why not
    /// Missing textures with their reason ("Gold - Normal: it isn't in your Gw2.dat"):
    /// unity_add_texture_issues.
    std::vector<std::string> missingTextures;
    std::vector<std::string> written;      ///< UnityCommit::written: "Wrote:"
    std::vector<std::string> kept;         ///< UnityCommit::kept
    std::string note;                      ///< one more plain line (a path too long for Unity)
};

/// The reason's name for unity_missing_reason_text ("NoSource", "NotInDat", ...).
const char* unity_missing_reason_name(extract::MissingTextureReason reason);
/// Plain words for a missing texture's reason, by the reason's name in the
/// export results ("NoSource", "NotInDat", "DecodeFailed", "WriteFailed").
std::string unity_missing_reason_text(std::string_view reason);
/// Adds one missing texture to @p s: @p what ("Gold - Normal"), @p reason (a name
/// unity_missing_reason_text knows, or plain words).
void unity_add_missing_texture(UnityExportSummary& s, const std::string& what, std::string_view reason);
/// Adds the export's texture issues: "<material> - <role>" ("Model <id> - <role>"
/// when the material has no name) with the reason in plain words.
void unity_add_texture_issues(UnityExportSummary& s, const std::vector<TextureIssue>& issues);
/// One more line for the message, under those before it. An empty one adds nothing.
void unity_add_note(UnityExportSummary& s, const std::string& line);
/// The commit's files into @p s (written, kept); a failed commit fails @p s.
void unity_apply_commit(UnityExportSummary& s, const UnityCommit& c);

/// The short message after an export (plain words, a few lines): what was
/// written and where, missing textures with their reason, and what to do next.
/// UTF-8. Reads no file.
std::string unity_export_message(const UnityExportSummary& s);

/// @p files (relative, '/' separated) as "name" or "name/ (n files)" by their top
/// level, skipping .meta and .log files and the marker; at most @p limit, then
/// "and n more". Files first, then folders, each by name.
std::string unity_files_listing(const std::vector<std::string>& files, size_t limit = 6);

} // namespace castlemist::exportgltf
