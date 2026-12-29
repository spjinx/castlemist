/// @file
/// @brief CASTLEMIST_SHELL_MANIFESTS_TOUR=<dir>: the screenshot tour of Tools > Manifests
///        (tool_windows.h).
///
/// Opens the window over the open archive and index, then walks it: Global with a model and a
/// texture, each order timed three times, a sound, a map's group,
/// a language that is not installed, a search by name, the groups of one file, and the light
/// theme. Each stop writes a PNG into <dir>; manifests-tour.txt has the counts and the times.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_manifests.h"
#include "castlemist/ui/theme.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Tool = cm::ManifestTool;

class ManifestTour {
public:
    ManifestTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "manifests-tour.txt");
        steps = {
            [this] { open(); },
            [this] { group("Global", [this] { shoot("global.png"); }); },
            [this] { measure(0); },
            [this] { tab("Models", "global-model.png"); },
            [this] { tab("Textures", "global-texture.png"); },
            [this] { group("Audio", [this] { tab("Sounds", "sound.png"); }); },
            [this] { named_maps(); },
            [this] { map_group(); },
            [this] { absent_language(); },
            [this] {
                tool()->filter_groups("");
                group("Global", [this] {
                    tool()->pick_category(cm::kAllFiles);
                    search("oak", [this] { pick("search-name.png", 0); });
                });
            },
            [this] {   // the file just picked, as "In which manifests?" of the main list asks
                size_t row = app.cat->rows() / 2;   // the next model: a sound would play
                while (row + 1 < app.cat->rows() && !cm::is_mesh_kind(app.cat->kind_of_row(static_cast<uint32_t>(row)))) ++row;
                const uint32_t base = app.cat->base_id[row];
                tool()->find(base);
                settled([this] { pick("find.png", tool()->file_count() ? 0 : -1); });
            },
            [this] { open_in_viewer(); },
            [this] {
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                tool()->filter_groups("");
                group("Global", [this] {
                    search("", [this] { tab("Models", "light.png"); });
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

    static Tool* tool() { return manifests_tool(); }

    void next() {
        log.flush();
        if (at < steps.size()) return steps[at++]();
        log << "done\n";
        log.close();
        cm::request_close();
    }
    void wait_until(std::function<bool()> cond, std::function<void()> then, int budget_ms = 60000, int every_ms = 20) {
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
    void settled(std::function<void()> then) {
        wait_until([] { return !tool()->busy(); }, std::move(then));
    }

    void open() {
        // At the right edge of the screens, until it is see-through.
        const int right = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        place_manifests_window(right - 12, 40, 1280, 760);
        const auto started = Clock::now();
        open_manifests_window();
        wait_until([] { return tool() && manifests_top() && !tool()->busy(); }, [this, started] {
            const Tool::Times& t = tool()->times();
            log << "window with its groups after " << std::chrono::duration_cast<milliseconds>(Clock::now() - started).count()
                << " ms (read " << t.read << ", match " << t.match << ")\n" << tool()->status() << "\n";
            // See-through and under every other window: it is drawn whole there, and in nobody's way.
            const HWND w = manifests_top();
            SetWindowLongPtrW(w, GWL_EXSTYLE, GetWindowLongPtrW(w, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
            SetLayeredWindowAttributes(w, 0, 1, LWA_ALPHA);
            RECT work{};
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
            place_manifests_window(work.left + 40, work.top + 40, 1280, 760);
            SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            next();
        });
    }

    void group(const std::string& name, std::function<void()> then) {
        for (size_t i = 0; i < tool()->group_count(); ++i) {
            if (tool()->group_row(i).name != name) continue;
            const auto started = Clock::now();
            tool()->pick_group(static_cast<int>(i));
            return settled([this, name, started, then] {
                log << name << ": " << tool()->files_line() << " | shown after "
                    << std::chrono::duration_cast<milliseconds>(Clock::now() - started).count() << " ms (match " << tool()->times().group
                    << ", list " << tool()->times().list << ")\n";
                then();
            });
        }
        log << name << ": no such group\n";
        next();
    }

    // Every order and two filters over the group open, three times each.
    void measure(int run) {
        static const char* const names[] = {"sort Name", "sort Type", "sort File ID", "sort Asset ID", "sort Size",
                                            "filter Models", "filter Everything", "search oak", "search 12"};
        constexpr int count = static_cast<int>(std::size(names));
        if (run >= 3 * count) {
            return search("", [this] {
                tool()->sort_by(cm::FileColumn::FileId);
                settled([this] { next(); });
            });
        }
        const int what = run % count;
        Tool& t = *tool();
        if (what < 5) t.sort_by(static_cast<cm::FileColumn>(what));
        else if (what == 5) t.pick_category(tab_of("Models"));
        else if (what == 6) t.pick_category(cm::kAllFiles);
        else t.filter_files(what == 7 ? "oak" : "12");
        settled([this, run, what] {
            log << "  " << names[what] << ": " << tool()->times().list << " ms, " << tool()->file_count() << " rows\n";
            if (what < count - 1) return measure(run + 1);
            search("", [this, run] { measure(run + 1); });
        });
    }

    static int tab_of(const std::string& label) {
        for (const Tool::Tab& t : tool()->tabs())
            if (t.label == label) return t.category;
        return cm::kAllFiles;
    }
    void search(const std::string& text, std::function<void()> then) {
        tool()->filter_files(text);
        settled(std::move(then));
    }
    void tab(const char* label, const char* file) {
        tool()->pick_category(tab_of(label));
        settled([this, label, file] {
            log << label << ": " << tool()->files_line() << "\n";
            pick(file, tool()->file_count() ? 0 : -1);
        });
    }

    static bool shows(const Tool::Picked& p) {
        return !p.can_open || p.state == Tool::PictureState::Ready || p.can_play || !p.text.empty();
    }
    // Picks the first file from @p row on that has a preview, and takes the picture.
    void pick(const char* file, int row) {
        tool()->pick(row);
        wait_until([] { return tool()->picked().state != Tool::PictureState::Loading; }, [this, file, row] {
            const int rows = static_cast<int>(tool()->file_count());
            if (row >= 0 && !shows(tool()->picked()) && row < 4000 && row + 1 < rows) return pick(file, row + 1);
            shoot(file);
        });
    }

    // The maps' names come a while after the window: the lists are matched again then.
    void named_maps() {
        const auto count = [](auto&& is) {
            size_t n = 0;
            for (size_t i = 0; i < tool()->group_count(); ++i) {
                const Tool::GroupRow g = tool()->group_row(i);
                n += g.name.starts_with("Map") && is(g.note);
            }
            return n;
        };
        const auto named = [](const std::string& note) { return !note.empty() && !note.ends_with(" maps") && !note.ends_with(" missing"); };
        wait_until([count, named] { return count(named) > 0; }, [this, count, named] {
            log << count([](const std::string&) { return true; }) << " map groups: " << count(named) << " with a map's name, "
                << count([](const std::string& note) { return note.ends_with(" maps"); }) << " with several maps\n";
            for (size_t i = 0; i < tool()->group_count(); ++i)
                if (const Tool::GroupRow g = tool()->group_row(i); g.name.starts_with("Map")) log << "    " << g.name << " = " << g.note << "\n";
            next();
        });
    }
    // A map whose name is proven, with its models.
    void map_group() {
        for (size_t i = 0; i < tool()->group_count(); ++i) {
            const Tool::GroupRow g = tool()->group_row(i);
            if (!g.name.starts_with("Map") || g.note.empty() || (g.note[0] >= '0' && g.note[0] <= '9')) continue;
            log << "map group " << g.name << " = " << g.note << "\n";
            return group(g.name, [this] { tab("Models", "map.png"); });
        }
        log << "no map group has a proven name\n";
        next();
    }
    void absent_language() {
        for (size_t i = 0; i < tool()->group_count(); ++i) {
            const Tool::GroupRow g = tool()->group_row(i);
            if (g.note != "Language pack not installed") continue;
            tool()->filter_groups(g.name);
            return group(g.name, [this] { pick("language.png", 0); });
        }
        log << "every language is installed\n";
        next();
    }

    // The picked file in the main window, as a double click opens it.
    void open_in_viewer() {
        if (!tool()->picked().can_open) return next();
        tool()->open_picked();
        const auto until = Clock::now() + milliseconds(3000);
        wait_until([until] { return Clock::now() > until; }, [this] {
            const bool ok = save_window_png(app.top, (dir / "viewer.png").string(), {});
            log << "opened in the viewer: " << tool()->picked().title << (ok ? "" : " (picture FAILED)") << "\n";
            next();
        });
    }

    void shoot(const char* file) {
        const auto until = Clock::now() + milliseconds(1500);
        wait_until([until] {
            // Under other windows it is not asked to paint by itself.
            RedrawWindow(manifests_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, [this, file] {
            const Tool::Picked& p = tool()->picked();
            const bool ok = save_window_png(manifests_top(), (dir / file).string(), {});
            log << file << (ok ? "" : " FAILED") << " | " << p.title << " | " << p.line << " | " << p.note << " | " << p.caption
                << " | preview " << static_cast<int>(p.state) << (p.can_play ? ", can play" : "") << " | in " << p.groups << "\n";
            next();
        });
    }
};

std::unique_ptr<ManifestTour> g_tour;

} // namespace

void start_manifests_tour(App& app, const std::string& dir) { g_tour = std::make_unique<ManifestTour>(app, dir); }
void stop_manifests_tour() { g_tour.reset(); }

} // namespace castlemist::shell
