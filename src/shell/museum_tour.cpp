/// @file
/// @brief CASTLEMIST_SHELL_MUSEUM_TOUR=<dir>: the screenshot tour of Tools > Museum (tool_windows.h).
///
/// Opens the window over the open archive, waits for the cards, walks past every piece (each writes
/// a PNG in dark), searches, and does some again in light. museum-tour.txt has the times.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_museum.h"
#include "castlemist/ui/theme.h"

#include <chrono>
#include <cstdio>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <utility>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Tool = cm::MuseumTool;

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

class MuseumTour {
public:
    MuseumTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "museum-tour.txt");
        steps = {
            [this] { open(); },
            [this] { wait_cards("dark.png"); },
            [this] { walk(0); },
            [this] { search("dragon", "search.png"); },
            [this] { search("zzzz nothing", "nothing.png"); },
            [this] { search("", nullptr); },
            [this] {
                tool()->pick_room(static_cast<int>(castlemist::museum::Room::Jokes));
                shoot("room.png");
            },
            [this] { tool()->pick_room(-1); pick_file(21534, nullptr); },
            [this] {
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                shoot("light.png");
            },
            [this] { pick_file(2257438, "light-map.png"); },
            [this] {
                tool()->open();
                const auto until = Clock::now() + milliseconds(4000);
                wait_until([until] { return Clock::now() > until; }, [this] {
                    log << "Map Window: " << (map_there() ? "open" : "not there") << "\n";
                    next();
                });
            },
            [this] { pick_file(106244, nullptr); },
            [this] {
                tool()->open();
                shoot_main("opened-model.png");
            },
        };
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] { next(); }, 180000);
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    bool again = false;
    std::vector<std::function<void()>> steps;
    size_t at = 0;
    slint::Timer timer;
    Clock::time_point opened;

    static Tool* tool() { return museum_tool(); }
    /// The Map Window's view, inside the window the shell has for it.
    static bool map_there() {
        bool there = false;
        EnumThreadWindows(GetCurrentThreadId(), [](HWND w, LPARAM out) -> BOOL {
            wchar_t name[64]{};
            GetClassNameW(w, name, 64);
            if (!wcscmp(name, L"Gw2MapWindow") || FindWindowExW(w, nullptr, L"Gw2MapWindow", nullptr)) *reinterpret_cast<bool*>(out) = true;
            return TRUE;
        }, reinterpret_cast<LPARAM>(&there));
        return there;
    }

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

    void open() {
        // At the right edge of the screens, until it is see-through.
        const int right = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        place_museum_window(right - 12, 40, 1320, 800);
        opened = Clock::now();
        open_museum_window();
        log << "window made in " << ms_since(opened) << " ms\n";
        wait_until([] { return tool() && museum_top() && tool()->surface(); }, [this] {
            // See-through and under every other window: it is drawn whole there, and in nobody's way.
            const HWND w = museum_top();
            SetWindowLongPtrW(w, GWL_EXSTYLE, GetWindowLongPtrW(w, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
            SetLayeredWindowAttributes(w, 0, 1, LWA_ALPHA);
            RECT work{};
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
            place_museum_window(work.left + 40, work.top + 40, 1320, 800);
            SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            wait_until([] { return tool()->shown() > 0; }, [this] {
                log << "the first cards after " << ms_since(opened) << " ms\n";
                if (std::exchange(again, true)) return next();
                log << "opened again:\n";
                close_museum_window();
                wait_until([] { return !museum_top(); }, [this] { open(); });
            });
        });
    }

    void wait_cards(const char* file) {
        wait_until([] { return tool()->shown() > 0 && !tool()->busy() && !tool()->cards_waiting(); }, [this, file] {
            log << "all cards after " << ms_since(opened) << " ms: " << tool()->status() << "\n";
            for (size_t i = 0; i < tool()->shown(); ++i)
                if (const Tool::Picture* p = tool()->card_picture(i); !p || p->px.empty()) log << "  no picture: " << tool()->card(i).title << "\n";
            shoot(file);
        }, 180000, 15);
    }

    /// Every piece by the arrow key, one picture of each.
    void walk(size_t i) {
        if (i >= tool()->shown()) return next();
        const auto t = Clock::now();
        if (i) museum_step(1, 0);
        else tool()->pick(0);
        wait_until([] { return !tool()->loading(); }, [this, i, t] {
            log << i << " " << tool()->picked().line << ", " << tool()->picked().title << ": " << ms_since(t) << " ms" << (tool()->has_view() ? ", 3D" : "")
                << (tool()->large() ? ", picture" : "") << " " << tool()->view_text() << "\n";
            char name[32];
            std::snprintf(name, sizeof name, "piece-%02zu.png", i);
            shoot(name, [this, i] { walk(i + 1); });
        }, 120000);
    }
    void pick_file(uint32_t file, const char* name) {
        const std::string want = " " + std::to_string(file) + " ";
        for (size_t i = 0; i < tool()->shown(); ++i) {
            tool()->pick(static_cast<int>(i));
            if (tool()->picked().line.find(want) != std::string::npos) break;
        }
        wait_until([] { return !tool()->loading(); }, [this, name] {
            if (name) shoot(name);
            else next();
        }, 120000);
    }
    void search(const std::string& text, const char* file) {
        museum_search_box(text);
        log << "search \"" << text << "\": " << tool()->status() << "\n";
        if (file) shoot(file);
        else next();
    }
    /// The main window, once it has had time to show what it was asked to open.
    void shoot_main(const char* file) {
        const auto until = Clock::now() + milliseconds(12000);
        wait_until([until] { return Clock::now() > until; }, [this, file] {
            if (!save_window_png(app.top, (dir / file).string(), {})) log << file << " FAILED\n";
            next();
        }, 60000, 50);
    }
    void shoot(const std::string& file, std::function<void()> then = {}) {
        const auto until = Clock::now() + milliseconds(900);
        wait_until([until] {
            // Under other windows it is not asked to paint by itself.
            RedrawWindow(museum_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, [this, file, then] {
            Overlay view;
            view.bmp_path = (dir / "view.bmp").string();
            std::vector<Overlay> overlays;
            if (tool()->has_view() && tool()->surface()->save_frame(view.bmp_path, view.screen)) overlays.push_back(view);
            if (!save_window_png(museum_top(), (dir / file).string(), overlays)) log << file << " FAILED\n";
            std::error_code ec;
            std::filesystem::remove(view.bmp_path, ec);
            if (then) then();
            else next();
        }, 60000, 20);
    }
};

std::unique_ptr<MuseumTour> g_tour;

} // namespace

void start_museum_tour(App& app, const std::string& dir) { g_tour = std::make_unique<MuseumTour>(app, dir); }
void stop_museum_tour() { g_tour.reset(); }

} // namespace castlemist::shell
