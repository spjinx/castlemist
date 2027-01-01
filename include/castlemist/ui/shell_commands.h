/// @file
/// @brief The browser shell's command table: every action its menus, toolbar,
///        command palette and shortcuts offer, and how each is routed.
/// @ingroup ui
///
/// A command that exists in the classic window's menu carries that menu item's
/// WM_COMMAND id and is routed to the classic window procedure, so it runs the very
/// code a menu click runs. The others are the shell's own (About, the palette,
/// history, the preview tabs). Pure and tested headless (tests/test_ui_shell.cpp):
/// every id build_menu() puts in the classic menu must have a command here.

#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::ui::shell {

/// Ids of the shell's own commands in a menu (TrackPopupMenu returns them). Far
/// from the classic window's ids (1001-2300).
inline constexpr UINT_PTR kProblemReportMenuId = 1160;
inline constexpr UINT_PTR kShellCommandBase = 0x7000;

struct Command {
    const char* id;         ///< "file.open"
    const char* title;      ///< "Open .dat..."
    const char* menu;       ///< "File", "View", "Characters", ... "Help" ("" = palette only)
    UINT_PTR legacy_id;     ///< the classic window's WM_COMMAND id; 0 for a shell command
    UINT_PTR shell_id;      ///< kShellCommandBase + n for a shell command; 0 otherwise
    const char* shortcut;   ///< "Ctrl+O", or ""
    const char* also = "";  ///< more words a search finds it by, as an older menu name
    const char* line = "";  ///< what it is for (windows: castlemist/ui/shell_windows.h)
};

/// Every command, in menu order.
const std::vector<Command>& commands();
const Command* find_command(std::string_view id);
/// The command a menu returned (a classic id or a shell id), or null.
const Command* command_for_menu_id(UINT_PTR menu_id);

/// Every command id in @p menu and its submenus, in order (separators and
/// submenu items left out).
std::vector<UINT_PTR> menu_command_ids(HMENU menu);

/// Where a command goes: @p legacy gets a classic WM_COMMAND id, @p shell a shell
/// command's id string. Each returns false when it could not run the command.
struct CommandRouter {
    std::function<bool(UINT_PTR legacy_id)> legacy;
    std::function<bool(std::string_view id)> shell;
};
/// Runs @p id through @p router. False for an unknown id or when the target refused it.
bool route_command(std::string_view id, const CommandRouter& router);
/// The same, for an id a menu returned.
bool route_menu_id(UINT_PTR menu_id, const CommandRouter& router);

/// The commands whose title (or id) contains every word of @p query, case
/// ignored, best first (a title starting with the query, then a word starting
/// with it, then anywhere); all of them, in menu order, for an empty query.
std::vector<const Command*> filter_commands(std::string_view query);

/// A key press, as the shortcut table matches it.
struct KeyChord {
    bool ctrl = false, shift = false, alt = false;
    std::string key;  ///< "O", "F1", "Left", "1"
};
/// The command bound to @p chord, or null.
const Command* command_for_chord(const KeyChord& chord);

} // namespace castlemist::ui::shell
