/// @file
/// @brief CASTLEMIST_SHELL_COLLECTIBLES_TOUR=<dir>: the screenshot tour of Tools > Collectibles
///        (tool_windows.h).
///
/// Opens the window over the open archive, picks one of every kind, waits for each model, scrolls
/// and searches. Each stop writes a PNG into <dir>; collectibles-tour.txt has the counts and times.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_collectibles.h"
#include "castlemist/ui/theme.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Tool = cm::CollectibleTool;
using Kind = castlemist::collect::Kind;

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

class CollectiblesTour {
public:
    CollectiblesTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "collectibles-tour.txt");
        steps = {
            [this] { open(); },
            [this] {
                wait_until([] { return tool()->row_count() > 0; }, [this] {
                    log << "the list after " << ms_since(opened) << " ms (reading took " << tool()->times().list << " ms)\n";
                    next();
                });
            },
            [this] {
                wait_until([] { return tool()->status().find("names") == std::string::npos; }, [this] {
                    log << "names after " << ms_since(opened) << " ms (reading took " << tool()->times().names << " ms): " << tool()->status() << "\n";
                    next();
                });
            },
            [this] { wait_pictures("first.png"); },
            // Dyes and dressing need the content map; the mount is asked for before it is there, too.
            [this] { pick(Kind::Mount, -1, 103, {}); },
            [this] {
                const auto t = Clock::now();
                wait_until([] { return tool()->view_note().find("content map") == std::string::npos && !tool()->busy(); },
                           [this, t] {
                               log << "content map after " << ms_since(t) << " ms\n";
                               shoot("mount-roller-beetle.png");
                           }, 600000);
            },
            [this] { pick(Kind::Mount, static_cast<int>(castlemist::collect::Mount::Skyscale), 0, "mount-skyscale.png"); },
            [this] { pick(Kind::Mount, static_cast<int>(castlemist::collect::Mount::Griffon), 0, "mount-griffon.png", 7); },
            [this] { pick(Kind::Mini, -1, 0, "mini.png", 40); },
            [this] { pick_dressed(); },
            [this] { pick(Kind::Novelty, static_cast<int>(castlemist::collect::Slot::Chair), 0, "novelty-chair.png", 3); },
            [this] { pick(Kind::Novelty, static_cast<int>(castlemist::collect::Slot::HeldItem), 0, "novelty-held.png", 3); },
            [this] { pick(Kind::Glider, -1, 0, "glider.png", 5); },
            [this] { pick(Kind::Outfit, -1, 0, "outfit.png", 5); },
            [this] { search("dragon", "search.png"); },
            [this] { paste(); },
            [this] { search("zzzz nothing", "nothing.png"); },
            [this] { search("", nullptr); },
            [this] { only_not_public(); },
            [this] {
                tool()->only_not_public(false);
                tool()->pick_side(-1, -1);
                scroll(0);
            },
            [this] {
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                pick(Kind::Mount, static_cast<int>(castlemist::collect::Mount::Warclaw), 0, "light.png", 2);
            },
            [this] { pick(Kind::Mini, -1, 0, nullptr, 40); },
            [this] {
                tool()->open_object();
                shoot_main("object-tree.png");
            },
            [this] {
                tool()->open_model();
                shoot_main("opened-model.png");
            },
            [this] { pick(Kind::Outfit, -1, 0, nullptr, 5); },
            [this] {
                tool()->open_model();
                shoot_main("opened-outfit.png");
            },
            [this] {
                close_collectibles_window();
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
    Clock::time_point opened, last_turn;
    double longest = 0;

    static Tool* tool() { return collectible_tool(); }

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
        place_collectibles_window(right - 12, 40, 1320, 800);
        opened = Clock::now();
        open_collectibles_window();
        log << "window made in " << ms_since(opened) << " ms\n";
        wait_until([] { return tool() && collectibles_top() && tool()->surface(); }, [this] {
            // See-through and under every other window: it is drawn whole there, and in nobody's way.
            const HWND w = collectibles_top();
            SetWindowLongPtrW(w, GWL_EXSTYLE, GetWindowLongPtrW(w, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
            SetLayeredWindowAttributes(w, 0, 1, LWA_ALPHA);
            RECT work{};
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
            place_collectibles_window(work.left + 40, work.top + 40, 1320, 800);
            SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            next();
        });
    }

    void wait_pictures(const char* file) {
        const auto t = Clock::now();
        const auto until = Clock::now() + milliseconds(200);   // the grid asks when it is drawn
        wait_until([until] {
            RedrawWindow(collectibles_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until && !tool()->pictures_waiting();
        }, [this, t, file] {
            log << "pictures after " << ms_since(t) << " ms\n";
            if (file) shoot(file);
            else next();
        }, 60000, 15);
    }

    /// The first of that kind and group with this number, or the one @p skip after the first.
    void pick(Kind kind, int group, uint32_t id, const char* file, size_t skip = 0) {
        tool()->pick_side(static_cast<int>(kind), group);
        scroll_collectibles(0);
        int row = -1;
        for (size_t i = 0; i < tool()->row_count() && row < 0; ++i)
            if (id ? tool()->at(i)->id == id : i == std::min(skip, tool()->row_count() - 1)) row = static_cast<int>(i);
        pick_row(row, file);
    }
    void pick_dressed() {
        tool()->pick_side(static_cast<int>(Kind::Mini), -1);
        int row = -1;
        for (size_t i = 0; i < tool()->row_count() && row < 0; ++i)
            if (tool()->at(i)->no_model == castlemist::collect::NoModel::Dressed) row = static_cast<int>(i);
        pick_row(row, "mini-dressed.png");
    }
    void pick_row(int row, const char* file) {
        if (row < 0) {
            log << (file ? file : "pick") << ": not there\n";
            return next();
        }
        const auto t = Clock::now();
        tool()->pick(row);
        wait_until([] { return !tool()->busy(); }, [this, t, file] {
            const Tool::Picked& p = tool()->picked();
            log << (file ? file : "picked") << ": " << p.title << ", " << p.line << ", " << p.files << ", link " << p.link << "; model in " << ms_since(t)
                << " ms (" << tool()->times().model << " on the worker), moving " << tool()->can_move()
                << (tool()->can_move() ? " (" + tool()->surface()->clip_name(tool()->surface()->clip()) + ")" : "") << ", " << tool()->view_text()
                << tool()->view_note() << "\n";
            if (file) shoot(file);
            else next();
        }, 120000);
    }

    void search(const std::string& text, const char* file) {
        const auto t = Clock::now();
        collectibles_search_box(text);
        log << "search \"" << text << "\" in " << ms_since(t) << " ms: " << tool()->status() << "\n";
        if (file) wait_pictures(file);
        else next();
    }
    /// Asks the web for the public list, as the filter does the first time.
    void only_not_public() {
        const auto t = Clock::now();
        tool()->only_not_public(true);
        wait_until([] { return !tool()->asking_public(); }, [this, t] {
            log << "public list after " << ms_since(t) << " ms: " << tool()->status() << tool()->empty_text() << "\n";
            for (int kind = 0; kind < static_cast<int>(castlemist::collect::kKinds); ++kind) {
                tool()->pick_side(kind, -1);
                log << "  kind " << kind << ": " << tool()->row_count() << " not in it\n";
            }
            tool()->pick_side(static_cast<int>(Kind::Mini), -1);
            tool()->pick(0);
            wait_until([] { return !tool()->busy(); }, [this] {
                tool()->only_not_public(false);
                tool()->only_not_public(true);
                wait_pictures("not-public.png");
            }, 120000);
        }, 120000);
    }
    /// The main window, once it has had time to show what it was asked to open.
    void shoot_main(const char* file) {
        const auto until = Clock::now() + milliseconds(12000);
        wait_until([until] { return Clock::now() > until; }, [this, file] {
            if (!save_window_png(app.top, (dir / file).string(), {})) log << file << " FAILED\n";
            next();
        }, 60000, 50);
    }
    /// The link of the one on show, pasted while another kind is picked.
    void paste() {
        collectibles_search_box("");
        tool()->pick_side(static_cast<int>(Kind::Novelty), -1);
        std::string link;
        for (size_t i = 0; i < tool()->row_count() && link.empty(); ++i) link = tool()->at(i)->link();
        tool()->pick_side(static_cast<int>(Kind::Mount), -1);
        search(link, "pasted.png");
    }

    /// A row of pictures every 60 ms down the list: the longest the program stood still meanwhile.
    void scroll(int row) {
        constexpr int kRows = 150;
        if (!row) longest = 0;
        else longest = std::max(longest, ms_since(last_turn));
        if (row == kRows) {
            log << "scrolled " << kRows << " rows, longest time between two steps of 60 ms: " << longest << " ms\n";
            return wait_pictures("scrolled.png");
        }
        scroll_collectibles(row);
        RedrawWindow(collectibles_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        last_turn = Clock::now();
        const auto until = Clock::now() + milliseconds(60);
        wait_until([until] { return Clock::now() > until; }, [this, row] { scroll(row + 1); }, 60000, 10);
    }

    void shoot(const char* file) {
        const auto until = Clock::now() + milliseconds(900);
        wait_until([until] {
            // Under other windows it is not asked to paint by itself.
            RedrawWindow(collectibles_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, [this, file] {
            Overlay view;
            view.bmp_path = (dir / "view.bmp").string();
            std::vector<Overlay> overlays;
            if (tool()->has_view() && tool()->surface()->save_frame(view.bmp_path, view.screen)) overlays.push_back(view);
            if (!save_window_png(collectibles_top(), (dir / file).string(), overlays)) log << file << " FAILED\n";
            std::error_code ec;
            std::filesystem::remove(view.bmp_path, ec);
            next();
        }, 60000, 20);
    }
};

std::unique_ptr<CollectiblesTour> g_tour;

} // namespace

void start_collectibles_tour(App& app, const std::string& dir) { g_tour = std::make_unique<CollectiblesTour>(app, dir); }
void stop_collectibles_tour() { g_tour.reset(); }

} // namespace castlemist::shell
