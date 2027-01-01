/// @file
/// @brief The one content-map (cntc) build shared by every dialog that resolves
///        game ids to dat assets (chat-link decoder, Character Ripper).

#include "detail/app_state.h"
#include "detail/background_open.h"
#include "detail/content_history.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include "castlemist/db/index_db.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/content_text_names.h"
#include "castlemist/ui/shell_windows.h"

namespace castlemist::ui {
namespace {

std::atomic<bool> g_cmap_building{false};
// The build's thread is still running: set before it starts, cleared as its last act
// (after notify_waiters and the refresh), so the exit wait covers all of it.
std::atomic<bool> g_cmap_worker_alive{false};
std::atomic<int> g_cmap_readers{0};
std::atomic<uint64_t> g_names_epoch{0};
std::mutex g_waiters_mutex;
std::vector<HWND> g_waiters;  // windows to tell (WM_APP_CMAP_DONE) when the build finishes

void add_waiter(HWND hwnd) {
    if (!hwnd) return;
    std::lock_guard<std::mutex> lock(g_waiters_mutex);
    if (std::find(g_waiters.begin(), g_waiters.end(), hwnd) == g_waiters.end()) g_waiters.push_back(hwnd);
}

void notify_waiters() {
    std::vector<HWND> waiters;
    {
        std::lock_guard<std::mutex> lock(g_waiters_mutex);
        waiters.swap(g_waiters);
    }
    for (HWND w : waiters)
        if (IsWindow(w)) PostMessageW(w, WM_APP_CMAP_DONE, 0, 0);
}

} // namespace

std::optional<CmapEnsure> ensure_precheck(bool building, bool built) {
    if (building) return CmapEnsure::Building;
    if (built) return CmapEnsure::Ready;
    return std::nullopt;
}

std::optional<CmapEnsure> rebuild_precheck(bool building, int readers, bool dat_loaded, bool index_loaded) {
    if (building) return CmapEnsure::Building;
    if (readers > 0) return CmapEnsure::InUse;
    if (!dat_loaded) return CmapEnsure::NeedDat;
    if (!index_loaded) return CmapEnsure::NeedIndex;
    return std::nullopt;
}

uint64_t names_epoch() { return g_names_epoch; }
void next_names_epoch() { ++g_names_epoch; }

void acquire_content_map_reader() { ++g_cmap_readers; }
void release_content_map_reader() { --g_cmap_readers; }
int content_map_readers() { return g_cmap_readers; }

std::wstring cmap_cache_path() {
    wchar_t exe[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring p = exe;
    size_t slash = p.find_last_of(L"\\/");
    if (slash != std::wstring::npos) p.resize(slash + 1);
    return p + L"content_map.bin";
}

// Review R20 #9: the map is keyed by the archive revision it was built from. Once an
// archive is bound (db::bind_archive), a map of any other revision -- or of none, from a
// cache written before revisions were recorded -- must not answer: its fileIds and
// item links belong to another Gw2.dat.
bool content_map_current() {
    if (!castlemist::cmap::built()) return false;
    const std::string bound = castlemist::db::bound_archive();
    return bound.empty() || castlemist::cmap::revision() == bound;
}

bool content_map_usable() {
    if (g_cmap_building) return false;
    if (content_map_current()) return true;
    if (castlemist::cmap::built()) {
        if (g_cmap_readers > 0) return false;  // stale, but a fetch still reads it: retired on the next call
        next_names_epoch();
        castlemist::cmap::clear();
    }
    next_names_epoch();
    // The disk cache needs no dat; with an archive bound it must be that archive's.
    return castlemist::cmap::load(cmap_cache_path(), castlemist::db::bound_archive());
}

void retire_stale_content_map() {
    if (g_cmap_building || g_cmap_readers > 0) return;  // the build / the last reader retires it
    if (!castlemist::cmap::built() || content_map_current()) return;
    next_names_epoch();
    castlemist::cmap::clear();
}

// Ready when the map is in memory for the bound archive or its disk cache loads for it;
// otherwise starts the one-time background build (parsing every cntc pack -- needs the
// main Gw2.dat index loaded for the cntc list) and tells `notify` when it is done.
CmapEnsure ensure_content_map(HWND notify) {
    if (auto early = ensure_precheck(g_cmap_building, content_map_current())) {
        if (*early == CmapEnsure::Building) add_waiter(notify);
        return *early;
    }
    if (content_map_usable()) return CmapEnsure::Ready;
    if (castlemist::cmap::built()) return CmapEnsure::InUse;  // another archive's map, still being read
    if (!g_app->dat_loaded) return CmapEnsure::NeedDat;

    if (!g_app->index_loaded && index_opening()) {   // it starts the build, or releases the waiters
        add_waiter(notify);
        return CmapEnsure::Building;
    }
    std::vector<uint32_t> base_ids;
    if (g_app->index_loaded) base_ids = castlemist::db::query_base_ids("", "cntc", 0, false, false, 100000);
    if (base_ids.empty()) return CmapEnsure::NeedIndex;

    // Copy the MftData for each cntc (baseId -> physical index baseId-1) so the
    // worker touches no shared mutable state.
    // Also each pack's fileId: cross-pack (item->skin) links count packs in fileId order.
    std::vector<MftData> entries;
    std::vector<uint32_t> file_ids;
    entries.reserve(base_ids.size());
    file_ids.reserve(base_ids.size());
    for (uint32_t b : base_ids) {
        uint32_t idx = b - 1;
        if (idx >= g_app->data_gw2.mft_data_list.size()) continue;
        entries.push_back(g_app->data_gw2.mft_data_list[idx]);
        std::vector<uint32_t> fids = get_by_file_id(g_app->data_gw2, b);
        file_ids.push_back(fids.empty() ? 0 : *std::min_element(fids.begin(), fids.end()));
    }
    std::string dat_path = g_app->data_gw2.file_info.file_path;
    std::wstring cache = cmap_cache_path();
    const castlemist::db::DatFingerprint fp = castlemist::db::fingerprint_of(g_app->data_gw2);
    const std::string rev = castlemist::db::bound_archive();
    next_names_epoch();
    g_cmap_building = true;
    g_cmap_worker_alive = true;
    add_waiter(notify);
    request_data_status_refresh();
    std::thread([dat_path, entries, file_ids, cache, fp, rev, history = open_index_history(),
                 texts = castlemist::cmap::text_source_of(g_app->data_gw2)]() {
        const std::wstring old = cache + L".old";   // rebuild_content_map's
        note_old_content(history, GetFileAttributesW(old.c_str()) != INVALID_FILE_ATTRIBUTES ? old : cache);
        DeleteFileW(old.c_str());
        castlemist::cmap::build(dat_path, entries, file_ids, nullptr, &texts);
        // Another Gw2.dat installed while this one was parsed: the map is of neither the
        // old binding nor the new one, so it is dropped rather than labelled or saved.
        if (castlemist::db::bound_archive() != rev) {
            castlemist::cmap::clear();
        } else {
            castlemist::cmap::set_revision(rev);
            if (castlemist::cmap::save(cache)) {
                stamp_data_file("content_map", fp);
                note_content(history);
            }
        }
        next_names_epoch();
        g_cmap_building = false;
        notify_waiters();
        request_data_status_refresh();
        g_cmap_worker_alive = false;
    }).detach();
    return CmapEnsure::Started;
}

// Throw away the in-memory map and its disk cache, then build it again from the
// dat (e.g. after a game patch; the Data status window says when, from the
// fingerprint stamped beside the cache in data_stamps.json).
CmapEnsure rebuild_content_map(HWND notify) {
    if (auto refuse = rebuild_precheck(g_cmap_building, g_cmap_readers, g_app->dat_loaded, g_app->index_loaded)) {
        if (*refuse == CmapEnsure::Building) add_waiter(notify);
        return *refuse;
    }
    next_names_epoch();
    castlemist::cmap::clear();
    // The build looks at it once more: What's new compares items and skins with it.
    const std::wstring cache = cmap_cache_path();
    if (!MoveFileExW(cache.c_str(), (cache + L".old").c_str(), MOVEFILE_REPLACE_EXISTING)) DeleteFileW(cache.c_str());
    return ensure_content_map(notify);
}

bool renewal_due(bool dat_loaded, bool index_usable, const std::string& bound, const std::string& tried) {
    return dat_loaded && index_usable && !bound.empty() && bound != tried;
}

const wchar_t* renewal_line(const std::wstring& map_file) {
    if (GetFileAttributesW(map_file.c_str()) == INVALID_FILE_ATTRIBUTES)
        return L"Building the content map. Names show when it is done.";
    if (castlemist::cmap::other_layout(map_file))
        return L"Building the content map again for this version. Names show when it is done.";
    return L"Building the content map again for the game's new files. Names show when it is done.";
}

namespace {
std::string g_renewed_for;             // the archive a renewal was last started for (UI thread)
std::string g_renewing_for;            // the archive of the one under way; empty: none (UI thread)
const wchar_t* g_renewing_line = L"";  // what the status bar says meanwhile
} // namespace

bool renewing_content_map() { return !g_renewing_for.empty() && g_renewing_for == castlemist::db::bound_archive(); }

void renew_content_map(HWND hwnd) {
    if (!g_renewing_for.empty()) {   // under way: only its line again, unless it is another archive's
        if (renewing_content_map()) SetWindowTextW(g_app->hwnd_status_label, g_renewing_line);
        return;
    }
    const std::string bound = castlemist::db::bound_archive();
    if (!renewal_due(g_app->dat_loaded, g_app->index_loaded && castlemist::db::status().matched, bound, g_renewed_for) ||
        content_map_usable())
        return;
    const wchar_t* line = renewal_line(cmap_cache_path());
    const CmapEnsure r = ensure_content_map(hwnd);
    if (r != CmapEnsure::Started && r != CmapEnsure::Building) return;
    if (r == CmapEnsure::Started) g_renewed_for = bound;
    g_renewing_for = bound;
    g_renewing_line = line;
    SetWindowTextW(g_app->hwnd_status_label, line);
}

void on_content_map_renewed(HWND hwnd) {
    if (g_renewing_for.empty()) return;
    const bool same = renewing_content_map();
    g_renewing_for.clear();
    if (!same) {   // another archive was opened meanwhile, and that build dropped: now this one's
        renew_content_map(hwnd);
        return;
    }
    SetWindowTextW(g_app->hwnd_status_label, content_map_current()
                                                 ? L"The content map is ready. Names show now."
                                                 : (L"The content map could not be built. Try again in " +
                                                    castlemist::ui::shell::menu_place_w("tools.data-status") + L".").c_str());
}

bool content_map_building() { return g_cmap_building; }

bool begin_content_map_load() {
    if (g_cmap_building || g_cmap_readers > 0 || castlemist::cmap::built()) return false;
    next_names_epoch();
    g_cmap_building = true;
    return true;
}

void end_content_map_load() {
    const bool map = castlemist::cmap::built();
    next_names_epoch();
    g_cmap_building = false;
    // Without one, whoever waits goes on waiting: the start builds it once the index is
    // open (renew_content_map), or ends (release_content_map_waiters).
    if (map) notify_waiters();
}

void release_content_map_waiters() {
    if (!g_cmap_building) notify_waiters();
}

bool content_map_worker_running() { return g_cmap_worker_alive; }

} // namespace castlemist::ui
