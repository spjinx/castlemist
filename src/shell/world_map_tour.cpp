/// @file
/// @brief CASTLEMIST_SHELL_WORLD_MAP_TOUR=<dir>: the screenshot tour of Tools > World map
///        (tool_windows.h).
///
/// Shows the whole world, a city, a floor above, a building from inside, the search and a pick.
/// Each stop writes a PNG into <dir>; world-map-tour.txt has the times, the frames of a drag and of
/// a zoom, and the memory of the tiles.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_map_flight.h"
#include "castlemist/ui/shell_map_window.h"
#include "castlemist/ui/shell_world_map.h"
#include "castlemist/ui/theme.h"

#include <psapi.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

namespace fmt = castlemist::format;
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Tool = cm::WorldMapTool;

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

double private_mb() {
    PROCESS_MEMORY_COUNTERS_EX m{};
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof m);
    return static_cast<double>(m.PrivateUsage) / (1 << 20);
}

class WorldMapTour {
public:
    WorldMapTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "world-map-tour.txt");
        steps = {
            [this] { open(); },
            [this] {
                wait_until([] { return tool()->times().sharp > 0; }, [this] {
                    const Tool::Times& t = tool()->times();
                    log << "the lists after " << t.read << " ms, the first picture after " << t.first << " ms, all of the view after " << t.sharp << " ms\n";
                    next();
                });
            },
            [this] { shoot("world.png"); },
            [this] { find("Queensdale", 0, "map.png"); },
            [this] { find("Divinity's Reach", 0, nullptr); },
            [this] { look(44000, 27500, 1.6, "city.png"); },
            [this] { look(44000, 27350, 0.6, "inside.png"); },
            [this] {
                cm::WorldShow s = tool()->show();
                s.layers.insides = false;
                tool()->set_show(s);
                shoot("no-insides.png");
            },
            [this] {
                cm::WorldShow s = tool()->show();
                s.layers.insides = true;
                tool()->set_show(s);
                floor(1, "above.png");
            },
            [this] { floor(-1, nullptr); },
            [this] { find("Hoelbrak", 0, "below.png"); },
            [this] { floor(0, nullptr); },
            [this] { look(44000, 28800, 3, "region.png"); },
            [this] {
                cm::WorldShow s = tool()->show();
                s.layers.borders = s.layers.shapes = true;
                tool()->set_show(s);
                look(43900, 28000, 2.2, "borders.png");
            },
            [this] {
                cm::WorldShow s = tool()->show();
                s.layers.borders = s.layers.shapes = false;
                tool()->set_show(s);
                world_map_search_box("shaem");
                shoot("search.png");
            },
            [this] {
                world_map_search_box("");
                find("Shaemoor Waypoint", 0, "waypoint.png");
            },
            [this] { vista("vista.png"); },
            [this] { drag_test("drag, close", 1); },
            [this] { drag_test("drag, a region", 3); },
            [this] { drag_test("drag, far", 20); },
            [this] { zoom_test(); },
            [this] {
                tool()->pick_world(static_cast<int>(tool()->worlds().size()) - 1);
                settled(Clock::now(), "mists.png");
            },
            [this] {
                tool()->pick_world(0);
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                tool()->show_all();
                wait_until([from = Clock::now()] { return ms_since(from) > 700; }, [this] { shoot("light-world.png"); });
            },
            [this] { find("Shaemoor Waypoint", 0, "light-waypoint.png"); },
            [this] { vista("light-vista.png"); },
            [this] { look(44000, 27500, 1.6, "light-city.png"); },
            [this] {
                log << "tiles drawn " << tool()->times().tiles << ", kept now " << (tool()->times().bytes >> 20) << " MB, at most " << (tool()->times().most_bytes >> 20)
                    << " MB; the program " << private_mb() << " MB\n";
                open_3d();
            },
            [this] { fly(); },
        };
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] { next(); }, 180000);
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::function<void()>> steps;
    size_t at = 0;
    slint::Timer timer;
    Clock::time_point opened;

    static Tool* tool() { return world_map_tool(); }

    void next() {
        log.flush();
        if (at < steps.size()) return steps[at++]();
        log << "done\n";
        log.close();
        cm::request_close();
    }
    void wait_until(std::function<bool()> cond, std::function<void()> then, int budget_ms = 60000, int every_ms = 5) {
        const auto start = Clock::now();
        timer.start(slint::TimerMode::Repeated, milliseconds(every_ms), [this, cond, then, start, budget_ms] {
            const bool late = Clock::now() - start > milliseconds(budget_ms);
            if (!cond() && !late) return;
            if (late) log << "  (waited " << budget_ms << " ms without the condition)\n";
            const auto go = then;   // stopping the timer lets go of this function
            timer.stop();
            go();
        });
    }

    /// See-through and under every other window: it is drawn whole there, and in nobody's way.
    static void hide_under(HWND w) {
        SetWindowLongPtrW(w, GWL_EXSTYLE, GetWindowLongPtrW(w, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
        SetLayeredWindowAttributes(w, 0, 1, LWA_ALPHA);
        SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    static POINT work_corner() {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        return {work.left + 40, work.top + 40};
    }

    void open() {
        const int right = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) - 12;
        place_world_map_window(right, 40, 1320, 860);   // at the right edge of the screens, until it is see-through
        log << "the program before: " << private_mb() << " MB\n";
        opened = Clock::now();
        open_world_map_window();
        log << "window made in " << ms_since(opened) << " ms\n";
        wait_until([] { return tool() && world_map_top(); }, [this] {
            hide_under(world_map_top());
            place_world_map_window(work_corner().x, work_corner().y, 1320, 860);
            hide_under(world_map_top());
            next();
        });
    }

    void look(double x, double y, double scale, const char* file) {
        const auto t = Clock::now();
        tool()->look_at(x, y, scale);
        settled(t, file);
    }
    void settled(Clock::time_point t, const char* file) {
        wait_until([] { return tool()->sharp(); }, [this, t, file] {
            log << (file ? file : "step") << ": sharp after " << ms_since(t) << " ms, " << tool()->texts().size() << " names, " << tool()->icons().size() << " signs\n";
            if (file) shoot(file);
            else next();
        });
    }
    void find(const std::string& name, size_t which, const char* file) {
        const auto t = Clock::now();
        tool()->search(name);
        log << "search \"" << name << "\": " << tool()->found().size() << " in " << ms_since(t) << " ms";
        if (tool()->found().size() <= which) {
            log << ", NOT FOUND\n";
            return next();
        }
        log << ", first: " << tool()->found()[which].name << " (" << tool()->found()[which].line << ")\n";
        tool()->go(which);
        settled(t, file);
    }
    void floor(int order, const char* file) {
        const auto t = Clock::now();
        for (const auto& f : tool()->worlds()[0].floors)
            if (f.main && f.order == order) tool()->pick_floor(static_cast<int>(f.index));
        settled(t, file);
    }

    /// Three seconds of a steady drag: how many pictures the window drew, and the longest step.
    void drag_test(const char* what, double scale) {
        tool()->look_at(45000, 29500, scale);
        wait_until([] { return tool()->sharp(); }, [this, what] {
            const auto from = Clock::now();
            auto last = std::make_shared<Clock::time_point>(from);
            auto longest = std::make_shared<double>(0), work = std::make_shared<double>(0), paint = std::make_shared<double>(0);
            auto turns = std::make_shared<int>(0), blurred = std::make_shared<int>(0);
            (void)world_map_frames();
            wait_until([=] {
                const auto now = Clock::now();
                *longest = std::max(*longest, std::chrono::duration<double, std::milli>(now - *last).count());
                *last = now;
                const double t = ms_since(from) / 1000;
                tool()->drag(-14 * std::cos(t * 2), -9 * std::sin(t * 2));
                *work += ms_since(now);
                ++*turns;
                *blurred += !tool()->sharp();
                const auto painted = Clock::now();
                RedrawWindow(world_map_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
                *paint += ms_since(painted);
                return t > 3;
            }, [=, this] {
                const WorldMapFrames f = world_map_frames();
                log << what << ": " << f.count / 3.0 << " frames a second, one drawn in " << f.ms / std::max(1u, f.count) << " ms, " << *turns << " steps of " << *work / *turns << " ms and " << *paint / *turns << " ms to paint, longest gap " << *longest
                    << " ms, " << *blurred * 100 / *turns << " % of the steps with a stand-in\n";
                next();
            }, 20000, 4);
        });
    }
    void zoom_test() {
        tool()->show_all();
        const auto from = Clock::now();
        auto steps_done = std::make_shared<int>(0), turns = std::make_shared<int>(0);
        auto work = std::make_shared<double>(0), paint = std::make_shared<double>(0);
        (void)world_map_frames();
        wait_until([=] {
            const auto now = Clock::now();
            if (ms_since(from) > *steps_done * 200) ++*steps_done, tool()->zoom(1, 700, 330);
            *work += ms_since(now);
            const auto painted = Clock::now();
            RedrawWindow(world_map_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            *paint += ms_since(painted);
            ++*turns;
            return *steps_done >= 14;
        }, [=, this] {
            const WorldMapFrames f = world_map_frames();
            log << "zoom in 14 notches: " << f.count * 1000 / ms_since(from) << " frames a second, one drawn in " << f.ms / std::max(1u, f.count) << " ms, " << *steps_done << " steps of " << *work / *steps_done << " ms, "
                << *turns << " turns of " << *paint / std::max(1, *turns) << " ms to paint";
            const auto end = Clock::now();
            wait_until([] { return tool()->sharp(); }, [this, end] {
                log << ", sharp " << ms_since(end) << " ms after the last\n";
                next();
            });
        }, 20000, 4);
    }

    /// Open in 3D shows the map, and the world map says where its camera is.
    void open_3d() {
        find_quietly("Shaemoor Waypoint");
        tool()->open_3d();
        wait_until([] { return cm::map_is_open() && !cm::map_status().loading && tool()->here().any; }, [this] {
            const Tool::HereMark& h = tool()->here();
            log << "Open in 3D: map file " << cm::map_file_id() << ", its camera at " << h.x << ", " << h.y << " on the world map (the waypoint: " << tool()->picked().x << ", "
                << tool()->picked().y << ")\n";
            tool()->show_camera();
            wait_until([] { return tool()->sharp(); }, [this] {
                for (const HWND w : tool_windows(app.top))
                    if (w != world_map_top() && !save_window_png(w, (dir / "map-window.png").string(), {})) log << "map-window.png FAILED\n";
                shoot("camera.png");
            });
        }, 240000, 50);
    }
    /// The card of a vista in Divinity's Reach.
    void vista(const char* file) {
        tool()->look_at(44000, 27500, 1.6);
        wait_until([] { return tool()->sharp(); }, [this, file] {
            const auto signs = tool()->icons();
            const cm::WorldView& v = tool()->view();
            for (const auto& i : signs) {
                tool()->click((i.x - v.x) / v.scale, (i.y - v.y) / v.scale);
                if (tool()->picked().vista) break;
            }
            log << "vista: " << (tool()->picked().vista ? tool()->picked().line : "NOT found") << "\n";
            shoot(file);
        });
    }
    /// From that card: its map opens and the camera flies.
    void fly() {
        tool()->look_at(44000, 27500, 1.6);
        const auto signs = tool()->icons();
        const cm::WorldView& v = tool()->view();
        for (const auto& i : signs) {
            tool()->click((i.x - v.x) / v.scale, (i.y - v.y) / v.scale);
            if (tool()->picked().vista) break;
        }
        tool()->fly_vista();
        wait_until([] { return cm::map_flight().time > 3; }, [this] {
            const cm::MapFlight f = cm::map_flight();
            log << "Play the flight: map file " << cm::map_file_id() << ", " << (f.on ? f.clock : "it does NOT fly") << "\n";
            next();
        }, 240000, 50);
    }
    void find_quietly(const std::string& name) {
        tool()->search(name);
        tool()->go(0);
    }

    void shoot(const char* file) {
        const auto until = Clock::now() + milliseconds(500);
        wait_until([until] {
            // Under other windows it is not asked to paint by itself.
            RedrawWindow(world_map_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, [this, file] {
            if (!save_window_png(world_map_top(), (dir / file).string(), {})) log << file << " FAILED\n";
            next();
        }, 60000, 20);
    }
};

std::unique_ptr<WorldMapTour> g_tour;

} // namespace

void start_world_map_tour(App& app, const std::string& dir) { g_tour = std::make_unique<WorldMapTour>(app, dir); }
void stop_world_map_tour() { g_tour.reset(); }

} // namespace castlemist::shell
