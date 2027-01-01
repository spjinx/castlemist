/// @file
/// @brief One tick per screen refresh (castlemist/ui/frame_pacer.h).

#include "castlemist/ui/frame_pacer.h"

#include <commctrl.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>

namespace castlemist::ui {

struct FrameTicker::Core {
    uint64_t id = 0;
    std::function<void()> tick;
    bool started = false;
    int skipped = 0;
    // Under Shared::m:
    HWND window = nullptr;
    bool on = false, quit = false;
    bool posted = false;   ///< a tick is under way
};

namespace {

using Microsoft::WRL::ComPtr;
constexpr UINT kTick = WM_APP + 1;
constexpr int kUnseenMs = 200;   // between the ticks of a hidden window
constexpr int kMostSkipped = 3;
constexpr UINT_PTR kPaintPace = 0x46504350;   // the subclass, and its timer
constexpr UINT kPaintPaceMs = 15;

double now_ms() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Never destroyed: a ticker's thread may still be waiting for the screen when the program ends.
struct Shared {
    std::mutex m;
    std::condition_variable cv;
    FrameRest rest;
};
Shared& shared() {
    static Shared* s = new Shared;
    return *s;
}

/// The screen a window is on: its refresh, and a sleep finer than Sleep()'s.
class Screen {
public:
    Screen()
        : timer_(CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, TIMER_ALL_ACCESS)) {}
    ~Screen() {
        if (timer_) CloseHandle(timer_);
    }

    void sleep(double ms) {
        if (!(ms > 0)) return;
        LARGE_INTEGER due;
        due.QuadPart = -static_cast<LONGLONG>(ms * 10000.0);   // relative, in 100 ns
        if (timer_ && due.QuadPart < 0 && SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer_, 1000);
        else Sleep(static_cast<DWORD>(ms) + 1);
    }

    /// Returns at the next refresh of the screen @p window is on.
    void wait(HWND window) {
        const HMONITOR here = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
        if (here != monitor_ || now_ms() - looked_ > 1000) look(here);
        const bool asked = output_ && SUCCEEDED(output_->WaitForVBlank());
        if (!asked) output_.Reset();   // looked for again within a second
        const double now = now_ms(), more = refresh_wait_ms(now, last_, period_, asked);
        sleep(more);
        last_ = now + more;
    }

private:
    // The rate and the outputs change with the display settings, on the same HMONITOR too.
    void look(HMONITOR monitor) {
        looked_ = now_ms();
        MONITORINFOEXW info{};
        info.cbSize = sizeof info;
        DEVMODEW mode{};
        mode.dmSize = sizeof mode;
        if (GetMonitorInfoW(monitor, &info) && EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode))
            period_ = 1000.0 / (mode.dmDisplayFrequency > 1 ? mode.dmDisplayFrequency : 60);   // 0 and 1: "the default"
        if (monitor == monitor_ && output_ && factory_ && factory_->IsCurrent()) return;
        monitor_ = monitor;
        output_.Reset();
        if ((!factory_ || !factory_->IsCurrent()) && FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory_.ReleaseAndGetAddressOf())))) return;
        ComPtr<IDXGIAdapter1> adapter;
        for (UINT a = 0; factory_->EnumAdapters1(a, adapter.ReleaseAndGetAddressOf()) == S_OK; ++a) {
            ComPtr<IDXGIOutput> output;
            for (UINT o = 0; adapter->EnumOutputs(o, output.ReleaseAndGetAddressOf()) == S_OK; ++o) {
                DXGI_OUTPUT_DESC d{};
                if (FAILED(output->GetDesc(&d)) || d.Monitor != monitor) continue;
                output_ = output;
                return;
            }
        }
    }

    HANDLE timer_;
    HMONITOR monitor_ = nullptr;
    ComPtr<IDXGIFactory1> factory_;
    ComPtr<IDXGIOutput> output_;
    double period_ = 1000.0 / 60, last_ = -1e18, looked_ = -1e18;
};

// Tickers by id: a posted tick may outlive its ticker.
std::map<uint64_t, std::shared_ptr<void>>& tickers() {
    static thread_local std::map<uint64_t, std::shared_ptr<void>> all;
    return all;
}

} // namespace

double refresh_wait_ms(double now, double last, double period, bool asked) {
    if (asked && now - last >= period * 0.5) return 0;
    return std::clamp(last + period - now, 0.0, period);
}

void drawing_begins() {
    std::lock_guard<std::mutex> l(shared().m);
    shared().rest.begin();
}

void drawing_ends() {
    {
        std::lock_guard<std::mutex> l(shared().m);
        shared().rest.end(now_ms());
    }
    shared().cv.notify_all();
}

namespace {

template <class Core>
void run_thread(std::shared_ptr<Core> c, HWND inbox) {
    Shared& s = shared();
    Screen screen;
    std::unique_lock<std::mutex> l(s.m);
    for (;;) {
        s.cv.wait(l, [&] { return c->quit || c->on; });
        if (c->quit) return;
        const HWND window = c->window;
        l.unlock();
        const bool seen = IsWindowVisible(window) && !IsIconic(GetAncestor(window, GA_ROOT));
        if (seen) screen.wait(window);
        l.lock();
        if (!seen) s.cv.wait_for(l, std::chrono::milliseconds(kUnseenMs), [&] { return c->quit || !c->on; });
        // The window's thread first: it has taken the last tick, nothing is being drawn or painted, and it has had its rest.
        const uint64_t paints = s.rest.paints();
        while (c->on && !c->quit) {
            if (c->posted || s.rest.held(paints)) {
                s.cv.wait(l);
                continue;
            }
            const double left = s.rest.left(now_ms(), paints);
            if (left <= 0) break;
            l.unlock();
            screen.sleep(left);
            l.lock();
        }
        if (!c->on || c->quit) continue;
        c->posted = PostMessageW(inbox, kTick, static_cast<WPARAM>(c->id), 0) != FALSE;
        if (!c->posted) s.cv.wait_for(l, std::chrono::milliseconds(kUnseenMs));   // a full queue
    }
}

} // namespace

namespace {

LRESULT CALLBACK paint_proc(HWND h, UINT msg, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR) {
    if (msg == WM_TIMER && w == kPaintPace) {
        KillTimer(h, kPaintPace);
        RedrawWindow(h, nullptr, nullptr, RDW_INTERNALPAINT);
        return 0;
    }
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(h, paint_proc, id);
    if (msg == WM_PAINT) {
        const std::lock_guard<std::mutex> lock(shared().m);
        shared().rest.paint_begin();
    }
    const LRESULT result = DefSubclassProc(h, msg, w, l);
    if (msg == WM_PAINT) {
        {
            const std::lock_guard<std::mutex> lock(shared().m);
            shared().rest.paint_end(now_ms());
        }
        shared().cv.notify_all();
    }
    MSG next;
    if (msg != WM_PAINT || !IsWindow(h) || !PeekMessageW(&next, h, WM_PAINT, WM_PAINT, PM_REMOVE | PM_NOYIELD)) return result;
    if (next.message == WM_QUIT) PostQuitMessage(static_cast<int>(next.wParam));   // no filter holds it back
    else SetTimer(h, kPaintPace, kPaintPaceMs, nullptr);
    return result;
}

} // namespace

void pace_paints(HWND window) { SetWindowSubclass(window, paint_proc, kPaintPace, 0); }

FrameTicker::FrameTicker(std::function<void()> tick) : core_(std::make_shared<Core>()) {
    static uint64_t last_id = 0;
    core_->id = ++last_id;
    core_->tick = std::move(tick);
    tickers()[core_->id] = core_;
}

FrameTicker::~FrameTicker() {
    tickers().erase(core_->id);
    {
        std::lock_guard<std::mutex> l(shared().m);
        core_->quit = true;
    }
    shared().cv.notify_all();   // its thread ends by itself, at the next refresh at the latest
}

bool FrameTicker::running() const { return core_->on; }   // only this thread writes it

void FrameTicker::stop() {
    if (!core_->on) return;
    {
        std::lock_guard<std::mutex> l(shared().m);
        core_->on = false;
    }
    shared().cv.notify_all();
}

void FrameTicker::run(HWND window) {
    if (!window) return stop();
    if (core_->on && core_->window == window) return;
    if (!core_->started) {
        static thread_local HWND inbox = nullptr;
        if (!inbox) {
            WNDCLASSW wc{};
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.lpszClassName = L"CastlemistFrameTicks";
            wc.lpfnWndProc = [](HWND h, UINT msg, WPARAM w, LPARAM l) -> LRESULT {
                if (msg != kTick) return DefWindowProcW(h, msg, w, l);
                const auto it = tickers().find(static_cast<uint64_t>(w));
                if (it == tickers().end()) return 0;
                const std::shared_ptr<Core> c = std::static_pointer_cast<Core>(it->second);   // the tick may drop its ticker
                // A key or a click that waits goes first: with slow frames each would wait for one more.
                const bool typed = HIWORD(GetQueueStatus(QS_KEY | QS_MOUSEBUTTON)) != 0 && c->skipped < kMostSkipped;
                c->skipped = typed ? c->skipped + 1 : 0;
                {   // before the tick, which may open a dialog and come back much later
                    std::lock_guard<std::mutex> lock(shared().m);
                    c->posted = false;
                }
                shared().cv.notify_all();
                if (c->on && !typed) c->tick();
                return 0;
            };
            RegisterClassW(&wc);
            inbox = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
        }
        if (!inbox) return;
        core_->started = true;
        std::thread([c = core_, to = inbox] { run_thread(c, to); }).detach();
    }
    {
        std::lock_guard<std::mutex> l(shared().m);
        core_->window = window;
        core_->on = true;
    }
    shared().cv.notify_all();
}

} // namespace castlemist::ui
