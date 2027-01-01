/// @file
/// @brief The screenshot tour of the ways to travel (shell_tools.h, make_travel_tour): the Map Window
///        walks on a hill of Queensdale, then rides with the keys a user would press, sent to the view.
///        Its windows stay at the right edge of the screens. Driven from timers.

#include "shell_tools.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_map_window.h"
#include "castlemist/ui/theme.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <vector>

namespace castlemist::shell {
namespace {

using std::chrono::milliseconds;
using MC = cm::MapControl;

class TravelTour {
public:
    TravelTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "tour.txt");
        log << std::unitbuf;
        SetWindowPos(app.top, nullptr, edge(), 40, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        steps = {
            [this](auto done) {
                const float hill[3] = {28672, -13056, -3553};
                cm::map_open_at(192711, hill, 400);
                until([] { return cm::map_is_open(); }, [this, done] {
                    if (const HWND w = window()) SetWindowPos(w, nullptr, edge(), 40, 1280, 820, SWP_NOZORDER | SWP_NOACTIVATE);
                    until([] { return cm::map_status().open && !cm::map_status().loading && cm::map_control_state(MC::Walk).enabled; }, done);
                });
            },
            [this](auto done) {
                cm::map_control_click(MC::Walk);
                cm::map_focus_view();
                shot("01-on-foot.png", 3000, done);
            },
            // The mounts are read after the first pick; it gets on when they are there.
            [this](auto done) {
                press('5');
                until([] { return riding(5); }, [this, done] { shot("02-griffon.png", 500, done); });
            },
            [this](auto done) {
                key('W', true);
                key(VK_SPACE, true);
                after(1500, [this, done] {
                    key(VK_SPACE, false);
                    shot("03-griffon-flies.png", 300, done);
                });
            },
            [this](auto done) {   // off in the air, and the glider
                press('X');
                press(VK_SPACE);
                shot("04-glider.png", 1200, done);
            },
            [this](auto done) {
                key('W', false);
                press('8');
                key(VK_SPACE, true);
                after(3000, [this, done] {
                    shot("05-skyscale-rises.png", 10, [this, done] {
                        key(VK_SPACE, false);
                        done();
                    });
                });
            },
            // Another body, then the first again: the choice stays as it was.
            [this](auto done) {
                press('X');
                const std::vector<cm::MapTravelChoice> who = cm::map_who();
                for (size_t i = 0; i < who.size(); ++i)
                    if (who[i].on) first_who = static_cast<int>(i);
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                cm::map_who_pick(static_cast<int>(who.size()) - 1);
                shot("10-another-body-light.png", 12000, done);
            },
            [this](auto done) {
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Dark);
                cm::map_who();
                cm::map_who_pick(first_who);
                shot("11-first-body-dark.png", 12000, done);
            },
            [this](auto done) {
                press('0');   // no water here: it says so
                if (const HWND w = window()) SetWindowPos(w, nullptr, 0, 0, 960, 700, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                shot("06-narrow.png", 600, done);
            },
            [this](auto done) {
                press(VK_TAB);
                shot("07-fly-again.png", 300, done);
            },
            [this](auto done) {
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Dark);   // of this run only: nothing is saved
                if (const HWND w = window()) SetWindowPos(w, nullptr, 0, 0, 1280, 820, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                shot("08-dark.png", 600, done);
            },
            [this](auto done) {
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);
                shot("09-light.png", 600, done);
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
    int first_who = 0;
    slint::Timer timer;

    static int edge() { return GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) - 12; }
    HWND window() const {
        const std::vector<HWND> w = tool_windows(app.top);
        return w.empty() ? nullptr : w.front();
    }
    static bool riding(size_t choice) {
        const cm::MapTravel t = cm::map_travel();
        return choice < t.choices.size() && t.choices[choice].on;
    }
    /// To the view: it has the keyboard, as after a click on it.
    static void key(unsigned vk, bool down) {
        cm::map_focus_view();
        if (const HWND view = GetFocus()) SendMessageW(view, down ? WM_KEYDOWN : WM_KEYUP, vk, down ? 1 : 0xC0000001);
    }
    static void press(unsigned vk) {
        key(vk, true);
        key(vk, false);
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
        const auto t0 = std::chrono::steady_clock::now();
        auto poll = std::make_shared<std::function<void()>>();
        *poll = [this, cond, then, t0, poll] {
            const bool late = std::chrono::steady_clock::now() - t0 > std::chrono::minutes(5);
            if (late) log << "  (waited 5 minutes without the condition)\n";
            if (cond() || late) then();
            else after(40, *poll);
        };
        (*poll)();
    }
    void shot(const char* name, int wait, std::function<void()> then) {
        after(wait, [this, name, then] {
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
            const cm::MapTravel t = cm::map_travel();
            log << "shot " << name << (ok ? " ok" : " FAILED") << "; " << to_utf8(cm::map_control_state(MC::Travel).text) << ", energy "
                << t.energy[0] << " " << t.energy[1] << "\n  " << to_utf8(cm::map_status().line) << "\n  "
                << to_utf8(cm::map_control_state(MC::Help).text) << "\n";
            then();
        });
    }
};

}   // namespace

std::shared_ptr<void> make_travel_tour(App& app, const std::string& dir) { return std::make_shared<TravelTour>(app, dir); }

}   // namespace castlemist::shell
