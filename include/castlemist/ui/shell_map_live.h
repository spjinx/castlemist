/// @file
/// @brief The Map window's Follow me for the shell: what the view does with the character of the
///        running game, and one sentence about where it is (src/ui/map_window_live.cpp).
/// @ingroup ui
///
/// The button itself is MapControl::Follow (shell_map_window.h). All of it runs on the UI thread.

#pragma once

#include <string>

namespace castlemist::ui::shell {

struct MapLive {
    int follow = 0;      ///< 0 only show, 1 move along, 2 the player's camera
    std::string words;   ///< "The view goes along with you."; never a character's name
    std::string other;   ///< the map the character is on, when that is another one that can be opened
};
MapLive map_live();
void map_live_pick(int follow);
/// Opens the map the character is on.
void map_live_open();

} // namespace castlemist::ui::shell
