/// @file
/// @brief Map Window > Export a piece (ui/map_piece.slint over castlemist/ui/shell_map_piece.h).

#pragma once

#include <windows.h>

#include <slint.h>

#include <cstdint>
#include <memory>
#include <string>

namespace castlemist::ui::shell { class MapPieceTool; }

namespace castlemist::shell {

class App;

/// Opens it over the Map Window @p owner for the map file @p map; one that is open comes to the front, or is
/// closed first when it is another map's.
void open_piece_window(HWND owner, uint32_t map);
/// Also when the Map Window closes.
void close_piece_window();

HWND piece_top();
const slint::Window* piece_ui();
castlemist::ui::shell::MapPieceTool* piece_tool();
/// Moves the open window and every later one (physical pixels).
void place_piece_window(int x, int y);

/// CASTLEMIST_SHELL_TOUR_PIECE=<dir>: pictures of the window on Queensdale, dark and light (map_piece_tour.cpp).
std::shared_ptr<void> make_piece_tour(App& app, const std::string& dir);

} // namespace castlemist::shell
