/// @file
/// @brief The Map window's list "What is on the map" (shell_map_states.h).

#include "shell_map_states.h"

#include "shell_tools.h"
#include "shown_text.h"

#include "castlemist/ui/shell_map_states.h"
#include "castlemist/ui/shell_map_window.h"

#include <algorithm>
#include <vector>

namespace castlemist::shell {
namespace {

namespace mui = castlemist_map_ui;
namespace cm = castlemist::ui::shell;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

} // namespace

struct MapStatesList::Impl {
    slint::ComponentHandle<mui::MapWindow> win;
    std::function<HWND()> hwnd;
    std::function<void()> opening;
    std::shared_ptr<slint::VectorModel<mui::MapStateItem>> rows = std::make_shared<slint::VectorModel<mui::MapStateItem>>();
    std::vector<cm::MapStateRow> list;   ///< what rows shows
    uint64_t stamp = 0;
    std::shared_ptr<int> alive = std::make_shared<int>(0);

    explicit Impl(slint::ComponentHandle<mui::MapWindow> w) : win(std::move(w)) {}

    bool open() const { return win->get_states_open(); }

    static mui::MapStateItem item(const cm::MapStateRow& r) {
        mui::MapStateItem it{};
        it.head = r.row < 0;
        it.name = ss(r.name);
        it.note = ss(r.note);
        it.tip = ss(r.hint);
        it.state = r.state >= 0 && static_cast<size_t>(r.state) < r.states.size() ? ss(r.states[static_cast<size_t>(r.state)]) : slint::SharedString("All");
        it.two = r.states.size() == 2;
        it.on = r.state < 0 || r.states[static_cast<size_t>(r.state)] == "On";   // some rows say "On" first, some "Off"
        return it;
    }

    void load() {
        const uint64_t now = cm::map_states_stamp();
        if (now == stamp) return;
        stamp = now;
        const cm::MapStateList l = cm::map_states_now();
        // The same rows: only those that changed are written, so the list keeps its place.
        const bool same = l.rows.size() == list.size() && std::equal(l.rows.begin(), l.rows.end(), list.begin(), [](const auto& a, const auto& b) {
            return a.name == b.name && a.hint == b.hint;
        });
        if (same) {
            for (size_t i = 0; i < list.size(); ++i)
                if (!(l.rows[i] == list[i])) rows->set_row_data(i, item(l.rows[i]));
        } else {
            std::vector<mui::MapStateItem> items;
            for (const cm::MapStateRow& r : l.rows) items.push_back(item(r));
            rows->set_vector(std::move(items));
            win->set_state_scroll_y(0);
        }
        list = l.rows;
        win->set_state_summary(ss(l.summary));
        win->set_state_normal_day(l.normal_day);
        win->set_state_everything(l.everything);
        win->set_states_there(!list.empty());
        if (list.empty()) win->set_states_open(false);
    }

    const cm::MapStateRow* row(int i) const {
        return i >= 0 && static_cast<size_t>(i) < list.size() && list[static_cast<size_t>(i)].row >= 0 ? &list[static_cast<size_t>(i)] : nullptr;
    }

    void picked() {
        load();
        cm::map_focus_view();   // the keys belong to the view
    }

    void states_menu(int i, float x, float y) {
        const HWND h = hwnd ? hwnd() : nullptr;
        const cm::MapStateRow* r = row(i);
        if (!h || !r) return;
        const cm::MapStateRow kept = *r;   // the menu runs its own message loop
        const uint64_t was = stamp;
        std::vector<const char*> items;
        for (const std::string& s : kept.states) items.push_back(s.c_str());
        const int pick = pick_from_menu(h, items, kept.state, tool_to_screen(h, win->window().scale_factor(), x, y));
        if (pick >= 0 && cm::map_is_open() && cm::map_states_stamp() == was) cm::map_state_pick(kept.row, pick);
        picked();
    }

    void show(bool on) {
        if (on == open() || (on && !win->get_states_there())) return;
        if (on && opening) opening();
        win->set_states_open(on);
    }
};

MapStatesList::MapStatesList(slint::ComponentHandle<mui::MapWindow> win) : i_(std::make_unique<Impl>(std::move(win))) {}
MapStatesList::~MapStatesList() = default;

void MapStatesList::wire(std::function<HWND()> hwnd, std::function<void()> opening) {
    Impl* i = i_.get();
    i->hwnd = std::move(hwnd);
    i->opening = std::move(opening);
    i->win->set_state_rows(i->rows);
    i->win->on_states_toggled([i] {
        i->show(!i->open());
        cm::map_focus_view();
    });
    i->win->on_state_normal_day_picked([i] {
        cm::map_state_normal_day();
        i->picked();
    });
    i->win->on_state_everything_picked([i] {
        cm::map_state_everything();
        i->picked();
    });
    i->win->on_state_next([i](int at) {
        if (const cm::MapStateRow* r = i->row(at)) cm::map_state_pick(r->row, r->state == 0 ? 1 : 0);
        i->picked();
    });
    // A menu runs its own message loop: open it from the event loop, not from the click.
    i->win->on_state_menu([i, alive = std::weak_ptr<int>(i->alive)](int at, float x, float y) {
        slint::invoke_from_event_loop([i, alive, at, x, y] {
            if (!alive.expired()) i->states_menu(at, x, y);
        });
    });
    i->win->on_state_look_at([i](int at) {
        if (const cm::MapStateRow* r = i->row(at)) cm::map_state_show(r->row);
        cm::map_focus_view();
    });
}

bool MapStatesList::is_open() const { return i_->open(); }
void MapStatesList::show(bool on) { i_->show(on); }
void MapStatesList::tick() { i_->load(); }

void MapStatesList::forget() {
    i_->stamp = 0;
    i_->list.clear();
    i_->rows->set_vector({});
    i_->win->set_states_there(false);
    i_->win->set_states_open(false);
}

bool MapStatesList::pick(const std::string& name) {
    i_->load();
    for (const cm::MapStateRow& r : i_->list)
        if (r.row >= 0 && r.name == name && !r.states.empty()) {
            const auto on = std::find(r.states.begin(), r.states.end(), "On");
            const int row = r.row;
            cm::map_state_pick(row, static_cast<int>((on != r.states.end() ? on : r.states.end() - 1) - r.states.begin()));
            cm::map_state_show(row);
            i_->load();
            return true;
        }
    return false;
}

} // namespace castlemist::shell
