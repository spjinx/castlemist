#pragma once

#include <functional>
#include <string>
#include <windows.h>

namespace castlemist::ui {

enum class SetupLocation { Blender, BlenderScripts, Template, Index, Bink, UnityProject };

std::wstring setup_location(SetupLocation location);
void set_setup_location(SetupLocation location, const std::wstring& value);
void apply_setup_locations();
/// The Locations editor. @p saved runs once changed paths were saved (never after a
/// cancel, or a save that changed nothing). In the classic window this is a dialog box
/// and returns when it closes, @p saved already run. In the browser shell it opens the
/// editor in the shell's setup window (castlemist/ui/shell_dialogs.h) and returns at
/// once; @p saved runs when its Save is clicked.
void edit_setup_locations(HWND owner, std::function<void()> saved);

} // namespace castlemist::ui
