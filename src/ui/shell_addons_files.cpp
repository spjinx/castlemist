/// @file
/// @brief Where the add-ons and their switches are (castlemist/ui/shell_addons.h).

#include "castlemist/ui/shell_addons.h"

#include "castlemist/character/look_store.h"

#include <windows.h>

namespace castlemist::ui::shell {

namespace fs = std::filesystem;

namespace {

fs::path settings_folder() {
    wchar_t dir[1024];
    const DWORD n = GetEnvironmentVariableW(L"CASTLEMIST_KEY_DIR", dir, 1024);
    return n && n < 1024 ? fs::path(dir) : character::default_look_file().parent_path();
}

} // namespace

fs::path default_addons_folder() { return settings_folder() / "addons"; }
fs::path default_addon_switches_file() { return settings_folder() / "addons.json"; }

} // namespace castlemist::ui::shell
