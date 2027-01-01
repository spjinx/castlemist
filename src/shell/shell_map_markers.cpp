/// @file
/// @brief The Map window's marker switches and marker list (shell_map_markers.h).

#include "shell_map_markers.h"

#include "drawn_side.h"
#include "shown_text.h"

#include "castlemist/ui/shell_map_markers.h"
#include "castlemist/ui/shell_map_window.h"

#include <algorithm>
#include <cstring>
#include <optional>
#include <string_view>
#include <vector>

namespace castlemist::shell {
namespace {

namespace mui = castlemist_map_ui;
namespace cm = castlemist::ui::shell;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

std::string kind_name(cm::MapMarkerKind k) { return castlemist::format::marker_kind_name(k, true); }

class MarkerRowModel final : public slint::Model<mui::MarkerRow> {
public:
    cm::MapMarkerTree tree;
    std::vector<slint::Image> pictures;   ///< by icon
    std::vector<bool> there;              ///< the icon could be read
    int chosen = -1;

    size_t row_count() const override { return tree.rows().size(); }
    std::optional<mui::MarkerRow> row_data(size_t i) const override {
        if (i >= tree.rows().size()) return std::nullopt;
        const auto& r = tree.rows()[i];
        mui::MarkerRow out{};
        out.head = r.head;
        if (r.head) {
            out.name = ss(kind_name(r.kind));
            out.note = ss(std::to_string(r.count));
            out.open = r.open;
            return out;
        }
        const cm::MapMarkerItem& m = tree.items()[static_cast<size_t>(r.item)];
        out.name = ss(m.name);
        out.note = ss(m.note);
        out.chosen = m.marker == chosen;
        if (const auto at = static_cast<size_t>(m.icon); m.icon >= 0 && at < there.size() && there[at]) {
            out.has_picture = true;
            out.picture = pictures[at];
        }
        return out;
    }
    void changed() { notify_reset(); }
    void row_changed(int i) {
        if (i >= 0 && static_cast<size_t>(i) < tree.rows().size()) notify_row_changed(static_cast<size_t>(i));
    }
};

} // namespace

struct MapMarkerList::Impl {
    slint::ComponentHandle<mui::MapWindow> win;
    std::function<HWND()> hwnd;
    std::function<void()> opening;
    std::function<void(const cm::MapMarkerChoice&)> chosen;
    std::shared_ptr<MarkerRowModel> rows = std::make_shared<MarkerRowModel>();
    std::shared_ptr<slint::VectorModel<mui::MarkerKindItem>> kinds = std::make_shared<slint::VectorModel<mui::MarkerKindItem>>();
    uint64_t stamp = 0;
    size_t maps = 0;
    uint32_t shown = 0;           ///< the kinds the switches show
    int scroll_row = -1, scroll_ticks = 0;

    explicit Impl(slint::ComponentHandle<mui::MapWindow> w) : win(std::move(w)) {}

    bool open() const { return win->get_markers_open(); }

    void texts() {
        const size_t all = rows->tree.items().size(), hit = rows->tree.matches();
        std::string s;
        if (all && hit == all) s = std::to_string(all) + (all == 1 ? " marker" : " markers");
        else if (all) s = std::to_string(hit) + " of " + std::to_string(all) + " markers";
        if (all && maps > 1) s += ", from " + std::to_string(maps) + " maps with this ground";
        win->set_marker_summary(ss(s));
        win->set_marker_empty(ss(all ? "No marker has that name." : cm::map_markers_note()));
    }
    void rows_changed() {
        rows->changed();
        texts();
    }

    void load() {
        const uint64_t now = cm::map_markers_stamp();
        if (now == stamp) {
            if (!now) texts();   // reading, or why there are none
            return;
        }
        const cm::MapMarkerData data = cm::map_markers_data();
        stamp = now;
        maps = data.maps;
        rows->pictures.clear();
        rows->there.clear();
        for (const auto& i : data.icons) {
            const bool ok = i.width > 0 && i.height > 0 && i.rgba.size() == static_cast<size_t>(i.width) * static_cast<size_t>(i.height) * 4;
            const float side = win->global<mui::MapDrawn>().get_marker();
            rows->pictures.push_back(ok ? fitted_image(win, side, side, i.width, i.height, i.rgba) : slint::Image());
            rows->there.push_back(ok);
        }
        rows->tree.set(data.items);
        std::vector<mui::MarkerKindItem> list;
        shown = cm::map_marker_kinds();
        for (size_t k = 0; k < cm::kMapMarkerKinds; ++k) {
            if (!data.counts[k]) continue;
            mui::MarkerKindItem it{};
            it.kind = static_cast<int>(k);
            it.name = ss(kind_name(static_cast<cm::MapMarkerKind>(k)));
            it.count = ss(std::to_string(data.counts[k]));
            it.on = shown >> k & 1u;
            if (const int icon = data.kind_icons[k]; icon >= 0) {
                const auto& from = data.icons[static_cast<size_t>(icon)];
                const float side = win->global<mui::MapDrawn>().get_marker_kind();
                it.has_picture = true;
                it.picture = fitted_image(win, side, side, from.width, from.height, from.rgba);
            }
            list.push_back(it);
        }
        kinds->set_vector(std::move(list));
        rows_changed();
    }

    void switches() {
        const uint32_t now = cm::map_marker_kinds();
        if (now == shown) return;
        shown = now;
        for (size_t i = 0; i < kinds->row_count(); ++i) {
            mui::MarkerKindItem it = *kinds->row_data(i);
            it.on = shown >> it.kind & 1u;
            kinds->set_row_data(i, it);
        }
    }

    void choice() {
        const cm::MapMarkerChoice c = cm::map_marker_choice();
        if (c.marker == rows->chosen) return;
        const int was = rows->chosen;
        const size_t had = rows->tree.rows().size();
        rows->chosen = c.marker;
        const int row = c.marker >= 0 ? rows->tree.reveal(c.marker) : -1;
        if (rows->tree.rows().size() != had) {
            rows_changed();
        } else {
            rows->row_changed(rows->tree.row_of(was));
            rows->row_changed(row);
        }
        win->set_marker_has_choice(c.marker >= 0);
        win->set_marker_title(ss(c.title));
        win->set_marker_link(ss(c.link));
        if (chosen) chosen(c);
        if (row >= 0) scroll_row = row, scroll_ticks = 3;   // the list's height settles over the next frames
    }

    void scroll() {
        if (scroll_ticks <= 0) return;
        --scroll_ticks;
        const float h = win->get_marker_row_h(), view = win->get_marker_list_h();
        if (h <= 0 || view <= 0) return;
        const float top = static_cast<float>(scroll_row) * h, now = -win->get_marker_scroll_y();
        if (top >= now && top + h <= now + view) return;
        const float most = std::max(0.0f, static_cast<float>(rows->tree.rows().size()) * h - view);
        win->set_marker_scroll_y(-std::clamp(top - (view - h) / 2, 0.0f, most));
    }

    void set_filter(const std::string& text) {
        rows->tree.set_filter(text);
        scroll_ticks = 0;
        rows_changed();
        win->set_marker_scroll_y(0);
    }

    void go(int row) {
        const auto& all = rows->tree.rows();
        if (row < 0 || static_cast<size_t>(row) >= all.size()) return;
        const auto r = all[static_cast<size_t>(row)];
        if (r.head) {
            rows->tree.toggle(r.kind);
            rows_changed();
            return;
        }
        cm::map_marker_show(rows->tree.items()[static_cast<size_t>(r.item)].marker);
        choice();
    }

    int first_item() const {
        const auto& all = rows->tree.rows();
        const auto it = std::find_if(all.begin(), all.end(), [](const auto& r) { return !r.head; });
        return it == all.end() ? -1 : static_cast<int>(it - all.begin());
    }

    void tick() {
        const HWND h = hwnd ? hwnd() : nullptr;
        const bool elsewhere = !h || GetFocus() != h;
        if (win->get_marker_keys_elsewhere() != elsewhere) win->set_marker_keys_elsewhere(elsewhere);
        if (stamp && !cm::map_markers_stamp()) forget();
        const cm::MapControlState on = cm::map_control_state(cm::MapControl::Markers);
        if (!on.checked || !on.enabled) return show(false);
        load();
        switches();
        choice();
        if (open()) scroll();
    }

    void show(bool on) {
        if (on == open()) return;
        if (on && opening) opening();
        win->set_markers_open(on);
        if (on) scroll_ticks = rows->chosen >= 0 ? 3 : 0;
    }

    void forget() {
        stamp = 0;
        maps = 0;
        rows->chosen = -1;
        rows->tree.set({});
        rows->tree.set_filter("");
        kinds->set_vector({});
        scroll_ticks = 0;
        win->set_marker_filter("");
        win->set_marker_scroll_y(0);
        win->set_marker_has_choice(false);
        rows_changed();
    }
};

MapMarkerList::MapMarkerList(slint::ComponentHandle<mui::MapWindow> win) : i_(std::make_unique<Impl>(std::move(win))) {}
MapMarkerList::~MapMarkerList() = default;

void MapMarkerList::wire(std::function<HWND()> hwnd, std::function<void()> opening) {
    Impl* i = i_.get();
    i->hwnd = std::move(hwnd);
    i->opening = std::move(opening);
    i->win->set_marker_rows(i->rows);
    i->win->set_marker_kinds(i->kinds);
    i->texts();
    // After each of these WASD, Tab and Esc belong to the view again.
    i->win->on_markers_toggled([i] {
        i->show(!i->open());
        cm::map_focus_view();
    });
    i->win->on_marker_kind([i](int kind) {
        cm::map_marker_kind_click(static_cast<cm::MapMarkerKind>(kind));
        i->switches();
        cm::map_focus_view();
    });
    i->win->on_marker_row([i](int row) {
        i->go(row);
        cm::map_focus_view();
    });
    i->win->on_marker_copy([] {
        cm::map_marker_copy_link();
        cm::map_focus_view();
    });
    i->win->on_marker_take_off([i] {
        cm::map_marker_clear();
        i->choice();
        cm::map_focus_view();
    });
    i->win->on_marker_edited([i](slint::SharedString t) { i->set_filter(std::string(t.data(), t.size())); });
    i->win->on_marker_accepted([i] { i->go(i->first_item()); });   // the caret stays: another name can be typed at once
    i->win->on_marker_focus_wanted([i] {
        if (const HWND h = i->hwnd ? i->hwnd() : nullptr) SetFocus(h);
        i->win->set_marker_keys_elsewhere(false);
        i->win->set_marker_focus_ask(i->win->get_marker_focus_ask() + 1);
    });
}

void MapMarkerList::on_chosen(std::function<void(const cm::MapMarkerChoice&)> chosen) { i_->chosen = std::move(chosen); }
bool MapMarkerList::is_open() const { return i_->open(); }
void MapMarkerList::show(bool on) { i_->show(on); }
void MapMarkerList::tick() { i_->tick(); }
void MapMarkerList::forget() { i_->forget(); }
void MapMarkerList::rescaled() {
    if (!std::exchange(i_->stamp, 0)) return;
    i_->load();
}
bool MapMarkerList::choose_first(const std::string& words) {
    i_->load();
    i_->set_filter(words);
    if (i_->first_item() < 0) i_->set_filter("");
    const int row = i_->first_item();
    if (row < 0) return false;
    const int marker = i_->rows->tree.items()[static_cast<size_t>(i_->rows->tree.rows()[static_cast<size_t>(row)].item)].marker;
    i_->set_filter("");
    cm::map_marker_show(marker);
    i_->choice();
    return true;
}
size_t MapMarkerList::row_count() const { return i_->rows->tree.rows().size(); }

} // namespace castlemist::shell
