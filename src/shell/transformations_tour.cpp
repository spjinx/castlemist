/// @file
/// @brief CASTLEMIST_SHELL_TRANSFORMATIONS_TOUR=<dir>: the screenshot tour of Tools > Transformations
///        (tool_windows.h).
///
/// Opens the window over the open archive, picks one of each kind, waits for each model, scrolls
/// and searches. Each stop writes a PNG into <dir>; transformations-tour.txt has the counts and times.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_transformations.h"
#include "castlemist/ui/theme.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <utility>
#include <vector>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Tool = cm::TransformationTool;
using Kind = castlemist::transform::Kind;
using One = castlemist::transform::Transformation;

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

class TransformationsTour {
public:
    TransformationsTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "transformations-tour.txt");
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
            [this] { pick(Kind::Skill, "creature-of-a-skill.png", [](const One& t) { return t.body && t.skills.size() >= 5; }); },
            [this] { pick(Kind::Item, "tonic.png", [](const One& t) { return t.body && t.skills.size() >= 4 && !t.causes.empty(); }); },
            [this] { pick(Kind::Mount, "mount.png", [](const One& t) { return t.body && !t.skills.empty(); }); },
            [this] { pick(Kind::Story, "story.png", [](const One& t) { return t.body && t.skills.size() >= 5; }, 12); },
            // These are put together with the content map; the first is asked for before it is there, too.
            [this] { pick(Kind::Skill, nullptr, [](const One& t) { return !t.worn.empty() && !t.creature; }); },
            [this] {
                const auto t = Clock::now();
                wait_until([] { return tool()->view_note().find("content map") == std::string::npos && !tool()->busy(); }, [this, t] {
                    log << "content map after " << ms_since(t) << " ms\n";
                    next();
                }, 600000);
            },
            [this] { pick(-1, "worn-armor.png", [](const One& t) { return t.worn.size() >= 5 && !t.creature; }); },
            [this] { pick(-1, "dressed.png", [](const One& t) { return !t.look.empty() && t.skills.size() >= 5; }); },
            [this] { pick(Kind::Unknown, "not-known.png", [](const One& t) { return t.body && !t.skills.empty(); }, 5); },
            [this] { search("bear", "search.png"); },
            [this] { search("[&BmEwAAA=]", "pasted.png"); },   // the skill Become the Bear
            [this] { search("zzzz nothing", "nothing.png"); },
            [this] { search("", nullptr); },
            [this] { filters(); },
            [this] {
                tool()->pick_side(-1);
                scroll(0);
            },
            [this] {
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                pick(Kind::Skill, "light.png", [](const One& t) { return t.body && t.skills.size() >= 5; }, 3);
            },
            [this] { pick(Kind::Item, "light-tonic.png", [](const One& t) { return t.body && t.skills.size() >= 4 && !t.causes.empty(); }, 6); },
            [this] {
                tool()->open_object();
                shoot_main("object-tree.png");
            },
            [this] {
                tool()->open_model();
                shoot_main("opened-model.png");
            },
            [this] {
                close_transformations_window();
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

    static Tool* tool() { return transformation_tool(); }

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
        place_transformations_window(right - 12, 40, 1320, 800);
        opened = Clock::now();
        open_transformations_window();
        log << "window made in " << ms_since(opened) << " ms\n";
        wait_until([] { return tool() && transformations_top() && tool()->surface(); }, [this] {
            // See-through and under every other window: it is drawn whole there, and in nobody's way.
            const HWND w = transformations_top();
            SetWindowLongPtrW(w, GWL_EXSTYLE, GetWindowLongPtrW(w, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
            SetLayeredWindowAttributes(w, 0, 1, LWA_ALPHA);
            RECT work{};
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
            place_transformations_window(work.left + 40, work.top + 40, 1320, 800);
            SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            next();
        });
    }

    void wait_pictures(const char* file) {
        const auto t = Clock::now();
        const auto until = Clock::now() + milliseconds(200);   // the list asks when it is drawn
        wait_until([until] {
            RedrawWindow(transformations_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until && !tool()->pictures_waiting();
        }, [this, t, file] {
            log << "pictures after " << ms_since(t) << " ms\n";
            if (file) shoot(file);
            else next();
        }, 60000, 15);
    }

    /// The one @p skip after the first of that kind (-1: any) that @p is says yes to.
    void pick(int kind, const char* file, const std::function<bool(const One&)>& is, size_t skip = 0) {
        tool()->pick_side(kind);
        std::vector<int> rows;
        for (size_t i = 0; i < tool()->row_count() && rows.size() <= skip; ++i)
            if (is(*tool()->at(i))) rows.push_back(static_cast<int>(i));
        log << "kind " << kind << ": " << tool()->status() << "\n";
        scroll_transformations(rows.empty() ? 0 : std::max(0, rows.back() - 2));
        pick_row(rows.empty() ? -1 : rows.back(), file);
    }
    void pick(Kind kind, const char* file, const std::function<bool(const One&)>& is, size_t skip = 0) { pick(static_cast<int>(kind), file, is, skip); }
    void pick_row(int row, const char* file) {
        if (row < 0) {
            log << (file ? file : "pick") << ": not there\n";
            return next();
        }
        const auto t = Clock::now();
        tool()->pick(row);
        wait_until([] { return !tool()->busy(); }, [this, t, file] {
            const Tool::Picked& p = tool()->picked();
            log << (file ? file : "picked") << ": " << p.title << ", " << p.line << ", " << p.lines.size() << " lines; model in " << ms_since(t)
                << " ms (" << tool()->times().model << " on the worker), moving " << tool()->can_move()
                << (tool()->can_move() ? " (" + tool()->surface()->clip_name(tool()->surface()->clip()) + ")" : "") << ", " << tool()->view_text()
                << tool()->view_note() << "\n";
            if (file) wait_pictures(file);   // the icons of its skills
            else next();
        }, 120000);
    }

    void search(const std::string& text, const char* file) {
        const auto t = Clock::now();
        transformations_search_box(text);
        log << "search \"" << text << "\" in " << ms_since(t) << " ms: " << tool()->status() << "\n";
        if (file) wait_pictures(file);
        else next();
    }
    void filters() {
        tool()->pick_side(-1);
        for (const auto& [model, empty] : {std::pair{false, false}, {false, true}, {true, false}}) {
            const auto t = Clock::now();
            tool()->only_with_model(model);
            tool()->show_empty_ones(empty);
            log << "with a model " << model << ", empty ones " << empty << ": " << tool()->status() << " in " << ms_since(t) << " ms;";
            for (const Tool::SideRow& s : tool()->side()) log << " " << s.label << " " << s.count;
            log << "\n";
        }
        tool()->only_with_model(false);
        next();
    }
    /// The main window, once it has had time to show what it was asked to open.
    void shoot_main(const char* file) {
        const auto until = Clock::now() + milliseconds(12000);
        wait_until([until] { return Clock::now() > until; }, [this, file] {
            if (!save_window_png(app.top, (dir / file).string(), {})) log << file << " FAILED\n";
            next();
        }, 60000, 50);
    }
    /// A row every 60 ms down the list: the longest the program stood still meanwhile.
    void scroll(int row) {
        constexpr int kRows = 150;
        if (!row) longest = 0;
        else longest = std::max(longest, ms_since(last_turn));
        if (row == kRows) {
            log << "scrolled " << kRows << " rows, longest time between two steps of 60 ms: " << longest << " ms\n";
            return wait_pictures("scrolled.png");
        }
        scroll_transformations(row);
        RedrawWindow(transformations_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        last_turn = Clock::now();
        const auto until = Clock::now() + milliseconds(60);
        wait_until([until] { return Clock::now() > until; }, [this, row] { scroll(row + 1); }, 60000, 10);
    }

    void shoot(const char* file) {
        const auto until = Clock::now() + milliseconds(900);
        wait_until([until] {
            // Under other windows it is not asked to paint by itself.
            RedrawWindow(transformations_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, [this, file] {
            Overlay view;
            view.bmp_path = (dir / "view.bmp").string();
            std::vector<Overlay> overlays;
            if (tool()->has_view() && tool()->surface()->save_frame(view.bmp_path, view.screen)) overlays.push_back(view);
            if (!save_window_png(transformations_top(), (dir / file).string(), overlays)) log << file << " FAILED\n";
            std::error_code ec;
            std::filesystem::remove(view.bmp_path, ec);
            next();
        }, 60000, 20);
    }
};

std::unique_ptr<TransformationsTour> g_tour;

} // namespace

void start_transformations_tour(App& app, const std::string& dir) { g_tour = std::make_unique<TransformationsTour>(app, dir); }
void stop_transformations_tour() { g_tour.reset(); }

} // namespace castlemist::shell
