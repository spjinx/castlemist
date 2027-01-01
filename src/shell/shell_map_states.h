/// @file
/// @brief "What is on the map" as the shell shows it beside the Map window's view (ui/map_states.slint):
///        castlemist/ui/shell_map_states.h on the Slint window's properties. shell_tools_map.cpp owns one and
///        ticks it.

#pragma once

#include <windows.h>

#include <functional>
#include <memory>
#include <string>

#include <slint.h>

#include "map_window_ui.h"  // generated from ui/map_window_ui.slint

namespace castlemist::shell {

class MapStatesList {
public:
    explicit MapStatesList(slint::ComponentHandle<castlemist_map_ui::MapWindow> win);
    ~MapStatesList();
    MapStatesList(const MapStatesList&) = delete;
    MapStatesList& operator=(const MapStatesList&) = delete;

    /// @p hwnd gives the Slint window's own handle, or null. @p opening is called before the list opens:
    /// the prop list has the same place.
    void wire(std::function<HWND()> hwnd, std::function<void()> opening);
    bool is_open() const;
    void show(bool on);
    /// Ten times a second while a map is open: a new map, a choice made.
    void tick();
    void forget();   ///< the hosted view is gone

    /// For the screenshot tour: puts the row called @p name on (or in its last state) and flies there. False when there is none.
    bool pick(const std::string& name);

private:
    struct Impl;
    std::unique_ptr<Impl> i_;
};

} // namespace castlemist::shell
