/// @file
/// @brief The hotbar and the start page (windows_panel.h).

#include "windows_panel.h"

#include "pose_window.h"
#include "shell_app.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "castlemist/ui/hotbar.h"
#include "castlemist/ui/shell_windows.h"

#include <algorithm>
#include <vector>

namespace castlemist::shell {
namespace {

slint::SharedString ss(std::string_view s) { return castlemist::shell::shown_text(s); }

using Items = slint::VectorModel<WindowItem>;

} // namespace

struct WindowsPanel::Impl {
    App& app;
    cm::Hotbar bar{cm::app_hotbar_host()};
    std::shared_ptr<Items> on_bar = std::make_shared<Items>();
    std::shared_ptr<Items> to_add = std::make_shared<Items>();
    std::shared_ptr<slint::VectorModel<WindowGroup>> groups = std::make_shared<slint::VectorModel<WindowGroup>>();
    std::vector<std::shared_ptr<Items>> cards;   // of each group
    std::vector<int> sizes;
    bool menu_marked = false;

    const Windows& g() const { return app.ui->global<Windows>(); }

    explicit Impl(App& a) : app(a) {
        g().set_bar(on_bar);
        g().set_picker(to_add);
        g().set_groups(groups);
        g().set_bar_on(bar.shown());
        fill_bar();
        fill_page("");
        g().on_open([this](slint::SharedString id) { later([this, id = std::string(id)] { open(id); }); });
        g().on_run([this](slint::SharedString id) { later([this, id = std::string(id)] { app.run_command(id); }); });
        g().on_pin([this](slint::SharedString id, bool on) {
            if (on ? bar.add(id) : bar.remove(id)) changed();
        });
        g().on_bar_move([this](int from, int to) {
            if (bar.move(from, to)) changed();
        });
        g().on_bar_menu([this](int at, float x, float y) { later([this, at, x, y] { menu(at, x, y); }); });
        g().on_pick_asked([this] {
            app.focus_shell();
            g().set_picker_query("");
            fill_picker("");
        });
        g().on_picker_edited([this](slint::SharedString q) { fill_picker(q); });
        g().on_query_edited([this](slint::SharedString q) { fill_page(q); });
        g().on_enter([this] {
            if (const cm::WindowRow* w = card(g().get_current())) later([this, id = std::string(w->id)] { open(id); });
        });
        g().on_step([this](int at, int key, int cols) { return cm::grid_step(sizes, at, static_cast<cm::GridKey>(key), cols); });
    }

    /// From the event loop: a command may open a dialog with its own message loop.
    void later(std::function<void()> what) {
        slint::invoke_from_event_loop([this, what = std::move(what)] {
            if (app.core_ready && !app.quitting) what();
        });
    }

    WindowItem item(const cm::WindowRow& w) const {
        WindowItem it{};
        it.id = ss(w.id);
        it.name = ss(w.name);
        it.line = ss(w.line);
        it.icon = slint::SharedString(w.icon);
        it.subject = ss(cm::subject_name(w.subject));
        it.needs = w.needs == cm::WindowNeeds::Archive;
        it.pinned = bar.has(w.id);
        return it;
    }

    void fill_bar() {
        std::vector<WindowItem> v;
        for (const std::string& id : bar.items())
            if (const cm::WindowRow* w = cm::find_window(id)) v.push_back(item(*w));
        on_bar->set_vector(std::move(v));
    }

    void fill_picker(std::string_view query) {
        std::vector<WindowItem> v;
        for (const cm::WindowRow* w : cm::find_windows(query))
            if (!bar.has(w->id)) v.push_back(item(*w));
        g().set_picker_current(0);
        to_add->set_vector(std::move(v));
    }

    void fill_page(std::string_view query) {
        const std::vector<const cm::WindowRow*> found = cm::find_windows(query);
        std::vector<WindowGroup> v;
        cards.clear();
        sizes.clear();
        int at = 0, best = 0;
        for (const cm::Subject s : cm::subjects()) {
            std::vector<WindowItem> items;
            for (const cm::WindowRow& w : cm::windows()) {
                if (w.subject != s || std::find(found.begin(), found.end(), &w) == found.end()) continue;
                if (&w == found.front()) best = at;
                items.push_back(item(w));
                items.back().at = at++;
            }
            if (items.empty()) continue;
            sizes.push_back(static_cast<int>(items.size()));
            cards.push_back(std::make_shared<Items>(std::move(items)));
            WindowGroup group{};
            group.name = ss(cm::subject_name(s));
            group.items = cards.back();
            v.push_back(std::move(group));
        }
        g().set_current(best);
        groups->set_vector(std::move(v));
    }

    /// The window on card @p at of the page.
    const cm::WindowRow* card(int at) const {
        for (const auto& group : cards) {
            const int n = static_cast<int>(group->row_count());
            if (at >= 0 && at < n) return cm::find_window(std::string_view(group->row_data(static_cast<size_t>(at))->id));
            at -= n;
        }
        return nullptr;
    }

    /// The bar has other windows: it, and the pins of the cards on show.
    void changed() {
        fill_bar();
        for (const auto& group : cards)
            for (size_t i = 0; i < group->row_count(); ++i) {
                WindowItem it = *group->row_data(i);
                const bool on = bar.has(std::string_view(it.id));
                if (it.pinned == on) continue;
                it.pinned = on;
                group->set_row_data(i, it);
            }
    }

    void menu(int at, float x, float y) {
        const std::vector<std::string> ids = bar.items();
        if (at < 0 || at >= static_cast<int>(ids.size())) return;
        const int last = static_cast<int>(ids.size()) - 1;
        enum : UINT_PTR { Open = 1, TakeOut, Left, Right, Hide };
        HMENU menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING, Open, L"&Open");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING | (at > 0 ? 0 : MF_GRAYED), Left, L"Move &left");
        AppendMenuW(menu, MF_STRING | (at < last ? 0 : MF_GRAYED), Right, L"Move &right");
        AppendMenuW(menu, MF_STRING, TakeOut, L"&Take out");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, Hide, L"&Hide the hotbar");
        const POINT p = app.to_screen(x, y);
        const UINT_PTR id = cm::track_menu(menu, p.x, p.y);
        DestroyMenu(menu);
        if (!id || app.quitting || bar.items() != ids) return;
        if (id == Open) open(ids[at]);
        else if (id == TakeOut && bar.remove(ids[at])) changed();
        else if (id == Left && bar.move(at, at - 1)) changed();
        else if (id == Right && bar.move(at, at + 1)) changed();
        else if (id == Hide) toggle();
    }

    void toggle() {
        bar.show(!bar.shown());
        g().set_bar_on(bar.shown());
        mark_menu();
        app.ui->set_status_task(bar.shown() ? slint::SharedString() : ss("The hotbar is off. " + cm::menu_place("shell.hotbar") + " brings it back."));
    }
    void mark_menu() { cm::check_menu_item(cm::find_command("shell.hotbar")->shell_id, bar.shown()); }

    void open(std::string_view id) {
        // These two ask or start again when they are opened twice; the others come to the front themselves.
        const HWND there = id == "tools.map-window" ? map_tool_window() : id == "tools.pose" ? pose_top() : nullptr;
        if (there) return raise_tool_window(there);
        app.run_command(id);
    }
};

WindowsPanel::WindowsPanel(App& app) : i_(std::make_unique<Impl>(app)) {}
WindowsPanel::~WindowsPanel() = default;

void WindowsPanel::tick() {
    if (!i_->menu_marked) i_->menu_marked = true, i_->mark_menu();
    if (const bool open = cm::archive_loaded(); open != i_->g().get_archive()) i_->g().set_archive(open);
}

void WindowsPanel::show_page() {
    i_->app.focus_shell();
    if (!std::string_view(i_->g().get_query()).empty()) {
        i_->g().set_query("");
        i_->fill_page("");
    }
    i_->g().set_page_asked(true);
    i_->g().set_page_focus(i_->g().get_page_focus() + 1);
}

void WindowsPanel::leave_page() {
    if (i_->g().get_page_asked()) i_->g().set_page_asked(false);
}

void WindowsPanel::toggle_bar() { i_->toggle(); }

void WindowsPanel::open(std::string_view id) { i_->open(id); }

} // namespace castlemist::shell
