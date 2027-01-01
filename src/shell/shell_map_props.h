/// @file
/// @brief The Map window's prop list as the shell shows it (ui/map_props.slint): the
///        tree, the pictures and the choice of castlemist/ui/shell_map_props.h on the
///        Slint window's properties. shell_tools_map.cpp owns one and ticks it.

#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>

#include <slint.h>

#include "map_window_ui.h"  // generated from ui/map_window_ui.slint

namespace castlemist::shell {

class MapPropsList {
public:
    explicit MapPropsList(slint::ComponentHandle<castlemist_map_ui::MapWindow> win);
    ~MapPropsList();
    MapPropsList(const MapPropsList&) = delete;
    MapPropsList& operator=(const MapPropsList&) = delete;

    /// Connects the window's callbacks. @p hwnd gives the Slint window's own handle, or null. @p opening
    /// is called before the list opens: the marker list has the same place.
    void wire(std::function<HWND()> hwnd, std::function<void()> opening);
    bool is_open() const;
    /// Shows or hides the list. Hiding it takes the choice off.
    void show(bool on);
    /// Ten times a second while a map is open: a new map, late names, finished pictures.
    void tick();
    /// The hosted view is gone (or another map takes its place): forget the map.
    void forget();
    /// The window went to a screen of another scale.
    void rescaled();

    /// A click in the view on placement @p prop. False: not ours (the list is closed).
    bool picked(uint32_t prop);
    /// N, P and Esc in the view: @p by +1, -1, or 0 to take the choice off.
    void step(int by);

    /// For the screenshot tour: chooses the first model whose path holds @p words (the
    /// first of all when none does), and says what is there.
    bool choose_first(const std::string& words);
    size_t row_count() const;
    size_t picture_count() const;

private:
    struct Impl;
    std::unique_ptr<Impl> i_;
};

} // namespace castlemist::shell
