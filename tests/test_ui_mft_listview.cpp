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
#include <optional>
#include <string>
#include <vector>

namespace mft = castlemist::mft;
using castlemist::ui::navigate_status;
using castlemist::ui::NavigateResult;
using castlemist::ui::ExtractDone;
using castlemist::ui::PreviewRequest;
using castlemist::ui::settle_extract_result;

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

// A content folder is shown like an asset path: its label with the marker, the whole dotted
// name in the tooltip. A game name, an asset path and a guess come first; the
// folder shows while the guess is on its way.
CM_TEST(mft_list, content_folder_names_the_row_after_the_guess) {
    List list(5);
    const mft::ContentFolderName folder{L"Gw2.Common.Skin.Armor.MTX.Nightspeaker", L"Nightspeaker"};
    const mft::ContentFolderName plain{L"Gw2.Common.Effect.MTX", L"Effect.MTX"};
    bool guess_arrived = false, asked_to_fetch = false;
    const std::wstring path = L"Creature\\Animal\\Crab\\Crab.amdl2";
    mft::set_name_provider(g_list, [](const std::vector<uint32_t>& ids, bool, std::wstring& text) {
        if (ids.front() != 1001) return false;
        text = L"Astralaria";
        return true;
    });
    mft::set_asset_path_provider(g_list, [&](uint32_t base_id) -> const std::wstring* {
        return base_id == 2 ? &path : nullptr;
    });
    mft::set_content_folder_provider(g_list, [&](const std::vector<uint32_t>& ids) -> const mft::ContentFolderName* {
        if (ids.front() == 1004) return &plain;
        return ids.front() <= 1003 ? &folder : nullptr;   // rows 1-3: also the two named another way
    });
    mft::set_guess_provider(g_list, [&](uint32_t base_id, bool fetch, std::wstring& text) {
        if (base_id == 3) return false;                   // not a model: never guessed
        if (base_id == 4 && !guess_arrived) {
            asked_to_fetch |= fetch;
            return false;
        }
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
    auto tip = [](int row) {
        wchar_t buf[256]{};
        NMLVGETINFOTIPW request{};
        request.hdr.code = LVN_GETINFOTIPW;
        request.iItem = row;
        request.pszText = buf;
        request.cchTextMax = 256;
        mft::handle_notify(g_list, &request.hdr);
        return std::wstring(buf);
    };
    CHECK(cell(0) == L"Astralaria");                 // the game's name wins
    CHECK(cell(1) == L"◇ Crab");                     // then the asset path
    CHECK(cell(2) == L"◇ Nightspeaker");             // no guess: the content folder's label
    CHECK(cell(3) == L"◇ Effect.MTX");               // the guess is pending: the folder meanwhile
    CHECK(asked_to_fetch);                           // and drawing the row asked for the guess
    CHECK(cell(4) == L"~ A guess");
    CHECK(tip(0).empty());
    CHECK(tip(1) == L"Asset path: Creature\\Animal\\Crab\\Crab.amdl2");
    CHECK(tip(2) == L"Content folder: Gw2.Common.Skin.Armor.MTX.Nightspeaker");
    CHECK(tip(3) == L"Content folder: Gw2.Common.Effect.MTX");
    CHECK(tip(4).empty());

    std::wstring text, full;
    CHECK(mft::row_name_of(g_list, 3, false, text, &full) == mft::RowNameTier::Folder);
    CHECK(text == L"Nightspeaker");
    CHECK(full == folder.full);   // what the shell shows in the header

    guess_arrived = true;
    CHECK(cell(3) == L"~ A guess");                  // the guess takes the folder's place
    CHECK(tip(3).empty());
    CHECK(mft::row_name_of(g_list, 4, false, text) == mft::RowNameTier::Guess);

    // Sorting by Name follows the same order: name, asset path, guesses, folder.
    NMLISTVIEW click{};
    click.hdr.code = LVN_COLUMNCLICK;
    click.iSubItem = 9;
    mft::handle_notify(g_list, &click.hdr);
    CHECK(cell(0) == L"Astralaria");
    CHECK(cell(1) == L"◇ Crab");
    CHECK(cell(2) == L"~ A guess");
    CHECK(cell(3) == L"~ A guess");
    CHECK(cell(4) == L"◇ Nightspeaker");
}

// The embedded classic window binds a new archive without opening its first row; the
// classic window opens it.
CM_TEST(mft_list, a_new_source_opens_its_first_row_unless_told_not_to) {
    List list(5);
    CHECK(list.opened == std::vector<uint32_t>({0}));
    CHECK_EQ(list.selected(), 0);
    mft::set_source(g_list, list.dat, false);
    CHECK(list.opened == std::vector<uint32_t>({0}));
    CHECK_EQ(list.selected(), -1);
    mft::set_source(g_list, list.dat);
    CHECK(list.opened == std::vector<uint32_t>({0, 0}));
    CHECK_EQ(list.selected(), 0);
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

// Entries without a file id are not in the list: its base ids have gaps.
CM_TEST(mft_list, base_ids_with_gaps_find_their_own_rows) {
    List l(6);
    l.dat.mft_base_id_data_list = {{{11}, 1}, {{12}, 2}, {{15}, 5}, {{16}, 6}, {{19}, 90}};
    mft::set_source(g_list, l.dat, false);
    int row = 0;
    for (uint32_t base : {1u, 2u, 5u, 6u, 90u}) {
        CHECK(mft::select_base_id(g_list, base));
        CHECK_EQ(l.selected(), row);
        ++row;
    }
    for (uint32_t missing : {0u, 3u, 4u, 7u, 89u, 91u, UINT32_MAX}) CHECK_FALSE(mft::select_base_id(g_list, missing));
    mft::set_filter(g_list, {3, 5, 90, 200});
    CHECK_EQ(ListView_GetItemCount(g_list), 2);
    CHECK(mft::select_base_id(g_list, 90));
    CHECK_EQ(l.selected(), 1);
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

// A loose file opened while a row's extraction runs invalidates the request: that row's
// result is then discarded, not shown over the file.
CM_TEST(mft_list, a_loose_file_discards_the_extraction_in_flight) {
    PreviewRequest r;
    CHECK(r.start(39));
    const uint64_t row = r.generation;
    r.invalidate();                                    // open_loose_file_path
    CHECK_FALSE(r.in_flight);
    const ExtractedEntry entry;
    CHECK(settle_extract_result(r, row, true, entry, false) == ExtractDone::Discard);
    CHECK(r.start(39));                                // the row opens again afterwards
}

namespace {

/// The main window's PIMG preview as WM_APP_EXTRACT_DONE leaves it: the "Full atlas" checkbox
/// (which is the setting: the button sets it from its own check), the canvas and the info note.
/// The worker is a stand-in for extract_entry_indexed on the Super Adventure Box overworld
/// (563107): it reads the setting when it composites, as composite_pimg does, and draws the
/// 2048x1401 crop or the 2048x2048 whole atlas with the matching note.
struct AtlasPreview {
    PreviewRequest request;
    bool full_atlas = false;   // the setting, and the checkbox
    bool loading = false;
    uint32_t width = 0, height = 0;
    std::wstring note;
    uint32_t shown_row = 0;
    int extractions = 0;

    static constexpr uint32_t kAtlasRow = 563106, kOtherAtlasRow = 3010938, kTextRow = 12;

    struct Worker {
        uint64_t generation = 0;
        uint32_t row = 0;
        ExtractedEntry entry;
        bool success = true;
    };

    /// on_entry_selected: a worker for @p row, or none while that row is in flight.
    std::optional<Worker> open(uint32_t row) {
        if (!request.start(row)) return std::nullopt;
        loading = true;
        width = height = 0;
        note.clear();
        ++extractions;
        return Worker{request.generation, row, {}, true};
    }
    /// The worker reads the setting and composites (or fails).
    void composite(Worker& w, bool fail = false) const {
        w.success = !fail;
        if (fail) return;
        if (w.row == kTextRow) return;   // not an atlas: the setting does not apply
        w.entry.is_pimg_atlas = true;
        w.entry.pimg_full_extent = full_atlas;
        w.entry.preview_width = 2048;
        w.entry.preview_height = full_atlas ? 2048 : 1401;
        w.entry.preview_note = full_atlas ? L"2057 outer solid pages shown (opaque black \u00D72057)"
                                          : L"2057 outer solid pages not shown (opaque black \u00D72057)";
    }
    /// The "Full atlas" button: re-composite a loaded atlas; during a load there is nothing to.
    std::optional<Worker> toggle() {
        full_atlas = !full_atlas;
        if (!loading && width != 0) return open(shown_row);
        return std::nullopt;
    }
    /// WM_APP_EXTRACT_DONE: settle the result, then show it or extract again.
    std::optional<Worker> deliver(const Worker& w) {
        switch (settle_extract_result(request, w.generation, w.success, w.entry, full_atlas)) {
        case ExtractDone::Discard: return std::nullopt;
        case ExtractDone::Requeue: return open(w.row);
        case ExtractDone::Show: break;
        }
        loading = false;
        shown_row = w.row;
        width = w.success ? w.entry.preview_width : 0;
        height = w.success ? w.entry.preview_height : 0;
        note = w.success ? w.entry.preview_note : std::wstring{};
        return std::nullopt;
    }
    /// The checkbox, the canvas and the note say the same thing about the atlas on screen.
    bool agrees() const {
        if (loading || width == 0) return false;
        const bool shows_all = height == 2048;
        const bool note_says_shown = note.find(L" shown") != std::wstring::npos && note.find(L"not shown") == std::wstring::npos;
        return shows_all == full_atlas && note_says_shown == full_atlas;
    }
};

/// Loads @p row to completion (worker reads the setting at once).
void load(AtlasPreview& p, uint32_t row) {
    auto w = p.open(row);
    CHECK(w.has_value());
    if (!w) return;
    p.composite(*w);
    CHECK_FALSE(p.deliver(*w).has_value());
}

} // namespace

// R45b M1: "Full atlas" toggled on, then off again while that reload is still compositing. The
// worker read "on"; the second click starts nothing (no entry is loaded to re-composite, and the
// row is in flight). Its whole-atlas result is not shown under an unticked box: the row is
// extracted again, at the crop.
CM_TEST(mft_list, full_atlas_toggled_twice_during_a_reload_shows_the_current_extent) {
    AtlasPreview p;
    load(p, AtlasPreview::kAtlasRow);
    CHECK(p.agrees());
    CHECK_EQ(p.height, 1401u);

    auto first = p.toggle();                    // on: re-composite
    CHECK(first.has_value());
    if (!first) return;
    p.composite(*first);                        // the worker reads "on" ...
    CHECK_FALSE(p.toggle().has_value());        // ... then off, while it is still running
    CHECK_FALSE(p.open(AtlasPreview::kAtlasRow).has_value());   // a repeat click is still dropped
    CHECK_FALSE(p.full_atlas);
    auto again = p.deliver(*first);             // the whole atlas, drawn for "on"
    CHECK(again.has_value());                   // extracted again, not shown
    CHECK(p.loading);
    CHECK_EQ(p.width, 0u);
    if (!again) return;
    p.composite(*again);
    CHECK_FALSE(p.deliver(*again).has_value());
    CHECK(p.agrees());
    CHECK_EQ(p.height, 1401u);
    CHECK_EQ(p.extractions, 3);

    // Toggled off before the worker read it: the result already matches, one extraction.
    auto on = p.toggle();
    CHECK(on.has_value());
    if (!on) return;
    p.toggle();
    p.composite(*on);
    CHECK_FALSE(p.deliver(*on).has_value());
    CHECK(p.agrees());
    CHECK_EQ(p.height, 1401u);
    CHECK_EQ(p.extractions, 4);

    // On, off, and on again during the repeat: each result is checked, so the last one wins.
    auto a = p.toggle();
    if (!a) { CHECK(false); return; }
    p.composite(*a);                            // reads "on"
    p.toggle();                                 // off
    auto b = p.deliver(*a);
    if (!b) { CHECK(false); return; }
    p.composite(*b);                            // reads "off"
    p.toggle();                                 // on again
    auto c = p.deliver(*b);
    if (!c) { CHECK(false); return; }
    p.composite(*c);
    CHECK_FALSE(p.deliver(*c).has_value());
    CHECK(p.full_atlas);
    CHECK(p.agrees());
    CHECK_EQ(p.height, 2048u);
}

// Another row opened while the atlas reloads: the old worker's result is dropped, whatever extent
// it drew, and the new row's is checked against the setting as it is when that one finishes. Only
// an atlas is extracted again; a failure or another kind of entry is shown as it is.
CM_TEST(mft_list, full_atlas_reload_superseded_by_another_entry) {
    AtlasPreview p;
    load(p, AtlasPreview::kAtlasRow);
    auto old = p.toggle();                      // on
    if (!old) { CHECK(false); return; }
    p.composite(*old);
    auto other = p.open(AtlasPreview::kOtherAtlasRow);
    if (!other) { CHECK(false); return; }
    p.composite(*other);                        // reads "on"
    p.toggle();                                 // off while it loads
    CHECK_FALSE(p.deliver(*old).has_value());   // superseded
    CHECK(p.loading);
    auto redo = p.deliver(*other);
    if (!redo) { CHECK(false); return; }
    CHECK_EQ(redo->row, AtlasPreview::kOtherAtlasRow);
    p.composite(*redo);
    CHECK_FALSE(p.deliver(*redo).has_value());
    CHECK_EQ(p.shown_row, AtlasPreview::kOtherAtlasRow);
    CHECK(p.agrees());
    CHECK_EQ(p.height, 1401u);

    // Not an atlas: the setting changing under it does not matter.
    auto text = p.open(AtlasPreview::kTextRow);
    if (!text) { CHECK(false); return; }
    p.composite(*text);
    p.toggle();
    CHECK_FALSE(p.deliver(*text).has_value());
    CHECK_FALSE(p.loading);
    CHECK_EQ(p.shown_row, AtlasPreview::kTextRow);

    // A failed extraction is reported, not retried, and the row can be opened again.
    auto failed = p.open(AtlasPreview::kAtlasRow);
    if (!failed) { CHECK(false); return; }
    p.composite(*failed, true);
    p.toggle();
    CHECK_FALSE(p.deliver(*failed).has_value());
    CHECK_FALSE(p.loading);
    CHECK_EQ(p.width, 0u);
    CHECK(p.open(AtlasPreview::kAtlasRow).has_value());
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

// The list draws off screen and copies each update in once (UI2 audit F5): without
// LVS_EX_DOUBLEBUFFER a fast scroll smeared its grid lines and half-drew rows, and arriving
// names flickered the Name column. The rest of its look stays as it was.
CM_TEST(mft_list, list_is_double_buffered) {
    List list(3);
    const DWORD ex = ListView_GetExtendedListViewStyle(g_list);
    CHECK((ex & LVS_EX_DOUBLEBUFFER) != 0);
    CHECK((ex & LVS_EX_FULLROWSELECT) != 0);
    CHECK((ex & LVS_EX_GRIDLINES) != 0);
    CHECK((ex & LVS_EX_INFOTIP) != 0);
    const LONG_PTR style = GetWindowLongPtrW(g_list, GWL_STYLE);
    CHECK((style & LVS_OWNERDATA) != 0);
    CHECK((style & LVS_SHOWSELALWAYS) != 0);
}

// Names and guesses arrive in batches; only the rows on screen that show one of them are
// redrawn, and a batch with none on screen redraws nothing.
CM_TEST(mft_list, arriving_names_redraw_only_their_rows_on_screen) {
    List list(500);
    MoveWindow(g_list, 0, 0, 400, 300, FALSE);
    ListView_EnsureVisible(g_list, 0, FALSE);   // it scrolled while it had no height
    CHECK_EQ(ListView_GetTopIndex(g_list), 0);
    const int per_page = ListView_GetCountPerPage(g_list);
    CHECK(per_page > 2);
    CHECK(per_page < 100);
    CHECK_EQ(mft::redraw_rows_showing(g_list, {}), size_t{0});
    CHECK_EQ(mft::redraw_rows_showing(g_list, {1, 3}), size_t{2});      // rows 0 and 2
    CHECK_EQ(mft::redraw_rows_showing(g_list, {450, 9999}), size_t{0}); // off screen, unknown
    ListView_EnsureVisible(g_list, 449, FALSE);
    CHECK_EQ(mft::redraw_rows_showing(g_list, {450, 1}), size_t{1});
    // A sort or filter moves the rows: the ids are found where they are shown now.
    std::vector<uint32_t> ids = {500, 7, 3};
    mft::set_filter(g_list, ids);
    CHECK_EQ(mft::redraw_rows_showing(g_list, {7, 3, 450}), size_t{2});
    mft::redraw_visible_rows(g_list);   // no crash on a short list
    mft::set_filter(g_list, {999999});  // matches nothing: an empty list
    CHECK_EQ(ListView_GetItemCount(g_list), 0);
    CHECK_EQ(mft::redraw_rows_showing(g_list, {7}), size_t{0});
    mft::redraw_visible_rows(g_list);
}

// ------------------------------------------- the selection follows its entry --
//
// The owner: "when it starts to load in entries, it becomes impossible to catch up with
// the entries that you selected or it pushes them away". A filter (a search, a combo, the
// refilter once the asset ages load, an index load) and a sort move the rows: the selected
// entry stays selected at its new row, the view stays on it, and nothing is opened again.

namespace {

int row_px() {
    RECT r{};
    ListView_GetItemRect(g_list, 0, &r, LVIR_BOUNDS);
    return r.bottom - r.top;
}

/// Scrolls so @p row is the top row.
void scroll_top_to(int row) {
    ListView_Scroll(g_list, 0, (row - ListView_GetTopIndex(g_list)) * row_px());
}

/// The selected row's place on screen, in rows from the top row.
int screen_row(const List& l) { return l.selected() - ListView_GetTopIndex(g_list); }

} // namespace

CM_TEST(mft_list, a_filter_keeps_the_selected_entry_where_it_is_on_screen) {
    List l(400);
    MoveWindow(g_list, 0, 0, 400, 300, FALSE);
    CHECK(ListView_GetCountPerPage(g_list) > 6);
    mft::select_row(g_list, 200);                  // base 201, opened by the click
    scroll_top_to(195);
    CHECK_EQ(screen_row(l), 5);
    l.opened.clear();

    // Rows go before it (every third entry below 201 is filtered out), then come back.
    std::vector<uint32_t> fewer;
    for (uint32_t b = 1; b <= 400; ++b)
        if (b >= 201 || b % 3 != 0) fewer.push_back(b);
    mft::set_filter(g_list, fewer);
    CHECK_EQ(l.selected(), 200 - 66);              // the same entry at its new row
    CHECK_EQ(screen_row(l), 5);                    // at the same place on screen
    mft::set_filter(g_list, {});
    CHECK_EQ(l.selected(), 200);
    CHECK_EQ(screen_row(l), 5);
    CHECK_EQ(l.focused(), 200);                    // the keys go on from it
    CHECK(l.opened.empty());                       // it was open already: nothing reloads
}

CM_TEST(mft_list, a_sort_keeps_the_selected_entry_where_it_is_on_screen) {
    List l(400);
    MoveWindow(g_list, 0, 0, 400, 300, FALSE);
    mft::select_row(g_list, 200);
    scroll_top_to(197);
    l.opened.clear();
    auto sort_by_base_id = [] {
        NMLISTVIEW click{};
        click.hdr.code = LVN_COLUMNCLICK;
        click.iSubItem = 1;
        mft::handle_notify(g_list, &click.hdr);
    };
    sort_by_base_id();   // ascending: the same order
    CHECK_EQ(l.selected(), 200);
    CHECK_EQ(screen_row(l), 3);
    sort_by_base_id();   // descending: base 201 goes to row 199
    CHECK_EQ(l.selected(), 199);
    CHECK_EQ(screen_row(l), 3);
    CHECK(l.opened.empty());
}

// Scrolled away from the selection: the view stays where the user put it (on its top
// entry), and is not sent back to the selection.
CM_TEST(mft_list, a_filter_keeps_the_view_the_user_scrolled_to) {
    List l(400);
    MoveWindow(g_list, 0, 0, 400, 300, FALSE);
    mft::select_row(g_list, 10);
    scroll_top_to(300);                            // base 301 at the top
    l.opened.clear();
    std::vector<uint32_t> fewer;
    for (uint32_t b = 1; b <= 400; ++b)
        if (b % 2 == 0 || b > 250) fewer.push_back(b);   // 125 rows go, all above the view
    mft::set_filter(g_list, fewer);
    CHECK_EQ(ListView_GetTopIndex(g_list), 300 - 125);   // base 301 still at the top
    CHECK_EQ(l.selected(), -1);                    // base 11 was filtered out: nothing else selected
    CHECK_EQ(l.focused(), 300 - 125);              // the keys go on from the top row on screen
    CHECK(l.opened.empty());                       // and nothing opened
}
