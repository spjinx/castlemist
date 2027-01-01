/// @file
/// @brief The star of the browser shell (shell_stars.h).

#include "shell_stars.h"

#include "shell_app.h"
#include "shell_win32.h"
#include "shown_text.h"
#include "tool_windows.h"

#include "castlemist/ui/shell_bridge.h"

namespace castlemist::shell {

using castlemist::character::kFavoritesList;

namespace {

/// Numbers of their own, away from the row menu's.
constexpr UINT_PTR kStar = 2000, kNewCollection = 2001, kWindow = 2002, kCollections = 2010;
constexpr size_t kMenuCollections = 30;

slint::SharedString ss(std::string_view s) { return castlemist::shell::shown_text(s); }

std::wstring menu_text(const std::string& name) {
    std::string out;
    for (const char c : name) out += c == '&' ? std::string("&&") : std::string(1, c);
    return to_wide(out);
}

}  // namespace

StarHook::StarHook(Thing what, std::function<void(int)> show) : what_(std::move(what)), show_(std::move(show)) {
    listener_ = cm::favorites().listen([this] { refresh(); });
}

StarHook::~StarHook() { cm::favorites().unlisten(listener_); }

void StarHook::refresh() {
    const std::optional<cm::FavoriteThing> t = what_();
    show_(!t ? 0 : cm::favorites().starred(t->key()) ? 2 : 1);
}

std::string StarHook::click() {
    const std::optional<cm::FavoriteThing> t = what_();
    return t ? cm::favorites().toggle(*t) : std::string();   // refresh() follows from the change
}

Stars::Stars(App& app) : app_(app) {
    app_.tree_rows.favorites_count = [] { return cm::favorites().starred_files()->size(); };
    app_.ui->on_star_clicked([this] {
        slint::invoke_from_event_loop([this] {
            if (!app_.quitting && app_.selected_base) toggle(app_.selected_base, kFavoritesList);
        });
    });
    listener_ = cm::favorites().listen([this] { changed(); });
}

Stars::~Stars() { cm::favorites().unlisten(listener_); }

bool Stars::on_branch() const {
    return app_.cat && app_.node >= 0 && static_cast<size_t>(app_.node) < app_.cat->nodes.size() &&
           app_.cat->nodes[static_cast<size_t>(app_.node)].special == cm::NodeSpecial::Favorites;
}

void Stars::changed() {
    if (app_.quitting) return;
    app_.tree_rows.recount(cm::NodeSpecial::Favorites);
    app_.refresh_visible_names();   // the marks of the rows on show, and the title's star
    show_title();
    if (on_branch()) app_.request_list();
}

void Stars::show_title() {
    const uint32_t base = app_.selected_base;
    const bool file = base && cm::loose_file_path().empty() && cm::made_preview().title.empty() && !cm::file_ids_of_base(base).empty();
    app_.ui->set_preview_star(!file ? 0 : cm::favorites().starred_file(base) ? 2 : 1);
}

void Stars::toggle_current() {
    if (app_.pending_base && app_.rest_timer.running()) return toggle(app_.pending_base, kFavoritesList);
    if (app_.ui->global<MaterialsView>().get_page_on())
        return app_.ui->set_status_task("A material is on show. Only files can get a star here.");
    if (!cm::loose_file_path().empty() || !cm::made_preview().title.empty())
        return app_.ui->set_status_task("This is no file of the game's archive, so it cannot get a star.");
    if (!app_.selected_base) return app_.ui->set_status_task("Pick a file first.");
    toggle(app_.selected_base, kFavoritesList);
}

void Stars::toggle(uint32_t base, const std::string& list) {
    const auto t = cm::favorites().file_thing(base);
    app_.ui->set_status_task(ss(t ? cm::favorites().toggle_in(list, *t)
                                  : "This file has no file ID. A game update could move it, so it cannot get a star."));
}

void Stars::add_to_menu(HMENU menu, uint32_t base) {
    menu_lists_.clear();
    const auto t = cm::favorites().file_thing(base);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (t ? 0u : static_cast<UINT>(MF_GRAYED)), kStar,
                cm::favorites().starred_file(base) ? L"Take out of Favorites\tCtrl+D" : L"Add to Favorites\tCtrl+D");
    HMENU sub = CreatePopupMenu();
    const auto& lists = cm::favorites().store().lists();
    for (size_t i = 1; t && i < lists.size() && menu_lists_.size() < kMenuCollections; ++i) {
        const bool in = cm::favorites().store().has(lists[i].id, t->key());
        AppendMenuW(sub, MF_STRING | (in ? static_cast<UINT>(MF_CHECKED) : 0u), kCollections + menu_lists_.size(), menu_text(lists[i].name).c_str());
        menu_lists_.push_back(lists[i].id);
    }
    if (!menu_lists_.empty()) AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(sub, MF_STRING, kNewCollection, L"New collection...");
    AppendMenuW(sub, MF_STRING, kWindow, lists.size() > kMenuCollections + 1 ? L"All collections..." : L"Open the Favorites window");
    AppendMenuW(menu, MF_POPUP | (t ? 0u : static_cast<UINT>(MF_GRAYED)), reinterpret_cast<UINT_PTR>(sub), L"Collections");   // goes with the menu
}

bool Stars::picked_in_menu(UINT_PTR id, uint32_t base) {
    if (id == kStar) return toggle(base, kFavoritesList), true;
    if (id == kWindow) return open_favorites_window(), true;
    if (id == kNewCollection) {
        const auto t = cm::favorites().file_thing(base);
        std::string list, error;
        if (t && cm::favorites().change([&](cm::FavoritesStore& s, std::string& e) { return s.create("New collection", list, e) && s.put(list, *t, e); }, error))
            show_favorites_list(list, true);
        else app_.ui->set_status_task(ss(error));
        return true;
    }
    if (id >= kCollections && id - kCollections < menu_lists_.size()) return toggle(base, menu_lists_[id - kCollections]), true;
    return false;
}

std::shared_ptr<const std::vector<uint32_t>> Stars::listed() const {
    return on_branch() ? cm::favorites().starred_files() : nullptr;
}

std::string Stars::empty_text() const {
    if (!app_.shown_query.empty() && app_.shown_query.size() <= 60)
        return "Nothing here fits \"" + app_.shown_query + "\". Clear the search to see all.";
    if (!on_branch() || !cm::favorites().starred_files()->empty()) return "No entries match.";
    return cm::favorites().starred_elsewhere() ? "None of your favorites is a file of this Gw2.dat. Tools > Favorites shows them all."
                                               : "No favorites yet. Right-click a file, or press Ctrl+D.";
}

std::string Stars::elsewhere() const {
    const size_t n = on_branch() ? cm::favorites().starred_elsewhere() : 0;
    return n ? "  \xC2\xB7  " + cm::format_count(n) + " more in Tools > Favorites" : std::string();
}

} // namespace castlemist::shell
