/// @file
/// @brief Reads on a thread whose result the window's thread takes (detail/background_open.h).

#include "test_framework.h"

#include "detail/app_state.h"
#include "detail/background_open.h"

#include <memory>
#include <stdexcept>
#include <thread>

using namespace castlemist::ui;

namespace {

struct Window {
    HWND wnd = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 1, 1, HWND_MESSAGE, nullptr, nullptr, nullptr);
    ~Window() { DestroyWindow(wnd); }
    /// The next read's message, handled as the main window does. False after 10 s without one.
    bool handle_one() const {
        for (int i = 0; i < 1000; ++i) {
            MSG m;
            if (PeekMessageW(&m, wnd, WM_APP_BACKGROUND_READ, WM_APP_BACKGROUND_READ, PM_REMOVE)) {
                on_background_read(m.wParam);
                return true;
            }
            Sleep(10);
        }
        return false;
    }
};

} // namespace

CM_TEST(background_open, the_result_comes_to_the_windows_thread) {
    Window w;
    const auto here = std::this_thread::get_id();
    std::thread::id read_on, finished_on;
    int value = 0, seen = 0;
    read_in_background(
        w.wnd, [&](const std::atomic<bool>&) { read_on = std::this_thread::get_id(); value = 7; },
        [&] { finished_on = std::this_thread::get_id(); seen = value; });
    CHECK(w.handle_one());
    CHECK_EQ(seen, 7);
    CHECK(read_on != here);
    CHECK(finished_on == here);
}

CM_TEST(background_open, settling_finishes_a_chain_once) {
    Window w;
    int first = 0, second = 0;
    read_in_background(w.wnd, [](const std::atomic<bool>&) { Sleep(30); }, [&] {
        ++first;
        read_in_background(w.wnd, [](const std::atomic<bool>&) { Sleep(30); }, [&] { ++second; });
    });
    settle_background_reads();
    CHECK_EQ(first, 1);
    CHECK_EQ(second, 1);
    // Their messages are still queued: nothing runs twice.
    while (true) {
        MSG m;
        if (!PeekMessageW(&m, w.wnd, WM_APP_BACKGROUND_READ, WM_APP_BACKGROUND_READ, PM_REMOVE)) break;
        on_background_read(m.wParam);
    }
    CHECK_EQ(first, 1);
    CHECK_EQ(second, 1);
}

CM_TEST(background_open, closing_the_window_stops_the_read_and_finishes_nothing) {
    Window w;
    bool stopped = false, finished = false;
    read_in_background(
        w.wnd,
        [&](const std::atomic<bool>& stop) {
            while (!stop) Sleep(1);
            stopped = true;
        },
        [&] { finished = true; });
    stop_background_reads();
    CHECK(stopped);
    settle_background_reads();
    CHECK_FALSE(finished);
}

CM_TEST(background_open, a_read_that_throws_still_finishes) {
    Window w;
    bool finished = false;
    read_in_background(w.wnd, [](const std::atomic<bool>&) { throw std::runtime_error("no"); }, [&] { finished = true; });
    CHECK(w.handle_one());
    CHECK(finished);
}
