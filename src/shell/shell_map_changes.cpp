/// @file
/// @brief "Changes" of the Map window's Tools (shell_map_changes.h).

#include "shell_map_changes.h"
#include "shell_tools.h"
#include "shown_text.h"

#include "castlemist/ui/shell_map_changes.h"
#include "castlemist/ui/shell_map_window.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace castlemist::shell {
namespace {

namespace mui = castlemist_map_ui;
namespace cm = castlemist::ui::shell;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

/// Only the rows on show are made.
class ChangeModel final : public slint::Model<mui::ChangeRow> {
public:
    size_t count = 0;

    size_t row_count() const override { return count; }
    std::optional<mui::ChangeRow> row_data(size_t i) const override {
        if (i >= count) return std::nullopt;
        const cm::MapChangeRow row = cm::map_change_row(i);
        mui::ChangeRow r{};
        r.name = ss(row.name);
        r.words = ss(row.words);
        r.colour = slint::Color::from_argb_encoded(0xFF000000u | row.color);
        return r;
    }
    void changed() { notify_reset(); }
};

} // namespace

struct MapChangesTab::Impl {
    slint::ComponentHandle<mui::MapWindow> win;
    std::function<HWND()> hwnd;
    std::shared_ptr<ChangeModel> rows = std::make_shared<ChangeModel>();
    std::vector<std::string> versions;
    int version = -1;
    uint64_t seen = 0;
    std::string list;   ///< what the rows are of: a click on one leaves them and the scrolling alone

    explicit Impl(slint::ComponentHandle<mui::MapWindow> w) : win(std::move(w)) {}
    const mui::MapChangesUi& ui() const { return win->global<mui::MapChangesUi>(); }

    void pick_version(float x, float y) {
        const HWND h = hwnd ? hwnd() : nullptr;
        if (!h || !cm::map_is_open()) return;
        std::vector<MenuSwitch> items;
        for (size_t i = 0; i < versions.size(); ++i) items.push_back({versions[i], static_cast<int>(i) == version, true});
        items.push_back({"Another Gw2.dat...", false, true});
        const int pick = pick_from_menu(h, items, tool_to_screen(h, win->window().scale_factor(), x, y));
        // The menu ran its own message loop: the view may be gone.
        if (pick >= 0 && cm::map_is_open()) {
            if (static_cast<size_t>(pick) + 1 == items.size()) cm::map_changes_pick_dat(h);
            else cm::map_changes_version(pick);
        }
        cm::map_focus_view();
    }

    void tick() {
        const uint64_t now = cm::map_changes_stamp();
        if (now == seen) return;
        seen = now;
        const cm::MapChangesView v = cm::map_changes_view();
        versions = v.versions;
        version = v.version;
        ui().set_ready(v.ready);
        ui().set_version(ss(version >= 0 ? versions[static_cast<size_t>(version)] : std::string()));
        ui().set_words(ss(!v.ready ? "The map is still loading." : v.working ? "Comparing..." : !v.note.empty() ? v.note : v.summary));
        ui().set_rest(ss(v.rest));
        ui().set_before_there(v.can_show_before);
        ui().set_before_shown(v.before_shown);
        ui().set_chosen(v.chosen);
        const std::string of = std::to_string(version) + "\n" + v.summary + "\n" + std::to_string(v.count);
        if (of == list) return;
        list = of;
        rows->count = v.count;
        rows->changed();
        ui().set_scroll(0);
    }
};

MapChangesTab::MapChangesTab(slint::ComponentHandle<mui::MapWindow> win) : i_(std::make_unique<Impl>(std::move(win))) {}
MapChangesTab::~MapChangesTab() = default;

void MapChangesTab::wire(std::function<HWND()> hwnd) {
    Impl* const i = i_.get();
    i->hwnd = std::move(hwnd);
    const mui::MapChangesUi& ui = i->ui();
    ui.set_rows(i->rows);
    ui.on_pick_version([i](float x, float y) { i->pick_version(x, y); });
    ui.on_go([i](int row) {
        cm::map_change_go(row);
        i->tick();
        cm::map_focus_view();
    });
    // The view is made anew: not inside the button's own click.
    ui.on_show_before([](bool before) {
        slint::invoke_from_event_loop([before] { cm::map_changes_before(before); });
    });
}

void MapChangesTab::tick(bool on) {
    cm::map_changes_show(on);
    if (on) i_->tick();
}

void MapChangesTab::forget() {
    i_->seen = 0;
    i_->list.clear();
    i_->rows->count = 0;
    i_->rows->changed();
}

} // namespace castlemist::shell
