#pragma once

#include <string>
#include <windows.h>

namespace castlemist::ui {

enum class SetupLocation { Blender, BlenderScripts, Template, Index, Bink };

std::wstring setup_location(SetupLocation location);
void set_setup_location(SetupLocation location, const std::wstring& value);
void apply_setup_locations();
bool edit_setup_locations(HWND owner);

} // namespace castlemist::ui
