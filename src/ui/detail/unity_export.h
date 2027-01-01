/// @file
/// @brief "Export to Unity project" (package U3): the chosen Unity project, the
///        replace question, the exports on a worker, and the message after them.
///
/// The folders and the safety rules are exportgltf/unity_project.h's. What this adds:
/// - the project is the Locations editor's "Unity project" row (setup_locations.cpp);
///   the first export without one asks for the folder, checks it and saves it;
/// - a previous export of the same thing is updated only after a short question
///   (popup_ask: the shell's own window, a message box in the classic one);
/// - one Unity export at a time, on a worker of its own (a world on the world
///   export's own thread, file_ops.cpp), and the message after it (popup_notice).
///
/// @warning Not a public header -- internal to `src/ui/`. Every function runs on the UI thread.

#pragma once

#include <windows.h>

#include <filesystem>
#include <functional>
#include <string>

#include "castlemist/character/manifest.h"
#include "castlemist/exportgltf/unity_project.h"
#include "castlemist/npc/catalogue.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ui/export_jobs.h"

namespace castlemist::ui {

/// The saved Unity project, or empty.
std::wstring unity_project();
/// File > Choose Unity project...: the folder picker, the check, then saved. @p then runs
/// with the project once one is saved (never after a cancel or a refused folder).
void choose_unity_project(HWND owner, std::function<void(const std::filesystem::path&)> then = {});

/// A Unity export runs (one at a time).
bool unity_export_running();
/// Process-lifetime worker for staged exports. Created on first use on the UI thread.
class ToolWorker;
ToolWorker& unity_worker();
/// Stop Blender, then let staged exports finish or discard their stage before teardown.
/// Unity worlds have their own worker (wait_world_export).
void cancel_unity_export();
void wait_unity_export();

/// The first steps of every Unity export: the saved project (or a pick), the folder for
/// @p kind and @p name of @p source ("model 12345": exportgltf::plan_unity_export), and the
/// replace question when it holds Castlemist's previous export of that source. @p go runs with
/// the planned target, and its worker claims and commits it (exportgltf::claim_unity_target,
/// commit_unity_export: the shared ripper / npc Unity exports do); every refusal is said in a
/// notice and @p go never runs. When @p go's export ends, call finish_unity_export.
void begin_unity_export(HWND owner, castlemist::exportgltf::UnityKind kind, const std::string& name,
                        const std::string& source, std::function<void(const castlemist::exportgltf::UnityTarget&)> go);
/// The export started by begin_unity_export has ended: the message after it, and the
/// next Unity export may start.
void finish_unity_export(HWND owner, const castlemist::exportgltf::UnityExportSummary& s);
/// Instead of finish_unity_export, after the user cancelled: a status line, no message.
void cancelled_unity_export();

/// How a tool window follows its export: busy on, then off with a status line. The tool
/// may be gone by then: the callback guards that itself.
using UnityProgress = std::function<void(bool busy, const std::string& status)>;

/// File > Export to Unity project...: the selected model (Models/model_<fileId>) or map
/// (map_<fileId>_World, file_ops.cpp).
void do_export_unity(HWND hwnd);
/// The NPC catalogue's Export to Unity...: @p record's body as the NPC importer's folder
/// (NPCs/<id>_<codename>/, with its .fbx), from the archive at @p dat_path. @p whole_body: with
/// the body parts its armor covers.
void export_unity_npc(HWND owner, const castlemist::npc::NpcRecord& record, const std::string& dat_path,
                      bool whole_body, UnityProgress progress);
/// The Character Ripper's Export to Unity...: the avatar with its GW2 moves
/// (Avatars/<name>/: .fbx, .avatar.json, .animator.json). @p options as the VRChat export's. @p job_of: whose window
/// shows its progress.
void export_unity_avatar(HWND owner, const castlemist::character::CharacterManifest& manifest,
                         const castlemist::ripper::AssemblyOptions& options, const std::string& dat_path,
                         UnityProgress progress, ExportOwner job_of = ExportOwner::Character);

} // namespace castlemist::ui
