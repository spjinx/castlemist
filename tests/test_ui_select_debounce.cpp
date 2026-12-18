/// @file
/// @brief Tests that moving through the file list opens only the row the selection rests
///        on (castlemist/ui/mft_listview.h), and that the preview's extract worker runs only
///        the newest job and stops a superseded one (detail/latest_job.h).
///
/// Holding Down used to open every row passed: each opening cleared the panes and started a
/// detached thread for a full extract, none of them ever stopped (UI2 audit F4). The list is
/// a real owner-data list view on a hidden window over a synthetic Gw2Dat; its timers run by
/// pumping this thread's messages, as the app's message loop does.

#include "test_framework.h"

#include "castlemist/ui/mft_listview.h"
#include "detail/latest_job.h"

#include <commctrl.h>
#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

namespace mft = castlemist::mft;
using castlemist::ui::LatestJobRunner;

namespace {

HWND g_debounce_list = nullptr;

LRESULT CALLBACK debounce_parent_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NOTIFY && g_debounce_list != nullptr) {
        NMHDR* n = reinterpret_cast<NMHDR*>(l);
        if (n->hwndFrom == g_debounce_list) return mft::handle_notify(g_debounce_list, n);
    }
    return DefWindowProcW(h, m, w, l);
}

/// Runs this thread's messages (the list's timers among them) for @p ms.
void pump_for(int ms) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    MSG msg;
    while (std::chrono::steady_clock::now() < end) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(2);
    }
}

/// Well past the list's wait (70 ms), with room for a busy machine.
constexpr int kRest = 400;

/// A list of @p n rows (row r shows base id r + 1, opened as mft index r) on a hidden window;
/// every opening is recorded in @p opened. set_source opens row 0; the record starts empty.
struct DebounceList {
    Gw2Dat dat;
    HWND parent = nullptr;
    std::vector<uint32_t> opened;
    explicit DebounceList(uint32_t n) {
        INITCOMMONCONTROLSEX icc{sizeof icc, ICC_LISTVIEW_CLASSES};
        InitCommonControlsEx(&icc);
        WNDCLASSW wc{};
        wc.lpfnWndProc = debounce_parent_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"cm_test_mft_select_debounce";
        RegisterClassW(&wc);   // fails harmlessly when already registered
        parent = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP, 0, 0, 400, 300, nullptr, nullptr, wc.hInstance,
                                 nullptr);
        if (parent == nullptr) SKIP_NO_DEVICE("no window");
        g_debounce_list = mft::create(parent, wc.hInstance, 1);
        CHECK(g_debounce_list != nullptr);
        MoveWindow(g_debounce_list, 0, 0, 400, 300, FALSE);
        dat.mft_data_list.resize(n);
        for (uint32_t b = 1; b <= n; ++b) dat.mft_base_id_data_list.push_back({{b + 1000}, b});
        mft::set_selection_callback(g_debounce_list, [this](uint32_t mft_index) { opened.push_back(mft_index); });
        mft::set_source(g_debounce_list, dat);
        CHECK(opened == std::vector<uint32_t>{0});   // a caller's selection opens at once
        pump_for(kRest);
        CHECK(opened == std::vector<uint32_t>{0});   // and only once
        opened.clear();
    }
    ~DebounceList() {
        if (parent) DestroyWindow(parent);
        g_debounce_list = nullptr;
    }
    int selected() const {
        return static_cast<int>(SendMessageW(g_debounce_list, LVM_GETNEXTITEM, WPARAM(-1), LVNI_SELECTED));
    }
    /// What the control does for an arrow key: select and focus @p row, replacing the selection.
    void move_to(int row) const {
        ListView_SetItemState(g_debounce_list, -1, 0, LVIS_SELECTED);
        ListView_SetItemState(g_debounce_list, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    }
    void click(int row) const {
        NMITEMACTIVATE a{};
        a.hdr.hwndFrom = g_debounce_list;
        a.hdr.code = NM_CLICK;
        a.iItem = row;
        mft::handle_notify(g_debounce_list, &a.hdr);
    }
};

/// Waits up to @p ms for @p done, pumping nothing (the runner has its own thread).
template <typename F>
bool wait_until(F done, int ms = 5000) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (!done()) {
        if (std::chrono::steady_clock::now() > end) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

} // namespace

CM_TEST(select_debounce, held_arrow_key_opens_only_the_row_it_stops_on) {
    DebounceList list(200);
    // What a held Down does: the control moves the selection one row per repeat, and the
    // messages between repeats run. The moves are made directly rather than as WM_KEYDOWN,
    // because the control reads the live keyboard state (a Ctrl held anywhere on the machine
    // makes Down move only the focus). They come faster than the list's wait (a real repeat
    // is about 33 ms apart; these are closer, so a busy machine does not stretch a gap past
    // 70 ms).
    for (int row = 1; row <= 30; ++row) {
        list.move_to(row);
        pump_for(1);
    }
    CHECK_EQ(list.selected(), 30);
    CHECK(list.opened.empty());   // nothing opened while the key moved the bar
    pump_for(kRest);
    CHECK(list.opened == std::vector<uint32_t>{30});
}

CM_TEST(select_debounce, a_burst_of_moves_opens_one_row) {
    DebounceList list(200);
    for (int row = 1; row <= 50; ++row) list.move_to(row);
    CHECK(list.opened.empty());
    pump_for(kRest);
    CHECK(list.opened == std::vector<uint32_t>{50});
    // Resting again opens nothing more; a new move opens its own row.
    pump_for(kRest);
    CHECK(list.opened == std::vector<uint32_t>{50});
    list.move_to(51);
    pump_for(kRest);
    CHECK(list.opened == (std::vector<uint32_t>{50, 51}));
}

CM_TEST(select_debounce, a_click_opens_at_once_and_only_once) {
    DebounceList list(50);
    list.move_to(5);   // the press selects the row ...
    list.click(5);     // ... and the click opens it, without the keyboard's wait
    CHECK(list.opened == std::vector<uint32_t>{5});
    pump_for(kRest);
    CHECK(list.opened == std::vector<uint32_t>{5});
}

CM_TEST(select_debounce, callers_selections_open_at_once) {
    DebounceList list(50);
    mft::select_row(g_debounce_list, 9);
    CHECK(list.opened == std::vector<uint32_t>{9});
    CHECK(mft::select_base_id(g_debounce_list, 21));   // row 20
    CHECK(list.opened == (std::vector<uint32_t>{9, 20}));
    pump_for(kRest);
    CHECK(list.opened == (std::vector<uint32_t>{9, 20}));
}

CM_TEST(select_debounce, a_filter_or_sort_drops_a_row_waiting_to_open) {
    DebounceList list(50);
    list.move_to(7);
    mft::set_filter(g_debounce_list, {1, 2, 3, 4, 5, 6, 7, 8, 9, 10});
    pump_for(kRest);
    CHECK(list.opened.empty());   // the rows changed under it; a filter opens nothing
    list.move_to(3);
    NMLISTVIEW sort{};
    sort.hdr.hwndFrom = g_debounce_list;
    sort.hdr.code = LVN_COLUMNCLICK;
    sort.iSubItem = 1;
    mft::handle_notify(g_debounce_list, &sort.hdr);
    pump_for(kRest);
    CHECK(list.opened.empty());
}

CM_TEST(latest_job, only_the_newest_waiting_job_runs) {
    LatestJobRunner runner;
    std::mutex m;
    std::vector<uint64_t> ran;
    std::set<std::thread::id> threads;
    std::atomic<bool> release{false}, first_started{false}, first_saw_superseded{false}, done{false};
    runner.submit(1, [&](const LatestJobRunner::Token& t) {
        first_started = true;
        while (!release) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        first_saw_superseded = t.superseded();
        std::lock_guard<std::mutex> lock(m);
        ran.push_back(t.id());
        threads.insert(std::this_thread::get_id());
    });
    CHECK(wait_until([&] { return first_started.load(); }));
    for (uint64_t id = 2; id <= 30; ++id) {
        runner.submit(id, [&, id](const LatestJobRunner::Token& t) {
            std::lock_guard<std::mutex> lock(m);
            ran.push_back(t.id());
            threads.insert(std::this_thread::get_id());
            if (id == 30) done = true;
        });
    }
    release = true;
    CHECK(wait_until([&] { return done.load(); }));
    std::lock_guard<std::mutex> lock(m);
    CHECK(ran == (std::vector<uint64_t>{1, 30}));   // 2..29 were replaced before they started
    CHECK(first_saw_superseded.load());              // and the running one was told
    CHECK_EQ(threads.size(), size_t{1});             // one thread, not one per job
}

CM_TEST(latest_job, cancel_stops_the_running_job_and_drops_the_next) {
    LatestJobRunner runner;
    std::atomic<bool> started{false}, release{false}, saw_cancel{false}, finished{false}, second_ran{false};
    runner.submit(5, [&](const LatestJobRunner::Token& t) {
        started = true;
        while (!release) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        saw_cancel = t.superseded();
        finished = true;
    });
    CHECK(wait_until([&] { return started.load(); }));
    runner.submit(6, [&](const LatestJobRunner::Token&) { second_ran = true; });
    runner.cancel(7);   // a newly opened archive: neither is wanted
    release = true;
    CHECK(wait_until([&] { return finished.load(); }));
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(saw_cancel.load());
    CHECK(!second_ran.load());
    // The runner still takes new work afterwards.
    std::atomic<bool> third_ran{false};
    runner.submit(8, [&](const LatestJobRunner::Token& t) { third_ran = !t.superseded(); });
    CHECK(wait_until([&] { return third_ran.load(); }));
}
