#pragma once
/// @file
/// @brief Slint windows that do not stop the program until the screen has shown their picture.

#include <slint.h>

#include <windows.h>

namespace castlemist::shell {

/// For every rendering notifier. Slint asks OpenGL to wait for the screen in each swap; that wait,
/// up to a whole refresh, is on the thread that also draws the 3D views and answers the mouse. Slint
/// paces its frames with a timer of its own and the desktop never tears, so nothing needs the wait.
inline void swap_without_waiting(slint::RenderingState state) {
    if (state != slint::RenderingState::RenderingSetup) return;   // the window's GL context is the current one here
    const HMODULE gl = GetModuleHandleW(L"opengl32.dll");
    if (!gl) return;
    using GetProc = PROC(WINAPI*)(LPCSTR);
    using SwapInterval = BOOL(WINAPI*)(int);
    const auto get = reinterpret_cast<GetProc>(reinterpret_cast<void*>(GetProcAddress(gl, "wglGetProcAddress")));
    const auto set = get ? reinterpret_cast<SwapInterval>(reinterpret_cast<void*>(get("wglSwapIntervalEXT"))) : nullptr;
    if (set) set(0);
}

} // namespace castlemist::shell
