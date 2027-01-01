/// @file
/// @brief Export Skybox (Map): a modal preview of what the bake puts below the
///        horizon (fade to black / white, or the game's stretched horizon
///        skirt) before the folder is written.

#include "detail/app_state.h"
#include "detail/popup_host.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "castlemist/exportgltf/sky_export.h"

namespace castlemist::ui {
namespace {

namespace sky = castlemist::exportgltf::sky;

constexpr UINT_PTR ID_SP_BLACK = 2400;
constexpr UINT_PTR ID_SP_WHITE = 2401;
constexpr UINT_PTR ID_SP_SKIRT = 2402;
constexpr UINT_PTR ID_SP_FADE = 2403;
constexpr UINT_PTR ID_SP_EXPORT = 2404;
constexpr UINT_PTR ID_SP_CANCEL = 2405;
constexpr int kPrevW = 768, kPrevH = 384;   // equirect preview, 2:1
constexpr float kPi = 3.14159265358979323846f;

struct PreviewUi {
    HWND wnd = nullptr, fade = nullptr, fadeLabel = nullptr;
    sky::Image raw;               // equirect of the mode as the game draws it (skirt below the horizon)
    std::vector<float> rowY;      // per row: the Unity direction's y (only y sets the fill weight)
    std::vector<uint8_t> bgra;    // composed preview, top-down
    std::wstring setName;         // the picture set shown, as the export names it
    sky::GroundOptions ground;
    bool done = false, accepted = false;
};

PreviewUi* g_sp = nullptr;

// Remembered between exports.
sky::GroundOptions g_last_ground;

// The browser shell's popup (no modal loop there): its state, what runs with the
// answer, and the window that is disabled while it is open.
std::unique_ptr<PreviewUi> g_sp_shell;
std::function<void(bool, const sky::GroundOptions&)> g_sp_then;
HWND g_sp_disabled = nullptr;
uint64_t g_sp_stamp = 0;  // bumped by compose(): the shell's window takes the new picture
static_assert(shell::sp_ctl::kBlack == ID_SP_BLACK && shell::sp_ctl::kWhite == ID_SP_WHITE &&
              shell::sp_ctl::kSkirt == ID_SP_SKIRT && shell::sp_ctl::kFade == ID_SP_FADE &&
              shell::sp_ctl::kExport == ID_SP_EXPORT && shell::sp_ctl::kCancel == ID_SP_CANCEL);

void sp_answer_in_shell() {
    if (!g_sp_then || !g_sp_shell) return;
    std::function<void(bool, const sky::GroundOptions&)> then = std::move(g_sp_then);
    g_sp_then = nullptr;
    const bool accepted = g_sp_shell->accepted;
    const sky::GroundOptions ground = g_sp_shell->ground;
    if (g_sp_disabled) EnableWindow(g_sp_disabled, TRUE);
    g_sp_disabled = nullptr;
    g_sp = nullptr;
    g_sp_shell.reset();
    popup_gone(shell::Popup::SkyPreview);
    if (accepted) g_last_ground = ground;
    then(accepted, accepted ? ground : g_last_ground);
}

void compose() {
    PreviewUi& p = *g_sp;
    p.bgra.resize(static_cast<size_t>(kPrevW) * kPrevH * 4);
    for (int y = 0; y < kPrevH; ++y) {
        const float d[3] = {0, p.rowY[y], 0};
        const float w = sky::ground_weight(d, p.ground.fadeDegrees);
        for (int x = 0; x < kPrevW; ++x) {
            const size_t i = (static_cast<size_t>(y) * kPrevW + x) * 4;
            const uint8_t* s = &p.raw.rgba[i];
            const sky::Rgb c = sky::apply_ground(sky::Rgb{s[0] / 255.0f, s[1] / 255.0f, s[2] / 255.0f}, w,
                                                 p.ground.fill);
            auto b = [](float v) { return static_cast<uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
            p.bgra[i + 0] = b(c.b);
            p.bgra[i + 1] = b(c.g);
            p.bgra[i + 2] = b(c.r);
            p.bgra[i + 3] = 255;
        }
    }
    ++g_sp_stamp;
}

void refresh() {
    const int deg = static_cast<int>(SendMessageW(g_sp->fade, TBM_GETPOS, 0, 0));
    g_sp->ground.fadeDegrees = static_cast<float>(deg);
    SetWindowTextW(g_sp->fadeLabel, (L"Fade band: " + std::to_wstring(deg) + L"° below the horizon").c_str());
    EnableWindow(g_sp->fade, g_sp->ground.fill != sky::GroundFill::Skirt);
    compose();
    RECT r{10, 10, 10 + kPrevW, 10 + kPrevH};
    InvalidateRect(g_sp->wnd, &r, FALSE);
}

LRESULT CALLBACK PreviewProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        if (g_sp && !g_sp->bgra.empty()) {
            BITMAPINFO bi{};
            bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
            bi.bmiHeader.biWidth = kPrevW;
            bi.bmiHeader.biHeight = -kPrevH;   // top-down
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            SetDIBitsToDevice(dc, 10, 10, kPrevW, kPrevH, 0, 0, 0, kPrevH, g_sp->bgra.data(), &bi, DIB_RGB_COLORS);
            // Horizon guide.
            HPEN pen = CreatePen(PS_DOT, 1, RGB(255, 64, 64));
            HGDIOBJ old = SelectObject(dc, pen);
            SetBkMode(dc, TRANSPARENT);
            MoveToEx(dc, 10, 10 + kPrevH / 2, nullptr);
            LineTo(dc, 10 + kPrevW, 10 + kPrevH / 2);
            SelectObject(dc, old);
            DeleteObject(pen);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_HSCROLL:
        if (g_sp && reinterpret_cast<HWND>(lparam) == g_sp->fade) refresh();
        return 0;
    case WM_COMMAND:
        if (!g_sp) break;
        switch (LOWORD(wparam)) {
        case ID_SP_BLACK: g_sp->ground.fill = sky::GroundFill::Black; refresh(); return 0;
        case ID_SP_WHITE: g_sp->ground.fill = sky::GroundFill::White; refresh(); return 0;
        case ID_SP_SKIRT: g_sp->ground.fill = sky::GroundFill::Skirt; refresh(); return 0;
        case IDOK:
        case ID_SP_EXPORT: g_sp->accepted = true; DestroyWindow(hwnd); return 0;
        case IDCANCEL:
        case ID_SP_CANCEL: DestroyWindow(hwnd); return 0;
        }
        break;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (g_sp) g_sp->done = true;
        // No loop is waiting in the shell: the answer goes out on the next turn.
        if (g_sp_then) post_popup_call(sp_answer_in_shell);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

// The preview's picture for @p in into @p ui: the day's set, else the first that
// bakes, which is what the preview shows (@p mode). False when nothing will be baked.
bool sp_prepare(const sky::SkyInputs& in, PreviewUi& ui, size_t& mode) {
    const auto& s = in.sky;
    mode = s.modes.size();
    sky::BakeResult bake;
    for (size_t i = 0; i <= s.modes.size() && mode == s.modes.size(); ++i) {
        const size_t j = i ? i - 1 : s.setFor(false);
        if (j >= s.modes.size() || !(s.modes[j].hasPanorama() || s.modes[j].hasCube())) continue;
        bake = sky::make_sky_sampler(s, j, in.textures, &in.stars);
        if (bake.ok) mode = j;
    }
    if (mode == s.modes.size()) return false;
    ui.setName = utf8_to_wide(sky::mode_name(s, mode));
    ui.ground = g_last_ground;
    {
        HCURSOR old = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
        ui.raw = sky::render_equirect(bake.radiance, kPrevW, kPrevH);
        SetCursor(old);
    }
    ui.rowY.resize(kPrevH);
    for (int y = 0; y < kPrevH; ++y) ui.rowY[y] = std::cos((y + 0.5f) / kPrevH * kPi);   // as render_equirect
    return true;
}

// The window and its controls for @p ui (g_sp must already point at it), not shown yet.
bool sp_create(HWND owner, PreviewUi& ui) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc{};
        wc.hInstance = g_hinstance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpfnWndProc = PreviewProc;
        wc.lpszClassName = L"Gw2SkyPreviewWnd";
        RegisterClassW(&wc);
        registered = true;
    }

    const int W = kPrevW + 36, H = kPrevH + 170;
    const std::wstring title = L"Skybox below the horizon - preview: " + ui.setName;
    ui.wnd = CreateWindowExW(WS_EX_DLGMODALFRAME, L"Gw2SkyPreviewWnd", title.c_str(),
                             WS_POPUP | WS_CAPTION | WS_SYSMENU, CW_USEDEFAULT, CW_USEDEFAULT, W, H, owner, nullptr,
                             g_hinstance, nullptr);
    if (!ui.wnd) return false;
    HFONT font = reinterpret_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    auto mk = [&](const wchar_t* cls, const wchar_t* txt, DWORD style, int x, int y, int w, int h, UINT_PTR id) {
        HWND c = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | style, x, y, w, h, ui.wnd,
                                 reinterpret_cast<HMENU>(id), g_hinstance, nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        return c;
    };
    const int y0 = 20 + kPrevH;
    mk(L"STATIC",
       L"The game repeats the horizon row below the horizon (terrain hides it in game). "
       L"Choose what the skybox shows there instead; the red line is the horizon.",
       SS_LEFT, 10, y0, kPrevW, 32, 0);
    HWND rb = mk(L"BUTTON", L"Fade to black", BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, 10, y0 + 38, 120, 22, ID_SP_BLACK);
    HWND rw = mk(L"BUTTON", L"Fade to white", BS_AUTORADIOBUTTON, 140, y0 + 38, 120, 22, ID_SP_WHITE);
    HWND rs = mk(L"BUTTON", L"Stretched horizon (as the game)", BS_AUTORADIOBUTTON, 270, y0 + 38, 220, 22, ID_SP_SKIRT);
    SendMessageW(ui.ground.fill == sky::GroundFill::White   ? rw
                 : ui.ground.fill == sky::GroundFill::Skirt ? rs
                                                            : rb,
                 BM_SETCHECK, BST_CHECKED, 0);
    ui.fadeLabel = mk(L"STATIC", L"", SS_LEFT, 10, y0 + 72, 220, 18, 0);
    ui.fade = mk(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP | WS_GROUP, 230, y0 + 66, 300, 28, ID_SP_FADE);
    SendMessageW(ui.fade, TBM_SETRANGE, TRUE, MAKELPARAM(0, 90));
    SendMessageW(ui.fade, TBM_SETPOS, TRUE, static_cast<LPARAM>(std::lround(ui.ground.fadeDegrees)));
    mk(L"BUTTON", L"Export", BS_DEFPUSHBUTTON | WS_TABSTOP | WS_GROUP, W - 206, H - 72, 90, 28, ID_SP_EXPORT);
    mk(L"BUTTON", L"Cancel", BS_PUSHBUTTON | WS_TABSTOP, W - 108, H - 72, 80, 28, ID_SP_CANCEL);
    refresh();
    return true;
}

} // namespace

void begin_sky_ground_preview(HWND owner, const sky::SkyInputs& in,
                              std::function<void(bool, const sky::GroundOptions&)> then) {
    auto ui = std::make_unique<PreviewUi>();
    size_t mode = 0;
    if (g_sp || !sp_prepare(in, *ui, mode)) {   // nothing will be baked: nothing to preview
        then(true, g_last_ground);
        return;
    }
    g_sp = ui.get();
    if (!sp_create(owner, *ui)) {
        g_sp = nullptr;
        then(true, g_last_ground);
        return;
    }
    g_sp_shell = std::move(ui);
    g_sp_then = std::move(then);
    // Modal, as the classic window is: the shell's main window takes no input until it is answered.
    g_sp_disabled = GetAncestor(owner, GA_ROOT);
    if (!present_in_shell(shell::Popup::SkyPreview, g_sp->wnd)) {
        g_sp_disabled = nullptr;
        DestroyWindow(g_sp->wnd);  // no shell after all: answered as cancelled
        return;
    }
    if (g_sp_disabled) EnableWindow(g_sp_disabled, FALSE);
}

bool run_sky_ground_preview(HWND owner, const sky::SkyInputs& in, sky::GroundOptions& ground) {
    PreviewUi ui;
    size_t mode = 0;
    if (!sp_prepare(in, ui, mode)) {   // nothing will be baked: nothing to preview
        ground = g_last_ground;
        return true;
    }
    g_sp = &ui;
    if (!sp_create(owner, ui)) {
        g_sp = nullptr;
        ground = g_last_ground;
        return true;
    }

    EnableWindow(owner, FALSE);
    ShowWindow(ui.wnd, SW_SHOW);
    MSG m;
    while (!ui.done && GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (IsDialogMessageW(ui.wnd, &m)) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    if (!ui.done && m.message == WM_QUIT) PostQuitMessage(static_cast<int>(m.wParam));
    EnableWindow(owner, TRUE);
    SetForegroundWindow(owner);
    g_sp = nullptr;

    if (ui.accepted) {
        g_last_ground = ui.ground;
        ground = ui.ground;
    }
    return ui.accepted;
}

namespace shell {

uint64_t sky_preview_stamp() { return g_sp_stamp; }

PopupImage sky_preview_image() {
    PopupImage img;
    if (!g_sp || g_sp->bgra.size() != static_cast<size_t>(kPrevW) * kPrevH * 4) return img;
    img.width = kPrevW;
    img.height = kPrevH;
    img.rgba.resize(g_sp->bgra.size());
    for (size_t i = 0; i < img.rgba.size(); i += 4) {
        img.rgba[i] = g_sp->bgra[i + 2];
        img.rgba[i + 1] = g_sp->bgra[i + 1];
        img.rgba[i + 2] = g_sp->bgra[i];
        img.rgba[i + 3] = 255;
    }
    // The horizon guide, as the classic window's dotted red line.
    uint8_t* row = &img.rgba[static_cast<size_t>(kPrevH / 2) * kPrevW * 4];
    for (int x = 0; x < kPrevW; ++x) {
        if ((x / 3) % 2) continue;
        row[x * 4] = 255;
        row[x * 4 + 1] = 64;
        row[x * 4 + 2] = 64;
    }
    return img;
}

} // namespace shell

} // namespace castlemist::ui
