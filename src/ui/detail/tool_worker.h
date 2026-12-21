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

#include <functional>
#include <memory>
#include <string>

struct Gw2Dat;

namespace castlemist::ui {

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

    /// The hidden window: content-map builds notify it (WM_APP_CMAP_DONE) and its
    /// timers are the tool's debounce timers.
    HWND window() const;
    void set_timer(UINT_PTR id, UINT ms);
    void kill_timer(UINT_PTR id);
    std::function<void()> on_content_map;       ///< a content-map build finished
    std::function<void(UINT_PTR)> on_timer;     ///< a set_timer timer fired (it is killed first: one shot)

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
};

} // namespace castlemist::ui
