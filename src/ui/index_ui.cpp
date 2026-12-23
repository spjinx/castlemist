/// @file
/// @brief Opening a gw2index SQLite and wiring its type/container filters.

#include "detail/app_state.h"
#include "detail/popup_host.h"
#include "detail/setup_locations.h"

#include "castlemist/core/text.h"
#include "castlemist/db/type_names.h"

#include <algorithm>
#include <cwchar>
#include <filesystem>
#include <vector>
#include <commdlg.h>

namespace castlemist::ui {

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
    reset_asset_ages();  // the Era / First seen columns go blank, their filters hide
    on_index_changed_for_guesses();
    request_data_status_refresh();
    shell::notify(shell::Event{shell::EventKind::IndexChanged});
}

std::wstring asset_path_text(uint32_t mft_index) {
    if (mft_index >= g_app->data_gw2.mft_data_list.size()) return {};
    const auto path = g_app->index_asset_paths.find(mft_index + 1);
    if (path == g_app->index_asset_paths.end()) return {};
    return L"\r\n--- Asset path ---\r\n" + path->second + L"\r\n";
}

void finish_open_index(HWND hwnd, bool silent) {
    // Previews still come from the .dat -> auto-open the one this index was built
    // from, unless an archive is already loaded.
    if (!g_app->dat_loaded) {
        std::wstring datp = castlemist::db::dat_path();
        if (datp.empty() || GetFileAttributesW(datp.c_str()) == INVALID_FILE_ATTRIBUTES) {
            if (!silent)
                popup_notice(hwnd,
                             L"Index opened, but its .dat was not found on disk.\n"
                             L"Open the archive via File > Open .dat for previews; filtering still works.",
                             L"castlemist", MB_ICONWARNING);
        } else {
            load_dat_path(hwnd, datp.c_str());
        }
    }

    HCURSOR oc = SetCursor(LoadCursorW(nullptr, IDC_WAIT));

    // Ages of whatever index was open before are not this one's. A dropped Era / Seen
    // filter is reapplied by the start / reset at the end, once the other combos hold
    // this index's values.
    reset_asset_ages(nullptr, /*refilter_now=*/false);

    // Intern base_id -> (typeIdx<<16 | contIdx) so 800k rows cost ~3MB.
    g_app->idx_type_names.clear();
    g_app->idx_cont_names.clear();
    g_app->index_meta.clear();
    g_app->index_meta.reserve(castlemist::db::entry_count() + 16);
    std::unordered_map<std::string, int> tmap, cmap;
    auto intern = [](std::unordered_map<std::string, int>& m, std::vector<std::string>& names, const char* s) -> int {
        if (!s || !s[0]) return 0xFFFF;
        auto it = m.find(s);
        if (it != m.end()) return it->second;
        int id = static_cast<int>(names.size());
        names.emplace_back(s);
        m[s] = id;
        return id;
    };
    castlemist::db::load_meta_map([&](uint32_t base_id, const char* type, const char* cont) {
        int ti = intern(tmap, g_app->idx_type_names, type);
        int ci = intern(cmap, g_app->idx_cont_names, cont);
        g_app->index_meta[base_id] = (static_cast<uint32_t>(ti & 0xFFFF) << 16) | static_cast<uint32_t>(ci & 0xFFFF);
    });

    // Real "Uncompressed" column: the MFT field is 0 for every compressed entry
    // (99.4% of a retail dat), so feed the list the index's decompressed sizes.
    g_app->index_usize.assign(castlemist::db::entry_count() + 2, 0);
    castlemist::db::load_size_map([](uint32_t base_id, long long size_final) {
        if (size_final <= 0) return;
        // Grow if this DB's base_ids aren't dense (Local.dat etc.); amortized.
        if (base_id >= g_app->index_usize.size()) g_app->index_usize.resize(base_id + 4096, 0);
        g_app->index_usize[base_id] = static_cast<uint64_t>(size_final);
    });
    castlemist::mft::set_size_provider(g_app->hwnd_list, [](uint32_t base_id, uint64_t& usize) -> bool {
        if (base_id >= g_app->index_usize.size()) return false;
        uint64_t v = g_app->index_usize[base_id];
        if (v == 0) return false;   // unknown -> let the MFT field show through
        usize = v;
        return true;
    });

    g_app->index_asset_paths.clear();
    castlemist::db::load_model_asset_paths([](uint32_t base_id, const char* path) {
        if (!g_app->index_asset_paths.contains(base_id))
            g_app->index_asset_paths.emplace(base_id, utf8_to_wide(path));
    });
    castlemist::mft::set_asset_path_provider(g_app->hwnd_list, [](uint32_t base_id) -> const std::wstring* {
        const auto path = g_app->index_asset_paths.find(base_id);
        // A map without a name in the game: the developers' word for it, marked the same way.
        return path == g_app->index_asset_paths.end() ? map_codename_for_row(base_id) : &path->second;
    });

    castlemist::mft::set_metadata_provider(g_app->hwnd_list,
        [](uint32_t base_id, std::wstring& type, std::wstring& cont) -> bool {
            auto it = g_app->index_meta.find(base_id);
            if (it == g_app->index_meta.end()) return false;
            int ti = (it->second >> 16) & 0xFFFF, ci = it->second & 0xFFFF;
            auto tow = [](const std::string& s) { return std::wstring(s.begin(), s.end()); };
            // Append the friendly name (see type_names.h) after the raw db value, e.g.
            // "MODL (Model)", so the list itself reads the same way the filter combos
            // do -- the raw value stays first and unambiguous for anyone cross-
            // referencing the fourcc against the format docs.
            if (ti != 0xFFFF && ti < static_cast<int>(g_app->idx_type_names.size())) {
                const std::string& raw = g_app->idx_type_names[ti];
                type = tow(raw);
                if (const char* n = castlemist::db::coarse_type_name(raw)) { type += L" ("; type += tow(n); type += L")"; }
            }
            if (ci != 0xFFFF && ci < static_cast<int>(g_app->idx_cont_names.size())) {
                const std::string& raw = g_app->idx_cont_names[ci];
                cont = tow(raw);
                if (const char* n = castlemist::db::container_type_name(raw)) { cont += L" ("; cont += tow(n); cont += L")"; }
            }
            return true;
        });

    // Populate the filter combos (sorted distinct values; item 0 = "(all)"). Each
    // entry is shown as "raw — Friendly Name" when type_names.h knows one (T3D-
    // style categories: "MODL — Model", "mach — Anim Blend Tree", ...), so the
    // dropdown itself can be sorted/scanned by meaning; combo_sel() (file_ops.cpp)
    // strips the suffix back off before the raw value goes into the SQL filter.
    auto fill = [](HWND combo, const std::vector<std::string>& vals, const char* (*name_of)(const std::string&)) {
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
    };
    fill(g_app->hwnd_filter_type, castlemist::db::types(), castlemist::db::coarse_type_name);
    fill(g_app->hwnd_filter_container, castlemist::db::containers(), castlemist::db::container_type_name);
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
             castlemist::db::entry_count(), g_app->idx_type_names.size(), g_app->idx_cont_names.size());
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

void try_autoload_index(HWND hwnd) {
    std::string err;
    for (const std::wstring& p : index_db_candidates()) {
        std::error_code error;
        const auto path = std::filesystem::absolute(p, error);
        if (error || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        if (castlemist::db::open(path.wstring(), err)) {
            finish_open_index(hwnd, /*silent=*/true);
            if (g_app->index_loaded) return;
        }
    }
}


} // namespace castlemist::ui
