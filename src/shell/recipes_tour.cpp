/// @file
/// @brief CASTLEMIST_SHELL_RECIPES_TOUR=<dir>: the screenshot tour of Tools > Recipes
///        (tool_windows.h).
///
/// Opens the window over the open archive and shows a gift, its raw materials, a dish, what an ore
/// goes into, a pasted link and a craft, in the dark and in the light theme. Each stop writes a PNG
/// into <dir>; recipes-tour.txt has the counts and times.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_recipes.h"
#include "castlemist/ui/theme.h"

#include <chrono>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Tool = cm::RecipeTool;
using Kind = castlemist::recipes::Kind;

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

class RecipesTour {
public:
    RecipesTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "recipes-tour.txt");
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
                    for (const Tool::SideRow& s : tool()->side()) log << "  " << s.label << " " << s.count << "\n";
                    next();
                });
            },
            [this] { shoot("first.png"); },
        };
        for (const bool light : {false, true}) {
            const std::string end = light ? "-light.png" : "-dark.png";
            if (light) steps.push_back([this] {
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                next();
            });
            steps.push_back([this, end] {
                tool()->pick_side(cm::RecipeQuery::kEvery);
                search("gift of metal");
                recipe(6074);
                tool()->open_all();
                shoot("gift" + end);
            });
            steps.push_back([this, end] {
                tool()->set_raw(true);
                shoot("gift-raw" + end);
            });
            steps.push_back([this, end] {
                tool()->set_raw(false);
                tool()->pick_side(1);
                search("pie");
                recipe(2902);
                tool()->open_all();
                shoot("cooking" + end);
            });
            steps.push_back([this, end] {
                tool()->pick_side(cm::RecipeQuery::kRaw);
                search("ore");
                tool()->show({Kind::Item, 19697});
                shoot("used-in" + end);
            });
        }
        steps.push_back([this] {
            search("");
            tool()->pick_side(cm::RecipeQuery::kEvery);
            search(castlemist::chat::encode_id(castlemist::chat::link_kinds()[castlemist::chat::kItemLinks].header, 19684));
            shoot("link.png");   // a mithril ingot: made, and used
        });
        steps.push_back([this] {
            search("");
            tool()->pick_side(static_cast<int>(castlemist::recipes::kCrafts) - 1);
            tool()->pick(0);
            shoot("homestead.png");
        });
        steps.push_back([this] {
            search("");
            tool()->pick_side(cm::RecipeQuery::kEvery);
            tool()->mark_extra(true);   // asks the web API for its list, as a click on the box does
            wait_until([] { return tool()->status().find("extra") != std::string::npos; }, [this] {
                tool()->pick(0);
                shoot("extra.png");
            });
        });
        steps.push_back([this] {
            tool()->mark_extra(false);
            search("zzzz nothing");
            shoot("nothing.png");
        });
        // A sword has a model once the content map is there.
        steps.push_back([this] {
            tool()->pick_side(7);
            search("iron sword");
            tool()->pick(0);
            const auto t = Clock::now();
            wait_until([] { return tool()->picked().can_model; }, [this, t] {
                log << tool()->picked().title << ": its model after " << ms_since(t) << " ms\n";
                shoot("model.png");
            }, 600000);
        });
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

    static Tool* tool() { return recipe_tool(); }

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
        place_recipes_window(right - 12, 40, 1280, 800);
        opened = Clock::now();
        open_recipes_window();
        log << "window made in " << ms_since(opened) << " ms\n";
        wait_until([] { return tool() && recipes_top(); }, [this] {
            // See-through and under every other window: it is drawn whole there, and in nobody's way.
            const HWND w = recipes_top();
            SetWindowLongPtrW(w, GWL_EXSTYLE, GetWindowLongPtrW(w, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
            SetLayeredWindowAttributes(w, 0, 1, LWA_ALPHA);
            RECT work{};
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
            place_recipes_window(work.left + 40, work.top + 40, 1280, 800);
            SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            next();
        });
    }

    void search(const std::string& text) {
        const auto t = Clock::now();
        recipes_search_box(text);
        log << "search \"" << text << "\" in " << ms_since(t) << " ms: " << tool()->status() << "\n";
    }
    /// Picks the row of recipe @p id.
    void recipe(uint32_t id) {
        const int place = tool()->all()->all->find(id);
        for (size_t i = 0; i < tool()->row_count(); ++i)
            if (static_cast<int>(tool()->hit(i).at) == place) return tool()->pick(static_cast<int>(i));
        log << "recipe " << id << " is not in the list\n";
    }

    void shoot(const std::string& file) {
        const auto until = Clock::now() + milliseconds(900);
        wait_until([until] {
            // Under other windows it is not asked to paint by itself.
            RedrawWindow(recipes_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until && !tool()->pictures_waiting();
        }, [this, file] {
            const Tool::Picked& p = tool()->picked();
            log << file << ": " << tool()->status() << "; " << p.title << ", " << p.line << ", " << p.learned << " " << tool()->line_count() << " lines\n";
            if (!save_window_png(recipes_top(), (dir / file).string(), {})) log << file << " FAILED\n";
            next();
        }, 60000, 20);
    }
};

std::unique_ptr<RecipesTour> g_tour;

} // namespace

void start_recipes_tour(App& app, const std::string& dir) { g_tour = std::make_unique<RecipesTour>(app, dir); }
void stop_recipes_tour() { g_tour.reset(); }

} // namespace castlemist::shell
