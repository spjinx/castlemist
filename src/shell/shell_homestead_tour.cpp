/// @file
/// @brief The homestead layout's screenshot tour (shell_tools.h, make_homestead_tour): the Map Window
///        opens a layout, shows it, hides it, refuses a foreign file, and takes the layout away.
///        Its windows stay at the right edge of the screens. Driven from timers.

#include "shell_tools.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_map_window.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <vector>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using MC = cm::MapControl;

class HomesteadTour {
public:
    HomesteadTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "tour.txt");
        log << std::unitbuf;
        SetWindowPos(app.top, nullptr, edge(), 40, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        const wchar_t* f = _wgetenv(L"CASTLEMIST_SHELL_TOUR_HOMESTEAD_FILE");
        const std::wstring file = f ? f : L"";
        std::ofstream(dir / "foreign.xml") << "<recipes><cake/></recipes>\n";
        steps = {
            [this, file](auto done) {
                start = Clock::now();
                cm::map_open_layout(file);
                until([] { return cm::map_is_open(); }, [this, done] {
                    log << "layout read and map window open after " << secs() << " s\n";
                    if (const HWND w = window()) SetWindowPos(w, nullptr, edge(), 40, 1400, 900, SWP_NOZORDER | SWP_NOACTIVATE);
                    until([] { return cm::map_status().loading == false && cm::map_status().open; }, [this, done] {
                        log << "everything loaded after " << secs() << " s\n";
                        shot("01-layout.png", done);
                    });
                });
            },
            [this](auto done) {
                cm::map_control_click(MC::Homestead);
                shot("02-layer-off.png", [this, done] {
                    cm::map_control_click(MC::Homestead);
                    cm::map_control_click(MC::Props);
                    shot("03-layout-without-props.png", [this, done] {
                        cm::map_control_click(MC::Props);
                        done();
                    });
                });
            },
            [this](auto done) {
                cm::map_control_click(MC::ResetView);
                after(500, [this, done] {
                    cm::map_control_click(MC::HomesteadFrame);
                    cm::map_open_layout((dir / "foreign.xml").wstring());
                    shot("04-foreign-refused.png", [this, done] {
                        if (const HWND w = window()) SetWindowPos(w, nullptr, 0, 0, 900, 700, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                        shot("05-narrow.png", [this, done] {
                            if (const HWND w = window()) SetWindowPos(w, nullptr, 0, 0, 1400, 900, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                            done();
                        });
                    });
                });
            },
            [this, file](auto done) {   // the same layout again on the open map: the switches stay
                cm::map_control_click(MC::Collision);
                start = Clock::now();
                cm::map_open_layout(file);
                after(1500, [this, done] {
                    until([] { return cm::map_is_open() && !cm::map_status().loading; }, [this, done] {
                        log << "opened again after " << secs() << " s; Collision "
                            << (cm::map_control_state(MC::Collision).checked ? "still on" : "OFF") << "\n";
                        cm::map_control_click(MC::Collision);
                        done();
                    });
                });
            },
            [this](auto done) {
                start = Clock::now();
                cm::map_control_click(MC::HomesteadOff);
                after(1500, [this, done] {
                    until([] { return cm::map_is_open() && !cm::map_status().loading; }, [this, done] {
                        log << "taken away after " << secs() << " s\n";
                        shot("06-taken-away.png", done);
                    });
                });
            },
        };
        until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] { next(); });
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::function<void(std::function<void()>)>> steps;
    size_t at = 0;
    slint::Timer timer;
    Clock::time_point start;

    static int edge() { return GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) - 12; }
    double secs() const { return std::chrono::duration<double>(Clock::now() - start).count(); }
    HWND window() const {
        const std::vector<HWND> w = tool_windows(app.top);
        return w.empty() ? nullptr : w.front();
    }
    void next() {
        if (at >= steps.size()) {
            log << "done\n";
            cm::request_close();
            return;
        }
        steps[at++]([this] { after(50, [this] { next(); }); });
    }
    void after(int ms, std::function<void()> then) { timer.start(slint::TimerMode::SingleShot, milliseconds(ms), std::move(then)); }
    void until(std::function<bool()> cond, std::function<void()> then) {
        const auto t0 = Clock::now();
        auto poll = std::make_shared<std::function<void()>>();
        *poll = [this, cond, then, t0, poll] {
            const bool late = Clock::now() - t0 > std::chrono::minutes(5);
            if (late) log << "  (waited 5 minutes without the condition)\n";
            if (cond() || late) then();
            else after(40, *poll);
        };
        (*poll)();
    }
    void shot(const char* name, std::function<void()> then) {
        after(4000, [this, name, then] {   // the full-size textures and the status line settle
            std::vector<Overlay> overlays;
            Overlay o;
            o.bmp_path = (dir / "controls.bmp").string();
            if (save_map_controls(o.bmp_path, o.screen)) overlays.push_back(o);
            o.bmp_path = (dir / "view.bmp").string();
            if (cm::save_map_view(o.bmp_path, o.screen)) overlays.push_back(o);
            const bool ok = window() && save_window_png(window(), (dir / name).string(), overlays);
            std::error_code ec;
            std::filesystem::remove(o.bmp_path, ec);
            std::filesystem::remove(dir / "controls.bmp", ec);
            log << "shot " << name << (ok ? " ok" : " FAILED") << "; homestead: " << to_utf8(cm::map_control_state(MC::HomesteadText).text)
                << " [layer " << (cm::map_control_state(MC::Homestead).enabled ? "" : "grey, ")
                << (cm::map_control_state(MC::Homestead).checked ? "on" : "off") << "]\n  " << to_utf8(cm::map_status().line) << "\n";
            then();
        });
    }
};

} // namespace

std::shared_ptr<void> make_homestead_tour(App& app, const std::string& dir) { return std::make_shared<HomesteadTour>(app, dir); }

} // namespace castlemist::shell
