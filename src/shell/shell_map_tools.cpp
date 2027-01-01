/// @file
/// @brief The Map window's Tools panel (shell_map_tools.h).

#include "shell_map_tools.h"
#include "shell_map_changes.h"
#include "shell_map_paths.h"
#include "shown_text.h"

#include "castlemist/ui/shell_map_changes.h"
#include "castlemist/ui/shell_map_markers.h"
#include "castlemist/ui/shell_map_tools.h"
#include "castlemist/ui/shell_map_window.h"

#include <algorithm>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace castlemist::shell {
namespace {

namespace mui = castlemist_map_ui;
namespace cm = castlemist::ui::shell;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

std::string with_commas(uint64_t n) {
    std::string s = std::to_string(n);
    for (size_t at = s.size(); at > 3; at -= 3) s.insert(at - 3, ",");
    return s;
}

/// The places the search found. Only the rows on show are made.
class PlaceModel final : public slint::Model<mui::PlaceRow> {
public:
    std::vector<cm::MapPlace> all;
    std::vector<uint32_t> found;

    size_t row_count() const override { return found.size(); }
    std::optional<mui::PlaceRow> row_data(size_t i) const override {
        if (i >= found.size()) return std::nullopt;
        mui::PlaceRow r{};
        r.name = ss(all[found[i]].name);
        r.note = ss(all[found[i]].note);
        return r;
    }
    void changed() { notify_reset(); }
};

} // namespace

struct MapToolsPanel::Impl {
    slint::ComponentHandle<mui::MapWindow> win;
    std::function<HWND()> hwnd;
    std::function<void()> opening;
    std::shared_ptr<PlaceModel> places = std::make_shared<PlaceModel>();
    std::shared_ptr<slint::VectorModel<mui::GroundRow>> kinds = std::make_shared<slint::VectorModel<mui::GroundRow>>();
    std::shared_ptr<slint::VectorModel<mui::MeasureRow>> measured = std::make_shared<slint::VectorModel<mui::MeasureRow>>();
    std::vector<cm::MapGroundRow> kinds_seen;
    std::vector<std::pair<std::string, std::string>> measured_seen;
    uint64_t seen = 0, places_seen = 0;
    bool focus_soon = false;
    std::string said;   ///< why the last search went nowhere
    MapChangesTab changes;
    MapPathsTab paths;

    explicit Impl(slint::ComponentHandle<mui::MapWindow> w) : win(w), changes(w), paths(std::move(w)) {}
    const mui::MapToolsUi& ui() const { return win->global<mui::MapToolsUi>(); }

    void facts() {
        const uint64_t now = cm::map_tools_stamp();
        if (now == seen) return;
        seen = now;
        const cm::MapToolsView v = cm::map_tools_view();
        ui().set_ready(v.ready);
        ui().set_look(static_cast<int>(v.look));
        ui().set_only(v.only);
        ui().set_under(ss(v.under));
        ui().set_walls(v.walls);
        ui().set_walls_there(v.wall_count > 0);
        ui().set_walls_words(ss(!v.ready ? "" : v.wall_count == 0 ? "This map has none" : v.wall_count == 1 ? "1 on this map" : with_commas(v.wall_count) + " on this map"));
        ui().set_kinds_note(ss(v.ready ? "Nothing on this map is solid but the land." : "The map is still loading."));
        if (v.kinds != kinds_seen) {
            kinds_seen = v.kinds;
            std::vector<mui::GroundRow> rows;
            for (const cm::MapGroundRow& k : kinds_seen) {
                mui::GroundRow r{};
                r.kind = k.kind;
                r.name = ss(k.name);
                r.note = ss(k.note);
                r.count = ss(with_commas(k.triangles));
                r.colour = slint::Color::from_argb_encoded(0xFF000000u | k.color);
                r.stands_out = k.stands_out;
                rows.push_back(r);
            }
            kinds->set_vector(std::move(rows));
        }
        ui().set_measuring(v.measuring);
        ui().set_measure_words(ss(!v.measuring   ? "How far is it? Press Measure, then click two points on the map."
                                  : v.points.empty() ? "Click where it starts."
                                  : v.points.size() == 1 ? "Now click where it ends."
                                                  : "Click again to go on from there. Esc ends it."));
        if (v.measure != measured_seen) {
            measured_seen = v.measure;
            std::vector<mui::MeasureRow> rows;
            for (const auto& [name, value] : measured_seen) {
                mui::MeasureRow r{};
                r.name = ss(name);
                r.value = ss(value);
                rows.push_back(r);
            }
            measured->set_vector(std::move(rows));
        }
    }

    std::string text() const { return std::string(std::string_view(ui().get_place_text())); }

    void words() {
        const auto point = cm::map_point_of(text());
        const size_t all = places->all.size(), hit = places->found.size();
        std::string s = said;
        if (s.empty() && point) s = "Enter flies to that point.";
        else if (s.empty() && all) s = hit == all ? with_commas(all) + (all == 1 ? " place" : " places") : with_commas(hit) + " of " + with_commas(all) + " places";
        ui().set_place_words(ss(s));
        ui().set_place_note(ss(point ? "Three numbers are a point of the map: east, north, and down." : all ? "No place has that name." : cm::map_places_note()));
    }

    void search() {
        said.clear();
        places->found = cm::map_place_search(places->all, text());
        places->changed();
        ui().set_place_current(0);
        ui().set_place_scroll(0);
        words();
    }

    void load_places() {
        cm::map_places_want();
        const uint64_t now = cm::map_markers_stamp();
        if (now == places_seen) {
            if (!now) words();   // reading, or why there are none
            return;
        }
        places_seen = now;
        places->all = cm::map_places();
        search();
    }

    void go(int row) {
        if (row < 0 || static_cast<size_t>(row) >= places->found.size()) return;
        ui().set_place_current(row);
        said = cm::map_place_go(places->all[places->found[static_cast<size_t>(row)]].marker) ? "" : "The view can not go there now.";
        words();
    }

    void enter() {
        if (const auto point = cm::map_point_of(text())) {
            said = cm::map_point_go(*point);
            return words();
        }
        go(ui().get_place_current());
    }

    void focus_search() {
        if (const HWND h = hwnd ? hwnd() : nullptr) SetFocus(h);
        ui().set_keys_elsewhere(false);
        ui().set_focus_ask(ui().get_focus_ask() + 1);
    }

    void watch() {
        cm::map_ground_watch(ui().get_open() && ui().get_tab() == Ground);
        changes.tick(ui().get_open() && ui().get_tab() == Changes);
        paths.tick(ui().get_open() && ui().get_tab() == Paths);
    }

    void show(bool on) {
        if (on && !ui().get_open() && opening) opening();
        ui().set_open(on);
        watch();
        if (on) tick();
    }

    void tick() {
        const HWND h = hwnd ? hwnd() : nullptr;
        const bool elsewhere = !h || GetFocus() != h;
        if (ui().get_keys_elsewhere() != elsewhere) ui().set_keys_elsewhere(elsewhere);
        facts();   // the button is lit while measuring, with the panel closed too
        if (cm::map_changes_asked()) {   // from the What's new window
            ui().set_tab(Changes);
            return show(true);
        }
        if (!ui().get_open()) return;
        watch();   // a new map starts without
        if (ui().get_tab() == GoTo) load_places();
    }

    void forget() {
        seen = places_seen = 0;
        changes.forget();
        paths.forget();
        said.clear();
        kinds_seen.clear();
        measured_seen.clear();
        kinds->set_vector({});
        measured->set_vector({});
        places->all.clear();
        places->found.clear();
        places->changed();
        ui().set_place_text("");
        ui().set_measuring(false);
        ui().set_ready(false);
        ui().set_under("");
        ui().set_walls_words("");
        words();
    }
};

MapToolsPanel::MapToolsPanel(slint::ComponentHandle<mui::MapWindow> win) : i_(std::make_unique<Impl>(std::move(win))) {}
MapToolsPanel::~MapToolsPanel() = default;

void MapToolsPanel::wire(std::function<HWND()> hwnd, std::function<void()> opening) {
    Impl* const i = i_.get();
    i->changes.wire(hwnd);
    i->paths.wire(hwnd);
    i->hwnd = std::move(hwnd);
    i->opening = std::move(opening);
    const mui::MapToolsUi& ui = i->ui();
    ui.set_kinds(i->kinds);
    ui.set_measured(i->measured);
    ui.set_places(i->places);
    i->words();
    // After each of these WASD, Tab and Esc belong to the view again.
    ui.on_toggled([i] {
        i->show(!i->ui().get_open());
        cm::map_focus_view();
    });
    ui.on_pick_tab([this](int tab) {
        show_tab(static_cast<Tab>(tab));
        if (tab == GoTo) i_->focus_soon = true;   // the box is made with the next frame
        else cm::map_focus_view();
    });
    ui.on_pick_look([i](int look) {
        cm::map_ground_look(static_cast<cm::MapGroundLook>(look));
        i->tick();
        cm::map_focus_view();
    });
    ui.on_pick_kind([i](int kind) {
        // Only that kind says something with the kinds on show.
        if (i->ui().get_look() != static_cast<int>(cm::MapGroundLook::Kinds)) cm::map_ground_look(cm::MapGroundLook::Kinds);
        cm::map_ground_only(kind);
        i->tick();
        cm::map_focus_view();
    });
    ui.on_walls_toggled([i] {
        cm::map_walls(!i->ui().get_walls());
        i->tick();
        cm::map_focus_view();
    });
    ui.on_measure_toggled([i] {
        cm::map_measure(!i->ui().get_measuring());
        i->tick();
        cm::map_focus_view();
    });
    ui.on_measure_again([i] {
        cm::map_measure_clear();
        i->tick();
        cm::map_focus_view();
    });
    ui.on_measure_copy([] {
        cm::map_measure_copy();
        cm::map_focus_view();
    });
    ui.on_place_edited([i](slint::SharedString) { i->search(); });
    ui.on_place_enter([i] { i->enter(); });   // the caret stays: another name can be typed at once
    ui.on_place_go([i](int row) {
        i->go(row);
        cm::map_focus_view();
    });
    ui.on_place_leave([] { cm::map_focus_view(); });
    ui.on_focus_wanted([i] { i->focus_search(); });
}

bool MapToolsPanel::is_open() const { return i_->ui().get_open(); }
void MapToolsPanel::show(bool on) { i_->show(on); }
void MapToolsPanel::show_tab(Tab tab) {
    i_->ui().set_tab(tab);
    i_->show(true);
}
void MapToolsPanel::find_place() {
    show_tab(GoTo);
    if (const HWND h = i_->hwnd ? i_->hwnd() : nullptr) SetFocus(h);   // the next letters are not the view's keys
    i_->focus_soon = true;
}
bool MapToolsPanel::measuring() const { return i_->ui().get_measuring(); }
void MapToolsPanel::tick() {
    if (std::exchange(i_->focus_soon, false)) i_->focus_search();
    i_->tick();
}
void MapToolsPanel::forget() { i_->forget(); }
std::string MapToolsPanel::go(const std::string& text) {
    i_->ui().set_place_text(ss(text));
    i_->load_places();
    i_->search();
    if (i_->places->found.empty() && !cm::map_point_of(text)) return "nothing found";
    i_->enter();
    return i_->said;
}
const mui::MapToolsUi& MapToolsPanel::ui() const { return i_->ui(); }

} // namespace castlemist::shell
