/// @file
/// @brief CASTLEMIST_SHELL_STORIES_TOUR=<dir>: the screenshot tour of Tools > Stories
///        (tool_windows.h).
///
/// Opens the window over the open archive and picks a story and a quest of every kind. Each stop writes
/// a PNG into <dir>; stories-tour.txt has the counts and times.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_stories.h"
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
using Tool = cm::StoryTool;
using Side = Tool::SideRow::Kind;
using castlemist::story::Quest;
using castlemist::story::kNone;

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

class StoriesTour {
public:
    StoriesTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "stories-tour.txt");
        steps = {
            [this] { open(); },
            [this] {
                wait_until([] { return tool()->row_count() > 0; }, [this] {
                    log << "the list after " << ms_since(opened) << " ms (reading took " << tool()->times().list << " ms)\n";
                    next();
                });
            },
            [this] {
                wait_until([] { return !tool()->busy(); }, [this] {
                    log << "texts after " << ms_since(opened) << " ms (reading took " << tool()->times().texts << " ms): " << tool()->status() << "\n";
                    next();
                });
            },
            [this] { wait_pictures("first.png"); },
            [this] { quest(102, "quest.png"); },
            [this] {
                scroll_story_details(60);
                wait_pictures("quest-below.png");
            },
            [this] { side(Side::Season, 3, "season.png", 0); },
            [this] { most("choices.png", [](const Quest& q) { return q.before.size() * 10 + q.next.size(); }); },
            [this] { most("scenes.png", [](const Quest& q) { return count(q, [](const auto& m) { return m.scenes.size(); }); }); },
            [this] { most("cutscenes.png", [](const Quest& q) { return count(q, [](const auto& m) { return m.cutscenes.size(); }); }); },
            [this] { most("letters.png", [](const Quest& q) { return q.letters.size(); }); },
            [this] {
                scroll_story_details(100);
                wait_pictures("letters-end.png");
            },
            [this] { episode(); },
            [this] { side(Side::Loose, -1, "in-no-season.png", 0); },
            [this] { search("lion's arch", "search.png"); },
            [this] { search("zzzz nothing", "nothing.png"); },
            [this] {
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                quest(102, "light.png");
            },
            [this] { most("light-scenes.png", [](const Quest& q) { return count(q, [](const auto& m) { return m.scenes.size(); }); }); },
            [this] { episode("light-story.png"); },
            [this] { spoken(); },
            [this] {
                close_stories_window();
                open();
            },
            [this] {
                wait_until([] { return tool()->row_count() > 0; }, [this] {
                    log << "opened again: the list after " << ms_since(opened) << " ms\n";
                    next();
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

    static Tool* tool() { return story_tool(); }
    /// Of all maps that are the quest's own.
    template <class Of>
    static size_t count(const Quest& q, const Of& of) {
        size_t n = 0;
        for (const uint32_t m : q.own_maps) n += of(tool()->all()->all->maps[m]);
        return n;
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

    /// See-through and under every other window: it is drawn whole there, and in nobody's way.
    static void hide_under(HWND w) {
        SetWindowLongPtrW(w, GWL_EXSTYLE, GetWindowLongPtrW(w, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
        SetLayeredWindowAttributes(w, 0, 1, LWA_ALPHA);
        SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    static int right_edge() { return GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) - 12; }
    static POINT work_corner() {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        return {work.left + 40, work.top + 40};
    }

    void open() {
        place_stories_window(right_edge(), 40, 1320, 820);   // at the right edge of the screens, until it is see-through
        opened = Clock::now();
        open_stories_window();
        log << "window made in " << ms_since(opened) << " ms\n";
        wait_until([] { return tool() && stories_top(); }, [this] {
            hide_under(stories_top());
            place_stories_window(work_corner().x, work_corner().y, 1320, 820);
            hide_under(stories_top());
            next();
        });
    }

    void wait_pictures(const char* file) {
        const auto until = Clock::now() + milliseconds(250);   // the list asks when it is drawn
        wait_until([until] {
            RedrawWindow(stories_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until && !tool()->pictures_waiting();
        }, [this, file] {
            if (file) shoot(file);
            else next();
        }, 60000, 15);
    }

    void pick(int row, const char* file) {
        tool()->pick(std::min(row, static_cast<int>(tool()->row_count()) - 1));
        const Tool::Picked& p = tool()->picked();
        log << (file ? file : "picked") << ": " << tool()->status() << "; " << p.title << ", " << p.line << ", " << p.blocks.size() << " blocks\n";
        wait_pictures(file);
    }
    void side(Side kind, int which, const char* file, int row = 0) {
        stories_search_box("");
        tool()->pick_side(kind, which);
        pick(row, file);
    }
    void quest(uint32_t id, const char* file) {
        stories_search_box("");
        tool()->show_quest(tool()->all()->all->find_quest(id));
        log << file << ": " << tool()->status() << "; " << tool()->picked().title << ", " << tool()->picked().line << "\n";
        wait_pictures(file);
    }
    /// The quest that has the most of something.
    template <class Count>
    void most(const char* file, const Count& of) {
        const auto& list = tool()->all()->all->quests;
        const auto best = std::ranges::max_element(list, {}, of);
        log << of(*best) << " in ";
        quest(best->id, file);
    }
    /// The story with the most cutscenes in a folder of its name.
    void episode(const char* file = "story.png") {
        const auto& by_story = tool()->all()->all->episode_cutscenes;
        stories_search_box("");
        tool()->show_story(static_cast<uint32_t>(std::ranges::max_element(by_story, {}, [](const auto& c) { return c.size(); }) - by_story.begin()));
        log << file << ": " << tool()->status() << "; " << tool()->picked().title << ", " << tool()->picked().line << "\n";
        wait_pictures(file);
    }
    void search(const std::string& text, const char* file) {
        const auto t = Clock::now();
        stories_search_box(text);
        log << "search \"" << text << "\" in " << ms_since(t) << " ms: " << tool()->status() << "\n";
        tool()->step(1);
        wait_pictures(file);
    }
    /// A click on all that is said in a quest opens Spoken lines with it.
    void spoken() {
        mute_spoken_window();
        place_spoken_window(right_edge(), 40, 1200, 760);
        stories_search_box("");
        const auto& list = tool()->all()->all->quests;
        const auto best = std::ranges::max_element(list, {}, [](const Quest& q) { return count(q, [](const auto& m) { return m.scenes.size(); }); });
        tool()->show_quest(static_cast<uint32_t>(best - list.begin()));
        const auto& blocks = tool()->picked().blocks;
        if (!blocks.empty() && blocks.back().kind == Tool::Block::Kind::Rows && blocks.back().tiles.back().go == Tool::Tile::Go::Lines) {
            log << "click on \"" << blocks.back().tiles.back().name << "\"\n";
            tool()->go(blocks.size() - 1, blocks.back().tiles.size() - 1);
        }
        if (spoken_top()) hide_under(spoken_top());
        wait_until([] { return spoken_top() && spoken_tool() && spoken_tool()->count() && !spoken_tool()->query().texts.empty(); }, [this] {
            hide_under(spoken_top());
            place_spoken_window(work_corner().x, work_corner().y, 1210, 770);   // another size: all of it is drawn anew
            log << "Spoken lines shows " << spoken_tool()->counts() << "\n";
            const auto until = Clock::now() + milliseconds(900);
            wait_until([until] {
                RedrawWindow(spoken_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
                return Clock::now() > until;
            }, [this] {
                if (!save_window_png(spoken_top(), (dir / "spoken.png").string(), {})) log << "spoken.png FAILED\n";
                close_spoken_window();
                next();
            }, 60000, 20);
        }, 120000);
    }

    void shoot(const char* file) {
        const auto until = Clock::now() + milliseconds(900);
        wait_until([until] {
            // Under other windows it is not asked to paint by itself.
            RedrawWindow(stories_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, [this, file] {
            if (!save_window_png(stories_top(), (dir / file).string(), {})) log << file << " FAILED\n";
            next();
        }, 60000, 20);
    }
};

std::unique_ptr<StoriesTour> g_tour;

} // namespace

void start_stories_tour(App& app, const std::string& dir) { g_tour = std::make_unique<StoriesTour>(app, dir); }
void stop_stories_tour() { g_tour.reset(); }

} // namespace castlemist::shell
