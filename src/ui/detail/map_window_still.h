/// @file
/// @brief The open Map window's exact camera, and one picture of what it shows at any size: what the
///        comparison with a screenshot needs of it (shell_map_compare.h). In map_window.cpp.
///
/// @warning Not a public header -- internal to `src/ui/`.

#pragma once

#include <cstdint>
#include <vector>

#include "detail/map_window.h"

namespace castlemist::ui {

/// The camera and its view angle (up and down, radians); @p gen: the window's number, another one for each
/// map opened. False before the map is in.
bool mapwin_view(FlyState& at, float& fov, uint64_t* gen = nullptr);
/// Sets them. Follow me lets go of the view, and walking ends.
bool mapwin_set_view(const FlyState& at, float fov);
/// How much of what this camera sees is still loading; 0: it is all there; -1: no map. Also builds a few
/// materials, so call it while the view is hidden and draws nothing itself.
int mapwin_left();
/// The view drawn at @p width x @p height without signs or the chosen prop's green: RGBA from the top.
bool mapwin_still(int width, int height, std::vector<uint8_t>& rgba);

} // namespace castlemist::ui
