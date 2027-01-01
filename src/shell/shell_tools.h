/// @file
/// @brief The shell's own tool windows: the Map window (shell_tools_map.cpp) and
///        the Particle viewer (shell_tools_particles.cpp).
///
/// Each is a Slint window of its own beside the browser. The shell installs a host
/// for each (castlemist/ui/shell_map_window.h, shell_particles.h), so every
/// command, menu item and shortcut that opened the classic window opens the
/// shell's instead; nothing in the command table changes.

#pragma once

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <string>
#include <string_view>
#include <vector>

#include <slint.h>

#include "castlemist/ui/shell_bridge.h"

namespace castlemist::shell {

class App;

/// Installs the Map window's and the Particle viewer's hosts. Called once the
/// classic window is embedded (App::try_start_core).
void install_map_particle_windows(App& app);
/// Closes both and removes the hosts: before the classic window shuts down.
void close_map_particle_windows();

/// Installed by install_map_particle_windows; each closes its window and its timers.
void install_map_tool(App& app);
/// CASTLEMIST_SHELL_TOUR_HOMESTEAD=<dir>: opens the layout CASTLEMIST_SHELL_TOUR_HOMESTEAD_FILE names and
/// uses its controls, writes a PNG of each step into <dir> with tour.txt, and closes the application
/// (shell_homestead_tour.cpp).
std::shared_ptr<void> make_homestead_tour(App& app, const std::string& dir);
/// CASTLEMIST_SHELL_TOUR_COMPARE=<dir>: compares a picture of the Map Window's own with the view, with a made-up
/// game that stands still at the same place, writes a PNG of each step into <dir> with tour.txt, and closes the
/// application (shell_map_compare_tour.cpp).
std::shared_ptr<void> make_compare_tour(App& app, const std::string& dir);
/// CASTLEMIST_SHELL_TOUR_TRAVEL=<dir>: walks, glides and rides in the Map Window on Queensdale with a user's keys,
/// writes a PNG of each step into <dir> with tour.txt, and closes the application (map_travel_tour.cpp).
std::shared_ptr<void> make_travel_tour(App& app, const std::string& dir);
class MapComparePanel;
/// @brief The Map window's comparison, for its tour; null before install_map_tool.
MapComparePanel* map_compare_panel();
class MapPropsList;
/// @brief The Map window's prop list, for a tour; null before install_map_tool.
MapPropsList* map_props_list();
/// @brief What Slint draws of the window @p hwnd as a BMP at @p path, for a tour's picture: painted here, as
///        Windows keeps only what is on a screen. @p screen: its place.
bool save_window_controls(const slint::Window& window, HWND hwnd, const std::string& path, RECT& screen);
/// @brief The Map window while it is open, else null.
HWND map_tool_window();
/// @brief save_window_controls() of the Map window. False without the window.
bool save_map_controls(const std::string& path, RECT& screen);
void close_map_tool();
/// Map names came (castlemist/ui/shell_map_names.h): the Map window's heading and its picker show them.
void map_tool_names_changed();
void install_particle_tool(App& app);
void close_particle_tool();

/// The screenshot tour's steps (shell_tour.cpp): each opens its window through the
/// shell's command, drives it, writes its PNGs into @p dir and what it did to
/// @p log, closes the window and calls @p done.
void tour_map_window(App& app, const std::filesystem::path& dir, std::ostream& log, std::function<void()> done);
void tour_particle_viewer(App& app, const std::filesystem::path& dir, std::ostream& log, std::function<void()> done);

// ---- shared by the two windows ----

/// The classic palette (castlemist/ui/theme.h) on a Slint window's Theme global,
/// as App::apply_palette does for the browser.
template <class ThemeGlobal>
void apply_theme(const ThemeGlobal& t, const castlemist::ui::shell::Palette& p, const std::string& icon_font) {
    auto rgb = [](uint32_t c) {
        return slint::Color::from_rgb_uint8(static_cast<uint8_t>(c >> 16), static_cast<uint8_t>(c >> 8), static_cast<uint8_t>(c));
    };
    t.set_dark(p.dark);
    t.set_bg(rgb(p.bg));
    t.set_panel(rgb(p.panel));
    t.set_raised(rgb(p.card));
    t.set_hairline(rgb(p.border));
    t.set_text(rgb(p.text));
    t.set_muted(rgb(p.subtle));
    t.set_accent(rgb(p.accent));
    t.set_icons(slint::SharedString(std::string_view(icon_font)));
}

/// True when two palettes show the same colours.
bool same_palette(const castlemist::ui::shell::Palette& a, const castlemist::ui::shell::Palette& b);
/// A tool window's first moments as a native window: its icon and the title bar's
/// theme; with @p place, its place too (centred over @p over, kept whole on that
/// monitor's work area). Slint may keep the native window between a hide and the
/// next show: a window the user has moved is not placed again.
void dress_tool_window(HWND window, HWND over, bool place = true);
/// Brings a tool window to the front (restoring it when minimised).
void raise_tool_window(HWND window);
/// A point of a Slint window (logical pixels) on the screen.
POINT tool_to_screen(HWND window, float scale, float x, float y);
/// Shows @p items as a native popup menu at screen point @p at, owned by @p owner,
/// with @p current checked. The pick, or -1.
int pick_from_menu(HWND owner, const std::vector<const char*>& items, int current, POINT at);
/// One switch of a menu of switches.
struct MenuSwitch {
    std::string text;
    bool on = false;
    bool enabled = true;
};
/// The same for switches, each with its own check mark; a greyed one cannot be picked.
int pick_from_menu(HWND owner, const std::vector<MenuSwitch>& items, POINT at);

} // namespace castlemist::shell
