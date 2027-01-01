/// @file
/// @brief The dye helper's window (ui/dyes.slint over castlemist/ui/shell_dye_helper.h).

#pragma once

#include <windows.h>

#include <slint.h>

#include <functional>
#include <string>

#include "castlemist/ui/shell_dye_helper.h"
#include "castlemist/ui/shell_skin_finder.h"

namespace castlemist::ui::char_editor {
class CharCreator;
}

namespace castlemist::shell {

class App;

/// Opens it beside @p owner for the character @p creator has (null: none now); one that is open comes to the front.
/// @p coming runs right before the helper puts dyes on that character. @p wear puts a skin on it and says why not.
void open_dyes_window(HWND owner, std::function<castlemist::ui::char_editor::CharCreator*()> creator, std::function<void()> coming,
                      std::function<std::string(uint32_t skin)> wear);
void close_dyes_window();
/// Closes it when it was opened from @p owner.
void close_dyes_of(HWND owner);
/// The character changed, or @p error says why it did not.
void dyes_character_changed(const std::string& error = {});

HWND dyes_top();
const slint::Window* dyes_ui();
castlemist::ui::shell::DyeHelper* dyes_tool();
castlemist::ui::shell::SkinFinder* dyes_skins();
void dyes_page(bool skins);   ///< its page Skins, or Dyes
/// Moves the open one and every later one (physical pixels).
void place_dyes_window(int x, int y);
/// Its dropper held, pulled to @p at of the screen, and let go.
void dyes_drop(POINT at);

/// CASTLEMIST_SHELL_DYES_TOUR=<dir>: dresses characters, puts sets of dyes on them, saves pictures of them and of the
/// window into <dir> with a dyes-tour.txt, and closes the application (dyes_tour.cpp).
void start_dyes_tour(App& app, const std::string& dir);
void stop_dyes_tour();

} // namespace castlemist::shell
