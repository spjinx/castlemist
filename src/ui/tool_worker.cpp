/// @file
/// @brief A tool window's background work (detail/tool_worker.h).

#include "detail/tool_worker.h"

#include "detail/app_state.h"

#include "castlemist/db/index_db.h"

#include <condition_variable>
#include <deque>
#include <exception>
#include <mutex>
#include <thread>
#include <vector>

namespace castlemist::ui {
namespace {

std::mutex g_windows_lock;   // a test makes them on threads of its own
std::vector<HWND> g_windows;

constexpr UINT WM_APP_TOOL_DONE = WM_APP + 60;   // results wait in State::done
constexpr UINT WM_APP_TOOL_ARCHIVE = WM_APP + 61;   // ToolWorker::tell_archive()
const wchar_t* const kWorkerClass = L"Gw2ToolWorkerWnd";

} // namespace

ArchiveNow archive_now() {
    return {archive_generation(), g_app && g_app->index_loaded ? castlemist::db::connection_state().connection : 0};
}

struct ToolWorker::State {
    struct Item {
        int key = 0;
        std::string dat_path;
        uint64_t opened = 0;   // archive_generation(): the same path can be another state of the file
        Job job;
    };
    std::mutex m;
    std::condition_variable cv;
    std::condition_variable idle;
    std::deque<Item> queue;
    std::deque<Done> done;
    HWND wnd = nullptr;   // null once the ToolWorker is gone
    bool quit = false;
    int active = 0;       // jobs running + tasks running

    // A finished job or task: its Done waits for the UI thread, unless nobody is left to run it.
    void finish(Done d) {
        std::lock_guard<std::mutex> lock(m);
        --active;
        if (!active && queue.empty()) idle.notify_all();
        if (!wnd) return;   // d is destroyed here, unrun
        if (d) done.push_back(std::move(d));
        PostMessageW(wnd, WM_APP_TOOL_DONE, 0, 0);   // also when d is empty: pending() changed
    }
};

ToolWorker::ToolWorker() : state_(std::make_shared<State>()) {
    static bool registered = false;
    const HINSTANCE inst = g_hinstance ? g_hinstance : GetModuleHandleW(nullptr);
    if (!registered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = proc;
        wc.hInstance = inst;
        wc.lpszClassName = kWorkerClass;
        RegisterClassW(&wc);
        registered = true;
    }
    hwnd_ = CreateWindowExW(0, kWorkerClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, inst, this);
    state_->wnd = hwnd_;
    seen_ = archive_now();
    if (hwnd_) {
        const std::lock_guard<std::mutex> lock(g_windows_lock);
        g_windows.push_back(hwnd_);
    }
    std::thread([st = state_] {
        Gw2Dat dat;
        std::string open_path;
        uint64_t opened = 0;
        bool open = false;
        for (;;) {
            State::Item item;
            {
                std::unique_lock<std::mutex> lock(st->m);
                st->cv.wait(lock, [&] { return st->quit || !st->queue.empty(); });
                if (st->quit) return;
                item = std::move(st->queue.front());
                st->queue.pop_front();
                ++st->active;
            }
            Done d;
            try {
                if (!item.dat_path.empty() && (!open || open_path != item.dat_path || opened != item.opened)) {
                    open = false;
                    dat = Gw2Dat{};
                    load_dat_file(dat, item.dat_path);
                    open_path = item.dat_path;
                    opened = item.opened;
                    open = true;
                }
            } catch (const std::exception&) {
                open = false;
            }
            try {
                d = item.job(open && !item.dat_path.empty() ? &dat : nullptr);
            } catch (const std::exception&) {
                d = nullptr;   // a job reports its own failures; one that throws has nothing to say
            }
            st->finish(std::move(d));
        }
    }).detach();
}

ToolWorker::~ToolWorker() {
    {
        std::lock_guard<std::mutex> lock(state_->m);
        state_->quit = true;
        state_->wnd = nullptr;
        state_->queue.clear();
        state_->done.clear();
    }
    state_->cv.notify_all();
    if (hwnd_) {
        {
            const std::lock_guard<std::mutex> lock(g_windows_lock);
            std::erase(g_windows, hwnd_);
        }
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        DestroyWindow(hwnd_);
    }
}

void ToolWorker::post(int key, std::string dat_path, Job job) {
    {
        std::lock_guard<std::mutex> lock(state_->m);
        if (key != 0)
            for (auto it = state_->queue.begin(); it != state_->queue.end();)
                it = it->key == key ? state_->queue.erase(it) : it + 1;
        state_->queue.push_back(State::Item{key, std::move(dat_path), archive_generation(), std::move(job)});
    }
    state_->cv.notify_one();
}

void ToolWorker::run(Task task) {
    {
        std::lock_guard<std::mutex> lock(state_->m);
        ++state_->active;
    }
    std::thread([st = state_, task = std::move(task)] {
        Done d;
        try {
            d = task();
        } catch (const std::exception&) {
            d = nullptr;
        }
        st->finish(std::move(d));
    }).detach();
}

std::function<void(ToolWorker::Done)> ToolWorker::poster() const {
    return [st = state_](Done d) {
        std::lock_guard<std::mutex> lock(st->m);
        if (!st->wnd || !d) return;
        st->done.push_back(std::move(d));
        PostMessageW(st->wnd, WM_APP_TOOL_DONE, 0, 0);
    };
}

HWND ToolWorker::window() const { return hwnd_; }

void ToolWorker::tell_archive() {
    const std::lock_guard<std::mutex> lock(g_windows_lock);
    for (const HWND w : g_windows) PostMessageW(w, WM_APP_TOOL_ARCHIVE, 0, 0);
}

void ToolWorker::set_timer(UINT_PTR id, UINT ms) {
    if (hwnd_) SetTimer(hwnd_, id, ms, nullptr);
}

void ToolWorker::kill_timer(UINT_PTR id) {
    if (hwnd_) KillTimer(hwnd_, id);
}

int ToolWorker::pending() const {
    std::lock_guard<std::mutex> lock(state_->m);
    return static_cast<int>(state_->queue.size()) + state_->active;
}

void ToolWorker::wait_idle() {
    std::unique_lock<std::mutex> lock(state_->m);
    state_->idle.wait(lock, [&] { return !state_->active && state_->queue.empty(); });
}

// One result at a time, each outside the lock: a Done may post new work, and may
// even close the tool (the State outlives it; `wnd` then says stop).
void ToolWorker::deliver() {
    const std::shared_ptr<State> st = state_;
    const HWND self = hwnd_;
    for (;;) {
        Done d;
        {
            std::lock_guard<std::mutex> lock(st->m);
            if (st->wnd != self || st->done.empty()) return;
            d = std::move(st->done.front());
            st->done.pop_front();
        }
        d();
    }
}

LRESULT CALLBACK ToolWorker::proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
    auto* self = reinterpret_cast<ToolWorker*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) return DefWindowProcW(hwnd, msg, wparam, lparam);
    switch (msg) {
    case WM_APP_TOOL_DONE:
        self->deliver();
        return 0;
    case WM_APP_CMAP_DONE:
        if (self->on_content_map) self->on_content_map();
        return 0;
    case WM_APP_TOOL_ARCHIVE: {
        const ArchiveNow now = archive_now(), was = std::exchange(self->seen_, now);
        if (now != was && self->on_archive) self->on_archive(now.archive != was.archive);
        return 0;
    }
    case WM_TIMER:
        KillTimer(hwnd, wparam);
        if (self->on_timer) self->on_timer(wparam);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

} // namespace castlemist::ui
