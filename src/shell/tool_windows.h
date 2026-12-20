/// @file
/// @brief The shell's own tool windows: the NPC catalogue, the Character Ripper
///        and the API key manager as Slint windows (ui/tools.slint) over
///        castlemist/ui/shell_npc.h and castlemist/ui/shell_character.h.
///
/// install_tool_windows registers them with the classic openers
/// (castlemist/ui/shell_tools.h), so Tools > Character Ripper, Tools > NPC
/// catalogue, the command palette and the data-status card open these. The
/// accessors below are for the screenshot tour (tools_tour.cpp).

#pragma once

#include <windows.h>

#include <functional>
#include <string>

namespace castlemist::ui::shell {
class NpcTool;
class RipperTool;
class KeysTool;
} // namespace castlemist::ui::shell

namespace castlemist::shell {

class App;

/// Once the classic window is embedded. Also starts the tools tour when
/// CASTLEMIST_SHELL_TOOLS_TOUR names a folder.
void install_tool_windows(App& app);
/// The shell is quitting: closes every tool window and takes the openers back.
void close_tool_windows();

void open_npc_window(HWND owner);
void open_ripper_window(HWND owner);
void open_keys_window(HWND owner, std::function<void()> on_changed);

/// The open windows and their controllers (null when closed or not ready yet).
HWND npc_top();
castlemist::ui::shell::NpcTool* npc_tool();
HWND ripper_top();
castlemist::ui::shell::RipperTool* ripper_tool();
/// The Ripper's page: 0 pieces, 1 composition, 2 look.
void ripper_show_page(int page);
HWND keys_top();
castlemist::ui::shell::KeysTool* keys_tool();
void close_tool_window(HWND top);
/// Frames Slint has drawn on an open tool window (0 on the software renderer).
int tool_window_frames(HWND top);
/// Moves and sizes an open tool window (physical pixels).
void place_tool_window(HWND top, int x, int y, int w, int h);

/// CASTLEMIST_SHELL_TOOLS_TOUR=<dir>: opens both tools, previews an NPC and a
/// character, writes a PNG of each into <dir> with a tools-tour.txt of what
/// happened, and closes the application (tools_tour.cpp).
void start_tools_tour(App& app, const std::string& dir);
void stop_tools_tour();

} // namespace castlemist::shell
