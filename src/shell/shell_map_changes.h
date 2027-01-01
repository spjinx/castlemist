/// @file
/// @brief "Changes" of the Map window's Tools as the shell shows it (ui/map_changes.slint):
///        castlemist/ui/shell_map_changes.h on the Slint window's MapChangesUi. MapToolsPanel owns one.

#pragma once

#include <windows.h>

#include <functional>
#include <memory>

#include <slint.h>

#include "map_window_ui.h"  // generated from ui/map_window_ui.slint

namespace castlemist::shell {

class MapChangesTab {
public:
    explicit MapChangesTab(slint::ComponentHandle<castlemist_map_ui::MapWindow> win);
    ~MapChangesTab();
    MapChangesTab(const MapChangesTab&) = delete;
    MapChangesTab& operator=(const MapChangesTab&) = delete;

    /// @p hwnd gives the Slint window's own handle, or null.
    void wire(std::function<HWND()> hwnd);
    /// Ten times a second while a map is open. @p on: this is the tab on show, so the layer is on.
    void tick(bool on);
    void forget();   ///< the hosted view is gone

private:
    struct Impl;
    std::unique_ptr<Impl> i_;
};

} // namespace castlemist::shell
