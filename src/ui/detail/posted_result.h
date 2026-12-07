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

/// Remove every @p msg queued for @p hwnd on this thread and delete its lParam
/// as a T, so a result posted before a close and never dispatched is still
/// freed (and its destructor runs). Returns how many were removed.
template <typename T>
int drain_posted(HWND hwnd, UINT msg) {
    int n = 0;
    MSG m;
    while (PeekMessageW(&m, hwnd, msg, msg, PM_REMOVE | PM_NOYIELD)) {
        delete reinterpret_cast<T*>(m.lParam);
        ++n;
    }
    return n;
}

} // namespace castlemist::ui
