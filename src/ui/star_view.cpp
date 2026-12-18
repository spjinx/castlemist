/// @file
/// @brief The STAR star-field preview: a dome or panorama map of a sky's stars,
///        each drawn with its own atlas sprite, additively (gw2-sky.md §8).
///
/// One self-contained child window: a toolbar row (Dome / Panorama, Grid, the
/// size slider, Export CSV..., Open atlas) above the map. The stars are drawn on
/// the CPU (star_view_model.cpp's render_stars) into a cached DIB that is redrawn
/// only when the view's size, projection or star size changes; the grid, the
/// compass, the hover ring and the hover card are GDI on top of it, every paint.

#include "detail/app_state.h"
#include "detail/star_view.h"

#include "castlemist/core/write_atomic.h"
#include "castlemist/ui/theme.h"

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <filesystem>
#include <string>
#include <vector>

namespace castlemist::ui {

namespace {

namespace st = castlemist::ui::stars;

constexpr wchar_t kClassName[] = L"CastlemistStarView";
constexpr UINT_PTR ID_STAR_DOME = 2270;
constexpr UINT_PTR ID_STAR_PANORAMA = 2271;
constexpr UINT_PTR ID_STAR_GRID = 2272;
constexpr UINT_PTR ID_STAR_SIZE = 2273;
constexpr UINT_PTR ID_STAR_CSV = 2274;
constexpr UINT_PTR ID_STAR_ATLAS = 2275;
/// The size slider counts quarter steps of View::size (0.5 .. 8).
constexpr int kSizeSteps = 4;
constexpr int kZoomPx = 72;   // the hover card's sprite zoom

struct StarView {
    HWND hwnd = nullptr;
    HWND dome = nullptr, panorama = nullptr, grid = nullptr, size_label = nullptr, size = nullptr;
    HWND csv = nullptr, atlas_btn = nullptr;

    bool loaded = false;
    st::StarField field;
    st::Image atlas;
    std::vector<uint32_t> atlas_bgra;   // the atlas for StretchDIBits (hover zoom)

    st::Projection proj = st::Projection::Dome;
    bool show_grid = false;
    float star_size = st::kSizeDefault;
    int hover = -1;
    bool tracking = false;

    // The rendered stars, valid for (cache_w, cache_h, cache_proj, cache_size).
    std::vector<uint32_t> pixels;
    int cache_w = -1, cache_h = -1;
    st::Projection cache_proj = st::Projection::Dome;
    float cache_size = -1;
    bool cache_atlas = false;
};

StarView g_sv;

/// The map's area: the client below the toolbar.
RECT canvas_rect() {
    RECT rc{};
    GetClientRect(g_sv.hwnd, &rc);
    rc.top = std::min<LONG>(rc.bottom, kToolbarHeight);
    return rc;
}

st::View current_view() {
    const RECT rc = canvas_rect();
    st::View v;
    v.layout = st::make_layout(g_sv.proj, rc.right - rc.left, rc.bottom - rc.top);
    v.size = g_sv.star_size;
    if (g_sv.atlas.ok()) {
        v.atlas_w = g_sv.atlas.width;
        v.atlas_h = g_sv.atlas.height;
    }
    return v;
}

void update_size_label() {
    wchar_t buf[32];
    std::swprintf(buf, 32, L"Size ×%.2f", static_cast<double>(g_sv.star_size));
    SetWindowTextW(g_sv.size_label, buf);
}

void sync_controls() {
    SendMessageW(g_sv.dome, BM_SETCHECK, g_sv.proj == st::Projection::Dome ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_sv.panorama, BM_SETCHECK, g_sv.proj == st::Projection::Panorama ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_sv.grid, BM_SETCHECK, g_sv.show_grid ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_sv.size, TBM_SETPOS, TRUE, std::lround(g_sv.star_size * kSizeSteps));
    update_size_label();
    EnableWindow(g_sv.csv, g_sv.loaded && g_sv.field.ok() ? TRUE : FALSE);
    EnableWindow(g_sv.atlas_btn, g_sv.loaded && g_sv.field.atlas ? TRUE : FALSE);
}

void place_controls() {
    RECT rc{};
    GetClientRect(g_sv.hwnd, &rc);
    constexpr int y = 3, h = 22;
    int x = kToolbarGap;
    auto put = [&](HWND w, int width) {
        MoveWindow(w, x, y, width, h, TRUE);
        x += width + kToolbarGap;
    };
    put(g_sv.dome, 60);
    put(g_sv.panorama, 80);
    put(g_sv.grid, 50);
    put(g_sv.size_label, 70);
    put(g_sv.size, 120);
    put(g_sv.csv, 100);
    put(g_sv.atlas_btn, 90);
}

/// Redraw the stars into the cache when the view changed.
void ensure_pixels(const st::View& v) {
    const bool atlas = g_sv.atlas.ok();
    if (g_sv.cache_w == v.layout.width && g_sv.cache_h == v.layout.height && g_sv.cache_proj == g_sv.proj &&
        g_sv.cache_size == g_sv.star_size && g_sv.cache_atlas == atlas)
        return;
    st::render_stars(v, g_sv.field, atlas ? &g_sv.atlas : nullptr, g_sv.pixels);
    g_sv.cache_w = v.layout.width;
    g_sv.cache_h = v.layout.height;
    g_sv.cache_proj = g_sv.proj;
    g_sv.cache_size = g_sv.star_size;
    g_sv.cache_atlas = atlas;
}

void invalidate_cache() { g_sv.cache_w = -1; }

BITMAPINFO bgra_info(int w, int h) {
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;   // top row first
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    return bi;
}

void draw_text_at(HDC dc, const wchar_t* text, float cx, float cy, COLORREF colour) {
    SIZE sz{};
    GetTextExtentPoint32W(dc, text, static_cast<int>(std::wcslen(text)), &sz);
    SetTextColor(dc, colour);
    TextOutW(dc, static_cast<int>(std::lround(cx - sz.cx / 2.0f)), static_cast<int>(std::lround(cy - sz.cy / 2.0f)), text,
             static_cast<int>(std::wcslen(text)));
}

/// The horizon (always) and, with Grid on, the alt/az lines: elevation every 30
/// degrees, azimuth every 30 degrees, with their elevation labels.
void draw_grid(HDC dc, const st::Layout& l, int oy) {
    const COLORREF rim = RGB(0x3A, 0x46, 0x5A), line = RGB(0x2A, 0x33, 0x44);
    HPEN rim_pen = CreatePen(PS_SOLID, 1, rim), grid_pen = CreatePen(PS_DOT, 1, line);
    HGDIOBJ old_pen = SelectObject(dc, rim_pen);
    HGDIOBJ old_brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    SetBkMode(dc, TRANSPARENT);
    constexpr double kDeg = 3.14159265358979323846 / 180.0;
    if (l.proj == st::Projection::Dome) {
        auto circle = [&](float r) {
            Ellipse(dc, static_cast<int>(std::lround(l.cx - r)), static_cast<int>(std::lround(l.cy - r)) + oy,
                    static_cast<int>(std::lround(l.cx + r)) + 1, static_cast<int>(std::lround(l.cy + r)) + 1 + oy);
        };
        circle(l.radius);
        if (g_sv.show_grid) {
            SelectObject(dc, grid_pen);
            for (int el = 30; el < 90; el += 30) circle(l.radius * (1 - el / 90.0f));
            for (int az = 0; az < 360; az += 30) {
                float x, y;
                st::project(l, static_cast<float>(az * kDeg), 0.0f, x, y);
                MoveToEx(dc, static_cast<int>(std::lround(l.cx)), static_cast<int>(std::lround(l.cy)) + oy, nullptr);
                LineTo(dc, static_cast<int>(std::lround(x)), static_cast<int>(std::lround(y)) + oy);
            }
            for (int el = 30; el < 90; el += 30) {
                float x, y;   // along the north spoke
                st::project(l, static_cast<float>(-90 * kDeg), static_cast<float>(el * kDeg), x, y);
                draw_text_at(dc, (std::to_wstring(el) + L"°").c_str(), x + 14, y + oy, RGB(0x60, 0x70, 0x88));
            }
        }
    } else {
        Rectangle(dc, static_cast<int>(std::lround(l.left)), static_cast<int>(std::lround(l.top)) + oy,
                  static_cast<int>(std::lround(l.left + l.w)) + 1, static_cast<int>(std::lround(l.top + l.h)) + 1 + oy);
        if (g_sv.show_grid) {
            SelectObject(dc, grid_pen);
            for (int el = 30; el < 90; el += 30) {
                const int y = static_cast<int>(std::lround(l.top + l.h * (1 - el / 90.0f))) + oy;
                MoveToEx(dc, static_cast<int>(std::lround(l.left)), y, nullptr);
                LineTo(dc, static_cast<int>(std::lround(l.left + l.w)), y);
                draw_text_at(dc, (std::to_wstring(el) + L"°").c_str(), l.left - 12, static_cast<float>(y),
                             RGB(0x60, 0x70, 0x88));
            }
            for (int k = 1; k < 12; ++k) {
                const int x = static_cast<int>(std::lround(l.left + l.w * k / 12.0f));
                MoveToEx(dc, x, static_cast<int>(std::lround(l.top)) + oy, nullptr);
                LineTo(dc, x, static_cast<int>(std::lround(l.top + l.h)) + oy);
            }
        }
    }
    SelectObject(dc, old_pen);
    SelectObject(dc, old_brush);
    DeleteObject(rim_pen);
    DeleteObject(grid_pen);
}

void draw_compass(HDC dc, const st::Layout& l, int oy) {
    static const struct { st::Compass c; const wchar_t* name; } kDirs[] = {
        {st::Compass::N, L"N"}, {st::Compass::E, L"E"}, {st::Compass::S, L"S"}, {st::Compass::W, L"W"}};
    SetBkMode(dc, TRANSPARENT);
    for (const auto& d : kDirs) {
        float x, y;
        st::compass_point(l, d.c, x, y);
        draw_text_at(dc, d.name, x, y + oy, d.c == st::Compass::N ? kColAccent : kColSubtle);
    }
    if (l.proj == st::Projection::Panorama)   // north closes the panorama on the right as well
        draw_text_at(dc, L"N", l.left + l.w, l.top + l.h + st::kMargin / 2.0f + oy, kColAccent);
}

/// A ring around the hovered star and the card with its details and sprite.
void draw_hover(HDC dc, const st::View& v, const RECT& canvas) {
    if (g_sv.hover < 0 || static_cast<size_t>(g_sv.hover) >= g_sv.field.stars.size()) return;
    const st::Star& s = g_sv.field.stars[static_cast<size_t>(g_sv.hover)];
    const int oy = canvas.top;
    float x, y;
    if (!st::project(v.layout, s.e0, s.e1, x, y)) return;
    float hu, hv;
    st::sprite_half_px(v, g_sv.field.scale, s, hu, hv);
    const int r = static_cast<int>(std::ceil(std::max(5.0f, std::sqrt(hu * hu + hv * hv) + 3)));
    HPEN ring = CreatePen(PS_SOLID, 1, kColAccent);
    HGDIOBJ old_pen = SelectObject(dc, ring);
    HGDIOBJ old_brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    const int ix = static_cast<int>(std::lround(x)), iy = static_cast<int>(std::lround(y)) + oy;
    Ellipse(dc, ix - r, iy - r, ix + r + 1, iy + r + 1);
    SelectObject(dc, old_brush);
    SelectObject(dc, old_pen);
    DeleteObject(ring);

    const std::wstring text = st::hover_text(g_sv.field, g_sv.hover, v.atlas_w, v.atlas_h);
    RECT tr{0, 0, 600, 0};
    DrawTextW(dc, text.c_str(), -1, &tr, DT_CALCRECT | DT_NOPREFIX);
    const bool zoom = g_sv.atlas.ok();
    const int pad = 8;
    const int w = (tr.right - tr.left) + 2 * pad + (zoom ? kZoomPx + pad : 0);
    const int h = std::max<int>(tr.bottom - tr.top, zoom ? kZoomPx : 0) + 2 * pad;
    // Top-left of the map, or top-right when the star is under that corner.
    int cx = canvas.left + 8, cy = canvas.top + 8;
    if (x < w + 24 && y < h + 24) cx = canvas.right - w - 8;
    RECT card{cx, cy, cx + w, cy + h};
    FillRect(dc, &card, theme_brush(kColCard));
    FrameRect(dc, &card, theme_brush(kColBorder));
    RECT text_rc{cx + pad, cy + pad, cx + pad + (tr.right - tr.left), cy + pad + (tr.bottom - tr.top)};
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, kColText);
    DrawTextW(dc, text.c_str(), -1, &text_rc, DT_NOPREFIX);
    if (zoom) {
        const st::PixelRect pr = st::atlas_rect_px(s, g_sv.atlas.width, g_sv.atlas.height);
        RECT zr{text_rc.right + pad, cy + pad, text_rc.right + pad + kZoomPx, cy + pad + kZoomPx};
        FillRect(dc, &zr, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        if (pr.w > 0 && pr.h > 0) {
            // Nearest-neighbour, aspect kept, centred in the square.
            const float k = static_cast<float>(kZoomPx) / std::max(pr.w, pr.h);
            const int dw = std::max(1, static_cast<int>(pr.w * k)), dh = std::max(1, static_cast<int>(pr.h * k));
            // The rectangle copied out (clamped to the atlas) and stretched whole, so no
            // source-origin convention of a top-down DIB sub-rectangle is involved.
            const int x0 = std::clamp(pr.x, 0, g_sv.atlas.width), y0 = std::clamp(pr.y, 0, g_sv.atlas.height);
            const int sw = std::min(pr.w, g_sv.atlas.width - x0), sh = std::min(pr.h, g_sv.atlas.height - y0);
            if (sw > 0 && sh > 0) {
                std::vector<uint32_t> sprite(static_cast<size_t>(sw) * sh);
                for (int yy = 0; yy < sh; ++yy)
                    std::copy_n(&g_sv.atlas_bgra[static_cast<size_t>(y0 + yy) * g_sv.atlas.width + x0], sw,
                                &sprite[static_cast<size_t>(yy) * sw]);
                const BITMAPINFO bi = bgra_info(sw, sh);
                SetStretchBltMode(dc, COLORONCOLOR);
                StretchDIBits(dc, zr.left + (kZoomPx - dw) / 2, zr.top + (kZoomPx - dh) / 2, dw, dh, 0, 0, sw, sh,
                              sprite.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
            }
        }
        FrameRect(dc, &zr, theme_brush(kColBorder));
    }
}

void paint(HDC target) {
    RECT client{};
    GetClientRect(g_sv.hwnd, &client);
    const int cw = client.right, ch = client.bottom;
    if (cw <= 0 || ch <= 0) return;
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bmp = CreateCompatibleBitmap(target, cw, ch);
    HGDIOBJ old_bmp = SelectObject(dc, bmp);
    ensure_ui_fonts();
    HGDIOBJ old_font = SelectObject(dc, g_ui_font);

    RECT band{0, 0, cw, std::min(ch, kToolbarHeight)};
    FillRect(dc, &band, theme_brush(kColBand));
    const RECT canvas = canvas_rect();
    FillRect(dc, &canvas, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
    if (g_sv.loaded && g_sv.field.ok()) {
        const st::View v = current_view();
        ensure_pixels(v);
        if (!g_sv.pixels.empty()) {
            const BITMAPINFO bi = bgra_info(v.layout.width, v.layout.height);
            SetDIBitsToDevice(dc, 0, canvas.top, v.layout.width, v.layout.height, 0, 0, 0, v.layout.height,
                              g_sv.pixels.data(), &bi, DIB_RGB_COLORS);
        }
        draw_grid(dc, v.layout, canvas.top);
        draw_compass(dc, v.layout, canvas.top);
        draw_hover(dc, v, canvas);
        if (!g_sv.atlas.ok()) {
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, kColSubtle);
            RECT note{canvas.left + 8, canvas.bottom - 24, canvas.right - 8, canvas.bottom - 4};
            DrawTextW(dc, L"Atlas not decoded: stars drawn as dots (see the info panel).", -1, &note,
                      DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
        }
    }
    BitBlt(target, 0, 0, cw, ch, dc, 0, 0, SRCCOPY);
    SelectObject(dc, old_font);
    SelectObject(dc, old_bmp);
    DeleteObject(bmp);
    DeleteDC(dc);
}

void set_hover(int index) {
    if (index == g_sv.hover) return;
    g_sv.hover = index;
    InvalidateRect(g_sv.hwnd, nullptr, FALSE);
}

void on_mouse_move(int mx, int my) {
    if (!g_sv.tracking) {
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, g_sv.hwnd, 0};
        g_sv.tracking = TrackMouseEvent(&tme) != FALSE;
    }
    const RECT canvas = canvas_rect();
    if (!g_sv.loaded || !g_sv.field.ok() || my < canvas.top) {
        set_hover(-1);
        return;
    }
    set_hover(st::hit_test(current_view(), g_sv.field, static_cast<float>(mx), static_cast<float>(my - canvas.top)));
}

/// Export CSV...: every star (format::star_field_csv), written atomically.
void export_csv() {
    if (!g_sv.field.ok()) return;
    std::wstring name = L"star_field";
    if (g_app) {
        const std::vector<uint32_t> fids = get_by_file_id(g_app->data_gw2, g_app->current_mft_index + 1);
        if (!fids.empty()) name += L"_" + std::to_wstring(fids.front());
    }
    wchar_t path[MAX_PATH];
    std::swprintf(path, MAX_PATH, L"%ls.csv", name.c_str());
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_app ? g_app->hwnd_main : g_sv.hwnd;
    ofn.lpstrFilter = L"CSV (*.csv)\0*.csv\0All Files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"csv";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&ofn)) return;
    std::string error;
    if (!castlemist::core::write_atomic(std::filesystem::path(path), castlemist::format::star_field_csv(g_sv.field),
                                        error)) {
        const std::wstring msg = L"Could not write the CSV:\n" + std::wstring(error.begin(), error.end());
        MessageBoxW(ofn.hwndOwner, msg.c_str(), L"castlemist", MB_ICONWARNING | MB_OK);
        return;
    }
    if (g_app) {
        const std::wstring status = L"Wrote " + std::to_wstring(g_sv.field.stars.size()) + L" stars to " + path;
        SetWindowTextW(g_app->hwnd_status_label, status.c_str());
    }
}

LRESULT CALLBACK StarViewProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
    case WM_SIZE:
        place_controls();
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        paint(dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_MOUSEMOVE:
        on_mouse_move(static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)));
        return 0;
    case WM_MOUSELEAVE:
        g_sv.tracking = false;
        set_hover(-1);
        return 0;
    case WM_HSCROLL:
        if (reinterpret_cast<HWND>(lparam) == g_sv.size) {
            const int pos = static_cast<int>(SendMessageW(g_sv.size, TBM_GETPOS, 0, 0));
            g_sv.star_size = std::clamp(pos / static_cast<float>(kSizeSteps), st::kSizeMin, st::kSizeMax);
            update_size_label();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        break;
    case WM_COMMAND:
        switch (LOWORD(wparam)) {
        case ID_STAR_DOME:
        case ID_STAR_PANORAMA:
            g_sv.proj = LOWORD(wparam) == ID_STAR_DOME ? st::Projection::Dome : st::Projection::Panorama;
            g_sv.hover = -1;
            sync_controls();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case ID_STAR_GRID:
            g_sv.show_grid = SendMessageW(g_sv.grid, BM_GETCHECK, 0, 0) == BST_CHECKED;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case ID_STAR_CSV:
            export_csv();
            return 0;
        case ID_STAR_ATLAS:
            if (g_sv.field.atlas) navigate_to_file_id(g_sv.field.atlas);
            return 0;
        default:
            break;
        }
        break;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        HDC dc = reinterpret_cast<HDC>(wparam);
        SetTextColor(dc, kColText);
        SetBkColor(dc, kColBand);
        return reinterpret_cast<LRESULT>(theme_brush(kColBand));
    }
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

} // namespace

HWND star_view_create(HWND parent) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = StarViewProc;
        wc.hInstance = g_hinstance;
        wc.hCursor = LoadCursorW(nullptr, IDC_CROSS);
        wc.lpszClassName = kClassName;
        registered = RegisterClassExW(&wc) != 0;
    }
    g_sv = StarView{};
    g_sv.hwnd = CreateWindowExW(0, kClassName, L"", WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, parent, nullptr,
                                g_hinstance, nullptr);
    if (!g_sv.hwnd) return nullptr;
    auto button = [&](const wchar_t* text, DWORD style, UINT_PTR id) {
        return CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, g_sv.hwnd,
                               reinterpret_cast<HMENU>(id), g_hinstance, nullptr);
    };
    g_sv.dome = button(L"Dome", BS_AUTORADIOBUTTON | BS_PUSHLIKE | WS_GROUP, ID_STAR_DOME);
    g_sv.panorama = button(L"Panorama", BS_AUTORADIOBUTTON | BS_PUSHLIKE, ID_STAR_PANORAMA);
    g_sv.grid = button(L"Grid", BS_AUTOCHECKBOX | BS_PUSHLIKE | WS_GROUP, ID_STAR_GRID);
    g_sv.size_label = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE, 0, 0, 0, 0,
                                      g_sv.hwnd, nullptr, g_hinstance, nullptr);
    g_sv.size = CreateWindowExW(0, TRACKBAR_CLASSW, L"", WS_CHILD | WS_VISIBLE | TBS_HORZ | TBS_NOTICKS, 0, 0, 0, 0,
                                g_sv.hwnd, reinterpret_cast<HMENU>(ID_STAR_SIZE), g_hinstance, nullptr);
    SendMessageW(g_sv.size, TBM_SETRANGE, TRUE,
                 MAKELPARAM(std::lround(st::kSizeMin * kSizeSteps), std::lround(st::kSizeMax * kSizeSteps)));
    g_sv.csv = button(L"Export CSV...", BS_PUSHBUTTON, ID_STAR_CSV);
    g_sv.atlas_btn = button(L"Open atlas", BS_PUSHBUTTON, ID_STAR_ATLAS);
    sync_controls();
    return g_sv.hwnd;
}

void star_view_set_entry(const StarFieldPreview* sf) {
    if (!g_sv.hwnd) return;
    g_sv.loaded = sf != nullptr;
    g_sv.field = sf ? sf->field : st::StarField{};
    g_sv.atlas = st::Image{};
    g_sv.atlas_bgra.clear();
    if (sf && sf->atlas_width > 0 && sf->atlas_height > 0 &&
        sf->atlas_rgba.size() == static_cast<size_t>(sf->atlas_width) * sf->atlas_height * 4) {
        g_sv.atlas.width = sf->atlas_width;
        g_sv.atlas.height = sf->atlas_height;
        g_sv.atlas.rgba = sf->atlas_rgba;
        g_sv.atlas_bgra.resize(static_cast<size_t>(sf->atlas_width) * sf->atlas_height);
        for (size_t i = 0; i < g_sv.atlas_bgra.size(); ++i) {
            const uint8_t* p = &sf->atlas_rgba[i * 4];
            g_sv.atlas_bgra[i] = 0xFF000000u | (static_cast<uint32_t>(p[0]) << 16) | (static_cast<uint32_t>(p[1]) << 8) | p[2];
        }
    }
    g_sv.hover = -1;
    g_sv.pixels.clear();
    invalidate_cache();
    sync_controls();
    InvalidateRect(g_sv.hwnd, nullptr, FALSE);
}

} // namespace castlemist::ui
