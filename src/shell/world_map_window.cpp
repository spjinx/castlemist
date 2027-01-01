/// @file
/// @brief The window of Tools > World map (tool_windows.h): ui/world_map.slint over the model of
///        castlemist/ui/shell_world_map.h.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_swap.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "world_map.h"  // generated from ui/world_map.slint, in namespace cmworld

#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_world_map.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <map>
#include <memory>
#include <optional>

namespace castlemist::shell {
namespace {

namespace gui = cmworld;
namespace fmt = castlemist::format;
using std::chrono::milliseconds;
using Tool = cm::WorldMapTool;
using Pixels = slint::SharedPixelBuffer<slint::Rgba8Pixel>;

slint::SharedString ss(std::string_view s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(std::string_view(s)); }

/// Rows that keep their place for as long as what they show is there: a row that moves would be
/// sent to the graphics card again.
template <class Key, class Row>
struct Slots {
    std::shared_ptr<slint::VectorModel<Row>> rows = std::make_shared<slint::VectorModel<Row>>();
    std::map<Key, size_t> at;
    std::vector<size_t> unused;

    /// Lets go of every row whose key @p keep does not know.
    template <class Keep>
    void sweep(const Keep& keep) {
        for (auto it = at.begin(); it != at.end();) {
            if (keep(it->first)) {
                ++it;
                continue;
            }
            rows->set_row_data(it->second, Row{});
            unused.push_back(it->second);
            it = at.erase(it);
        }
    }
    void put(const Key& key, const Row& row) {
        if (const auto it = at.find(key); it != at.end()) return rows->set_row_data(it->second, row);
        if (unused.empty()) {
            at.emplace(key, rows->row_count());
            return rows->push_back(row);
        }
        at.emplace(key, unused.back());
        rows->set_row_data(unused.back(), row);
        unused.pop_back();
    }
    bool has(const Key& key) const { return at.count(key) != 0; }
};

std::optional<RECT> g_place;   // where the tour wants it: left, top, width, height

constexpr fmt::MarkerKind kSwitches[] = {fmt::MarkerKind::Waypoint, fmt::MarkerKind::Vista,         fmt::MarkerKind::Landmark, fmt::MarkerKind::Special,
                                         fmt::MarkerKind::Heart,    fmt::MarkerKind::HeroPoint,     fmt::MarkerKind::MasteryPoint, fmt::MarkerKind::Adventure};

struct WorldMapWin {
    App& app;
    slint::ComponentHandle<gui::WorldMapWindow> ui = gui::WorldMapWindow::create();
    static constexpr int kLevels = castlemist::world::kWorldTopLevel + 1;
    std::array<Slots<Tool::TileKey, gui::WmTile>, kLevels> tiles;
    Slots<uint64_t, gui::WmText> texts;
    std::map<uint64_t, cm::WorldText> texts_shown;
    std::map<uint32_t, slint::Image> pictures;
    std::array<size_t, fmt::kMarkerKinds> counts{};
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    slint::Timer open_timer, theme_timer, search_timer, copied_timer, pump;
    bool fast = false;       // the pump runs at the screen's pace
    int idle = 0;
    float drag_x = 0, drag_y = 0, wheel = 0;
    bool drag_queued = false;
    WorldMapFrames frames;
    std::chrono::steady_clock::time_point frame_from{};
    cm::Palette palette{};
    HWND top = nullptr;
    std::unique_ptr<Tool> tool;   // last: it calls into the rest

    explicit WorldMapWin(App& a) : app(a) {}
    ~WorldMapWin() { *alive = false; }

    // Runs @p fn on the tool on the next turn of the event loop, never inside a Slint callback.
    void act(std::function<void(Tool&)> fn) {
        slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
            if (weak.lock() && tool) fn(*tool);
        });
    }

    void colours() {
        palette = cm::palette();
        apply_theme(ui->global<gui::Theme>(), palette, icon_font_family());
        if (top) cm::apply_titlebar(top);
    }

    /// Takes in the workers' tiles: often while some are on their way, else ten times a second.
    void run_pump(bool at_once) {
        idle = 0;
        if (fast == at_once && pump.running()) return;
        fast = at_once;
        pump.start(slint::TimerMode::Repeated, milliseconds(at_once ? 8 : 100), [this] {
            if (!tool) return;
            if (tool->tick()) {
                idle = 0;
                if (!fast) run_pump(true);
            } else if (fast && ++idle > 20) {
                run_pump(false);
            }
        });
    }

    void show_view() {
        const cm::WorldView& v = tool->view();
        const std::array<double, 2> pin = tool->gliding() ? tool->anchor() : std::array<double, 2>{0, 0};
        ui->set_glide(tool->gliding());
        ui->set_pin_x(static_cast<float>(pin[0]));
        ui->set_pin_y(static_cast<float>(pin[1]));
        ui->set_at_x(static_cast<float>(v.x + pin[0] * v.scale));
        ui->set_at_y(static_cast<float>(v.y + pin[1] * v.scale));
        ui->set_ppu(static_cast<float>(1 / v.scale));
    }

    void show_tiles() {
        const std::vector<Tool::Tile> now = tool->tiles();
        std::map<Tool::TileKey, const Tool::Tile*> want;
        for (const Tool::Tile& t : now) want.emplace(t.key, &t);
        for (auto& level : tiles) level.sweep([&](const Tool::TileKey& k) { return want.count(k) != 0; });
        for (const Tool::Tile& t : now) {
            auto& level = tiles[static_cast<size_t>(kLevels - 1 - t.key.tile.level)];
            if (level.has(t.key)) continue;
            const fmt::WorldRect r = castlemist::world::world_tile_rect(t.key.tile);
            gui::WmTile row{};
            row.used = true;
            row.x = static_cast<float>(r.x0);
            row.y = static_cast<float>(r.y0);
            row.side = static_cast<float>(r.width());
            row.picture = slint::Image(*std::static_pointer_cast<Pixels>(t.made));
            level.put(t.key, row);
        }
    }

    slint::Image picture(uint32_t file) {
        const auto [it, fresh] = pictures.try_emplace(file);
        if (const Tool::Picture* p = fresh ? tool->icon(file) : nullptr) {
            Pixels buf(static_cast<uint32_t>(p->w), static_cast<uint32_t>(p->h));
            std::memcpy(buf.begin(), p->px.data(), static_cast<size_t>(p->w) * static_cast<size_t>(p->h) * 4);
            it->second = slint::Image(buf);
        }
        return it->second;
    }

    void show_signs() {
        std::map<uint64_t, cm::WorldText> now;
        for (const cm::WorldText& t : tool->texts()) now.emplace(t.id, t);
        texts.sweep([&](uint64_t id) { return now.count(id) != 0; });
        for (const auto& [id, t] : now) {
            if (const auto was = texts_shown.find(id); was != texts_shown.end() && was->second == t) continue;
            gui::WmText row{};
            row.used = true;
            row.kind = static_cast<int>(t.kind);
            row.text = ss(t.text);
            row.sub = ss(t.sub);
            row.x = static_cast<float>(t.x);
            row.y = static_cast<float>(t.y);
            row.size = t.size;
            row.strength = t.strength;
            texts.put(id, row);
        }
        texts_shown = std::move(now);

        // One picture for all signs: hundreds of them, each with its own, would cost most of a frame.
        const cm::WorldSignSheet sheet = tool->sign_sheet();
        ui->set_signs_any(sheet.w > 0);
        if (sheet.w <= 0) return ui->set_signs(slint::Image());
        Pixels buf(static_cast<uint32_t>(sheet.w), static_cast<uint32_t>(sheet.h));
        std::memcpy(buf.begin(), sheet.px.data(), sheet.px.size());
        ui->set_signs(slint::Image(buf));
        ui->set_signs_x(static_cast<float>(sheet.at.x0));
        ui->set_signs_y(static_cast<float>(sheet.at.y0));
        ui->set_signs_w(static_cast<float>(sheet.at.width()));
        ui->set_signs_h(static_cast<float>(sheet.at.height()));
    }

    void show_floors() {
        const auto worlds = std::make_shared<slint::VectorModel<slint::SharedString>>();
        for (const fmt::WorldChoice& w : tool->worlds()) worlds->push_back(ss(w.name));
        ui->set_worlds(worlds);
        ui->set_world(tool->world());
        ui->set_floor(tool->floor());
        const auto main = std::make_shared<slint::VectorModel<gui::WmFloor>>(), more = std::make_shared<slint::VectorModel<gui::WmFloor>>();
        if (tool->world() < static_cast<int>(tool->worlds().size())) {
            const auto& floors = tool->worlds()[static_cast<size_t>(tool->world())].floors;
            for (size_t i = floors.size(); i-- > 0;)   // the highest first, as they lie
                if (floors[i].main) main->push_back(floor_row(floors[i]));
            for (const auto& f : floors) {
                if (!f.main) more->push_back(floor_row(f));
                if (static_cast<int>(f.index) == tool->floor()) ui->set_floor_name(ss(f.main ? "Floor: " + f.name + ", " + f.more : f.name));
            }
        }
        ui->set_main_floors(main);
        ui->set_more_floors(more);
        show_switches();
    }
    static gui::WmFloor floor_row(const fmt::WorldChoice::Floor& f) {
        gui::WmFloor row{};
        row.name = ss(f.name);
        row.more = ss(f.more);
        row.index = static_cast<int>(f.index);
        return row;
    }

    void show_switches() {
        counts = {};
        if (tool->map() && tool->floor() >= 0) {
            std::vector<bool> seen(tool->map()->markers.all.size());
            for (const fmt::WorldPlace& p : tool->map()->floors[static_cast<size_t>(tool->floor())].places) {
                if (!p.shown) continue;
                for (const auto* list : {&p.markers, &p.elsewhere})
                    for (const uint32_t i : *list)
                        if (!seen[i]) seen[i] = true, ++counts[static_cast<size_t>(tool->map()->markers.all[i].kind)];
            }
        }
        const cm::WorldShow& s = tool->show();
        const auto kinds = std::make_shared<slint::VectorModel<gui::MarkerKindItem>>();
        for (const fmt::MarkerKind k : kSwitches) {
            gui::MarkerKindItem item{};
            item.kind = static_cast<int>(k);
            item.name = ss(fmt::marker_kind_name(k, true));
            item.count = ss(cm::format_count(counts[static_cast<size_t>(k)]));
            item.on = s.kinds[static_cast<size_t>(k)];
            item.has_picture = tool->icon(fmt::marker_kind_icon(k)) != nullptr;
            if (item.has_picture) item.picture = picture(fmt::marker_kind_icon(k));
            kinds->push_back(item);
        }
        ui->set_kinds(kinds);
        ui->set_names_on(s.names);
        ui->set_insides_on(s.layers.insides);
        ui->set_borders_on(s.layers.borders);
        ui->set_shapes_on(s.layers.shapes);
    }

    void show_card() {
        const Tool::Picked& p = tool->picked();
        ui->set_card(p.any);
        ui->set_card_title(ss(p.title));
        ui->set_card_line(ss(p.line));
        ui->set_card_more(ss(p.more));
        ui->set_card_link(!p.link.empty());
        ui->set_card_open(p.can_open);
        ui->set_card_vista(p.vista != 0);
        ui->set_card_spot(!p.whole);
        ui->set_card_x(static_cast<float>(p.x));
        ui->set_card_y(static_cast<float>(p.y));
        ui->set_copied(false);
    }

    void show_found() {
        const auto found = std::make_shared<slint::VectorModel<gui::WmFound>>();
        for (const cm::WorldFound& f : tool->found()) {
            gui::WmFound row{};
            row.name = ss(f.name);
            row.line = ss(f.line);
            found->push_back(row);
        }
        ui->set_found(found);
    }

    void changed(unsigned c) {
        if (!tool) return;
        if (c & Tool::Archive) pictures.clear();
        if (c & Tool::View) show_view();
        if (c & Tool::Tiles) show_tiles();
        if (c & Tool::Signs) show_signs();
        if (c & Tool::Floors) show_floors();
        if (c & Tool::Card) show_card();
        if (c & Tool::Found) show_found();
        if (c & Tool::Here) {
            const Tool::HereMark& h = tool->here();
            ui->set_here(h.any);
            ui->set_here_elsewhere(h.elsewhere);
            ui->set_here_x(static_cast<float>(h.x));
            ui->set_here_y(static_cast<float>(h.y));
            ui->set_here_angle(static_cast<float>(h.degrees));
        }
        if (c & (Tool::Signs | Tool::Floors)) ui->set_spots(ss(tool->spots_line()));
        ui->set_pointed(ss(tool->pointed()));
        ui->set_status(ss(tool->status()));
        ui->set_busy(tool->reading());
        if (c & (Tool::View | Tool::Status)) run_pump(tool->reading() || !tool->sharp() || fast);
    }

    void size_changed() {
        tool->resize(ui->get_map_w(), ui->get_map_h(), ui->window().scale_factor());
    }

    /// The mouse can send a thousand moves a second: one step for each turn of the loop is enough.
    void drag(float dx, float dy) {
        drag_x += dx;
        drag_y += dy;
        if (std::exchange(drag_queued, true)) return;
        act([this](Tool& t) {
            drag_queued = false;
            t.drag(std::exchange(drag_x, 0.0f), std::exchange(drag_y, 0.0f));
        });
    }

    void flip(int layer) {
        cm::WorldShow s = tool->show();
        bool& on = layer == 0 ? s.names : layer == 1 ? s.layers.insides : layer == 2 ? s.layers.borders : s.layers.shapes;
        on = !on;
        tool->set_show(s);
    }

    void step_floor(int by) {
        if (tool->worlds().empty()) return;
        const auto& floors = tool->worlds()[static_cast<size_t>(tool->world())].floors;
        for (size_t i = 0; i < floors.size(); ++i)
            if (floors[i].main && static_cast<int>(floors[i].index) == tool->floor()) {
                const size_t to = i + static_cast<size_t>(by);   // below 0 wraps to past the end
                if (to < floors.size() && floors[to].main) tool->pick_floor(static_cast<int>(floors[to].index));
                return;
            }
    }

    void wire() {
        const auto levels = std::make_shared<slint::VectorModel<std::shared_ptr<slint::Model<gui::WmTile>>>>();
        for (auto& level : tiles) levels->push_back(level.rows);
        ui->set_levels(levels);
        ui->set_texts(texts.rows);
        ui->on_resized([this] { act([this](Tool&) { size_changed(); }); });
        ui->on_dragged([this](float dx, float dy) { drag(dx, dy); });
        ui->on_wheeled([this](float delta, float x, float y) {
            wheel += delta;
            act([this, x, y](Tool& t) {
                if (const float d = std::exchange(wheel, 0.0f); d != 0) t.zoom(d / 60.0, x, y);   // 60 is one notch
            });
        });
        ui->on_zoom_step([this](int by) { act([by](Tool& t) { t.zoom(by, t.view().w / 2, t.view().h / 2); }); });
        ui->on_pointed_at([this](float x, float y, bool in) { act([x, y, in](Tool& t) { t.point(x, y, in); }); });
        ui->on_picked_at([this](float x, float y) { act([x, y](Tool& t) { t.click(x, y); }); });
        ui->on_opened_at([this](float x, float y) { act([x, y](Tool& t) { t.click(x, y), t.open_3d(); }); });
        ui->on_show_all([this] { act([](Tool& t) { t.show_all(); }); });
        ui->on_world_picked([this](int w) { act([w](Tool& t) { t.pick_world(w); }); });
        ui->on_floor_picked([this](int f) { act([f](Tool& t) { t.pick_floor(f); }); });
        ui->on_floor_step([this](int by) { act([this, by](Tool&) { step_floor(by); }); });
        ui->on_kind_clicked([this](int k) {
            act([k](Tool& t) {
                cm::WorldShow s = t.show();
                s.kinds[static_cast<size_t>(k)] = !s.kinds[static_cast<size_t>(k)];
                t.set_show(s);
            });
        });
        ui->on_layer_clicked([this](int l) { act([this, l](Tool&) { flip(l); }); });
        ui->on_search_edited([this](slint::SharedString) {
            search_timer.start(slint::TimerMode::SingleShot, milliseconds(80), [this] {
                if (!tool) return;
                const std::string typed = str(ui->get_search_text());
                tool->search(typed);
                ui->set_found_open(typed.find_first_not_of(' ') != std::string::npos);
            });
        });
        ui->on_found_picked([this](int i) {
            act([this, i](Tool& t) {
                ui->set_found_open(false);
                t.go(static_cast<size_t>(i));
            });
        });
        ui->on_open_3d([this] { act([](Tool& t) { t.open_3d(); }); });
        ui->on_fly_vista([this] { act([](Tool& t) { t.fly_vista(); }); });
        ui->on_copy_link([this] {
            act([this](Tool& t) {
                const std::string& link = t.picked().link;
                if (link.empty() || !copy_text(top, std::wstring(link.begin(), link.end()))) return;   // a link is ASCII
                ui->set_copied(true);
                copied_timer.start(slint::TimerMode::SingleShot, milliseconds(1500), [this] { ui->set_copied(false); });
            });
        });
        ui->on_close_card([this] { act([](Tool& t) { t.unpick(); }); });
        ui->on_clear_spots([this] { act([](Tool& t) { t.clear_spots(); }); });
        ui->on_show_camera([this] { act([](Tool& t) { t.show_camera(); }); });
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_world_map_window(); }); });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_world_map_window(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
    }

    void open(bool at_camera) {
        wire();
        Tool::Host host = Tool::app_host();
        host.tile = [](std::vector<uint8_t>&& px) -> std::shared_ptr<void> {
            const auto buf = std::make_shared<Pixels>(static_cast<uint32_t>(castlemist::world::kWorldTileSide), static_cast<uint32_t>(castlemist::world::kWorldTileSide));
            std::memcpy(buf->begin(), px.data(), castlemist::world::kWorldTileBytes);
            return buf;
        };
        tool = std::make_unique<Tool>(std::move(host));
        tool->on_change = [this](unsigned c) { changed(c); };
        colours();
        changed(~0u & ~unsigned{Tool::View});
        (void)ui->window().set_rendering_notifier([this](slint::RenderingState state, slint::GraphicsAPI) {
            swap_without_waiting(state);
            const auto now = std::chrono::steady_clock::now();
            if (state == slint::RenderingState::BeforeRendering) frame_from = now;
            if (state == slint::RenderingState::AfterRendering) ++frames.count, frames.ms += std::chrono::duration<double, std::milli>(now - frame_from).count();
        });
        if (at_camera) tool->show_camera();
        tool->start();   // the lists are read while the window comes up
        ui->show();
        run_pump(true);
        // The native window exists once the event loop has made it.
        open_timer.start(slint::TimerMode::Repeated, milliseconds(10), [this] {
            const HWND h = reinterpret_cast<HWND>(ui->window().win32_hwnd());
            if (!h) return;
            open_timer.stop();
            top = h;
            make_window_opaque(top);
            castlemist::ui::pace_paints(top);
            if (app.top && app.top != top) SetWindowLongPtrW(top, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(app.top));
            dress_tool_window(top, app.top);
            if (g_place) place_world_map_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
            size_changed();
        });
        // View > Theme changes the palette under the open window.
        theme_timer.start(slint::TimerMode::Repeated, milliseconds(500), [this] {
            if (!same_palette(cm::palette(), palette)) colours();
        });
    }

    void close() {
        *alive = false;
        for (slint::Timer* t : {&open_timer, &theme_timer, &search_timer, &copied_timer, &pump}) t->stop();
        tool.reset();
        ui->hide();
    }
};

App* g_app_shell = nullptr;
std::unique_ptr<WorldMapWin> g_world_map;

} // namespace

void install_world_map_window(App& app) { g_app_shell = &app; }

void open_world_map_window(bool at_camera) {
    if (!g_app_shell || g_app_shell->quitting) return;
    if (!g_world_map) {
        g_world_map = std::make_unique<WorldMapWin>(*g_app_shell);
        if (g_place) place_world_map_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        g_world_map->open(at_camera);
        return;
    }
    if (g_world_map->top) raise_tool_window(g_world_map->top);
    if (at_camera) g_world_map->tool->show_camera();
}

void show_on_world_map(cm::WorldMapTool::Spots spots) {
    open_world_map_window();
    if (g_world_map) g_world_map->tool->show_spots(std::move(spots));
}

void close_world_map_window() {
    if (!g_world_map) return;
    const std::unique_ptr<WorldMapWin> gone = std::move(g_world_map);
    gone->close();
}

HWND world_map_top() { return g_world_map ? g_world_map->top : nullptr; }
cm::WorldMapTool* world_map_tool() { return g_world_map ? g_world_map->tool.get() : nullptr; }

void place_world_map_window(int x, int y, int w, int h) {
    g_place = RECT{x, y, w, h};
    if (!g_world_map) return;
    g_world_map->ui->window().set_position(slint::PhysicalPosition({x, y}));
    g_world_map->ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
}

void world_map_search_box(const std::string& text) {
    if (!g_world_map) return;
    g_world_map->ui->set_search_text(ss(text));
    g_world_map->tool->search(text);
    g_world_map->ui->set_found_open(!text.empty());
}

WorldMapFrames world_map_frames() { return g_world_map ? std::exchange(g_world_map->frames, {}) : WorldMapFrames{}; }

} // namespace castlemist::shell
