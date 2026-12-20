/// @file
/// @brief The shell's thin scroll bars over the classic controls' native ones
///        (detail/thin_scroll.h).

#include "detail/thin_scroll.h"

#include "castlemist/ui/theme.h"

#include <commctrl.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cwchar>
#include <vector>

namespace castlemist::ui {

// ------------------------------------------------------------- the pure part --

namespace {

/// The last position a bar can be at: SCROLLINFO's nMax counts the page in.
int last_pos(int range_min, int range_max, unsigned page) {
    const long long top = static_cast<long long>(range_max) - (page > 0 ? static_cast<long long>(page) - 1 : 0);
    return static_cast<int>(std::max<long long>(range_min, top));
}

} // namespace

ThumbPlace thin_scroll_thumb(int track_len, int min_len, int range_min, int range_max, unsigned page, int pos) {
    ThumbPlace t;
    const long long range = static_cast<long long>(range_max) - range_min + 1;
    const int last = last_pos(range_min, range_max, page);
    if (track_len <= 0 || range <= 0 || last <= range_min) return t;
    const long long proportional = page > 0 ? static_cast<long long>(track_len) * page / range : 0;
    t.length = static_cast<int>(std::clamp<long long>(proportional, std::min(min_len, track_len), track_len));
    const int travel = track_len - t.length;
    const int at = std::clamp(pos, range_min, last);
    t.start = static_cast<int>(std::llround(static_cast<double>(travel) * (static_cast<double>(at) - range_min) /
                                            (static_cast<double>(last) - range_min)));
    return t;
}

int thin_scroll_pos_at(int track_len, int min_len, int range_min, int range_max, unsigned page, int start) {
    const ThumbPlace t = thin_scroll_thumb(track_len, min_len, range_min, range_max, page, range_min);
    const int last = last_pos(range_min, range_max, page);
    const int travel = track_len - t.length;
    if (t.length == 0 || travel <= 0) return range_min;
    const double f = std::clamp(static_cast<double>(start) / travel, 0.0, 1.0);
    return static_cast<int>(std::llround(range_min + f * (static_cast<double>(last) - range_min)));
}

UINT thin_scroll_set_pos_message() {
    static const UINT message = RegisterWindowMessageW(L"CmThinScrollSetPos");
    return message;
}

// ------------------------------------------------------------------ the cover --

namespace {

constexpr UINT_PTR kSubclassId = 0x7453;  // on the target
constexpr UINT_PTR kGrowTimer = 1;        // the thumb widening or narrowing
constexpr UINT_PTR kWatchTimer = 2;       // what no message of the target tells
constexpr UINT kWatchMs = 200;
constexpr UINT kGrowMs = 15;
constexpr float kGrowSeconds = 0.12f;     // Theme.fade
constexpr wchar_t kPairProp[] = L"CmThinScrollPair";

struct Pair;

struct Bar {
    HWND hwnd = nullptr;
    Pair* pair = nullptr;
    bool vertical = true;
    bool hover = false;
    bool pressed = false;
    bool tracking = false;  // TrackMouseEvent is armed
    float grow = 0.0f;      // 0 thin .. 1 wide
    int grab = 0;           // from the thumb's start to the pointer, while dragged
    int corner = 0;         // the size box it also covers (vertical, both bars on show)
    SCROLLINFO seen{};      // what was last painted
    bool seen_enabled = true;
};

/// The two covers of one control.
struct Pair {
    HWND target = nullptr;
    Bar bars[2];  // vertical, horizontal
    bool syncing = false;
};

int scaled(HWND hwnd, int px) {
    const UINT dpi = GetDpiForWindow(hwnd);
    return MulDiv(px, dpi ? static_cast<int>(dpi) : 96, 96);
}

bool class_is(HWND hwnd, const wchar_t* name) {
    wchar_t cls[64] = L"";
    GetClassNameW(hwnd, cls, 64);
    return lstrcmpiW(cls, name) == 0;
}

SCROLLINFO info_of(const Bar& b) {
    SCROLLINFO si{};
    si.cbSize = sizeof(si);
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    GetScrollInfo(b.pair->target, b.vertical ? SB_VERT : SB_HORZ, &si);
    return si;
}

/// The colour the control paints its own background in, so the cover reads as its edge.
COLORREF background_of(HWND target) {
    if (class_is(target, WC_LISTVIEWW)) {
        const COLORREF c = static_cast<COLORREF>(SendMessageW(target, LVM_GETBKCOLOR, 0, 0));
        return c == CLR_NONE ? kColPanel : c;
    }
    if (class_is(target, WC_TREEVIEWW)) {
        const COLORREF c = static_cast<COLORREF>(SendMessageW(target, TVM_GETBKCOLOR, 0, 0));
        return c == static_cast<COLORREF>(-1) ? GetSysColor(COLOR_WINDOW) : c;
    }
    if (class_is(target, WC_EDITW)) {
        // What its parent answers for it: a read-only edit asks as a static does.
        const bool readonly = (GetWindowLongW(target, GWL_STYLE) & ES_READONLY) != 0;
        HDC screen = GetDC(target);
        COLORREF c = kColPanel;
        if (screen) {
            const HBRUSH brush = reinterpret_cast<HBRUSH>(
                SendMessageW(GetParent(target), readonly ? WM_CTLCOLORSTATIC : WM_CTLCOLOREDIT,
                             reinterpret_cast<WPARAM>(screen), reinterpret_cast<LPARAM>(target)));
            LOGBRUSH lb{};
            if (brush && GetObjectW(brush, sizeof(lb), &lb) == sizeof(lb) && lb.lbStyle == BS_SOLID) c = lb.lbColor;
            ReleaseDC(target, screen);
        }
        return c;
    }
    return kColPanel;  // the hex view and the texture strip
}

struct Track {
    int start = 0;   // along the bar
    int length = 0;
    int min_thumb = 0;
};

Track track_of(const Bar& b) {
    RECT rc{};
    GetClientRect(b.hwnd, &rc);
    const int along = (b.vertical ? rc.bottom : rc.right) - b.corner;
    const int pad = scaled(b.hwnd, 2);
    Track t;
    t.start = pad;
    t.length = std::max(0, along - 2 * pad);
    t.min_thumb = scaled(b.hwnd, 24);
    return t;
}

ThumbPlace thumb_of(const Bar& b, const SCROLLINFO& si) {
    const Track t = track_of(b);
    ThumbPlace p = thin_scroll_thumb(t.length, t.min_thumb, si.nMin, si.nMax, si.nPage, si.nPos);
    p.start += t.start;
    return p;
}

// ---- scrolling the control to a position

int pos_now(const Bar& b) { return info_of(b).nPos; }

void send_scroll(const Bar& b, int code, int pos = 0) {
    SendMessageW(b.pair->target, b.vertical ? WM_VSCROLL : WM_HSCROLL,
                 MAKEWPARAM(static_cast<WORD>(code), static_cast<WORD>(pos)), 0);
}

/// By lines and pages, for a control that would not go straight to @p want.
void step_to(const Bar& b, int want) {
    for (int i = 0; i < 400; ++i) {
        const SCROLLINFO si = info_of(b);
        const int diff = want - si.nPos;
        if (diff == 0) return;
        const int page = std::max(1, static_cast<int>(si.nPage));
        const bool by_page = std::abs(diff) >= page;
        send_scroll(b, diff > 0 ? (by_page ? SB_PAGEDOWN : SB_LINEDOWN) : (by_page ? SB_PAGEUP : SB_LINEUP));
        const int after = pos_now(b);
        // Stuck, or past it (a line is more than one unit): close enough.
        if (after == si.nPos || (after - want > 0) != (si.nPos - want > 0)) return;
    }
}

void scroll_to(const Bar& b, int want) {
    const HWND target = b.pair->target;
    const SCROLLINFO si = info_of(b);
    want = std::clamp(want, si.nMin, last_pos(si.nMin, si.nMax, si.nPage));
    if (want == si.nPos) return;
    // A control of our own takes the position as it is.
    if (SendMessageW(target, thin_scroll_set_pos_message(), b.vertical ? 1 : 0, want) != 0) return;

    const int delta = want - si.nPos;
    if (class_is(target, WC_LISTVIEWW)) {
        if (!b.vertical) {
            SendMessageW(target, LVM_SCROLL, static_cast<WPARAM>(delta), 0);
        } else if (SendMessageW(target, LVM_GETVIEW, 0, 0) == LV_VIEW_DETAILS) {
            // A report view scrolls by rows: LVM_SCROLL takes pixels and rounds to them.
            RECT row{};
            row.left = LVIR_BOUNDS;
            const int top = static_cast<int>(SendMessageW(target, LVM_GETTOPINDEX, 0, 0));
            if (SendMessageW(target, LVM_GETITEMRECT, static_cast<WPARAM>(std::max(0, top)), reinterpret_cast<LPARAM>(&row)) &&
                row.bottom > row.top)
                SendMessageW(target, LVM_SCROLL, 0, static_cast<LPARAM>(delta) * (row.bottom - row.top));
        } else {
            SendMessageW(target, LVM_SCROLL, 0, static_cast<LPARAM>(delta));
        }
    } else if (class_is(target, WC_EDITW) && b.vertical) {
        SendMessageW(target, EM_LINESCROLL, 0, static_cast<LPARAM>(delta));  // its positions are lines
    } else {
        // The edit's horizontal bar and the tree view take the position in the message
        // (16 bits of it, which is why the result is checked).
        send_scroll(b, SB_THUMBPOSITION, want);
        send_scroll(b, SB_ENDSCROLL);
    }
    if (pos_now(b) != want) step_to(b, want);
}

// ---- painting

COLORREF mix(COLORREF a, COLORREF b, float t) {
    const auto ch = [t](int x, int y) { return static_cast<BYTE>(std::lround(x + (y - x) * t)); };
    return RGB(ch(GetRValue(a), GetRValue(b)), ch(GetGValue(a), GetGValue(b)), ch(GetBValue(a), GetBValue(b)));
}

void paint(Bar& b) {
    PAINTSTRUCT ps;
    const HDC dc = BeginPaint(b.hwnd, &ps);
    RECT rc{};
    GetClientRect(b.hwnd, &rc);
    const int w = rc.right, h = rc.bottom;
    if (w <= 0 || h <= 0) {
        EndPaint(b.hwnd, &ps);
        return;
    }
    const COLORREF bg = background_of(b.pair->target);
    std::vector<uint32_t> px(static_cast<size_t>(w) * static_cast<size_t>(h),
                             static_cast<uint32_t>(GetRValue(bg) << 16 | GetGValue(bg) << 8 | GetBValue(bg)));

    const SCROLLINFO si = info_of(b);
    b.seen = si;
    b.seen_enabled = IsWindowEnabled(b.pair->target) != FALSE;
    const ThumbPlace t = thumb_of(b, si);
    if (t.length > 0 && b.seen_enabled) {
        // Theme.thumb and Theme.thumb-hover (theme.slint); the accent while it is held.
        const COLORREF idle = g_theme_is_dark ? RGB(0x3A, 0x40, 0x50) : RGB(0xC4, 0xC8, 0xD0);
        const COLORREF hot = g_theme_is_dark ? RGB(0x5A, 0x62, 0x75) : RGB(0xA0, 0xA6, 0xB2);
        const COLORREF colour = b.pressed ? kColAccent : mix(idle, hot, b.grow);
        const UINT dpi = GetDpiForWindow(b.hwnd);
        const float scale = static_cast<float>(dpi ? dpi : 96) / 96.0f;
        const float thick = (5.0f + 3.0f * (b.pressed ? 1.0f : b.grow)) * scale;
        const float r = thick / 2.0f;
        // A capsule along the bar, centred across it; each pixel by how much of it is inside.
        const float across = static_cast<float>(b.vertical ? w : h) / 2.0f;
        const float a0 = static_cast<float>(t.start) + r, a1 = static_cast<float>(t.start + t.length) - r;
        const int lo = std::max(0, t.start - 1), hi = std::min(b.vertical ? h : w, t.start + t.length + 1);
        const int c0 = std::max(0, static_cast<int>(std::floor(across - r - 1.0f)));
        const int c1 = std::min(b.vertical ? w : h, static_cast<int>(std::ceil(across + r + 1.0f)));
        for (int along = lo; along < hi; ++along)
            for (int cross = c0; cross < c1; ++cross) {
                const float pa = static_cast<float>(along) + 0.5f, pc = static_cast<float>(cross) + 0.5f;
                const float da = pa < a0 ? a0 - pa : pa > a1 ? pa - a1 : 0.0f;
                const float d = std::sqrt(da * da + (pc - across) * (pc - across));
                const float cover = std::clamp(r - d + 0.5f, 0.0f, 1.0f);
                if (cover <= 0.0f) continue;
                const COLORREF c = mix(bg, colour, cover);
                const int x = b.vertical ? cross : along, y = b.vertical ? along : cross;
                px[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] =
                    static_cast<uint32_t>(GetRValue(c) << 16 | GetGValue(c) << 8 | GetBValue(c));
            }
    }
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;  // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    SetDIBitsToDevice(dc, 0, 0, static_cast<DWORD>(w), static_cast<DWORD>(h), 0, 0, 0, static_cast<UINT>(h), px.data(), &bi,
                      DIB_RGB_COLORS);
    EndPaint(b.hwnd, &ps);
}

// ---- following the control

bool bar_on_show(HWND target, bool vertical, RECT& screen) {
    SCROLLBARINFO sbi{};
    sbi.cbSize = sizeof(sbi);
    if (!GetScrollBarInfo(target, vertical ? OBJID_VSCROLL : OBJID_HSCROLL, &sbi)) return false;
    if (sbi.rgstate[0] & (STATE_SYSTEM_INVISIBLE | STATE_SYSTEM_OFFSCREEN)) return false;
    screen = sbi.rcScrollBar;
    return screen.right > screen.left && screen.bottom > screen.top;
}

/// True when @p bar is drawn over @p target: among the siblings above it.
bool is_above(HWND bar, HWND target) {
    for (HWND h = GetWindow(target, GW_HWNDPREV); h; h = GetWindow(h, GW_HWNDPREV))
        if (h == bar) return true;
    return false;
}

/// Puts each cover over its native bar, or hides it with the bar, and repaints one
/// whose range or position moved.
void sync(Pair& pair) {
    if (pair.syncing || !IsWindow(pair.target)) return;
    pair.syncing = true;
    const HWND target = pair.target, parent = GetParent(target);
    const bool target_shown = (GetWindowLongW(target, GWL_STYLE) & WS_VISIBLE) != 0;
    RECT vr{}, hr{};
    const bool v_on = target_shown && bar_on_show(target, true, vr);
    const bool h_on = target_shown && bar_on_show(target, false, hr);
    for (Bar& b : pair.bars) {
        if (!b.hwnd) continue;
        const bool on = b.vertical ? v_on : h_on;
        if (!on) {
            if (GetWindowLongW(b.hwnd, GWL_STYLE) & WS_VISIBLE) ShowWindow(b.hwnd, SW_HIDE);
            continue;
        }
        RECT want = b.vertical ? vr : hr;
        const int corner = b.vertical && h_on ? static_cast<int>(hr.bottom - vr.bottom) : 0;
        if (corner > 0) want.bottom = hr.bottom;  // the size box between the two bars
        MapWindowPoints(nullptr, parent, reinterpret_cast<POINT*>(&want), 2);
        RECT have{};
        GetWindowRect(b.hwnd, &have);
        MapWindowPoints(nullptr, parent, reinterpret_cast<POINT*>(&have), 2);
        const bool shown = (GetWindowLongW(b.hwnd, GWL_STYLE) & WS_VISIBLE) != 0;
        const bool above = is_above(b.hwnd, target);
        if (!shown || !above || !EqualRect(&want, &have) || corner != b.corner) {
            b.corner = std::max(0, corner);
            // Directly over the control: under whatever else is drawn over it.
            const HWND over = GetWindow(target, GW_HWNDPREV);
            SetWindowPos(b.hwnd, above ? nullptr : (over ? over : HWND_TOP), want.left, want.top, want.right - want.left,
                         want.bottom - want.top, SWP_NOACTIVATE | SWP_SHOWWINDOW | (above ? SWP_NOZORDER : 0));
            InvalidateRect(b.hwnd, nullptr, FALSE);
            continue;
        }
        const SCROLLINFO si = info_of(b);
        if (si.nMin != b.seen.nMin || si.nMax != b.seen.nMax || si.nPage != b.seen.nPage || si.nPos != b.seen.nPos ||
            (IsWindowEnabled(target) != FALSE) != b.seen_enabled)
            InvalidateRect(b.hwnd, nullptr, FALSE);
    }
    pair.syncing = false;
}

LRESULT CALLBACK target_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR data) {
    auto* pair = reinterpret_cast<Pair*>(data);
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, target_proc, id);
        RemovePropW(hwnd, kPairProp);
        for (Bar& b : pair->bars)
            if (b.hwnd) DestroyWindow(b.hwnd);
        delete pair;
        return DefSubclassProc(hwnd, msg, wparam, lparam);
    }
    const LRESULT result = DefSubclassProc(hwnd, msg, wparam, lparam);
    switch (msg) {
    case WM_PAINT:  // whatever scrolled it has it repaint
    case WM_NCPAINT:
    case WM_WINDOWPOSCHANGED:
    case WM_SHOWWINDOW:
    case WM_STYLECHANGED:
    case WM_ENABLE:
    case WM_VSCROLL:
    case WM_HSCROLL:
    case WM_MOUSEWHEEL:
    case WM_KEYDOWN:
    case WM_THEMECHANGED:
        sync(*pair);
        break;
    default:
        break;
    }
    return result;
}

Bar* bar_of(HWND hwnd) { return reinterpret_cast<Bar*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA)); }

void set_hover(Bar& b, bool hover) {
    if (b.hover == hover) return;
    b.hover = hover;
    SetTimer(b.hwnd, kGrowTimer, kGrowMs, nullptr);
}

LRESULT CALLBACK bar_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg == WM_NCCREATE) {
        const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lparam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
    Bar* b = bar_of(hwnd);
    if (!b) return DefWindowProcW(hwnd, msg, wparam, lparam);
    const auto along = [b](LPARAM lp) { return b->vertical ? GET_Y_LPARAM(lp) : GET_X_LPARAM(lp); };
    switch (msg) {
    case WM_NCDESTROY:
        // Gone before its control (their parent is closing): the pair forgets it.
        RemovePropW(hwnd, kThinScrollTargetProp);
        RemovePropW(hwnd, kThinScrollVerticalProp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        b->hwnd = nullptr;
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paint(*b); return 0;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;  // as a real scroll bar: the focus stays where it is
    case WM_MOUSEMOVE: {
        if (!b->tracking) {
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
            b->tracking = TrackMouseEvent(&tme) != FALSE;
        }
        set_hover(*b, true);
        if (b->pressed) {
            const Track t = track_of(*b);
            const SCROLLINFO si = info_of(*b);
            scroll_to(*b, thin_scroll_pos_at(t.length, t.min_thumb, si.nMin, si.nMax, si.nPage, along(lparam) - b->grab - t.start));
            InvalidateRect(hwnd, nullptr, FALSE);
            UpdateWindow(hwnd);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        b->tracking = false;
        if (!b->pressed) set_hover(*b, false);
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
        if (!IsWindowEnabled(b->pair->target)) return 0;
        const Track t = track_of(*b);
        SCROLLINFO si = info_of(*b);
        ThumbPlace thumb = thumb_of(*b, si);
        if (thumb.length == 0) return 0;
        const int at = along(lparam);
        if (at < thumb.start || at >= thumb.start + thumb.length) {
            // A press off the thumb brings its middle there first, then drags from it.
            scroll_to(*b, thin_scroll_pos_at(t.length, t.min_thumb, si.nMin, si.nMax, si.nPage,
                                             at - thumb.length / 2 - t.start));
            si = info_of(*b);
            thumb = thumb_of(*b, si);
        }
        b->grab = std::clamp(at - thumb.start, 0, thumb.length);
        b->pressed = true;
        SetCapture(hwnd);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONUP:
        if (b->pressed) ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED: {
        if (!b->pressed) return 0;
        b->pressed = false;
        POINT pt{};
        GetCursorPos(&pt);
        RECT wr{};
        GetWindowRect(hwnd, &wr);
        if (!PtInRect(&wr, pt)) set_hover(*b, false);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL:
        return SendMessageW(b->pair->target, msg, wparam, lparam);
    case WM_TIMER:
        if (wparam == kGrowTimer) {
            const float step = static_cast<float>(kGrowMs) / 1000.0f / kGrowSeconds;
            const float goal = b->hover || b->pressed ? 1.0f : 0.0f;
            b->grow = goal > b->grow ? std::min(goal, b->grow + step) : std::max(goal, b->grow - step);
            if (b->grow == goal) KillTimer(hwnd, kGrowTimer);
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (wparam == kWatchTimer) {
            sync(*b->pair);
        }
        return 0;
    default: break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

void register_class() {
    static bool registered = false;
    if (registered) return;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = bar_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kThinScrollClass;
    RegisterClassExW(&wc);
    registered = true;
}

} // namespace

void attach_thin_scroll(HWND target) {
    if (!target || !IsWindow(target) || GetPropW(target, kPairProp)) return;
    const HWND parent = GetParent(target);
    if (!parent) return;
    register_class();
    auto* pair = new Pair();
    pair->target = target;
    for (int i = 0; i < 2; ++i) {
        Bar& b = pair->bars[i];
        b.pair = pair;
        b.vertical = i == 0;
        b.hwnd = CreateWindowExW(WS_EX_NOPARENTNOTIFY, kThinScrollClass, L"", WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 0, 0, parent,
                                 nullptr, GetModuleHandleW(nullptr), &b);
        if (!b.hwnd) continue;
        SetPropW(b.hwnd, kThinScrollTargetProp, target);
        if (b.vertical) SetPropW(b.hwnd, kThinScrollVerticalProp, reinterpret_cast<HANDLE>(static_cast<INT_PTR>(1)));
    }
    SetPropW(target, kPairProp, pair);
    // The control must not paint its own bar through the cover.
    SetWindowLongPtrW(target, GWL_STYLE, GetWindowLongPtrW(target, GWL_STYLE) | WS_CLIPSIBLINGS);
    SetWindowSubclass(target, target_proc, kSubclassId, reinterpret_cast<DWORD_PTR>(pair));
    // SetScrollInfo tells the control nothing: a range that changed with no repaint is
    // caught here.
    if (pair->bars[0].hwnd) SetTimer(pair->bars[0].hwnd, kWatchTimer, kWatchMs, nullptr);
    sync(*pair);
}

void detach_thin_scroll(HWND target) {
    if (!target) return;
    auto* pair = reinterpret_cast<Pair*>(GetPropW(target, kPairProp));
    if (!pair) return;
    RemoveWindowSubclass(target, target_proc, kSubclassId);
    RemovePropW(target, kPairProp);
    for (Bar& b : pair->bars)
        if (b.hwnd) DestroyWindow(b.hwnd);
    delete pair;
    RedrawWindow(target, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE);
}

} // namespace castlemist::ui
