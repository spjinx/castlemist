/// @file
/// @brief A tool window's Game 1:1 view (castlemist/ui/game11_surface.h).
///
/// Every call into gw2bgfxview here is inside a ViewScope for the surface's view, and
/// nothing inside a scope runs another window's code (model_surface.cpp's rule).

#include "castlemist/ui/game11_surface.h"

#include "detail/app_state.h"

#include <windowsx.h>

#include <cmath>

#include "castlemist/render/character_camera.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/ui/frame_meter.h"

namespace castlemist::ui {
namespace {

namespace bv = castlemist::gw2bgfxview;

const wchar_t* const kClass = L"Gw2ToolGame11Wnd";
constexpr float kHomeZoom = 0.62f;   // the whole bounding sphere, with a little room

} // namespace

std::unique_ptr<Game11Surface> Game11Surface::create(HWND parent, std::string& error) {
    if (!bv::available()) {
        error = "this build has no Game 1:1 view";
        return nullptr;
    }
    {
        bv::ViewScope main(nullptr);
        if (!g_app || !bv::initialize(g_app->hwnd_model_bgfx)) {
            error = "Game 1:1 could not start on this machine";
            return nullptr;
        }
    }
    const HINSTANCE inst = g_hinstance ? g_hinstance : GetModuleHandleW(nullptr);
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof wc;
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = proc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kClass;
        RegisterClassExW(&wc);
        registered = true;
    }
    std::unique_ptr<Game11Surface> s(new Game11Surface);
    s->hwnd_ = CreateWindowExW(0, kClass, L"", WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 64, 64, parent, nullptr, inst, s.get());
    if (!s->hwnd_) {
        error = "the 3D view's window could not be created";
        return nullptr;
    }
    s->view_ = bv::create_view(s->hwnd_, error);
    if (!s->view_) return nullptr;
    s->reset_view();
    return s;
}

Game11Surface::~Game11Surface() {
    if (hwnd_) {
        ticker_.stop();
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
    }
    bv::destroy_view(view_);   // the swap chain goes before its window
    view_ = nullptr;
    if (hwnd_ && IsWindow(hwnd_)) DestroyWindow(hwnd_);
}

void Game11Surface::place(const RECT& rc) {
    RECT now{};
    GetWindowRect(hwnd_, &now);
    MapWindowPoints(nullptr, GetParent(hwnd_), reinterpret_cast<POINT*>(&now), 2);
    if (EqualRect(&now, &rc) && IsWindowVisible(hwnd_)) return;
    SetWindowPos(hwnd_, HWND_TOP, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void Game11Surface::hide() {
    if (IsWindowVisible(hwnd_)) ShowWindow(hwnd_, SW_HIDE);
}

void Game11Surface::changed() {
    sync_timer();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// Frames are asked for only while something moves by itself. Every paint asks again.
void Game11Surface::sync_timer() {
    bool moving;
    {
        bv::ViewScope scope(view_);
        moving = bv::moves_by_itself();
    }
    ticker_.run_while(hwnd_, moving || (game_camera() && character_->moving()));
}

void Game11Surface::hold(bool on) {
    held_ = on;
    if (!on) changed();
}

// Before every frame: it glides, and the character's own middle can change with what it wears.
void Game11Surface::place_camera() {
    if (!game_camera()) return;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    if (rc.bottom <= 0) return;
    bv::ViewScope scope(view_);
    bv::place_character(character_->place(static_cast<float>(rc.right) / static_cast<float>(rc.bottom)));
}

void Game11Surface::camera_changed() {
    if (!game_camera()) return reset_view();
    changed();
}

void Game11Surface::reset_view() {
    if (game_camera()) {
        character_->reset();
        return changed();
    }
    {
        bv::ViewScope scope(view_);
        bv::reset_view();
        bv::zoom(kHomeZoom);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

bool Game11Surface::save_frame(const std::string& bmp_path, RECT& screen_rect) {
    if (!IsWindowVisible(hwnd_)) return false;
    place_camera();
    bv::ViewScope scope(view_);
    GetWindowRect(hwnd_, &screen_rect);
    return bv::save_screenshot(bmp_path.c_str());
}

LRESULT CALLBACK Game11Surface::proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg == WM_NCCREATE)
        SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams));
    auto* self = reinterpret_cast<Game11Surface*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self || !self->view_) return msg == WM_ERASEBKGND ? 1 : DefWindowProcW(hwnd, msg, wparam, lparam);
    return self->handle(msg, wparam, lparam);
}

LRESULT Game11Surface::handle(UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd_, &ps);
        if (held_) {
            EndPaint(hwnd_, &ps);
            return 0;
        }
        {
            FrameMeter meter(MeteredView::ToolGame11);
            place_camera();
            bv::ViewScope scope(view_);
            bv::render();
        }
        ++frames_;
        EndPaint(hwnd_, &ps);
        sync_timer();
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE: {
        bv::ViewScope scope(view_);
        if (bv::on_resize(LOWORD(lparam), HIWORD(lparam))) InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        if (game_camera()) {
            character_->wheel(static_cast<float>(GET_WHEEL_DELTA_WPARAM(wparam)) / WHEEL_DELTA);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        bv::ViewScope scope(view_);
        bv::zoom(std::pow(0.9f, static_cast<float>(GET_WHEEL_DELTA_WPARAM(wparam)) / WHEEL_DELTA));
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONDOWN:
        SetFocus(hwnd_);   // the wheel goes to the window with the focus
        SetCapture(hwnd_);
        dragging_ = true;
        drag_last_ = POINT{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        return 0;
    case WM_MOUSEMOVE:
        if (dragging_) {
            const POINT now{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
            if (game_camera()) {
                character_->drag(static_cast<float>(now.x - drag_last_.x));
            } else {
                bv::ViewScope scope(view_);   // the main Game 1:1 view's mapping (BgfxWndProc)
                bv::orbit(static_cast<float>(now.x - drag_last_.x) * 0.01f, static_cast<float>(now.y - drag_last_.y) * 0.01f);
            }
            drag_last_ = now;
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONUP:
        if (dragging_) {
            dragging_ = false;
            ReleaseCapture();
        }
        return 0;
    case WM_KEYDOWN:
        if (on_key && on_key(wparam)) return 0;
        return DefWindowProcW(hwnd_, msg, wparam, lparam);
    case WM_CAPTURECHANGED:
        dragging_ = false;
        return 0;
    case WM_LBUTTONDBLCLK:
        reset_view();
        return 0;
    default:
        return DefWindowProcW(hwnd_, msg, wparam, lparam);
    }
}

} // namespace castlemist::ui
