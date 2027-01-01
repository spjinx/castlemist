/// @file
/// @brief The Map window's Tools panel as the shell shows it (ui/map_tools.slint): castlemist/ui/shell_map_tools.h
///        on the Slint window's MapToolsUi. shell_tools_map.cpp owns one and ticks it.

#pragma once

#include <windows.h>

#include <functional>
#include <memory>
#include <string>

#include <slint.h>

#include "map_window_ui.h"  // generated from ui/map_window_ui.slint

namespace castlemist::shell {

class MapToolsPanel {
public:
    enum Tab { Ground, Measure, GoTo, Changes, Paths };

    explicit MapToolsPanel(slint::ComponentHandle<castlemist_map_ui::MapWindow> win);
    ~MapToolsPanel();
    MapToolsPanel(const MapToolsPanel&) = delete;
    MapToolsPanel& operator=(const MapToolsPanel&) = delete;

    /// @p hwnd gives the Slint window's own handle, or null. @p opening is called before the panel opens: the
    /// other lists have the same place.
    void wire(std::function<HWND()> hwnd, std::function<void()> opening);
    bool is_open() const;
    void show(bool on);
    void show_tab(Tab tab);
    /// Ctrl+G: the search for a place, with the caret in it.
    void find_place();
    bool measuring() const;
    /// Ten times a second while a map is open.
    void tick();
    void forget();   ///< the hosted view is gone

    /// For the screenshot tour: types @p text and goes to what Enter would. "" when it went, else what is said.
    std::string go(const std::string& text);
    const castlemist_map_ui::MapToolsUi& ui() const;

private:
    struct Impl;
    std::unique_ptr<Impl> i_;
};

} // namespace castlemist::shell
