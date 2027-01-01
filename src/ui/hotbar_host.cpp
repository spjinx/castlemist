/// @file
/// @brief Where the program keeps the hotbar (castlemist/ui/hotbar.h): beside the theme and
///        the other window settings of this user (ui_prefs.cpp).

#include "castlemist/ui/hotbar.h"
#include "castlemist/ui/shell_new_version.h"
#include "castlemist/ui/shell_windows.h"
#include "detail/app_state.h"

namespace castlemist::ui::shell {
namespace {

const wchar_t* const kItems = L"Hotbar";          // commands with spaces between; "-" = none
const wchar_t* const kHidden = L"HotbarHidden";   // 1 = View > Show the hotbar is off

} // namespace

HotbarHost app_hotbar_host() {
    HotbarHost h;
    h.known = [](std::string_view id) { return find_window(id) != nullptr; };
    // A test or picture run is told by its variables, as the new-version notice tells it.
    if (!new_version_may_ask(true, environment_names())) return h;
    h.read = [] { return wide_to_utf8(read_ui_pref_string(kItems)); };
    h.write = [](const std::string& s) { write_ui_pref_string(kItems, utf8_to_wide(s)); };
    h.read_shown = [] { return read_ui_pref_dword(kHidden).value_or(0) == 0; };
    h.write_shown = [](bool on) { write_ui_pref_dword(kHidden, on ? 0 : 1); };
    return h;
}

} // namespace castlemist::ui::shell
