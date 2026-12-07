/// @file
/// @brief File > Build Index DB: what the status bar, the close prompt and the result
///        messages say at each point of a build.

#pragma once

#include "castlemist/db/index_builder.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <string>

namespace castlemist::ui {

/// The latest progress the build worker reported. The worker stores it; the window reads
/// it when the progress message arrives, so every phase reaches the status bar.
void set_index_progress(const castlemist::db::BuildProgress& p);
castlemist::db::BuildProgress index_progress();

/// The status-bar text for @p p: what the build is doing, with a count where there is one.
std::wstring index_progress_text(const castlemist::db::BuildProgress& p);

/// The question WM_CLOSE asks while a build or a publication of @p db_path is running in
/// @p phase. Yes requests cancellation and waits for a safe point.
std::wstring index_close_question(castlemist::db::BuildPhase phase, const std::wstring& db_path);

/// Startup offer for a completed working index at a missing destination.
std::wstring index_publish_offer(const castlemist::db::PendingIndex& pending, const std::wstring& db_path);

// ---- the running build (file_ops.cpp)

/// The worker or its UI completion owns the index operation.
bool index_build_progress_is_current(WPARAM job_id);
/// Keeps the window alive until an accepted cancellation reaches a safe point.
bool defer_close_for_index(HWND hwnd);
/// Joins a worker on message-loop exit, including unexpected exit paths.
void finish_index_worker_on_shutdown();
/// Performs the early startup recovery check on a worker, then loads the index on the UI thread.
bool offer_pending_index_publish(HWND hwnd);

} // namespace castlemist::ui
