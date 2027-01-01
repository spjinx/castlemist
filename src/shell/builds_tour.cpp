/// @file
/// @brief CASTLEMIST_SHELL_BUILDS_TOUR=<dir>: the screenshot tour of Tools > Builds (tool_windows.h).
///
/// Opens the window over the open archive, waits for the pictures, shows builds of several
/// professions, types a wrong link, makes a build by clicking, and does some again in light.
/// builds-tour.txt has the times and the link of each picture.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_builds.h"
#include "castlemist/ui/theme.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Tool = cm::BuildTool;
using Place = Tool::Place;

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

class BuildsTour {
public:
    BuildsTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "builds-tour.txt");
        steps = {
            [this] { open(); },
            [this] { settle("example.png"); },
            [this] { scroll_builds(480); settle("example-below.png"); },
            [this] { example("example-2.png"); },
            [this] { scroll_builds(480); settle("example-2-below.png"); },
            [this] { example("example-3.png"); },
            [this] { scroll_builds(480); settle("example-3-below.png"); },
            [this] {
                scroll_builds(0);
                tool()->click_trait(0, 4, false);
                settle("trait.png");
            },
            [this] {
                tool()->type("[&AgGqtgAA]");
                settle("wrong-link.png");
            },
            [this] { make(); },
            // As typed in the main window's search, then Enter.
            [this] {
                const std::string link = tool()->link();
                close_builds_window();
                app.ui->invoke_search_edited(slint::SharedString(std::string_view(link)));
                app.ui->global<LinkHint>().invoke_enter();
                wait_until([] { return tool() && builds_top() && tool()->ready(); }, [this, link] {
                    hide_window(builds_top());
                    log << "from the main search: " << (tool()->link() == link ? "the same link" : "ANOTHER LINK") << "\n";
                    settle("from-search.png");
                });
            },
            [this] {
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                example("light.png");
            },
            [this] {
                tool()->change(true);
                click_place({Place::Kind::Skill, 1, false});
                settle("light-change.png");
            },
            [this] {
                tool()->watch();
                wait_until([] { return skill_preview_top() != nullptr; }, [this] {
                    hide_window(skill_preview_top());
                    const auto until = Clock::now() + milliseconds(15000);
                    wait_until([until] { return Clock::now() > until; }, [this] { shoot("watch.png", skill_preview_top()); });
                });
            },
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

    static Tool* tool() { return build_tool(); }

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
    static void hide_window(HWND w) {
        SetWindowLongPtrW(w, GWL_EXSTYLE, GetWindowLongPtrW(w, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
        SetLayeredWindowAttributes(w, 0, 1, LWA_ALPHA);
        SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    void open() {
        mute_skill_preview();
        // At the right edge of the screens, until it is see-through.
        const int right = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        place_builds_window(right - 12, 40, 1280, 840);
        opened = Clock::now();
        open_builds_window();
        log << "window made in " << ms_since(opened) << " ms\n";
        wait_until([] { return tool() && builds_top(); }, [this] {
            hide_window(builds_top());
            RECT work{};
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
            place_builds_window(work.left + 40, work.top + 40, 1280, 840);
            SetWindowPos(builds_top(), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            wait_until([] { return tool()->ready(); }, [this] {
                log << "names read after " << ms_since(opened) << " ms\n";
                next();
            }, 180000);
        });
    }

    void example(const char* file) {
        tool()->example();
        scroll_builds(0);
        settle(file);
    }
    /// Once no picture is missing.
    void settle(const char* file) {
        wait_until([] { return !tool()->busy() && !tool()->pictures_waiting() && !builds_reading(); }, [this, file] {
            log << file << ": " << tool()->title() << " " << tool()->link() << " \"" << tool()->detail().title << "\" " << tool()->wrong() << tool()->doubt()
                << " (" << builds_pictures() << " pictures, " << ms_since(opened) << " ms)\n";
            shoot(file);
        }, 60000, 15);
    }

    void click_place(const Place& place) {
        for (const Tool::Group& g : tool()->groups())
            for (const Tool::Cell& c : g.cells)
                if (c.place == place) return tool()->click(c);
    }
    void pick_first(const std::string& name) {
        for (const Tool::Choice& c : tool()->choices())
            if (name.empty() ? !c.on && c.value : c.name == name) return tool()->choose(c.value);
    }
    /// A guardian from nothing.
    void make() {
        tool()->start_new(1);
        for (size_t i = 0; i < 3; ++i) {
            tool()->click(tool()->lines()[i].spec);
            const std::vector<Tool::Choice> all = tool()->choices();
            if (all.empty()) break;
            tool()->choose(i == 2 ? all.back().value : all[i].value);
            for (size_t column = 0; column < 3; ++column) tool()->click_trait(i, 3 * column + (i + column) % 3, false);
        }
        for (const bool water : {false, true})
            for (uint8_t slot = 0; slot < 5; ++slot) {
                click_place({Place::Kind::Skill, slot, water});
                const std::vector<Tool::Choice> all = tool()->choices();
                if (all.size() > size_t(slot) + 1) tool()->choose(all[slot].value);
            }
        tool()->pick_weapons();
        pick_first("Greatsword");
        pick_first("Staff");
        log << "made: " << tool()->link() << " " << tool()->doubt() << "\n";
        scroll_builds(0);
        settle("own.png");
    }

    void shoot(const std::string& file, HWND window = builds_top()) {
        const auto until = Clock::now() + milliseconds(900);
        wait_until([until, window] {
            // Under other windows it is not asked to paint by itself.
            RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, [this, file, window] {
            if (!save_window_png(window, (dir / file).string(), {})) log << file << " FAILED\n";
            next();
        }, 60000, 20);
    }
};

std::unique_ptr<BuildsTour> g_tour;

} // namespace

void start_builds_tour(App& app, const std::string& dir) { g_tour = std::make_unique<BuildsTour>(app, dir); }
void stop_builds_tour() { g_tour.reset(); }

} // namespace castlemist::shell
