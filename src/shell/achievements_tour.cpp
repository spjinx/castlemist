/// @file
/// @brief CASTLEMIST_SHELL_ACHIEVEMENTS_TOUR=<dir>: the screenshot tour of Tools > Achievements
///        (tool_windows.h).
///
/// Opens the window over the open archive and picks one of every kind. Each stop writes a PNG
/// into <dir>; achievements-tour.txt has the counts and times.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_achievements.h"
#include "castlemist/ui/shell_chat_links.h"
#include "castlemist/ui/theme.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Tool = cm::AchievementTool;
using Side = Tool::SideRow::Kind;
using castlemist::achieve::Achievement;
using castlemist::achieve::Thing;

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

class AchievementsTour {
public:
    AchievementsTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "achievements-tour.txt");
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
                    log << "names after " << ms_since(opened) << " ms (reading took " << tool()->times().names << " ms): " << tool()->status() << "\n";
                    next();
                });
            },
            [this] { wait_pictures("first.png"); },
            [this] { side(Side::Group, 0, "group.png"); },
            [this] { search("8660", "steps-achievements.png"); },
            [this] { most("collection.png", [](const Achievement& a) { return things(a, Thing::Kind::Item) + things(a, Thing::Kind::Skin); }); },
            [this] {
                scroll_achievement_details(100);
                wait_pictures("collection-end.png");
            },
            [this] { most("minis.png", [](const Achievement& a) { return things(a, Thing::Kind::Mini); }); },
            [this] { most("rewards.png", [](const Achievement& a) {
                          return size_t{a.title != castlemist::achieve::kNone} + size_t{a.point != castlemist::achieve::kNone} + size_t{bool(a.gift)} + a.tiers.size() / 10;
                      }); },
            [this] { side(Side::Titles, -1, "titles.png", 40); },
            [this] { side(Side::Masteries, -1, "masteries.png", 12); },
            [this] { side(Side::Points, -1, nullptr); },
            [this] {
                int row = 0;
                for (size_t i = 0; i < tool()->row_count() && !row; ++i) {
                    tool()->pick(static_cast<int>(i));
                    if (tool()->picked().can_map) row = static_cast<int>(i);
                }
                pick(row, "point.png");
            },
            [this] {
                tool()->only_loose(true);
                pick(3, "not-in-any-category.png");
            },
            [this] {
                tool()->only_loose(false);
                paste();
            },
            [this] { search("zzzz nothing", "nothing.png"); },
            [this] {
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                search("8660", "light.png");
            },
            [this] { most("light-collection.png", [](const Achievement& a) { return things(a, Thing::Kind::Item) + things(a, Thing::Kind::Skin); }); },
            [this] { side(Side::Masteries, -1, "light-masteries.png", 12); },
            [this] { click_item(); },
            [this] {
                close_achievements_window();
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

    static Tool* tool() { return achievement_tool(); }
    static size_t things(const Achievement& a, Thing::Kind kind) {
        const auto& all = tool()->all()->all->things;
        return static_cast<size_t>(std::ranges::count_if(a.steps, [&](const auto& s) { return !s.things.empty() && all[s.things.front()].kind == kind && all[s.things.front()].icon; }));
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
        place_achievements_window(right_edge(), 40, 1320, 820);   // at the right edge of the screens, until it is see-through
        opened = Clock::now();
        open_achievements_window();
        log << "window made in " << ms_since(opened) << " ms\n";
        wait_until([] { return tool() && achievements_top(); }, [this] {
            hide_under(achievements_top());
            place_achievements_window(work_corner().x, work_corner().y, 1320, 820);
            hide_under(achievements_top());
            next();
        });
    }

    void wait_pictures(const char* file) {
        const auto until = Clock::now() + milliseconds(250);   // the list asks when it is drawn
        wait_until([until] {
            RedrawWindow(achievements_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until && !tool()->pictures_waiting() && !tool()->texts_waiting();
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
        achievements_search_box("");
        tool()->pick_side(kind, which);
        pick(row, file);
    }
    /// The achievement that has the most of something.
    template <class Count>
    void most(const char* file, const Count& count) {
        const auto& list = tool()->all()->all->list;
        const auto best = std::ranges::max_element(list, {}, count);
        achievements_search_box("");
        tool()->show(Tool::Section::Achievements, static_cast<uint32_t>(best - list.begin()));
        log << file << ": " << count(*best) << ", " << tool()->picked().title << ", " << tool()->picked().line << "\n";
        wait_pictures(file);
    }
    void search(const std::string& text, const char* file) {
        tool()->pick_side(Side::All, -1);
        const auto t = Clock::now();
        achievements_search_box(text);
        log << "search \"" << text << "\" in " << ms_since(t) << " ms: " << tool()->status() << "\n";
        pick(0, file);
    }
    /// The link of an item that some achievement asks for.
    void paste() {
        const auto& things = tool()->all()->all->things;
        const auto item = std::ranges::find(things, Thing::Kind::Item, &Thing::kind);
        search(item == things.end() ? std::string() : item->link(), "pasted.png");
    }
    /// A click on an item of a collection opens All chat links with it.
    void click_item() {
        place_chat_links_window(right_edge(), 40, 1200, 760);
        for (const auto& [kind, name] : {std::pair{Thing::Kind::Item, "item"}, std::pair{Thing::Kind::Skin, "skin"}}) {
            const auto& all = *tool()->all()->all;
            const auto best = std::ranges::max_element(all.list, {}, [&, k = kind](const Achievement& a) { return things(a, k); });
            tool()->show(Tool::Section::Achievements, static_cast<uint32_t>(best - all.list.begin()));
            const auto& blocks = tool()->picked().blocks;
            for (size_t b = 0; b < blocks.size(); ++b)
                if (blocks[b].kind == Tool::Block::Kind::Tiles && blocks[b].tiles.size() == best->steps.size()) {
                    log << "click on the " << name << " " << blocks[b].tiles[0].name << " (" << blocks[b].tiles[0].sub << ")\n";
                    tool()->go(b, 0);
                    break;
                }
        }
        wait_until([] { return chat_links_top() && chat_links_tool() && chat_links_tool()->row_count() == 1; }, [this] {
            log << "All chat links shows " << chat_links_tool()->row(0).name << " " << chat_links_tool()->row(0).link << "\n";
            close_chat_links_window();
            next();
        }, 60000);
        if (chat_links_top()) hide_under(chat_links_top());
    }

    void shoot(const char* file) {
        const auto until = Clock::now() + milliseconds(900);
        wait_until([until] {
            // Under other windows it is not asked to paint by itself.
            RedrawWindow(achievements_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, [this, file] {
            if (!save_window_png(achievements_top(), (dir / file).string(), {})) log << file << " FAILED\n";
            next();
        }, 60000, 20);
    }
};

std::unique_ptr<AchievementsTour> g_tour;

} // namespace

void start_achievements_tour(App& app, const std::string& dir) { g_tour = std::make_unique<AchievementsTour>(app, dir); }
void stop_achievements_tour() { g_tour.reset(); }

} // namespace castlemist::shell
