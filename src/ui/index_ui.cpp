/// @file
/// @brief Opening a gw2index SQLite and wiring its type/container filters.

#include "detail/app_state.h"
#include "detail/background_open.h"
#include "detail/index_side.h"
#include "detail/index_build.h"
#include "detail/map_window.h"
#include "detail/popup_host.h"
#include "detail/setup_locations.h"
#include "detail/setup_wizard.h"
#include "detail/tool_worker.h"

#include "castlemist/core/text.h"
#include "castlemist/db/archive_identity.h"
#include "castlemist/db/data_status.h"
#include "castlemist/db/type_names.h"

#include <algorithm>
#include <cwchar>
#include <filesystem>
#include <functional>
#include <vector>
#include <commdlg.h>

namespace castlemist::ui {
namespace {

std::vector<std::wstring> g_answered;   // the indexes that were in use since the start, the newest first
bool g_looked = false;                  // the start has looked for an index
bool g_held = false;                    // hold_index()

} // namespace

// The Type / Container / Content filters back to "all". True when one narrowed the list, which
// the caller then filters again.
static bool reset_index_filters() {
    bool narrowed = false;
    for (HWND combo : {g_app->hwnd_filter_type, g_app->hwnd_filter_container, g_app->hwnd_filter_content}) {
        if (!combo) continue;
        narrowed |= SendMessageW(combo, CB_GETCURSEL, 0, 0) > 0;
        SendMessageW(combo, CB_SETCURSEL, 0, 0);
    }
    return narrowed;
}

// Closes the open index because it may not answer for the open archive, keeping its
// path for Data Status. Every caller that checks for an index then sees none.
void reject_open_index() {
    g_app->rejected_index_path = castlemist::db::path();
    // A temporary close for publication has no rejection reason.
    g_app->rejected_index_reason.clear();
    castlemist::db::usable_for_archive(&g_app->rejected_index_reason);
    castlemist::db::close();
    g_app->index_loaded = false;
    g_app->index_meta.clear();
    g_app->index_usize.clear();
    g_app->index_asset_paths.clear();
    g_app->idx_type_names.clear();
    g_app->idx_cont_names.clear();
    set_model_words({});
    reset_asset_ages();  // the Era / First seen columns go blank, their filters hide
    if (reset_index_filters()) apply_filters();
    on_index_changed_for_guesses();
    request_data_status_refresh();
    shell::notify(shell::Event{shell::EventKind::IndexChanged});
    ToolWorker::tell_archive();
}

void set_aside_open_index() {
    g_app->rejected_index_path = castlemist::db::path();
    g_app->rejected_index_reason.clear();
    castlemist::db::close();
    g_app->index_loaded = false;
}

std::wstring asset_path_text(uint32_t mft_index) {
    if (mft_index >= g_app->data_gw2.mft_data_list.size()) return {};
    const auto path = g_app->index_asset_paths.find(mft_index + 1);
    if (path == g_app->index_asset_paths.end()) return {};
    return L"\r\n--- Asset path ---\r\n" + path->second + L"\r\n";
}

// The Gw2.dat the open index was built from, for previews. Empty when it is not there (said,
// unless @p silent).
std::wstring dat_of_index(HWND hwnd, bool silent) {
    std::wstring datp = castlemist::db::dat_path();
    if (!datp.empty() && GetFileAttributesW(datp.c_str()) != INVALID_FILE_ATTRIBUTES) return datp;
    if (!silent)
        popup_notice(hwnd,
                     L"Index opened, but its .dat was not found on disk.\n"
                     L"Open the archive via File > Open .dat for previews; filtering still works.",
                     L"castlemist", MB_ICONWARNING);
    return {};
}

IndexSide read_index_side(const std::atomic<bool>* stop) {
    IndexSide s;
    s.columns = read_index_columns(stop);
    if (stop && *stop) return s;
    castlemist::db::load_model_asset_paths([&](uint32_t base_id, const char* path) {
        if (!s.asset_paths.contains(base_id)) s.asset_paths.emplace(base_id, utf8_to_wide(path));
    });
    if (stop && *stop) return s;
    s.words = read_model_words();
    return s;
}

void finish_open_index(HWND hwnd, bool silent) {
    if (!g_app->dat_loaded)
        if (const std::wstring dat = dat_of_index(hwnd, silent); !dat.empty()) load_dat_path(hwnd, dat.c_str());
    HCURSOR old_cursor = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    apply_index(hwnd, silent, read_index_side());
    SetCursor(old_cursor);
}

void apply_index(HWND hwnd, bool silent, IndexSide&& read) {
    HCURSOR oc = SetCursor(LoadCursorW(nullptr, IDC_WAIT));

    // The combos are filled again below, at "all": a list still narrowed would not say why.
    // It is filtered again once it is known whether this index answers for the archive.
    const bool narrowed = reset_index_filters();

    // Ages of whatever index was open before are not this one's. A dropped Era / Seen
    // filter is reapplied by the start / reset at the end, once the other combos hold
    // this index's values.
    reset_asset_ages(nullptr, /*refilter_now=*/false);

    // The sizes feed the "Uncompressed" column: the MFT field is 0 for every compressed
    // entry (99.4% of a retail dat).
    g_app->idx_type_names = std::move(read.columns.type_names);
    g_app->idx_cont_names = std::move(read.columns.container_names);
    g_app->index_meta = std::move(read.columns.meta);
    g_app->index_usize = std::move(read.columns.sizes);
    g_app->index_asset_paths = std::move(read.asset_paths);
    set_model_words(std::move(read.words));
    castlemist::mft::set_size_provider(g_app->hwnd_list, [](uint32_t base_id, uint64_t& usize) -> bool {
        if (base_id >= g_app->index_usize.size()) return false;
        uint64_t v = g_app->index_usize[base_id];
        if (v == 0) return false;   // unknown -> let the MFT field show through
        usize = v;
        return true;
    });

    castlemist::mft::set_asset_path_provider(g_app->hwnd_list, [](uint32_t base_id) -> const std::wstring* {
        const auto path = g_app->index_asset_paths.find(base_id);
        // A map without a name in the game: the developers' word for it, marked the same way.
        return path == g_app->index_asset_paths.end() ? map_codename_for_row(base_id) : &path->second;
    });

    castlemist::mft::set_metadata_provider(g_app->hwnd_list,
        [](uint32_t base_id, std::wstring& type, std::wstring& cont) -> bool {
            IndexMeta::Entry meta;
            if (!g_app->index_meta.get(base_id, meta)) return false;
            auto tow = [](const std::string& s) { return std::wstring(s.begin(), s.end()); };
            // Append the friendly name (see type_names.h) after the raw db value, e.g.
            // "MODL (Model)", so the list itself reads the same way the filter combos
            // do -- the raw value stays first and unambiguous for anyone cross-
            // referencing the fourcc against the format docs.
            if (meta.type < g_app->idx_type_names.size()) {
                const std::string& raw = g_app->idx_type_names[meta.type];
                type = tow(raw);
                if (const char* n = castlemist::db::coarse_type_name(raw)) { type += L" ("; type += tow(n); type += L")"; }
            }
            if (meta.container < g_app->idx_cont_names.size()) {
                const std::string& raw = g_app->idx_cont_names[meta.container];
                cont = tow(raw);
                if (const char* n = castlemist::db::container_type_name(raw)) { cont += L" ("; cont += tow(n); cont += L")"; }
            }
            return true;
        });

    // Populate the filter combos (sorted distinct values; item 0 = "(all)"). Each
    // entry is shown as "raw — Friendly Name" when type_names.h knows one
    // ("MODL — Model", "mach — Anim Blend Tree", ...), so the
    // dropdown itself can be sorted/scanned by meaning; combo_sel() (file_ops.cpp)
    // strips the suffix back off before the raw value goes into the SQL filter.
    auto fill = [](HWND combo, std::vector<std::string> vals, const char* (*name_of)(const std::string&)) {
        std::sort(vals.begin(), vals.end());
        // Not redrawn for every line, which took most of the time.
        SendMessageW(combo, WM_SETREDRAW, FALSE, 0);
        SendMessageW(combo, CB_RESETCONTENT, 0, 0);
        SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"(all)"));
        for (const std::string& v : vals) {
            std::wstring w(v.begin(), v.end());
            if (const char* n = name_of ? name_of(v) : nullptr) {
                w += kFilterLabelSep;
                std::string ns(n);
                w += std::wstring(ns.begin(), ns.end());
            }
            SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(w.c_str()));
        }
        SendMessageW(combo, CB_SETCURSEL, 0, 0);
        SendMessageW(combo, WM_SETREDRAW, TRUE, 0);   // it counts as shown again, as it is below
        InvalidateRect(combo, nullptr, TRUE);
    };
    fill(g_app->hwnd_filter_type, g_app->idx_type_names, castlemist::db::coarse_type_name);
    fill(g_app->hwnd_filter_container, g_app->idx_cont_names, castlemist::db::container_type_name);
    // Content choices are a fixed table, not distinct values off the DB -- they
    // are predicates over the chunk list, which has no single column to enumerate.
    SendMessageW(g_app->hwnd_filter_content, CB_RESETCONTENT, 0, 0);
    for (const ContentFilterChoice& c : kContentFilters)
        SendMessageW(g_app->hwnd_filter_content, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(c.label));
    SendMessageW(g_app->hwnd_filter_content, CB_SETCURSEL, 0, 0);
    ShowWindow(g_app->hwnd_filter_type, SW_SHOW);
    ShowWindow(g_app->hwnd_filter_container, SW_SHOW);
    ShowWindow(g_app->hwnd_filter_content, SW_SHOW);
    g_app->index_loaded = true;
    on_index_changed_for_guesses();
    request_data_status_refresh();
    InvalidateRect(g_app->hwnd_list, nullptr, TRUE);

    // N10: with an archive open, the index answers only if it is a complete build of
    // exactly that archive revision. Say so, and how to fix it, rather than going quiet.
    std::string why;
    if (!castlemist::db::usable_for_archive(&why)) {
        reject_open_index();
        if (narrowed) apply_filters();
        const std::wstring w = utf8_to_wide(why);
        SetWindowTextW(g_app->hwnd_status_label,
                       (L"Index not used: " + w + L" Rebuild it with File > Build Index DB.").c_str());
        if (!silent)
            popup_notice(hwnd,
                         (w + L"\n\nIts types, filters and lookups stay off until it is rebuilt: File > Build "
                              L"Index DB from .dat, saved over the same file. The rebuild re-reads only the "
                              L"entries that changed.")
                             .c_str(),
                         L"castlemist", MB_ICONWARNING | MB_OK);
        SetCursor(oc);
        return;
    }
    g_app->rejected_index_path.clear();
    g_app->rejected_index_reason.clear();
    std::erase(g_answered, castlemist::db::path());
    g_answered.insert(g_answered.begin(), castlemist::db::path());
    if (narrowed) apply_filters();
    // The entry on show gains its index sections (sizes, chunks, texture mip levels).
    refresh_entry_info();
    // Review R20 #12: "stamped complete" is what the file says about itself; only
    // "matched" means its revision was compared with the Gw2.dat open here.
    const castlemist::db::IndexStatus ist = castlemist::db::status();
    const wchar_t* trust = ist.matched ? L"complete, matched to the open Gw2.dat"
                           : ist.generation == castlemist::db::IndexGeneration::Complete
                               ? L"stamped complete, not checked against an archive"
                               : L"unverified: not stamped complete";
    wchar_t st[256];
    swprintf(st, 256, L"Index loaded (%ls): %zu entries, %zu types, %zu containers", trust,
             ist.rows, g_app->idx_type_names.size(), g_app->idx_cont_names.size());
    SetWindowTextW(g_app->hwnd_status_label, st);
    // Release dating needs a complete index of exactly the open archive: the history
    // records it as that archive's revision. It is built in the background; the list
    // works meanwhile and the Era / First seen columns fill in when it is ready.
    if (ist.matched)
        start_asset_ages(castlemist::db::path());
    else
        reset_asset_ages(L"Release dating needs the Gw2.dat this index was built from: open it (File > Open .dat).");
    SetCursor(oc);
    request_video_subtitles();  // a movie on show can be looked up now
    shell::notify(shell::Event{shell::EventKind::IndexChanged});
    renew_content_map(hwnd);
    tell_archive_now();
}

// File -> Open Index DB: pick a gw2index/gw2local SQLite, then finish_open_index.
// Open an index whose path is already known -- used after building one, where
// making the user re-pick the file they just named would be silly.
bool load_index_path(HWND hwnd, const wchar_t* path) {
    std::string err;
    if (!castlemist::db::open(path, err)) {
        MessageBoxA(hwnd, err.c_str(), "Failed to open index DB", MB_ICONERROR);
        return false;
    }
    finish_open_index(hwnd, /*silent=*/false);
    return true;
}

void do_open_index(HWND hwnd) {
    wchar_t path[MAX_PATH] = L"";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"gw2index database (*.db)\0*.db\0All Files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&ofn)) return;

    std::string err;
    if (!castlemist::db::open(path, err)) {
        MessageBoxA(hwnd, err.c_str(), "Failed to open index DB", MB_ICONERROR);
        return;
    }
    finish_open_index(hwnd, /*silent=*/false);
}

// Startup: best-effort auto-open the index that tools/gw2index writes, so the
// browser comes up already indexed. The exe runs from build/<preset>/bin/, so
// the search climbs towards the repository root and dumps/index/ (an unzipped
// release keeps its dumps/ beside the exe). Silent on absence -- File > Open
// Index DB still works.
std::vector<std::wstring> index_db_candidates() {
    wchar_t exe[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring dir(exe, n);
    size_t slash = dir.find_last_of(L"\\/");
    dir = (slash == std::wstring::npos) ? std::wstring() : dir.substr(0, slash + 1);
    std::vector<std::wstring> candidates = {
        dir + L"gw2_index.db",
        dir + L"dumps\\index\\gw2_index.db",
        dir + L"..\\..\\..\\dumps\\index\\gw2_index.db",
        dir + L"..\\..\\dumps\\index\\gw2_index.db",
        dir + L"..\\dumps\\index\\gw2_index.db",
        L"dumps\\index\\gw2_index.db",
    };
    const auto configured = setup_location(SetupLocation::Index);
    if (!configured.empty()) candidates.insert(candidates.begin(), configured);
    return candidates;
}

static void try_index_candidates(HWND hwnd, std::vector<std::wstring> left, std::function<void()> then) {
    while (!left.empty() && !g_app->index_loaded) {
        std::error_code error;
        const auto path = std::filesystem::absolute(left.front(), error);
        left.erase(left.begin());
        std::string err;
        if (error || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES || !castlemist::db::open(path.wstring(), err))
            continue;
        start_open_index(hwnd, /*silent=*/true, [hwnd, left = std::move(left), then = std::move(then)] {
            try_index_candidates(hwnd, left, then);   // refused: the next one
        });
        return;
    }
    then();
}

void try_autoload_index(HWND hwnd, std::function<void()> then) {
    g_looked = true;
    try_index_candidates(hwnd, index_db_candidates(), std::move(then));
}

// ---- the index of an archive that is opened later ----

void hold_index(bool on) { g_held = on; }

static std::vector<std::wstring> known_indexes() {
    std::vector<std::wstring> all = g_answered, out;
    all.push_back(g_app->rejected_index_path);
    for (std::wstring& c : index_db_candidates()) all.push_back(std::move(c));
    for (const std::wstring& p : all) {
        std::error_code error;
        const std::wstring full = p.empty() ? p : std::filesystem::absolute(p, error).wstring();
        if (full.empty() || error || GetFileAttributesW(full.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        if (std::find(out.begin(), out.end(), full) == out.end()) out.push_back(full);
    }
    return out;
}

void open_index_of_archive(HWND hwnd) {
    namespace db = castlemist::db;
    if (!g_app->dat_loaded || db::is_open() || g_held || index_job_running() || (!g_looked && g_answered.empty())) return;
    const std::string bound = db::bound_archive();
    const std::filesystem::path dat = castlemist::core::from_ansi(g_app->data_gw2.file_info.file_path);
    std::wstring older;   // of this very file, before the game changed it
    for (const std::wstring& path : known_indexes()) {
        const auto meta = db::index_meta(path);
        const db::GenerationInfo made = db::classify_generation(meta);
        if (made.state != db::IndexGeneration::Complete || !made.revision) continue;
        std::string error;
        if (made.revision->to_string() == bound && db::open(path, error)) {
            // Another archive may be open by the time it is read.
            start_open_index(hwnd, /*silent=*/true, [hwnd, bound] {
                if (castlemist::db::bound_archive() != bound) open_index_of_archive(hwnd);
            });
            return;
        }
        const auto from = meta.find("dat_path");
        if (older.empty() && from != meta.end() && setup::index_owner(true, from->second, dat) == setup::IndexOwner::ThisArchive)
            older = path;
    }
    if (older.empty()) return;
    // "Update the index" means this one, and not the last one that was closed.
    g_app->rejected_index_path = older;
    g_app->rejected_index_reason = "The index was built from a different revision of Gw2.dat than the one open.";
    request_data_status_refresh();
}

void tell_archive_now() {
    ToolWorker::tell_archive();
    mapwin_follow_archive();
    texture_gallery_follow_archive();
}


} // namespace castlemist::ui
