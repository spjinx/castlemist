/// @file
/// @brief CASTLEMIST_SHELL_ONE_PAGE_TOUR=<dir>: the screenshot tour of Tools > All about it (tool_windows.h).
///
/// Opens the window over the open archive, walks over a page of each kind (each writes a PNG in dark),
/// goes back, searches, opens a page from other windows, and does some again in light.
/// one-page-tour.txt has the times: when a page was there, and when each part came.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_stars.h"
#include "shell_win32.h"

#include "castlemist/ui/favorite_things.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_one_page.h"
#include "castlemist/ui/shell_recipes.h"
#include "castlemist/ui/theme.h"

#include <chrono>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Tool = cm::OnePageTool;

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

class OnePageTour {
public:
    OnePageTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "one-page-tour.txt");
        steps = {
            [this] { open(); },
            [this] { shoot("empty.png"); },
            // The first page of a fresh window: the parts are still to be read.
            [this] { visit("item 30703", "first.png", false); },
            [this] { visit("item 30703", "item.png", true); },
            [this] {
                one_page_scroll(620);
                shoot("item-below.png");
            },
            [this] { visit("skin 4678", "skin.png", true); },
            [this] { visit("skill 9168", "skill.png", true); },
            [this] { visit("npc 14562", "creature.png", true); },
            [this] { visit("mini 1", "mini.png", true); },
            [this] { visit("outfit 1", "outfit.png", true); },
            [this] { visit("achievement 101", "achievement.png", true); },
            [this] { visit("recipe 6000", "recipe.png", true); },
            [this] { visit("map 15", "map.png", true); },
            [this] { visit("file 1677045", "file.png", true); },
            [this] {
                tool()->back();
                wait_page("back.png", true);
            },
            [this] { search("sunrise", "search.png"); },
            [this] { search("[&AgHvdwAA]", "search-link.png"); },
            [this] {
                tool()->enter();
                wait_page("entered.png", true);
            },
            // From other places: the button beside a star, and a chat link in the main search.
            [this] {
                open_recipes_window();
                wait_until([] { return recipe_tool() && !recipe_tool()->busy() && recipes_top(); }, [this] {
                    recipe_tool()->show_favorite(cm::favorite::kRecipe, 6074);
                    shoot_window(recipes_top, "recipes-window.png");
                }, 60000);
            },
            [this] {
                asked = Clock::now();
                open_page_of(recipe_tool()->picked_thing());
                close_recipes_window();
                wait_page("from-recipes.png", true);
            },
            [this] {
                const slint::SharedString link("[&BtAjAAA=]");
                app.ui->set_search_text(link);
                app.ui->invoke_search_edited(link);
                shoot_window([] { return main_top; }, "main-search.png");
            },
            [this] {
                asked = Clock::now();
                app.ui->global<LinkHint>().invoke_about();
                const auto until = Clock::now() + milliseconds(300);   // the click is done on the next turn
                wait_until([until] { return Clock::now() > until; }, [this] {
                    app.ui->set_search_text("");
                    app.ui->invoke_search_edited("");
                    wait_page("from-main-search.png", true);
                });
            },
            [this] {
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                visit("item 30703", "light-item.png", true);
            },
            [this] { visit("skill 9168", "light-skill.png", true); },
            [this] { visit("npc 14562", "light-creature.png", true); },
            [this] { search("dragon", "light-search.png"); },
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
    Clock::time_point asked;

    static Tool* tool() { return one_page_tool(); }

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
        place_one_page_window(right - 12, 40, 1240, 820);
        asked = Clock::now();
        open_one_page_window();
        log << "window made in " << ms_since(asked) << " ms\n";
        wait_until([] { return tool() && one_page_top() && tool()->surface(); }, [this] {
            // See-through and under every other window: it is drawn whole there, and in nobody's way.
            const HWND w = one_page_top();
            SetWindowLongPtrW(w, GWL_EXSTYLE, GetWindowLongPtrW(w, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
            SetLayeredWindowAttributes(w, 0, 1, LWA_ALPHA);
            RECT work{};
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
            place_one_page_window(work.left + 40, work.top + 40, 1240, 820);
            SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            next();
        });
    }

    /// @p what: "skill 9168". @p whole: once everything is read, else as soon as the page is there.
    void visit(const std::string& what, const char* file, bool whole) {
        const size_t gap = what.find(' ');
        asked = Clock::now();
        tool()->go({what.substr(0, gap), std::stoll(what.substr(gap + 1))});
        wait_page(file, whole);
    }
    void wait_page(const char* file, bool whole) {
        wait_until([whole] { return tool()->has_page() && (!whole || (tool()->complete() && !tool()->busy())); }, [this, file, whole] {
            const cm::OnePage& p = tool()->page();
            log << p.thing.kind << " " << p.thing.id << ", " << p.title << (whole ? ": all after " : ": there after ") << ms_since(asked) << " ms (" << tool()->times() << "), "
                << p.sections.size() << " sections, " << tool()->lines().size() << " lines" << (tool()->has_view() ? ", 3D" : "") << (tool()->large() ? ", picture" : "") << " "
                << tool()->view_text() << "\n";
            shoot(file);
        }, 240000);
    }
    void search(const std::string& text, const char* file) {
        asked = Clock::now();
        one_page_search_box(text);
        wait_until([] { return !tool()->searching(); }, [this, text, file] {
            log << "search \"" << text << "\": " << tool()->found().size() << " in " << ms_since(asked) << " ms\n";
            shoot(file);
        });
    }
    static inline HWND main_top = nullptr;
    void shoot_window(HWND (*window)(), const char* file) {
        main_top = app.top;
        const auto until = Clock::now() + milliseconds(1500);
        wait_until([until] { return Clock::now() > until; }, [this, window, file] {
            if (!save_window_png(window(), (dir / file).string(), {})) log << file << " FAILED\n";
            next();
        }, 60000, 20);
    }
    void shoot(const std::string& file) {
        const auto until = Clock::now() + milliseconds(900);
        wait_until([until] {
            // Under other windows it is not asked to paint by itself.
            RedrawWindow(one_page_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, [this, file] {
            Overlay view;
            view.bmp_path = (dir / "view.bmp").string();
            std::vector<Overlay> overlays;
            if (tool()->has_view() && tool()->surface()->save_frame(view.bmp_path, view.screen)) overlays.push_back(view);
            if (!save_window_png(one_page_top(), (dir / file).string(), overlays)) log << file << " FAILED\n";
            std::error_code ec;
            std::filesystem::remove(view.bmp_path, ec);
            next();
        }, 60000, 20);
    }
};

std::unique_ptr<OnePageTour> g_tour;

} // namespace

void start_one_page_tour(App& app, const std::string& dir) { g_tour = std::make_unique<OnePageTour>(app, dir); }
void stop_one_page_tour() { g_tour.reset(); }

} // namespace castlemist::shell
