/// @file
/// @brief CASTLEMIST_SHELL_SPOKEN_TOUR=<dir>: the screenshot tour of Tools > Spoken lines
///        (tool_windows.h).
///
/// Opens the window over the open archive, waits for each part of the reading, then searches,
/// filters, scrolls and "plays" (every sound is made silent first). Each stop writes a PNG into <dir>;
/// spoken-tour.txt has the counts and the times.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_npc.h"
#include "castlemist/ui/shell_spoken.h"
#include "castlemist/ui/theme.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Tool = cm::SpokenTool;
using Query = cm::SpokenQuery;

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

// Processor time of this thread so far.
double cpu_ms() {
    FILETIME made{}, ended{}, kernel{}, user{};
    GetThreadTimes(GetCurrentThread(), &made, &ended, &kernel, &user);
    const auto ms = [](FILETIME t) { return static_cast<double>((static_cast<uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime) / 1e4; };
    return ms(kernel) + ms(user);
}

class SpokenTour {
public:
    SpokenTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "spoken-tour.txt");
        steps = {
            [this] { open([this] { next(); }); },
            [this] { wait_until([] { return tool()->count() > 0; }, [this] { stop("reading.png", "the list is there"); }); },
            [this] { wait_until([] { return !tool()->reading(); }, [this] { stop("all.png", "all is read"); }, 180000); },
            [this] { scroll(0); },
            [this] {   // the same with few lines: the list's length must not matter
                spoken_boxes(Ask{.text = true});
                scroll(0);
            },
            [this] {
                spoken_boxes(Query{});
                next();
            },
            [this] { search({.words = "dragon"}, "search.png"); },
            [this] { search({.words = "\"the dragon\""}, "phrase.png"); },
            [this] { search({.text = true, .plays_ = true}, "plays.png", true); },
            [this] { search({.who = "queen"}, "who.png"); },
            [this] { search({.race = 1, .sex = 1}, "charr-female.png"); },
            [this] { locked(); },
            [this] { search({.words = "zzzz nothing says this"}, "nothing.png"); },
            [this] {
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                search({.text = true, .plays_ = true}, "light-plays.png", true);
            },
            [this] { search({}, "light-all.png"); },
            [this] { again(); },
            [this] { npc(); },
        };
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] { next(); }, 180000);
    }

private:
    // A search in the order the steps above give its parts.
    struct Ask {
        std::string words, who;
        int race = -1, sex = -1;
        bool text = false, plays_ = false;
        operator Query() const {
            Query q;
            q.words = words;
            q.who = who;
            q.race = race;
            q.sex = sex;
            q.text = text;
            q.plays = plays_;
            return q;
        }
    };
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::function<void()>> steps;
    size_t at = 0;
    slint::Timer timer;
    Clock::time_point opened;
    double scroll_from = 0;

    static Tool* tool() { return spoken_tool(); }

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

    void open(std::function<void()> then) {
        mute_spoken_window();
        // At the right edge of the screens, until it is see-through.
        const int right = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        place_spoken_window(right - 12, 40, 1240, 760);
        opened = Clock::now();
        open_spoken_window();
        log << "window made in " << ms_since(opened) << " ms\n";
        wait_until([] { return tool() && spoken_top(); }, [then] {
            // See-through and under every other window: it is drawn whole there, and in nobody's way.
            const HWND w = spoken_top();
            SetWindowLongPtrW(w, GWL_EXSTYLE, GetWindowLongPtrW(w, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
            SetLayeredWindowAttributes(w, 0, 1, LWA_ALPHA);
            RECT work{};
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
            place_spoken_window(work.left + 40, work.top + 40, 1240, 760);
            SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            then();
        });
    }

    static std::string times() {
        const Tool::Times& t = tool()->times();
        const auto n = [](double ms) { return std::to_string(static_cast<int>(ms)); };
        return " (open " + n(t.open) + ", cutscenes " + n(t.scenes) + ", cache " + n(t.facts) + ", texts " + n(t.texts) + " ms)";
    }
    void stop(const char* file, const char* what) {
        log << what << " " << ms_since(opened) << " ms after the click: " << tool()->counts() << times() << "\n";
        shoot(file);
    }

    // Draws the window @p kRuns times where it is, then once at each of as many places down the whole
    // list: what a picture costs this thread.
    void scroll(int run) {
        constexpr int kRuns = 100;
        if (run % kRuns == 0) {
            if (run) log << (run == kRuns ? std::string("drawn in place") : "drawn at another place of " + std::to_string(tool()->count()) + " lines") << ": " << (cpu_ms() - scroll_from) / kRuns << " ms each\n";
            scroll_from = cpu_ms();
        }
        if (run == 2 * kRuns) {
            spoken_scroll(0);
            return next();
        }
        if (run >= kRuns) spoken_scroll(static_cast<float>(run - kRuns + 1) / kRuns);
        RedrawWindow(spoken_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        const auto until = Clock::now() + milliseconds(25);
        wait_until([until] { return Clock::now() > until; }, [this, run] { scroll(run + 1); }, 60000, 25);
    }

    void search(const Ask& ask, const char* file, bool play = false) {
        const auto t = Clock::now();
        spoken_boxes(ask);
        const double took = ms_since(t);
        log << file << ": searched in " << took << " ms: " << tool()->counts() << "\n";
        if (!play) {
            tool()->pick(tool()->count() ? 0 : -1);
            return shoot(file);
        }
        const auto asked = Clock::now();
        const size_t n = tool()->count();
        if (!n) return shoot(file);
        // The first line with a known speaker, else the first.
        int row = 0;
        for (int i = 0; i < static_cast<int>(std::min<size_t>(n, 20)) && !tool()->row(row).known; ++i)
            if (tool()->row(i).known) row = i;
        tool()->play(row);
        wait_until([] { return castlemist::snd::is_playing() || tool()->playing_at() < 0; }, [this, asked, file] {
            log << "  " << (tool()->playing_at() < 0 ? "did not play: " + tool()->status() : "plays after " + std::to_string(ms_since(asked)) + " ms") << "\n";
            shoot(file);
        }, 10000);
    }

    // A line whose voice file is encrypted, clicked.
    void locked() {
        spoken_boxes(Query{});
        for (int i = 0; i < static_cast<int>(tool()->count()); ++i)
            if (tool()->row(i).state == cm::PackVoice::Locked) {
                tool()->play(i);
                log << "locked line clicked: " << tool()->status() << "\n";
                return shoot("locked.png");
            }
        next();
    }

    // The second time it opens from its cache.
    void again() {
        close_spoken_window();
        open([this] {
            wait_until([] { return tool()->count() > 0; }, [this] {
                log << "opened again: the list after " << ms_since(opened) << " ms";
                wait_until([] { return !tool()->reading(); }, [this] {
                    log << ", all after " << ms_since(opened) << " ms: " << tool()->counts() << times() << "\n";
                    next();
                }, 180000);
            });
        });
    }

    // The speaker of a line in the NPC catalogue, which is built first where there is none yet.
    void npc() {
        int row = -1;
        for (int i = 0; i < static_cast<int>(tool()->count()) && row < 0; ++i)
            if (tool()->list().fact(tool()->found()[static_cast<size_t>(i)]).npc) row = i;
        if (row < 0) return next();
        tool()->pick(row);
        const auto asked = Clock::now();
        const std::string who = tool()->detail().who, wanted = tool()->detail().npc;
        spoken_show_npc();
        wait_until([] { return npc_tool() && !npc_tool()->busy() && !npc_tool()->reading() && !npc_tool()->groups().empty(); }, [this, asked, who, wanted] {
            const cm::NpcTool* t = npc_tool();
            log << "NPC catalogue after " << ms_since(asked) << " ms, searched for " << wanted << " (" << who << "): " << (t ? t->groups().size() : 0)
                << " creatures, picked NPC " << (t && t->current() ? t->current()->id : 0) << "\n";
            // Whether the button leads somewhere: the lines of other NPCs, each asked the same way.
            int asks = 0, none = 0;
            const cm::SpokenList& list = tool()->list();
            uint32_t last = 0;
            for (uint32_t i = 0; t && i < list.size() && asks < 500; i += 97) {
                if (!list.fact(i).npc || list.fact(i).npc == last) continue;
                last = list.fact(i).npc;
                tool()->pick(static_cast<int>(list.place(i)));
                npc_tool()->set_filter(tool()->detail().npc);
                ++asks;
                none += t->groups().empty() || !t->current();
            }
            log << "  " << asks << " more lines asked for, " << none << " without an NPC in the catalogue\n";
            if (t) npc_tool()->set_filter(wanted);
            if (!npc_top() || !save_window_png(npc_top(), (dir / "npc.png").string(), {})) log << "npc.png FAILED\n";
            next();
        }, 600000);
    }

    void shoot(const char* file) {
        const auto until = Clock::now() + milliseconds(900);
        wait_until([until] {
            // Under other windows it is not asked to paint by itself.
            RedrawWindow(spoken_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, [this, file] {
            if (!save_window_png(spoken_top(), (dir / file).string(), {})) log << file << " FAILED\n";
            next();
        }, 60000, 20);
    }
};

std::unique_ptr<SpokenTour> g_tour;

} // namespace

void start_spoken_tour(App& app, const std::string& dir) { g_tour = std::make_unique<SpokenTour>(app, dir); }
void stop_spoken_tour() { g_tour.reset(); }

} // namespace castlemist::shell
