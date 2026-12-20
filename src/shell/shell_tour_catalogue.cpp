/// @file
/// @brief The screenshot tour of the category tree (shell_tree.h, make_catalogue_tour).
///
/// CASTLEMIST_SHELL_TOUR=<dir> with CASTLEMIST_SHELL_TOUR_SET=catalogue, and a Gw2.dat
/// and its index open: opens the parts of the tree the owner's reference shots show
/// (Textures by format and size, Texts, Models, Sounds and the smaller groups), picks a
/// category in each, opens a model file without geometry to show what the preview says
/// of it, walks the tree with the arrow keys, and writes a PNG of each state into <dir>
/// with a tour.txt (the node picked, the rows listed, the tree rows on show). Then it
/// closes the application. Driven step by step from timers, never by blocking the
/// event loop.

#include "shell_tree.h"

#include "shell_app.h"
#include "shell_win32.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

class CatalogueTour {
public:
    CatalogueTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "tour.txt");
        fit_on_screen();
        build();
        const auto start = Clock::now();
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; },
                   [this, start] {
                       log << "catalogue " << (app.cat ? app.cat->rows() : 0) << " rows, "
                           << (app.cat ? app.cat->nodes.size() : 0) << " nodes, indexed "
                           << (app.cat && app.cat->indexed ? "yes" : "NO") << ", ready after "
                           << std::chrono::duration_cast<milliseconds>(Clock::now() - start).count() << " ms\n";
                       next();
                   },
                   180000, "the catalogue");
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::function<void(std::function<void()>)>> steps;
    size_t at = 0;
    slint::Timer timer;
    int failures = 0;
    bool finished = false;

    void fail(const std::string& what) {
        ++failures;
        log << "  FAIL: " << what << "\n";
        log.flush();
    }

    void fit_on_screen() {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        const int w = std::min(1440, static_cast<int>(work.right - work.left) - 40);
        const int h = std::min(900, static_cast<int>(work.bottom - work.top) - 40);
        app.ui->window().set_maximized(false);
        app.ui->window().set_position(
            slint::PhysicalPosition({static_cast<int32_t>(work.left + 20), static_cast<int32_t>(work.top + 20)}));
        app.ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
        log << "set catalogue, window " << w << " x " << h << ", renderer " << (app.gpu ? "GPU" : "software") << "\n";
    }
    /// Ends the tour: after the last step, or at once after a step that cannot go on.
    void finish() {
        if (finished) return;
        finished = true;
        at = steps.size();
        timer.stop();
        log << "done" << (failures ? ", " + std::to_string(failures) + " FAILED" : std::string()) << "\n";
        log.flush();
        cm::request_close();
    }
    void next() {
        if (finished) return;
        if (at >= steps.size()) return finish();
        auto& s = steps[at++];
        s([this] { wait_ms(60, [this] { next(); }); });
    }
    void wait_ms(int ms, std::function<void()> then) {
        timer.start(slint::TimerMode::SingleShot, milliseconds(ms), std::move(then));
    }
    /// @p then once @p cond holds; past @p budget_ms a failure, and the tour ends there
    /// (what follows a wait may need what it waited for).
    void wait_until(std::function<bool()> cond, std::function<void()> then, int budget_ms = 20000, const char* what = "") {
        const auto start = Clock::now();
        auto poll = std::make_shared<std::function<void()>>();
        *poll = [this, cond, then, start, budget_ms, poll, what] {
            if (finished) return;
            if (cond()) return then();
            if (std::chrono::duration_cast<milliseconds>(Clock::now() - start).count() > budget_ms) {
                fail("waited " + std::to_string(budget_ms) + " ms without: " + what);
                return finish();
            }
            timer.start(slint::TimerMode::SingleShot, milliseconds(40), *poll);
        };
        (*poll)();
    }
    bool on_screen() {
        RECT wr{}, work{};
        GetWindowRect(app.top, &wr);
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        return !IsZoomed(app.top) && wr.left >= work.left && wr.top >= work.top && wr.right <= work.right &&
               wr.bottom <= work.bottom;
    }
    /// A capture of the whole window, fully on screen: something at startup can still
    /// maximise it after the first fit, so it is fitted again before a shot if need be.
    void shot(const char* name, std::function<void()> then) {
        if (!on_screen()) {
            log << "  (window not fully on screen: fitted again)\n";
            fit_on_screen();
        }
        wait_ms(700, [this, name, then] {
            const bool ok = save_window_png(app.top, (dir / name).string());
            RECT wr{};
            GetWindowRect(app.top, &wr);
            const bool inside = on_screen();
            log << "shot " << name << (ok ? " ok" : " FAILED") << " (" << (wr.right - wr.left) << " x "
                << (wr.bottom - wr.top) << (inside ? ", on screen" : ", NOT fully on screen") << ")\n";
            log.flush();
            then();
        });
    }
    /// What is on show: the node picked, its rows, and the tree's rows.
    void note(const char* what) {
        if (!app.cat || !app.rows->view) {
            log << what << ": no catalogue\n";
            return;
        }
        log << what << ": node \"" << app.cat->path_of_node(app.node) << "\" ("
            << cm::format_count(app.cat->nodes[static_cast<size_t>(app.node)].count) << "), list "
            << (app.rows->view ? app.rows->view->size() : 0) << " rows, tree " << app.tree->row_count() << " rows of "
            << app.cat->nodes.size() << " nodes\n";
    }
    /// Only @p open open, then @p pick picked (a path; a leading '+' picks its first child).
    void show(std::vector<std::string> open, std::string pick, std::function<void()> then) {
        if (!app.cat) {
            fail("no catalogue to show");
            return finish();
        }
        std::fill(app.expanded.begin(), app.expanded.end(), false);
        for (const std::string& p : open) {
            const int n = cm::node_by_path(*app.cat, p);
            if (n > 0) app.expanded[static_cast<size_t>(n)] = true;
            else log << "  (no node \"" << p << "\")\n";
        }
        app.refresh_tree_row(0);
        const bool child = !pick.empty() && pick[0] == '+';
        int n = cm::node_by_path(*app.cat, child ? pick.substr(1) : pick);
        if (n > 0 && child) n += 1;  // a node is followed by its first child
        if (n <= 0) log << "  (no node \"" << pick << "\")\n";
        app.select_node(std::max(n, 0));
        wait_until([this] { return !app.list_busy; }, then, 20000, "the list");
    }
    /// Opens row @p pos of the list and waits for its preview.
    void open_row(int pos, std::function<void()> then) {
        const uint32_t base = app.rows->cat && pos < static_cast<int>(app.rows->view->size())
                                  ? app.rows->cat->base_id[(*app.rows->view)[pos]] : 0;
        app.activate(pos, true);
        wait_until([this, base] { return base && app.applied_base == base; }, then, 30000, "the entry");
    }
    /// The archive reopened while the old rows are on show. @p keys: a key press armed
    /// before the swap, its debounce forced in the gap, then Back; otherwise a click in
    /// the gap.
    void replace_archive(bool keys, std::function<void()> done) {
        const std::wstring path = cm::archive_path();
        const uint64_t gen = cm::archive_generation();
        uint32_t armed = 0;
        if (keys) {
            if (app.history.size() < 2 || app.history_at == 0 || !app.history[app.history_at - 1])
                fail("Back has no entry to go to");
            else
                log << "  Back would open " << app.history[app.history_at - 1] << " (history " << app.history.size()
                    << " entries, at " << app.history_at << ")\n";
            app.activate(3, false);  // a key press: opens after 70 ms of rest
            armed = app.pending_base;
            if (!armed || !app.rest_timer.running() || !app.debounce_open) fail("no open was armed by the key press");
            log << "  armed " << armed << "\n";
        }
        if (path.empty() || !cm::open_archive(path)) {
            fail("the archive could not be opened again");
            return finish();
        }
        const bool gap = cm::archive_generation() == gen + 1 && app.archive_seen == gen;
        if (!gap) fail("no gap: the shell handled the swap before control came back");
        log << "  archive reopened: generation " << gen << " -> " << cm::archive_generation() << ", the shell still at "
            << app.archive_seen << ", " << app.rows->view->size() << " old rows on show"
            << (armed && cm::base_exists(armed) ? "; the armed base id names an entry of the new archive too" : "")
            << "\n";
        // Each action is judged by the opens it starts itself (App::opens), so one wrong
        // open is not blamed on the next action too.
        bool gap_failed = false;
        auto in_gap = [this, &gap_failed](const char* what, const std::function<void()>& act) {
            const uint64_t before = app.opens;
            act();
            const bool opened = app.opens != before;
            log << "  " << what << " in the gap -> " << (opened ? "an entry opened" : "nothing opened") << "\n";
            if (opened) {
                gap_failed = true;
                fail(std::string(what) + " opened an old row in the new archive");
            }
        };
        if (keys) {
            // The debounce run out in the gap, before ArchiveInstalled is handled: only the
            // generation guard stands between it and the old base id.
            in_gap("the armed key press", [this] {
                app.rest_timer.stop();
                app.run_debounce();
            });
            in_gap("Back", [this] { app.go_history(-1); });
        } else {
            in_gap("a click", [this] { app.activate(5, true); });  // Enter takes the same path
        }
        if (!gap_failed && cm::has_current_entry()) fail("an entry opened in the new archive, in the gap");
        // ArchiveInstalled is handled.
        wait_ms(400, [this, done, keys, gap_failed, opens = app.opens] {
            const bool opened = app.opens != opens || (!gap_failed && (cm::has_current_entry() || app.selected_base));
            log << "  after ArchiveInstalled: " << (opened ? "an entry opened" : "nothing more opened") << "; rows "
                << app.rows->view->size() << ", header " << (app.ui->get_has_entry() ? "still on" : "cleared")
                << ", status selection \"" << std::string(app.ui->get_status_selection()) << "\"\n";
            if (opened) fail("an entry opened after the gap");
            if (app.archive_seen != cm::archive_generation()) fail("ArchiveInstalled was not handled");
            if (!gap_failed && (app.ui->get_has_entry() || !app.ui->get_status_selection().empty()))
                fail("the old entry is still shown");
            wait_until([this] { return app.cat && app.cat->indexed && !app.catalog_loading && !app.list_busy; },
                       [this, done, keys] {
                           note(keys ? "after the archive (keys, Back)" : "after the archive (click)");
                           if (keys) shot("catalogue-08-archive-replaced.png", done);
                           else done();
                       },
                       180000, "the catalogue again");
        });
    }

    void build() {
        steps.push_back([this](auto done) {
            show({"Textures", "Textures / Generic Textures"}, "Textures / Generic Textures / 128×128",
                 [this, done] {
                     note("textures");
                     shot("catalogue-01-textures.png", done);
                 });
        });
        steps.push_back([this](auto done) {
            show({"Texts", "Texts / Strings", "Texts / Text", "Texts / TextPack"}, "Texts / Strings / English",
                 [this, done] {
                     note("texts");
                     shot("catalogue-02-texts.png", done);
                 });
        });
        steps.push_back([this](auto done) {
            show({"Models", "Models / Animation", "Models / Meshes"}, "Models / Animation / Skeletons", [this, done] {
                note("models");
                shot("catalogue-03-models.png", done);
            });
        });
        steps.push_back([this](auto done) {
            show({"Models", "Models / Animation", "Models / Meshes"}, "Models / Meshes / Only materials",
                 [this, done] {
                     note("only materials");
                     const uint32_t base =
                         app.rows->view && !app.rows->view->empty() ? app.cat->base_id[app.rows->view->front()] : 0;
                     app.activate(0, true);
                     // An open asked for while the last preview still loads can be dropped:
                     // asked again every two seconds until it starts.
                     auto polls = std::make_shared<int>(0);
                     wait_until([this, base, polls] {
                                    if (base && app.selected_base != base && ++*polls % 50 == 0) app.activate(0, true);
                                    return base && app.applied_base == base;
                                },
                                [this, done, base] {
                                    log << "  opened " << base << ": summary \"" << std::string(app.ui->get_preview_summary())
                                        << "\"\n";
                                    // The preview's own load (the rig it names) takes a moment more.
                                    wait_ms(2500, [this, done] { shot("catalogue-04-only-materials.png", done); });
                                },
                                30000, "the entry");
                 });
        });
        steps.push_back([this](auto done) {
            show({"Sounds", "Fonts", "Fonts / Bitmap", "Manifests", "Web browser", "Binaries", "Maps"},
                 "Fonts / Bitmap / Glyph pages", [this, done] {
                     note("sounds and the rest");
                     shot("catalogue-05-sounds-fonts-manifests.png", done);
                 });
        });
        // The arrow keys: left from a leaf goes to its parent, left again closes it, right
        // opens it again and goes to its first child, down moves to the next row.
        steps.push_back([this](auto done) {
            for (int d : {-2, -2, 2, 2, 1}) {
                app.ui->invoke_tree_nav(d);
                log << "  key " << (d == -2 ? "left" : d == 2 ? "right" : d == 1 ? "down" : "up") << " -> \""
                    << app.cat->path_of_node(app.node) << "\" ("
                    << (app.expanded[static_cast<size_t>(app.node)] ? "open" : "closed") << "), tree "
                    << app.tree->row_count() << " rows\n";
            }
            wait_until([this] { return !app.list_busy; }, [this, done] {
                note("keys");
                shot("catalogue-06-keys.png", done);
            });
        });
        // Textures / DDS / 128x128 selected, then Textures closed by its chevron: the
        // selection moves to Textures and the list follows it; up then goes to the row
        // above (shell_tree_nav.h toggle_node).
        steps.push_back([this](auto done) {
            show({"Textures", "Textures / DDS"}, "Textures / DDS / 128×128", [this, done] {
                note("before the chevron");
                const int textures = cm::node_by_path(*app.cat, "Textures");
                app.ui->invoke_node_toggled(textures);
                log << "  chevron Textures -> node \"" << app.cat->path_of_node(app.node) << "\", Textures "
                    << (app.expanded[static_cast<size_t>(textures)] ? "open" : "closed") << "\n";
                app.ui->invoke_tree_nav(-1);
                log << "  key up -> \"" << app.cat->path_of_node(app.node) << "\"\n";
                app.ui->invoke_tree_nav(1);
                wait_until([this] { return !app.list_busy; }, [this, done] {
                    note("chevron");
                    shot("catalogue-07-chevron.png", done);
                });
            });
        });
        // The archive replaced for real (the same Gw2.dat opened again, so every base id
        // of the old rows names an entry of the new archive too) while the shell still
        // shows the old rows: the classic side swaps at once and ArchiveInstalled is
        // handled a turn later. In that gap a key press armed before, Back, and a click
        // must open nothing; once handled, the old rows and the entry on show are gone.
        steps.push_back([this](auto done) {
            show({"Textures", "Textures / DDS"}, "Textures / DDS / 128×128", [this, done] {
                // Two entries opened, so that Back has one to go to.
                open_row(0, [this, done] { open_row(1, [this, done] { replace_archive(true, done); }); });
            });
        });
        steps.push_back([this](auto done) {
            show({"Textures", "Textures / DDS"}, "Textures / DDS / 128×128",
                 [this, done] { replace_archive(false, done); });
        });
    }
};

} // namespace

std::shared_ptr<void> make_catalogue_tour(App& app, const std::string& dir) {
    const char* set = std::getenv("CASTLEMIST_SHELL_TOUR_SET");
    if (!set || std::string(set) != "catalogue") return nullptr;
    return std::make_shared<CatalogueTour>(app, dir);
}

} // namespace castlemist::shell
