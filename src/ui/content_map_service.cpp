/// @file
/// @brief The one content-map (cntc) build shared by every dialog that resolves
///        game ids to dat assets (chat-link decoder, Character Ripper).

#include "detail/app_state.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include "castlemist/db/index_db.h"
#include "castlemist/format/content_map.h"

namespace castlemist::ui {
namespace {

std::atomic<bool> g_cmap_building{false};
// The build's thread is still running: set before it starts, cleared as its last act
// (after notify_waiters and the refresh), so the exit wait covers all of it.
std::atomic<bool> g_cmap_worker_alive{false};
std::atomic<int> g_cmap_readers{0};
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
        castlemist::cmap::clear();
    }
    // The disk cache needs no dat; with an archive bound it must be that archive's.
    return castlemist::cmap::load(cmap_cache_path(), castlemist::db::bound_archive());
}

void retire_stale_content_map() {
    if (g_cmap_building || g_cmap_readers > 0) return;  // the build / the last reader retires it
    if (castlemist::cmap::built() && !content_map_current()) castlemist::cmap::clear();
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
    g_cmap_building = true;
    g_cmap_worker_alive = true;
    add_waiter(notify);
    request_data_status_refresh();
    std::thread([dat_path, entries, file_ids, cache, fp, rev]() {
        castlemist::cmap::build(dat_path, entries, file_ids, nullptr);
        // Another Gw2.dat installed while this one was parsed: the map is of neither the
        // old binding nor the new one, so it is dropped rather than labelled or saved.
        if (castlemist::db::bound_archive() != rev) {
            castlemist::cmap::clear();
        } else {
            castlemist::cmap::set_revision(rev);
            if (castlemist::cmap::save(cache)) stamp_data_file("content_map", fp);
        }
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
    castlemist::cmap::clear();
    DeleteFileW(cmap_cache_path().c_str());
    return ensure_content_map(notify);
}

bool content_map_building() { return g_cmap_building; }

bool content_map_worker_running() { return g_cmap_worker_alive; }

} // namespace castlemist::ui
