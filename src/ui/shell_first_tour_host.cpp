/// @file
/// @brief What the short tour asks of this program and its saved settings
///        (castlemist/ui/shell_first_tour.h).

#include "castlemist/ui/shell_first_tour.h"

#include "castlemist/ui/shell_new_version.h"
#include "detail/app_state.h"

#include <shellapi.h>

namespace castlemist::ui::shell {
namespace {

const wchar_t* const kOfferedPref = L"FirstTourOffered";   // 1 = the offer was made

/// True once anything of Castlemist's was saved for this user (the key of ui_prefs.cpp and theme.cpp).
bool settings_exist() {
    HKEY key = nullptr;
    const LSTATUS r = RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\castlemist", 0, KEY_READ, &key);
    if (key) RegCloseKey(key);
    return r != ERROR_FILE_NOT_FOUND;   // one that cannot be read is there too
}

std::vector<std::string> arguments() {
    std::vector<std::string> out;
    int n = 0;
    LPWSTR* const list = CommandLineToArgvW(GetCommandLineW(), &n);
    if (!list) return {"?"};   // unknown: as if there were one
    for (int i = 1; i < n; ++i) out.push_back(wide_to_utf8(list[i]));
    LocalFree(list);
    return out;
}

} // namespace

FirstTourHost app_first_tour_host() {
    FirstTourHost h;
    h.now = [] { return static_cast<uint64_t>(GetTickCount64()); };
    h.used_before = settings_exist;
    // The new-version notice has the list of the variables a user may have set.
    h.may_offer = [] { return tour_may_offer(arguments(), !new_version_may_ask(true, environment_names())); };
    h.keep_offered = [] { write_ui_pref_dword(kOfferedPref, 1); };
    return h;
}

} // namespace castlemist::ui::shell
