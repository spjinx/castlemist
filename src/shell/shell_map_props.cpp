/// @file
/// @brief The Map window's prop list (shell_map_props.h).
///
/// Pictures: the list view asks the row model only for the rows in view. A row whose
/// picture is not kept yet says so and is noted; the next tick sends the newest notes
/// to the picture maker (one worker thread) and puts what it finished on the rows. So
/// a fast scroll through thousands of props asks for what it stops at, and no more.

#include "shell_map_props.h"

#include "drawn_side.h"

#include "shell_tools.h"
#include "shown_text.h"
#include "tool_windows.h"

#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_map_props.h"
#include "castlemist/ui/shell_map_states.h"
#include "castlemist/ui/shell_map_window.h"

#include <algorithm>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::shell {
namespace {

namespace mui = castlemist_map_ui;
namespace cm = castlemist::ui::shell;

constexpr int kPicture = 96;          ///< a side, in pixels: sharp at 200 % too
constexpr size_t kPicturesKept = 400; ///< about 15 MB
constexpr size_t kWanted = 80;        ///< more than the rows a tall screen shows

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

/// 18332 -> "18,332".
std::string grouped(size_t n) {
    std::string s = std::to_string(n);
    for (size_t at = s.size(); at > 3; at -= 3) s.insert(at - 3, ",");
    return s;
}
std::string models_text(size_t n) { return grouped(n) + (n == 1 ? " model" : " models"); }

struct Picture {
    bool ok = false;   ///< false: the model has nothing to draw
    slint::Image image;    ///< of a row
    slint::Image chosen;   ///< the same as large as the choice is drawn
};

class PropRowModel final : public slint::Model<mui::PropRow> {
public:
    const cm::MapPropTree& tree;
    cm::MapPropCache<Picture>& pictures;
    std::vector<uint32_t>& missed;   ///< scene models asked for and not kept, newest last
    int chosen = -1;                 ///< item of the tree
    std::vector<size_t> there;       ///< by item: how many of its placements are on the map now

    PropRowModel(const cm::MapPropTree& t, cm::MapPropCache<Picture>& p, std::vector<uint32_t>& m)
        : tree(t), pictures(p), missed(m) {}

    size_t row_count() const override { return tree.rows().size(); }
    std::optional<mui::PropRow> row_data(size_t i) const override {
        if (i >= tree.rows().size()) return std::nullopt;
        const cm::MapPropRow& r = tree.rows()[i];
        mui::PropRow out{};
        out.folder = r.folder;
        out.depth = r.depth;
        out.name = ss(r.name);
        if (r.folder) {
            out.open = r.open;
            out.detail = ss(models_text(r.models) + ", " + grouped(r.placed) + " placed");
            return out;
        }
        const cm::MapPropModel& m = tree.models()[static_cast<size_t>(r.item)];
        const size_t now = static_cast<size_t>(r.item) < there.size() ? there[static_cast<size_t>(r.item)] : r.placed;
        out.away = now == 0 && r.placed > 0;
        out.detail = ss(grouped(r.placed) + " placed" + (out.away ? ", not there now" : now < r.placed ? ", " + grouped(now) + " there now" : "") +
                        ", file " + std::to_string(m.file_id));
        out.chosen = r.item == chosen;
        if (const Picture* p = pictures.find(m.model)) {
            out.picture_state = p->ok ? 1 : 2;
            if (p->ok) out.picture = p->image;
        } else {
            missed.push_back(m.model);
        }
        return out;
    }
    void changed() { notify_reset(); }
    void row_changed(int i) {
        if (i >= 0 && static_cast<size_t>(i) < tree.rows().size()) notify_row_changed(static_cast<size_t>(i));
    }
};

} // namespace

struct MapPropsList::Impl {
    slint::ComponentHandle<mui::MapWindow> win;
    std::function<HWND()> hwnd;
    std::function<void()> opening;
    cm::MapPropTree tree;
    cm::MapPropCache<Picture> pictures{kPicturesKept};
    std::vector<uint32_t> missed;    ///< since the last tick
    std::vector<uint32_t> wanted;    ///< scene models, newest first
    std::shared_ptr<PropRowModel> rows = std::make_shared<PropRowModel>(tree, pictures, missed);
    std::unique_ptr<cm::MapPropPictures> maker;
    uint64_t stamp = 0, window = 0;  ///< what the tree was made from
    uint64_t states_stamp = 0;       ///< what rows->there was counted for

    std::optional<uint32_t> model;       ///< the choice: a model of the scene
    std::vector<uint32_t> placements;    ///< its placements, in the order Next takes them
    size_t at = 0;
    int scroll_row = -1, scroll_ticks = 0;   ///< bring this row into view
    cm::MapPropStates states;                ///< of the chosen placement, as shown

    std::shared_ptr<int> alive = std::make_shared<int>(0);

    explicit Impl(slint::ComponentHandle<mui::MapWindow> w) : win(std::move(w)) {}

    bool open() const { return win->get_props_open(); }

    void texts() {
        const size_t all = tree.models().size();
        size_t placed = 0;
        for (const cm::MapPropModel& m : tree.models()) placed += m.props.size();
        std::string summary;
        if (all && tree.matches() == all) summary = models_text(all) + ", " + grouped(placed) + " placed";
        else if (all) summary = grouped(tree.matches()) + " of " + models_text(all);
        win->set_prop_summary(ss(summary));
        win->set_prop_empty(stamp == 0 ? "The list fills in once the map has loaded."
                            : all == 0 ? "This map has no props."
                                       : "No prop has that name or file ID.");
    }

    void rows_changed() {
        rows->changed();
        texts();
    }

    /// The box of the chosen prop.
    void show_choice() {
        const int item = model ? tree.item_of_model(*model) : -1;
        show_states();
        win->set_prop_has_choice(item >= 0);
        if (item < 0) return;
        const cm::MapPropModel& m = tree.models()[static_cast<size_t>(item)];
        const size_t cut = m.path.find_last_of("\\/");
        const std::string id = std::to_string(m.file_id);
        win->set_prop_name(ss(m.path.empty() ? "File " + id : cut == std::string::npos ? m.path : m.path.substr(cut + 1)));
        win->set_prop_detail(ss(at < placements.size() && !cm::map_prop_there(placements[at]) ? "Not there now (On the map). File " + id
                                : cm::map_prop_hidden(m.model) ? "Hidden on this map: nothing turns green"
                                : cm::map_prop_effect_only(m.model) ? "Effect only: nothing turns green"
                                : m.path.empty() ? "No name known"
                                : cut == std::string::npos ? "file " + id
                                                           : "file " + id + ", " + m.path.substr(0, cut)));
        win->set_prop_textures(ss(at < placements.size() ? cm::map_prop_textures_text(cm::map_prop_textures(placements[at]))
                                                         : std::string()));
        std::shared_ptr<const castlemist::armor::StandLook> figure;
        win->set_prop_holds(ss(at < placements.size() ? cm::map_prop_holds(placements[at], &figure) : std::string()));
        win->set_prop_figure(figure != nullptr);
        win->set_prop_position(ss(cm::map_prop_position(at, placements.size())));
        win->set_prop_can_step(placements.size() > 1);
        const Picture* p = pictures.find(m.model);
        win->set_prop_picture(p && p->ok ? p->chosen : slint::Image());
        if (!p) missed.push_back(m.model);
    }

    /// The line that switches a lamp or a door. A click in the view and a model that came in change it too.
    void show_states() {
        cm::MapPropStates now;
        if (model && at < placements.size()) now = cm::map_prop_states(placements[at]);
        if (now == states) return;
        states = std::move(now);
        win->set_prop_state(ss(states.words));
    }

    void states_menu(float x, float y) {
        const HWND h = hwnd ? hwnd() : nullptr;
        if (!h || states.labels.empty() || at >= placements.size()) return;
        const uint32_t prop = placements[at];
        const std::vector<std::string> labels = states.labels;   // the menu runs its own message loop
        std::vector<const char*> items{"As placed"};
        for (const std::string& s : labels) items.push_back(s.c_str());
        const int pick = pick_from_menu(h, items, states.state + 1, tool_to_screen(h, win->window().scale_factor(), x, y));
        if (pick >= 0 && cm::map_is_open()) cm::map_prop_switch(prop, pick - 1);
        show_states();
        cm::map_focus_view();
    }

    void mark(int item) {
        if (rows->chosen == item) return;
        const int was = rows->chosen;
        rows->chosen = item;
        rows->row_changed(tree.row_of(was));
        rows->row_changed(tree.row_of(item));
    }

    /// Chooses model @p item of the tree; @p from: the placement that was clicked, to start with.
    void choose(int item, std::optional<uint32_t> from) {
        if (item < 0 || static_cast<size_t>(item) >= tree.models().size()) return;
        const cm::MapPropModel& m = tree.models()[static_cast<size_t>(item)];
        if (model != m.model || from) {
            model = m.model;
            placements = cm::map_prop_placements(m, from);
            at = 0;
        }
        mark(item);
        go();
    }

    void go() {
        if (model && at < placements.size()) cm::map_prop_show(*model, placements[at]);
        show_choice();
    }

    void take_off() {
        if (!model) return;
        model.reset();
        placements.clear();
        at = 0;
        mark(-1);
        cm::map_prop_clear();
        show_choice();
    }

    void step(int by) {
        if (!open()) {
            // What Find a prop flew to has no row here.
            if (by == 0) cm::map_prop_clear();
            else prop_finder_step(by);
            return;
        }
        if (by == 0) return take_off();
        if (!model || placements.empty()) return;
        at = cm::map_prop_step(at, placements.size(), by);
        go();
    }

    void bring_into_view(int row) {
        scroll_row = row;
        scroll_ticks = 3;   // the list's height settles over the next frames
        scroll();
    }
    void scroll() {
        if (scroll_ticks <= 0 || scroll_row < 0) return;
        --scroll_ticks;
        const float h = win->get_prop_row_h(), view = win->get_prop_list_h();
        if (h <= 0 || view <= 0) return;
        const float top = static_cast<float>(scroll_row) * h, now = -win->get_prop_scroll_y();
        if (top >= now && top + h <= now + view) return;
        const float most = std::max(0.0f, static_cast<float>(tree.rows().size()) * h - view);
        win->set_prop_scroll_y(-std::clamp(top - (view - h) / 2, 0.0f, most));
    }

    void set_filter(const std::string& text) {
        tree.set_filter(text);
        scroll_ticks = 0;
        rows_changed();
        win->set_prop_scroll_y(0);
    }

    bool picked(uint32_t prop) {
        if (!open()) return false;
        load();   // the click may come before the first tick
        const std::optional<uint32_t> m = cm::map_prop_model_of(prop);
        const int item = m ? tree.item_of_model(*m) : -1;
        if (item < 0) return false;
        const size_t had = tree.rows().size();
        int row = tree.reveal(item);
        if (row < 0) {   // the filter hides it
            win->set_prop_filter("");
            tree.set_filter("");
            row = tree.reveal(item);
            rows_changed();
        } else if (tree.rows().size() != had) {
            rows_changed();
        }
        choose(item, prop);
        bring_into_view(row);
        return true;
    }

    int first_item() const {
        for (const cm::MapPropRow& r : tree.rows())
            if (!r.folder) return r.item;
        return -1;
    }

    /// The open map's props, when they are not in the tree yet.
    void load() {
        const uint64_t now = cm::map_props_stamp();
        if (now == stamp) return;
        const uint64_t w = cm::map_props_window();
        if (window && w != window) forget();   // another map, or none
        stamp = now;
        window = w;
        if (now) {
            tree.set(cm::map_props_of_window());
            if (!maker) maker = cm::map_props_pictures(kPicture);
            // Names that came late move the rows; the choice stays on its model.
            rows->chosen = model ? tree.item_of_model(*model) : -1;
        }
        states_stamp = 0;
        rows->there.clear();
        rows_changed();
        if (model) show_choice();
    }

    /// Which of the props are on the map now ("What is on the map").
    void count_there() {
        const uint64_t now = cm::map_states_stamp();
        if (now == states_stamp) return;
        states_stamp = now;
        rows->there.clear();
        if (now)
            for (const cm::MapPropModel& m : tree.models())
                rows->there.push_back(static_cast<size_t>(std::count_if(m.props.begin(), m.props.end(), cm::map_prop_there)));
        rows->changed();
        if (model) show_choice();
    }

    void forget() {
        maker.reset();
        pictures.clear();
        missed.clear();
        wanted.clear();
        model.reset();
        placements.clear();
        at = 0;
        rows->chosen = -1;
        scroll_ticks = 0;
        stamp = window = 0;
        tree.reset();
        win->set_prop_filter("");
        win->set_prop_scroll_y(0);
        win->set_prop_has_choice(false);
        win->set_prop_picture(slint::Image());
        states = {};
        win->set_prop_state("");
        rows_changed();
    }

    /// The pictures are made again as the rows ask for them.
    void rescaled() {
        pictures.clear();
        rows->changed();
        if (model) show_choice();
    }

    void make_pictures() {
        if (!maker) return missed.clear();
        for (const cm::MapPropPicture& p : maker->take()) {
            Picture kept;
            kept.ok = p.size > 0 && p.rgba.size() == static_cast<size_t>(p.size) * static_cast<size_t>(p.size) * 4;
            if (kept.ok) {
                const auto& drawn = win->global<mui::MapDrawn>();
                kept.image = fitted_image(win, drawn.get_prop(), drawn.get_prop(), p.size, p.size, p.rgba);
                kept.chosen = fitted_image(win, drawn.get_chosen_prop(), drawn.get_chosen_prop(), p.size, p.size, p.rgba);
            }
            pictures.put(p.model, kept);
            wanted.erase(std::remove(wanted.begin(), wanted.end(), p.model), wanted.end());
            const int item = tree.item_of_model(p.model);
            rows->row_changed(tree.row_of(item));
            if (item >= 0 && model == tree.models()[static_cast<size_t>(item)].model) show_choice();
        }
        if (missed.empty()) return;
        std::vector<uint32_t> next;
        auto add = [&](uint32_t id) {
            if (next.size() < kWanted && !pictures.has(id) && std::find(next.begin(), next.end(), id) == next.end())
                next.push_back(id);
        };
        for (auto it = missed.rbegin(); it != missed.rend() && next.size() < kWanted; ++it) add(*it);
        for (const uint32_t id : wanted) add(id);
        missed.clear();
        if (next == wanted) return;
        wanted = std::move(next);
        std::vector<cm::MapPropWant> list;
        for (const uint32_t id : wanted)
            if (const int item = tree.item_of_model(id); item >= 0)
                list.push_back(cm::map_prop_want(tree.models()[static_cast<size_t>(item)]));
        maker->want(list);
    }

    void tick() {
        const HWND h = hwnd ? hwnd() : nullptr;
        const bool elsewhere = !h || GetFocus() != h;
        if (win->get_prop_keys_elsewhere() != elsewhere) win->set_prop_keys_elsewhere(elsewhere);
        if (window && cm::map_props_window() != window) forget();   // hidden too: lets go of that map's archive
        if (!open()) return;
        load();
        count_there();
        make_pictures();
        scroll();
        show_states();
    }

    void show(bool on) {
        if (on == open()) return;
        if (!on) take_off();
        else if (opening) opening();
        win->set_props_open(on);
        if (on) tick();
    }
};

MapPropsList::MapPropsList(slint::ComponentHandle<mui::MapWindow> win) : i_(std::make_unique<Impl>(std::move(win))) {}
MapPropsList::~MapPropsList() = default;

void MapPropsList::wire(std::function<HWND()> hwnd, std::function<void()> opening) {
    Impl* i = i_.get();
    i->hwnd = std::move(hwnd);
    i->opening = std::move(opening);
    i->win->set_prop_rows(i->rows);
    i->texts();
    i->win->on_props_toggled([i] {
        i->show(!i->open());
        cm::map_focus_view();
    });
    i->win->on_prop_edited([i](slint::SharedString t) { i->set_filter(std::string(t.data(), t.size())); });
    i->win->on_prop_accepted([i] {
        // The caret stays in the box: another name can be typed at once.
        if (const int item = i->first_item(); item >= 0) i->choose(item, std::nullopt);
    });
    i->win->on_prop_focus_wanted([i] {
        if (const HWND h = i->hwnd ? i->hwnd() : nullptr) SetFocus(h);
        i->win->set_prop_keys_elsewhere(false);
        i->win->set_prop_focus_ask(i->win->get_prop_focus_ask() + 1);
    });
    i->win->on_prop_row([i](int row) {
        const auto& rows = i->tree.rows();
        if (row < 0 || static_cast<size_t>(row) >= rows.size()) return;
        if (rows[static_cast<size_t>(row)].folder) {
            i->tree.toggle(static_cast<size_t>(row));
            i->rows_changed();
        } else {
            i->choose(rows[static_cast<size_t>(row)].item, std::nullopt);
        }
        cm::map_focus_view();   // N, P, Esc and WASD belong to the view
    });
    i->win->on_prop_step([i](int by) {
        i->step(by);
        cm::map_focus_view();
    });
    i->win->on_prop_take_off([i] {
        i->take_off();
        cm::map_focus_view();
    });
    i->win->on_prop_switch([i] {
        if (i->at < i->placements.size()) cm::map_prop_switch_next(i->placements[i->at]);
        i->show_states();
        cm::map_focus_view();
    });
    // A menu runs its own message loop: open it from the event loop, not from the click.
    i->win->on_prop_states_open([i, alive = std::weak_ptr<int>(i->alive)](float x, float y) {
        slint::invoke_from_event_loop([i, alive, x, y] {
            if (alive.lock()) i->states_menu(x, y);
        });
    });
    i->win->on_prop_open_figure([i] {
        if (i->at < i->placements.size()) cm::map_prop_open_figure(i->placements[i->at]);
    });
    // Not inside the click: it opens a window.
    i->win->on_prop_find_elsewhere([i] {
        const int item = i->model ? i->tree.item_of_model(*i->model) : -1;
        const uint32_t base = item >= 0 ? cm::base_of_file_id(i->tree.models()[static_cast<size_t>(item)].file_id) : 0;
        if (base) slint::invoke_from_event_loop([base, map = cm::map_file_id()] { open_prop_finder_window(base, map); });
    });
    i->win->on_prop_open_model([i] {
        const int item = i->model ? i->tree.item_of_model(*i->model) : -1;
        if (item >= 0) cm::map_prop_open(i->tree.models()[static_cast<size_t>(item)].file_id);
    });
}

bool MapPropsList::is_open() const { return i_->open(); }
void MapPropsList::show(bool on) { i_->show(on); }
void MapPropsList::tick() { i_->tick(); }
void MapPropsList::forget() { i_->forget(); }
void MapPropsList::rescaled() { i_->rescaled(); }
bool MapPropsList::picked(uint32_t prop) { return i_->picked(prop); }
void MapPropsList::step(int by) { i_->step(by); }

bool MapPropsList::choose_first(const std::string& words) {
    i_->set_filter(words);
    const int named = i_->first_item();
    i_->set_filter("");
    if (named >= 0) i_->tree.reveal(named);
    // Down to the first model: opens the closed folders on the way.
    for (size_t r = 0; r < i_->tree.rows().size() && i_->first_item() < 0; ++r)
        if (i_->tree.rows()[r].folder && !i_->tree.rows()[r].open) i_->tree.toggle(r);
    i_->rows_changed();
    const int item = named >= 0 ? named : i_->first_item();
    if (item < 0) return false;
    i_->choose(item, std::nullopt);
    i_->bring_into_view(i_->tree.row_of(item));
    return true;
}
size_t MapPropsList::row_count() const { return i_->tree.rows().size(); }
size_t MapPropsList::picture_count() const { return i_->pictures.size(); }

} // namespace castlemist::shell
