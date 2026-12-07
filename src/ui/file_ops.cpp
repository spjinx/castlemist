/// @file
/// @brief File commands: open, export, load template/keys, search and filters.

#include "detail/app_state.h"
#include "detail/content_links.h"

#include "castlemist/core/text.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cwchar>
#include <commdlg.h>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <thread>

#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_builder.h"
#include "castlemist/db/index_db.h"
#include "castlemist/exportgltf/gltf_export.h"
#include "castlemist/exportgltf/sky_export.h"
#include "castlemist/exportgltf/world_dat_source.h"
#include "castlemist/exportgltf/world_folder.h"
#include "castlemist/extract/name_guess.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/format/strs_keys.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/ripper/vrchat.h"
#include "castlemist/world/dat_read.h"
#include "castlemist/world/load_world.h"

namespace castlemist::ui {

void on_archive_installed() {
    // Every index lookup from now on must come from a complete index of exactly this
    // revision (N10): bind it, so an index of another archive or an unverified one
    // stops answering instead of routing lookups to the wrong entries.
    castlemist::db::bind_archive(castlemist::db::archive_identity_of(g_app->data_gw2).to_string());
    // The content map is keyed the same way: one built from another archive stops
    // answering (now, or on its next use once the fetch still reading it ends).
    retire_stale_content_map();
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
    }
    request_data_status_refresh();
}

bool load_dat_path(HWND hwnd, const wchar_t* path) {
    HCURSOR old_cursor = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    bool ok = false;
    try {
        Gw2Dat fresh;
        load_dat_file(fresh, castlemist::core::to_ansi(path));

        // Invalidate any extraction still in flight from the previous archive.
        g_app->preview_request.invalidate();
        show_loading(false, 0);

        stop_video();
        g_app->data_gw2 = std::move(fresh);
        g_app->current_entry = ExtractedEntry{};
        g_app->has_loaded_entry = false;
        g_app->dat_loaded = true;
        on_archive_installed();

        castlemist::mft::set_source(g_app->hwnd_list, g_app->data_gw2);
        castlemist::mft::set_name_provider(g_app->hwnd_list, name_for_files);
        castlemist::mft::set_guess_provider(g_app->hwnd_list, guess_for_row, guess_shown_peek);
        castlemist::hex::set_data(g_app->hwnd_hex_before, nullptr, 0);
        castlemist::hex::set_data(g_app->hwnd_hex_after, nullptr, 0);
        castlemist::structtree::clear(g_app->hwnd_struct_tree);
        g_app->struct_tree_dirty = false; // fresh archive, nothing selected yet to lazily repopulate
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
        // on_archive_installed() may have put "Index not used: ..." in the status label;
        // nothing below overwrites it.
        ok = true;
    } catch (const std::exception& e) {
        MessageBoxA(hwnd, e.what(), "Failed to load .dat", MB_ICONERROR);
    }
    SetCursor(old_cursor);
    return ok;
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
        L"Images\0*.png;*.jpg;*.jpeg;*.bmp;*.webp\0"
        L"Video (Bink)\0*.bik;*.bk2\0"
        L"All Files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.nFilterIndex = 4;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&ofn)) return;

    std::ifstream in(path, std::ios::binary);
    if (!in) {
        MessageBoxW(hwnd, L"Could not open that file.", L"castlemist", MB_ICONWARNING | MB_OK);
        return;
    }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.empty()) {
        MessageBoxW(hwnd, L"That file is empty.", L"castlemist", MB_ICONWARNING | MB_OK);
        return;
    }

    std::string source;
    {
        int len = WideCharToMultiByte(CP_UTF8, 0, path, -1, nullptr, 0, nullptr, nullptr);
        if (len > 0) { source.resize(static_cast<size_t>(len) - 1);
                       WideCharToMultiByte(CP_UTF8, 0, path, -1, source.data(), len, nullptr, nullptr); }
    }

    ExtractedEntry entry;
    try {
        entry = extract_loose_file(std::move(bytes), source);
    } catch (const std::exception&) {
        MessageBoxW(hwnd, L"Could not read that file.", L"castlemist", MB_ICONWARNING | MB_OK);
        return;
    }

    // There is no MFT index for a loose file. UINT32_MAX makes the two id lookups
    // inside apply_extracted_entry resolve to baseId 0, which never matches.
    PreviewKind kind = entry.kind;
    size_t shown = entry.decompressed.size();
    apply_extracted_entry(UINT32_MAX, std::move(entry));

    const wchar_t* name = wcsrchr(path, L'\\');
    name = name ? name + 1 : path;
    wchar_t st[MAX_PATH + 96];
    if (kind == PreviewKind::None)
        swprintf(st, MAX_PATH + 96, L"%ls - unrecognised format, showing %zu bytes as hex", name, shown);
    else
        swprintf(st, MAX_PATH + 96, L"%ls - %zu bytes", name, shown);
    SetWindowTextW(g_app->hwnd_status_label, st);
}

// ---- index building -------------------------------------------------------
//
// A cold index is ~800k entries, every one decompressed far enough to learn its
// real type, so this runs for minutes and cannot go anywhere near the UI thread.
// The worker owns the build; it reports by posting messages, and stops when the
// cancel flag flips. The thread is detached and the flag lives in a namespace
// scope so the app can ask it to stop and then exit without joining.
std::atomic<bool> g_index_cancel{false};
std::atomic<bool> g_index_running{false};
std::wstring g_index_out_path;
std::string g_index_error;
std::string g_index_db_utf8, g_index_dat_path;  // for a deferred publication
std::string g_index_generation;  // the generation the build made: a deferred publication presents only it (R20 #2)
bool g_index_publish_retried = false;

void do_build_index(HWND hwnd) {
    if (g_index_running.load()) {
        // Second invocation while a build is live means "stop", which is the only
        // sensible reading -- there is nothing else the menu item could do now.
        g_index_cancel.store(true);
        SetWindowTextW(g_app->hwnd_status_label, L"Index build: cancelling...");
        return;
    }

    // Source archive: reuse the open one so the common case is two clicks, but
    // still allow indexing a .dat that is not currently loaded.
    std::wstring dat_w;
    if (g_app->dat_loaded && !g_app->data_gw2.file_info.file_path.empty()) {
        const std::string& p = g_app->data_gw2.file_info.file_path;
        dat_w.assign(p.begin(), p.end());
    } else {
        wchar_t path[MAX_PATH] = L"";
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = hwnd;
        ofn.lpstrFilter = L"Guild Wars 2 Archive (*.dat)\0*.dat\0All Files\0*.*\0";
        ofn.lpstrFile = path;
        ofn.nMaxFile = MAX_PATH;
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
        if (!GetOpenFileNameW(&ofn)) return;
        dat_w = path;
    }

    // Default to the index this window has (or just refused) so a rebuild lands on it.
    wchar_t out[MAX_PATH] = L"gw2_index.db";
    {
        std::wstring def = castlemist::db::is_open() ? castlemist::db::path() : g_app->rejected_index_path;
        if (!def.empty() && def.size() < MAX_PATH) wcsncpy_s(out, def.c_str(), _TRUNCATE);
    }
    OPENFILENAMEW sfn{};
    sfn.lStructSize = sizeof(sfn);
    sfn.hwndOwner = hwnd;
    sfn.lpstrFilter = L"Index database (*.db)\0*.db\0All Files\0*.*\0";
    sfn.lpstrFile = out;
    sfn.nMaxFile = MAX_PATH;
    sfn.lpstrTitle = L"Save index database as";
    sfn.Flags = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT;
    if (!GetSaveFileNameW(&sfn)) return;

    auto narrow = [](const std::wstring& w) {
        std::string s;
        int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
        if (len > 0) { s.resize(static_cast<size_t>(len) - 1);
                       WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), len, nullptr, nullptr); }
        return s;
    };

    castlemist::db::BuildOptions opt;
    opt.dat_path = narrow(dat_w);
    opt.db_path = narrow(out);
    // Reuse the struct template if one is loaded. Without it the index still
    // builds, it just cannot name each chunk's struct variant -- worth saying so
    // rather than silently producing a thinner index than the CLI would.
    opt.template_path = castlemist::tpl::source_path();
    // The clue tables the name guesses read (shared textures, map props); they need the
    // template too.
    opt.clues = castlemist::extract::read_index_clues;
    opt.clue_revision = castlemist::extract::kIndexClueRevision;

    g_index_out_path = out;
    g_index_db_utf8 = opt.db_path;
    g_index_dat_path = opt.dat_path;
    g_index_publish_retried = false;
    g_index_error.clear();
    g_index_generation.clear();
    g_index_cancel.store(false);
    g_index_running.store(true);

    if (opt.template_path.empty())
        SetWindowTextW(g_app->hwnd_status_label,
                       L"Index build started (no struct template - chunk variants will be blank, and no name-guess "
                       L"clues)...");
    else
        SetWindowTextW(g_app->hwnd_status_label, L"Index build started...");

    std::thread([hwnd, opt]() {
        auto on_progress = [hwnd](const castlemist::db::BuildProgress& p) {
            PostMessageW(hwnd, WM_APP_INDEX_PROGRESS,
                         static_cast<WPARAM>(p.processed + p.skipped), static_cast<LPARAM>(p.total));
        };
        const castlemist::db::BuildResult r = castlemist::db::build_index(opt, on_progress, &g_index_cancel);
        g_index_error = r.message;
        g_index_generation = r.generation_id;
        g_index_running.store(false);
        PostMessageW(hwnd, WM_APP_INDEX_DONE, static_cast<WPARAM>(r.outcome), 0);
    }).detach();
}

void on_index_build_done(HWND hwnd, int outcome_raw) {
    using castlemist::db::BuildOutcome;
    const auto outcome = static_cast<BuildOutcome>(outcome_raw);
    auto wide = [](const std::string& s) { return utf8_to_wide(s); };
    // The complete index is built, but this window is one of the readers holding the
    // file it replaces (Windows will not replace an open file). Let go of it and
    // publish once; the index comes back from the new file.
    bool reopen = false;
    if (outcome == BuildOutcome::PendingPromotion && !g_index_publish_retried && castlemist::db::is_open() &&
        _wcsicmp(castlemist::db::path().c_str(), g_index_out_path.c_str()) == 0) {
        g_index_publish_retried = true;
        castlemist::db::close();
        g_app->index_loaded = false;
        g_index_running.store(true);
        SetWindowTextW(g_app->hwnd_status_label, L"Index built; publishing it...");
        g_index_cancel.store(false);
        std::thread([hwnd, db = g_index_db_utf8, dat = g_index_dat_path, gen = g_index_generation]() {
            // Only the generation this build made; another builder's must not be presented
            // under this build's name. Cancellable up to the rename.
            const castlemist::db::BuildResult r = castlemist::db::publish_index(db, dat, gen, nullptr, &g_index_cancel);
            g_index_error = r.message;
            g_index_running.store(false);
            PostMessageW(hwnd, WM_APP_INDEX_DONE, static_cast<WPARAM>(r.outcome), 0);
        }).detach();
        return;
    }
    reopen = g_index_publish_retried;
    switch (outcome) {
    case BuildOutcome::Completed: break;
    case BuildOutcome::Cancelled:
        SetWindowTextW(g_app->hwnd_status_label,
                       L"Index build cancelled - the published index is untouched; build again to resume.");
        if (reopen) load_index_path(hwnd, g_index_out_path.c_str());
        request_data_status_refresh();
        return;
    case BuildOutcome::ReplacedUnverified: {
        // The new index is in place but could not be read back: do not claim the old one is
        // untouched, and do not call the new one good. Opening it re-checks it.
        SetWindowTextW(g_app->hwnd_status_label, L"Index replaced but not verified - build again to re-check it.");
        std::wstring msg = L"The new index replaced the old one, but it could not be read back to verify it.";
        if (!g_index_error.empty()) msg += L"\n\n" + wide(g_index_error);
        msg += L"\n\nRun File > Build Index DB again on the same file: it re-checks the index and reads nothing "
               L"it does not need to.";
        MessageBoxW(hwnd, msg.c_str(), L"castlemist", MB_ICONWARNING | MB_OK);
        if (reopen) load_index_path(hwnd, g_index_out_path.c_str());
        request_data_status_refresh();
        return;
    }
    case BuildOutcome::PendingPromotion: {
        SetWindowTextW(g_app->hwnd_status_label, L"Index built but not published: the file is in use.");
        std::wstring msg = wide(g_index_error);
        MessageBoxW(hwnd, msg.c_str(), L"castlemist", MB_ICONWARNING | MB_OK);
        if (reopen) load_index_path(hwnd, g_index_out_path.c_str());  // the old one is still there
        request_data_status_refresh();
        return;
    }
    case BuildOutcome::Failed: {
        std::wstring msg = L"Index build failed. The published index is untouched.";
        if (!g_index_error.empty()) msg += L"\n\n" + wide(g_index_error);
        SetWindowTextW(g_app->hwnd_status_label, L"Index build failed.");
        MessageBoxW(hwnd, msg.c_str(), L"castlemist", MB_ICONERROR | MB_OK);
        if (reopen) load_index_path(hwnd, g_index_out_path.c_str());
        request_data_status_refresh();
        return;
    }
    }
    SetWindowTextW(g_app->hwnd_status_label, L"Index build finished.");
    request_data_status_refresh();
    if (reopen || MessageBoxW(hwnd, L"Index built. Open it now?", L"castlemist", MB_ICONQUESTION | MB_YESNO) == IDYES)
        load_index_path(hwnd, g_index_out_path.c_str());
    // Then the game names for the Name column and name search (content map first, if it isn't built yet).
    download_all_names(hwnd, true);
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
    if (!castlemist::tpl::load_from_file(castlemist::core::to_ansi(path), error)) {
        MessageBoxA(hwnd, error.c_str(), "Failed to load struct JSON", MB_ICONERROR);
        return;
    }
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

    // If a .modl entry is currently selected but wasn't parsed (no template was
    // loaded when it was extracted), re-extract it now that we have the template.
    if (g_app->dat_loaded && g_app->has_loaded_entry && g_app->current_entry.kind == PreviewKind::Model &&
        !g_app->current_entry.model) {
        on_entry_selected(g_app->current_mft_index);
    }
}

namespace {
std::wstring g_string_keys_path;  // the textkeys.csv in use
} // namespace

std::wstring loaded_string_keys_path() { return g_string_keys_path; }

// Loads a string-key CSV (textId,key8_hex); also pulls a sibling strs_textbase.csv
// (fileId,baseTextId). With both, packed strs records decrypt in the preview.
void load_keys_from(const std::wstring& csv_path) {
    castlemist::skeys::load_keys(csv_path);
    g_string_keys_path = csv_path;
    request_data_status_refresh();
    std::wstring dir = csv_path;
    size_t slash = dir.find_last_of(L"\\/");
    dir = (slash == std::wstring::npos) ? L"" : dir.substr(0, slash + 1);
    castlemist::skeys::load_textbase(dir + L"strs_textbase.csv");
    if (g_app && g_app->hwnd_status_label) {
        wchar_t msg[192];
        swprintf(msg, 192, L"String keys loaded: %zu  (textbase: %s)",
                 castlemist::skeys::key_count(), castlemist::skeys::textbase_ready() ? L"ok" : L"MISSING strs_textbase.csv");
        SetWindowTextW(g_app->hwnd_status_label, msg);
    }
    if (g_app && g_app->dat_loaded && g_app->has_loaded_entry &&
        g_app->current_entry.kind == PreviewKind::Strs) {
        on_entry_selected(g_app->current_mft_index);
    }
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
            castlemist::skeys::load_keys(base + L"textkeys.csv");
            castlemist::skeys::load_textbase(base + L"strs_textbase.csv");
            g_string_keys_path = base + L"textkeys.csv";
            return;
        }
    }
}

void do_export(HWND hwnd, bool export_compressed) {
    const std::vector<uint8_t>& data =
        export_compressed ? g_app->current_entry.compressed : g_app->current_entry.decompressed;

    if (!g_app->has_loaded_entry || data.empty()) {
        MessageBoxW(hwnd, L"Select an entry first.", L"castlemist", MB_ICONINFORMATION);
        return;
    }

    wchar_t path[MAX_PATH] = L"";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"Binary file\0*.bin\0All Files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"bin";
    ofn.Flags = OFN_OVERWRITEPROMPT;

    if (!GetSaveFileNameW(&ofn)) {
        return;
    }

    std::ofstream out(castlemist::core::to_ansi(path), std::ios::binary);
    if (!out) {
        MessageBoxW(hwnd, L"Failed to open the file for writing.", L"castlemist", MB_ICONERROR);
        return;
    }
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}

// Set by the background export thread just before it posts WM_APP_GLTF_EXPORT_DONE;
// read back on the UI thread by on_gltf_export_done(). Never touched concurrently.
castlemist::exportgltf::GltfExportResult g_gltf_export_result;

bool prompt_gltf_save_path(HWND hwnd, std::wstring& outPath) {
    wchar_t path[MAX_PATH] = L"";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"glTF Binary (*.glb)\0*.glb\0All Files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"glb";
    ofn.Flags = OFN_OVERWRITEPROMPT;
    if (!GetSaveFileNameW(&ofn)) return false;
    outPath = path;
    return true;
}

void do_export_gltf_model(HWND hwnd) {
    if (!g_app->has_loaded_entry || g_app->current_entry.kind != PreviewKind::Model ||
        !g_app->current_entry.model) {
        MessageBoxW(hwnd, L"Select a model entry first.", L"castlemist", MB_ICONINFORMATION);
        return;
    }
    std::wstring path;
    if (!prompt_gltf_save_path(hwnd, path)) return;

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
    // background writer thread below.
    auto model = std::make_shared<ModelPreview>(*g_app->current_entry.model);

    std::string glbPath = wide_to_utf8(path);
    SetWindowTextW(g_app->hwnd_status_label, L"Exporting glTF...");

    std::thread([hwnd, model, glbPath]() {
        g_gltf_export_result = castlemist::exportgltf::export_model_gltf(*model, glbPath);
        PostMessageW(hwnd, WM_APP_GLTF_EXPORT_DONE, 0, 0);
    }).detach();
}

// For materials whose own UVs are a trim sheet (tiled far outside [0,1],
// reused across many unrelated parts of the mesh): do_export_gltf_model()'s
// plain textures are correct in castlemist's own preview (which samples them
// with the mesh's real, tiling UVs) but don't hand a downstream tool expecting
// one self-contained, non-tiling texture per material (Blender's principled
// shader, then a Unity/VRChat material like Poiyomi or a Filamented setup)
// anything it can use directly. This generates a brand-new, non-overlapping UV
// layout per material with xatlas and bakes the real GW2-shaded appearance
// into it instead -- see bake_model_atlas()'s own doc comment for exactly how.
void do_export_gltf_model_atlas(HWND hwnd) {
    if (!g_app->has_loaded_entry || g_app->current_entry.kind != PreviewKind::Model ||
        !g_app->current_entry.model) {
        MessageBoxW(hwnd, L"Select a model entry first.", L"castlemist", MB_ICONINFORMATION);
        return;
    }

    // Baking is a one-way trip -- see bake_model_atlas's own doc comment --
    // so ask which materials should get it before doing anything else. A
    // material the user leaves unchecked exports exactly like "Export glTF
    // (Model)" (plain, original textures/UVs, still editable).
    BakeSelectResult sel = show_bake_select_dialog(hwnd, *g_app->current_entry.model);
    if (!sel.proceed) return; // cancelled -- abort the export entirely

    std::wstring path;
    if (!prompt_gltf_save_path(hwnd, path)) return;

    // Issues bgfx calls, so it must happen here on the UI thread, and it
    // targets a *copy* of the model so the live preview's own data (and its
    // original UVs, still needed for castlemist's own display) are never
    // touched.
    auto model = std::make_shared<ModelPreview>(*g_app->current_entry.model);
    if (castlemist::gw2bgfxview::available() && g_app->hwnd_model_bgfx) {
        HCURSOR old_cursor = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
        SetWindowTextW(g_app->hwnd_status_label, L"Generating UV atlas and baking materials...");
        std::string bakeError;
        if (castlemist::gw2bgfxview::initialize(g_app->hwnd_model_bgfx) &&
            castlemist::gw2bgfxview::set_model(g_app->data_gw2, g_app->current_mft_index, bakeError)) {
            castlemist::gw2bgfxview::bake_model_atlas(*model, 2048, &sel.selected);
        }
        SetCursor(old_cursor);
    }

    std::string glbPath = wide_to_utf8(path);
    SetWindowTextW(g_app->hwnd_status_label, L"Exporting glTF...");

    std::thread([hwnd, model, glbPath]() {
        g_gltf_export_result = castlemist::exportgltf::export_model_gltf(*model, glbPath);
        PostMessageW(hwnd, WM_APP_GLTF_EXPORT_DONE, 0, 0);
    }).detach();
}

namespace {

/// What the Export World (Map) thread hands back as WM_APP_GLTF_EXPORT_DONE's
/// lparam (0 there is a model glTF export, see g_gltf_export_result). Owned by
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
};

/// Only one world export at a time (it reads the whole map, then runs Blender).
std::atomic<bool> g_world_export_running{false};
/// Set when the app closes during an export (review I5): export_world_folder
/// stops at its next model / cell / stage, and Blender is terminated.
std::atomic<bool> g_world_export_cancel{false};

} // namespace

bool world_export_running() { return g_world_export_running.load(); }

void cancel_world_export() { g_world_export_cancel = true; }

bool wait_world_export(int ms) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (g_world_export_running.load()) {
        if (std::chrono::steady_clock::now() >= until) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return true;
}

// "Export World (Map)...": the cell folder, manifest.json and per-cell glTF of
// the selected map (exportgltf::export_world_folder), then every .glb to .fbx in
// one Blender session (ripper::convert_world_to_fbx) -- the CLI's
// `world-export --out-dir` steps. The thread opens its own Gw2Dat
// (g_app->data_gw2 belongs to the UI thread), as the Map Window's loader does.
void do_export_world_map(HWND hwnd) {
    namespace eg = castlemist::exportgltf;
    if (!g_app->has_loaded_entry || g_app->current_entry.kind != PreviewKind::Map ||
        g_app->current_entry.decompressed.empty()) {
        MessageBoxW(hwnd, L"Select a map entry first.", L"castlemist", MB_ICONINFORMATION);
        return;
    }
    if (g_world_export_running.load()) {
        MessageBoxW(hwnd, L"A world export is already running; wait for it to finish.", L"castlemist",
                    MB_ICONINFORMATION);
        return;
    }
    auto tpl = castlemist::tpl::get_or_auto_load();
    if (!tpl) {
        MessageBoxW(hwnd, L"Load the struct template first (File > Load Struct JSON...).", L"castlemist",
                    MB_ICONINFORMATION);
        return;
    }
    uint32_t fileId = 0;
    {
        const std::vector<uint32_t> fids = get_by_file_id(g_app->data_gw2, g_app->current_mft_index + 1);
        if (!fids.empty()) fileId = fids.front();
    }
    const std::string datPath = g_app->data_gw2.file_info.file_path;
    if (fileId == 0 || datPath.empty()) {
        MessageBoxW(hwnd, L"This map entry has no file id in an open .dat, so it cannot be exported.",
                    L"castlemist", MB_ICONINFORMATION);
        return;
    }

    wchar_t path[MAX_PATH] = L"";
    swprintf(path, MAX_PATH, L"map_%u", fileId);
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrTitle = L"Export World - the file name becomes the folder name";
    ofn.lpstrFilter = L"World export folder\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_NOTESTFILECREATE;
    if (!GetSaveFileNameW(&ofn)) return;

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
            MessageBoxW(hwnd, m.c_str(), L"Export World", MB_ICONWARNING);
            return;
        }
    }

    const std::string dirUtf8 = wide_to_utf8(dirW);
    wchar_t st[200];
    swprintf(st, 200,
             L"Exporting world (map %u): cells, models, terrain, sky, then FBX in Blender... a large map takes minutes.",
             fileId);
    SetWindowTextW(g_app->hwnd_status_label, st);

    g_world_export_cancel = false;
    opts.cancel = &g_world_export_cancel;
    g_world_export_running = true;
    set_export_enabled(g_app->has_loaded_entry);   // greys the menu item while it runs
    std::thread([hwnd, tpl, datPath, fileId, dirUtf8, opts]() {
        // Nothing may reach std::terminate from a detached worker.
        WorldExportMsg* result = nullptr;
        try {
            auto r = std::make_unique<WorldExportMsg>();
            r->fileId = fileId;
            r->dir = dirUtf8;
            const auto t0 = std::chrono::steady_clock::now();
            auto secs = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
            std::string logText;
            auto progress = [&](const std::string& m) {
                char buf[32];
                std::snprintf(buf, sizeof buf, "[%7.1fs] ", secs());
                logText += buf + m + "\n";
            };
            try {
                auto dat = std::make_unique<Gw2Dat>();
                progress("loading dat");
                load_dat_file(*dat, datPath);
                progress("loading world " + std::to_string(fileId));
                const castlemist::world::WorldScene scene = castlemist::world::load_world(*dat, fileId, *tpl);
                progress("world: " + std::to_string(scene.models.size()) + " models, " +
                         std::to_string(scene.props.size()) + " props");
                std::optional<eg::sky::SkyInputs> skyIn;
                if (opts.sky) {
                    try {
                        auto bytes = castlemist::world::read_file_bytes(*dat, fileId);
                        if (bytes) skyIn = eg::sky::load_sky_inputs(*dat, *bytes, *tpl, fileId);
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
                if (r->rep.ok) {
                    nlohmann::json j = eg::report_json(r->rep);
                    // Blender missing or failing leaves the folder valid, as in the CLI.
                    progress("blender --to-fbx");
                    const auto tf = std::chrono::steady_clock::now();
                    r->fbxOk = castlemist::ripper::convert_world_to_fbx(dirUtf8, r->fbxLog, std::string(), &r->fbxSet,
                                                                         &g_world_export_cancel);
                    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - tf).count();
                    j["fbx"] = {{"ok", r->fbxOk}, {"log", r->fbxLog}, {"fbxSet", r->fbxSet}, {"seconds", s}};
                    if (!r->fbxOk)
                        j["fbx"]["note"] = castlemist::ripper::kWorldFbxAdvice;
                    progress(r->fbxOk ? "fbx finished: " + std::to_string(r->fbxSet) + " files"
                                      : "fbx FAILED: " + r->fbxLog);
                    // After the manifest on purpose: the manifest is the last file the export writes.
                    std::ofstream lf(std::filesystem::path(std::u8string(dirUtf8.begin(), dirUtf8.end())) / "export.log",
                                     std::ios::binary);
                    if (lf) lf << logText << j.dump(2) << "\n";
                }
            } catch (const std::exception& e) {
                r->error = e.what();
            } catch (...) {
                r->error = "unknown error";
            }
            r->seconds = secs();
            result = r.release();
        } catch (...) {
            result = nullptr;
        }
        g_world_export_running = false;
        if (result && !PostMessageW(hwnd, WM_APP_GLTF_EXPORT_DONE, 0, reinterpret_cast<LPARAM>(result)))
            delete result;
    }).detach();
}

void on_world_export_done(HWND hwnd, LPARAM lparam) {
    std::unique_ptr<WorldExportMsg> owned(reinterpret_cast<WorldExportMsg*>(lparam));
    const WorldExportMsg& r = *owned;
    set_export_enabled(g_app->has_loaded_entry);   // the menu item is usable again
    if (!r.error.empty() || !r.rep.ok) {
        SetWindowTextW(g_app->hwnd_status_label, L"World export failed.");
        const std::string why = !r.error.empty() ? r.error : r.rep.error;
        const std::string msg = "Map " + std::to_string(r.fileId) + ", folder:\n" + r.dir + "\n\n" + why;
        MessageBoxW(hwnd, utf8_to_wide(msg).c_str(), L"World export failed", MB_ICONERROR);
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
    const bool clean = e.modelsFailed == e.modelsEmpty && r.fbxOk;
    MessageBoxW(hwnd, utf8_to_wide(msg).c_str(), L"World export finished", clean ? MB_ICONINFORMATION : MB_ICONWARNING);
}

void on_gltf_export_done(HWND hwnd) {
    if (!g_gltf_export_result.ok) {
        SetWindowTextW(g_app->hwnd_status_label, L"glTF export failed.");
        MessageBoxW(hwnd, utf8_to_wide(g_gltf_export_result.error).c_str(), L"glTF export failed", MB_ICONERROR);
        return;
    }
    SetWindowTextW(g_app->hwnd_status_label, L"glTF export finished.");
    std::string msg = "Wrote:\n" + g_gltf_export_result.glbPath +
                      "\n\nGeometry, materials, embedded textures, the skeleton/skin and animation are all in "
                      "this one file. Import it into Blender directly; for Unity/VRChat, use Blender's own "
                      "FBX exporter from there.";
    if (!g_gltf_export_result.particlesJsonPath.empty()) {
        msg += "\n\nThis model also carries baked particle effects, described in:\n" +
               g_gltf_export_result.particlesJsonPath;
    }
    MessageBoxW(hwnd, utf8_to_wide(msg).c_str(), L"glTF export finished", MB_ICONINFORMATION);
}

// Only one VRChat export at a time (Blender can run for a while).
std::atomic<bool> g_vrchat_export_running{false};

// "Export for VRChat (Model)...": the save dialog picks the folder's parent and name
// (the chosen file's directory and stem); the export itself runs on a thread.
void do_export_vrchat_model(HWND hwnd) {
    if (!g_app->has_loaded_entry || g_app->current_entry.kind != PreviewKind::Model ||
        !g_app->current_entry.model) {
        MessageBoxW(hwnd, L"Select a model entry first.", L"castlemist", MB_ICONINFORMATION);
        return;
    }
    if (g_vrchat_export_running.load()) {
        SetWindowTextW(g_app->hwnd_status_label, L"A VRChat export is already running.");
        MessageBoxW(hwnd, L"A VRChat export is already running; wait for it to finish.", L"castlemist",
                    MB_ICONINFORMATION);
        return;
    }
    wchar_t path[MAX_PATH] = L"model";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrTitle = L"Export for VRChat - the file name becomes the folder name";
    ofn.lpstrFilter = L"VRChat export folder\0*.*\0";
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
    if (stem.empty()) stem = L"model";

    // The model's file id, for the Blender step's naming and logs (0 when unknown).
    uint32_t fileId = 0;
    {
        const std::vector<uint32_t> fids = get_by_file_id(g_app->data_gw2, g_app->current_mft_index + 1);
        if (!fids.empty()) fileId = fids.front();
    }

    // A copy, so the live preview is never touched by the writer thread.
    auto model = std::make_shared<ModelPreview>(*g_app->current_entry.model);
    const std::string parentUtf8 = wide_to_utf8(parent), nameUtf8 = wide_to_utf8(stem);
    SetWindowTextW(g_app->hwnd_status_label, L"Exporting for VRChat (Blender runs after the textures)...");

    g_vrchat_export_running = true;
    std::thread([hwnd, model, parentUtf8, nameUtf8, fileId]() {
        auto* result = new castlemist::ripper::VrchatModelReport(
            castlemist::ripper::export_vrchat_model(*model, parentUtf8, nameUtf8, fileId));
        if (!PostMessageW(hwnd, WM_APP_VRCHAT_MODEL_DONE, 0, reinterpret_cast<LPARAM>(result))) delete result;
        g_vrchat_export_running = false;
    }).detach();
}

void on_vrchat_model_done(HWND hwnd, LPARAM lparam) {
    std::unique_ptr<castlemist::ripper::VrchatModelReport> owned(
        reinterpret_cast<castlemist::ripper::VrchatModelReport*>(lparam));
    const auto& r = *owned;
    if (!r.ok) {
        SetWindowTextW(g_app->hwnd_status_label, L"VRChat export failed.");
        MessageBoxW(hwnd, utf8_to_wide(r.error).c_str(), L"VRChat export failed", MB_ICONERROR);
        return;
    }
    SetWindowTextW(g_app->hwnd_status_label, L"VRChat export finished.");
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
    MessageBoxW(hwnd, utf8_to_wide(msg).c_str(), L"VRChat export finished",
                r.warnings.empty() ? MB_ICONINFORMATION : MB_ICONWARNING);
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
void do_export_skybox_map(HWND hwnd) {
    namespace sky = castlemist::exportgltf::sky;
    if (!g_app->has_loaded_entry || g_app->current_entry.kind != PreviewKind::Map ||
        g_app->current_entry.decompressed.empty()) {
        MessageBoxW(hwnd, L"Select a map entry first.", L"castlemist", MB_ICONINFORMATION);
        return;
    }
    if (g_skybox_export_running.load()) {
        MessageBoxW(hwnd, L"A skybox export is already running; wait for it to finish.", L"castlemist",
                    MB_ICONINFORMATION);
        return;
    }
    auto tpl = castlemist::tpl::get_or_auto_load();
    if (!tpl) {
        MessageBoxW(hwnd, L"Load the struct template first (File > Load Struct JSON...).", L"castlemist",
                    MB_ICONINFORMATION);
        return;
    }
    uint32_t fileId = 0;
    {
        const std::vector<uint32_t> fids = get_by_file_id(g_app->data_gw2, g_app->current_mft_index + 1);
        if (!fids.empty()) fileId = fids.front();
    }

    wchar_t path[MAX_PATH] = L"";
    swprintf(path, MAX_PATH, L"map_%u", fileId);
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
        *inputs = sky::load_sky_inputs(g_app->data_gw2, g_app->current_entry.decompressed, *tpl, fileId);
    } catch (const std::exception& e) {
        SetCursor(old_cursor);
        SetWindowTextW(g_app->hwnd_status_label, L"Skybox export failed.");
        MessageBoxW(hwnd, utf8_to_wide(e.what()).c_str(), L"Skybox export failed", MB_ICONERROR);
        return;
    }
    SetCursor(old_cursor);

    // What the bakes show below the horizon, chosen on a preview.
    sky::SkyExportOptions opt;
    if (!run_sky_ground_preview(hwnd, *inputs, opt.ground)) {
        SetWindowTextW(g_app->hwnd_status_label, L"Skybox export cancelled.");
        return;
    }

    const std::string parentUtf8 = wide_to_utf8(parent), nameUtf8 = wide_to_utf8(stem);
    SetWindowTextW(g_app->hwnd_status_label, L"Baking the skybox...");
    // The previous worker has finished (its flag is clear): join it before reuse.
    if (g_skybox_export_thread.joinable()) g_skybox_export_thread.join();
    g_skybox_export_cancel = false;
    opt.cancel = &g_skybox_export_cancel;
    g_skybox_export_running = true;
    g_skybox_export_thread = std::thread([hwnd, inputs, parentUtf8, nameUtf8, opt]() {
        // Nothing may reach std::terminate from the worker.
        try {
            sky::SkyExportReport rep;
            try {
                rep = sky::write_skybox(*inputs, parentUtf8, nameUtf8, opt);
            } catch (const std::exception& e) {
                rep = {};
                rep.error = e.what();
            }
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
        MessageBoxW(hwnd, utf8_to_wide(why).c_str(), L"Skybox export failed", MB_ICONERROR);
        return;
    }
    SetWindowTextW(g_app->hwnd_status_label, L"Skybox export finished.");
    std::string msg = "Wrote the folder:\n" + r.folder + "\n\nModes written: " + std::to_string(r.modesWritten) +
                      ", raw skyboxes found: " + std::to_string(r.rawSkyboxes) +
                      ", warnings: " + std::to_string(r.warnings.size());
    if (!r.warnings.empty()) msg += " (see sky.json)";
    msg += "\n\nUse baked/equirect.png with Skybox/Panoramic, or the six faces with Skybox/6 Sided "
           "(slots in sky.json).";
    MessageBoxW(hwnd, utf8_to_wide(msg).c_str(), L"Skybox export finished",
                r.warnings.empty() ? MB_ICONINFORMATION : MB_ICONWARNING);
}

// "Save Texture As..." from the texture panel's right-click menu. The panel
// only tracks a row's dat ids, not its pixels, so this re-resolves fileId
// against the currently loaded model's own decoded textures -- the same ones
// the panel built its thumbnail from and a glTF export would embed.
void do_save_model_texture(HWND hwnd, uint32_t fileId) {
    if (!g_app->current_entry.model) return;
    const ModelTextureCPU* tex = nullptr;
    for (const ModelTextureCPU& t : g_app->current_entry.model->textures) {
        if (t.fileId == fileId) { tex = &t; break; }
    }
    if (!tex) {
        MessageBoxW(hwnd, L"That texture has no decoded pixels to save.", L"castlemist", MB_ICONWARNING);
        return;
    }

    wchar_t path[MAX_PATH] = L"";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"PNG Image (*.png)\0*.png\0All Files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"png";
    ofn.Flags = OFN_OVERWRITEPROMPT;
    if (!GetSaveFileNameW(&ofn)) return;

    castlemist::exportgltf::TextureSaveResult result =
        castlemist::exportgltf::save_texture_png(*tex, castlemist::core::to_ansi(path));
    if (!result.ok) {
        MessageBoxA(hwnd, result.error.c_str(), "Save texture failed", MB_ICONERROR);
        return;
    }
    SetWindowTextW(g_app->hwnd_status_label, L"Texture saved.");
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
    if (by_name) name_ids = base_ids_matching_name(name_query_key(buf), &names_cached);
    auto show_name_results = [&](std::vector<uint32_t> ids) {
        wchar_t st[256];
        swprintf(st, 256, L"Name search -> %zu entries%ls", ids.size(),
                 names_cached == 0 ? L"  (no names yet: Tools > Download all game names)" : L"");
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
            show_name_results(std::move(name_ids));
            return;
        }
        if (!id_active && type.empty() && cont.empty() && content.empty()) {
            castlemist::mft::set_filter(g_app->hwnd_list, {});  // no filter -> show every asset
            SetWindowTextW(g_app->hwnd_status_label, L"Index: showing all entries");
            return;
        }
        std::vector<uint32_t> ids =
            castlemist::db::query_base_ids(type, cont, content, id_val, by_file_id, id_active, 300000);
        castlemist::mft::set_filter(g_app->hwnd_list, ids);
        wchar_t st[128];
        swprintf(st, 128, L"Index filter -> %zu entries", ids.size());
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
    castlemist::mft::set_filter(g_app->hwnd_list, base_ids);
}

void do_search() { apply_filters(); }

void do_clear_search() {
    SetWindowTextW(g_app->hwnd_search_edit, L"");
    if (g_app->hwnd_filter_type) SendMessageW(g_app->hwnd_filter_type, CB_SETCURSEL, 0, 0);
    if (g_app->hwnd_filter_container) SendMessageW(g_app->hwnd_filter_container, CB_SETCURSEL, 0, 0);
    if (g_app->hwnd_filter_content) SendMessageW(g_app->hwnd_filter_content, CB_SETCURSEL, 0, 0);
    if (g_app->index_loaded) apply_filters();
    else castlemist::mft::set_filter(g_app->hwnd_list, {});
}


} // namespace castlemist::ui
