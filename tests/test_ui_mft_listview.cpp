/// @file
/// @brief Tests for the main file list's row selection (castlemist/ui/mft_listview.h): the row
///        a base id is shown at, and select_base_id, which "Open model" and the other
///        navigate_to_file_id callers rely on to load a preview.
///
/// The list is a real owner-data list view on a hidden window, over a synthetic Gw2Dat (no
/// file is read), so the selection notifications are the control's own.

#include "test_framework.h"

#include "castlemist/ui/mft_listview.h"
#include "detail/app_state.h"

#include <commctrl.h>
#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <string>
#include <vector>

namespace mft = castlemist::mft;
using castlemist::ui::navigate_status;
using castlemist::ui::NavigateResult;
using castlemist::ui::PreviewRequest;

namespace {

HWND g_list = nullptr;

LRESULT CALLBACK parent_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NOTIFY && g_list != nullptr) {
        NMHDR* n = reinterpret_cast<NMHDR*>(l);
        if (n->hwndFrom == g_list) return mft::handle_notify(g_list, n);
    }
    return DefWindowProcW(h, m, w, l);
}

/// A file list of @p n entries, base ids 1..n (row r shows base id r + 1), on a hidden window;
/// every selection callback is recorded in @p opened (the mft index it was given).
struct List {
    Gw2Dat dat;
    HWND parent = nullptr;
    std::vector<uint32_t> opened;
    explicit List(uint32_t n) {
        INITCOMMONCONTROLSEX icc{sizeof icc, ICC_LISTVIEW_CLASSES};
        InitCommonControlsEx(&icc);
        WNDCLASSW wc{};
        wc.lpfnWndProc = parent_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"cm_test_mft_listview";
        RegisterClassW(&wc);   // fails harmlessly when already registered
        parent = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP, 0, 0, 400, 300, nullptr, nullptr, wc.hInstance,
                                 nullptr);
        if (parent == nullptr) SKIP_NO_DEVICE("no window");
        g_list = mft::create(parent, wc.hInstance, 1);
        CHECK(g_list != nullptr);
        dat.mft_data_list.resize(n);
        for (uint32_t b = 1; b <= n; ++b) dat.mft_base_id_data_list.push_back({{b + 1000}, b});
        mft::set_selection_callback(g_list, [this](uint32_t mftIndex) { opened.push_back(mftIndex); });
        mft::set_source(g_list, dat);
    }
    ~List() {
        if (parent) DestroyWindow(parent);
        g_list = nullptr;
    }
    int selected() const { return static_cast<int>(SendMessageW(g_list, LVM_GETNEXTITEM, WPARAM(-1), LVNI_SELECTED)); }
    int focused() const { return static_cast<int>(SendMessageW(g_list, LVM_GETNEXTITEM, WPARAM(-1), LVNI_FOCUSED)); }
};

} // namespace

CM_TEST(mft_list, name_column_ranks_api_then_asset_path_then_guess) {
    List list(5);
    // Directories in the opposite order to the leaves, so sorting by the whole path fails.
    const std::wstring a = L"World\\Animal\\Antelope.amdl2";
    const std::wstring z = L"Creature\\Props\\Zigzag.amdl2";
    // An asset path shows as its leaf, marked, and sorts by that leaf, not by directory.
    const std::wstring a_cell = L"◇ Antelope";
    const std::wstring z_cell = L"◇ Zigzag";
    bool api_arrived = false;
    mft::set_name_provider(g_list, [&](const std::vector<uint32_t>& ids, bool, std::wstring& text) {
        if (ids.front() == 1005) text = L"Zebra";
        else if (ids.front() == 1004) text = api_arrived ? L"Crab" : L"\x2026";
        else return false;
        return true;
    });
    mft::set_asset_path_provider(g_list, [&](uint32_t base_id) -> const std::wstring* {
        if (base_id == 3) return &a;
        if (base_id == 4 || base_id == 5) return &z;
        return nullptr;
    });
    mft::set_guess_provider(g_list, [](uint32_t base_id, bool, std::wstring& text) {
        if (base_id == 1) return false;
        text = L"A guess";
        return true;
    }, {});
    auto cell = [](int row) {
        wchar_t text[128]{};
        NMLVDISPINFOW request{};
        request.hdr.code = LVN_GETDISPINFOW;
        request.item.mask = LVIF_TEXT;
        request.item.iItem = row;
        request.item.iSubItem = 9;
        request.item.pszText = text;
        request.item.cchTextMax = 128;
        mft::handle_notify(g_list, &request.hdr);
        return std::wstring(text);
    };
    auto sort = [] {
        NMLISTVIEW click{};
        click.hdr.code = LVN_COLUMNCLICK;
        click.iSubItem = 9;
        mft::handle_notify(g_list, &click.hdr);
    };
    CHECK(cell(1) == L"~ A guess");
    CHECK(cell(3) == z_cell);  // remains visible while the API lookup is pending
    CHECK(cell(4) == L"Zebra");
    sort();
    CHECK(cell(0) == L"Zebra");
    CHECK(cell(1) == a_cell);
    CHECK(cell(2) == z_cell);
    CHECK(cell(3) == L"~ A guess");
    CHECK(cell(4).empty());
    sort();
    CHECK(cell(0) == L"Zebra");
    CHECK(cell(1) == z_cell);
    CHECK(cell(2) == a_cell);
    // The full path is the row's tooltip; a row with any other name has none.
    auto tip = [](int row) {
        wchar_t text[256]{};
        NMLVGETINFOTIPW request{};
        request.hdr.code = LVN_GETINFOTIPW;
        request.iItem = row;
        request.pszText = text;
        request.cchTextMax = 256;
        mft::handle_notify(g_list, &request.hdr);
        return std::wstring(text);
    };
    CHECK(tip(2) == L"Asset path: " + a);
    CHECK(tip(0).empty());
    api_arrived = true;
    CHECK(cell(1) == L"Crab");
}

// The asset-path tooltip: the control asks for info tips, the provider is asked once
// per request (a provider may answer only once), and odd paths, short buffers and
// rows outside the list never overrun or crash.
CM_TEST(mft_list, asset_path_tooltip_and_leaf_edges) {
    List list(6);
    CHECK((ListView_GetExtendedListViewStyle(g_list) & LVS_EX_INFOTIP) != 0);
    const std::wstring paths[] = {L"NoSeparator", L"Props/Lamp.post.modl", L"Dir\\.hidden", L"Dir\\Trailing\\",
                                  L"Creature\\Animal\\Crab\\Crab.amdl2"};
    int calls_for_5 = 0;
    mft::set_asset_path_provider(g_list, [&](uint32_t base_id) -> const std::wstring* {
        if (base_id == 5 && ++calls_for_5 > 1) return nullptr;  // answers once per row
        return base_id >= 1 && base_id <= 5 ? &paths[base_id - 1] : nullptr;
    });
    auto cell = [](int row) {
        wchar_t text[128]{};
        NMLVDISPINFOW request{};
        request.hdr.code = LVN_GETDISPINFOW;
        request.item.mask = LVIF_TEXT;
        request.item.iItem = row;
        request.item.iSubItem = 9;
        request.item.pszText = text;
        request.item.cchTextMax = 128;
        mft::handle_notify(g_list, &request.hdr);
        return std::wstring(text);
    };
    auto tip = [](int row, int cch, wchar_t* buf) {
        NMLVGETINFOTIPW request{};
        request.hdr.code = LVN_GETINFOTIPW;
        request.iItem = row;
        request.pszText = buf;
        request.cchTextMax = cch;
        mft::handle_notify(g_list, &request.hdr);
        return std::wstring(buf);
    };
    CHECK(cell(0) == L"◇ NoSeparator");
    CHECK(cell(1) == L"◇ Lamp.post");
    CHECK(cell(2) == L"◇ .hidden");             // a leading dot is not an extension
    CHECK(cell(3) == L"◇ Dir\\Trailing\\");     // no leaf: the whole path
    CHECK(cell(5).empty());                         // no path, no marker

    calls_for_5 = 0;
    wchar_t big[256]{};
    CHECK(tip(4, 256, big) == L"Asset path: Creature\\Animal\\Crab\\Crab.amdl2");  // one provider call
    CHECK_EQ(calls_for_5, 1);

    wchar_t one[1] = {L'x'};
    CHECK(tip(0, 1, one).empty());                  // room for the terminator only
    wchar_t small[9];
    std::fill(std::begin(small), std::end(small), L'#');
    small[8] = L'G';                                // guard past the advertised size
    tip(0, 8, small);
    CHECK(std::wstring(small, 7) == L"Asset p");
    CHECK(small[7] == L'\0');
    CHECK(small[8] == L'G');
    for (int bad : {-1, 6, 1000}) {
        wchar_t buf[32]{};
        CHECK(tip(bad, 32, buf).empty());
    }
}

CM_TEST(mft_list, display_row_of) {
    const std::vector<size_t> order = {7, 3, 9, 0};
    CHECK_EQ(mft::display_row_of(order, 7), 0);
    CHECK_EQ(mft::display_row_of(order, 9), 2);
    CHECK_EQ(mft::display_row_of(order, 0), 3);
    CHECK_EQ(mft::display_row_of(order, 4), -1);
    CHECK_EQ(mft::display_row_of({}, 0), -1);
}

// The bug behind "Open model does nothing": a file-id search that lands on row 0 while row 0
// is the selected row raises no selection change, so the preview stays on the old entry.
// select_base_id opens the row anyway, once.
CM_TEST(mft_list, select_base_id_opens_an_already_selected_row) {
    List l(50);
    CHECK(l.opened == std::vector<uint32_t>({0}));   // set_source selects row 0: base id 1
    l.opened.clear();
    mft::set_filter(g_list, {1});                      // the search: one row, row 0
    CHECK(l.opened.empty());                           // nothing opened -- the old behaviour
    CHECK(mft::select_base_id(g_list, 1));
    CHECK(l.opened == std::vector<uint32_t>({0}));
    CHECK_EQ(l.selected(), 0);
    CHECK_EQ(l.focused(), 0);
}

// A search that lists several rows (parse mode matches every id containing the digits): the
// entry's own row is selected, focused and opened, not row 0; one not listed is refused.
CM_TEST(mft_list, select_base_id_finds_its_row) {
    List l(50);
    mft::set_filter(g_list, {12, 31, 40, 44});
    l.opened.clear();
    CHECK(mft::select_base_id(g_list, 40));
    CHECK_EQ(l.selected(), 2);
    CHECK_EQ(l.focused(), 2);
    CHECK(l.opened == std::vector<uint32_t>({39}));
    l.opened.clear();
    CHECK_FALSE(mft::select_base_id(g_list, 13));      // in the dat, not in the filtered list
    CHECK_FALSE(mft::select_base_id(g_list, 999));     // not in the dat
    CHECK(l.opened.empty());
    CHECK_EQ(l.selected(), 2);                         // the selection is left alone
    // The whole list again: the row is found wherever it is.
    mft::set_filter(g_list, {});
    l.opened.clear();
    CHECK(mft::select_base_id(g_list, 33));
    CHECK_EQ(l.selected(), 32);
    CHECK(l.opened == std::vector<uint32_t>({32}));
}

// navigate_to_file_id's order: the search refreshes the list WITHOUT selecting row 0, then the
// entry's own row is opened -- one preview load. set_filter used to land on row 0 first, so the
// target below it meant two loads (mft 11 for row 0, then 39), the first one wasted.
CM_TEST(mft_list, search_then_select_loads_only_the_target) {
    List l(50);
    mft::select_row(g_list, 5);                        // the row the user had open
    l.opened.clear();
    mft::set_filter(g_list, {12, 31, 40, 44});
    const int afterFilter = l.selected();
    CHECK(mft::select_base_id(g_list, 40));
    CHECK(l.opened == std::vector<uint32_t>({39}));   // not {11, 39}
    CHECK_EQ(afterFilter, -1);                         // the old row would point at another entry
    CHECK_EQ(l.selected(), 2);
    // The fallback when the search does not list it (an index older than the dat): that one
    // row, opened once.
    l.opened.clear();
    mft::set_filter(g_list, {12, 31});
    CHECK_FALSE(mft::select_base_id(g_list, 40));
    mft::set_filter(g_list, {40});
    CHECK(mft::select_base_id(g_list, 40));
    CHECK(l.opened == std::vector<uint32_t>({39}));
    // An ordinary search opens nothing and selects nothing, even over an open row: only a
    // click loads an entry (owner's call).
    mft::select_row(g_list, 0);
    l.opened.clear();
    mft::set_filter(g_list, {12, 31});
    CHECK(l.opened.empty());
    CHECK_EQ(l.selected(), -1);
    mft::set_filter(g_list, {});
    CHECK(l.opened.empty());
    CHECK_EQ(l.selected(), -1);
}

// A preview whose extraction failed can be opened again: the request is no longer in flight
// once its worker reports, whatever it reports. It used to stay "in flight" after a failure
// (only a success cleared it), so Open on that row again was dropped as a duplicate and no
// preview was attempted.
CM_TEST(mft_list, failed_preview_can_be_opened_again) {
    PreviewRequest r;
    CHECK(r.start(39));
    const uint64_t first = r.generation;
    CHECK_FALSE(r.start(39));                          // the same click's second notification
    CHECK(r.start(12));                                // another row supersedes it
    CHECK_FALSE(r.finish(first));                      // the first worker's result is stale
    CHECK(r.start(39));
    CHECK(r.finish(r.generation));                     // the extraction failed
    CHECK(r.start(39));                                // Open again: a new request
    CHECK(r.finish(r.generation));                     // this time it loaded
    CHECK(r.start(39));                                // a loaded row reloads on a click
    r.invalidate();                                    // a new archive while it was in flight
    CHECK(r.start(39));
}

// What navigate_to_file_id writes to the status bar for each outcome.
CM_TEST(mft_list, navigate_status_says_what_happened) {
    CHECK(navigate_status(NavigateResult::NeedDat, 3223849, 0).find(L"Open the Gw2.dat") != std::wstring::npos);
    CHECK(navigate_status(NavigateResult::NotInDat, 3223849, 0).find(L"3223849 is not in") != std::wstring::npos);
    const std::wstring list = navigate_status(NavigateResult::NotInList, 3223849, 812);
    CHECK(list.find(L"3223849") != std::wstring::npos);
    CHECK(list.find(L"812") != std::wstring::npos);
    CHECK(list.find(L"not in the file list") != std::wstring::npos);
    CHECK(navigate_status(NavigateResult::Opened, 3223849, 812).find(L"Opened file id 3223849") != std::wstring::npos);
    // While the preview loads it says so; it does not claim the entry opened before it has.
    const std::wstring opening = navigate_status(NavigateResult::Opening, 3223849, 812);
    CHECK(opening.find(L"Opening file id 3223849") != std::wstring::npos);
    CHECK(opening.find(L"Opened") == std::wstring::npos);
    const std::wstring failed = navigate_status(NavigateResult::Failed, 3223849, 812, L"bad chunk");
    CHECK(failed.find(L"3223849") != std::wstring::npos);
    CHECK(failed.find(L"bad chunk") != std::wstring::npos);
    CHECK(failed.find(L"Opened") == std::wstring::npos);
    CHECK_FALSE(navigate_status(NavigateResult::NoFileId, 0, 0).empty());
    const std::wstring past = navigate_status(NavigateResult::PastArchive, 400, 4);
    CHECK(past.find(L"past the end") != std::wstring::npos);
    CHECK(past.find(L"Opened") == std::wstring::npos);
}
