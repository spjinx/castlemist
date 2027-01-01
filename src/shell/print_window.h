/// @file
/// @brief The window of Export for 3D printing (ui/print.slint over castlemist/ui/shell_print.h).

#pragma once

#include <windows.h>

#include <slint.h>

#include <string>

#include "castlemist/ui/shell_print.h"

namespace castlemist::shell {

class App;

/// Opens it over @p owner for @p source; one that is open is closed first.
void open_print_window(HWND owner, castlemist::ui::shell::PrintSource source);
void close_print_window();
/// Closes it when it was opened from @p owner.
void close_print_of(HWND owner);

HWND print_top();
const slint::Window* print_ui();
castlemist::ui::shell::PrintTool* print_tool();
/// Moves the open window and every later one (physical pixels).
void place_print_window(int x, int y);

/// CASTLEMIST_SHELL_PRINT_TOUR=<dir>: prints of a character and a model, with pictures of the
/// window, into <dir> (print_tour.cpp).
void start_print_tour(App& app, const std::string& dir);
void stop_print_tour();

} // namespace castlemist::shell
