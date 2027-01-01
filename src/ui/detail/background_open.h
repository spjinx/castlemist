/// @file
/// @brief Opening Gw2.dat and its index without holding the window still.
///
/// Reading the two takes some three seconds. In the browser shell a thread of its own reads
/// them, and the window's thread only puts the finished result in place
/// (WM_APP_BACKGROUND_READ). The classic window reads them at once, as it always did.
/// Everything here is called on the window's thread.

#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <functional>
#include <string>

namespace castlemist::ui {

/// Runs @p read on a thread, then @p finish on the window's (never when @p hwnd closes
/// first). @p read must return early once its flag is set; what it throws is dropped, so it
/// keeps its own errors for @p finish.
void read_in_background(HWND hwnd, std::function<void(const std::atomic<bool>& stop)> read, std::function<void()> finish);
/// WM_APP_BACKGROUND_READ: runs that read's finish.
void on_background_read(WPARAM id);
/// Waits for every read under way and finishes it now: for work that needs its result, or
/// the index file closed.
void settle_background_reads();
/// WM_DESTROY: stops the reads and waits for them; none finishes.
void stop_background_reads();

/// load_dat_path() with the reading in the background. @p then hears whether this archive is
/// the open one: not when it cannot be read, or when another was opened meanwhile.
void start_load_dat(HWND hwnd, std::wstring path, std::function<void(bool ok)> then);
/// finish_open_index(hwnd, silent) for the index just opened, with the reading in the
/// background. @p then runs once it is in place, refused, or gone.
void start_open_index(HWND hwnd, bool silent, std::function<void()> then);
/// An index is open and may answer, but the window's own columns are still being read.
bool index_opening();

// An index belongs to an archive when it is a complete build of exactly that revision. One that
// does not is closed as soon as another archive is open (on_archive_installed), and the one that
// does is opened here: whoever opens an archive, or ends a job that kept the index closed, asks.

/// Opens the index of the open archive when none is open: one that was in use since the start, the
/// one just closed, or one of the places the start looks in. Does nothing before the start has
/// looked for one, while an index is being built or held (hold_index), and when none fits.
void open_index_of_archive(HWND hwnd);
/// Another program replaces the index file: it stays closed until this is taken back.
void hold_index(bool on);

/// Tells every open tool that another archive is open, or that its index came or went. The tools
/// with a ToolWorker hear it from ToolWorker::on_archive; the Map Window and the Texture Gallery
/// come back here.
void tell_archive_now();

} // namespace castlemist::ui
