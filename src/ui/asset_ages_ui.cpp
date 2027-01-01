/// @file
/// @brief Release dating in the main window: the background job that records the open
///        index in the observation history and builds every base's age, and the Era /
///        Seen filters and info-panel lines that use it (castlemist/db/asset_age.h).
///
/// Threading: the job runs on one worker thread at a time and touches no window and no
/// castlemist::db global state (asset_age.h opens its own read-only connections). Its
/// result reaches the UI thread as WM_APP_ASSET_AGES_DONE (wparam = the job's serial,
/// lparam = a heap AssetAgesResult); if that post fails the worker parks the result on the
/// job and a watchdog timer collects it. Everything else here runs on the UI thread. A
/// result is installed only when its generation is still current and the same index is
/// open: opening another index, or letting this one go, bumps the generation and cancels
/// the job.
///
/// Publishing: a job's SQLite handles keep the index file open, and a new index cannot be
/// moved over it while they are (file_ops.cpp's publish). The publisher closes g_gate:
/// a job waits there before it opens anything, a running one is cancelled between its
/// steps, and the publish worker waits for it to leave before it moves the file.

#include "detail/app_state.h"
#include "detail/asset_age_view.h"
#include "detail/map_notes_job.h"
#include "detail/posted_result.h"

#include "castlemist/db/asset_age.h"
#include "castlemist/ui/shell_tools.h"

#include <atomic>
#include <chrono>
#include <ctime>
#include <memory>
#include <mutex>
#include <system_error>
#include <thread>

namespace castlemist::ui {

namespace {

using age::AgeState;
using age::AssetAgesResult;

/// One background job. Shared by the UI thread and its worker; the worker never touches
/// anything else here but g_gate.
struct Job {
    WPARAM serial = 0;
    std::atomic<bool> cancel{false};
    std::atomic<bool> done{false};                 // the worker posted or parked its result
    std::mutex mu;
    std::unique_ptr<AssetAgesResult> parked;       // the result, when its post failed
};

// Any thread (internally locked): keeps jobs off an index being published.
age::FileGate g_gate;

// UI thread only.
constexpr UINT_PTR kWatchdogTimer = 0x4147;  // 'AG': collects a result whose post failed
uint64_t g_generation = 0;                 // bumped whenever the open index changes
WPARAM g_next_serial = 0;
std::thread g_worker;                      // joinable from launch until its result is handled
std::shared_ptr<Job> g_job;                // the worker's job while g_worker is joinable
std::wstring g_job_path;                   // what it dates, to rerun it after a publish
std::string g_job_revision;
bool g_pending = false;                    // run this when the current job ends
std::wstring g_pending_path;
std::string g_pending_revision;
bool g_stopped = false;                    // stop_asset_ages ran: start nothing more
bool g_refilter = false;                   // an active Era / Seen filter was dropped
AgeState g_state = AgeState::NoIndex;
std::wstring g_unavailable;                // why, for Failed (info panel, status bar)
std::shared_ptr<const castlemist::db::AssetAges> g_ages;
int g_built_revision = -1;
std::vector<castlemist::db::ArchiveRevision> g_revisions;
std::vector<uint32_t> g_new, g_new_reuse;  // bases_added_in(built_revision, false / true)
bool g_era_items_filled = false;           // the Era combo lists the eras (not a placeholder)
bool g_seen_items_filled = false;

void set_combo_items(HWND combo, const std::vector<std::wstring>& items) {
    SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    for (const std::wstring& s : items) SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s.c_str()));
    SendMessageW(combo, CB_SETCURSEL, 0, 0);
}

age::AgeFilter current_filter() {
    age::AgeFilter f;
    if (!g_app || g_state != AgeState::Ready || !g_ages) return f;
    if (g_era_items_filled && IsWindowEnabled(g_app->hwnd_filter_era)) {
        const int sel = static_cast<int>(SendMessageW(g_app->hwnd_filter_era, CB_GETCURSEL, 0, 0));
        f.era = age::era_filter_value(sel, castlemist::db::release_eras().size());
    }
    if (g_seen_items_filled && IsWindowEnabled(g_app->hwnd_filter_seen)) {
        const int sel = static_cast<int>(SendMessageW(g_app->hwnd_filter_seen, CB_GETCURSEL, 0, 0));
        f.seen = age::seen_filter_value(sel);
    }
    return f;
}

// Shows, hides, fills or disables the Era / Seen combos for the current state. A combo
// that becomes usable keeps no stale selection: it starts at "all".
void update_controls() {
    if (!g_app || !g_app->hwnd_filter_era || !g_app->hwnd_filter_seen) return;
    const int show = g_state == AgeState::NoIndex ? SW_HIDE : SW_SHOW;
    ShowWindow(g_app->hwnd_filter_era, show);
    ShowWindow(g_app->hwnd_filter_seen, show);
    const age::AgeControls c = age::age_controls(g_state, g_built_revision);

    if (c.era_enabled) {
        if (!g_era_items_filled)
            set_combo_items(g_app->hwnd_filter_era, age::era_filter_labels(castlemist::db::release_eras()));
        g_era_items_filled = true;
    } else {
        set_combo_items(g_app->hwnd_filter_era, {c.era_placeholder});
        g_era_items_filled = false;
    }
    EnableWindow(g_app->hwnd_filter_era, c.era_enabled ? TRUE : FALSE);

    if (c.seen_enabled) {
        if (!g_seen_items_filled) set_combo_items(g_app->hwnd_filter_seen, age::seen_filter_labels());
        g_seen_items_filled = true;
    } else {
        set_combo_items(g_app->hwnd_filter_seen, {c.seen_placeholder});
        g_seen_items_filled = false;
    }
    EnableWindow(g_app->hwnd_filter_seen, c.seen_enabled ? TRUE : FALSE);
}

// Forgets the installed ages. When an Era / Seen filter was narrowing the list, the list
// must be refiltered without it (refilter_if_dropped): its combos go back to "all" or to
// a placeholder, and a list still narrowed by them would show rows no control explains.
void drop_ages() {
    if (current_filter().active()) g_refilter = true;
    g_ages.reset();
    g_built_revision = -1;
    g_revisions.clear();
    g_new.clear();
    g_new.shrink_to_fit();
    g_new_reuse.clear();
    g_new_reuse.shrink_to_fit();
    if (g_app && g_app->hwnd_list) castlemist::mft::set_age_provider(g_app->hwnd_list, {});
}

// Reapplies the remaining filters (search box, Type / Container / Content) after an age
// filter was dropped. Like every search it selects and opens nothing (apply_filters).
void refilter_if_dropped() {
    if (!g_refilter || !g_app) return;
    g_refilter = false;
    if (g_app->index_loaded || g_app->dat_loaded) apply_filters();
    else if (g_app->hwnd_list) castlemist::mft::set_filter(g_app->hwnd_list, {});
}

void set_failed(const std::wstring& why) {
    g_state = AgeState::Failed;
    g_unavailable = why;
    update_controls();
    if (g_app && g_app->hwnd_status_label) SetWindowTextW(g_app->hwnd_status_label, why.c_str());
}

void cancel_job() {
    if (g_job) g_job->cancel.store(true);
}

void handle_result(std::unique_ptr<AssetAgesResult> result);

void CALLBACK watchdog_tick(HWND hwnd, UINT, UINT_PTR id, DWORD) {
    if (!g_job || !g_worker.joinable()) {
        KillTimer(hwnd, id);
        return;
    }
    if (!g_job->done.load()) return;
    std::unique_ptr<AssetAgesResult> parked;
    {
        std::lock_guard<std::mutex> lock(g_job->mu);
        parked = std::move(g_job->parked);
    }
    if (!parked) return;  // posted: WM_APP_ASSET_AGES_DONE is on its way
    KillTimer(hwnd, id);
    g_worker.join();
    g_job.reset();
    handle_result(std::move(parked));
}

void launch(const std::wstring& index_path, const std::string& expected_revision) {
    if (g_worker.joinable()) g_worker.join();  // only ever a finished one here
    g_job.reset();
    auto job = std::make_shared<Job>();
    job->serial = ++g_next_serial;
    const uint64_t generation = g_generation;
    const HWND notify = g_app->hwnd_main;
    try {
        g_worker = std::thread([job, index_path, expected_revision, generation, notify] {
            std::unique_ptr<AssetAgesResult> result;
            try {
                // Wait out a publish of the index before opening anything (g_gate).
                if (!g_gate.enter_reader(job->cancel)) {
                    result = std::make_unique<AssetAgesResult>();
                    result->index_path = index_path;
                    result->cancelled = true;
                    result->error = "cancelled before reading the index";
                } else {
                    struct Leave {
                        ~Leave() { g_gate.leave_reader(); }
                    } leave;
                    result = std::make_unique<AssetAgesResult>(
                        age::run_asset_age_job(std::filesystem::path(index_path),
                                               static_cast<int64_t>(std::time(nullptr)), expected_revision,
                                               &job->cancel));
                    if (result->ages && !job->cancel.load())
                        result->maps = maps_to_write_down(std::filesystem::path(index_path), expected_revision);
                }
            } catch (...) {
                // Only an allocation can throw here; report nothing rather than crash.
            }
            if (result) {
                result->generation = generation;
                AssetAgesResult* raw = result.release();
                if (!PostMessageW(notify, WM_APP_ASSET_AGES_DONE, job->serial, reinterpret_cast<LPARAM>(raw))) {
                    // The UI thread's queue is full or the window is gone: the watchdog
                    // collects it (and the job frees it when nobody does).
                    std::lock_guard<std::mutex> lock(job->mu);
                    job->parked.reset(raw);
                }
            } else {
                std::lock_guard<std::mutex> lock(job->mu);
                job->parked = std::make_unique<AssetAgesResult>();
                job->parked->generation = generation;
                job->parked->index_path = index_path;
                job->parked->error = "out of memory";
            }
            job->done.store(true);
        });
    } catch (const std::system_error& e) {
        set_failed(L"Release dating unavailable: could not start its worker (" + utf8_to_wide(e.what()) + L").");
        return;
    }
    g_job = std::move(job);
    g_job_path = index_path;
    g_job_revision = expected_revision;
    SetTimer(notify, kWatchdogTimer, 1000, watchdog_tick);
}

// Asks for a job dating @p index_path: now when no worker runs (or it has finished but its
// result was never collected), otherwise when the running one ends.
void request_job(const std::wstring& index_path, const std::string& expected_revision) {
    if (g_worker.joinable() && g_job && g_job->done.load()) {
        // Finished, result posted or parked: it is stale now (the generation moved on).
        g_worker.join();
        g_job.reset();
    }
    if (g_worker.joinable()) {
        // One job at a time: this one starts when the running one reports.
        g_pending = true;
        g_pending_path = index_path;
        g_pending_revision = expected_revision;
        return;
    }
    g_pending = false;
    launch(index_path, expected_revision);
}

// What's new reads the history the job writes, and like the ages it goes with the index.
void tell_whats_new() {
    if (const auto& again = shell::tool_openers().whats_new_again) again();
}

// The worker has ended (joined) and handed over @p result.
void handle_result(std::unique_ptr<AssetAgesResult> result) {
    if (!g_app || g_stopped) return;
    if (g_pending) {
        g_pending = false;
        launch(g_pending_path, g_pending_revision);
        return;  // this result was for an index no longer open, or cancelled for a publish
    }
    if (!result || result->generation != g_generation) return;
    // The same index must still be the open one (generation covers reopen and reject;
    // this covers anything that swapped the file without telling us).
    if (!g_app->index_loaded || castlemist::db::path() != result->index_path) return;

    tell_whats_new();
    const std::wstring status = age::job_status_text(*result);
    if (!result->ages) {
        set_failed(status);
        refresh_entry_info();
        return;
    }
    g_ages = result->ages;
    g_built_revision = result->built_revision;
    g_revisions = std::move(result->revisions);
    g_new = std::move(result->new_in_built);
    g_new_reuse = std::move(result->new_in_built_reuse);
    g_state = AgeState::Ready;
    g_unavailable.clear();
    // The provider owns a reference: the table outlives any reset while a paint is in
    // flight, and the list never sees a dangling pointer.
    castlemist::mft::set_age_provider(g_app->hwnd_list,
                                      [ages = g_ages](uint32_t base_id, castlemist::db::AssetAge& out) {
                                          return ages->get(base_id, out);
                                      });
    update_controls();
    if (g_app->hwnd_status_label) SetWindowTextW(g_app->hwnd_status_label, status.c_str());
    refresh_entry_info();
    write_maps_down(std::filesystem::path(result->index_path), std::move(result->maps), g_app->data_gw2.file_info.file_path, castlemist::db::status().revision,
                    g_revisions.empty() ? static_cast<int64_t>(std::time(nullptr)) : g_revisions.back().observed_at_utc, tell_whats_new);
}

age::AgeLookup lookup() {
    const castlemist::db::AssetAges* ages = g_ages.get();
    return [ages](uint32_t base_id, castlemist::db::AssetAge& out) { return ages && ages->get(base_id, out); };
}

const std::vector<uint32_t>& new_for(const age::AgeFilter& f) {
    return f.seen == age::SeenFilter::NewInLatestWithReuse ? g_new_reuse : g_new;
}

} // namespace

void start_asset_ages(const std::wstring& index_path) {
    if (!g_app || g_stopped) return;
    ++g_generation;  // a job still running for an earlier index is now stale
    cancel_job();
    stop_map_notes();
    drop_ages();
    g_state = AgeState::Building;
    g_unavailable.clear();
    update_controls();
    refilter_if_dropped();
    // The revision the UI matched to the open archive: the job records and builds only a
    // file that still is that revision (asset_age.h, expected_revision).
    request_job(index_path, castlemist::db::status().revision);
    tell_whats_new();
}

void reset_asset_ages(const wchar_t* why_unavailable, bool refilter_now) {
    ++g_generation;
    cancel_job();
    stop_map_notes();
    g_pending = false;
    drop_ages();
    if (why_unavailable == nullptr) {
        g_state = AgeState::NoIndex;
        g_unavailable.clear();
    } else {
        g_state = AgeState::Failed;
        g_unavailable = why_unavailable;
    }
    update_controls();
    if (refilter_now) refilter_if_dropped();
    tell_whats_new();
}

void on_asset_ages_done(WPARAM serial, LPARAM lparam) {
    std::unique_ptr<AssetAgesResult> result(reinterpret_cast<AssetAgesResult*>(lparam));
    // Only the current job's worker is joined: an older job's result (its worker already
    // joined by request_job) is stale and must not block on the running one.
    if (!g_job || g_job->serial != serial) return;
    if (g_worker.joinable()) g_worker.join();  // it posted this and is ending
    g_job.reset();
    if (g_app && g_app->hwnd_main) KillTimer(g_app->hwnd_main, kWatchdogTimer);
    handle_result(std::move(result));
}

bool while_index_stays(const std::atomic<bool>& stop, const std::function<void()>& read) {
    if (!g_gate.enter_reader(stop)) return false;
    struct Leave {
        ~Leave() { g_gate.leave_reader(); }
    } leave;
    read();
    return true;
}

void hold_asset_ages_for_publish() {
    g_gate.begin_publish();
    if (!g_job || g_job->done.load()) return;
    // Cancel it between its steps; dating the same index again waits at the gate until
    // the publish is over (a reject of that index during the publish drops the rerun).
    cancel_job();
    if (!g_pending && !g_stopped) {
        g_pending = true;
        g_pending_path = g_job_path;
        g_pending_revision = g_job_revision;
    }
}

bool wait_asset_ages_off_index(const std::atomic<bool>* cancel) {
    // A record or build in progress finishes its step first (seconds on a full index).
    return g_gate.wait_no_readers(cancel, 60000);
}

void release_asset_ages_hold() { g_gate.end_publish(); }

void stop_asset_ages() {
    g_stopped = true;
    g_pending = false;
    ++g_generation;
    cancel_job();
    stop_map_notes();
    if (g_app && g_app->hwnd_main) KillTimer(g_app->hwnd_main, kWatchdogTimer);
    if (g_worker.joinable() && g_job) {
        // Cancelled, it stops after its current step. Wait briefly so a quick one is joined
        // here; a longer one is joined by finish_asset_ages_on_shutdown after the window
        // is gone (its post then fails and the job frees the result).
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
        while (!g_job->done.load() && std::chrono::steady_clock::now() < until)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        if (g_job->done.load()) {
            g_worker.join();
            g_job.reset();
        }
    }
    if (g_app && g_app->hwnd_main) drain_posted<AssetAgesResult>(g_app->hwnd_main, WM_APP_ASSET_AGES_DONE);
    drop_ages();
    g_refilter = false;  // the window is going: nothing to refilter
}

void finish_asset_ages_on_shutdown() {
    g_stopped = true;
    g_pending = false;
    cancel_job();
    if (g_worker.joinable()) g_worker.join();
    g_job.reset();
    finish_map_notes();
}

bool age_filter_active() { return current_filter().active(); }

std::vector<uint32_t> narrow_by_age_filter(const std::vector<uint32_t>& ids, bool all_rows) {
    const age::AgeFilter f = current_filter();
    if (!f.active() || !g_ages) return ids;
    std::vector<uint32_t> every;
    if (all_rows) {
        const auto& list = g_app->data_gw2.mft_base_id_data_list;
        every.reserve(list.size());
        for (const MftBaseIdData& e : list) every.push_back(e.base_id);
    }
    return age::filter_by_age(all_rows ? every : ids, f, lookup(), new_for(f));
}

std::vector<uint32_t> query_with_age_filter(const age::RowQuery& query, int cap) {
    const age::AgeFilter f = current_filter();
    return age::query_then_filter_by_age(query, cap, f, lookup(), new_for(f));
}

std::wstring asset_age_text(uint32_t mft_index) {
    if (!g_app || !g_app->index_loaded || g_state == AgeState::NoIndex) return {};
    // Only an archive entry: a loose file or an NPC dialog's model comes with UINT32_MAX.
    if (mft_index >= g_app->data_gw2.mft_data_list.size()) return {};
    castlemist::db::AssetAge a;
    switch (g_state) {
    case AgeState::Building:
        return age::details_text(false, a, {}, {}, -1, L"Working it out in the background...");
    case AgeState::Failed:
        return age::details_text(false, a, {}, {}, -1, g_unavailable.empty() ? L"Unavailable." : g_unavailable);
    case AgeState::Ready: {
        const bool have = g_ages && g_ages->get(mft_index + 1, a);  // baseId == mft index + 1
        return age::details_text(have, a, castlemist::db::release_eras(), g_revisions, g_built_revision, {});
    }
    default:
        return {};
    }
}

void clear_age_filters() {
    if (!g_app) return;
    for (HWND combo : {g_app->hwnd_filter_era, g_app->hwnd_filter_seen})
        if (combo) SendMessageW(combo, CB_SETCURSEL, 0, 0);
}

} // namespace castlemist::ui
