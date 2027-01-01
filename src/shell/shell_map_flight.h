/// @file
/// @brief The Map window's vista flight: the buttons on a vista's card and the bar while one is under way.
#pragma once

#include "map_window_ui.h"

namespace castlemist::shell {

void wire_map_flight(const slint::ComponentHandle<castlemist_map_ui::MapWindow>& win);
/// Ten times a second.
void tick_map_flight(const slint::ComponentHandle<castlemist_map_ui::MapWindow>& win);

} // namespace castlemist::shell
