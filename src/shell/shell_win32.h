/// @file
/// @brief The shell's few direct Win32 needs: text conversion, the window icon,
///        which icon font this Windows has, the other top-level windows of the
///        thread, and a window written to a PNG (the screenshot tour).

#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::shell {

std::string to_utf8(const std::wstring& w);
std::wstring to_wide(const std::string& s);

/// The executable's icon (resource 1, src/app/resource.h) on @p top's title bar and taskbar button.
void set_window_icon(HWND top);
/// Turns off the per-pixel alpha that winit gives a window created as transparent
/// (Slint asks for one): DWM blur-behind with an empty region. Under it, everything
/// GDI draws in the window (alpha 0) blends with what is behind the window, so the
/// embedded classic controls showed the desktop through them. False when dwmapi
/// has no DwmEnableBlurBehindWindow or the call fails.
bool make_window_opaque(HWND top);
/// Puts @p text on the clipboard as Unicode text, owned by @p owner.
bool copy_text(HWND owner, const std::wstring& text);
/// "Segoe Fluent Icons" (Windows 11), else "Segoe MDL2 Assets" (Windows 10: the same code points).
std::string icon_font_family();
/// The visible top-level windows of this thread other than @p top that are big enough to
/// be a tool window (the Map Window, the Particle Browser, a dialog), front to back.
std::vector<HWND> tool_windows(HWND top);
/// Writes @p window, with its child windows and their D3D surfaces, to @p path as a PNG
/// (from DWM's copy: other windows over it do not matter).
/// @p overlays: 3D frames (BMP files and their places on the screen) pasted over the
/// capture, for the D3D surfaces PrintWindow does not read.
struct Overlay {
    std::string bmp_path;
    RECT screen{};
};
bool save_window_png(HWND window, const std::string& path, const std::vector<Overlay>& overlays = {});
/// Writes @p w x @p h RGBA8 pixels to @p path as a PNG (tours make loose files with it).
bool save_png_rgba(const std::string& path, int w, int h, const std::vector<uint8_t>& rgba);

} // namespace castlemist::shell
