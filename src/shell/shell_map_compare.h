/// @file
/// @brief Compare with my screenshot as the shell shows it (ui/map_compare.slint):
///        castlemist/ui/shell_map_compare.h on the Slint window's properties.
///        shell_tools_map.cpp owns one and ticks it.

#pragma once

#include <windows.h>

#include <functional>
#include <memory>

#include <slint.h>

#include "map_window_ui.h"  // generated from ui/map_window_ui.slint

namespace castlemist::ui::shell {
class MapCompare;
}

namespace castlemist::shell {

class MapComparePanel {
public:
    explicit MapComparePanel(slint::ComponentHandle<castlemist_map_ui::MapWindow> win);
    ~MapComparePanel();
    MapComparePanel(const MapComparePanel&) = delete;
    MapComparePanel& operator=(const MapComparePanel&) = delete;

    /// @p hwnd gives the Slint window's own handle, or null. @p opening is called before the list opens:
    /// the prop list and the marker list have the same place.
    void wire(std::function<HWND()> hwnd, std::function<void()> opening);
    /// The list of pictures.
    void show(bool on);
    /// Ten times a second while a map is open.
    void tick();
    void forget();             ///< the Map window closes: off
    /// The pictures cover the map's view: it must not get the keyboard.
    bool covers_view() const;
    bool opens_map() const;    ///< it changes the map itself, unasked

    castlemist::ui::shell::MapCompare& compare();   ///< for the tour
    const castlemist_map_ui::CompareUi& ui() const;
    const castlemist_map_ui::MapWindow& window() const;

private:
    struct Impl;
    std::unique_ptr<Impl> i_;
};

} // namespace castlemist::shell
