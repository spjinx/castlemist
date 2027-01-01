/// @file
/// @brief CASTLEMIST_SHELL_FAVORITES_TOUR=<dir>: the screenshot tour of the star, the Favorites
///        branch and Tools > Favorites (tool_windows.h).
///
/// It stars files and makes collections, so it runs only with a favorites file of its own:
/// CASTLEMIST_KEY_DIR must point to a scratch folder. Each stop writes a PNG into <dir>;
/// favorites-tour.txt has the counts and times.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_stars.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_collectibles.h"
#include "castlemist/ui/shell_favorites.h"
#include "castlemist/ui/theme.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using castlemist::character::kFavoritesList;
using Tool = cm::FavoritesTool;

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

class FavoritesTour {
public:
    FavoritesTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "favorites-tour.txt");
        const char* own = std::getenv("CASTLEMIST_KEY_DIR");
        if (!own || !*own) {
            log << "CASTLEMIST_KEY_DIR is not set: this tour does not touch your own favorites\n";
            steps = {};
        } else {
            steps = {
                [this] { branch("empty-branch.png"); },
                [this] { pick_files(); },
                [this] { star_them(); },
                [this] { rows(); },
                [this] { branch("branch.png"); },
                [this] { main_search(); },
                [this] { collections(); },
                [this] { open(); },
                [this] { window(kFavoritesList, 0, "window.png"); },
                [this] { window(kFavoritesList, gone_row(), "gone.png"); },
                [this] { window(dragons, 1, "collection.png"); },
                [this] { rename(); },
                [this] { share(); },
                [this] { no_things(); },
                [this] { mini(); },
                [this] {
                    castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                    after(700, [this] { window(dragons, 0, "light-window.png"); });
                },
                [this] {
                    tool()->pick_list(kFavoritesList);
                    branch("light-branch.png");
                },
            };
        }
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] { next(); }, 180000);
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::function<void()>> steps;
    size_t at = 0;
    slint::Timer timer;
    std::vector<uint32_t> bases;
    std::string dragons, house;

    static Tool* tool() { return favorites_tool(); }
    static int gone_row() {
        for (size_t i = 0; i < tool()->row_count(); ++i)
            if (tool()->row(i).gone) return static_cast<int>(i);
        return 0;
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
    void after(int ms, std::function<void()> then) {
        const auto until = Clock::now() + milliseconds(ms);
        wait_until([until] { return Clock::now() > until; }, std::move(then));
    }

    /// See-through and under every other window: it is drawn whole there, and in nobody's way.
    static void hide_under(HWND w) {
        SetWindowLongPtrW(w, GWL_EXSTYLE, GetWindowLongPtrW(w, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
        SetLayeredWindowAttributes(w, 0, 1, LWA_ALPHA);
        SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    static POINT work_corner() {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        return {work.left + 40, work.top + 40};
    }

    void shoot(HWND w, const char* file, std::function<bool()> ready = {}) {
        const auto until = Clock::now() + milliseconds(900);
        wait_until([until, w, ready] {
            RedrawWindow(w, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);   // under other windows it is not asked to
            return Clock::now() > until && (!ready || ready());
        }, [this, file, w] {
            if (!save_window_png(w, (dir / file).string(), {})) log << file << " FAILED\n";
            next();
        }, 60000, 20);
    }

    // ---- the main window ----

    void branch(const char* file) {
        const auto t = Clock::now();
        app.query.clear();
        app.select_node(cm::node_by_path(*app.cat, "Favorites"));
        wait_until([this] { return !app.list_busy; }, [this, file, t] {
            log << file << ": " << app.rows->view->size() << " rows after " << ms_since(t) << " ms\n";
            shoot(app.top, file);
        });
    }

    /// Models and textures with names, a sound and a map.
    void pick_files() {
        const auto& c = *app.cat;
        size_t models = 0, textures = 0, other = 0;
        for (uint32_t r = 0; r < c.rows() && models + textures + other < 12; ++r) {
            const cm::Kind k = c.kind_of_row(r);
            const uint8_t tone = c.leaf_tone[c.leaf[r]];
            size_t* const n = cm::is_mesh_kind(k) && c.size[r] > 60000 ? &models : tone == cm::kTextures && c.size[r] > 100000 ? &textures : k == cm::Kind::Map ? &other : nullptr;
            if (!n || *n >= (n == &models ? 5u : n == &textures ? 5u : 2u)) continue;
            const cm::RowName name = cm::row_name(c.base_id[r], false);
            if (n == &models && (name.text.empty() || name.guess || name.folder)) continue;
            if (!cm::favorites().file_thing(c.base_id[r])) continue;
            ++*n;
            bases.push_back(c.base_id[r]);
        }
        log << "picked " << models << " models, " << textures << " textures, " << other << " maps\n";
        next();
    }

    void star_them() {
        double most = 0;
        for (const uint32_t base : bases) {
            const auto t = Clock::now();
            cm::favorites().toggle(*cm::favorites().file_thing(base));
            most = std::max(most, ms_since(t));
        }
        log << "a star takes " << most << " ms at most, " << cm::favorites().starred_files()->size() << " starred\n";
        // One that a game update took away.
        std::string error;
        cm::FavoriteThing gone;
        gone.kind = "file";
        gone.id = 2147000000;
        gone.base = 71234;
        gone.name = "Old festival banner";
        cm::favorites().change([&](cm::FavoritesStore& s, std::string& e) { return s.put(kFavoritesList, gone, e); }, error);
        next();
    }

    /// The list where some rows are starred, and an opened file with its star.
    void rows() {
        app.select_node(0);
        wait_until([this] { return !app.list_busy; }, [this] {
            app.open_base(bases.front());
            wait_until([this] { return app.applied_base == bases.front(); }, [this] {
                log << "title star " << app.ui->get_preview_star() << "\n";
                app.run_command("go.star");
                log << "after Ctrl+D " << app.ui->get_preview_star() << ", " << cm::favorites().starred_files()->size() << " starred\n";
                app.run_command("go.star");
                log << "and again " << app.ui->get_preview_star() << "\n";
                // A search by number: the starred file with its small star, among all entries.
                app.query = std::to_string(bases.front());
                app.request_list();
                wait_until([this] { return !app.list_busy; }, [this] {
                    log << "search for " << app.query << ": " << app.rows->view->size() << " rows\n";
                    shoot(app.top, "main.png");
                });
            });
        });
    }

    void main_search() {
        app.query = "a";
        const auto t = Clock::now();
        app.request_list();
        wait_until([this] { return !app.list_busy; }, [this, t] {
            log << "search in Favorites: " << app.rows->view->size() << " rows after " << ms_since(t) << " ms\n";
            app.query.clear();
            app.request_list();
            wait_until([this] { return !app.list_busy; }, [this] { next(); });
        });
    }

    // ---- the window ----

    void collections() {
        std::string error;
        const bool ok = cm::favorites().change([&](cm::FavoritesStore& s, std::string& e) {
            if (!s.create("Dragons", dragons, e) || !s.create("For my house", house, e)) return false;
            for (size_t i = 0; i < bases.size(); ++i)
                if (!s.put(i % 2 ? house : dragons, *cm::favorites().file_thing(bases[i]), e)) return false;
            return s.set_note(s.list(dragons)->keys[1], "The big one at the gate", e);
        }, error);
        if (!ok) log << "collections: " << error << "\n";
        next();
    }

    void open() {
        place_favorites_window(work_corner().x, work_corner().y, 1120, 700);
        const auto t = Clock::now();
        open_favorites_window();
        log << "window made in " << ms_since(t) << " ms\n";
        wait_until([] { return tool() && favorites_top(); }, [this] {
            hide_under(favorites_top());
            next();
        });
    }

    void window(const std::string& list, int row, const char* file) {
        tool()->pick_list(list);
        tool()->pick(row);
        const Tool::Picked p = tool()->picked();
        log << file << ": " << tool()->list_name() << ", " << tool()->status() << "; " << p.row.name << ", " << p.line << "\n";
        shoot(favorites_top(), file, [] { return !tool()->pictures_waiting(); });
    }

    void rename() {
        show_favorites_list(house, true);
        hide_under(favorites_top());
        shoot(favorites_top(), "rename.png");
    }

    void share() {
        const std::string text = tool()->shared_text(true);
        log << "shared text: " << text.size() << " bytes\n";
        tool()->add_shared(text);
        log << tool()->status() << "\n";
        shoot(favorites_top(), "shared.png", [] { return !tool()->pictures_waiting(); });
    }

    void no_things() {
        tool()->remove();
        tool()->create();
        tool()->rename("Later");
        shoot(favorites_top(), "empty.png");
    }

    /// A mini, starred in Collectibles and opened from here.
    void mini() {
        place_collectibles_window(work_corner().x, work_corner().y, 1320, 820);
        open_collectibles_window();
        wait_until([] { return collectibles_top() && collectible_tool() && collectible_tool()->all() && !collectible_tool()->busy(); }, [this] {
            if (!collectible_tool()) return log << "no collectibles window\n", next();
            hide_under(collectibles_top());
            const auto t = Clock::now();
            collectible_tool()->show(castlemist::collect::Kind::Mini, 14);
            const auto thing = collectible_tool()->picked_thing();
            if (!thing) return log << "no mini 14\n", next();
            log << "mini " << thing->id << " \"" << thing->name << "\", found in " << ms_since(t) << " ms: " << cm::favorites().toggle(*thing) << "\n";
            collectible_tool()->pick(0);
            tool()->pick_list(kFavoritesList);
            tool()->pick(static_cast<int>(tool()->row_count()) - 1);
            tool()->open();
            log << "opened from the favorites: " << collectible_tool()->picked().title << "\n";
            hide_under(collectibles_top());
            wait_until([] { return !collectible_tool() || !collectible_tool()->busy(); }, [this] {
                if (!collectible_tool()) return next();
                log << "its model is drawn: " << collectible_tool()->has_view() << " \"" << collectible_tool()->view_text() << "\"\n";
                shoot(collectibles_top(), "mini.png", [] { return !collectible_tool() || !collectible_tool()->pictures_waiting(); });
            });
        }, 120000);
    }
};

std::unique_ptr<FavoritesTour> g_tour;

} // namespace

void start_favorites_tour(App& app, const std::string& dir) { g_tour = std::make_unique<FavoritesTour>(app, dir); }
void stop_favorites_tour() { g_tour.reset(); }

} // namespace castlemist::shell
