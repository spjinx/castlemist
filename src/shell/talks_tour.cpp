/// @file
/// @brief CASTLEMIST_SHELL_DIALOGS_TOUR=<dir>: the screenshot tour of Tools > Dialogs (tool_windows.h).
///
/// Opens the window over the open archive, searches a word, a number and the link of a text, picks a
/// kind and a place, shows the locked ones, in dark and light. Each stop writes a PNG into <dir>;
/// dialogs-tour.txt has the counts and times.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/format/chat_link.h"
#include "castlemist/ui/shell_spoken.h"
#include "castlemist/ui/shell_talks.h"
#include "castlemist/ui/theme.h"

#include <chrono>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Tool = cm::TalkTool;

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

class TalksTour {
public:
    TalksTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "dialogs-tour.txt");
        steps = {
            [this] { open(); },
            [this] {
                wait_until([] { return !tool()->busy() && !tool()->groups().empty(); }, [this] {
                    log << "the list after " << ms_since(opened) << " ms (reading took " << tool()->read_ms() << " ms): " << tool()->status() << "\n";
                    for (const cm::TalkGroup& g : tool()->groups()) log << "  " << (g.head ? "-- " : "") << g.label << " " << g.count << "\n";
                    castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Dark);   // of this run only: nothing is saved
                    shoot("first.png");
                });
            },
            [this] { longest(); },
            [this] { search("19516", "number.png"); },
            [this] { search("wardens", "words.png"); },
            [this] { search("zzzz nothing", "nothing.png"); },
            [this] { search("", nullptr); },
            [this] { group("Event", "event.png"); },
            [this] { group("All kinds", nullptr); },
            [this] {
                const auto t = Clock::now();
                tool()->only_readable(false);
                log << "with the locked ones in " << ms_since(t) << " ms: " << tool()->status() << "\n";
                group("Jade", nullptr);
            },
            [this] {
                tool()->pick(static_cast<int>(tool()->row_count()) - 1);
                shoot("locked.png");
            },
            [this] {
                // The link of a text finds who says it; its key stays out of it.
                const uint32_t text = tool()->picked().says.empty() ? 0 : tool()->picked().says.front().text;
                group("All places", nullptr, [this, text] { search(castlemist::chat::encode_id(0x03, text), "link.png"); });
            },
            [this] { search("", nullptr); },
            [this] {
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);
                tool()->only_readable(true);
                search("the", "light.png");
            },
            [this] {
                place(900, 480);
                shoot("small.png");
            },
            [this] {   // the line clicked is there in Spoken lines
                RECT work{};
                SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
                mute_spoken_window();
                place_spoken_window(work.left + 40, work.top + 40, 1180, 760);
                if (!tool()->picked().any) return next();
                tool()->hear(0);
                wait_until([] { return spoken_top() && spoken_tool() && !spoken_tool()->reading() && spoken_tool()->count() > 0; }, [this] {
                    log << "in Spoken lines: " << spoken_tool()->count() << " rows\n";
                    shoot("spoken.png", spoken_top());
                }, 180000);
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

    static Tool* tool() { return talk_tool(); }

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

    void place(int w, int h) {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        place_talks_window(work.left + 40, work.top + 40, w, h);
    }
    /// And, under every other window, drawn whole there and in nobody's way.
    static void see_through(HWND w) {
        SetWindowLongPtrW(w, GWL_EXSTYLE, GetWindowLongPtrW(w, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
        SetLayeredWindowAttributes(w, 0, 1, LWA_ALPHA);
    }
    void open() {
        // At the right edge of the screens, until it is see-through.
        const int right = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        place_talks_window(right - 12, 40, 1180, 760);
        opened = Clock::now();
        open_talks_window();
        wait_until([] { return tool() && talks_top(); }, [this] {
            see_through(talks_top());
            place(1180, 760);
            SetWindowPos(talks_top(), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            next();
        });
    }

    void told(const std::string& what, Clock::time_point t) {
        const Tool::Picked& p = tool()->picked();
        log << what << " in " << ms_since(t) << " ms: " << tool()->status() << "; " << p.title << "; " << p.line << "; " << p.says.size() << " rows\n";
    }
    void search(const std::string& text, const char* file) {
        const auto t = Clock::now();
        talks_search_box(text);
        told("search \"" + text + "\"", t);
        if (file) shoot(file);
        else next();
    }
    void group(const std::string& label, const char* file, std::function<void()> then = {}) {
        const auto t = Clock::now();
        const auto& groups = tool()->groups();
        for (size_t i = 0; i < groups.size(); ++i)
            if (groups[i].label == label) {
                tool()->pick_group(static_cast<int>(i));
                break;
            }
        told(label, t);
        if (then) return then();
        if (file) shoot(file);
        else next();
    }
    /// The one with the most lines to read: how long its rows take, and how they look.
    void longest() {
        int at = 0;
        size_t most = 0;
        for (size_t i = 0; i < tool()->row_count(); ++i) {
            tool()->pick(static_cast<int>(i));
            size_t open = 0;
            for (const auto& s : tool()->picked().says) open += s.why.empty();
            if (open > most) most = open, at = static_cast<int>(i);
        }
        const auto t = Clock::now();
        tool()->pick(at);
        told("the longest", t);
        shoot("longest.png");
    }

    void shoot(const char* file, HWND of = nullptr) {
        const auto until = Clock::now() + milliseconds(900);
        const HWND w = of ? of : talks_top();
        wait_until([until, w] {
            // Under other windows it is not asked to paint by itself.
            RedrawWindow(w, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, [this, file, w] {
            if (!save_window_png(w, (dir / file).string(), {})) log << file << " FAILED\n";
            next();
        }, 60000, 20);
    }
};

std::unique_ptr<TalksTour> g_tour;

} // namespace

void start_talks_tour(App& app, const std::string& dir) { g_tour = std::make_unique<TalksTour>(app, dir); }
void stop_talks_tour() { g_tour.reset(); }

} // namespace castlemist::shell
