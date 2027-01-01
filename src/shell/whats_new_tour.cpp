/// @file
/// @brief CASTLEMIST_SHELL_WHATS_NEW_TOUR=<dir>: the screenshot tour of Tools > What's new
///        (tool_windows.h).
///
/// Opens the window on the open archive and index, waits for the update's items and skins,
/// then walks the list: everything, a changed model and texture with their old pictures, a
/// file that is gone, the skins, the window at 1000 px, a map with what changed on it in the Map window, and the
/// light theme. Each stop writes a PNG into <dir>, and whats-new-tour.txt says what was on show.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_tools.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_map_changes.h"
#include "castlemist/ui/shell_map_window.h"
#include "castlemist/ui/shell_whats_new.h"
#include "castlemist/ui/theme.h"

#include <chrono>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Tool = cm::WhatsNewTool;
using Category = castlemist::db::NewsCategory;
using Change = castlemist::db::Change;

class NewsTour {
public:
    NewsTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "whats-new-tour.txt");
        steps = {
            [this] { open(); },
            [this] { stop("latest.png", -1, -1, false); },
            [this] { stop("skins.png", static_cast<int>(Category::Skins), -1, true); },
            [this] {   // the oldest update known, when there are more
                whats_new_tool()->pick_update(static_cast<int>(whats_new_tool()->updates().size()) - 1);
                wait_until([] { return !whats_new_tool()->busy(); }, [this] { stop("everything.png", -1, -1, false); }, 60000);
            },
            [this] { stop("changed-model.png", static_cast<int>(Category::Models), static_cast<int>(Change::Changed), true); },
            [this] { stop("changed-texture.png", static_cast<int>(Category::Textures), static_cast<int>(Change::Changed), true); },
            [this] { stop("gone.png", -1, static_cast<int>(Change::Gone), true); },
            [this] { stop("new-maps.png", static_cast<int>(Category::Maps), static_cast<int>(Change::New), true); },
            [this] {
                place(1000, 640);
                stop("1000px.png", -1, static_cast<int>(Change::Changed), true);
            },
            [this] {
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                stop("light.png", static_cast<int>(Category::Textures), static_cast<int>(Change::Changed), true);
            },
            [this] { castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Dark), changed_map("map.png", 0); },
            [this] { show_map(); },
            [this] { map_shot("map-changes.png"); },
            [this] { go_change("map-changes-gone.png", "Gone"); },
            [this] { go_change("map-changes-moved.png", "Moved"); },
            [this] { go_change("map-changes-ground.png", "Up to"); },
            [this] { castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light), go_change("map-changes-light.png", "New"); },
            [this] { changed_map("map-light.png", 0); },
            [this] {   // the map as it was, from another Gw2.dat: the same one is good enough to see it open
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Dark);
                cm::map_changes_dat(cm::WhatsNewTool::app_host().dat_path());
                when_compared([this] {
                    log << "before: " << cm::map_changes_view().summary << (cm::map_changes_view().can_show_before ? ", can be shown\n" : ", can NOT be shown\n");
                    cm::map_changes_before(true);
                    when_compared([this] {
                        log << "  " << (cm::map_changes_view().before_shown ? "shown" : "NOT shown") << ", " << cm::map_changes_view().summary << "\n";
                        map_shot("map-before.png");
                    });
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

    // Under every other window: DWM's copy has it whole there too.
    void place(int w, int h) {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        place_tool_window(whats_new_top(), work.left + 40, work.top + 40, w, h);
        SetWindowPos(whats_new_top(), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    void next() {
        log.flush();
        if (at < steps.size()) return steps[at++]();
        log << "done\n";
        log.close();
        cm::request_close();
    }
    void wait_until(std::function<bool()> cond, std::function<void()> then, int budget_ms) {
        const auto start = Clock::now();
        timer.start(slint::TimerMode::Repeated, milliseconds(100), [this, cond, then, start, budget_ms] {
            const bool late = Clock::now() - start > milliseconds(budget_ms);
            if (!cond() && !late) return;
            if (late) log << "  (waited " << budget_ms << " ms without the condition)\n";
            const auto go = then;   // stopping the timer lets go of this function
            timer.stop();
            go();
        });
    }

    void open() {
        const auto started = Clock::now();
        open_whats_new_window(nullptr);
        wait_until([] { return whats_new_tool() && !whats_new_tool()->busy(); }, [this, started] {
            log << "window with its list after " << std::chrono::duration_cast<milliseconds>(Clock::now() - started).count()
                << " ms\n";
            place(1160, 720);
            // The content map: read from its file, or built.
            wait_until([] { return whats_new_tool()->status().find("Reading the game's") == std::string::npos && !whats_new_tool()->busy(); },
                       [this] { wait_until([] { return !whats_new_tool()->busy(); }, [this] { next(); }, 60000); }, 600000);
        }, 60000);
    }

    // The first changed map from @p row on that the Map window can show with its changes.
    void changed_map(const char* file, int row) {
        Tool* t = whats_new_tool();
        if (row == 0) {
            t->pick_category(static_cast<int>(Category::Maps));
            t->pick_change(static_cast<int>(Change::Changed));
        }
        t->pick(static_cast<size_t>(row) < t->row_count() ? row : -1);
        if (t->picked_row() < 0) {
            log << file << ": no changed map that can be shown\n";
            return next();
        }
        wait_until([] { return whats_new_tool()->picked().note.find("Comparing the map") == std::string::npos; }, [this, file, row] {
            const Tool::Picked& p = whats_new_tool()->picked();
            if (!p.can_show) return changed_map(file, row + 1);
            log << file << "\n";
            shoot(file);
        }, 60000);
    }
    void show_map() {
        if (!whats_new_tool()->picked().can_show) return next();
        whats_new_tool()->show_picked();
        wait_until([] { return map_tool_window() && cm::map_is_open(); }, [this] {
            place_tool_window(map_tool_window(), 40, 40, 1440, 860);
            when_compared([this] { next(); });
        }, 60000);
    }
    void when_compared(std::function<void()> then) {
        wait_until([] {
            const cm::MapChangesView v = cm::map_changes_view();
            return v.ready && !cm::map_status().loading && !v.working && (!v.summary.empty() || !v.note.empty());
        }, std::move(then), 240000);
    }
    void go_change(const char* file, const std::string& words) {
        const size_t n = cm::map_changes_view().count;
        size_t row = 0;
        while (row < n && cm::map_change_row(row).words.find(words) == std::string::npos) ++row;
        if (row == n) {
            log << file << ": nothing is " << words << "\n";
            return next();
        }
        cm::map_change_go(static_cast<int>(row));
        map_shot(file);
    }
    void map_shot(const char* file) {
        if (!map_tool_window()) return next();
        const auto until = Clock::now() + milliseconds(3000);   // the textures round the new place
        wait_until([until] { return Clock::now() > until; }, [this, file] {
            Overlay o;
            o.bmp_path = (dir / "map-view.bmp").string();
            const bool view = cm::save_map_view(o.bmp_path, o.screen);
            const bool ok = save_window_png(map_tool_window(), (dir / file).string(), view ? std::vector<Overlay>{o} : std::vector<Overlay>{});
            const cm::MapChangesView v = cm::map_changes_view();
            log << file << (ok ? ": saved | " : ": FAILED | ") << v.summary << " | " << v.count << " rows | " << v.rest << v.note << " | chosen " << v.chosen;
            if (v.chosen >= 0) log << ": " << cm::map_change_row(static_cast<size_t>(v.chosen)).name << ", " << cm::map_change_row(static_cast<size_t>(v.chosen)).words;
            log << "\n";
            next();
        }, 60000);
    }

    // Shows a part of the list, picks its first entry with pictures on both sides (or its
    // first at all) and takes the picture once nothing is being drawn.
    void stop(const char* file, int category, int change, bool pick) {
        Tool* t = whats_new_tool();
        if (!t) return next();
        t->pick_category(category);
        t->pick_change(change);
        log << file << ": " << t->row_count() << " rows | " << t->status() << (t->row_count() ? "" : " | " + t->empty_text()) << "\n";
        try_row(file, pick && t->row_count() ? 0 : -1);
    }
    void try_row(const char* file, int row) {
        Tool* t = whats_new_tool();
        t->pick(row);
        const auto loading = [](const Tool::Side& s) { return s.state == Tool::PictureState::Loading; };
        wait_until([loading] {
            const Tool* t = whats_new_tool();
            return !loading(t->picked().before) && !loading(t->picked().now);
        }, [this, file, row] {
            const Tool::Picked& p = whats_new_tool()->picked();
            const auto drawn = [](const Tool::Side& s) { return s.state != Tool::PictureState::Failed; };
            const int rows = static_cast<int>(whats_new_tool()->row_count());
            if (row >= 0 && (!drawn(p.before) || !drawn(p.now)) && row < 400 && row + 1 < rows) return try_row(file, row + 1);
            wait_until([] { return whats_new_tool()->pictures_waiting() == 0; }, [this, file] { shoot(file); }, 60000);
        }, 60000);
    }
    void shoot(const char* file) {
        const auto until = Clock::now() + milliseconds(1200);
        wait_until([until] {
            // Under other windows it is not asked to paint by itself.
            RedrawWindow(whats_new_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until && whats_new_tool()->pictures_waiting() == 0;
        }, [this, file] {
            const Tool::Picked& p = whats_new_tool()->picked();
            const bool ok = save_window_png(whats_new_top(), (dir / file).string(), {});
            log << "  " << (ok ? "saved" : "FAILED") << " | " << p.title << " | " << p.line << " | " << p.note << " | before "
                << static_cast<int>(p.before.state) << " (" << p.before.caption << "), now " << static_cast<int>(p.now.state) << " ("
                << p.now.caption << ")\n";
            next();
        }, 60000);
    }
};

std::unique_ptr<NewsTour> g_tour;

} // namespace

void start_whats_new_tour(App& app, const std::string& dir) { g_tour = std::make_unique<NewsTour>(app, dir); }
void stop_whats_new_tour() { g_tour.reset(); }

} // namespace castlemist::shell
