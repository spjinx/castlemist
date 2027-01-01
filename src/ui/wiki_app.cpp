/// @file
/// @brief The Wiki button in the program: its settings, its memory and its thread (castlemist/ui/wiki_pages.h).

#include "castlemist/ui/wiki_pages.h"

#include "castlemist/core/write_atomic.h"
#include "castlemist/ui/shell_new_version.h"
#include "detail/app_state.h"

#include <shellapi.h>

#include <ctime>
#include <filesystem>

namespace castlemist::ui::shell {

namespace {

const wchar_t* const kOnPref = L"WikiPages";   // 0 = off; none = on

std::filesystem::path memory_file() { return std::filesystem::path(cmap_cache_path()).replace_filename(L"wiki_pages.json"); }

} // namespace

WikiHost app_wiki_host() {
    WikiHost h;
    h.ticks = [] { return static_cast<uint64_t>(GetTickCount64()); };
    h.now = [] { return static_cast<int64_t>(std::time(nullptr)); };
    if (use_recorded_wiki(h)) return h;
    h.read_on = [] { return read_ui_pref_dword(kOnPref).value_or(1) != 0; };
    h.write_on = [](bool on) { write_ui_pref_dword(kOnPref, on ? 1 : 0); };
    h.may_ask = app_may_go_online;
    h.ask = ask_wiki;
    h.run = run_online_work;
    h.load = [] { return read_wiki_file(memory_file(), 4 * 1024 * 1024); };
    h.save = [](const std::string& text) {
        std::string error;
        core::write_atomic(memory_file(), text, error);
    };
    h.open = [](const std::string& url) { ShellExecuteW(nullptr, L"open", utf8_to_wide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL); };
    return h;
}

WikiPages& wiki_pages() {
    static WikiPages& pages = *new WikiPages(app_wiki_host());   // windows may go after everything else
    return pages;
}

} // namespace castlemist::ui::shell
