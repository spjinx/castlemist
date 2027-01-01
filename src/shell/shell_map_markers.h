/// @file
/// @brief The Map window's marker switches and marker list as the shell shows them
///        (ui/map_markers.slint): castlemist/ui/shell_map_markers.h on the Slint window's
///        properties. shell_tools_map.cpp owns one and ticks it.

#pragma once

#include <windows.h>

#include <functional>
#include <memory>
#include <string>

#include <slint.h>

#include "map_window_ui.h"  // generated from ui/map_window_ui.slint

#include "castlemist/ui/shell_map_markers.h"

namespace castlemist::shell {

class MapMarkerList {
public:
    explicit MapMarkerList(slint::ComponentHandle<castlemist_map_ui::MapWindow> win);
    ~MapMarkerList();
    MapMarkerList(const MapMarkerList&) = delete;
    MapMarkerList& operator=(const MapMarkerList&) = delete;

    /// @p hwnd gives the Slint window's own handle, or null. @p opening is called before the list opens:
    /// the prop list has the same place.
    void wire(std::function<HWND()> hwnd, std::function<void()> opening);
    /// @p chosen hears of every other marker that is chosen, and of none.
    void on_chosen(std::function<void(const castlemist::ui::shell::MapMarkerChoice&)> chosen);
    bool is_open() const;
    void show(bool on);
    /// Ten times a second while a map is open: a new map, a kind switched, a marker clicked in the view.
    void tick();
    void forget();   ///< the hosted view is gone
    void rescaled(); ///< the window went to a screen of another scale

    /// For the screenshot tour: flies to the first marker whose name holds @p words, or the first of all.
    bool choose_first(const std::string& words);
    size_t row_count() const;

private:
    struct Impl;
    std::unique_ptr<Impl> i_;
};

} // namespace castlemist::shell
