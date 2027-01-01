/// @file
/// @brief File > Build Index DB: what the status bar, the close prompt and the result
///        messages say at each point of a build.

#pragma once

#include "castlemist/db/index_builder.h"
#include "castlemist/ui/shell_bridge.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>
#include <string>

namespace castlemist::ui {

/// The latest progress the build worker reported. The worker stores it; the window reads
/// it when the progress message arrives, so every phase reaches the status bar.
void set_index_progress(const castlemist::db::BuildProgress& p);
castlemist::db::BuildProgress index_progress();

/// How far a build is and how long it still takes, from what it reports. Give it every report
/// in turn, with a clock in seconds. The steps after the reading take about as long as those
/// before it (both go over every row of the index), so they are known before they start.
class IndexClock {
public:
    void start(double now);
    void heard(const castlemist::db::BuildProgress& p, double now);
    /// 0 to 1 of the whole time, never less than it was; below 0 while it cannot be told.
    float part() const { return part_; }
    /// Below 0 while it cannot be told.
    double seconds_left() const { return left_; }

private:
    castlemist::db::BuildPhase phase_ = castlemist::db::BuildPhase::LoadingMft;
    double start_ = 0, phase_start_ = 0;
    double before_ = 0;   // what the steps before the reading took
    float part_ = -1;
    double left_ = -1;
};

/// "about 3 minutes left" for @p seconds.
std::wstring time_left_text(double seconds);

/// The status-bar text for @p p: how far the build is and the time left, once @p clock can
/// tell. @p update: it is the open index that is being made anew. @p menu_hint: say how to
/// stop it (the classic window has no button for it).
std::wstring index_progress_text(const castlemist::db::BuildProgress& p, const IndexClock& clock, bool update,
                                 bool menu_hint);

// ---- updating the open index in its own place

/// Why the index file @p path cannot be replaced where it is, as a sentence for the save
/// window that then asks for another place; empty when it can. Tries to write a file there.
std::wstring index_place_trouble(const std::wstring& path);
/// What to tell when an update needs @p need bytes and its drive has @p free; empty: enough.
std::wstring index_room_trouble(const std::wstring& path, uint64_t need, uint64_t free);

/// The question WM_CLOSE asks while a build or a publication of @p db_path is running in
/// @p phase. Yes requests cancellation and waits for a safe point.
std::wstring index_close_question(castlemist::db::BuildPhase phase, const std::wstring& db_path);

/// Startup offer for a completed working index at a missing destination.
std::wstring index_publish_offer(const castlemist::db::PendingIndex& pending, const std::wstring& db_path);

// ---- the running build (file_ops.cpp)

/// A build or its last steps are going on: File > Build Index DB would cancel it.
bool index_job_running();
/// What the status bar shows of the running job.
shell::IndexBuildState index_build_state();
/// The worker or its UI completion owns the index operation.
bool index_build_progress_is_current(WPARAM job_id);
/// The job's latest progress goes to the status line and the shell (UI thread).
void on_index_progress(WPARAM job_id);
/// The new index is complete and takes the open one's place next: closes the open one. The
/// lists keep what they show; it is opened again when the job ends, however it ends.
void on_index_release(WPARAM job_id);
/// Keeps the window alive until an accepted cancellation reaches a safe point.
bool defer_close_for_index(HWND hwnd);
/// Joins a worker on message-loop exit, including unexpected exit paths.
void finish_index_worker_on_shutdown();
/// Performs the early startup recovery check on a worker, then loads the index on the UI thread.
bool offer_pending_index_publish(HWND hwnd);

} // namespace castlemist::ui
