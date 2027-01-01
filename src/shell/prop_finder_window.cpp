/// @file
/// @brief The window of World > Find a prop (tool_windows.h): ui/prop_finder.slint over the model of
///        castlemist/ui/shell_prop_finder.h.

#include "tool_windows.h"

#include "drawn_side.h"
#include "shell_app.h"
#include "shell_similar.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"
#include "star_join.h"
#include "wiki_hook.h"

#include "prop_finder.h"  // generated from ui/prop_finder.slint, in namespace cmprops

#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_favorites.h"
#include "castlemist/ui/shell_map_window.h"
#include "castlemist/ui/shell_prop_finder.h"

#include <commdlg.h>

#include <chrono>
#include <cstring>
#include <memory>
#include <optional>

namespace castlemist::shell {
namespace {

namespace pui = cmprops;
using std::chrono::milliseconds;
using Tool = cm::PropFinderTool;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(std::string_view(s)); }

// The rows of a list, made when Slint asks for them: it asks only for those on show.
class Rows : public slint::Model<pui::PfRow> {
public:
    std::function<size_t()> count;
    std::function<pui::PfRow(size_t)> make;
    size_t row_count() const override { return count ? count() : 0; }
    std::optional<pui::PfRow> row_data(size_t i) const override {
        if (!make || i >= row_count()) return std::nullopt;
        return make(i);
    }
    void reset() { this->notify_reset(); }
    void changed(size_t i) {
        if (i < row_count()) this->notify_row_changed(i);
    }
};

std::optional<RECT> g_place;   // where the tour wants it: left, top, width, height

struct PropFinderWin {
    App& app;
    slint::ComponentHandle<pui::PropFinderWindow> ui = pui::PropFinderWindow::create();
    WikiHook<pui::Wiki> wiki;
    StarJoin<pui::Star> star;
    std::shared_ptr<Rows> models = std::make_shared<Rows>(), maps = std::make_shared<Rows>(), places = std::make_shared<Rows>();
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    slint::Timer open_timer, theme_timer, filter_timer;
    uint32_t shown_model = 0;   ///< scrolled to
    cm::Palette palette{};
    HWND top = nullptr;
    std::unique_ptr<Tool> tool;   // last: it calls into the rest

    explicit PropFinderWin(App& a) : app(a) {}
    ~PropFinderWin() { *alive = false; }

    // Runs @p fn on the tool on the next turn of the event loop, never inside a Slint callback.
    void act(std::function<void(Tool&)> fn) {
        slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
            if (weak.lock() && tool) fn(*tool);
        });
    }

    void colours() {
        palette = cm::palette();
        apply_theme(ui->global<pui::Theme>(), palette, icon_font_family());
        if (top) cm::apply_titlebar(top);
    }

    void changed(unsigned c) {
        if (!tool) return;
        if (c & Tool::Models) {
            models->reset();
            ui->set_models_line(ss(tool->models_line()));
        }
        if (c & (Tool::Models | Tool::Maps)) {
            const int row = tool->picked_model_row();
            ui->set_model_at(row);
            if (row >= 0 && shown_model != tool->picked_model()) ui->invoke_reveal_model(row);
            shown_model = row >= 0 ? tool->picked_model() : 0;
            ui->set_picked(tool->picked_model() != 0);
            star.refresh();
        }
        if (c & Tool::Maps) {
            maps->reset();
            const size_t n = tool->map_count();
            ui->set_maps_head(ss(n == 0 ? "Maps" : n == 1 ? "1 map" : cm::format_count(n) + " maps"));
            ui->set_map_at(tool->picked_map_row());
            if (tool->picked_map_row() >= 0) ui->invoke_reveal_map(tool->picked_map_row());
            ui->set_maps_text(ss(tool->maps_text()));
            wiki.pick(tool->picked_map_page());
        }
        if (c & Tool::Places) {
            places->reset();
            const size_t n = tool->place_count();
            ui->set_places_head(ss(n == 0 ? "Places" : n == 1 ? "1 place" : cm::format_count(n) + " places"));
            ui->set_place_at(tool->picked_place());
            if (tool->picked_place() >= 0) ui->invoke_reveal_place(tool->picked_place());
            ui->set_places_text(ss(tool->places_text()));
            ui->set_can_go(tool->can_go());
        }
        name_picked();
        ui->set_ready(tool->state() == Tool::State::Ready);
        ui->set_message(ss(tool->message()));
        ui->set_busy(tool->busy());
        ui->set_progress(tool->save_progress());
        ui->set_saving(tool->save_left() != 0);
        ui->set_status(ss(tool->status()));
    }

    void name_picked() {
        ui->set_picked_name(ss(tool->picked_name()));
        ui->set_picked_line(ss(tool->picked_line()));
    }

    void save() {
        if (!tool || tool->map_count() == 0) return;
        const std::vector<uint32_t> files = cm::file_ids_of_base(tool->picked_model());
        const std::wstring name = to_wide(cm::prop_table_name(files.empty() ? 0 : files.front()));
        wchar_t path[MAX_PATH] = L"";
        name.copy(path, MAX_PATH - 1);
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof ofn;
        ofn.hwndOwner = top;
        ofn.lpstrFilter = L"Table for a spreadsheet (*.csv)\0*.csv\0";
        ofn.lpstrFile = path;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrDefExt = L"csv";
        ofn.lpstrTitle = L"Save all places";
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
        const std::weak_ptr<bool> here = alive;
        const uint32_t model = tool->picked_model();
        if (!GetSaveFileNameW(&ofn) || !here.lock() || !tool || tool->picked_model() != model) return;   // the window may have closed meanwhile
        tool->save_table(path);
    }

    void copy(const std::string& text) {
        if (copy_text(top, to_wide(text))) ui->set_status(ss("Copied: " + text));
    }

    /// The menu of a row; what was picked, from 0, or -1. A menu runs its own message loop: the window may be gone.
    int menu(const std::vector<const char*>& items, float x, float y) {
        const std::weak_ptr<bool> here = alive;
        const int pick = pick_from_menu(top, items, -1, tool_to_screen(top, ui->window().scale_factor(), x, y));
        return here.lock() && tool ? pick : -1;
    }

    void model_menu(float x, float y) {
        const uint32_t base = tool->picked_model();
        const bool on = cm::favorites().starred_file(base);
        const int pick = menu({"Open the model", "Similar models", on ? "Take out of Favorites" : "Add to Favorites", "Copy the file number"}, x, y);
        if (pick < 0 || tool->picked_model() != base) return;
        if (pick == 0) tool->open_picked();
        else if (pick == 1) app.similar->show(base);
        else if (pick == 2) pick_star();
        else if (const auto files = cm::file_ids_of_base(base); !files.empty()) copy(std::to_string(files.front()));
    }
    void pick_star() { ui->global<pui::Star>().invoke_clicked(); }

    void map_menu(float x, float y) {
        const int row = tool->picked_map_row();
        if (row < 0) return;
        const Tool::MapRow m = tool->map_row(static_cast<size_t>(row));
        const int pick = menu({"Fly there", "Show on the world map", "Copy the map's name"}, x, y);
        if (pick < 0 || tool->picked_map_row() != row) return;
        if (pick == 0) tool->fly();
        else if (pick == 1) tool->show_on_world_map();
        else copy(m.title.name);
    }

    void place_menu(float x, float y) {
        const int row = tool->picked_place();
        if (row < 0) return;
        const int pick = menu({"Fly there", "Show on the world map", "Copy the position"}, x, y);
        if (pick < 0 || tool->picked_place() != row) return;
        if (pick == 0) tool->fly();
        else if (pick == 1) tool->show_on_world_map();
        else copy(tool->place_row(static_cast<size_t>(row)).position);
    }

    void wire() {
        wiki.join(ui->global<pui::Wiki>());
        star.join(ui->global<pui::Star>(), [this] { return tool && tool->picked_model() ? cm::favorites().file_thing(tool->picked_model()) : std::nullopt; },
                  [this](const std::string& words) { ui->set_status(ss(words)); });
        models->count = [this] { return tool ? tool->model_count() : size_t(0); };
        models->make = [this](size_t i) {
            const Tool::ModelRow m = tool->model_row(i);
            pui::PfRow r{};
            r.name = ss((m.guess ? "~ " : "") + m.name);
            r.line = ss(m.line);
            r.guess = m.guess;
            if (m.picture) {
                const size_t side = m.picture->size > 0 ? static_cast<size_t>(m.picture->size) : 0;
                const bool ok = side && m.picture->rgba.size() == side * side * 4;
                const float points = ui->global<pui::Drawn>().get_row();
                r.picture_state = ok ? 1 : 2;
                if (ok) r.picture = fitted_image(ui, points, points, m.picture->size, m.picture->size, m.picture->rgba);
            }
            return r;
        };
        maps->count = [this] { return tool ? tool->map_count() : size_t(0); };
        maps->make = [this](size_t i) {
            const Tool::MapRow m = tool->map_row(i);
            pui::PfRow r{};
            r.name = ss(m.title.name);
            r.line = ss(m.open && !m.title.also.empty() ? "Open now. " + m.title.also : m.open ? "Open now in the Map Window" : m.title.also);
            r.right = ss(m.count);
            r.guess = m.title.codename;
            return r;
        };
        places->count = [this] { return tool ? tool->place_count() : size_t(0); };
        places->make = [this](size_t i) {
            const Tool::PlaceRow p = tool->place_row(i);
            pui::PfRow r{};
            r.name = ss(p.position);
            r.line = ss(p.line);
            r.right = ss(p.number);
            return r;
        };
        ui->set_models(models);
        ui->set_maps(maps);
        ui->set_places(places);
        // Not on every key: a search looks at every name.
        ui->on_filter_edited([this](slint::SharedString text) {
            filter_timer.start(slint::TimerMode::SingleShot, milliseconds(200), [this, text] {
                if (!tool) return;
                tool->set_filter(str(text));
                ui->invoke_models_to_top();
            });
        });
        ui->on_model_picked([this](int row) {
            act([this, row](Tool& t) {
                shown_model = 0;
                t.pick_model(row);
            });
        });
        ui->on_model_opened([this](int row) {
            act([row](Tool& t) {
                t.pick_model(row);
                t.open_picked();
            });
        });
        ui->on_model_menu([this](int row, float x, float y) {
            act([this, row, x, y](Tool& t) {
                t.pick_model(row);
                model_menu(x, y);
            });
        });
        ui->on_map_picked([this](int row) { act([row](Tool& t) { t.pick_map(row); }); });
        ui->on_map_menu([this](int row, float x, float y) {
            act([this, row, x, y](Tool& t) {
                t.pick_map(row);
                map_menu(x, y);
            });
        });
        ui->on_place_picked([this](int row) { act([row](Tool& t) { t.pick_place(row); }); });
        ui->on_place_menu([this](int row, float x, float y) {
            act([this, row, x, y](Tool& t) {
                t.pick_place(row);
                place_menu(x, y);
            });
        });
        ui->on_open_model([this] { act([](Tool& t) { t.open_picked(); }); });
        ui->on_fly([this] { act([](Tool& t) { t.fly(); }); });
        ui->on_world_map([this] { act([](Tool& t) { t.show_on_world_map(); }); });
        ui->on_step([this](int by) { act([by](Tool& t) { t.step(by); }); });
        ui->on_save([this] { act([this](Tool&) { save(); }); });
        ui->on_stop_saving([this] { act([](Tool& t) { t.stop_saving(); }); });
        ui->global<pui::Theme>().on_rescaled([this] { act([this](Tool&) { models->reset(); }); });
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_prop_finder_window(); }); });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_prop_finder_window(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
    }

    void open(uint32_t base, uint32_t map_file) {
        wire();
        Tool::Host host = Tool::app_host();
        host.world_map = [](cm::WorldMapTool::Spots spots) { show_on_world_map(std::move(spots)); };
        host.world_spot = [](uint32_t map_file, size_t spot) {
            cm::WorldMapTool* w = world_map_tool();
            if (!w || w->spots().map_file != map_file || spot >= w->spots().at.size()) return false;
            w->pick_spot(spot);
            return true;
        };
        tool = std::make_unique<Tool>(std::move(host));
        tool->on_change = [this](unsigned c) { changed(c); };
        tool->on_model_row = [this](size_t row) {
            models->changed(row);
            if (static_cast<int>(row) == tool->picked_model_row()) name_picked();
        };
        colours();
        changed(~0u);
        ui->show();
        if (base) tool->show(base, map_file);
        else ui->invoke_focus_search();
        tool->start();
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
            if (g_place) place_prop_finder_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        });
        // View > Theme changes the palette under the open window.
        theme_timer.start(slint::TimerMode::Repeated, milliseconds(500), [this] {
            if (!same_palette(cm::palette(), palette)) colours();
        });
    }

    void close() {
        *alive = false;
        for (slint::Timer* t : {&open_timer, &theme_timer, &filter_timer}) t->stop();
        star.leave();
        wiki.leave();
        tool.reset();
        ui->hide();
    }
};

App* g_app_shell = nullptr;
std::unique_ptr<PropFinderWin> g_finder;

} // namespace

void install_prop_finder_window(App& app) { g_app_shell = &app; }

void open_prop_finder_window(uint32_t base, uint32_t map_file) {
    if (!g_app_shell || g_app_shell->quitting) return;
    if (!g_finder) {
        g_finder = std::make_unique<PropFinderWin>(*g_app_shell);
        if (g_place) place_prop_finder_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        return g_finder->open(base, map_file);
    }
    if (g_finder->top) raise_tool_window(g_finder->top);
    if (!base) return;
    g_finder->ui->set_filter({});
    g_finder->tool->show(base, map_file);
}

void close_prop_finder_window() {
    if (!g_finder) return;
    const std::unique_ptr<PropFinderWin> gone = std::move(g_finder);
    gone->close();
}

bool prop_finder_step(int by) { return g_finder && g_finder->tool && g_finder->tool->step_flown(by); }

HWND prop_finder_top() { return g_finder ? g_finder->top : nullptr; }
cm::PropFinderTool* prop_finder_tool() { return g_finder ? g_finder->tool.get() : nullptr; }

void place_prop_finder_window(int x, int y, int w, int h) {
    g_place = RECT{x, y, w, h};
    if (!g_finder) return;
    g_finder->ui->window().set_position(slint::PhysicalPosition({x, y}));
    g_finder->ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
}

} // namespace castlemist::shell
