/// @file
/// @brief The shell's thin scroll bars over the classic controls (src/ui/detail/
///        thin_scroll.h): where the thumb goes, and that a cover sits exactly over each
///        native bar of a list, an edit and the hex view and drags them.
///
/// The windows live in a parent that is never shown; the drag is the mouse messages a
/// real one sends, given to the cover.

#include "test_framework.h"

#include "castlemist/ui/hexview.h"
#include "detail/thin_scroll.h"

#include <commctrl.h>
#include <windows.h>

#include <cstdlib>
#include <string>
#include <vector>

namespace ui = castlemist::ui;

namespace {

/// A hidden top-level window to hold the controls; destroyed with the object.
struct Host {
    Host() {
        INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES};
        InitCommonControlsEx(&icc);
        hwnd = CreateWindowExW(0, L"STATIC", L"", WS_POPUP | WS_CLIPCHILDREN, 0, 0, 640, 480, nullptr, nullptr,
                               GetModuleHandleW(nullptr), nullptr);
    }
    ~Host() {
        if (hwnd) DestroyWindow(hwnd);
    }
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;
    HWND hwnd = nullptr;
};

/// The cover of @p target's vertical or horizontal bar, or null.
HWND cover_of(HWND target, bool vertical) {
    struct Ctx {
        HWND target;
        bool vertical;
        HWND found;
    } ctx{target, vertical, nullptr};
    EnumChildWindows(
        GetParent(target),
        [](HWND h, LPARAM lp) -> BOOL {
            auto& c = *reinterpret_cast<Ctx*>(lp);
            wchar_t cls[64] = L"";
            GetClassNameW(h, cls, 64);
            if (wcscmp(cls, ui::kThinScrollClass) != 0) return TRUE;
            if (reinterpret_cast<HWND>(GetPropW(h, ui::kThinScrollTargetProp)) != c.target) return TRUE;
            if ((GetPropW(h, ui::kThinScrollVerticalProp) != nullptr) != c.vertical) return TRUE;
            c.found = h;
            return FALSE;
        },
        reinterpret_cast<LPARAM>(&ctx));
    return ctx.found;
}

bool shown(HWND h) { return h && (GetWindowLongW(h, GWL_STYLE) & WS_VISIBLE) != 0; }

SCROLLINFO info(HWND target, int which) {
    SCROLLINFO si{};
    si.cbSize = sizeof(si);
    si.fMask = SIF_ALL;
    GetScrollInfo(target, which, &si);
    return si;
}

RECT native_bar(HWND target, bool vertical) {
    SCROLLBARINFO sbi{};
    sbi.cbSize = sizeof(sbi);
    GetScrollBarInfo(target, vertical ? OBJID_VSCROLL : OBJID_HSCROLL, &sbi);
    return sbi.rcScrollBar;
}

/// Presses the cover at @p from along its length, moves to @p to and lets go.
void drag(HWND cover, bool vertical, int from, int to) {
    RECT rc{};
    GetClientRect(cover, &rc);
    const auto at = [&](int along) { return vertical ? MAKELPARAM(rc.right / 2, along) : MAKELPARAM(along, rc.bottom / 2); };
    SendMessageW(cover, WM_LBUTTONDOWN, MK_LBUTTON, at(from));
    SendMessageW(cover, WM_MOUSEMOVE, MK_LBUTTON, at(to));
    SendMessageW(cover, WM_LBUTTONUP, 0, at(to));
}

} // namespace

CM_TEST(ui_thin_scroll, thumb_place_follows_range_page_and_position) {
    // 100 rows, 10 on show, a 200 px track: a tenth of it is under the 24 px floor.
    ui::ThumbPlace t = ui::thin_scroll_thumb(200, 24, 0, 99, 10, 0);
    CHECK_EQ(t.length, 24);
    CHECK_EQ(t.start, 0);
    t = ui::thin_scroll_thumb(200, 24, 0, 99, 10, 90);  // the last position: 99 - 10 + 1
    CHECK_EQ(t.start + t.length, 200);
    t = ui::thin_scroll_thumb(200, 24, 0, 99, 10, 45);
    CHECK_EQ(t.start, 88);
    CHECK_EQ(ui::thin_scroll_thumb(200, 24, 0, 99, 10, 500).start, 176);  // past the end: the end
    CHECK_EQ(ui::thin_scroll_thumb(200, 24, 0, 99, 10, -5).start, 0);
    // Half on show: half the track.
    CHECK_EQ(ui::thin_scroll_thumb(200, 24, 0, 99, 50, 0).length, 100);
    // Nothing to scroll: no thumb.
    CHECK_EQ(ui::thin_scroll_thumb(200, 24, 0, 9, 10, 0).length, 0);
    CHECK_EQ(ui::thin_scroll_thumb(200, 24, 0, 0, 0, 0).length, 0);
    CHECK_EQ(ui::thin_scroll_thumb(0, 24, 0, 99, 10, 0).length, 0);
    // No page (a bar without a proportional thumb): the shortest, over the whole range.
    t = ui::thin_scroll_thumb(200, 24, 0, 100, 0, 100);
    CHECK_EQ(t.length, 24);
    CHECK_EQ(t.start, 176);
    // A track shorter than the floor is all thumb.
    CHECK_EQ(ui::thin_scroll_thumb(16, 24, 0, 99, 10, 0).length, 16);
    // A range that does not start at 0.
    CHECK_EQ(ui::thin_scroll_thumb(200, 24, 10, 109, 10, 100).start, 176);
}

CM_TEST(ui_thin_scroll, a_dragged_thumb_names_its_position) {
    CHECK_EQ(ui::thin_scroll_pos_at(200, 24, 0, 99, 10, 0), 0);
    CHECK_EQ(ui::thin_scroll_pos_at(200, 24, 0, 99, 10, 176), 90);
    CHECK_EQ(ui::thin_scroll_pos_at(200, 24, 0, 99, 10, 88), 45);
    CHECK_EQ(ui::thin_scroll_pos_at(200, 24, 0, 99, 10, -40), 0);    // dragged past the top
    CHECK_EQ(ui::thin_scroll_pos_at(200, 24, 0, 99, 10, 4000), 90);  // and past the bottom
    CHECK_EQ(ui::thin_scroll_pos_at(200, 24, 0, 9, 10, 50), 0);      // nothing to scroll
    CHECK_EQ(ui::thin_scroll_pos_at(200, 24, 10, 109, 10, 176), 100);
    // There and back, over a range far longer than the track (a hex view of a large file).
    for (int pos : {0, 1, 12345, 500000, 999960}) {
        const ui::ThumbPlace t = ui::thin_scroll_thumb(700, 24, 0, 999999, 40, pos);
        const int back = ui::thin_scroll_pos_at(700, 24, 0, 999999, 40, t.start);
        CHECK(std::abs(back - pos) <= 999999 / (700 - 24) + 1);
    }
}

CM_TEST(ui_thin_scroll, covers_sit_over_a_lists_bars_and_drag_it) {
    Host host;
    CHECK(host.hwnd != nullptr);
    const HWND list = CreateWindowExW(0, WC_LISTVIEWW, L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | LVS_REPORT, 10, 10, 300, 200,
                                      host.hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
    CHECK(list != nullptr);
    if (!list) return;
    for (int c = 0; c < 2; ++c) {
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.cx = 400;  // two of them: wider than the list
        wchar_t name[] = L"Column";
        col.pszText = name;
        SendMessageW(list, LVM_INSERTCOLUMNW, static_cast<WPARAM>(c), reinterpret_cast<LPARAM>(&col));
    }
    for (int i = 0; i < 500; ++i) {
        std::wstring text = L"row " + std::to_wstring(i);
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = i;
        item.pszText = text.data();
        SendMessageW(list, LVM_INSERTITEMW, 0, reinterpret_cast<LPARAM>(&item));
    }
    CHECK(cover_of(list, true) == nullptr);

    ui::attach_thin_scroll(list);
    ui::attach_thin_scroll(list);  // twice is once
    const HWND v = cover_of(list, true), h = cover_of(list, false);
    CHECK(v != nullptr && h != nullptr);
    if (!v || !h) return;
    CHECK(shown(v));
    CHECK(shown(h));
    CHECK((GetWindowLongW(list, GWL_STYLE) & WS_CLIPSIBLINGS) != 0);

    // Exactly over the native bars; the vertical one also takes the corner between them.
    RECT vr{}, hr{};
    GetWindowRect(v, &vr);
    GetWindowRect(h, &hr);
    const RECT nv = native_bar(list, true), nh = native_bar(list, false);
    CHECK_EQ(vr.left, nv.left);
    CHECK_EQ(vr.right, nv.right);
    CHECK_EQ(vr.top, nv.top);
    CHECK_EQ(vr.bottom, nh.bottom);
    CHECK(EqualRect(&hr, &nh));

    // A drag down moves the list by rows; back up returns it to the top.
    CHECK_EQ(info(list, SB_VERT).nPos, 0);
    drag(v, true, 8, 88);
    const int after = info(list, SB_VERT).nPos;
    CHECK(after > 50);
    CHECK_EQ(static_cast<int>(SendMessageW(list, LVM_GETTOPINDEX, 0, 0)), after);
    // A press on the track, far from the thumb, brings it there.
    RECT rc{};
    GetClientRect(v, &rc);
    drag(v, true, rc.bottom - 30, rc.bottom - 30);
    CHECK(info(list, SB_VERT).nPos > after);
    drag(v, true, 8, 8);
    CHECK_EQ(info(list, SB_VERT).nPos, 0);
    // The horizontal one, in pixels.
    drag(h, false, 8, 68);
    CHECK(info(list, SB_HORZ).nPos > 0);

    // The covers go with the bars: an emptied list has none.
    SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
    SendMessageW(list, LVM_SETCOLUMNWIDTH, 0, 20);
    SendMessageW(list, LVM_SETCOLUMNWIDTH, 1, 20);
    SendMessageW(v, WM_TIMER, 2, 0);  // its watch, which a hidden window's loop does not run here
    CHECK(!shown(v));
    CHECK(!shown(h));

    ui::detach_thin_scroll(list);
    CHECK(cover_of(list, true) == nullptr);
    CHECK(cover_of(list, false) == nullptr);
}

CM_TEST(ui_thin_scroll, an_edit_and_the_hex_view_are_dragged_too) {
    Host host;
    CHECK(host.hwnd != nullptr);
    // The text preview's kind of edit: read-only, both bars.
    const HWND edit = CreateWindowExW(0, L"EDIT", L"",
                                      WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_READONLY |
                                          ES_AUTOVSCROLL | ES_AUTOHSCROLL,
                                      10, 10, 300, 200, host.hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
    CHECK(edit != nullptr);
    if (!edit) return;
    std::wstring text;
    for (int i = 0; i < 400; ++i)
        text += L"line " + std::to_wstring(i) + L" of a text that is a good deal wider than the box it is shown in\r\n";
    SetWindowTextW(edit, text.c_str());
    ui::attach_thin_scroll(edit);
    const HWND ev = cover_of(edit, true), eh = cover_of(edit, false);
    CHECK(shown(ev));
    CHECK(shown(eh));
    if (ev && eh) {
        drag(ev, true, 8, 108);
        const int line = info(edit, SB_VERT).nPos;
        CHECK(line > 100);
        CHECK_EQ(static_cast<int>(SendMessageW(edit, EM_GETFIRSTVISIBLELINE, 0, 0)), line);
        drag(eh, false, 8, 88);
        CHECK(info(edit, SB_HORZ).nPos > 0);
    }

    // The hex view takes the position by the registered message.
    castlemist::hex::register_class(GetModuleHandleW(nullptr));
    const HWND hex = castlemist::hex::create(host.hwnd, GetModuleHandleW(nullptr), 77, 320, 10, 300, 200);
    CHECK(hex != nullptr);
    if (!hex) return;
    std::vector<uint8_t> bytes(16 * 5000, 0x41);
    castlemist::hex::set_data(hex, bytes.data(), bytes.size());
    ui::attach_thin_scroll(hex);
    const HWND hv = cover_of(hex, true);
    CHECK(shown(hv));
    CHECK(!shown(cover_of(hex, false)));  // it has no horizontal bar
    if (hv) {
        CHECK_EQ(SendMessageW(hex, ui::thin_scroll_set_pos_message(), 1, 1234), LRESULT{1});
        CHECK_EQ(info(hex, SB_VERT).nPos, 1234);
        drag(hv, true, 8, 8);  // a press at the top of the track
        CHECK_EQ(info(hex, SB_VERT).nPos, 0);
        drag(hv, true, 8, 60);
        CHECK(info(hex, SB_VERT).nPos > 500);
    }
    // Destroyed with their control: nothing is left in the parent.
    DestroyWindow(hex);
    CHECK(cover_of(hex, true) == nullptr);
}
