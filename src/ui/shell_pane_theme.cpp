/// @file
/// @brief The preview pane's stock controls under the browser shell
///        (detail/shell_pane_theme.h).
///
/// A list view's header is a themed control: DarkMode_Explorer leaves it white on
/// most builds, so its items are drawn here (NM_CUSTOMDRAW, which the header sends
/// to its list view). A drop-down list paints its closed box white whatever
/// WM_CTLCOLOR* answers, so that box is painted here too; its list is a list box,
/// which does take the palette (WM_CTLCOLORLISTBOX).

#include "detail/shell_pane_theme.h"

#include <commctrl.h>

#include <algorithm>
#include <string>

#include "castlemist/ui/theme.h"

namespace castlemist::ui {

namespace {

constexpr UINT_PTR kListSubclass = 0x434D5048;      // "CMPH"
constexpr UINT_PTR kComboSubclass = 0x434D5043;     // "CMPC"
constexpr UINT_PTR kSplitterSubclass = 0x434D5053;  // "CMPS"

void fill(HDC dc, const RECT& rc, COLORREF colour) {
    SetBkColor(dc, colour);
    ExtTextOutW(dc, 0, 0, ETO_OPAQUE, &rc, nullptr, 0, nullptr);
}

/// A header's band with its bottom hairline.
void fill_header(HDC dc, const RECT& rc) {
    fill(dc, rc, kColBand);
    fill(dc, RECT{rc.left, rc.bottom - 1, rc.right, rc.bottom}, kColBorder);
}

LRESULT draw_header(HWND header, NMCUSTOMDRAW* cd) {
    switch (cd->dwDrawStage) {
    case CDDS_PREPAINT: return CDRF_NOTIFYITEMDRAW | CDRF_NOTIFYPOSTPAINT;
    case CDDS_ITEMPREPAINT: {
        wchar_t text[128] = L"";
        HDITEMW item{};
        item.mask = HDI_TEXT | HDI_FORMAT;
        item.pszText = text;
        item.cchTextMax = 128;
        SendMessageW(header, HDM_GETITEMW, cd->dwItemSpec, reinterpret_cast<LPARAM>(&item));
        const RECT rc = cd->rc;
        fill_header(cd->hdc, rc);
        // The column's edge: a short hairline, as the shell's own list header has.
        fill(cd->hdc, RECT{rc.right - 1, rc.top + 6, rc.right, rc.bottom - 6}, kColBorder);
        RECT tr{rc.left + 8, rc.top, rc.right - 8, rc.bottom - 1};
        const int sort = (item.fmt & HDF_SORTUP) ? 1 : (item.fmt & HDF_SORTDOWN) ? -1 : 0;
        if (sort) tr.right -= 12;
        const int justify = item.fmt & HDF_JUSTIFYMASK;
        const UINT align = justify == HDF_RIGHT ? DT_RIGHT : justify == HDF_CENTER ? DT_CENTER : DT_LEFT;
        SetBkMode(cd->hdc, TRANSPARENT);
        SetTextColor(cd->hdc, sort ? kColText : kColSubtle);
        DrawTextW(cd->hdc, text, -1, &tr, align | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
        if (sort) {
            // The sorted column's arrow: three shrinking rows of pixels.
            const int cx = rc.right - 13, cy = (rc.top + rc.bottom) / 2;
            for (int i = 0; i < 3; ++i) {
                const int y = sort > 0 ? cy + 1 - i : cy - 1 + i;
                fill(cd->hdc, RECT{cx - (2 - i), y, cx + (2 - i) + 1, y + 1}, kColSubtle);
            }
        }
        return CDRF_SKIPDEFAULT;
    }
    case CDDS_POSTPAINT: {
        // What is right of the last column.
        RECT rc{};
        GetClientRect(header, &rc);
        const int n = static_cast<int>(SendMessageW(header, HDM_GETITEMCOUNT, 0, 0));
        int right = 0;
        for (int i = 0; i < n; ++i) {
            RECT ir{};
            if (SendMessageW(header, HDM_GETITEMRECT, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(&ir)))
                right = std::max(right, static_cast<int>(ir.right));
        }
        if (right < rc.right) fill_header(cd->hdc, RECT{right, rc.top, rc.right, rc.bottom});
        return CDRF_DODEFAULT;
    }
    default: return CDRF_DODEFAULT;
    }
}

LRESULT CALLBACK list_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, UINT_PTR, DWORD_PTR) {
    if (msg == WM_NOTIFY) {
        auto* nm = reinterpret_cast<NMHDR*>(lparam);
        if (nm->code == NM_CUSTOMDRAW && nm->hwndFrom == ListView_GetHeader(hwnd))
            return draw_header(nm->hwndFrom, reinterpret_cast<NMCUSTOMDRAW*>(lparam));
    } else if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, list_proc, kListSubclass);
    }
    return DefSubclassProc(hwnd, msg, wparam, lparam);
}

/// The closed box of a drop-down list: the palette's field, the item on show and
/// a chevron.
void paint_combo(HWND hwnd, HDC dc) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const bool enabled = IsWindowEnabled(hwnd) != FALSE;
    const bool active = GetFocus() == hwnd || SendMessageW(hwnd, CB_GETDROPPEDSTATE, 0, 0) != 0;
    fill(dc, rc, active ? kColAccent : kColBorder);
    fill(dc, RECT{rc.left + 1, rc.top + 1, rc.right - 1, rc.bottom - 1}, kColPanel);

    std::wstring text;
    const LRESULT sel = SendMessageW(hwnd, CB_GETCURSEL, 0, 0);
    if (sel != CB_ERR) {
        const LRESULT len = SendMessageW(hwnd, CB_GETLBTEXTLEN, static_cast<WPARAM>(sel), 0);
        if (len != CB_ERR && len > 0) {
            text.resize(static_cast<size_t>(len) + 1);
            const LRESULT got =
                SendMessageW(hwnd, CB_GETLBTEXT, static_cast<WPARAM>(sel), reinterpret_cast<LPARAM>(text.data()));
            text.resize(got == CB_ERR ? 0 : static_cast<size_t>(got));
        }
    }
    const HFONT font = reinterpret_cast<HFONT>(SendMessageW(hwnd, WM_GETFONT, 0, 0));
    const HGDIOBJ old = SelectObject(dc, font ? static_cast<HGDIOBJ>(font) : GetStockObject(DEFAULT_GUI_FONT));
    RECT tr{rc.left + 8, rc.top, rc.right - 24, rc.bottom};
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, enabled ? kColText : kColSubtle);
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &tr,
              DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(dc, old);

    // The chevron: two strokes meeting at the bottom.
    const int cx = rc.right - 13, cy = (rc.top + rc.bottom) / 2 + 2;
    const HPEN pen = CreatePen(PS_SOLID, 1, kColSubtle);
    const HGDIOBJ old_pen = SelectObject(dc, pen);
    MoveToEx(dc, cx - 4, cy - 4, nullptr);
    LineTo(dc, cx, cy);
    LineTo(dc, cx + 5, cy - 5);
    SelectObject(dc, old_pen);
    DeleteObject(pen);
}

LRESULT CALLBACK combo_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, UINT_PTR, DWORD_PTR) {
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        const HDC dc = BeginPaint(hwnd, &ps);
        paint_combo(hwnd, dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
    case WM_ENABLE:
    case CB_SETCURSEL: {
        // The stock box draws these changes itself, outside WM_PAINT.
        const LRESULT r = DefSubclassProc(hwnd, msg, wparam, lparam);
        InvalidateRect(hwnd, nullptr, FALSE);
        return r;
    }
    case WM_NCDESTROY: RemoveWindowSubclass(hwnd, combo_proc, kComboSubclass); break;
    default: break;
    }
    return DefSubclassProc(hwnd, msg, wparam, lparam);
}

/// A splitter between two panes (splitter.cpp paints it in the system's shadow
/// grey): the pane's background with a hairline along its middle.
LRESULT CALLBACK splitter_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, UINT_PTR, DWORD_PTR) {
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        const HDC dc = BeginPaint(hwnd, &ps);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        fill(dc, rc, kColBg);
        if (rc.right - rc.left < rc.bottom - rc.top) {
            const int x = (rc.left + rc.right) / 2;
            fill(dc, RECT{x, rc.top, x + 1, rc.bottom}, kColBorder);
        } else {
            const int y = (rc.top + rc.bottom) / 2;
            fill(dc, RECT{rc.left, y, rc.right, y + 1}, kColBorder);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(hwnd, splitter_proc, kSplitterSubclass);
    return DefSubclassProc(hwnd, msg, wparam, lparam);
}

/// Takes @p bits out of a window's (extended) style; true when it had any.
bool drop_style(HWND hwnd, int index, LONG_PTR bits) {
    const LONG_PTR style = GetWindowLongPtrW(hwnd, index);
    if (!(style & bits)) return false;
    SetWindowLongPtrW(hwnd, index, style & ~bits);
    return true;
}

BOOL CALLBACK dress_cb(HWND child, LPARAM lparam) {
    const HWND core = reinterpret_cast<HWND>(lparam);
    if (GetParent(child) != core) return TRUE;
    wchar_t cls[64] = L"";
    GetClassNameW(child, cls, 64);
    const bool list = lstrcmpiW(cls, WC_LISTVIEWW) == 0;
    const bool edit = lstrcmpiW(cls, WC_EDITW) == 0;

    // The sunken edge is drawn light in every theme. An edit keeps its own: the
    // field of a text box is what tells it from a label.
    if (!edit && drop_style(child, GWL_EXSTYLE, WS_EX_CLIENTEDGE))
        SetWindowPos(child, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    if (list) {
        ListView_SetExtendedListViewStyleEx(child, LVS_EX_GRIDLINES, 0);
        SetWindowSubclass(child, list_proc, kListSubclass, 0);
        if (const HWND header = ListView_GetHeader(child)) InvalidateRect(header, nullptr, TRUE);
    } else if (lstrcmpiW(cls, WC_COMBOBOXW) == 0 &&
               (GetWindowLongPtrW(child, GWL_STYLE) & 0x3) == CBS_DROPDOWNLIST) {
        SetWindowSubclass(child, combo_proc, kComboSubclass, 0);
        InvalidateRect(child, nullptr, TRUE);
    } else if (lstrcmpiW(cls, L"Gw2Splitter") == 0) {
        SetWindowSubclass(child, splitter_proc, kSplitterSubclass, 0);
        InvalidateRect(child, nullptr, TRUE);
    }
    return TRUE;
}

} // namespace

void theme_embedded_pane(HWND core) {
    if (!core) return;
    EnumChildWindows(core, dress_cb, reinterpret_cast<LPARAM>(core));
}

} // namespace castlemist::ui
