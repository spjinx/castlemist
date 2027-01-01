/// @file
/// @brief Results a worker thread hands to a window as a posted message whose
///        lParam is a heap object the window takes over (R10): dropping the
///        ones still queued when the window closes.

#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace castlemist::ui {

/// Takes the next message from @p first to @p last queued for @p hwnd on this thread. False: none left.
/// PeekMessage hands out a waiting WM_QUIT whatever the range is, and that one must stay: without it the
/// program goes on with no window, for a child window empties its queue after the main one asked to quit.
inline bool take_posted(MSG& m, HWND hwnd, UINT first, UINT last) {
    if (!PeekMessageW(&m, hwnd, first, last, PM_REMOVE | PM_NOYIELD)) return false;
    if (m.message != WM_QUIT) return true;
    PostQuitMessage(static_cast<int>(m.wParam));   // it comes last: nothing of the range is left
    return false;
}

/// Remove every @p msg queued for @p hwnd on this thread and delete its lParam
/// as a T, so a result posted before a close and never dispatched is still
/// freed (and its destructor runs). Returns how many were removed.
template <typename T>
int drain_posted(HWND hwnd, UINT msg) {
    int n = 0;
    MSG m;
    while (take_posted(m, hwnd, msg, msg)) {
        delete reinterpret_cast<T*>(m.lParam);
        ++n;
    }
    return n;
}

} // namespace castlemist::ui
