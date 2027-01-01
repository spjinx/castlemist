/// @file
/// @brief CASTLEMIST_SHELL_TOUR_PIECE=<dir>: Export a piece on Queensdale (piece_window.h): a rectangle around the
///        camera, one drawn and pulled with the mouse as Slint gets it, the drawing, an empty piece, and the light
///        theme. piece-tour.txt has the counts and the times. Its windows stay at the right edge of the screens.

#include "piece_window.h"

#include "shell_app.h"
#include "shell_tools.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_map_piece.h"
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
using Clock = std::chrono::steady_clock;

class PieceTour {
public:
    PieceTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "piece-tour.txt");
        log << std::unitbuf;
        SetWindowPos(app.top, nullptr, edge(), 40, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        place_piece_window(edge(), 60);
        steps = {
            [this] {
                const float town[3] = {-13000, 13500, -1200};
                cm::map_open_at(192711, town, 900, true);
                until([] { return cm::map_is_open(); }, [this] {
                    if (const HWND w = map_window()) SetWindowPos(w, nullptr, edge(), 40, 1400, 820, SWP_NOZORDER | SWP_NOACTIVATE);
                    until([] { return cm::map_status().open && !cm::map_status().loading; }, [this] { map_shot("map-window.png"); });
                });
            },
            [this] {
                const auto from = Clock::now();
                open_piece_window(map_window(), cm::map_file_id());
                until([] { return tool() && tool()->picture(); }, [this, from] {
                    log << "the window has its map after " << since(from) << " ms\n";
                    shot("opened.png");
                });
            },
            [this] {
                const auto from = Clock::now();
                until([] { return tool()->has_picture(); }, [this, from] {
                    log << "the game's picture after " << since(from) << " ms more\n";
                    shot("picture.png");
                });
            },
            [this] {
                const auto from = Clock::now();
                tool()->around_camera(100);
                counted([this, from] {
                    log << "counted after " << since(from) << " ms\n";
                    shot("around-the-camera.png");
                });
            },
            [this] {
                tool()->chooser.show_all();
                tool()->view_changed();
                mouse(0.30, 0.42, 0.52, 0.66);
                counted([this] { shot("drawn.png"); });
            },
            [this] {
                tool()->set_drawing(true);
                counted([this] { shot("drawing.png"); });
            },
            [this] {
                tool()->chooser.show_rect();
                tool()->view_changed();
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                after(700, [this] { shot("light-drawing.png"); });
            },
            [this] {
                tool()->set_drawing(false);
                after(900, [this] { shot("light-picture.png"); });
            },
            [this] {
                if (const HWND w = map_window()) SetWindowPos(w, nullptr, 0, 0, 1500, 820, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                map_shot("light-map-window.png");
            },
            [this] {
                if (const HWND w = map_window()) SetWindowPos(w, nullptr, 0, 0, 1250, 820, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                map_shot("light-map-window-narrow.png");
            },
            [this] {   // and a real export of 60 m, with the button's own way
                tool()->around_camera(60);
                counted([this] {
                    const auto from = Clock::now();
                    cm::MapPieceTool::answer_folder(dir / "exported");
                    tool()->export_piece(true, false);
                    const bool runs = tool()->exporting();
                    log << "Export... " << (runs ? "runs" : "did NOT start") << ": " << tool()->status() << "\n";
                    until([] { return !tool()->exporting(); }, [this, from] {
                        std::error_code ec;
                        log << "the export ended after " << since(from) << " ms, "
                            << (std::filesystem::exists(dir / "exported" / "manifest.json", ec) ? "with" : "WITHOUT") << " a manifest\n";
                        cm::MapPieceTool::answer_folder({});
                        next();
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
    std::vector<std::function<void()>> steps;
    size_t at = 0;
    slint::Timer timer;

    static cm::MapPieceTool* tool() { return piece_tool(); }
    static int edge() { return GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) - 12; }
    static long long since(Clock::time_point t) { return std::chrono::duration_cast<milliseconds>(Clock::now() - t).count(); }
    HWND map_window() const {
        for (const HWND w : tool_windows(app.top))
            if (w != piece_top()) return w;
        return nullptr;
    }
    /// The left button held from one place of the pane (0..1) to another, through the window's own mouse.
    static void mouse(double x0, double y0, double x1, double y1) {
        const auto v = tool()->chooser.view();
        const double w = (v[2] - v[0]) / tool()->chooser.scale(), h = (v[3] - v[1]) / tool()->chooser.scale();
        const auto to = [&](double x, double y) { return slint::LogicalPosition({float(x * w), float(y * h)}); };
        auto& win = const_cast<slint::Window&>(*piece_ui());
        win.dispatch_pointer_move_event(to(x0, y0));
        win.dispatch_pointer_press_event(to(x0, y0), slint::PointerEventButton::Left);
        for (int i = 1; i <= 8; ++i) win.dispatch_pointer_move_event(to(x0 + (x1 - x0) * i / 8, y0 + (y1 - y0) * i / 8));
        win.dispatch_pointer_release_event(to(x1, y1), slint::PointerEventButton::Left);
    }
    void counted(std::function<void()> then) {
        until([] { return tool() && !tool()->counting() && tool()->counts(); }, [this, then] { after(600, then); });
    }
    void next() {
        if (at >= steps.size()) {
            log << "done\n";
            cm::request_close();
            return;
        }
        const size_t i = at++;
        after(50, [this, i] { steps[i](); });
    }
    void after(int ms, std::function<void()> then) { timer.start(slint::TimerMode::SingleShot, milliseconds(ms), std::move(then)); }
    void until(std::function<bool()> cond, std::function<void()> then) {
        const auto t0 = Clock::now();
        auto poll = std::make_shared<std::function<void()>>();
        *poll = [this, cond, then, t0, poll] {
            const bool late = Clock::now() - t0 > std::chrono::minutes(4);
            if (late) log << "  (waited 4 minutes without the condition)\n";
            if (cond() || late) then();
            else after(30, *poll);
        };
        (*poll)();
    }
    void shot(const char* name) {
        after(400, [this, name] {
            const auto px = piece_ui() ? piece_ui()->take_snapshot() : std::nullopt;
            bool ok = false;
            if (px) {
                std::vector<uint8_t> rgba;
                rgba.reserve(size_t(px->width()) * px->height() * 4);
                for (const slint::Rgba8Pixel& p : *px) rgba.insert(rgba.end(), {p.r, p.g, p.b, 255});
                ok = save_png_rgba((dir / name).string(), int(px->width()), int(px->height()), rgba);
            }
            log << name << (ok ? " ok" : " FAILED");
            if (tool() && tool()->chooser.rect())
                log << ": " << cm::piece_size_text(*tool()->chooser.rect()) << "; " << tool()->holds_text() << "; " << tool()->disk_text() << "; "
                    << (tool()->can_export() ? "can be exported" : "can NOT be exported") << " " << tool()->status();
            log << "\n";
            next();
        });
    }
    void map_shot(const char* name) {
        after(1500, [this, name] {
            std::vector<Overlay> overlays;
            Overlay o;
            o.bmp_path = (dir / "controls.bmp").string();
            if (save_map_controls(o.bmp_path, o.screen)) overlays.push_back(o);
            o.bmp_path = (dir / "view.bmp").string();
            if (cm::save_map_view(o.bmp_path, o.screen)) overlays.push_back(o);
            const bool ok = map_window() && save_window_png(map_window(), (dir / name).string(), overlays);
            std::error_code ec;
            std::filesystem::remove(dir / "view.bmp", ec);
            std::filesystem::remove(dir / "controls.bmp", ec);
            log << name << (ok ? " ok" : " FAILED") << "\n";
            next();
        });
    }
};

} // namespace

std::shared_ptr<void> make_piece_tour(App& app, const std::string& dir) { return std::make_shared<PieceTour>(app, dir); }

} // namespace castlemist::shell
