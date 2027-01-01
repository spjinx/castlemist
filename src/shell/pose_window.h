/// @file
/// @brief The pose maker's panel (ui/pose.slint over castlemist/ui/shell_pose.h).

#pragma once

#include <windows.h>

#include <slint.h>

#include <string>

#include "castlemist/ui/shell_pose.h"

namespace castlemist::shell {

class App;

/// Opens the panel beside @p owner for @p view and starts a pose there; one that is open is closed
/// first, its pose stays.
void open_pose_window(HWND owner, castlemist::ui::shell::PoseView view);
void close_pose_window();
/// Closes it when it was opened from @p owner: its view goes with that window.
void close_pose_of(HWND owner);

HWND pose_top();
const slint::Window* pose_ui();
castlemist::ui::shell::PoseTool* pose_tool();
/// Moves the open panel and every later one (physical pixels).
void place_pose_window(int x, int y);

/// CASTLEMIST_SHELL_POSE_TOUR=<dir>: poses the models of CASTLEMIST_SHELL_POSE_TOUR_BASES, takes pictures of
/// them and of the windows into <dir> with a pose-tour.txt, and closes the application (pose_tour.cpp).
void start_pose_tour(App& app, const std::string& dir);
void stop_pose_tour();

} // namespace castlemist::shell
