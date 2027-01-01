/// @file
/// @brief The photo mode window (ui/photo.slint over castlemist/ui/shell_photo.h).

#pragma once

#include <windows.h>

#include <string>

#include "castlemist/ui/shell_photo.h"

namespace slint { class Window; }

namespace castlemist::shell {

class App;

/// Opens photo mode over @p owner for @p source; one that is open is closed first.
void open_photo_window(HWND owner, castlemist::ui::shell::PhotoSource source);
void close_photo_window();
/// Closes photo mode when it was opened from @p owner: its source goes with that window.
void close_photo_of(HWND owner);

HWND photo_top();
const slint::Window* photo_ui();
castlemist::ui::shell::PhotoTool* photo_tool();
/// Moves and sizes the open window (physical pixels).
void place_photo_window(int x, int y, int w, int h);

/// CASTLEMIST_SHELL_PHOTO_TOUR=<dir>: takes photos of a character in photo mode, writes them
/// and pictures of the window into <dir> with a photo-tour.txt, and closes the application
/// (photo_tour.cpp).
void start_photo_tour(App& app, const std::string& dir);
void stop_photo_tour();

} // namespace castlemist::shell
