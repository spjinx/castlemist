/// @file
/// @brief CASTLEMIST_SHELL_UNUSED_TOUR=<dir>: the screenshot tour of Tools > Files nothing uses
///        (tool_windows.h).
///
/// Opens the window over the open archive and index. Without a kept result it takes the button,
/// the pass under way, a cancel, and then the whole pass; then the list, a model with its files
/// unfolded, a picture, a sound, a search and the light theme. Each stop writes a PNG into <dir>;
/// unused-tour.txt has the counts and the times.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_unused.h"
#include "castlemist/ui/theme.h"

#include <chrono>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Tool = cm::UnusedTool;
using Group = castlemist::extract::UnusedGroup;

long long since(Clock::time_point t) { return std::chrono::duration_cast<milliseconds>(Clock::now() - t).count(); }

class UnusedTour {
public:
    UnusedTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "unused-tour.txt");
        steps = {
            [this] { open(); },
            [this] { pass(); },
            [this] { shoot("everything.png"); },
            [this] { group(Group::Models, "models.png", true); },
            [this] { group(Group::Pictures, "pictures.png"); },
            [this] { group(Group::Sounds, "sounds.png", true); },
            [this] { group(Group::Effects, "effects.png"); },
            [this] { group(Group::Texts, "texts.png"); },
            [this] {
                tool()->pick_group(cm::kAllGroups);
                tool()->filter_files("bink");
                settled([this] {
                    tool()->pick(0);
                    shoot("search.png");
                });
            },
            [this] {
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                tool()->filter_files("");
                settled([this] { group(Group::Models, "light.png", true); });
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

    static Tool* tool() { return unused_tool(); }

    void next() {
        log.flush();
        if (at < steps.size()) return steps[at++]();
        log << "done\n";
        log.close();
        cm::request_close();
    }
    void wait_until(std::function<bool()> cond, std::function<void()> then, int budget_ms = 60000, int every_ms = 20) {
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
        wait_until([] { return !tool()->busy(); }, std::move(then), 1200000);
    }

    void open() {
        // At the right edge of the screens, until it is see-through.
        const int right = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        place_unused_window(right - 12, 40, 1240, 760);
        const auto started = Clock::now();
        open_unused_window();
        wait_until([] { return tool() && unused_top() && !tool()->busy(); }, [this, started] {
            log << "window after " << since(started) << " ms\n";
            // See-through and under every other window: it is drawn whole there, and in nobody's way.
            const HWND w = unused_top();
            SetWindowLongPtrW(w, GWL_EXSTYLE, GetWindowLongPtrW(w, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
            SetLayeredWindowAttributes(w, 0, 1, LWA_ALPHA);
            RECT work{};
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
            place_unused_window(work.left + 40, work.top + 40, 1240, 760);
            SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            next();
        });
    }

    // Without a kept result: the button, the pass and its cancel, then all of it.
    void pass() {
        if (tool()->state() != Tool::State::Ask) return next();
        shoot("start.png", [this] {
            tool()->scan();
            wait_until([] { return tool()->progress() > 0.1f; }, [this] { shoot("reading.png", [this] { cancel_and_all(); }); }, 300000);
        });
    }
    void cancel_and_all() {
        const auto stopped = Clock::now();
        tool()->cancel();
        log << "cancelled: state " << static_cast<int>(tool()->state()) << " after " << since(stopped) << " ms\n";
        tool()->scan();
        const auto started = Clock::now();
        settled([this, started] {
            log << "whole pass with its list: " << since(started) << " ms\n";
            next();
        });
    }

    void group(Group g, const char* file, bool unfold = false) {
        tool()->pick_group(static_cast<int>(g));
        settled([this, file, unfold] {
            log << file << ": " << tool()->files_line() << "\n";
            int row = 0;
            for (size_t i = 0; unfold && i < tool()->row_count() && i < 8; ++i) {
                if (!tool()->row(i).can_unfold) continue;
                row = static_cast<int>(i);
                if (!tool()->row(i).unfolded) tool()->unfold(i);
                break;
            }
            tool()->pick(row);
            shoot(file);
        });
    }

    void shoot(const char* file, std::function<void()> then = {}) {
        const auto started = Clock::now();
        wait_until([started] {
            // Under other windows it is not asked to paint by itself.
            RedrawWindow(unused_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            // The small pictures come one after another.
            return since(started) > 4000 && tool()->picked().state != Tool::PictureState::Loading;
        }, [this, file, then] {
            const Tool::Picked& p = tool()->picked();
            const bool ok = save_window_png(unused_top(), (dir / file).string(), {});
            log << file << (ok ? "" : " FAILED") << " | " << tool()->status() << " | " << p.title << " | " << p.line << " | " << p.note << " | "
                << p.caption << "\n";
            if (then) then();
            else next();
        });
    }
};

std::unique_ptr<UnusedTour> g_tour;

} // namespace

void start_unused_tour(App& app, const std::string& dir) { g_tour = std::make_unique<UnusedTour>(app, dir); }
void stop_unused_tour() { g_tour.reset(); }

} // namespace castlemist::shell
