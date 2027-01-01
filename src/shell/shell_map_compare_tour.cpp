/// @file
/// @brief The comparison's screenshot tour (shell_tools.h, make_compare_tour). A made-up game must stand still at
///        one place under the name CASTLEMIST_MUMBLE_LINK gives. The tour copies <dir>/game.bmp, a picture of that
///        place (or game.jpg), into CASTLEMIST_SCREENS_DIR as the game would, in two halves, and uses every control on it. Then
///        it opens <dir>/old.bmp as an old picture without a camera. The numbers go to tour.txt.

#include "shell_tools.h"

#include "shell_app.h"
#include "shell_map_compare.h"
#include "shell_win32.h"

#include "castlemist/core/env.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_map_compare.h"
#include "castlemist/ui/shell_map_names.h"
#include "castlemist/ui/shell_map_window.h"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <vector>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using MC = cm::MapControl;
constexpr uint32_t kOtherMap = 350;   ///< open first, so the picture has to change the map (Heart of the Mists)

class CompareTour {
public:
    CompareTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        log.open(dir / "tour.txt");
        log << std::unitbuf;
        SetWindowPos(app.top, nullptr, edge(), 40, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        steps = {
            [this](auto done) {
                cm::map_open(cm::map_names().by_id(kOtherMap)->file_id);
                until([] { return cm::map_is_open() && !cm::map_status().loading; }, [this, done] {
                    if (const HWND w = window()) SetWindowPos(w, nullptr, edge(), 40, 1400, 900, SWP_NOZORDER | SWP_NOACTIVATE);
                    if (cm::map_control_state(MC::Motion).checked) cm::map_control_click(MC::Motion);   // the picture was made without
                    ui().invoke_toggled();
                    after(1500, [this, done] { shot("01-waiting.png", done); });
                });
            },
            [this](auto done) {   // the game writes its picture: half of it, a pause, the rest
                if (cm::map_control_state(MC::Motion).checked) cm::map_control_click(MC::Motion);
                std::error_code ec;
                const std::string ext = std::filesystem::exists(dir / "game.jpg", ec) ? ".jpg" : ".bmp";
                std::ifstream in(dir / ("game" + ext), std::ios::binary);
                const std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                const auto to = std::filesystem::path(to_wide(castlemist::core::env::text("CASTLEMIST_SCREENS_DIR"))) / ("gw001" + ext);
                std::ofstream(to, std::ios::binary) << all.substr(0, all.size() / 2);
                start = Clock::now();
                after(1200, [this, done, to, all] {
                    log << "half a file: " << (compare().facts().pair ? "TAKEN" : "left alone") << "\n";
                    std::ofstream(to, std::ios::binary | std::ios::app) << all.substr(all.size() / 2);
                    until([] { return cm::map_file_id() == 192711 && cm::map_is_open() && !cm::map_status().loading; }, [this, done] {
                        if (cm::map_control_state(MC::Motion).checked) cm::map_control_click(MC::Motion);   // a new map starts with it
                        measured([this, done] {
                            say("the picture");
                            shot("02-side-by-side.png", done);
                        });
                    });
                });
            },
            [this](auto done) {
                hands();
                box(0.30f, 0.55f, 0.42f, 0.75f);
                ui().set_view(1);
                shot("03-wipe.png", [this, done] {
                    ui().set_view(2);
                    ui().set_held(true);
                    shot("04-flip-held.png", [this, done] {
                        ui().set_held(false);
                        ui().set_view(3);
                        ui().set_boost(4);
                        shot("05-difference.png", done);
                    });
                });
            },
            [this](auto done) {   // a known nudge: the pictures must lie apart by what it says
                ui().set_view(0);
                ui().set_big_steps(true);
                ui().invoke_nudge(3, 1);
                measured([this, done] {
                    say("turned one degree right");
                    shot("06-nudged.png", [this, done] {
                        ui().invoke_nudge_off();
                        measured([this, done] {
                            say("back to start");
                            done();
                        });
                    });
                });
            },
            [this](auto done) {
                ui().invoke_pick_sky(2);
                measured([this, done] {
                    say("night");
                    shot("07-night.png", [this, done] {
                        ui().invoke_pick_sky(0);
                        ui().set_view(4);
                        after(3000, [this, done] {
                            shot("08-line-up.png", [this, done] {
                                ui().set_view(0);
                                measured([this, done] {
                                    say("after Line up");
                                    done();
                                });
                            });
                        });
                    });
                });
            },
            [this](auto done) {
                ui().invoke_save();
                until([this] { return compare().facts().saved; }, [this, done] {
                    log << "saved: " << compare().facts().words << "\n";
                    ui().invoke_close_pair();
                    ui().invoke_list_toggled();
                    after(500, [this, done] {
                        log << "the map again: view " << (panel().covers_view() ? "HIDDEN" : "shown") << ", rows " << compare().rows().size() << "\n";
                        shot("09-list.png", [this, done] {
                            ui().invoke_pick(0);
                            measured([this, done] {
                                say("the saved pair");
                                shot("10-saved.png", done);
                            });
                        });
                    });
                });
            },
            [this](auto done) {
                ui().invoke_list_toggled();
                compare().open_picture((dir / "old.bmp").wstring());
                after(4000, [this, done] {
                    say("an old picture");
                    shot("11-old-picture.png", [this, done] {
                        if (const HWND w = window()) SetWindowPos(w, nullptr, 0, 0, 960, 640, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                        ui().set_view(0);
                        measured([this, done] {
                            say("lined up by hand, not at all");
                            shot("12-narrow.png", done);
                        });
                    });
                });
            },
            [this](auto done) {
                ui().invoke_toggled();
                log << "off: " << (compare().on() ? "STILL ON" : "yes") << ", view " << (panel().covers_view() ? "HIDDEN" : "shown") << "\n";
                done();
            },
        };
        until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] {
            cm::want_map_names();   // before the archive is open they cannot be read
            until([] { return cm::map_names().by_id(kOtherMap) != nullptr; }, [this] {
                if (cm::map_names().by_id(kOtherMap)) return next();
                log << "no map names: " << cm::map_names_status() << "\n";
                cm::request_close();
            });
        });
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
    static MapComparePanel& panel() { return *map_compare_panel(); }
    static cm::MapCompare& compare() { return panel().compare(); }
    static const castlemist_map_ui::CompareUi& ui() { return panel().ui(); }
    HWND window() const {
        const std::vector<HWND> w = tool_windows(app.top);
        return w.empty() ? nullptr : w.front();
    }
    static void box(float x0, float y0, float x1, float y1) { ui().set_x0(x0), ui().set_y0(y0), ui().set_x1(x1), ui().set_y1(y1); }

    /// The mouse and the space bar on the pictures, as the window gets them.
    void hands() {
        const auto& w = panel().window();
        slint::Window& s = const_cast<slint::Window&>(w.window());
        const auto at = [&](float x, float y) { return slint::LogicalPosition({w.get_host_x() + x, w.get_host_y() + y}); };
        s.dispatch_pointer_move_event(at(200, 200));
        s.dispatch_pointer_press_event(at(200, 200), slint::PointerEventButton::Left);
        s.dispatch_pointer_move_event(at(260, 240));
        s.dispatch_pointer_release_event(at(260, 240), slint::PointerEventButton::Left);
        log << "drag: box " << ui().get_x0() << ", " << ui().get_y0() << " to " << ui().get_x1() << ", " << ui().get_y1() << "\n";
        s.dispatch_pointer_scroll_event(at(200, 200), 0, 60);
        s.dispatch_pointer_scroll_event(at(200, 200), 0, 60);
        const float x = ui().get_cx();
        log << "wheel: " << ui().get_zoom() << " times, middle at " << x << ", " << ui().get_cy() << "\n";
        s.dispatch_pointer_press_event(at(200, 200), slint::PointerEventButton::Right);
        s.dispatch_pointer_move_event(at(150, 200));
        s.dispatch_pointer_release_event(at(150, 200), slint::PointerEventButton::Right);
        log << "right-drag: middle " << x << " -> " << ui().get_cx() << "\n";
        s.dispatch_key_press_event(" ");
        const bool held = ui().get_held();
        s.dispatch_key_release_event(" ");
        log << "space: " << (held && !ui().get_held() ? "shows the game's while held" : "DOES NOTHING") << "\n";
        ui().invoke_whole();
    }

    void say(const char* what) {
        const cm::CompareFacts& f = compare().facts();
        log << what << " (" << std::chrono::duration<double>(Clock::now() - start).count() << " s): " << f.title << ". " << f.words << "\n  " << f.camera << "\n  " << f.time
            << "\n  " << f.line_up << "\n";
        if (!f.warning.empty()) log << "  WARNING " << f.warning << "\n";
        if (const auto* l = compare().line_up())
            log << "  measured: right " << l->right << ", down " << l->down << " px, bigger " << l->bigger << " %, turned " << l->turned << ", worst " << l->worst << " px, " << l->used
                << " of " << l->of << " parts\n";
        const auto *a = compare().game(), *b = compare().ours();
        if (!a || !b || a->rgba.size() != b->rgba.size()) return;
        double sum = 0;
        int most = 0;
        size_t same = 0;
        for (size_t i = 0; i < a->rgba.size(); i += 4) {
            int d = 0;
            for (size_t k = 0; k < 3; ++k) d = std::max(d, std::abs(a->rgba[i + k] - b->rgba[i + k]));
            sum += d;
            most = std::max(most, d);
            same += d <= 2;
        }
        const double n = static_cast<double>(a->rgba.size() / 4);
        log << "  " << a->width << " x " << a->height << ": differ by " << sum / n << " on average, " << most << " at most; " << 100 * static_cast<double>(same) / n
            << " % of the pixels by 2 or less\n";
    }
    void measured(std::function<void()> then) {
        after(400, [this, then] { until([this] { return compare().facts().finished && compare().line_up() != nullptr; }, then); });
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
        after(900, [this, name, then] {
            std::vector<Overlay> overlays;
            Overlay o;
            o.bmp_path = (dir / "controls.bmp").string();
            if (save_map_controls(o.bmp_path, o.screen)) overlays.push_back(o);
            o.bmp_path = (dir / "view.bmp").string();
            if (!panel().covers_view() && cm::save_map_view(o.bmp_path, o.screen)) overlays.push_back(o);
            const bool ok = window() && save_window_png(window(), (dir / name).string(), overlays);
            std::error_code ec;
            std::filesystem::remove(dir / "view.bmp", ec);
            std::filesystem::remove(dir / "controls.bmp", ec);
            log << "shot " << name << (ok ? " ok" : " FAILED") << "\n";
            then();
        });
    }
};

} // namespace

std::shared_ptr<void> make_compare_tour(App& app, const std::string& dir) { return std::make_shared<CompareTour>(app, dir); }

} // namespace castlemist::shell
