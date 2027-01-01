/// @file
/// @brief The one table of the program's windows: command, name, one plain line, icon,
///        subject. The menus, the hotbar, the start page and Ctrl+K all read it.
/// @ingroup ui
///
/// A new window is one new row in windows() (src/ui/shell_windows.cpp) and its case in the
/// WM_COMMAND switch of src/ui/window_proc.cpp, which opens it. Texts that name a menu ask
/// menu_place(), so they stay right when a window moves. Tested in
/// tests/test_ui_shell_windows.cpp.

#pragma once

#include <windows.h>

#include <string>
#include <string_view>
#include <vector>

namespace castlemist::ui::shell {

/// The menus that open windows, in the order of the menu bar.
enum class Subject { Characters, GameLists, World, PicturesSound, Tools, Help };

/// "Game lists"
const char* subject_name(Subject s);
const std::vector<Subject>& subjects();

/// What a window is of no use without.
enum class WindowNeeds { Nothing, Archive };

struct WindowRow {
    const char* id;        ///< its command: "tools.recipes"
    const char* name;      ///< "Recipes": in the menus, on the hotbar and on its card
    const char* line;      ///< what it is for, in one plain line without a full stop
    const char* icon;      ///< one letter of the Windows icon font, in UTF-8
    Subject subject;       ///< the menu it is in
    WindowNeeds needs;
    UINT_PTR legacy_id;    ///< the classic window's WM_COMMAND id; 0 for a shell window
    UINT_PTR shell_id;     ///< a shell window's menu id; 0 otherwise
    const char* shortcut;  ///< "Ctrl+M", or ""
    const char* was;       ///< more words a search finds it by, as its older menu name
};

/// Every window, by subject and in menu order.
const std::vector<WindowRow>& windows();
const WindowRow* find_window(std::string_view id);
/// The windows that have every word of @p query in their name, line, subject or older name;
/// those with the first word in their name come first.
std::vector<const WindowRow*> find_windows(std::string_view query);

/// Add the classic window's own windows of @p s to @p menu, each with its own letter key.
void append_windows(HMENU menu, Subject s);

/// Where a command is, for texts: "World > Map Window". Only its title when it is in no
/// menu; empty for an unknown command.
std::string menu_place(std::string_view command_id);
std::wstring menu_place_w(std::string_view command_id);

/// What a window says when it has nothing to read from: no open archive, or no index of it.
/// The same words everywhere, with the menu that helps.
std::string needs_dat();
std::string needs_index();

} // namespace castlemist::ui::shell
