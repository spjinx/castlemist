/// @file
/// @brief The STAR star-field preview: a dome or panorama map of a sky's stars,
///        each drawn with its own atlas sprite, additively (gw2-sky.md §8).
///
/// One self-contained child window: a toolbar row (Dome / Panorama, Grid, the
/// zoom buttons, the size slider, Export CSV..., Open atlas) above the map. The
/// wheel zooms about the pointer, a drag pans, a double click or Reset shows the
/// whole sky again.
///
/// The stars are drawn on the CPU (star_view_model.cpp's render_stars) into a
/// cached picture, drawn again only when the view changes. The first picture of a
/// sky is drawn at once; after that a worker draws each new view (the newest one
/// only) while the last picture, moved and scaled, stands in for it. The grid, the
/// compass, the hover ring and the hover card are GDI on top, every paint.

#include "detail/app_state.h"
#include "detail/latest_job.h"
#include "detail/posted_result.h"
#include "detail/star_view.h"

#include "castlemist/core/write_atomic.h"
#include "castlemist/ui/theme.h"

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <filesystem>
#include <memory>
#include <new>
#include <string>
#include <utility>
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
constexpr UINT_PTR ID_STAR_ZOOM_OUT = 2276;
constexpr UINT_PTR ID_STAR_ZOOM_IN = 2277;
constexpr UINT_PTR ID_STAR_RESET = 2278;
constexpr UINT WM_APP_STAR_DRAWN = WM_APP + 48;   // lparam: Picture* (owned by the receiver)
/// The size slider counts quarter steps of View::size (0.5 .. 8).
constexpr int kSizeSteps = 4;
constexpr int kZoomPx = 72;   // the hover card's sprite zoom

/// What is drawn: shared with the worker, never changed once made.
struct Scene {
    st::StarField field;
    st::Image atlas;
};

/// The stars drawn for one view.
struct Picture {
    std::shared_ptr<const Scene> scene;
    st::View view;
    std::vector<uint32_t> pixels;
};

struct StarView {
    HWND hwnd = nullptr;
    HWND dome = nullptr, panorama = nullptr, grid = nullptr, size_label = nullptr, size = nullptr;
    HWND csv = nullptr, atlas_btn = nullptr;
    HWND zoom_out = nullptr, zoom_label = nullptr, zoom_in = nullptr, reset = nullptr;

    bool loaded = false;
    std::shared_ptr<const Scene> scene = std::make_shared<Scene>();
    std::vector<uint32_t> atlas_bgra;   // the atlas for StretchDIBits (hover zoom)

    st::Projection proj = st::Projection::Dome;
    bool show_grid = false;
    float star_size = st::kSizeDefault;
    int hover = -1;
    bool tracking = false;

    st::ZoomPan zoom;
    int wheel = 0;            // wheel travel not yet turned into a step
    bool dragging = false;
    POINT mouse{};            // the last pointer position, client pixels

    Picture picture;          // the last one drawn; no pixels: none yet
    st::View asked;           // the view the worker was last asked for
};

StarView g_sv;

/// Draws the views off the UI thread, the newest one only.
LatestJobRunner& star_runner() {
    static LatestJobRunner runner;
    return runner;
}
uint64_t g_star_job = 0;
uint64_t g_star_first_job = 0;   // drawings asked for before this one are no longer wanted

/// The map's area: the client below the toolbar.
RECT canvas_rect() {
    RECT rc{};
    GetClientRect(g_sv.hwnd, &rc);
    rc.top = std::min<LONG>(rc.bottom, kToolbarHeight);
    return rc;
}

/// The whole map in the view: what the zoom starts from.
st::Layout fit_layout() {
    const RECT rc = canvas_rect();
    return st::make_layout(g_sv.proj, rc.right - rc.left, rc.bottom - rc.top);
}

st::View current_view() {
    st::View v;
    v.layout = st::zoom_layout(fit_layout(), g_sv.zoom);
    v.size = st::zoomed_star_size(g_sv.star_size, g_sv.scene->field.scale, g_sv.zoom.zoom);
    if (g_sv.scene->atlas.ok()) {
        v.atlas_w = g_sv.scene->atlas.width;
        v.atlas_h = g_sv.scene->atlas.height;
    }
    return v;
}

void update_size_label() {
    wchar_t buf[32];
    std::swprintf(buf, 32, L"Size ×%.2f", static_cast<double>(g_sv.star_size));
    SetWindowTextW(g_sv.size_label, buf);
}

void sync_zoom() {
    const std::wstring text = st::zoom_text(g_sv.zoom.zoom);
    wchar_t old[32] = {};
    GetWindowTextW(g_sv.zoom_label, old, 32);
    if (text != old) SetWindowTextW(g_sv.zoom_label, text.c_str());
    const bool on = g_sv.loaded && g_sv.scene->field.ok();
    EnableWindow(g_sv.zoom_out, on && g_sv.zoom.zoom > st::kZoomMin ? TRUE : FALSE);
    EnableWindow(g_sv.zoom_in, on && g_sv.zoom.zoom < st::kZoomMax ? TRUE : FALSE);
    EnableWindow(g_sv.reset, on && g_sv.zoom != st::ZoomPan{} ? TRUE : FALSE);
}

void sync_controls() {
    sync_zoom();
    SendMessageW(g_sv.dome, BM_SETCHECK, g_sv.proj == st::Projection::Dome ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_sv.panorama, BM_SETCHECK, g_sv.proj == st::Projection::Panorama ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_sv.grid, BM_SETCHECK, g_sv.show_grid ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_sv.size, TBM_SETPOS, TRUE, std::lround(g_sv.star_size * kSizeSteps));
    update_size_label();
    EnableWindow(g_sv.csv, g_sv.loaded && g_sv.scene->field.ok() ? TRUE : FALSE);
    EnableWindow(g_sv.atlas_btn, g_sv.loaded && g_sv.scene->field.atlas ? TRUE : FALSE);
}

void place_controls() {
    RECT rc{};
    GetClientRect(g_sv.hwnd, &rc);
    constexpr int y = 3, h = 22;
    struct Control { HWND hwnd; int width; bool shown; };
    Control row[] = {{g_sv.dome, 60, true},     {g_sv.panorama, 80, true},   {g_sv.grid, 50, true},
                     {g_sv.zoom_out, 24, true}, {g_sv.zoom_label, 52, true}, {g_sv.zoom_in, 24, true},
                     {g_sv.reset, 50, true},    {g_sv.size_label, 70, true}, {g_sv.size, 60, true},
                     {g_sv.csv, 100, true},     {g_sv.atlas_btn, 90, true}};
    auto needed = [&] {
        int w = kToolbarGap;
        for (const Control& c : row)
            if (c.shown) w += c.width + kToolbarGap;
        return w;
    };
    // In a narrow pane what is least needed goes first (a double click resets too),
    // so no button is cut off.
    for (const HWND least : {g_sv.size_label, g_sv.reset, g_sv.size, g_sv.atlas_btn})
        for (Control& c : row)
            if (c.hwnd == least && needed() > rc.right) c.shown = false;
    const int spare = std::clamp<int>(rc.right - needed(), 0, 60);   // the slider's
    int x = kToolbarGap;
    for (const Control& c : row) {
        ShowWindow(c.hwnd, c.shown ? SW_SHOWNA : SW_HIDE);
        if (!c.shown) continue;
        const int width = c.width + (c.hwnd == g_sv.size ? spare : 0);
        MoveWindow(c.hwnd, x, y, width, h, TRUE);
        x += width + kToolbarGap;
    }
}

std::vector<uint32_t> draw_stars(const Scene& scene, const st::View& view) {
    std::vector<uint32_t> pixels;
    st::render_stars(view, scene.field, scene.atlas.ok() ? &scene.atlas : nullptr, pixels);
    return pixels;
}

/// Has the picture for @p v drawn, unless it is there or on its way. A sky's first
/// picture is drawn here and now, so the view never opens black.
void ensure_picture(const st::View& v) {
    if (g_sv.picture.pixels.empty()) {
        g_sv.picture = {g_sv.scene, v, draw_stars(*g_sv.scene, v)};
        g_sv.asked = v;
        return;
    }
    if (g_sv.asked == v) return;
    g_sv.asked = v;
    const uint64_t job = ++g_star_job;
    star_runner().submit(job, [hwnd = g_sv.hwnd, scene = g_sv.scene, v, job](const LatestJobRunner::Token&) {
        // Shown even when a newer view is wanted by now: it is nearer than the last one.
        std::unique_ptr<Picture> done;
        try {
            done = std::make_unique<Picture>(Picture{scene, v, draw_stars(*scene, v)});
        } catch (const std::bad_alloc&) {
            done.reset();   // told as "not drawn": the last picture stays
        }
        if (PostMessageW(hwnd, WM_APP_STAR_DRAWN, static_cast<WPARAM>(job), reinterpret_cast<LPARAM>(done.get())))
            done.release();
    });
}

/// The next paint draws from scratch.
void drop_picture() {
    star_runner().cancel(++g_star_job);
    g_star_first_job = g_star_job;
    g_sv.picture = {};
    g_sv.asked = {};
}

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

/// The horizon (always) and, with Grid on, the alt/az lines (every 30 degrees,
/// closer when zoomed in) with their elevation labels.
void draw_grid(HDC dc, const st::Layout& l, int oy) {
    const COLORREF rim = RGB(0x3A, 0x46, 0x5A), line = RGB(0x2A, 0x33, 0x44);
    HPEN rim_pen = CreatePen(PS_SOLID, 1, rim), grid_pen = CreatePen(PS_DOT, 1, line);
    HGDIOBJ old_pen = SelectObject(dc, rim_pen);
    SetBkMode(dc, TRANSPARENT);
    std::vector<POINT> pts;
    auto draw = [&](const std::vector<st::Line>& lines) {
        for (const st::Line& p : lines) {
            pts.clear();
            for (const st::Point& q : p) pts.push_back({std::lround(q.x), std::lround(q.y) + oy});
            Polyline(dc, pts.data(), static_cast<int>(pts.size()));
        }
    };
    draw(st::horizon_lines(l));
    if (g_sv.show_grid) {
        const int step = st::grid_step(l, g_sv.zoom.zoom);
        SelectObject(dc, grid_pen);
        draw(st::grid_lines(l, step));
        constexpr double kDeg = 3.14159265358979323846 / 180.0;
        for (int el = step; el < 90; el += step) {
            float x, y;   // along the north spoke, or left of the panorama (at the view's edge when zoomed)
            st::project(l, static_cast<float>(-90 * kDeg), static_cast<float>(el * kDeg), x, y);
            x = l.proj == st::Projection::Dome ? x + 14 : std::max(l.left - 12, 14.0f);
            if (x < 0 || x > l.width || y < 0 || y > l.height) continue;
            draw_text_at(dc, (std::to_wstring(el) + L"°").c_str(), x, y + oy, RGB(0x60, 0x70, 0x88));
        }
    }
    SelectObject(dc, old_pen);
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
        // The panorama's letters stay at the bottom edge when the horizon is below it.
        if (l.proj == st::Projection::Panorama) y = std::min(y, l.height - 10.0f);
        draw_text_at(dc, d.name, x, y + oy, d.c == st::Compass::N ? kColAccent : kColSubtle);
    }
    if (l.proj == st::Projection::Panorama)   // north closes the panorama on the right as well
        draw_text_at(dc, L"N", l.left + l.w, std::min(l.top + l.h + st::kMargin / 2.0f, l.height - 10.0f) + oy, kColAccent);
}

/// A ring around the hovered star and the card with its details and sprite.
void draw_hover(HDC dc, const st::View& v, const RECT& canvas) {
    if (g_sv.hover < 0 || static_cast<size_t>(g_sv.hover) >= g_sv.scene->field.stars.size()) return;
    const st::Star& s = g_sv.scene->field.stars[static_cast<size_t>(g_sv.hover)];
    const int oy = canvas.top;
    float x, y;
    if (!st::project(v.layout, s.e0, s.e1, x, y)) return;
    float hu, hv;
    st::sprite_half_px(v, g_sv.scene->field.scale, s, hu, hv);
    const int r = static_cast<int>(std::ceil(std::max(5.0f, std::sqrt(hu * hu + hv * hv) + 3)));
    HPEN ring = CreatePen(PS_SOLID, 1, kColAccent);
    HGDIOBJ old_pen = SelectObject(dc, ring);
    HGDIOBJ old_brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    const int ix = static_cast<int>(std::lround(x)), iy = static_cast<int>(std::lround(y)) + oy;
    Ellipse(dc, ix - r, iy - r, ix + r + 1, iy + r + 1);
    SelectObject(dc, old_brush);
    SelectObject(dc, old_pen);
    DeleteObject(ring);

    const std::wstring text = st::hover_text(g_sv.scene->field, g_sv.hover, v.atlas_w, v.atlas_h);
    RECT tr{0, 0, 600, 0};
    DrawTextW(dc, text.c_str(), -1, &tr, DT_CALCRECT | DT_NOPREFIX);
    const bool zoom = g_sv.scene->atlas.ok();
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
        const st::PixelRect pr = st::atlas_rect_px(s, g_sv.scene->atlas.width, g_sv.scene->atlas.height);
        RECT zr{text_rc.right + pad, cy + pad, text_rc.right + pad + kZoomPx, cy + pad + kZoomPx};
        FillRect(dc, &zr, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        if (pr.w > 0 && pr.h > 0) {
            // Nearest-neighbour, aspect kept, centred in the square.
            const float k = static_cast<float>(kZoomPx) / std::max(pr.w, pr.h);
            const int dw = std::max(1, static_cast<int>(pr.w * k)), dh = std::max(1, static_cast<int>(pr.h * k));
            // The rectangle copied out (clamped to the atlas) and stretched whole, so no
            // source-origin convention of a top-down DIB sub-rectangle is involved.
            const int x0 = std::clamp(pr.x, 0, g_sv.scene->atlas.width), y0 = std::clamp(pr.y, 0, g_sv.scene->atlas.height);
            const int sw = std::min(pr.w, g_sv.scene->atlas.width - x0), sh = std::min(pr.h, g_sv.scene->atlas.height - y0);
            if (sw > 0 && sh > 0) {
                std::vector<uint32_t> sprite(static_cast<size_t>(sw) * sh);
                for (int yy = 0; yy < sh; ++yy)
                    std::copy_n(&g_sv.atlas_bgra[static_cast<size_t>(y0 + yy) * g_sv.scene->atlas.width + x0], sw,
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
    if (g_sv.loaded && g_sv.scene->field.ok()) {
        const st::View v = current_view();
        ensure_picture(v);
        // Hidden or tiny: nothing was drawn.
        const st::Layout& drawn = g_sv.picture.view.layout;
        if (!g_sv.picture.pixels.empty()) {
            const BITMAPINFO bi = bgra_info(drawn.width, drawn.height);
            if (drawn == v.layout) {
                SetDIBitsToDevice(dc, 0, canvas.top, drawn.width, drawn.height, 0, 0, 0, drawn.height,
                                  g_sv.picture.pixels.data(), &bi, DIB_RGB_COLORS);
            } else {
                // The last picture in the new view's place, until the worker's is here.
                const st::PictureRect p = st::picture_rect(drawn, v.layout);
                const int saved = SaveDC(dc);
                IntersectClipRect(dc, canvas.left, canvas.top, canvas.right, canvas.bottom);
                SetStretchBltMode(dc, COLORONCOLOR);
                StretchDIBits(dc, std::lround(p.x), std::lround(p.y) + canvas.top, std::lround(p.w), std::lround(p.h), 0, 0,
                              drawn.width, drawn.height, g_sv.picture.pixels.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
                RestoreDC(dc, saved);
            }
        }
        const int saved = SaveDC(dc);   // a zoomed map's lines and labels stay off the toolbar
        IntersectClipRect(dc, canvas.left, canvas.top, canvas.right, canvas.bottom);
        draw_grid(dc, v.layout, canvas.top);
        draw_compass(dc, v.layout, canvas.top);
        draw_hover(dc, v, canvas);
        RestoreDC(dc, saved);
        if (!g_sv.scene->atlas.ok()) {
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

/// The star under the pointer in the view as it is now.
void refresh_hover() {
    const RECT canvas = canvas_rect();
    if (!g_sv.tracking || g_sv.dragging || !g_sv.loaded || !g_sv.scene->field.ok() || g_sv.mouse.y < canvas.top) {
        set_hover(-1);
        return;
    }
    set_hover(st::hit_test(current_view(), g_sv.scene->field, static_cast<float>(g_sv.mouse.x),
                           static_cast<float>(g_sv.mouse.y - canvas.top)));
}

void set_zoom(const st::ZoomPan& zoom) {
    if (zoom == g_sv.zoom) return;
    g_sv.zoom = zoom;
    sync_zoom();
    refresh_hover();
    InvalidateRect(g_sv.hwnd, nullptr, FALSE);
}

/// One zoom step about (mx, my) of the map's area.
void step_zoom(int direction, float mx, float my) {
    if (!g_sv.loaded || !g_sv.scene->field.ok()) return;
    set_zoom(st::zoom_at(fit_layout(), g_sv.zoom, st::zoom_step(g_sv.zoom.zoom, direction), mx, my));
}
void step_zoom_centre(int direction) {
    const st::Layout l = fit_layout();
    step_zoom(direction, l.width / 2.0f, l.height / 2.0f);
}

void pan(float dx, float dy) { set_zoom(st::pan_by(fit_layout(), g_sv.zoom, dx, dy)); }

void on_wheel(int delta, POINT screen) {
    ScreenToClient(g_sv.hwnd, &screen);
    const RECT canvas = canvas_rect();
    if (screen.y < canvas.top) return;
    g_sv.mouse = screen;
    // One step per notch; a touchpad's small moves add up to one.
    g_sv.wheel += delta;
    for (; std::abs(g_sv.wheel) >= WHEEL_DELTA; g_sv.wheel -= g_sv.wheel > 0 ? WHEEL_DELTA : -WHEEL_DELTA)
        step_zoom(g_sv.wheel > 0 ? 1 : -1, static_cast<float>(screen.x), static_cast<float>(screen.y - canvas.top));
}

/// The image view's keys: + and - zoom, 0 or F shows it all, the arrows pan.
bool on_key(WPARAM key) {
    switch (key) {
    case VK_ADD:
    case VK_OEM_PLUS: step_zoom_centre(1); return true;
    case VK_SUBTRACT:
    case VK_OEM_MINUS: step_zoom_centre(-1); return true;
    case '0':
    case VK_NUMPAD0:
    case 'F': set_zoom({}); return true;
    case VK_LEFT: pan(48, 0); return true;
    case VK_RIGHT: pan(-48, 0); return true;
    case VK_UP: pan(0, 48); return true;
    case VK_DOWN: pan(0, -48); return true;
    default: return false;
    }
}

void on_mouse_move(int mx, int my) {
    if (!g_sv.tracking) {
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, g_sv.hwnd, 0};
        g_sv.tracking = TrackMouseEvent(&tme) != FALSE;
    }
    const POINT last = std::exchange(g_sv.mouse, POINT{mx, my});
    if (g_sv.dragging) pan(static_cast<float>(mx - last.x), static_cast<float>(my - last.y));
    else refresh_hover();
}

/// Export CSV...: every star (format::star_field_csv), written atomically.
void export_csv() {
    if (!g_sv.scene->field.ok()) return;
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
    if (!castlemist::core::write_atomic(std::filesystem::path(path), castlemist::format::star_field_csv(g_sv.scene->field),
                                        error)) {
        const std::wstring msg = L"Could not write the CSV:\n" + std::wstring(error.begin(), error.end());
        MessageBoxW(ofn.hwndOwner, msg.c_str(), L"castlemist", MB_ICONWARNING | MB_OK);
        return;
    }
    if (g_app) {
        const std::wstring status = L"Wrote " + std::to_wstring(g_sv.scene->field.stars.size()) + L" stars to " + path;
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
    case WM_LBUTTONDOWN:
        SetFocus(hwnd);   // the keys, and the wheel where it follows the focus
        g_sv.mouse = {static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam))};
        if (g_sv.zoom.zoom > st::kZoomMin && g_sv.mouse.y >= canvas_rect().top) {
            SetCapture(hwnd);
            g_sv.dragging = true;
            set_hover(-1);
            SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
        }
        return 0;
    case WM_LBUTTONUP:
        if (g_sv.dragging) ReleaseCapture();   // WM_CAPTURECHANGED ends the drag
        return 0;
    case WM_CAPTURECHANGED:
        if (g_sv.dragging) {
            g_sv.dragging = false;
            refresh_hover();
        }
        return 0;
    case WM_LBUTTONDBLCLK:
        if (static_cast<short>(HIWORD(lparam)) >= canvas_rect().top) set_zoom({});
        return 0;
    case WM_MOUSEWHEEL:
        on_wheel(static_cast<short>(HIWORD(wparam)),
                 {static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam))});
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS;
    case WM_KEYDOWN:
        if (GetKeyState(VK_CONTROL) >= 0 && on_key(wparam)) return 0;
        break;
    case WM_APP_STAR_DRAWN: {
        std::unique_ptr<Picture> done(reinterpret_cast<Picture*>(lparam));
        if (static_cast<uint64_t>(wparam) < g_star_first_job) return 0;
        if (!done || done->pixels.empty()) {
            // Not drawn: the next change of the view asks again, this one included.
            if (static_cast<uint64_t>(wparam) == g_star_job) g_sv.asked = {};
            return 0;
        }
        if (done->scene != g_sv.scene || done->view.layout.proj != g_sv.proj) return 0;
        g_sv.picture = std::move(*done);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_DESTROY:
        star_runner().cancel(++g_star_job);
        drain_posted<Picture>(hwnd, WM_APP_STAR_DRAWN);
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
            g_sv.zoom = {};
            drop_picture();
            sync_controls();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case ID_STAR_GRID:
            g_sv.show_grid = SendMessageW(g_sv.grid, BM_GETCHECK, 0, 0) == BST_CHECKED;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case ID_STAR_ZOOM_OUT:
        case ID_STAR_ZOOM_IN:
        case ID_STAR_RESET:
            SetFocus(hwnd);   // the button may go grey, and the keys work from here
            if (LOWORD(wparam) == ID_STAR_RESET) set_zoom({});
            else step_zoom_centre(LOWORD(wparam) == ID_STAR_ZOOM_IN ? 1 : -1);
            return 0;
        case ID_STAR_CSV:
            export_csv();
            return 0;
        case ID_STAR_ATLAS:
            if (g_sv.scene->field.atlas) navigate_to_file_id(g_sv.scene->field.atlas);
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
        wc.style = CS_DBLCLKS;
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
    g_sv.zoom_out = button(L"\x2212", BS_PUSHBUTTON, ID_STAR_ZOOM_OUT);
    g_sv.zoom_label = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_CENTER | SS_CENTERIMAGE, 0, 0, 0, 0,
                                      g_sv.hwnd, nullptr, g_hinstance, nullptr);
    g_sv.zoom_in = button(L"+", BS_PUSHBUTTON, ID_STAR_ZOOM_IN);
    g_sv.reset = button(L"Reset", BS_PUSHBUTTON, ID_STAR_RESET);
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
    auto scene = std::make_shared<Scene>();
    if (sf) scene->field = sf->field;
    g_sv.atlas_bgra.clear();
    if (sf && sf->atlas_width > 0 && sf->atlas_height > 0 &&
        sf->atlas_rgba.size() == static_cast<size_t>(sf->atlas_width) * sf->atlas_height * 4) {
        scene->atlas.width = sf->atlas_width;
        scene->atlas.height = sf->atlas_height;
        scene->atlas.rgba = sf->atlas_rgba;
        g_sv.atlas_bgra.resize(static_cast<size_t>(sf->atlas_width) * sf->atlas_height);
        for (size_t i = 0; i < g_sv.atlas_bgra.size(); ++i) {
            const uint8_t* p = &sf->atlas_rgba[i * 4];
            g_sv.atlas_bgra[i] = 0xFF000000u | (static_cast<uint32_t>(p[0]) << 16) | (static_cast<uint32_t>(p[1]) << 8) | p[2];
        }
    }
    g_sv.scene = std::move(scene);
    g_sv.hover = -1;
    g_sv.zoom = {};
    g_sv.wheel = 0;
    drop_picture();
    sync_controls();
    InvalidateRect(g_sv.hwnd, nullptr, FALSE);
}

} // namespace castlemist::ui
