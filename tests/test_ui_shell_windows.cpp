/// @file
/// @brief The one table of windows (castlemist/ui/shell_windows.h), the menus made of it, and
///        that no text of the program or its guide names a menu a window is not in.

#include "test_framework.h"

#include "castlemist/ui/hotbar.h"
#include "castlemist/ui/shell_commands.h"
#include "castlemist/ui/shell_windows.h"
#include "detail/app_state.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>
#include <set>
#include <string>
#include <vector>

namespace shell = castlemist::ui::shell;

#define CHECK_MSG(cond, msg)                                                         \
    do {                                                                             \
        if (!(cond)) ::castlemist::test::fail(__FILE__, __LINE__, std::string(msg)); \
    } while (0)

namespace {

std::string file_text(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::string s((std::istreambuf_iterator<char>(f)), {});
    std::erase(s, '\r');
    return s;
}

std::vector<std::wstring> texts_of(HMENU menu) {
    std::vector<std::wstring> out;
    for (int i = 0; i < GetMenuItemCount(menu); ++i) {
        wchar_t text[160]{};
        GetMenuStringW(menu, static_cast<UINT>(i), text, 160, MF_BYPOSITION);
        if (*text) out.emplace_back(text);
    }
    return out;
}

/// "World > Map Window" is a place: some command of that menu has a title @p text starts with.
bool is_place(const std::string& menu, const std::string& text) {
    if (menu == "View" && text.starts_with("Theme")) return true;   // its own small menu
    for (const shell::Command& c : shell::commands()) {
        std::string title = c.title;
        if (title.ends_with("...")) title.resize(title.size() - 3);
        if (menu == c.menu && text.starts_with(title)) return true;
    }
    return false;
}

} // namespace

CM_TEST(shell_windows, rows_are_short_and_plain_and_each_has_its_own_icon) {
    std::set<std::string> ids, names, icons;
    int subject = 0;
    for (const shell::WindowRow& w : shell::windows()) {
        CHECK_MSG(ids.insert(w.id).second, w.id);
        CHECK_MSG(names.insert(w.name).second, w.name);
        CHECK_MSG(icons.insert(w.icon).second, std::string("this icon is taken: ") + w.name);
        CHECK_MSG(std::strlen(w.icon) == 3, w.name);   // one letter of the icon font
        CHECK_MSG(std::strlen(w.name) <= 24, w.name);
        const std::string line = w.line;
        CHECK_MSG(!line.empty() && line.size() <= 52 && line.back() != '.' && std::isupper(static_cast<unsigned char>(line[0])), line);
        CHECK_MSG((w.legacy_id == 0) != (w.shell_id == 0), w.name);
        CHECK_MSG(static_cast<int>(w.subject) >= subject, std::string("not beside its subject: ") + w.name);
        subject = static_cast<int>(w.subject);
        const shell::Command* c = shell::find_command(w.id);
        CHECK(c != nullptr);
        if (c) CHECK_EQ(std::string(c->menu), std::string(shell::subject_name(w.subject)));
    }
    for (const std::string& id : shell::Hotbar::first_items()) CHECK_MSG(shell::find_window(id) != nullptr, id);
    CHECK(shell::find_window("file.open") == nullptr);
}

CM_TEST(shell_windows, the_menus_have_every_window_with_its_own_letter) {
    HMENU bar = castlemist::ui::build_menu();
    const std::vector<std::wstring> names = texts_of(bar);
    CHECK_EQ(names.size(), 2 + shell::subjects().size());
    CHECK(names[0] == L"&File" && names[1] == L"&View");
    for (size_t i = 0; i < shell::subjects().size(); ++i) {
        const shell::Subject s = shell::subjects()[i];
        CHECK(names[i + 2] == L"&" + castlemist::ui::utf8_to_wide(shell::subject_name(s)));
        std::vector<UINT_PTR> want;
        for (const shell::WindowRow& w : shell::windows())
            if (w.subject == s && w.legacy_id) want.push_back(w.legacy_id);
        CHECK(shell::menu_command_ids(GetSubMenu(bar, static_cast<int>(i) + 2)) == want);
    }
    for (int i = 1; i < GetMenuItemCount(bar); ++i) {
        std::set<wchar_t> letters;
        for (const std::wstring& t : i == 1 ? names : texts_of(GetSubMenu(bar, i))) {
            const size_t at = t.find(L'&');
            CHECK_MSG(at != t.npos && at + 1 < t.size() && letters.insert(static_cast<wchar_t>(towlower(t[at + 1]))).second,
                      castlemist::ui::wide_to_utf8(t));
        }
    }
    DestroyMenu(bar);
}

CM_TEST(shell_windows, the_buttons_of_the_window_are_the_menus_in_their_order) {
    const std::string slint = file_text(std::filesystem::path(CM_SHELL_UI_DIR) / "windows.slint");
    const std::regex button(R"re(text: "([^"]+)";[^\n]*root\.requested\((\d+), x, y\))re");
    std::vector<std::string> found;
    for (std::sregex_iterator it(slint.begin(), slint.end(), button), end; it != end; ++it) {
        CHECK_EQ((*it)[2].str(), std::to_string(found.size()));
        found.push_back((*it)[1].str());
    }
    std::vector<std::string> want = {"File", "View"};
    for (const shell::Subject s : shell::subjects()) want.emplace_back(shell::subject_name(s));
    CHECK(found == want);
}

CM_TEST(shell_windows, a_search_finds_words_of_the_name_first_and_the_old_name) {
    CHECK_EQ(shell::find_windows("").size(), shell::windows().size());
    const auto first = [](const char* q) {
        const auto found = shell::find_windows(q);
        return found.empty() ? std::string() : std::string(found.front()->id);
    };
    CHECK_EQ(first("map"), std::string("tools.map-window"));
    CHECK_EQ(first("MUSIC"), std::string("tools.music"));
    CHECK_EQ(first("jade bots"), std::string("tools.mounts"));
    CHECK_EQ(first("game lists books"), std::string("tools.books"));
    CHECK(shell::find_windows("zzzz").empty());
    // Ctrl+K: the older names of the menus still work.
    for (const auto& [query, id] : std::vector<std::pair<const char*, const char*>>{
             {"decode chat link", "tools.chat-link"}, {"decode token filename bytes", "tools.token-decoder"},
             {"pose the model on show", "tools.pose"}, {"last game update", "tools.whats-new"},
             {"game folder, template, index", "tools.setup"}, {"is everything current", "tools.data-status"},
             {"open a homestead", "tools.homestead"}, {"character creation (game 1:1)", "tools.character-editor"},
             {"shaders in the game program", "tools.exe-shaders"}}) {
        const auto found = shell::filter_commands(query);
        CHECK_MSG(!found.empty() && std::string(found.front()->id) == id, query);
    }
}

CM_TEST(shell_windows, a_text_can_ask_where_a_command_is) {
    CHECK_EQ(shell::menu_place("tools.map-window"), std::string("World > Map Window"));
    CHECK_EQ(shell::menu_place("tools.setup"), std::string("Help > Set up castlemist"));
    CHECK_EQ(shell::menu_place("shell.problem-report"), std::string("Help > Problem report"));
    CHECK_EQ(shell::menu_place("go.back"), std::string("Go back"));
    CHECK_EQ(shell::menu_place("no.such"), std::string());
    // The same words in every window that has nothing to read from.
    CHECK_EQ(shell::needs_dat(), std::string("Open Gw2.dat first (File > Open .dat)."));
    CHECK_EQ(shell::needs_index(), std::string("This needs the index of your game files. Help > Set up castlemist builds it."));
    CHECK(shell::menu_place_w("view.texture-gallery") == L"Pictures and sound > Texture Gallery");
}

// A window that moves to another menu, or comes with a text of its own, is caught here.
CM_TEST(shell_windows, no_text_names_a_menu_the_window_is_not_in) {
    namespace fs = std::filesystem;
    const fs::path root = fs::path(CM_SOURCE_DIR);
    const std::regex place(R"re((View|Characters|Game lists|World|Pictures and sound|Tools|Help)\s*>\s+([A-Z][^"*<]{0,60}))re");
    int seen = 0;
    const auto scan = [&](const fs::path& file, bool code) {
        const std::string text = file_text(file);
        for (std::sregex_iterator it(text.begin(), text.end(), place), end; it != end; ++it) {
            const auto at = static_cast<size_t>(it->position());
            if (code) {   // only what is inside quotes: an odd number of them before it in its line
                const size_t line = text.rfind('\n', at) + 1;
                if (std::count(text.begin() + static_cast<std::ptrdiff_t>(line), text.begin() + static_cast<std::ptrdiff_t>(at), '"') % 2 == 0) continue;
                if (const size_t note = text.find("//", line); note < at) continue;
            }
            const std::string words = std::regex_replace((*it)[2].str(), std::regex(R"(\s+)"), " ");
            ++seen;
            CHECK_MSG(is_place((*it)[1].str(), words), file.filename().string() + ": " + (*it)[1].str() + " > " + words);
        }
    };
    for (const char* dir : {"src", "docs"})
        for (const auto& e : fs::recursive_directory_iterator(root / dir)) {
            const std::string path = e.path().generic_string(), ext = e.path().extension().string();
            // Notes of older versions and plans tell how it was then.
            if (!e.is_regular_file() || path.find("/release-notes/") != path.npos || path.find("/superpowers/") != path.npos) continue;
            if (ext == ".md") scan(e.path(), false);
            else if (ext == ".cpp" || ext == ".h" || ext == ".slint") scan(e.path(), true);
        }
    CHECK(seen > 60);
}

// A new window needs a word in the user's guide: a page of its own, or a part of one.
CM_TEST(shell_windows, the_guide_names_every_window) {
    std::string guide;
    for (const auto& e : std::filesystem::directory_iterator(std::filesystem::path(CM_SOURCE_DIR) / "docs/using/tools"))
        if (e.path().extension() == ".md") guide += file_text(e.path());
    guide = std::regex_replace(guide, std::regex(R"(\s+)"), " ");
    CHECK(shell::windows().size() > 30);
    for (const auto& w : shell::windows()) CHECK_MSG(guide.find(w.name) != guide.npos, w.name);
}
