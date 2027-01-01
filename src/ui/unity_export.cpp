/// @file
/// @brief "Export to Unity project" (detail/unity_export.h).

#include "detail/unity_export.h"

#include "detail/app_state.h"
#include "detail/popup_host.h"
#include "detail/setup_locations.h"
#include "detail/tool_worker.h"

#include "castlemist/ui/export_jobs.h"
#include "castlemist/exportgltf/far_copies.h"
#include "castlemist/exportgltf/world_lods.h"
#include "castlemist/npc/export.h"
#include "castlemist/npc/unity_folder.h"
#include "castlemist/ripper/vrchat.h"
#include "castlemist/ripper/unity_export.h"
#include "castlemist/ripper/vrchat_avatar.h"
#include "castlemist/ui/shell_tools.h"
#include "castlemist/ui/shell_unity.h"

#include <atomic>
#include <memory>
#include <system_error>

namespace castlemist::ui {
namespace {

namespace fs = std::filesystem;
namespace eg = castlemist::exportgltf;
namespace rp = castlemist::ripper;

constexpr wchar_t kCaption[] = L"Export to Unity";

bool g_running = false;   // UI thread only
std::atomic<bool> g_cancel{false};
ToolWorker* g_worker = nullptr;

std::string utf8(const fs::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

/// Holds the shared content map while a job that may read it exists (an NPC dressed from its look).
struct MapReader {
    MapReader() { acquire_content_map_reader(); }
    ~MapReader() { release_content_map_reader(); }
    MapReader(const MapReader&) = delete;
    MapReader& operator=(const MapReader&) = delete;
};

void set_main_status(const std::wstring& text) {
    if (g_app && g_app->hwnd_status_label) SetWindowTextW(g_app->hwnd_status_label, text.c_str());
}

/// The saved project when it is still a Unity project; empty otherwise.
fs::path saved_project() {
    const std::wstring saved = unity_project();
    if (saved.empty()) return {};
    const eg::UnityProjectCheck c = eg::check_unity_project(fs::path(saved));
    return c.ok ? c.root : fs::path();
}

void with_project(HWND owner, std::function<void(const fs::path&)> go) {
    if (const fs::path p = saved_project(); !p.empty()) return go(p);
    choose_unity_project(owner, std::move(go));
}

} // namespace

std::wstring unity_project() { return setup_location(SetupLocation::UnityProject); }

void choose_unity_project(HWND owner, std::function<void(const fs::path&)> then) {
    const std::optional<std::wstring> picked = shell::pick_folder(
        owner, L"Pick your Unity project's folder. It holds the Assets and ProjectSettings folders.");
    if (!picked) return;
    const eg::UnityProjectCheck c = eg::check_unity_project(fs::path(*picked));
    if (!c.ok) {
        popup_notice(owner, utf8_to_wide(c.why), kCaption, MB_ICONWARNING);
        return;
    }
    set_setup_location(SetupLocation::UnityProject, c.root.wstring());
    set_main_status(L"Unity project: " + c.root.wstring());
    if (then) then(c.root);
}

bool unity_export_running() { return g_running; }

ToolWorker& unity_worker() {
    if (!g_worker) g_worker = new ToolWorker();
    return *g_worker;
}

void cancel_unity_export() { g_cancel = true; }

void wait_unity_export() {
    // g_running is cleared by a UI callback that may never run after WM_DESTROY.
    if (g_worker) g_worker->wait_idle();
}

void begin_unity_export(HWND owner, eg::UnityKind kind, const std::string& name, const std::string& source,
                        std::function<void(const eg::UnityTarget&)> go) {
    if (g_running) {
        popup_notice(owner, L"An export to Unity is already running. Wait for it to finish.", kCaption,
                     MB_ICONINFORMATION);
        return;
    }
    with_project(owner, [owner, kind, name, source, go = std::move(go)](const fs::path& project) {
        const eg::UnityTarget t = eg::plan_unity_export(project, kind, name, source);
        if (!t.ok) {
            popup_notice(owner, utf8_to_wide(t.why), kCaption, MB_ICONWARNING);
            return;
        }
        // The folder is claimed on the worker (exportgltf::claim_unity_target): a new one is made
        // exclusively there, so one that appears in the meantime is never used.
        auto start = [owner, t, go] {
            if (g_running) {   // another one started while the question was open
                set_main_status(L"An export to Unity is already running.");
                popup_notice(owner, L"An export to Unity is already running. Wait for it to finish.", kCaption, MB_ICONINFORMATION);
                return;
            }
            g_cancel = false;
            g_running = true;
            set_main_status(L"Exporting to Unity: " + utf8_to_wide(t.assetsPath) + L"...");
            go(t);
        };
        if (!t.exists) return start();
        ask_unity_replace(owner, t, [start](bool yes) {
            if (yes) start();
        });
    });
}

void ask_unity_replace(HWND owner, const eg::UnityTarget& t, std::function<void(bool)> answer) {
    const std::wstring q = L"Replace your last export of " + utf8_to_wide(t.name) + L"?\n\n" +
                           utf8_to_wide(t.assetsPath) +
                           L"\n\nCastlemist updates the files it made there. Files you changed, and your own files, stay as they are.";
    popup_ask(owner, q, kCaption, L"Replace", L"Cancel", std::move(answer));
}

void show_unity_export_message(HWND owner, const eg::UnityExportSummary& s) {
    const bool clean = s.ok && s.fbx && s.missingTextures.empty() && (s.kind != eg::UnityKind::Avatar || s.animator);
    popup_notice(owner, utf8_to_wide(eg::unity_export_message(s)), kCaption,
                 !s.ok ? MB_ICONERROR : clean ? MB_ICONINFORMATION : MB_ICONWARNING);
}

void finish_unity_export(HWND owner, const eg::UnityExportSummary& s) {
    g_running = false;
    set_main_status(s.ok ? L"Exported to Unity: " + utf8_to_wide(s.assetsPath) : std::wstring(L"Export to Unity failed."));
    show_unity_export_message(owner, s);
}

constexpr char kCancelled[] = "Export to Unity cancelled. It left no files in the project.";

void cancelled_unity_export() {
    g_running = false;
    set_main_status(utf8_to_wide(kCancelled));
}

void do_export_unity(HWND hwnd) {
    if (!g_app || !g_app->has_loaded_entry) {
        popup_notice(hwnd, L"Select a model or a map first.", kCaption, MB_ICONINFORMATION);
        return;
    }
    if (g_app->current_entry().kind == PreviewKind::Map) return do_export_unity_world(hwnd);
    if (g_app->current_entry().kind != PreviewKind::Model || !g_app->current_entry().model) {
        popup_notice(hwnd, L"Select a model or a map first.", kCaption, MB_ICONINFORMATION);
        return;
    }
    uint32_t fileId = 0;
    if (const std::vector<uint32_t> ids = get_by_file_id(g_app->data_gw2, g_app->current_mft_index + 1); !ids.empty())
        fileId = ids.front();
    // A copy, so the live preview is never touched by the worker.
    auto model = copy_shown_model();
    const size_t farCopies = leave_out_export_far_copies(*model);
    eg::append_cloth_meshes(*model);   // its wave mask, as in a world
    const std::string name = fileId ? "model_" + std::to_string(fileId) : std::string("model");
    const std::string source = "model " + std::to_string(fileId);
    // A model with many clips: all of them, or only the basic ones? Few: all, no question.
    ask_model_clips(hwnd, *model, [hwnd, model, fileId, name, source, farCopies](rp::ClipPick clips) {
        begin_unity_export(hwnd, eg::UnityKind::Model, name, source, [hwnd, model, fileId, clips, farCopies](const eg::UnityTarget& t) {
            const size_t kept = rp::plan_clip_pick(*model, clips).kept;
            set_main_status(kept > rp::kManyClips
                                ? L"Exporting to Unity: Blender bakes " + std::to_wstring(kept) +
                                      L" animations. This can take a long time..."
                                : std::wstring(L"Exporting to Unity (Blender runs after the textures)..."));
            const ExportJob job = begin_export_job(ExportOwner::Main, "Unity export: " + t.name, true, &g_cancel);
            unity_worker().run([hwnd, model, fileId, t, clips, job, farCopies]() -> ToolWorker::Done {
                rp::VrchatOptions vrc;
                vrc.cancel = &g_cancel;
                vrc.clips = clips;
                vrc.progress = job.get();
                eg::UnityExportSummary s = rp::export_unity_model(*model, t, fileId, vrc);
                eg::unity_add_note(s, eg::far_copies_note(farCopies));
                const bool cancelled = !s.ok && job->cancelled();
                job->finish();
                return [hwnd, cancelled, s = std::move(s)] {
                    if (cancelled) return cancelled_unity_export();
                    finish_unity_export(hwnd, s);
                };
            });
        });
    });
}

void export_unity_npc(HWND owner, const castlemist::npc::NpcRecord& record, const std::string& dat_path,
                      bool whole_body, UnityProgress progress) {
    const std::string label = record.codename.empty() ? std::to_string(record.id) : record.codename;
    begin_unity_export(owner, eg::UnityKind::Npc, castlemist::npc::export_folder_name(record),
                       castlemist::npc::unity_npc_source(record, 0),
                       [owner, record, dat_path, whole_body, progress, label](const eg::UnityTarget& t) {
        if (progress) progress(true, "Exporting " + label + " to Unity (Blender makes the .fbx)...");
        const bool map = content_map_current() && !content_map_building();
        std::shared_ptr<MapReader> reader = map ? std::make_shared<MapReader>() : nullptr;
        const ExportJob job = begin_export_job(ExportOwner::Npc, "Unity export: " + label, true, &g_cancel);
        job->next("Opening the game file");
        const bool keep_far = model_export_far_copies();
        unity_worker().post(0, dat_path, [owner, record, t, whole_body, keep_far, progress, reader, job](Gw2Dat* dat) mutable -> ToolWorker::Done {
            eg::UnityExportSummary s = rp::unity_summary_of(t);
            if (dat) s = castlemist::npc::export_npc_unity(*dat, record, 0, t, true, {}, &g_cancel, nullptr, whole_body, job.get(), keep_far);
            else s.error = "Castlemist couldn't open Gw2.dat.";
            reader.reset();
            const bool cancelled = !s.ok && job->cancelled();
            job->finish();
            return [owner, t, progress, cancelled, s = std::move(s)] {
                if (cancelled) {
                    if (progress) progress(false, kCancelled);
                    return cancelled_unity_export();
                }
                if (progress) progress(false, s.ok ? "Exported to " + t.assetsPath : "Export to Unity failed: " + s.error);
                finish_unity_export(owner, s);
            };
        });
    });
}

void export_unity_avatar(HWND owner, const castlemist::character::CharacterManifest& manifest,
                         const rp::AssemblyOptions& options, const std::string& dat_path, UnityProgress progress,
                         ExportOwner job_of) {
    begin_unity_export(owner, eg::UnityKind::Avatar, manifest.name, "avatar " + manifest.name,
                       [owner, manifest, options, dat_path, progress, job_of](const eg::UnityTarget& t) {
        if (progress) progress(true, "Exporting " + manifest.name + " to Unity (Blender runs in the background)...");
        const ExportJob job = begin_export_job(job_of, "Unity export: " + manifest.name, true, &g_cancel);
        unity_worker().run([owner, manifest, options, dat_path, progress, t, job]() -> ToolWorker::Done {
            rp::VrchatOptions vrc;
            vrc.progress = job.get();
            vrc.cancel = &g_cancel;
            eg::UnityExportSummary s = rp::export_unity_avatar(manifest, dat_path, t, options, vrc);
            const bool cancelled = !s.ok && job->cancelled();
            job->finish();
            return [owner, t, progress, cancelled, s = std::move(s)] {
                if (cancelled) {
                    if (progress) progress(false, kCancelled);
                    return cancelled_unity_export();
                }
                if (progress) progress(false, s.ok ? "Exported to " + t.assetsPath : "Export to Unity failed: " + s.error);
                finish_unity_export(owner, s);
            };
        });
    });
}

} // namespace castlemist::ui
