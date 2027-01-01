/// @file
/// @brief CASTLEMIST_SHELL_FIND_PROP_TOUR=<dir>: the screenshot tour of World > Find a prop (tool_windows.h).
///
/// Opens the window over the open archive and index: all models, a search, the model with the most places,
/// the one on the most maps with its table, one that stands nowhere. Then it flies to a place in the Map
/// Window, goes on to the next one, shows the places on the World map, and the list in the model viewer; the
/// last pictures again in the light theme. find-prop-tour.txt has the counts and the times.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_map_props.h"
#include "shell_tools.h"
#include "shell_win32.h"

#include "castlemist/db/index_db.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_map_names.h"
#include "castlemist/ui/shell_map_window.h"
#include "castlemist/ui/shell_prop_finder.h"
#include "castlemist/ui/theme.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Tool = cm::PropFinderTool;

constexpr uint32_t kQueensdale = 192711;

long long since(Clock::time_point t) { return std::chrono::duration_cast<milliseconds>(Clock::now() - t).count(); }

class PropFinderTour {
public:
    PropFinderTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "find-prop-tour.txt");
        steps = {
            [this] { open(); },
            [this] { shoot("models.png"); },
            [this] {
                const auto from = Clock::now();
                tool()->set_filter("barrel");
                settled([this, from] {
                    log << "search: " << tool()->models_line() << " after " << since(from) << " ms\n";
                    tool()->pick_model(0);
                    settled([this] { shoot("search.png"); });
                });
            },
            [this] {   // the one with the most places is the first of all
                tool()->set_filter("");
                timed("the most places", "most-places.png", [] { tool()->pick_model(0); });
            },
            [this] {
                uint32_t base = 0, maps = 0;
                if (const auto all = castlemist::db::placed_models())
                    for (const auto& m : *all)
                        if (m.maps > maps) maps = m.maps, base = m.base_id;
                timed("the most maps", "most-maps.png", [base] { tool()->show(base); });
            },
            [this] {
                const auto from = Clock::now();
                tool()->save_table(dir / "places.csv");
                settled([this, from] {
                    log << "table: " << tool()->status() << " after " << since(from) << " ms\n";
                    shoot("table.png");
                });
            },
            [this] { nowhere(); },
            [this] { map_of_most_props(); },
            [this] { fly(); },
            [this] {
                const auto was = tool()->picked_place();
                log << "N in the Map Window: " << (prop_finder_step(1) ? "" : "NOT ") << "taken, place " << was + 1 << " to " << tool()->picked_place() + 1 << "\n";
                map_shot("fly-next.png");
            },
            [this] {
                const bool was = map_props_list()->is_open();
                map_props_list()->show(true);
                wait_until([from = Clock::now()] { return since(from) > 1500; }, [this, was] {
                    tool()->fly();
                    map_shot("map-list.png", [this, was] {
                        map_props_list()->show(was);
                        next();
                    });
                });
            },
            [this] { world("world.png"); },
            [this] { panel("panel.png", tool()->picked_model()); },
            [this] { panel("panel-nowhere.png", none); },
            [this] {   // the guessed names are known by now
                tool()->set_filter("barrel");
                settled([this] {
                    log << "the same search with guessed names: " << tool()->models_line() << "\n";
                    shoot("search-guesses.png");
                });
            },
            [this] {
                tool()->set_filter("");
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                wait_until([from = Clock::now()] { return since(from) > 900; }, [this] { shoot("light.png"); });
            },
            [this] { world("light-world.png"); },
            [this] { panel("light-panel.png", tool()->picked_model()); },
        };
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy && !cm::map_names().empty(); }, [this] { next(); }, 180000);
        cm::want_map_names();
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::function<void()>> steps;
    size_t at = 0;
    uint32_t none = 0;   ///< a model without a map that something uses
    slint::Timer timer;

    static Tool* tool() { return prop_finder_tool(); }

    void next() {
        log.flush();
        if (at < steps.size()) return steps[at++]();
        log << "done\n";
        log.close();
        cm::request_close();
    }
    void wait_until(std::function<bool()> cond, std::function<void()> then, int budget_ms = 60000, int every_ms = 10) {
        const auto start = Clock::now();
        timer.start(slint::TimerMode::Repeated, milliseconds(every_ms), [this, cond, then, start, budget_ms] {
            const bool late = since(start) > budget_ms;
            if (!cond() && !late) return;
            if (late) log << "  (waited " << budget_ms << " ms without the condition)\n";
            const auto go = then;   // stopping the timer lets go of this function
            timer.stop();
            go();
        });
    }
    void settled(std::function<void()> then) {
        wait_until([] { return !tool()->busy(); }, std::move(then), 300000);
    }

    void open() {
        place_prop_finder_window(40, 40, 1180, 760);
        const auto started = Clock::now();
        open_prop_finder_window();
        wait_until([] { return tool() && prop_finder_top() && !tool()->busy(); }, [this, started] {
            log << "window with its list after " << since(started) << " ms: " << tool()->models_line() << "\n";
            next();
        });
    }

    void timed(const char* what, const char* file, std::function<void()> pick) {
        const auto from = Clock::now();
        pick();
        wait_until([] { return tool()->map_count() > 0; }, [this, what, file, from] {
            const auto maps = since(from);
            wait_until([] { return tool()->place_count() > 0; }, [this, what, file, from, maps] {
                log << what << ": " << tool()->picked_name() << ", " << tool()->picked_line() << "; the maps after " << maps << " ms, " << tool()->place_count()
                    << " places of the first after " << since(from) << " ms\n";
                shoot(file);
            });
        });
    }

    void nowhere() {
        for (uint32_t r = 0; r < app.cat->base_id.size() && !none; ++r) {
            if (!cm::is_mesh_kind(app.cat->kind_of_row(r))) continue;
            const uint32_t base = app.cat->base_id[r];
            bool waiting = false;
            if (!cm::model_uses(base, waiting).empty() && castlemist::db::maps_placing(base, 1).empty()) none = base;
        }
        const auto from = Clock::now();
        tool()->show(none);
        log << "a model without a map: base " << none << " after " << since(from) << " ms: " << tool()->maps_text() << "\n";
        shoot("nowhere.png");
    }

    /// The most common model of the map with the most props.
    void map_of_most_props() {
        constexpr uint32_t kMap = 2645519, kModel = 2093900;
        timed("on the map with the most props", "most-props.png", [] { tool()->show(cm::base_of_file_id(kModel), kMap); });
    }

    void fly() {
        tool()->show(cm::base_of_file_id(72584), kQueensdale);
        wait_until([] { return tool()->place_count() > 0; }, [this] {
            tool()->pick_place(7);
            const auto from = Clock::now();
            tool()->fly();
            log << "fly: " << tool()->status() << "\n";
            wait_until([] { return cm::map_is_open() && !cm::map_status().loading; }, [this, from] {
                log << "the Map Window has the map after " << since(from) << " ms\n";
                where();
                map_shot("fly.png");
            }, 240000, 50);
        });
    }
    void where() {
        uint32_t file = 0;
        float pos[3] = {}, ahead[3] = {};
        if (!cm::map_camera(file, pos, ahead)) return void(log << "no camera\n");
        log << "camera on map file " << file << " at " << pos[0] << ", " << pos[1] << ", " << pos[2] << "; the place: "
            << tool()->place_row(static_cast<size_t>(std::max(0, tool()->picked_place()))).position << "\n";
    }

    void world(const char* file) {
        tool()->show_on_world_map();
        wait_until([] { return world_map_tool() && world_map_top() && !world_map_tool()->reading() && world_map_tool()->sharp() && world_map_tool()->view().w > 0; }, [this, file] {
            log << "World map: " << world_map_tool()->spots_line() << "; card: " << world_map_tool()->picked().title << ", " << world_map_tool()->picked().line << "\n";
            save(world_map_top(), file);
        }, 120000);
    }

    void panel(const char* file, uint32_t base) {
        app.ui->set_inspector_open(true);
        app.ui->set_inspector_tab(0);
        app.open_base(base);
        wait_until([from = Clock::now()] { return since(from) > 5000; }, [this, file] {
            const auto& v = app.ui->global<SimilarView>();   // its heading is just above
            v.set_open(false);
            v.set_jump(v.get_jump() + 1);
            save(app.top, file);
        });
    }

    void map_shot(const char* file, std::function<void()> then = {}) {
        wait_until([from = Clock::now()] { return since(from) > 1500; }, [this, file, then] {
            where();
            std::vector<Overlay> view(1);   // the 3D view is not in the window's own picture
            view[0].bmp_path = (dir / "view.bmp").string();
            if (!cm::save_map_view(view[0].bmp_path, view[0].screen)) view.clear();
            for (const HWND w : tool_windows(app.top))
                if (w != prop_finder_top() && w != world_map_top() && !save_window_png(w, (dir / file).string(), view)) log << file << " FAILED\n";
            std::error_code ec;
            std::filesystem::remove(dir / "view.bmp", ec);
            if (then) then();
            else next();
        });
    }

    void save(HWND w, const char* file) {
        const auto from = Clock::now();
        wait_until([from, w] {
            // Under other windows it is not asked to paint by itself.
            RedrawWindow(w, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return since(from) > 900;
        }, [this, w, file] {
            if (!save_window_png(w, (dir / file).string(), {})) log << file << " FAILED\n";
            next();
        }, 60000, 20);
    }
    void shoot(const char* file) {   // the pictures come one after another
        wait_until([from = Clock::now()] {
            RedrawWindow(prop_finder_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return since(from) > 3000;
        }, [this, file] { save(prop_finder_top(), file); }, 60000, 20);
    }
};

std::unique_ptr<PropFinderTour> g_tour;

} // namespace

void start_prop_finder_tour(App& app, const std::string& dir) { g_tour = std::make_unique<PropFinderTour>(app, dir); }
void stop_prop_finder_tour() { g_tour.reset(); }

} // namespace castlemist::shell
