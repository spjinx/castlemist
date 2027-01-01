/// @file
/// @brief The mouse on the dots and rings of a model bent by hand (detail/model_view_input.h).

#include "detail/model_view_input.h"

#include <windowsx.h>

#include "castlemist/render/pose_view.h"

namespace castlemist::ui {

bool pose_by_mouse(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    namespace r = castlemist::render;
    if (!r::hand_pose() || !r::pose_dots().on) return false;
    const int x = GET_X_LPARAM(lparam), y = GET_Y_LPARAM(lparam);
    const auto draw = [hwnd] { InvalidateRect(hwnd, nullptr, FALSE); };
    switch (msg) {
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        if ((wparam & (MK_SHIFT | MK_RBUTTON)) || !r::pose_press(x, y)) return false;
        SetCapture(hwnd);
        draw();
        return true;
    case WM_MOUSEMOVE: {
        if (r::pose_held() && !(wparam & MK_LBUTTON)) r::pose_release();   // let go where we were not told
        // Turning the view, or another drag: nothing lights up on the way.
        if (!r::pose_held() && (wparam & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON))) return false;
        if (r::pose_move(x, y)) draw();
        TRACKMOUSEEVENT leave{sizeof leave, TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&leave);
        return r::pose_held();
    }
    case WM_MOUSELEAVE:
        if (!r::pose_held() && r::pose_move(-10000, -10000)) draw();
        return false;
    case WM_LBUTTONUP:
        if (!r::pose_held()) return false;
        r::pose_release();
        ReleaseCapture();
        draw();
        return true;
    case WM_CAPTURECHANGED:
        if (r::pose_held()) r::pose_release();
        return false;
    case WM_KEYDOWN: {
        if (GetKeyState(VK_CONTROL) >= 0 || (wparam != 'Z' && wparam != 'Y')) return false;
        const bool again = wparam == 'Y' || GetKeyState(VK_SHIFT) < 0;
        if (again ? r::hand_pose()->redo() : r::hand_pose()->undo()) r::hand_pose_changed(), draw();
        return true;
    }
    default: return false;
    }
}

} // namespace castlemist::ui
