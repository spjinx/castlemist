/// @file
/// @brief File commands: open, export, load template/keys, search and filters.

#include "detail/app_state.h"
#include "detail/map_window.h"
#include "detail/atlas_export.h"
#include "detail/content_links.h"
#include "detail/homestead_open.h"
#include "detail/index_build.h"
#include "detail/popup_host.h"
#include "detail/setup_locations.h"
#include "detail/setup_wizard.h"

#include "castlemist/ui/export_jobs.h"
#include "castlemist/core/packfile.h"
#include "castlemist/core/problem_report.h"
#include "castlemist/core/text.h"
#include "castlemist/core/write_atomic.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cwchar>
#include <commdlg.h>
#include <filesystem>
#include <fstream>
#include <memory>
#include <new>
#include <optional>
#include <system_error>
#include <thread>

#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_builder.h"
#include "castlemist/db/index_db.h"
#include "castlemist/exportgltf/far_copies.h"
#include "castlemist/exportgltf/gltf_export.h"
#include "castlemist/exportgltf/sky_export.h"
#include "castlemist/exportgltf/world_dat_source.h"
#include "castlemist/exportgltf/world_folder.h"
#include "castlemist/extract/name_guess.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/format/strs_keys.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/ripper/vrchat.h"
#include "castlemist/ripper/unity_export.h"
#include "castlemist/exportgltf/unity_project.h"
#include "detail/unity_export.h"
#include "castlemist/ui/shell_map_names.h"
#include "castlemist/ui/shell_popups.h"
#include "castlemist/ui/shell_tools.h"
#include "castlemist/world/dat_read.h"
#include "castlemist/world/load_world.h"
#include "castlemist/world/map_piece.h"
#include "castlemist/world/map_states.h"
#include "castlemist/world/map_sounds.h"
#include "detail/background_open.h"
#include "detail/particle_browser.h"

namespace castlemist::ui {

namespace {
uint64_t g_archive_generation = 0;  // archive_generation(); UI thread only
} // namespace

uint64_t archive_generation() { return g_archive_generation; }

void on_archive_installed(std::string revision) {
    ++g_archive_generation;
    // Every index lookup from now on must come from a complete index of exactly this
    // revision (N10): bind it, so an index of another archive or an unverified one
    // stops answering instead of routing lookups to the wrong entries.
    if (revision.empty()) revision = castlemist::db::archive_identity_of(g_app->data_gw2).to_string();
    castlemist::db::bind_archive(revision);
    // The content map is keyed the same way: one built from another archive stops
    // answering (now, or on its next use once the fetch still reading it ends).
    retire_stale_content_map();
    load_map_names_cache();
    load_map_pictures_cache();
    // Guessed names are keyed by base_id, which means another entry in another archive.
    reset_name_guesses();
    // An index already open for another archive revision must not keep labelling
    // this archive's entries from its cached maps.
    std::string why;
    if (g_app->index_loaded && !castlemist::db::usable_for_archive(&why)) {
        reject_open_index();
        if (g_app->hwnd_status_label)
            SetWindowTextW(g_app->hwnd_status_label,
                           (L"Index not used: " + utf8_to_wide(why) + L" Rebuild it with File > Build Index DB.")
                               .c_str());
    } else if (g_app->index_loaded && castlemist::db::status().matched) {
        // The open index is now matched to this archive (opened before it, or the same
        // revision reopened): date it for this archive.
        start_asset_ages(castlemist::db::path());
    }
    if (const auto& again = shell::tool_openers().whats_new_again) again();
    request_data_status_refresh();
}

bool load_dat_path(HWND hwnd, const wchar_t* path) {
    HCURSOR old_cursor = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    bool ok = false;
    try {
        Gw2Dat fresh;
        load_dat_file(fresh, castlemist::core::to_ansi(path));
        install_loaded_dat(hwnd, std::move(fresh), path);
        ok = true;
    } catch (const std::exception& e) {
        MessageBoxA(hwnd, e.what(), "Failed to load .dat", MB_ICONERROR);
    }
    SetCursor(old_cursor);
    return ok;
}

void install_loaded_dat(HWND hwnd, Gw2Dat&& fresh, const wchar_t* path, std::string revision) {
    // Invalidate any extraction still in flight from the previous archive.
    g_app->preview_request.invalidate();
    cancel_preview_extract();
    show_loading(false, 0);

    stop_video();
    stop_audio();  // a clip of the old archive's entry stops with it
    // The Texture Gallery lists the old archive's base ids and would open them in the
    // new one: it closes (its workers joined) before the swap.
    close_texture_gallery(/*to_come_back=*/true);
    // From here the old archive's base ids name nothing: the shell compares this
    // generation before it opens an id picked from rows it has not yet replaced.
    shell::next_archive_generation();
    next_names_epoch();
    g_app->data_gw2 = std::move(fresh);
    // A loose file shown before goes too: its path would otherwise bring its details
    // back at the next names refresh.
    g_app->drop_entry();
    g_app->dat_loaded = true;
    on_archive_installed(std::move(revision));
    if (const auto& editor = shell::tool_openers().char_editor_archive; editor && editor())
        ensure_content_map(g_app->hwnd_main);   // as opening it does

    // The classic window opens the first row of a new archive. Embedded, its list is
    // hidden and the shell shows nothing selected after an install: an entry opened
    // here, before ArchiveInstalled, would be cleared by it, header and all.
    castlemist::mft::set_source(g_app->hwnd_list, g_app->data_gw2, !g_app->embedded);
    castlemist::mft::set_name_provider(g_app->hwnd_list, name_for_files);
    warm_name_caches();  // here, under the open's wait, rather than inside the list's first paint
    castlemist::mft::set_guess_provider(g_app->hwnd_list, guess_for_row, guess_shown_peek);
    castlemist::hex::set_data(g_app->hwnd_hex_before, nullptr, 0);
    castlemist::hex::set_data(g_app->hwnd_hex_after, nullptr, 0);
    clear_struct_tree(); // fresh archive, nothing selected yet to lazily repopulate
    castlemist::gfx::clear_texture();
    castlemist::render::clear_model();
    castlemist::texpanel::set_model(g_app->hwnd_tex_info, nullptr);
    SetWindowTextW(g_app->hwnd_text_preview, L"");
    set_export_enabled(false);
    castlemist::info::show_dat_info(g_app->hwnd_info, g_app->data_gw2);
    SetWindowTextW(g_app->hwnd_search_edit, L"");
    InvalidateRect(g_app->hwnd_preview, nullptr, FALSE);

    wchar_t title[512];
    swprintf(title, 512, L"castlemist - %ls (%zu assets)", path, g_app->data_gw2.mft_base_id_data_list.size());
    SetWindowTextW(hwnd, title);
    {
        shell::Event installed{shell::EventKind::ArchiveInstalled};
        installed.text = path;
        shell::notify(installed);
    }
    // on_archive_installed() may have put "Index not used: ..." in the status label;
    // nothing below overwrites it, unless this archive's own index is known and opened.
    renew_content_map(hwnd);
    open_index_of_archive(hwnd);
    tell_archive_now();
}

void do_open_file(HWND hwnd) {
    wchar_t path[MAX_PATH] = L"";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"Guild Wars 2 Archive (*.dat)\0*.dat\0All Files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&ofn)) return;
    load_dat_path(hwnd, path);
}

// Open an asset that is not inside a .dat -- something exported from the archive,
// or a file that was never in one. Runs the same detection as an archive entry, so
// ATEX-family textures, DDS, Bink video, audio, packfiles and text all preview
// exactly as they do when browsing Gw2.dat.
void do_open_loose_file(HWND hwnd) {
    wchar_t path[MAX_PATH] = L"";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    // "All Files" is not last by accident: an export carries whatever extension
    // the user typed, and raw MFT dumps usually have none at all.
    ofn.lpstrFilter =
        L"Textures (ATEX family, DDS)\0*.atex;*.attx;*.atec;*.atep;*.ateu;*.atet;*.ctex;*.dds\0"
        L"Images\0*.png;*.jpg;*.jpeg;*.bmp;*.webp;*.avif\0"
        L"Video (Bink)\0*.bik;*.bk2\0"
        L"All Files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.nFilterIndex = 4;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&ofn)) return;
    open_loose_file_path(hwnd, path);
}

// The file at @p path in the preview (File > Open file, and a path in the output of
// a command run from the browser shell). False, after saying why, when it cannot be read.
bool open_loose_file_path(HWND hwnd, const wchar_t* path) {
    std::ifstream in(std::filesystem::path(path), std::ios::binary);
    if (!in) {
        popup_notice(hwnd, L"Could not open that file.", L"castlemist", MB_ICONWARNING | MB_OK);
        return false;
    }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.empty()) {
        popup_notice(hwnd, L"That file is empty.", L"castlemist", MB_ICONWARNING | MB_OK);
        return false;
    }

    std::string source;
    {
        int len = WideCharToMultiByte(CP_UTF8, 0, path, -1, nullptr, 0, nullptr, nullptr);
        if (len > 0) { source.resize(static_cast<size_t>(len) - 1);
                       WideCharToMultiByte(CP_UTF8, 0, path, -1, source.data(), len, nullptr, nullptr); }
    }

    const uint64_t file_bytes = bytes.size();
    ExtractedEntry entry;
    try {
        entry = extract_loose_file(std::move(bytes), source);
    } catch (const std::exception&) {
        popup_notice(hwnd, L"Could not read that file.", L"castlemist", MB_ICONWARNING | MB_OK);
        return false;
    }

    // There is no MFT index for a loose file. UINT32_MAX makes the two id lookups
    // inside apply_extracted_entry resolve to baseId 0, which never matches.
    PreviewKind kind = entry.kind;
    size_t shown = entry.decompressed.size();
    // An archive extraction still in flight is for the row shown before: its result
    // must not replace this file (WM_APP_EXTRACT_DONE discards an older generation).
    g_app->preview_request.invalidate();
    cancel_preview_extract();
    show_loading(false, 0);
    apply_extracted_entry(UINT32_MAX, std::move(entry));
    // The inspector names this file; nothing of the last archive entry stays.
    g_app->set_loose({path, file_bytes});
    castlemist::info::show_loose_info(g_app->hwnd_info, g_app->current_entry(), g_app->loose_path, file_bytes);

    const wchar_t* name = wcsrchr(path, L'\\');
    name = name ? name + 1 : path;
    wchar_t st[MAX_PATH + 96];
    if (kind == PreviewKind::None)
        swprintf(st, MAX_PATH + 96, L"%ls - unrecognised format, showing %zu bytes as hex", name, shown);
    else
        swprintf(st, MAX_PATH + 96, L"%ls - %zu bytes", name, shown);
    SetWindowTextW(g_app->hwnd_status_label, st);
    // As for an archive entry (window_proc.cpp, WM_APP_EXTRACT_DONE): the browser
    // shell feeds its own viewers on this, so a loose file shows in them too.
    shell::Event applied{shell::EventKind::EntryApplied};
    applied.mft_index = UINT32_MAX;
    shell::notify(applied);
    return true;
}

// ---- index building -------------------------------------------------------

namespace {

using castlemist::db::BuildOutcome;
using castlemist::db::BuildProgress;
using castlemist::db::PendingIndex;

struct IndexJob {
    WPARAM id = 0;
    std::wstring out;
    std::wstring reopen_path;
    std::string dat;
    std::string generation;
    std::optional<std::string> expected_destination;
    std::atomic<bool> cancel{false};
    std::thread worker;
    castlemist::db::BuildResult result;
    PendingIndex pending;
    bool checking_startup = false;
    bool recovering_startup = false;
    bool tried_publish = false;
    bool finishing = false;
    bool open_when_done = false;
    bool update = false;             // the open index, in its own place
    IndexClock clock;                // UI thread
    std::atomic<bool> let_go{false}; // the UI thread closed the index that is to be replaced
    uint64_t archive_gen = 0;
    std::atomic<bool> worker_done{false};
};

std::unique_ptr<IndexJob> g_index_job;
WPARAM g_next_index_job = 0;
bool g_index_close_prompt = false;
bool g_index_close_pending = false;
std::wstring g_index_failure;

std::string narrow_utf8(const std::wstring& w) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                                         nullptr, 0, nullptr, nullptr);
    std::string text(static_cast<size_t>(size), '\0');
    if (size > 0)
        WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                            text.data(), size, nullptr, nullptr);
    return text;
}

IndexJob& new_index_job() {
    g_index_job = std::make_unique<IndexJob>();
    return *g_index_job;
}

template<class Work>
void run_index_worker(HWND hwnd, IndexJob& job, Work work) {
    job.worker_done.store(false);
    job.id = ++g_next_index_job;
    try {
        job.worker = std::thread([hwnd, &job, work = std::move(work)] {
            try {
                work();
            } catch (const std::exception& e) {
                job.result = {BuildOutcome::Failed, e.what(), {}};
            }
            job.worker_done.store(true);
            PostMessageW(hwnd, WM_APP_INDEX_DONE, job.id, 0);
        });
    } catch (const std::system_error& e) {
        job.result = {BuildOutcome::Failed, e.what(), {}};
        job.worker_done.store(true);
        PostMessageW(hwnd, WM_APP_INDEX_DONE, job.id, 0);
    }
}

double clock_seconds() { return static_cast<double>(GetTickCount64()) / 1000.0; }

/// The status line and the bar say how far the job is (UI thread).
void show_index_job(IndexJob& job) {
    const BuildProgress p = index_progress();
    job.clock.heard(p, clock_seconds());
    SetWindowTextW(g_app->hwnd_status_label, index_progress_text(p, job.clock, job.update, !g_app->embedded).c_str());
    shell::notify(shell::Event{shell::EventKind::IndexBuild});
}

/// The job is over, or its end is on its way: the bar and the lists hear it.
void forget_index_job() {
    g_index_job.reset();
    shell::notify(shell::Event{shell::EventKind::IndexBuild});
}

/// Opens the index at @p path again, or its new version, without holding the window still.
/// @p new_from: the Gw2.dat it was just made from, which may be newer than the open one.
void reopen_index(HWND hwnd, const std::wstring& path, const std::string& new_from, std::function<void()> then) {
    std::string error;
    if (!castlemist::db::open(path, error)) {
        reject_open_index();   // what the lists still show of it goes too
        g_app->rejected_index_path = path;
        SetWindowTextW(g_app->hwnd_status_label, (L"The index could not be opened again: " + utf8_to_wide(error)).c_str());
        return;
    }
    // The game was updated while its archive was open here: the index knows the new one.
    if (!new_from.empty() && g_app->dat_loaded && g_app->data_gw2.file_info.file_path == new_from &&
        !castlemist::db::usable_for_archive()) {
        start_load_dat(hwnd, castlemist::core::from_ansi(new_from),
                       [hwnd, then = std::move(then)](bool) { start_open_index(hwnd, /*silent=*/true, then); });
        return;
    }
    start_open_index(hwnd, /*silent=*/true, std::move(then));
}

auto index_progress_callback(HWND hwnd, WPARAM job_id) {
    return [hwnd, job_id](const BuildProgress& progress) {
        set_index_progress(progress);
        PostMessageW(hwnd, WM_APP_INDEX_PROGRESS, job_id, 0);
    };
}

void start_index_publish(HWND hwnd, IndexJob& job, bool recovery_only) {
    // A release-dating job holds the open index (and its history) open on its own SQLite
    // connections, and the new file cannot be moved over it while it does: cancel it and
    // keep jobs off the index until the publish is over (asset_ages_ui.cpp).
    hold_asset_ages_for_publish();
    settle_background_reads();   // one may still read the index that is about to be replaced
    if (archive_generation() == job.archive_gen && castlemist::db::is_open_file(job.out)) {
        job.reopen_path = castlemist::db::path();
        reject_open_index();
    }
    job.tried_publish = true;
    BuildProgress p;
    p.publishing = true;
    p.phase = castlemist::db::BuildPhase::Publishing;
    set_index_progress(p);
    show_index_job(job);
    run_index_worker(hwnd, job, [hwnd, &job, recovery_only] {
        struct Release {
            ~Release() { release_asset_ages_hold(); }
        } release;
        // A cancelled dating job stops after its current step; on a timeout the publish
        // still runs and its own retries report a file that stays locked.
        wait_asset_ages_off_index(&job.cancel);
        const std::string db = narrow_utf8(job.out);
        job.result = castlemist::db::publish_index(db, job.dat, job.generation, nullptr, &job.cancel,
                                                  index_progress_callback(hwnd, job.id), recovery_only, 12000,
                                                  job.expected_destination);
    });
}

} // namespace

bool index_build_active() { return g_index_job != nullptr; }

bool index_build_cancellable() {
    return g_index_job && g_index_job->worker.joinable() && !g_index_job->worker_done.load();
}

bool cancel_index_build() {
    if (!index_build_cancellable()) return false;
    g_index_job->cancel.store(true);
    if (g_app)
        SetWindowTextW(g_app->hwnd_status_label, g_index_job->update ? L"Stopping the index update..." : L"Stopping the index build...");
    shell::notify(shell::Event{shell::EventKind::IndexBuild});
    return true;
}

shell::IndexBuildState index_build_state() {
    shell::IndexBuildState s;
    if (!g_index_job || g_index_job->checking_startup) return s;
    s.running = true;
    s.can_stop = index_build_cancellable() && !g_index_job->cancel.load() &&
                 index_progress().phase < castlemist::db::BuildPhase::Finalizing;
    s.part = g_index_job->clock.part();
    return s;
}

void on_index_progress(WPARAM job_id) {
    if (index_build_progress_is_current(job_id)) show_index_job(*g_index_job);
}

void on_index_release(WPARAM job_id) {
    if (!g_index_job || g_index_job->id != job_id || g_index_job->worker_done.load()) return;
    IndexJob& job = *g_index_job;
    // As start_index_publish() does, but the lists keep what they show: the new index is open
    // again in a moment.
    hold_asset_ages_for_publish();
    job.tried_publish = true;
    settle_background_reads();
    if (castlemist::db::is_open_file(job.out)) {
        job.reopen_path = castlemist::db::path();
        set_aside_open_index();
    }
    job.let_go.store(true);
}

std::wstring index_build_failure() { return g_index_failure; }
void clear_index_build_failure() { g_index_failure.clear(); }

void finish_index_worker_on_shutdown() {
    cancel_index_build();
    if (g_index_job && g_index_job->worker.joinable()) g_index_job->worker.join();
    release_asset_ages_hold();
    g_index_job.reset();
}

bool defer_close_for_index(HWND hwnd) {
    if (!g_index_job) return false;
    if (g_index_close_prompt || g_index_close_pending || g_index_job->finishing) return true;
    if (!g_index_job->checking_startup) {
        g_index_close_prompt = true;
        const std::wstring question = index_close_question(index_progress().phase, g_index_job->out);
        const int answer = MessageBoxW(hwnd, question.c_str(), L"castlemist",
                                       MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2);
        g_index_close_prompt = false;
        if (answer != IDYES) {
            if (!g_index_job->worker.joinable())
                PostMessageW(hwnd, WM_APP_INDEX_DONE, g_index_job->id, 0);
            return true;
        }
    }
    g_index_close_pending = true;
    cancel_index_build();
    SetWindowTextW(g_app->hwnd_status_label, L"Waiting for the index operation to stop...");
    if (!g_index_job->worker.joinable())
        PostMessageW(hwnd, WM_APP_INDEX_DONE, g_index_job->id, 0);
    return true;
}

bool offer_pending_index_publish(HWND hwnd) {
    if (g_index_job || castlemist::db::is_open()) return false;
    std::vector<std::wstring> paths;
    for (const auto& candidate : index_db_candidates()) {
        std::error_code error;
        const auto full = std::filesystem::absolute(candidate, error);
        if (!error) paths.push_back(full.wstring());
    }
    std::string bound_revision = castlemist::db::bound_archive();
    IndexJob& job = new_index_job();
    job.checking_startup = true;
    job.archive_gen = archive_generation();
    run_index_worker(hwnd, job, [&job, paths = std::move(paths), revision = std::move(bound_revision)] {
        for (const auto& path : paths) {
            if (job.cancel.load()) return;
            // Startup recovery is for a first index. The explicit Build command handles
            // replacements, after the save dialog names the destination and asks.
            if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES ||
                GetLastError() != ERROR_FILE_NOT_FOUND)
                continue;
            auto pending = castlemist::db::pending_index(narrow_utf8(path));
            if (pending.kind != PendingIndex::Kind::Complete || pending.dat_path.empty() ||
                pending.generation_id.empty())
                continue;
            if (!revision.empty()) {
                std::string why;
                auto archive = castlemist::db::read_archive_identity(castlemist::core::to_ansi(utf8_to_wide(pending.dat_path)), why);
                if (!archive || archive->to_string() != revision) continue;
            }
            job.out = path;
            job.pending = std::move(pending);
            return;
        }
    });
    return true;
}

namespace {

/// File > Build Index DB, or, with @p why_asked, what "Update the index" falls back to: the
/// save window then says that sentence and the new index opens without a question.
void ask_and_build_index(HWND hwnd, const std::wstring& why_asked, bool offer_open_place) {
    // Source archive: reuse the open one so the common case is two clicks, but
    // still allow indexing a .dat that is not currently loaded.
    std::wstring dat_w;
    if (g_app->dat_loaded && !g_app->data_gw2.file_info.file_path.empty()) {
        const std::string& p = g_app->data_gw2.file_info.file_path;
        dat_w = castlemist::core::from_ansi(p);
    } else {
        wchar_t path[MAX_PATH] = L"";
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = hwnd;
        ofn.lpstrFilter = L"Guild Wars 2 Archive (*.dat)\0*.dat\0All Files\0*.*\0";
        ofn.lpstrFile = path;
        ofn.nMaxFile = MAX_PATH;
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (!GetOpenFileNameW(&ofn)) return;
        dat_w = path;
    }

    // Default to the index this window has (or just refused) so a rebuild lands on it.
    wchar_t out[MAX_PATH] = L"gw2_index.db";
    {
        std::wstring def = castlemist::db::is_open() ? castlemist::db::path() : g_app->rejected_index_path;
        if (def.empty() || !offer_open_place) def = setup_location(SetupLocation::Index);
        if (!def.empty() && def.size() < MAX_PATH) wcsncpy_s(out, def.c_str(), _TRUNCATE);
    }
    OPENFILENAMEW sfn{};
    sfn.lStructSize = sizeof(sfn);
    sfn.hwndOwner = hwnd;
    sfn.lpstrFilter = L"Index database (*.db)\0*.db\0All Files\0*.*\0";
    sfn.lpstrFile = out;
    sfn.nMaxFile = MAX_PATH;
    sfn.lpstrTitle = why_asked.empty() ? L"Save index database as" : why_asked.c_str();
    sfn.Flags = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
    if (!why_asked.empty()) SetWindowTextW(g_app->hwnd_status_label, (why_asked + L".").c_str());
    if (!GetSaveFileNameW(&sfn)) return;

    start_index_build(hwnd, dat_w, out, !why_asked.empty());
}

} // namespace

void do_build_index(HWND hwnd) {
    if (g_index_job) {
        if (!g_index_job->finishing && !g_index_job->checking_startup && !g_index_close_pending) cancel_index_build();
        return;
    }
    ask_and_build_index(hwnd, {}, true);
}

void do_update_index(HWND hwnd) {
    // Unlike the build command, a second click does not stop the first.
    if (g_index_job || g_index_close_pending) return;
    settle_background_reads();   // one may be opening the index right now
    const bool open = castlemist::db::is_open() && g_app->index_loaded;
    std::error_code ec;
    const std::wstring named = open ? castlemist::db::path() : g_app->rejected_index_path;
    const std::wstring path = named.empty() ? named : std::filesystem::absolute(named, ec).wstring();
    if (path.empty() || ec || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
        return ask_and_build_index(hwnd, L"No index is open: choose where to save a new one", true);
    if (const std::wstring trouble = index_place_trouble(path); !trouble.empty())
        return ask_and_build_index(hwnd, trouble, false);

    const std::wstring dat = g_app->dat_loaded ? castlemist::core::from_ansi(g_app->data_gw2.file_info.file_path)
                                               : castlemist::db::dat_path();
    if (dat.empty() || GetFileAttributesW(dat.c_str()) == INVALID_FILE_ATTRIBUTES)
        return popup_notice(hwnd, L"The update reads the game's files. Open Gw2.dat first, then update the index.",
                            L"castlemist", MB_ICONINFORMATION | MB_OK);
    if (!open) {   // refused: it may be the index of another game folder, which stays
        const auto meta = castlemist::db::index_meta(path);
        const auto from = meta.find("dat_path");
        if (setup::index_owner(true, from == meta.end() ? std::string() : from->second, dat) == setup::IndexOwner::OtherArchive)
            return ask_and_build_index(hwnd, L"Your index was made from another Gw2.dat: choose where to save the new one", false);
    }
    if (castlemist::tpl::source_path().empty())   // it would lose the lists instead of filling them
        return popup_notice(hwnd, L"The update needs the struct template. Load it with File > Load Struct JSON, then update the index.",
                            L"castlemist", MB_ICONINFORMATION | MB_OK);

    ULARGE_INTEGER free{};
    if (GetDiskFreeSpaceExW(std::filesystem::path(path).parent_path().c_str(), &free, nullptr, nullptr))
        if (const std::wstring trouble =
                index_room_trouble(path, castlemist::db::index_update_bytes(narrow_utf8(path)), free.QuadPart);
            !trouble.empty())
            return popup_notice(hwnd, trouble, L"castlemist", MB_ICONWARNING | MB_OK);

    std::string why;
    auto identity = castlemist::db::index_destination_identity(narrow_utf8(path), why);
    if (!identity)
        return popup_notice(hwnd, L"The index could not be checked: " + utf8_to_wide(why), L"castlemist", MB_ICONERROR | MB_OK);
    start_index_build(hwnd, dat, path, /*open_when_done=*/true, std::move(identity), /*update=*/true);
}

bool start_index_build(HWND hwnd, const std::wstring& dat_w, const std::wstring& out, bool open_when_done,
                       std::optional<std::string> expected_destination, bool update) {
    if (g_index_job) return false;
    settle_background_reads();
    castlemist::db::BuildOptions opt;
    // The native .dat reader accepts the Windows narrow path used to open the archive.
    opt.dat_path = castlemist::core::to_ansi(dat_w);
    if (castlemist::core::from_ansi(opt.dat_path) != dat_w) {
        g_index_failure = L"The archive path cannot be represented in the Windows code page used by the archive reader.";
        popup_notice(hwnd, g_index_failure.c_str(), L"castlemist", MB_ICONERROR | MB_OK);
        return false;
    }
    opt.db_path = narrow_utf8(out);
    opt.expected_destination = std::move(expected_destination);
    opt.template_path = castlemist::tpl::source_path();
    opt.clues = castlemist::extract::read_index_clues;
    opt.clue_revision = castlemist::extract::kIndexClueRevision;
    opt.clue_kinds = castlemist::extract::index_clue_kinds();

    IndexJob& job = new_index_job();
    job.update = update;
    job.clock.start(clock_seconds());
    job.out = out;
    job.dat = opt.dat_path;
    job.expected_destination = opt.expected_destination;
    job.archive_gen = archive_generation();
    job.open_when_done = open_when_done;
    clear_index_build_failure();

    BuildProgress loading;
    loading.loading_mft = true;
    loading.phase = castlemist::db::BuildPhase::LoadingMft;
    set_index_progress(loading);
    if (opt.template_path.empty())
        SetWindowTextW(g_app->hwnd_status_label,
                       L"Index build started (no struct template - chunk variants will be blank, and no name-guess clues)...");
    else
        show_index_job(job);
    // Asked for by the worker when the new index is complete: until then the lists answer
    // from the old one.
    opt.release_destination = [hwnd, &job] {
        PostMessageW(hwnd, WM_APP_INDEX_RELEASE, job.id, 0);
        while (!job.let_go.load() && !job.cancel.load()) Sleep(20);
        wait_asset_ages_off_index(&job.cancel);
    };

    // The normal builder checks and resumes a saved generation, including complete
    // candidates. Reselecting the destination is sufficient to recover it.
    run_index_worker(hwnd, job, [hwnd, &job, opt = std::move(opt)] {
        job.result = castlemist::db::build_index(opt, index_progress_callback(hwnd, job.id), &job.cancel);
    });
    shell::notify(shell::Event{shell::EventKind::IndexBuild});
    return true;
}

bool index_job_running() { return g_index_job != nullptr; }

bool index_build_progress_is_current(WPARAM job_id) {
    return g_index_job && g_index_job->id == job_id && !g_index_job->finishing &&
           !g_index_job->cancel.load();
}

void on_index_build_done(HWND hwnd, WPARAM job_id) {
    if (!g_index_job || g_index_job->id != job_id || g_index_job->finishing) return;
    IndexJob& job = *g_index_job;
    if (job.worker.joinable()) job.worker.join();
    // The publish worker released it; again here in case it never started (idempotent).
    if (job.tried_publish) release_asset_ages_hold();
    if (g_index_close_prompt) return;
    if (g_index_close_pending) {
        forget_index_job();
        g_index_close_pending = false;
        DestroyWindow(hwnd);
        return;
    }

    job.finishing = true;
    if (job.checking_startup) {
        if (job.archive_gen == archive_generation() && !castlemist::db::is_open() &&
            job.pending.kind == PendingIndex::Kind::Complete &&
            MessageBoxW(hwnd, index_publish_offer(job.pending, job.out).c_str(), L"castlemist",
                        MB_ICONQUESTION | MB_YESNO) == IDYES &&
            job.archive_gen == archive_generation() && !castlemist::db::is_open()) {
            job.checking_startup = false;
            job.recovering_startup = true;
            job.generation = job.pending.generation_id;
            job.dat = castlemist::core::to_ansi(utf8_to_wide(job.pending.dat_path));
            job.finishing = false;
            start_index_publish(hwnd, job, true);
            return;
        }
        const bool autoload = !castlemist::db::is_open() && job.archive_gen == archive_generation();
        g_index_job.reset();
        const auto then = [hwnd] {
            maybe_offer_setup_at_startup(hwnd);
            request_data_status_refresh();
        };
        if (autoload) return try_autoload_index(hwnd, then);
        open_index_of_archive(hwnd);   // of the archive that was opened meanwhile
        then();
        return;
    }

    const BuildOutcome outcome = job.result.outcome;
    if (outcome == BuildOutcome::PendingPromotion && !job.tried_publish &&
        !job.cancel.load() && !job.result.generation_id.empty()) {
        job.generation = job.result.generation_id;
        job.finishing = false;
        start_index_publish(hwnd, job, false);
        return;
    }

    std::wstring message = utf8_to_wide(job.result.message);
    switch (outcome) {
    case BuildOutcome::Completed:
        SetWindowTextW(g_app->hwnd_status_label, L"Index build finished.");
        if (job.update) {
            reopen_index(hwnd, job.out, job.dat, [hwnd] {
                if (g_app->index_loaded) SetWindowTextW(g_app->hwnd_status_label, L"The index is up to date.");
                request_data_status_refresh();
            });
        } else if (job.archive_gen == archive_generation()) {
            if (job.open_when_done || job.recovering_startup || !job.reopen_path.empty() ||
                MessageBoxW(hwnd, L"Index built. Open it now?", L"castlemist", MB_ICONQUESTION | MB_YESNO) == IDYES) {
                if (job.archive_gen == archive_generation()) load_index_path(hwnd, job.out.c_str());
            }
            // The names in the game's own files come with the content map. The names from the
            // GW2 API are fetched only when asked for (Tools > Download all game names).
            if (!job.open_when_done && ensure_content_map(hwnd) == CmapEnsure::Ready)
                PostMessageW(hwnd, WM_APP_CONTENT_NAMES_DONE, 0, 0);
        }
        break;
    case BuildOutcome::Cancelled:
        SetWindowTextW(g_app->hwnd_status_label,
                       job.update ? L"Index update stopped. The next one goes on from here." : L"Index build cancelled.");
        if (!message.empty() && !job.update) popup_notice(hwnd, message.c_str(), L"castlemist", MB_ICONINFORMATION | MB_OK);
        break;
    case BuildOutcome::ReplacedUnverified:
        SetWindowTextW(g_app->hwnd_status_label, L"Index replaced but not verified - build again to re-check it.");
        popup_notice(hwnd, message.c_str(), L"castlemist", MB_ICONWARNING | MB_OK);
        break;
    case BuildOutcome::PendingPromotion:
    case BuildOutcome::Failed:
        SetWindowTextW(g_app->hwnd_status_label, job.update ? L"The index was not updated. The one you have still works."
                                                 : outcome == BuildOutcome::PendingPromotion
                                                     ? L"Index built; publication is pending."
                                                     : L"Index operation failed.");
        if (job.update && outcome == BuildOutcome::PendingPromotion)
            message = L"The new index is ready, but another program is using the old one. Close other Castlemist windows, "
                      L"then update the index again. That takes less than a minute.";
        else if (job.update)
            message = L"The index was not updated. The one you have still works.\n\n" + message;
        else
            message += L"\n\nTo resume or verify the index, choose File > Build Index DB and select the same archive and destination.";
        popup_notice(hwnd, message.c_str(), L"castlemist",
                     (outcome == BuildOutcome::Failed ? MB_ICONERROR : MB_ICONWARNING) | MB_OK);
        break;
    }
    if (outcome != BuildOutcome::Completed && outcome != BuildOutcome::Cancelled)
        g_index_failure = message;
    // The lists still show what it held: they go on from the file that is there now.
    if (!job.reopen_path.empty() && !castlemist::db::is_open() && !job.recovering_startup) {
        const std::wstring path = std::exchange(job.reopen_path, {}), said = [] {
            wchar_t s[256] = L"";
            GetWindowTextW(g_app->hwnd_status_label, s, 256);
            return std::wstring(s);
        }();
        reopen_index(hwnd, path, {}, [said] { SetWindowTextW(g_app->hwnd_status_label, said.c_str()); });
    }
    if (outcome != BuildOutcome::Completed && outcome != BuildOutcome::ReplacedUnverified &&
        job.archive_gen == archive_generation() && !castlemist::db::is_open()) {
        if (job.recovering_startup) {
            g_index_job.reset();
            try_autoload_index(hwnd, [hwnd] {
                maybe_offer_setup_at_startup(hwnd);
                request_data_status_refresh();
            });
            return;
        }
    }
    const bool show_setup = job.recovering_startup, another = job.archive_gen != archive_generation();
    forget_index_job();
    if (another) open_index_of_archive(hwnd);   // none was opened while this job ran
    if (show_setup) maybe_offer_setup_at_startup(hwnd);
    request_data_status_refresh();
}

void do_load_template(HWND hwnd) {
    wchar_t path[MAX_PATH] = L"";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"Struct template (*.json)\0*.json\0All Files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&ofn)) {
        return;
    }

    std::string error;
    if (!load_template_path(path, error)) MessageBoxA(hwnd, error.c_str(), "Failed to load struct JSON", MB_ICONERROR);
}

bool load_template_path(const std::wstring& path, std::string& error) {
    if (!castlemist::tpl::load_from_file(castlemist::core::to_ansi(path), error)) return false;
    SetWindowTextW(g_app->hwnd_status_label, L"Struct template loaded.");
    request_data_status_refresh();
    // Guesses made with the old template, and rows it could not read, are asked again.
    on_struct_template_installed();

    // The "Structure" tab is a pure function of (current bytes, current
    // template) -- unlike the model/map surfaces it needs no re-extraction,
    // just a re-walk against the newly loaded template. That re-walk also
    // rebuilds the "Chunk:" combo from the fresh tree (see
    // populate_struct_tree's tail call to populate_struct_container_combo).
    if (g_app->dat_loaded && g_app->has_loaded_entry) {
        populate_struct_tree();
    } else {
        // No entry loaded yet to walk -- just clear the combo back to empty
        // rather than leaving a stale chunk list from a previous template/file.
        g_app->struct_root.reset();
        populate_struct_container_combo();
    }

    // The anic sequences and the emote file are read through the template: the entry
    // on show is applied again, so the browser shell reads it with this one.
    if (g_app->has_loaded_entry && (castlemist::core::is_packfile(g_app->current_entry().decompressed, "anic") ||
                                    castlemist::core::is_packfile(g_app->current_entry().decompressed, "emoc"))) {
        if (!g_app->loose_path.empty()) {
            const std::wstring loose = g_app->loose_path;
            open_loose_file_path(g_app->hwnd_main, loose.c_str());
        } else if (g_app->dat_loaded) {
            on_entry_selected(g_app->current_mft_index);
        }
        return true;
    }

    // If a .modl entry is currently selected but wasn't parsed (no template was
    // loaded when it was extracted), re-extract it now that we have the template.
    if (g_app->dat_loaded && g_app->has_loaded_entry && g_app->current_entry().kind == PreviewKind::Model &&
        !g_app->current_entry().model) {
        on_entry_selected(g_app->current_mft_index);
    }
    return true;
}

namespace {
std::wstring g_string_keys_path;  // the textkeys.csv in use
} // namespace

std::wstring loaded_string_keys_path() { return g_string_keys_path; }

// Loads a string-key CSV (textId,key8_hex); also pulls a sibling strs_textbase.csv
// (fileId,baseTextId). With both, packed strs records decrypt in the preview. The two are
// published together (review R46b M6), so no preview sees the new keys with the old textbase.
void load_keys_from(const std::wstring& csv_path) {
    std::wstring dir = csv_path;
    size_t slash = dir.find_last_of(L"\\/");
    dir = (slash == std::wstring::npos) ? L"" : dir.substr(0, slash + 1);
    castlemist::skeys::load_keys_and_textbase(csv_path, dir + L"strs_textbase.csv");
    g_string_keys_path = csv_path;
    request_data_status_refresh();
    if (g_app && g_app->hwnd_status_label) {
        wchar_t msg[192];
        swprintf(msg, 192, L"String keys loaded: %zu  (textbase: %s)",
                 castlemist::skeys::key_count(), castlemist::skeys::textbase_ready() ? L"ok" : L"MISSING strs_textbase.csv");
        SetWindowTextW(g_app->hwnd_status_label, msg);
    }
    if (g_app && g_app->dat_loaded && g_app->has_loaded_entry &&
        g_app->current_entry().kind == PreviewKind::Strs) {
        on_entry_selected(g_app->current_mft_index);
    }
    request_video_subtitles();  // a movie on show may have lines these keys unlock
}

void do_load_keys(HWND hwnd) {
    wchar_t path[MAX_PATH] = L"";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"String keys (*.csv)\0*.csv\0All Files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&ofn)) return;
    load_keys_from(path);
}

// Best-effort: pick up textkeys.csv + strs_textbase.csv at startup so strs
// decrypt "just works" once tools/strs has produced them into dumps/strs/.
void try_autoload_keys() {
    wchar_t exe[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring dir(exe);
    size_t s = dir.find_last_of(L"\\/");
    dir = (s == std::wstring::npos) ? L"" : dir.substr(0, s + 1);
    const wchar_t* rel[] = {L"", L"..\\", L"..\\..\\..\\dumps\\strs\\"};
    for (const wchar_t* r : rel) {
        std::wstring base = dir + r;
        if (GetFileAttributesW((base + L"textkeys.csv").c_str()) != INVALID_FILE_ATTRIBUTES) {
            castlemist::skeys::load_keys_and_textbase(base + L"textkeys.csv", base + L"strs_textbase.csv");
            g_string_keys_path = base + L"textkeys.csv";
            return;
        }
    }
}

namespace {

SavePicker g_save_picker;

} // namespace

bool ask_save_path(OPENFILENAMEW& ofn) {
    if (!g_save_picker) return GetSaveFileNameW(&ofn) != FALSE;
    const std::optional<std::wstring> path = g_save_picker();
    if (!path || path->size() >= ofn.nMaxFile) return false;
    wcscpy_s(ofn.lpstrFile, ofn.nMaxFile, path->c_str());
    return true;
}

void set_save_picker(SavePicker picker) { g_save_picker = std::move(picker); }

void do_export(HWND hwnd, bool export_compressed) {
    // A copy: an entry still loading can take this one's place while the dialog is open.
    const std::vector<uint8_t> data =
        export_compressed ? g_app->current_entry().compressed : g_app->current_entry().decompressed;

    if (!g_app->has_loaded_entry || data.empty()) {
        popup_notice(hwnd, L"Select an entry first.", L"castlemist", MB_ICONINFORMATION);
        return;
    }

    // The stored bytes can still be saved, to look into it: they are what the archive holds.
    if (const std::string& damage = g_app->current_entry().damage; !damage.empty() && !export_compressed) {
        popup_notice(hwnd, (L"The file was not saved: " + utf8_to_wide(damage)).c_str(), L"castlemist", MB_ICONERROR);
        return;
    }

    wchar_t path[MAX_PATH] = L"";
    const std::wstring ext = export_compressed ? L".bin" : decompressed_extension(data);
    wcscpy_s(path, suggested_save_name(ext).c_str());
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = ext == L".bin" ? L"Binary file\0*.bin\0All Files\0*.*\0" : L"All Files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = ext.c_str() + 1;
    ofn.Flags = OFN_OVERWRITEPROMPT;

    if (!ask_save_path(ofn)) return;

    std::string why;
    if (!castlemist::core::write_atomic(std::filesystem::path(path), data.data(), data.size(), why))
        popup_notice(hwnd, (L"The file was not saved: " + utf8_to_wide(why)).c_str(), L"castlemist", MB_ICONERROR);
    else
        set_saved_status(path);
}

namespace {

/// The file or folder name of @p path, for the export's line.
std::string export_file_title(const std::wstring& path) {
    return wide_to_utf8(std::filesystem::path(path).filename().wstring());
}

uint32_t current_model_file_id() {
    const auto ids = get_by_file_id(g_app->data_gw2, g_app->current_mft_index + 1);
    return ids.empty() ? 0 : ids.front();
}

std::string texture_export_notice(const std::vector<castlemist::exportgltf::TextureIssue>& issues,
                                  const std::string& detailsFile = {}) {
    namespace eg = castlemist::exportgltf;
    if (issues.empty()) return {};
    std::string text = "\n\n" + eg::texture_issue_summary(issues) + eg::texture_issue_list(issues, 3);
    if (!detailsFile.empty()) text += "\nSee " + detailsFile + ".";
    return text;
}

}  // namespace

void start_gltf_export(HWND hwnd, std::shared_ptr<const ModelPreview> model, const std::string& glbPath, uint32_t fileId,
                       const std::string& note, const ExportJob& job, size_t far_copies) {
    std::thread([hwnd, model = std::move(model), glbPath, fileId, note, job, far_copies]() {
        auto msg = std::make_unique<GltfExportMsg>();
        msg->note = note;
        msg->far_copies = far_copies;
        // Nothing may reach std::terminate from a detached worker.
        try {
            castlemist::exportgltf::GltfExportOptions opts;
            opts.cancel = job->cancel_flag();
            opts.modelFileId = fileId;
            opts.writeTextureLog = true;
            opts.unmirror = true;
            msg->result = castlemist::exportgltf::export_model_gltf(*model, glbPath, opts);
            if (msg->result.ok) msg->humanoid_note = castlemist::ripper::write_model_humanoid_manifest(*model, glbPath).note;
        } catch (const std::bad_alloc&) {
            msg->result.ok = false;
            msg->result.error = "Not enough memory to write this model.";
        } catch (const std::exception& e) {
            msg->result.ok = false;
            msg->result.error = e.what();
        }
        job->finish();
        if (PostMessageW(hwnd, WM_APP_GLTF_EXPORT_DONE, 1, reinterpret_cast<LPARAM>(msg.get()))) msg.release();
    }).detach();
}

bool prompt_gltf_save_path(HWND hwnd, std::wstring& outPath) {
    wchar_t path[MAX_PATH] = L"";
    wcscpy_s(path, suggested_save_name(L".glb").c_str());
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"glTF Binary (*.glb)\0*.glb\0All Files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"glb";
    ofn.Flags = OFN_OVERWRITEPROMPT;
    if (!ask_save_path(ofn)) return false;
    outPath = path;
    return true;
}

void do_export_gltf_model(HWND hwnd) {
    if (!g_app->has_loaded_entry || g_app->current_entry().kind != PreviewKind::Model ||
        !g_app->current_entry().model) {
        popup_notice(hwnd, L"Select a model entry first.", L"castlemist", MB_ICONINFORMATION);
        return;
    }
    // Export the model's textures exactly as decoded (diffuse/normal, with
    // their own real UVs and materials), with no real-shader bake pass over
    // them. bake_model_textures() (gw2bgfx_view.cpp) rasterizes each
    // material's geometry into a render target sized off the SOURCE texture's
    // own dimensions -- fine in principle, but several real materials decode
    // at (or get clamped to) a 512-square texture whose UV space does not
    // actually cover the whole unit square, so the bake cuts off content that
    // the plain, unbaked texture -- sampled with the mesh's real UVs, same as
    // castlemist's own preview -- has in full. Kept as a *copy* of the model
    // regardless, so the live preview's own data is never touched by the
    // background writer thread below. Taken before the dialog: while it is open an
    // entry still loading can take this one's place, and an animation file's clips
    // change in place (anim_set_clips).
    const auto model = copy_shown_model();
    const size_t farCopies = leave_out_export_far_copies(*model);
    const uint32_t fileId = current_model_file_id();
    std::wstring path;
    if (!prompt_gltf_save_path(hwnd, path)) return;

    std::string glbPath = wide_to_utf8(path);
    SetWindowTextW(g_app->hwnd_status_label, L"Exporting glTF...");
    const ExportJob job = begin_export_job(ExportOwner::Main, "glTF export: " + export_file_title(path), true);
    job->next("Saving the model and its textures");

    start_gltf_export(hwnd, model, glbPath, fileId, {}, job, farCopies);
}

namespace {

// The materials were chosen for @p model: another one shown meanwhile (also under the same
// entry, anim_show_host) stops the atlas export.
bool atlas_model_on_show(const std::shared_ptr<ModelPreview>& model) {
    if (g_app && g_app->has_loaded_entry && model && g_app->current_entry().model == model) return true;
    if (g_app) SetWindowTextW(g_app->hwnd_status_label, L"Atlas export stopped: another file was opened.");
    return false;
}

// The atlas export once the materials of @p model to bake are chosen (do_export_gltf_model_atlas).
void export_gltf_model_atlas_selected(HWND hwnd, const BakeSelectResult& sel, const std::shared_ptr<ModelPreview>& model) {
    if (!sel.proceed) return; // cancelled -- abort the export entirely
    if (!atlas_model_on_show(model)) return;
    AtlasExportIn in;
    if (!prompt_gltf_save_path(hwnd, in.path) || !atlas_model_on_show(model)) return;

    // A copy, so the live preview's own data (and its original UVs) are never touched.
    in.model = copy_shown_model();   // it is on show: checked above
    const size_t farCopies = leave_out_export_far_copies(*in.model);
    in.dat_path = g_app->data_gw2.file_info.file_path;
    // An animation file or graph shows a model of its own: that one's row.
    in.row = g_app->anim_host_base ? g_app->anim_host_base - 1 : g_app->current_mft_index;
    in.file_id = current_model_file_id();
    in.material_set = g_app->material_set;
    in.materials = sel.selected;
    in.game_light = sel.gameLight;
    in.main_view = g_app->hwnd_model_bgfx;
    // How the user turned and zoomed it, which the light follows: only when the Game 1:1 view
    // holds this model (not the character editor's), else it opens as it always does.
    namespace bv = castlemist::gw2bgfxview;
    if (g_app->bgfx_model_loaded && bv::has_model() && !bv::character_mode()) in.turn = bv::view_turn();
    in.job = begin_export_job(ExportOwner::Main, "Atlas export: " + export_file_title(in.path), true);

    SetWindowTextW(g_app->hwnd_status_label, L"Generating UV atlas and baking materials...");
    begin_atlas_export(std::move(in), [hwnd, farCopies](const AtlasExportResult& r) {
        if (!g_app) return;
        if (r.cancelled) {
            SetWindowTextW(g_app->hwnd_status_label, L"Atlas export cancelled.");
            return;
        }
        // Its own message, as a plain export's: the two can run at once.
        auto msg = std::make_unique<GltfExportMsg>(GltfExportMsg{r.gltf, r.humanoid_note, r.note, farCopies});
        on_gltf_export_done(hwnd, reinterpret_cast<LPARAM>(msg.release()));
    });
}

} // namespace

void do_export_gltf_model_atlas(HWND hwnd) {
    if (!g_app->has_loaded_entry || g_app->current_entry().kind != PreviewKind::Model ||
        !g_app->current_entry().model) {
        popup_notice(hwnd, L"Select a model entry first.", L"castlemist", MB_ICONINFORMATION);
        return;
    }

    // Baking is a one-way trip -- see bake_model_atlas's own doc comment --
    // so ask which materials should get it before doing anything else. A
    // material the user leaves unchecked exports exactly like "Export glTF
    // (Model)" (plain, original textures/UVs, still editable).
    const std::shared_ptr<ModelPreview> model = g_app->current_entry().model;
    // The far copies' own materials are not offered when the export leaves them out.
    std::shared_ptr<ModelPreview> offered = model;
    if (!model_export_far_copies() && castlemist::exportgltf::count_far_copies(*model)) {
        offered = std::make_shared<ModelPreview>(*model);
        leave_out_export_far_copies(*offered);
    }
    if (shell::popup_hosted()) {
        // The browser shell asks in a window of its own, with no modal loop: the
        // export goes on when it is answered, if that model is still the one on show.
        begin_bake_select(hwnd, *offered, [hwnd, model](BakeSelectResult sel) {
            export_gltf_model_atlas_selected(hwnd, sel, model);
        });
        return;
    }
    export_gltf_model_atlas_selected(hwnd, show_bake_select_dialog(hwnd, *offered), model);
}

namespace {

/// What the Export World (Map) thread hands back as WM_APP_GLTF_EXPORT_DONE's
/// lparam (wparam 0; 1 is a model glTF export, see GltfExportMsg). Owned by
/// the receiver; deleted by the thread when the post fails.
struct WorldExportMsg {
    castlemist::exportgltf::WorldFolderReport rep;  ///< export_world_folder's report
    std::string error;          ///< a failure around export_world_folder (dat, world)
    std::string dir;            ///< the folder asked for (UTF-8)
    bool fbxOk = false;
    std::string fbxLog;         ///< convert_world_to_fbx's log ("Blender not found" when skipped)
    size_t fbxSet = 0;
    uint32_t fileId = 0;
    double seconds = 0;
    bool cancelled = false;     ///< Cancel was clicked, or the app closes
    /// Export to Unity project: where it went (unity_export.h) and the message's summary,
    /// built on the worker from the files the export wrote.
    std::optional<castlemist::exportgltf::UnityTarget> unity;
    castlemist::exportgltf::UnityExportSummary unitySummary;
};

/// Only one world export at a time (it reads the whole map, then runs Blender).
std::atomic<bool> g_world_export_running{false};
bool g_world_export_unity = false;  // set and read on the UI thread
/// Set when the app closes during an export (review I5): export_world_folder
/// stops at its next model / cell / stage, and Blender is terminated.
std::atomic<bool> g_world_export_cancel{false};

} // namespace

bool world_export_running() { return g_world_export_running.load(); }

void cancel_world_export() { g_world_export_cancel = true; }

bool wait_world_export(int ms) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (g_world_export_running.load()) {
        if (!g_world_export_unity && std::chrono::steady_clock::now() >= until) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return true;
}

namespace {

/// What a world export reads: the template, the archive and the map's file id.
struct WorldInputs {
    std::shared_ptr<const nlohmann::json> tpl;
    std::string datPath;
    uint32_t fileId = 0;
    /// The maps' names, for the manifest: called on the export's thread, it waits for them.
    std::function<std::shared_ptr<const castlemist::format::MapNames>()> mapNames;
    /// The homestead layout the Map Window shows on this map, or null: it goes along.
    std::shared_ptr<const castlemist::world::HomesteadPlan> homestead;
    /// Only this piece of the map (world/map_piece.h), its middle moved to 0, 0 or not.
    std::optional<castlemist::world::PieceRect> piece;
    bool pieceToMiddle = true;
    /// The folder's first words: the map's id and name, and the piece's.
    std::string folder_name() const {
        const std::string s = castlemist::format::map_folder_name(shell::map_names(), fileId);
        return piece ? s + "_" + castlemist::world::piece_name(*piece) : s;
    }
};

/// The inputs for the map @p file (0: the selected one), or false after saying why.
bool world_export_inputs(HWND hwnd, WorldInputs& in, uint32_t file = 0) {
    if (!file && (!g_app->has_loaded_entry || g_app->current_entry().kind != PreviewKind::Map ||
                  g_app->current_entry().decompressed.empty())) {
        popup_notice(hwnd, L"Select a map entry first.", L"castlemist", MB_ICONINFORMATION);
        return false;
    }
    if (g_world_export_running.load()) {
        popup_notice(hwnd, L"A world export is already running; wait for it to finish.", L"castlemist",
                     MB_ICONINFORMATION);
        return false;
    }
    in.tpl = castlemist::tpl::get_or_auto_load();
    if (!in.tpl) {
        popup_notice(hwnd, L"Load the struct template first (File > Load Struct JSON...).", L"castlemist",
                     MB_ICONINFORMATION);
        return false;
    }
    in.fileId = file;
    if (!file) {
        const std::vector<uint32_t> fids = get_by_file_id(g_app->data_gw2, g_app->current_mft_index + 1);
        if (!fids.empty()) in.fileId = fids.front();
    }
    in.mapNames = map_names_waiter();
    in.homestead = homestead_on_map(in.fileId);
    in.datPath = g_app->data_gw2.file_info.file_path;
    if (in.fileId == 0 || in.datPath.empty()) {
        popup_notice(hwnd, L"This map entry has no file id in an open .dat, so it cannot be exported.",
                     L"castlemist", MB_ICONINFORMATION);
        return false;
    }
    return true;
}

void start_world_export(HWND hwnd, const WorldInputs& in, const std::string& dirUtf8,
                        castlemist::exportgltf::WorldFolderOptions opts,
                        std::optional<castlemist::exportgltf::UnityTarget> unity);
void export_world_folder_of(HWND hwnd, const WorldInputs& in);
void export_unity_world_of(HWND hwnd, const WorldInputs& in);

} // namespace

// The File menu's checked item "Prop and Weather Sounds in Map Exports". On unless turned off.
bool map_export_sounds() { return read_ui_pref_dword(L"MapExportSounds").value_or(1) != 0; }
void set_map_export_sounds(bool on) { write_ui_pref_dword(L"MapExportSounds", on ? 1 : 0); }
bool ask_guild_emblem() { return read_ui_pref_dword(L"AskGuildEmblem").value_or(1) != 0; }
void set_ask_guild_emblem(bool on) { write_ui_pref_dword(L"AskGuildEmblem", on ? 1 : 0); }
// The File menu's checked item "3D Stars in Map Exports (Unity)". Off unless turned on.
bool map_export_stars_3d() { return read_ui_pref_dword(L"MapExportStars3D").value_or(0) != 0; }
void set_map_export_stars_3d(bool on) { write_ui_pref_dword(L"MapExportStars3D", on ? 1 : 0); }
// The File menu's checked item "Everything at Once in Map Exports". Off in every new session.
namespace { bool g_map_export_everything = false; }
bool map_export_everything() { return g_map_export_everything; }
void set_map_export_everything(bool on) { g_map_export_everything = on; }
// The File menu's checked item "Keep Far Copies in Model Exports". Off unless turned on.
bool model_export_far_copies() { return read_ui_pref_dword(L"ModelExportFarCopies").value_or(0) != 0; }
void set_model_export_far_copies(bool on) { write_ui_pref_dword(L"ModelExportFarCopies", on ? 1 : 0); }

size_t leave_out_export_far_copies(ModelPreview& model) {
    return model_export_far_copies() ? 0 : castlemist::exportgltf::leave_out_far_copies(model).meshes;
}

// "Export World (Map)...": the cell folder, manifest.json and per-cell glTF of
// the selected map (exportgltf::export_world_folder), then every .glb to .fbx in
// one Blender session (ripper::convert_world_to_fbx) -- the CLI's
// `world-export --out-dir` steps. The thread opens its own Gw2Dat
// (g_app->data_gw2 belongs to the UI thread), as the Map Window's loader does.
void do_export_world_map(HWND hwnd) {
    WorldInputs in;
    if (world_export_inputs(hwnd, in)) export_world_folder_of(hwnd, in);
}

namespace {

void export_world_folder_of(HWND hwnd, const WorldInputs& in) {
    namespace eg = castlemist::exportgltf;
    wchar_t path[MAX_PATH] = L"";
    wcsncpy(path, utf8_to_wide(in.folder_name()).c_str(), MAX_PATH - 1);
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrTitle = L"Export World - the file name becomes the folder name";
    ofn.lpstrFilter = L"World export folder\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_NOTESTFILECREATE;
    if (!ask_save_path(ofn)) return;

    std::wstring full = path;
    const size_t slash = full.find_last_of(L"\\/");
    std::wstring parent = slash == std::wstring::npos ? L"." : full.substr(0, slash);
    std::wstring stem = slash == std::wstring::npos ? full : full.substr(slash + 1);
    // The name is the folder name as typed: a dot is part of it ("map.v2"), not
    // an extension to drop (review M7).
    if (stem.empty()) stem = L"world";
    const std::wstring dirW = parent + L"\\" + stem;

    eg::WorldFolderOptions opts;
    {
        // export_world_folder replaces only a folder that holds a previous
        // export (a manifest.json of format castlemist-world); ask before it
        // does, and refuse any other folder that has a manifest.json (review I6).
        std::error_code ec;
        if (eg::is_world_export_folder(wide_to_utf8(dirW))) {
            const std::wstring q = L"The folder\n" + dirW +
                                   L"\nholds a previous world export. Replace it (its contents are removed)?";
            if (MessageBoxW(hwnd, q.c_str(), L"Export World", MB_ICONQUESTION | MB_YESNO) != IDYES) return;
            opts.overwrite = true;
        } else if (std::filesystem::exists(std::filesystem::path(dirW) / L"manifest.json", ec)) {
            const std::wstring m = L"The folder\n" + dirW +
                                   L"\nhas a manifest.json that is not a castlemist world export, so it is not "
                                   L"replaced. Choose an empty or new folder.";
            popup_notice(hwnd, m.c_str(), L"Export World", MB_ICONWARNING);
            return;
        }
    }

    start_world_export(hwnd, in, wide_to_utf8(dirW), opts, std::nullopt);
}

} // namespace

// File > Export to Unity project... on a map: the same export into the Unity project's
// Assets/Castlemist_Exports/map_<id>_World/ (a new name when that map is already there:
// a world folder is never written over, it also holds Import World's scene).
void do_export_unity_world(HWND hwnd) {
    WorldInputs in;
    if (world_export_inputs(hwnd, in)) export_unity_world_of(hwnd, in);
}

// The Map Window's "Export a piece": one of the two, with only a rectangle of the map in it.
void export_map_piece(HWND hwnd, uint32_t file, const castlemist::world::PieceRect& piece, bool to_middle, bool unity) {
    WorldInputs in;
    if (!world_export_inputs(hwnd, in, file)) return;
    in.piece = piece;
    in.pieceToMiddle = to_middle;
    unity ? export_unity_world_of(hwnd, in) : export_world_folder_of(hwnd, in);
}

namespace {

void export_unity_world_of(HWND hwnd, const WorldInputs& in) {
    begin_unity_export(hwnd, castlemist::exportgltf::UnityKind::World, in.folder_name() + "_World",
                       "world " + std::to_string(in.fileId), [hwnd, in](const castlemist::exportgltf::UnityTarget& t) {
        if (g_world_export_running.load()) {   // started while the project was being picked
            castlemist::exportgltf::UnityExportSummary s;
            s.kind = t.kind;
            s.assetsPath = t.assetsPath;
            s.error = "A world export is already running. Wait for it to finish.";
            finish_unity_export(hwnd, s);
            return;
        }
        const std::u8string f8 = t.folder.u8string();
        start_world_export(hwnd, in, std::string(f8.begin(), f8.end()), {}, t);
    });
}

void start_world_export(HWND hwnd, const WorldInputs& in, const std::string& dirUtf8,
                        castlemist::exportgltf::WorldFolderOptions opts,
                        std::optional<castlemist::exportgltf::UnityTarget> unity) {
    namespace eg = castlemist::exportgltf;
    const auto tpl = in.tpl;
    const std::string datPath = in.datPath;
    const uint32_t fileId = in.fileId;
    // What is on the map: as the Map Window shows it, else a normal day.
    const std::string state = map_export_everything() ? std::string("all") : mapwin_state_words(fileId);
    const wchar_t* holds = state == "all" ? L"everything at once" : state.empty() || state == "normal" ? L"a normal day" : L"what the Map Window shows";
    wchar_t st[260];
    swprintf(st, 260,
             L"Exporting %ls (map %u%ls), %ls: cells, models, terrain, sky, then FBX in Blender... a large map takes minutes.",
             in.piece ? L"a piece of the world" : L"world", fileId, in.homestead ? L", with its homestead layout" : L"", holds);
    SetWindowTextW(g_app->hwnd_status_label, st);

    g_world_export_cancel = false;
    opts.cancel = &g_world_export_cancel;
    const ExportJob job = begin_export_job(ExportOwner::Main,
                                           (unity ? "Unity export: " : "Map export: ") + std::filesystem::path(utf8_to_wide(dirUtf8)).filename().string(),
                                           true, &g_world_export_cancel);
    job->plan(opts.sky ? 6 : 5);   // read, then export_world_folder's, then Blender
    job->next("Reading the map");
    opts.progress = job.get();
    // The map's content objects (ambience, prop sounds, weather sounds) need the content packs,
    // which need the index DB; the job is made here because the DB belongs to the UI thread.
    opts.mapSounds = map_export_sounds();
    opts.stars3d = map_export_stars_3d();
    const std::function<std::shared_ptr<castlemist::cntc::PackSet>()> packsJob = particles::effect_packs_job();
    g_world_export_unity = unity.has_value();
    g_world_export_running = true;
    set_export_enabled(g_app->has_loaded_entry);   // greys the menu item while it runs
    try {   // to where the thread starts
    auto work = [hwnd, tpl, datPath, fileId, dirUtf8, opts, unity, packsJob, job, state, mapNames = in.mapNames,
                 homestead = in.homestead, piece = in.piece, toMiddle = in.pieceToMiddle]() {
        // Nothing may reach std::terminate from a detached worker.
        std::unique_ptr<WorldExportMsg> r;
        std::optional<eg::UnityClaim> claim;
        bool committing = false, committed = false;
        try {
            r = std::make_unique<WorldExportMsg>();
            r->fileId = fileId;
            r->dir = dirUtf8;
            r->unity = unity;
            const auto t0 = std::chrono::steady_clock::now();
            auto secs = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
            std::string logText;
            auto progress = [&](const std::string& m) {
                char buf[32];
                std::snprintf(buf, sizeof buf, "[%7.1fs] ", secs());
                logText += buf + m + "\n";
            };
            // Export to Unity project: the world's folder, made new here (claim_unity_target).
            if (unity) {
                claim = eg::claim_unity_target(*unity);
                if (!claim->ok) r->error = claim->why;
            }
            if (r->error.empty()) try {
                auto dat = std::make_unique<Gw2Dat>();
                progress("loading dat");
                load_dat_file(*dat, datPath);
                progress("loading world " + std::to_string(fileId));
                castlemist::world::WorldScene scene = castlemist::world::load_world(*dat, fileId, *tpl);
                {
                    const size_t all = scene.props.size();
                    std::string why;
                    if (!castlemist::world::keep_state(scene, *dat, state, why)) throw std::runtime_error("What is on the map: " + why);
                    progress("on the map (" + (state.empty() ? std::string("normal") : state) + "): " + std::to_string(scene.props.size()) + " of " +
                             std::to_string(all) + " props");
                }
                if (const auto names = mapNames(); !names->file_name(fileId).empty()) {
                    scene.mapName = names->file_name(fileId);
                    scene.mapNameId = names->by_file(fileId).front()->map_id;
                }
                progress("world: " + std::to_string(scene.models.size()) + " models, " +
                         std::to_string(scene.props.size()) + " props");
                if (packsJob) {
                    progress("map content objects");
                    try {
                        const std::shared_ptr<castlemist::cntc::PackSet> packs = packsJob();
                        if (packs) castlemist::world::read_map_content(*packs, scene, scene.mapDef);
                        for (const std::string& w : scene.mapDef.warnings) scene.warnings.push_back(w);
                        progress("map content objects: " + std::to_string(scene.mapDef.objects.size()));
                    } catch (const std::exception& ex) {
                        progress(std::string("map content objects unavailable: ") + ex.what());
                    }
                } else {
                    progress("no index DB: the map ambience, prop sounds and weather sounds are not exported");
                }
                nlohmann::json homesteadJson;
                if (homestead) {
                    homesteadJson = castlemist::world::homestead_json(*homestead, fileId, scene.props.size(), false);
                    progress("homestead: " + castlemist::world::homestead_summary(castlemist::world::place_homestead(*homestead, scene)));
                }
                if (piece) {   // the last thing done to the map: every step after this sees only the piece
                    const castlemist::world::PieceCut cut = castlemist::world::cut_to_piece(scene, *piece, toMiddle);
                    if (!cut.ok) throw std::runtime_error(cut.why);
                    castlemist::world::cut_homestead_json(homesteadJson, cut.propNow);
                    progress(castlemist::world::piece_name(*piece) + ": " + std::to_string(scene.props.size()) + " props, " +
                             std::to_string(scene.models.size()) + " models");
                }
                std::optional<eg::sky::SkyInputs> skyIn;
                if (opts.sky) {
                    try {
                        auto bytes = castlemist::world::read_file_bytes(*dat, fileId);
                        if (bytes) skyIn = eg::sky::load_sky_inputs(*dat, *bytes, *tpl, fileId);
                        if (skyIn && scene.piece) castlemist::world::cut_sky(skyIn->sky, *scene.piece);
                    } catch (const std::exception& ex) {
                        progress(std::string("sky inputs unavailable: ") + ex.what());
                    }
                }
                {
                    auto src = eg::make_dat_model_source(*dat);
                    progress("exporting to " + dirUtf8);
                    r->rep = eg::export_world_folder(scene, *src, skyIn ? &*skyIn : nullptr, dirUtf8, opts);
                }
                progress(r->rep.ok ? "export finished: " + std::to_string(r->rep.cells) + " cells, " +
                                         std::to_string(r->rep.modelsWritten) + " models"
                                   : "export FAILED: " + r->rep.error);
                if (r->rep.ok && homestead && !castlemist::world::write_homestead_json(dirUtf8, homesteadJson))
                    progress("homestead.json could not be written");
                if (r->rep.ok) {
                    nlohmann::json j = eg::report_json(r->rep);
                    // Blender missing or failing leaves the folder valid, as in the CLI.
                    job->last("Making the FBX files in Blender");
                    progress("blender --to-fbx");
                    const auto tf = std::chrono::steady_clock::now();
                    r->fbxOk = castlemist::ripper::convert_world_to_fbx(dirUtf8, r->fbxLog, std::string(), &r->fbxSet,
                                                                         &g_world_export_cancel, job.get());
                    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - tf).count();
                    j["fbx"] = {{"ok", r->fbxOk}, {"log", r->fbxLog}, {"fbxSet", r->fbxSet}, {"seconds", s}};
                    if (!r->fbxOk)
                        j["fbx"]["note"] = castlemist::ripper::kWorldFbxAdvice;
                    progress(r->fbxOk ? "fbx finished: " + std::to_string(r->fbxSet) + " files"
                                      : "fbx FAILED: " + r->fbxLog);
                    // After the manifest on purpose: the manifest is the last file the export writes.
                    std::ofstream lf(std::filesystem::path(std::u8string(dirUtf8.begin(), dirUtf8.end())) / "export.log",
                                     std::ios::binary);
                    if (lf) lf << castlemist::report::log_text(logText + j.dump(2) + "\n", std::filesystem::path(std::u8string(dirUtf8.begin(), dirUtf8.end())));
                }
            } catch (const std::bad_alloc&) {
                r->error = "Not enough memory to export this map.";
            } catch (const std::exception& e) {
                r->error = e.what();
            } catch (...) {
                r->error = "Something went wrong that the app did not expect.";
            }
            r->seconds = secs();
            r->cancelled = job->cancelled();
            if (unity) {   // the message's summary, here on the worker (it lists the folder's files)
                eg::UnityExportSummary& us = r->unitySummary;
                us = castlemist::ripper::unity_summary_of(*unity);
                const bool stopped = r->cancelled && !r->fbxOk;   // Cancel in the Blender step: the project stays as it was
                us.ok = r->error.empty() && r->rep.ok && !stopped;
                us.error = !r->error.empty() ? r->error : !r->rep.error.empty() ? r->rep.error : stopped ? "export cancelled" : "";
                us.fbx = r->fbxOk;
                us.fbxCount = r->fbxSet;
                if (!us.fbx) us.fbxWhy = castlemist::ripper::unity_blender_why(r->fbxLog);
                eg::unity_add_texture_issues(us, r->rep.missingTextures);
                if (us.ok) {
                    committing = true;
                    const eg::UnityCommit c = eg::commit_unity_export(*unity, *claim);
                    committed = c.ok;
                    eg::unity_apply_commit(us, c);
                    size_t longest = 0;
                    for (const std::string& f : us.written)
                        longest = std::max(longest, (unity->folder / std::filesystem::path(std::u8string(f.begin(), f.end())))
                                                        .native().size());
                    if (longest > eg::kUnityFilePathMax)
                        us.note = "Some file paths are too long for Unity (" + std::to_string(longest) +
                                  " characters; Unity stops at 260). Move the project to a shorter path, then export again.";
                } else if (claim && claim->ok) {
                    eg::abandon_unity_export(*unity, *claim);   // only the folder this export made
                }
            }
        } catch (...) {
            if (committing) {   // the map's files are in the project: the message says that, or that it did not finish
                if (!committed) r->unitySummary.ok = false;
            } else {
                r.reset();   // half made: the window is told without it
                try {
                    if (unity && claim && claim->ok) eg::abandon_unity_export(*unity, *claim);
                } catch (...) {
                }
            }
        }
        job->finish();
        g_world_export_running = false;
        if (PostMessageW(hwnd, WM_APP_GLTF_EXPORT_DONE, 0, reinterpret_cast<LPARAM>(r.get()))) (void)r.release();
    };
    std::thread(std::move(work)).detach();
    } catch (...) {   // no memory, or Windows has no room for another thread
        job->finish();
        g_world_export_running = false;
        on_world_export_done(hwnd, 0);
    }
}

/// The message after a world export into a Unity project (its summary was built on the worker).
void on_unity_world_done(HWND hwnd, const WorldExportMsg& r) { finish_unity_export(hwnd, r.unitySummary); }

} // namespace

void on_world_export_done(HWND hwnd, LPARAM lparam) {
    std::unique_ptr<WorldExportMsg> owned(reinterpret_cast<WorldExportMsg*>(lparam));
    set_export_enabled(g_app->has_loaded_entry);   // the menu item is usable again
    if (!owned) {   // it ended with no report
        SetWindowTextW(g_app->hwnd_status_label, L"Map export failed.");
        popup_notice(hwnd, L"The map was not exported. Something went wrong that the app did not expect.\n\n"
                           L"Close other programs to free memory, then try again.",
                     L"Map export failed", MB_ICONERROR);
        return;
    }
    const WorldExportMsg& r = *owned;
    if (r.cancelled && !(r.unity ? r.unitySummary.ok && r.fbxOk : r.fbxOk)) {
        if (r.unity) return cancelled_unity_export();
        SetWindowTextW(g_app->hwnd_status_label, (L"Map export cancelled. The folder is not complete: " + utf8_to_wide(r.dir)).c_str());
        return;
    }
    if (r.unity) return on_unity_world_done(hwnd, r);
    if (!r.error.empty() || !r.rep.ok) {
        SetWindowTextW(g_app->hwnd_status_label, L"World export failed.");
        const std::string why = !r.error.empty() ? r.error : r.rep.error;
        const std::string msg = "Map " + std::to_string(r.fileId) + ", folder:\n" + r.dir + "\n\n" + why +
                                texture_export_notice(r.rep.missingTextures);
        popup_notice(hwnd, utf8_to_wide(msg).c_str(), L"World export failed", MB_ICONERROR);
        return;
    }
    SetWindowTextW(g_app->hwnd_status_label, L"World export finished.");
    const castlemist::exportgltf::WorldFolderReport& e = r.rep;
    char took[64];
    std::snprintf(took, sizeof took, "%.1f s", r.seconds);
    std::string msg = "Wrote the folder:\n" + e.dir + "\n\nManifest: " + e.manifest +
                      "\nCells: " + std::to_string(e.cells) +
                      ", models: " + std::to_string(e.modelsWritten) + " (failed " + std::to_string(e.modelsFailed) +
                      (e.modelsEmpty ? ", " + std::to_string(e.modelsEmpty) + " of them empty: no drawable meshes"
                                     : std::string()) +
                      "), props: " + std::to_string(e.propsWritten) + " (skipped " + std::to_string(e.propsSkipped) +
                      "), unbaked chunks: " + std::to_string(e.chunksUnbaked) +
                      ", warnings: " + std::to_string(e.warnings.size());
    if (!e.warnings.empty()) msg += " (see manifest.json)";
    msg += texture_export_notice(e.missingTextures, "export.log");
    msg += "\n\n";
    if (r.fbxOk) {
        msg += "FBX: " + std::to_string(r.fbxSet) + " .fbx recorded in the manifest.\n" + r.fbxLog;
    } else {
        msg += (r.fbxLog == "Blender not found" ? std::string("FBX skipped: Blender not found.")
                                                : "FBX failed: " + r.fbxLog) +
               "\nThe folder is still valid. " + std::string(castlemist::ripper::kWorldFbxAdvice) + ".";
    }
    msg += "\n\nTook " + std::string(took) + ". export.log in the folder has the full report.";
    // Real failures and the FBX step decide the icon, not the warning count (every
    // real map carries per-material notes) nor empty models (review M10, M2).
    const bool clean = e.modelsFailed == e.modelsEmpty && e.missingTextures.empty() && r.fbxOk;
    popup_notice(hwnd, utf8_to_wide(msg).c_str(), L"World export finished", clean ? MB_ICONINFORMATION : MB_ICONWARNING);
}

void on_gltf_export_done(HWND hwnd, LPARAM lparam) {
    const std::unique_ptr<GltfExportMsg> owned(reinterpret_cast<GltfExportMsg*>(lparam));
    const castlemist::exportgltf::GltfExportResult& r = owned->result;
    if (!r.ok && r.error == "export cancelled") {
        SetWindowTextW(g_app->hwnd_status_label, L"glTF export cancelled. No file was saved.");
        return;
    }
    if (!r.ok) {
        SetWindowTextW(g_app->hwnd_status_label, L"glTF export failed.");
        const std::string msg = r.error + texture_export_notice(r.missingTextures);
        popup_notice(hwnd, utf8_to_wide(msg).c_str(), L"glTF export failed", MB_ICONERROR);
        return;
    }
    set_saved_status(utf8_to_wide(r.glbPath));
    std::string msg = "Wrote:\n" + r.glbPath +
                      "\n\nGeometry, materials, embedded textures, the skeleton/skin and animation are all in "
                      "this one file. Import it into Blender directly; for Unity/VRChat, use Blender's own "
                      "FBX exporter from there.";
    if (!r.particlesJsonPath.empty()) {
        msg += "\n\nThis model also carries baked particle effects, described in:\n" +
               r.particlesJsonPath;
    }
    if (!owned->humanoid_note.empty()) msg += "\n\n" + owned->humanoid_note;
    if (owned->far_copies) msg += "\n\n" + castlemist::exportgltf::far_copies_note(owned->far_copies);
    if (!owned->note.empty()) msg += "\n\n" + owned->note;
    msg += texture_export_notice(r.missingTextures, r.textureLogPath);
    const bool clean = r.missingTextures.empty() && owned->note.empty();
    popup_notice(hwnd, utf8_to_wide(msg).c_str(), L"glTF export finished", clean ? MB_ICONINFORMATION : MB_ICONWARNING);
}

// Only one VRChat export at a time (Blender can run for a while).
std::atomic<bool> g_vrchat_export_running{false};

void ask_model_clips(HWND owner, const ModelPreview& model, std::function<void(castlemist::ripper::ClipPick)> go) {
    namespace rp = castlemist::ripper;
    const size_t total = model.animClips.size();
    if (total <= rp::kManyClips) return go(rp::ClipPick{});
    rp::ClipPick basic;
    basic.choice = rp::ClipChoice::Basic;
    // The buttons say yes and no as well: the classic window's box has no other words.
    popup_ask(owner, utf8_to_wide(rp::clip_question(model)), L"Animations", L"Yes, all", rp::plan_clip_pick(model, basic).kept ? L"No, only the basic ones" : L"No animations",
              [go = std::move(go), basic](bool all) {
                  rp::ClipPick p = basic;
                  if (all) p.choice = rp::ClipChoice::All;
                  go(p);
              },
              [] { SetWindowTextW(g_app->hwnd_status_label, L"Export cancelled."); });
}

static void notice_vrchat_running(HWND hwnd) {
    SetWindowTextW(g_app->hwnd_status_label, L"A VRChat export is already running.");
    popup_notice(hwnd, L"A VRChat export is already running; wait for it to finish.", L"castlemist", MB_ICONINFORMATION);
}

// "Export for VRChat (Model)...": the save dialog picks the folder's parent and name
// (the chosen file's directory and stem); the export itself runs on a thread.
void do_export_vrchat_model(HWND hwnd) {
    if (!g_app->has_loaded_entry || g_app->current_entry().kind != PreviewKind::Model ||
        !g_app->current_entry().model) {
        popup_notice(hwnd, L"Select a model entry first.", L"castlemist", MB_ICONINFORMATION);
        return;
    }
    if (g_vrchat_export_running.load()) return notice_vrchat_running(hwnd);
    // A copy of this model with its clips, taken before the dialog (do_export_gltf_model).
    const auto model = copy_shown_model();
    const size_t farCopies = leave_out_export_far_copies(*model);
    const uint32_t fileId = current_model_file_id();   // for the Blender step's naming and logs (0 when unknown)
    wchar_t path[MAX_PATH] = L"";
    wcscpy_s(path, suggested_save_name(L"").c_str());
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrTitle = L"Export for VRChat - the file name becomes the folder name";
    ofn.lpstrFilter = L"VRChat export folder\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_NOTESTFILECREATE;
    if (!ask_save_path(ofn)) return;

    std::wstring full = path;
    const size_t slash = full.find_last_of(L"\\/");
    std::wstring parent = slash == std::wstring::npos ? L"." : full.substr(0, slash);
    std::wstring stem = slash == std::wstring::npos ? full : full.substr(slash + 1);
    const size_t dot = stem.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0) stem.resize(dot);
    if (stem.empty()) stem = L"model";

    const std::string parentUtf8 = wide_to_utf8(parent), nameUtf8 = wide_to_utf8(stem);
    // A model with many clips: all of them, or only the basic ones? Few: all, no question.
    ask_model_clips(hwnd, *model, [hwnd, model, parentUtf8, nameUtf8, fileId, farCopies](castlemist::ripper::ClipPick clips) {
        if (g_vrchat_export_running.exchange(true))   // another one started while the question was open
            return notice_vrchat_running(hwnd);
        const auto plan = castlemist::ripper::plan_clip_pick(*model, clips);
        SetWindowTextW(g_app->hwnd_status_label,
                       plan.kept > castlemist::ripper::kManyClips
                           ? utf8_to_wide("Exporting for VRChat: Blender bakes " + std::to_string(plan.kept) +
                                          " animations. This can take a long time...").c_str()
                           : L"Exporting for VRChat (Blender runs after the textures)...");
        const ExportJob job = begin_export_job(ExportOwner::Main, "VRChat export: " + nameUtf8, true);
        std::thread([hwnd, model, parentUtf8, nameUtf8, fileId, clips, job, farCopies]() {
            castlemist::ripper::VrchatOptions vrc;
            vrc.clips = clips;
            vrc.progress = job.get();
            vrc.cancel = job->cancel_flag();
            auto* result = new castlemist::ripper::VrchatModelReport(
                castlemist::ripper::export_vrchat_model(*model, parentUtf8, nameUtf8, fileId, vrc));
            result->farCopies = farCopies;
            const bool cancelled = job->cancelled() && result->fbx.empty();
            job->finish();
            if (!PostMessageW(hwnd, WM_APP_VRCHAT_MODEL_DONE, cancelled, reinterpret_cast<LPARAM>(result))) delete result;
            g_vrchat_export_running = false;
        }).detach();
    });
}

void on_vrchat_model_done(HWND hwnd, bool cancelled, LPARAM lparam) {
    std::unique_ptr<castlemist::ripper::VrchatModelReport> owned(
        reinterpret_cast<castlemist::ripper::VrchatModelReport*>(lparam));
    const auto& r = *owned;
    if (cancelled) {
        SetWindowTextW(g_app->hwnd_status_label, (L"VRChat export cancelled. The folder is not complete: " + utf8_to_wide(r.folder)).c_str());
        return;
    }
    if (!r.ok) {
        SetWindowTextW(g_app->hwnd_status_label, L"VRChat export failed.");
        const std::string msg = r.error + texture_export_notice(r.missingTextures);
        popup_notice(hwnd, utf8_to_wide(msg).c_str(), L"VRChat export failed", MB_ICONERROR);
        return;
    }
    set_saved_status(utf8_to_wide(r.folder));
    std::string msg = "Wrote the folder:\n" + r.folder + "\n\n";
    if (!r.fbx.empty()) {
        msg += "FBX: " + r.fbx + "\n";
    } else {
        msg += "No .fbx: " + (r.blender.empty() ? std::string("Blender did not run") : r.blender);
        if (!r.blenderLog.empty()) msg += "\nBlender log: " + r.blenderLog;
        msg += "\n(the .glb, Textures and materials.json were still written)\n";
    }
    msg += "Materials: " + std::to_string(r.materials) + ", animation clips: " + std::to_string(r.clips) +
           ", warnings: " + std::to_string(r.warnings.size());
    if (!r.warnings.empty()) msg += " (see materials.json)";
    if (!r.clipNote.empty()) msg += "\n" + r.clipNote;
    if (!r.humanoidNote.empty()) msg += "\n" + r.humanoidNote;
    if (r.farCopies) msg += "\n" + castlemist::exportgltf::far_copies_note(r.farCopies);
    msg += texture_export_notice(r.missingTextures, r.textureLogPath.empty() ? "materials.json" : "export.log");
    popup_notice(hwnd, utf8_to_wide(msg).c_str(), L"VRChat export finished",
                 r.warnings.empty() && r.missingTextures.empty() ? MB_ICONINFORMATION : MB_ICONWARNING);
}

// Only one skybox export at a time.
std::atomic<bool> g_skybox_export_running{false};
/// Set when the app closes during a skybox export (R24 M1): write_skybox stops
/// at its next file, or its next wait for a file another program holds.
std::atomic<bool> g_skybox_export_cancel{false};
/// The skybox export's worker (R24 M1): tracked, not detached, so the close
/// prompt and the shutdown wait cover it and a normal exit joins it.
std::thread g_skybox_export_thread;

bool skybox_export_running() { return g_skybox_export_running.load(); }

void cancel_skybox_export() { g_skybox_export_cancel = true; }

bool wait_skybox_export(int ms) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (g_skybox_export_running.load()) {
        if (std::chrono::steady_clock::now() >= until) {
            // Still writing: the process ends without CRT teardown (application.cpp);
            // a joinable std::thread must not reach a destructor then.
            if (g_skybox_export_thread.joinable()) g_skybox_export_thread.detach();
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    // The flag is the worker's last action: the join returns at once.
    if (g_skybox_export_thread.joinable()) g_skybox_export_thread.join();
    return true;
}

// "Export Skybox (Map)...": the dat stage (parse the env chunk, decode the sky
// textures) runs here on the UI thread, which owns g_app->data_gw2; the bake and
// PNG writing run on a thread. Same save dialog as the VRChat export.
void start_skybox_bake(HWND hwnd, std::shared_ptr<castlemist::exportgltf::sky::SkyInputs> inputs,
                       const std::string& parentUtf8, const std::string& nameUtf8,
                       castlemist::exportgltf::sky::SkyExportOptions opt);

void do_export_skybox_map(HWND hwnd) {
    namespace sky = castlemist::exportgltf::sky;
    if (!g_app->has_loaded_entry || g_app->current_entry().kind != PreviewKind::Map ||
        g_app->current_entry().decompressed.empty()) {
        popup_notice(hwnd, L"Select a map entry first.", L"castlemist", MB_ICONINFORMATION);
        return;
    }
    if (g_skybox_export_running.load()) {
        popup_notice(hwnd, L"A skybox export is already running; wait for it to finish.", L"castlemist",
                     MB_ICONINFORMATION);
        return;
    }
    auto tpl = castlemist::tpl::get_or_auto_load();
    if (!tpl) {
        popup_notice(hwnd, L"Load the struct template first (File > Load Struct JSON...).", L"castlemist",
                     MB_ICONINFORMATION);
        return;
    }
    uint32_t fileId = 0;
    {
        const std::vector<uint32_t> fids = get_by_file_id(g_app->data_gw2, g_app->current_mft_index + 1);
        if (!fids.empty()) fileId = fids.front();
    }

    const std::vector<uint8_t> map_bytes = g_app->current_entry().decompressed;   // this map's (do_export_gltf_model)
    wchar_t path[MAX_PATH] = L"";
    wcsncpy(path, utf8_to_wide(castlemist::format::map_folder_name(shell::map_names(), fileId)).c_str(), MAX_PATH - 1);
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrTitle = L"Export Skybox - the file name becomes the folder name";
    ofn.lpstrFilter = L"Skybox export folder\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_NOTESTFILECREATE;
    if (!GetSaveFileNameW(&ofn)) return;

    std::wstring full = path;
    const size_t slash = full.find_last_of(L"\\/");
    std::wstring parent = slash == std::wstring::npos ? L"." : full.substr(0, slash);
    std::wstring stem = slash == std::wstring::npos ? full : full.substr(slash + 1);
    const size_t dot = stem.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0) stem.resize(dot);
    if (stem.empty()) stem = L"sky";

    // The dat stage: g_app->data_gw2 is only safe on this thread.
    auto inputs = std::make_shared<sky::SkyInputs>();
    SetWindowTextW(g_app->hwnd_status_label, L"Reading the map's sky textures...");
    HCURSOR old_cursor = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    try {
        *inputs = sky::load_sky_inputs(g_app->data_gw2, map_bytes, *tpl, fileId);
    } catch (const std::exception& e) {
        SetCursor(old_cursor);
        SetWindowTextW(g_app->hwnd_status_label, L"Skybox export failed.");
        popup_notice(hwnd, utf8_to_wide(e.what()).c_str(), L"Skybox export failed", MB_ICONERROR);
        return;
    }
    SetCursor(old_cursor);

    // What the bakes show below the horizon, chosen on a preview.
    const std::string parentUtf8 = wide_to_utf8(parent), nameUtf8 = wide_to_utf8(stem);
    if (shell::popup_hosted()) {
        // The browser shell previews in a window of its own, with no modal loop: the
        // bake starts when it is answered.
        begin_sky_ground_preview(hwnd, *inputs,
                                 [hwnd, inputs, parentUtf8, nameUtf8](bool accepted, const sky::GroundOptions& ground) {
                                     if (!g_app) return;
                                     if (!accepted) {
                                         SetWindowTextW(g_app->hwnd_status_label, L"Skybox export cancelled.");
                                         return;
                                     }
                                     if (g_skybox_export_running) return;  // another one started meanwhile
                                     sky::SkyExportOptions o;
                                     o.ground = ground;
                                     start_skybox_bake(hwnd, inputs, parentUtf8, nameUtf8, o);
                                 });
        return;
    }
    sky::SkyExportOptions opt;
    if (!run_sky_ground_preview(hwnd, *inputs, opt.ground)) {
        SetWindowTextW(g_app->hwnd_status_label, L"Skybox export cancelled.");
        return;
    }
    start_skybox_bake(hwnd, inputs, parentUtf8, nameUtf8, opt);
}

// The skybox bake on its worker, once the ground fill is chosen (do_export_skybox_map).
void start_skybox_bake(HWND hwnd, std::shared_ptr<castlemist::exportgltf::sky::SkyInputs> inputs,
                       const std::string& parentUtf8, const std::string& nameUtf8,
                       castlemist::exportgltf::sky::SkyExportOptions opt) {
    namespace sky = castlemist::exportgltf::sky;
    SetWindowTextW(g_app->hwnd_status_label, L"Baking the skybox...");
    // The previous worker has finished (its flag is clear): join it before reuse.
    if (g_skybox_export_thread.joinable()) g_skybox_export_thread.join();
    g_skybox_export_cancel = false;
    opt.cancel = &g_skybox_export_cancel;
    g_skybox_export_running = true;
    const ExportJob job = begin_export_job(ExportOwner::Main, "Skybox export: " + nameUtf8, true, &g_skybox_export_cancel);
    job->next("Baking the sky");
    g_skybox_export_thread = std::thread([hwnd, inputs, parentUtf8, nameUtf8, opt, job]() {
        // Nothing may reach std::terminate from the worker.
        try {
            sky::SkyExportReport rep;
            try {
                rep = sky::write_skybox(*inputs, parentUtf8, nameUtf8, opt);
            } catch (const std::exception& e) {
                rep = {};
                rep.error = e.what();
            }
            job->finish();
            auto* result = new sky::SkyExportReport(std::move(rep));
            if (!PostMessageW(hwnd, WM_APP_SKYBOX_EXPORT_DONE, 0, reinterpret_cast<LPARAM>(result))) delete result;
        } catch (...) {
        }
        g_skybox_export_running = false;   // the last thing the worker does (wait_skybox_export)
    });
}

void on_skybox_export_done(HWND hwnd, LPARAM lparam) {
    std::unique_ptr<castlemist::exportgltf::sky::SkyExportReport> owned(
        reinterpret_cast<castlemist::exportgltf::sky::SkyExportReport*>(lparam));
    const auto& r = *owned;
    if (r.cancelled) {   // the app is closing (R24 M1): no dialog
        SetWindowTextW(g_app->hwnd_status_label, L"Skybox export cancelled.");
        return;
    }
    if (!r.ok) {
        SetWindowTextW(g_app->hwnd_status_label, L"Skybox export failed.");
        const std::string why = r.error == "no sky" ? std::string("This map has no sky to export.") : r.error;
        popup_notice(hwnd, utf8_to_wide(why).c_str(), L"Skybox export failed", MB_ICONERROR);
        return;
    }
    SetWindowTextW(g_app->hwnd_status_label, L"Skybox export finished.");
    std::string msg = "Wrote the folder:\n" + r.folder + "\n\nModes written: " + std::to_string(r.modesWritten) +
                      ", raw skyboxes found: " + std::to_string(r.rawSkyboxes) +
                      ", warnings: " + std::to_string(r.warnings.size());
    if (!r.warnings.empty()) msg += " (see sky.json)";
    msg += "\n\nUse baked/equirect.png with Skybox/Panoramic, or the six faces with Skybox/6 Sided "
           "(slots in sky.json).";
    popup_notice(hwnd, utf8_to_wide(msg).c_str(), L"Skybox export finished",
                 r.warnings.empty() ? MB_ICONINFORMATION : MB_ICONWARNING);
}

// "Save Texture As..." from the texture panel's right-click menu. The panel
// only tracks a row's dat ids, not its pixels, so this re-resolves fileId
// against the currently loaded model's own decoded textures -- the same ones
// the panel built its thumbnail from and a glTF export would embed.
void do_save_model_texture(HWND hwnd, uint32_t fileId) {
    // Held while the dialog is open: an entry still loading can take the model's place.
    const std::shared_ptr<const ModelPreview> model = g_app->current_entry().model;
    if (!model) return;
    const ModelTextureCPU* tex = nullptr;
    for (const ModelTextureCPU& t : model->textures) {
        if (t.fileId == fileId) { tex = &t; break; }
    }
    if (!tex) {
        popup_notice(hwnd, L"That texture has no decoded pixels to save.", L"castlemist", MB_ICONWARNING);
        return;
    }

    wchar_t path[MAX_PATH] = L"";
    wcscpy_s(path, (std::to_wstring(fileId) + L".png").c_str());
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"PNG Image (*.png)\0*.png\0All Files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"png";
    ofn.Flags = OFN_OVERWRITEPROMPT;
    if (!ask_save_path(ofn)) return;

    castlemist::exportgltf::TextureSaveResult result =
        castlemist::exportgltf::save_texture_png(*tex, castlemist::core::to_ansi(path));
    if (!result.ok) {
        MessageBoxA(hwnd, result.error.c_str(), "Save texture failed", MB_ICONERROR);
        return;
    }
    set_saved_status(path);
}

// The selected combo item's text ("" for item 0 = "(all)"). index_ui.cpp's fill()
// appends " — Friendly Name" (kFilterLabelSep) to items it has a type_names.h
// label for -- strip that back off so the raw fourcc/type value goes into the SQL
// filter, not the display label.
std::string combo_sel(HWND combo) {
    int i = static_cast<int>(SendMessageW(combo, CB_GETCURSEL, 0, 0));
    if (i <= 0) return {};
    wchar_t w[64] = L"";
    SendMessageW(combo, CB_GETLBTEXT, i, reinterpret_cast<LPARAM>(w));
    std::wstring ws(w);
    size_t sep = ws.find(kFilterLabelSep);
    if (sep != std::wstring::npos) ws.resize(sep);
    std::string s;
    for (wchar_t c : ws) s.push_back(static_cast<char>(c));  // fourccs/types are ASCII
    return s;
}

// Reads the id box + Type/Container combos and refilters the list. In INDEX
// mode the filter is a fast SQL query (covers type/container); in PARSE mode
// only the id box applies (type/container need an index). No row is selected after it:
// a search opens nothing until a row is clicked (app_state.h).
void apply_filters() {
    if (!g_app->dat_loaded && !g_app->index_loaded) return;

    wchar_t buf[256] = L"";
    GetWindowTextW(g_app->hwnd_search_edit, buf, 256);

    // Text that isn't a number searches by game name (see content_names.cpp).
    const bool by_name = is_name_query(buf);
    std::vector<uint32_t> name_ids;
    size_t names_cached = 0;
    if (by_name) {
        name_ids = base_ids_matching_name(name_query_key(buf), &names_cached);
        const std::vector<uint32_t> guesses = base_ids_matching_guess(name_query_key(buf));
        name_ids.insert(name_ids.end(), guesses.begin(), guesses.end());
    }
    auto show_name_results = [&](std::vector<uint32_t> ids) {
        wchar_t st[256];
        swprintf(st, 256, L"Name search -> %zu entries%ls", ids.size(),
                 names_cached == 0 ? L"  (no names yet: the content map is not built)" : L"");
        if (ids.empty()) ids.push_back(UINT32_MAX);  // no such base id: an empty list, not "show all"
        castlemist::mft::set_filter(g_app->hwnd_list, std::move(ids));
        SetWindowTextW(g_app->hwnd_status_label, st);
    };

    bool id_active = !by_name && buf[0] != L'\0';
    uint32_t id_val = id_active ? static_cast<uint32_t>(wcstoul(buf, nullptr, 10)) : 0;
    bool by_file_id = SendMessageW(g_app->hwnd_search_fileid_check, BM_GETCHECK, 0, 0) == BST_CHECKED;

    if (g_app->index_loaded) {
        std::string type = combo_sel(g_app->hwnd_filter_type);
        std::string cont = combo_sel(g_app->hwnd_filter_container);

        // Content combo: index 0 is the no-op, so an out-of-range or unset
        // selection degrades to "no content filter" rather than a wrong one.
        castlemist::db::ContentFilter content;
        LRESULT sel = SendMessageW(g_app->hwnd_filter_content, CB_GETCURSEL, 0, 0);
        if (sel > 0 && sel < static_cast<LRESULT>(std::size(kContentFilters))) {
            const ContentFilterChoice& c = kContentFilters[sel];
            // magics is comma-separated so the table can stay a constexpr literal.
            for (const char* b = c.magics; *b;) {
                const char* e = b;
                while (*e && *e != ',') ++e;
                content.magics.emplace_back(b, e);
                b = *e ? e + 1 : e;
            }
            content.require_chunk = c.require_chunk;
            content.exclude_chunk = c.exclude_chunk;
        }

        if (by_name) {
            // Narrowed further by whichever type / container / content filters are set.
            if (!(type.empty() && cont.empty() && content.empty())) {
                std::vector<uint32_t> allowed =
                    castlemist::db::query_base_ids(type, cont, content, 0, false, false, 1000000);
                std::sort(allowed.begin(), allowed.end());
                std::erase_if(name_ids, [&](uint32_t b) { return !std::binary_search(allowed.begin(), allowed.end(), b); });
            }
            // ... and by the Era / Seen filters (asset_ages_ui.cpp).
            if (age_filter_active()) name_ids = narrow_by_age_filter(name_ids, false);
            show_name_results(std::move(name_ids));
            return;
        }
        const bool by_age = age_filter_active();
        const bool by_query = id_active || !type.empty() || !cont.empty() || !content.empty();
        if (!by_query && !by_age) {
            castlemist::mft::set_filter(g_app->hwnd_list, {});  // no filter -> show every asset
            SetWindowTextW(g_app->hwnd_status_label, L"Index: showing all entries");
            return;
        }
        // Only Era / Seen set: every row is a candidate (the query, with nothing to match,
        // would stop at its row cap). Otherwise the query's rows are narrowed by age before
        // the cap, so a match past the query's first 300,000 rows is not dropped.
        std::vector<uint32_t> ids;
        if (by_query)
            ids = query_with_age_filter(
                [&](int limit) {
                    return castlemist::db::query_base_ids(type, cont, content, id_val, by_file_id, id_active, limit);
                },
                300000);
        else
            ids = narrow_by_age_filter({}, /*all_rows=*/true);
        const size_t shown = ids.size();
        // An empty result is an empty list, not "show all" (set_filter's empty vector) --
        // for every active filter, not only Era / Seen: a numeric id that matches nothing
        // used to show all ~824k rows under an "0 entries" status.
        if (ids.empty()) ids.push_back(UINT32_MAX);
        castlemist::mft::set_filter(g_app->hwnd_list, std::move(ids));
        wchar_t st[128];
        swprintf(st, 128, L"Index filter -> %zu entries", shown);
        SetWindowTextW(g_app->hwnd_status_label, st);
        return;
    }

    // Parse mode: id or name search only (no type/container without an index).
    if (by_name) {
        show_name_results(std::move(name_ids));
        return;
    }
    if (!id_active) { castlemist::mft::set_filter(g_app->hwnd_list, {}); return; }
    std::vector<uint32_t> base_ids;
    if (by_file_id) {
        for (uint32_t file_id : search_by_file_id(g_app->data_gw2, id_val)) {
            uint32_t base_id = get_by_base_id(g_app->data_gw2, file_id);
            if (base_id != 0) base_ids.push_back(base_id);
        }
    } else {
        base_ids = search_by_base_id(g_app->data_gw2, id_val);
    }
    if (base_ids.empty()) base_ids.push_back(UINT32_MAX);  // not found: an empty list, not "show all"
    castlemist::mft::set_filter(g_app->hwnd_list, base_ids);
}

void do_search() { apply_filters(); }

void do_clear_search() {
    SetWindowTextW(g_app->hwnd_search_edit, L"");
    if (g_app->hwnd_filter_type) SendMessageW(g_app->hwnd_filter_type, CB_SETCURSEL, 0, 0);
    if (g_app->hwnd_filter_container) SendMessageW(g_app->hwnd_filter_container, CB_SETCURSEL, 0, 0);
    if (g_app->hwnd_filter_content) SendMessageW(g_app->hwnd_filter_content, CB_SETCURSEL, 0, 0);
    clear_age_filters();
    if (g_app->index_loaded) apply_filters();
    else castlemist::mft::set_filter(g_app->hwnd_list, {});
}


} // namespace castlemist::ui
