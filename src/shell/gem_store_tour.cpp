/// @file
/// @brief CASTLEMIST_SHELL_GEM_STORE_TOUR=<dir>: the screenshot tour of Tools > Gem Store
///        (tool_windows.h).
///
/// Opens the window over the open archive and picks one of every kind. Each stop writes a PNG
/// into <dir>; gem-store-tour.txt has the counts and times.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/char_creator.h"
#include "castlemist/ui/shell_collectibles.h"
#include "castlemist/ui/shell_gem_store.h"
#include "castlemist/ui/theme.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Tool = cm::GemStoreTool;
using castlemist::gems::Group;

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

class GemStoreTour {
public:
    GemStoreTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "gem-store-tour.txt");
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
            [this] {
                wait_until([] { return !tool()->models_waiting(); }, [this] {
                    log << "models after " << ms_since(opened) << " ms (reading took " << tool()->times().models << " ms)\n";
                    for (const Tool::SideRow& r : tool()->side()) log << "  " << r.label << " " << r.count << "\n";
                    next();
                });
            },
            [this] { wait_pictures("first.png"); },
            [this] { item(80725, "glider.png"); },
            [this] { item(89104, "helm.png"); },
            [this] { item(63909, "armor-box.png"); },
            [this] { item(98914, "mount-licence.png"); },
            [this] {
                scroll_gem_store_details(100);
                wait_pictures("mount-licence-end.png");
            },
            [this] { item(103707, "outfit.png"); },
            [this] { largest_package("package.png"); },
            [this] {
                const auto& blocks = tool()->picked().blocks;
                for (size_t b = 0; b < blocks.size(); ++b)
                    if (!blocks[b].tiles.empty()) {
                        tool()->go(b, 0);
                        break;
                    }
                log << "a click on its first thing shows " << tool()->picked().title << "\n";
                wait_pictures("part.png");
            },
            [this] { group(Group::Weapons, "weapons.png", 3); },
            [this] { group(Group::Tools, "tools.png", 5); },
            [this] { group(Group::Minis, "minis.png", 9); },
            [this] { group(Group::Stories, "stories.png"); },
            [this] { group(Group::Upgrades, "upgrades.png"); },
            [this] { search("raven", "search.png"); },
            [this] { search("zzzz nothing", "nothing.png"); },
            [this] {
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                item(80725, "light-glider.png");
            },
            [this] { largest_package("light-package.png"); },
            [this] { item(98914, "light-mount-licence.png"); },
            [this] { collectible(); },
            [this] { wear(); },
            [this] {
                close_gem_store_window();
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

    static Tool* tool() { return gem_store_tool(); }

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
        place_gem_store_window(right_edge(), 40, 1320, 820);   // at the right edge of the screens, until it is see-through
        opened = Clock::now();
        open_gem_store_window();
        log << "window made in " << ms_since(opened) << " ms\n";
        wait_until([] { return tool() && gem_store_top(); }, [this] {
            hide_under(gem_store_top());
            place_gem_store_window(work_corner().x, work_corner().y, 1320, 820);
            hide_under(gem_store_top());
            next();
        });
    }

    void wait_pictures(const char* file) {
        const auto until = Clock::now() + milliseconds(250);   // the list asks when it is drawn
        wait_until([until] {
            RedrawWindow(gem_store_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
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
    void group(Group which, const char* file, int row = 0) {
        gem_store_search_box("");
        tool()->pick_side(static_cast<int>(which));
        pick(row, file);
    }
    void show(uint32_t offer, const char* file) {
        gem_store_search_box("");
        tool()->show({false, offer});
        const Tool::Picked& p = tool()->picked();
        log << file << ": " << tool()->status() << "; " << p.title << ", " << p.line << ", " << p.blocks.size() << " blocks, model " << p.model << "\n";
        wait_pictures(file);
    }
    void item(uint32_t id, const char* file) {
        const uint32_t at = tool()->all()->all->find_item(id);
        if (at != castlemist::gems::kNone) return show(at, file);
        log << file << ": no item " << id << "\n";
        next();
    }
    void largest_package(const char* file) {
        const auto& offers = tool()->all()->all->offers;
        show(static_cast<uint32_t>(std::ranges::max_element(offers, {}, [](const auto& o) { return o.parts.size(); }) - offers.begin()), file);
    }
    void search(const std::string& text, const char* file) {
        tool()->pick_side(-1);
        const auto t = Clock::now();
        gem_store_search_box(text);
        log << "search \"" << text << "\" in " << ms_since(t) << " ms: " << tool()->status() << "\n";
        pick(0, file);
    }
    /// The button to Collectibles finds the glider there.
    void collectible() {
        place_collectibles_window(right_edge(), 40, 1200, 760);
        tool()->show({false, tool()->all()->all->find_item(80725)});
        tool()->open_collectible();
        wait_until([] { return collectibles_top() && collectible_tool() && collectible_tool()->row_count() == 1 && !collectible_tool()->row(0).name.empty(); }, [this] {
            log << "Collectibles shows " << collectible_tool()->row(0).name << ", " << collectible_tool()->row(0).number << "\n";
            close_collectibles_window();
            next();
        });
        if (collectibles_top()) hide_under(collectibles_top());
    }
    /// The button to Character Creation puts the six pieces on.
    void wear() {
        tool()->show({false, tool()->all()->all->find_item(63909)});
        tool()->wear();
        wait_until([] { return char_tool() && char_top(); }, [this] {
            place_tool_window(char_top(), work_corner().x, work_corner().y, 1080, 720);
            hide_under(char_top());
            const auto from = Clock::now() + milliseconds(1500);
            wait_until([from] { return Clock::now() > from && char_tool()->live() && !char_tool()->building() && !char_tool()->changing(); }, [this] {
                Overlay view;   // the 3D pane is no part of the window's own picture
                view.bmp_path = (dir / "view.bmp").string();
                std::vector<Overlay> panes;
                if (char_tool()->save_frame(view.bmp_path, view.screen)) panes.push_back(view);
                if (!save_window_png(char_top(), (dir / "worn.png").string(), panes)) log << "worn.png FAILED\n";
                std::error_code ec;
                std::filesystem::remove(dir / "view.bmp", ec);
                next();
            }, 180000, 20);
        });
    }

    void shoot(const char* file) {
        const auto until = Clock::now() + milliseconds(900);
        wait_until([until] {
            // Under other windows it is not asked to paint by itself.
            RedrawWindow(gem_store_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, [this, file] {
            if (!save_window_png(gem_store_top(), (dir / file).string(), {})) log << file << " FAILED\n";
            next();
        }, 60000, 20);
    }
};

std::unique_ptr<GemStoreTour> g_tour;

} // namespace

void start_gem_store_tour(App& app, const std::string& dir) { g_tour = std::make_unique<GemStoreTour>(app, dir); }
void stop_gem_store_tour() { g_tour.reset(); }

} // namespace castlemist::shell
