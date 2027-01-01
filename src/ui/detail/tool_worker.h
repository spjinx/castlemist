/// @file
/// @brief A tool window's background work: one worker thread with its own handle
///        on the archive, threads of their own for the network, and a hidden
///        window that brings every result back to the UI thread.
///
/// The Character Ripper's and the NPC catalogue's shell versions compose their
/// previews and run their exports here, so neither ever blocks its window.
///
///   - post(): a job for the worker thread. Jobs run one after another; a job
///     posted with a key replaces a queued job of the same key that has not
///     started (the newest preview wins). The job gets the worker's own Gw2Dat
///     for the archive path given (opened once, kept; null when it cannot be
///     opened) and returns what to do with its result on the UI thread.
///   - run(): a task on a thread of its own (a fetch from the network, a
///     catalogue build), delivered the same way.
///
/// Results are delivered in the order they finish, never after the ToolWorker is
/// gone: what is still queued or in flight then is dropped (its Done is destroyed
/// unrun, on whichever thread holds it). So a Done must not own anything that
/// has to be released on the UI thread, and a job that holds the shared content
/// map (acquire_content_map_reader) releases it itself, on its own thread.

#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

struct Gw2Dat;

namespace castlemist::ui {

/// What is open now. Either number is another one after a change; 0: there is none.
struct ArchiveNow {
    uint64_t archive = 0;   ///< archive_generation(): also moves when the same file is opened again
    uint64_t index = 0;     ///< the index in use
    bool operator==(const ArchiveNow&) const = default;
};
ArchiveNow archive_now();

class ToolWorker {
public:
    using Done = std::function<void()>;            ///< runs on the UI thread
    using Job = std::function<Done(Gw2Dat* dat)>;  ///< runs on the worker thread
    using Task = std::function<Done()>;            ///< runs on a thread of its own

    ToolWorker();
    ~ToolWorker();
    ToolWorker(const ToolWorker&) = delete;
    ToolWorker& operator=(const ToolWorker&) = delete;

    /// Queues @p job. @p key 0: always runs. Otherwise it replaces a queued job of
    /// the same key. @p dat_path: the archive the job reads ("" for none).
    void post(int key, std::string dat_path, Job job);
    void run(Task task);

    /// Brings a call from any thread to the UI thread, for work that has a thread of its own. It can outlive the
    /// ToolWorker, and does nothing then.
    std::function<void(Done)> poster() const;

    /// The hidden window: content-map builds notify it (WM_APP_CMAP_DONE) and its
    /// timers are the tool's debounce timers.
    HWND window() const;
    void set_timer(UINT_PTR id, UINT ms);
    void kill_timer(UINT_PTR id);
    std::function<void()> on_content_map;       ///< a content-map build finished
    std::function<void(UINT_PTR)> on_timer;     ///< a set_timer timer fired (it is killed first: one shot)
    /// Another archive is open, or the same file in another state (@p another), or its index came or
    /// went. An open tool shows the archive that is open now: it reads again here, unless it looks
    /// at archive_generation() itself, and keeps what the user chose where that is still there.
    std::function<void(bool another)> on_archive;
    /// Has every ToolWorker look at archive_now(), each in a message of its own.
    static void tell_archive();

    /// Jobs and tasks queued or running.
    int pending() const;
    /// Wait for queued and running work, without pumping UI callbacks.
    void wait_idle();

private:
    struct State;
    static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    void deliver();
    std::shared_ptr<State> state_;
    HWND hwnd_ = nullptr;
    ArchiveNow seen_;
};

} // namespace castlemist::ui
