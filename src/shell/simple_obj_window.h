/// @file
/// @brief The window of the simple .obj export (ui/simple_obj.slint over castlemist/ui/shell_simple_obj.h).

#pragma once

#include <windows.h>

#include <slint.h>

#include <string>

#include "castlemist/ui/shell_simple_obj.h"

namespace castlemist::shell {

class App;

/// Opens it over @p owner for @p source; one that is open is closed first.
void open_simple_obj_window(HWND owner, castlemist::ui::shell::SimpleObjModel source);
void close_simple_obj_window();

HWND simple_obj_top();
const slint::Window* simple_obj_ui();
castlemist::ui::shell::SimpleObjTool* simple_obj_tool();
/// As a click on one of SimpleObjTool::kChoices.
void pick_simple_obj_choice(int i);
/// Moves the open window and every later one (physical pixels).
void place_simple_obj_window(int x, int y);

/// CASTLEMIST_SHELL_SIMPLE_OBJ_TOUR=<dir>: opens the models of CASTLEMIST_SHELL_SIMPLE_OBJ_TOUR_BASES
/// one after another, saves each as a simple .obj with pictures of the window into <dir>, then
/// closes the application (simple_obj_tour.cpp).
void start_simple_obj_tour(App& app, const std::string& dir);
void stop_simple_obj_tour();

} // namespace castlemist::shell
