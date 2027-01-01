/// @file
/// @brief What the shell's tool windows share (shell_tools.h): installing and
///        closing them, and a tool window's first moments as a native window.

#include "shell_tools.h"

#include "shell_app.h"
#include "shell_win32.h"

#include <algorithm>
#include <cmath>

namespace castlemist::shell {

void install_map_particle_windows(App& app) {
    install_map_tool(app);
    install_particle_tool(app);
}

void close_map_particle_windows() {
    close_particle_tool();
    close_map_tool();
}

bool same_palette(const cm::Palette& a, const cm::Palette& b) {
    return a.bg == b.bg && a.panel == b.panel && a.band == b.band && a.text == b.text && a.subtle == b.subtle &&
           a.accent == b.accent && a.card == b.card && a.border == b.border && a.hover == b.hover && a.dark == b.dark;
}

void dress_tool_window(HWND window, HWND over, bool place) {
    if (!window) return;
    set_window_icon(window);
    cm::apply_titlebar(window);
    if (!place) return;
    // Centred over the browser, and whole on its monitor: a window Slint sized for a
    // larger screen is made to fit the work area.
    RECT wr{};
    GetWindowRect(window, &wr);
    RECT anchor = wr;
    if (over && IsWindow(over) && !IsIconic(over)) GetWindowRect(over, &anchor);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST), &mi)) return;
    const RECT& work = mi.rcWork;
    const int w = std::min<int>(wr.right - wr.left, work.right - work.left);
    const int h = std::min<int>(wr.bottom - wr.top, work.bottom - work.top);
    int x = anchor.left + ((anchor.right - anchor.left) - w) / 2;
    int y = anchor.top + ((anchor.bottom - anchor.top) - h) / 2;
    x = std::clamp<int>(x, work.left, work.right - w);
    y = std::clamp<int>(y, work.top, work.bottom - h);
    SetWindowPos(window, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

void raise_tool_window(HWND window) {
    if (!window) return;
    if (IsIconic(window)) ShowWindow(window, SW_RESTORE);
    SetForegroundWindow(window);
}

POINT tool_to_screen(HWND window, float scale, float x, float y) {
    POINT p{static_cast<LONG>(std::lround(x * scale)), static_cast<LONG>(std::lround(y * scale))};
    if (window) ClientToScreen(window, &p);
    return p;
}

int pick_from_menu(HWND owner, const std::vector<const char*>& items, int current, POINT at) {
    std::vector<MenuSwitch> v;
    for (size_t i = 0; i < items.size(); ++i) v.push_back({items[i], static_cast<int>(i) == current});
    return pick_from_menu(owner, v, at);
}

int pick_from_menu(HWND owner, const std::vector<MenuSwitch>& items, POINT at) {
    if (!owner || items.empty()) return -1;
    HMENU menu = CreatePopupMenu();
    if (!menu) return -1;
    for (size_t i = 0; i < items.size(); ++i)
        AppendMenuW(menu, MF_STRING | (items[i].on ? MF_CHECKED : 0) | (items[i].enabled ? 0 : MF_GRAYED), i + 1,
                    to_wide(items[i].text).c_str());
    // TPM_RETURNCMD: the pick comes back here; the window gets no WM_COMMAND.
    const BOOL pick =
        TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON, at.x, at.y, owner, nullptr);
    DestroyMenu(menu);
    return pick > 0 ? static_cast<int>(pick) - 1 : -1;
}

} // namespace castlemist::shell
