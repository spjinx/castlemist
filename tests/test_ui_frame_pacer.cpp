/// @file
/// @brief The frame pacer (castlemist/ui/frame_pacer.h): one tick per screen refresh, none that
///        nobody sees, and room for everything else, a dialog above all.

#include "test_framework.h"

#include "castlemist/ui/frame_meter.h"
#include "castlemist/ui/frame_pacer.h"

#include <commdlg.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <memory>
#include <string_view>
#include <thread>

namespace {

namespace ui = castlemist::ui;
using Clock = std::chrono::steady_clock;

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

void pump(DWORD ms) {
    const auto from = Clock::now();
    MSG m;
    while (ms_since(from) < ms) {
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 5, QS_ALLINPUT);
        while (ms_since(from) < ms && PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
    }
}

// A window beside every screen whose picture takes `cost` ms and always wants the next one.
struct Busy {
    HWND window = nullptr;
    DWORD cost;
    int frames = 0;
    ui::FrameTicker ticker{[this] { InvalidateRect(window, nullptr, FALSE); }};

    explicit Busy(DWORD cost_ms) : cost(cost_ms) {
        WNDCLASSW wc{};
        wc.lpszClassName = L"CmPacerTest";
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpfnWndProc = [](HWND h, UINT msg, WPARAM w, LPARAM l) -> LRESULT {
            auto* self = reinterpret_cast<Busy*>(GetWindowLongPtrW(h, GWLP_USERDATA));
            if (msg == WM_TIMER) return InvalidateRect(h, nullptr, FALSE), 0;
            if (msg != WM_PAINT || !self) return DefWindowProcW(h, msg, w, l);
            PAINTSTRUCT ps;
            BeginPaint(h, &ps);
            {
                ui::FrameMeter meter(ui::MeteredView::Surface);
                const auto from = Clock::now();
                while (ms_since(from) < self->cost) {}
            }
            EndPaint(h, &ps);
            ++self->frames;
            return 0;
        };
        RegisterClassW(&wc);
        window = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP, -20000, -20000, 200, 200, nullptr,
                                 nullptr, wc.hInstance, nullptr);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        ShowWindow(window, SW_SHOWNOACTIVATE);
    }
    ~Busy() { DestroyWindow(window); }
};

int screen_rate(HWND window) {
    MONITORINFOEXW info{};
    info.cbSize = sizeof info;
    DEVMODEW mode{};
    mode.dmSize = sizeof mode;
    GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &info);
    EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode);
    return mode.dmDisplayFrequency > 1 ? static_cast<int>(mode.dmDisplayFrequency) : 60;
}

enum class Dialog { Colour, Message };

// Opens a dialog of this thread; how many ms until it showed, -1 when it had not after @p limit_ms. It is closed either way.
int dialog_shows_after(Dialog kind, HWND owner, int limit_ms) {
    const DWORD thread = GetCurrentThreadId();
    std::atomic<int> shown{-1};
    std::thread watch([&] {
        const auto from = Clock::now();
        HWND dialog = nullptr;
        const auto find = [&] {
            EnumThreadWindows(thread, [](HWND h, LPARAM out) -> BOOL {
                wchar_t name[16] = L"";
                GetClassNameW(h, name, 16);
                if (std::wstring_view(name) != L"#32770") return TRUE;
                *reinterpret_cast<HWND*>(out) = h;
                return FALSE;
            }, reinterpret_cast<LPARAM>(&dialog));
        };
        while (ms_since(from) < limit_ms && shown < 0) {
            find();
            if (dialog && IsWindowVisible(dialog)) shown = static_cast<int>(ms_since(from));
            Sleep(2);
        }
        while (!dialog) {
            find();
            Sleep(2);
        }
        PostMessageW(dialog, WM_COMMAND, IDCANCEL, 0);
    });
    if (kind == Dialog::Colour) {
        COLORREF custom[16] = {};
        CHOOSECOLORW cc{};
        cc.lStructSize = sizeof cc;
        cc.hwndOwner = owner;
        cc.lpCustColors = custom;
        cc.Flags = CC_FULLOPEN | CC_RGBINIT | CC_ENABLEHOOK;
        cc.lpfnHook = [](HWND h, UINT msg, WPARAM, LPARAM) -> UINT_PTR {   // beside every screen, as its owner
            if (msg == WM_INITDIALOG) SetWindowPos(h, nullptr, -20000, -20000, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        };
        ChooseColorW(&cc);
    } else {
        const HHOOK hook = SetWindowsHookExW(WH_CBT, [](int code, WPARAM w, LPARAM l) -> LRESULT {
            if (code == HCBT_CREATEWND) {
                CREATESTRUCTW* c = reinterpret_cast<CBT_CREATEWNDW*>(l)->lpcs;
                if (!(c->style & WS_CHILD)) c->x = c->y = -20000;
            }
            return CallNextHookEx(nullptr, code, w, l);
        }, nullptr, thread);
        MessageBoxW(owner, L"A test", L"castlemist", MB_OKCANCEL);
        UnhookWindowsHookEx(hook);
    }
    watch.join();
    return shown;
}

} // namespace

CM_TEST(frame_pacer, a_rest_follows_every_frame) {
    ui::FrameRest r;
    CHECK(!r.drawing());
    CHECK_EQ(r.left(100.0, 0), 0.0);
    r.begin();
    r.begin();   // two views
    r.end(110.0);
    CHECK(r.drawing());
    r.end(120.0);
    CHECK(!r.drawing());
    CHECK_EQ(r.left(120.0, 0), ui::FrameRest::kRestMs);
    CHECK_EQ(r.left(121.0, 0), ui::FrameRest::kRestMs - 1.0);
    CHECK_EQ(r.left(125.0, 0), 0.0);
    r.end(130.0);   // one end too many holds nothing up
    CHECK(!r.drawing());
}

CM_TEST(frame_pacer, a_rest_follows_a_paint_too_but_not_without_end) {
    ui::FrameRest r;
    const uint64_t since = r.paints();
    r.paint_begin();
    CHECK(!r.drawing());
    CHECK(r.held(since));
    r.paint_end(110.0);
    CHECK(!r.held(since));
    CHECK_EQ(r.left(110.0, since), ui::FrameRest::kRestMs);
    // The window paints again and again: a tick that has waited since the first goes now.
    for (uint64_t i = 1; i < ui::FrameRest::kMostPaints; ++i) {
        r.paint_begin();
        CHECK(r.held(since));
        r.paint_end(120.0);
    }
    r.paint_begin();
    CHECK(!r.held(since));
    CHECK_EQ(r.left(120.0, since), 0.0);
    CHECK(r.held(r.paints()));   // a new one waits
    r.begin();
    CHECK(r.held(since));        // and every one waits for a view that draws
    r.end(130.0);
    CHECK_EQ(r.left(130.0, since), ui::FrameRest::kRestMs);
}

CM_TEST(frame_pacer, the_screen_sets_the_pace_and_the_clock_when_it_does_not) {
    // The refresh came when it should: nothing more to wait, at any rate.
    CHECK_EQ(ui::refresh_wait_ms(1016.6, 1000.0, 1000.0 / 60, true), 0.0);
    CHECK_EQ(ui::refresh_wait_ms(1006.9, 1000.0, 1000.0 / 144, true), 0.0);
    CHECK_EQ(ui::refresh_wait_ms(1500.0, 1000.0, 1000.0 / 60, true), 0.0);
    // It "came" at once: a screen that is off. The period is kept.
    CHECK_NEAR(ui::refresh_wait_ms(1000.1, 1000.0, 10.0, true), 9.9, 1e-6);
    // No screen to ask.
    CHECK_NEAR(ui::refresh_wait_ms(1004.0, 1000.0, 10.0, false), 6.0, 1e-6);
    CHECK_EQ(ui::refresh_wait_ms(1030.0, 1000.0, 10.0, false), 0.0);
}

CM_TEST(frame_pacer, a_light_view_gets_a_frame_per_refresh) {
    Busy view(1);
    const int rate = screen_rate(view.window);
    double best = 0;
    for (int i = 0; i < 4 && best < 0.9 * rate; ++i) {   // a busy PC may cost one second some frames
        view.ticker.run(view.window);
        pump(200);
        view.frames = 0;
        const auto from = Clock::now();
        pump(1000);
        best = std::max(best, view.frames * 1000.0 / ms_since(from));
    }
    std::printf("  %.1f frames a second on a %d Hz screen\n", best, rate);
    CHECK(best >= 0.9 * rate);
    CHECK(best <= 1.1 * rate + 2);
    view.ticker.stop();
    pump(100);
    view.frames = 0;
    pump(300);
    CHECK_EQ(view.frames, 0);
}

CM_TEST(frame_pacer, a_hidden_window_is_left_alone) {
    Busy view(0);
    int ticks = 0;
    ui::FrameTicker ticker([&] { ++ticks; });
    ticker.run(view.window);
    ShowWindow(view.window, SW_HIDE);
    pump(100);
    ticks = 0;
    pump(1000);
    CHECK(ticks <= 6);
    ShowWindow(view.window, SW_SHOWNOACTIVATE);
    pump(300);
    ticks = 0;
    pump(500);
    CHECK(ticks >= 10);
}

CM_TEST(frame_pacer, a_ticker_may_be_dropped_in_its_own_tick) {
    Busy view(0);
    int ticks = 0;
    std::unique_ptr<ui::FrameTicker> ticker;
    ticker = std::make_unique<ui::FrameTicker>([&] {
        ++ticks;
        ticker.reset();
    });
    ticker->run(view.window);
    pump(300);
    CHECK_EQ(ticks, 1);
}

// Two views that take longer than a refresh each. What comes last in line, a timer, still gets its turn.
CM_TEST(frame_pacer, slow_views_leave_time_for_the_rest) {
    Busy a(22), b(22);
    a.ticker.run(a.window);
    b.ticker.run(b.window);
    static int turns;
    turns = 0;
    const UINT_PTR timer = SetTimer(nullptr, 0, 10, [](HWND, UINT, UINT_PTR, DWORD) { ++turns; });
    pump(1500);
    KillTimer(nullptr, timer);
    std::printf("  %d and %d frames, %d turns of a timer in 1.5 s\n", a.frames, b.frames, turns);
    CHECK(turns >= 10);
    CHECK(a.frames >= 10);
    CHECK(b.frames >= 10);
}

// A window that paints itself, as Slint's do, and plays something: its ticks and those of a 3D view beside it. Before
// painting counted, the ticks came during the paint, and a timer never had its turn.
CM_TEST(frame_pacer, a_window_that_plays_leaves_time_for_the_rest) {
    static int paints;
    WNDCLASSW wc{};
    wc.lpszClassName = L"CmPacerTestPlays";
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = [](HWND h, UINT msg, WPARAM w, LPARAM l) -> LRESULT {
        if (msg == WM_PAINT) {
            const auto from = Clock::now();
            while (ms_since(from) < 22) {}
            ++paints;
        }
        return DefWindowProcW(h, msg, w, l);
    };
    RegisterClassW(&wc);
    const HWND window = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP, -20000, -20000, 200, 200, nullptr,
                                        nullptr, wc.hInstance, nullptr);
    ui::pace_paints(window);
    ShowWindow(window, SW_SHOWNOACTIVATE);
    {
        ui::FrameTicker plays([&] { InvalidateRect(window, nullptr, FALSE); });
        Busy view(4);
        plays.run(window);
        view.ticker.run(view.window);
        static int turns;
        turns = paints = 0;
        const UINT_PTR timer = SetTimer(nullptr, 0, 10, [](HWND, UINT, UINT_PTR, DWORD) { ++turns; });
        pump(1500);
        KillTimer(nullptr, timer);
        std::printf("  %d paints, %d frames, %d turns of a timer in 1.5 s\n", paints, view.frames, turns);
        CHECK(turns >= 10);
        CHECK(paints >= 10);
        CHECK(view.frames >= 10);
    }
    DestroyWindow(window);
}

// Windows shows a dialog only when its thread has nothing else to do. With a plain timer and a
// slow view that moment never came, and the program looked frozen.
CM_TEST(frame_pacer, a_dialog_shows_while_views_want_frames) {
    for (const DWORD cost : {2u, 25u})
        for (const Dialog kind : {Dialog::Colour, Dialog::Message}) {
            Busy a(cost), b(cost);
            a.ticker.run(a.window);
            b.ticker.run(b.window);
            pump(200);
            const int ms = dialog_shows_after(kind, a.window, 3000);
            std::printf("  %s over two views of %lu ms: shown after %d ms\n", kind == Dialog::Colour ? "colour dialog" : "message box", cost, ms);
            CHECK(ms >= 0);
            CHECK(ms < 1000);
        }
}

// Slint's windows do this while one of their callbacks has the dialog open (winit's WM_PAINT).
CM_TEST(frame_pacer, a_dialog_shows_while_a_window_asks_for_its_paint_again_and_again) {
    static int paints;
    WNDCLASSW wc{};
    wc.lpszClassName = L"CmPacerTestPaints";
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = [](HWND h, UINT msg, WPARAM w, LPARAM l) -> LRESULT {
        const LRESULT r = DefWindowProcW(h, msg, w, l);
        if (msg == WM_PAINT) {
            ++paints;
            RedrawWindow(h, nullptr, nullptr, RDW_INTERNALPAINT);
        }
        return r;
    };
    RegisterClassW(&wc);
    for (const bool paced : {false, true}) {
        const HWND window = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP, -20000, -20000, 200, 200,
                                            nullptr, nullptr, wc.hInstance, nullptr);
        if (paced) ui::pace_paints(window);
        ShowWindow(window, SW_SHOWNOACTIVATE);
        RedrawWindow(window, nullptr, nullptr, RDW_INTERNALPAINT);
        for (const Dialog kind : {Dialog::Colour, Dialog::Message}) {
            const int ms = dialog_shows_after(kind, nullptr, paced ? 3000 : 700);
            std::printf("  %s, %s: %d ms (-1: not shown)\n", kind == Dialog::Colour ? "colour dialog" : "message box", paced ? "paced" : "not paced", ms);
            if (paced) CHECK(ms >= 0 && ms < 1000);
        }
        if (paced) {
            paints = 0;
            pump(500);
            CHECK(paints >= 5);    // put off, not forgotten
            CHECK(paints <= 40);
        }
        DestroyWindow(window);
    }
}
