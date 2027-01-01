/// @file
/// @brief CASTLEMIST_SHELL_FILE_COMPARE_TOUR=<dir>: the screenshot tour of Tools > Compare
///        (tool_windows.h).
///
/// Opens the window over the open archive and compares pairs of every kind. Each stop writes a
/// PNG into <dir>; file-compare-tour.txt has the results and times. Lines of <dir>/pairs.txt
/// ("name left right", base ids) add pairs of one's own.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_compare.h"
#include "castlemist/ui/theme.h"

#include <chrono>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Tool = cm::CompareTool;

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

// Of the archive of 2026: pairs that were seen to be what their names say. File ids.
constexpr uint32_t kSameMesh[2] = {68380, 65238};
constexpr uint32_t kSomeMeshes[2] = {74906, 242241};
constexpr uint32_t kNearlySame[2] = {1213059, 3132922};

class FileCompareTour {
public:
    FileCompareTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "file-compare-tour.txt");
        steps = {
            [this] { open(); },
            [this] { shoot("empty.png"); },
            [this] {
                compare_search_box(0, "raptor");
                log << "search \"raptor\": " << tool()->hits(0).size() << " hits\n";
                shoot("search.png");
            },
            [this] {
                compare_search_box(0, "68380");
                shoot("search-number.png");
            },
            [this] {
                tool()->close_hits(0);
                compare_search_box(0, "");
                files(kSameMesh, "models-same-mesh.png");
            },
            [this] { files(kSomeMeshes, "models-some-meshes.png"); },
            [this] {
                clip();
                shoot("models-clip.png", 700);
            },
            [this] { files(kNearlySame, "models-nearly-same.png"); },
            [this] {
                tool()->swap();
                settle("models-swapped.png");
            },
            [this] { tab(Tool::Tab::Fields, "models-fields.png"); },
            [this] { tab(Tool::Tab::Bytes, "models-bytes.png"); },
            [this] {
                tool()->set_tab(Tool::Tab::Look);
                next();
            },
        };
        std::ifstream in(dir / "pairs.txt");
        std::string name;
        uint32_t left = 0, right = 0;
        while (in >> name >> left >> right) steps.push_back([this, name, left, right] { own(name, left, right); });
        steps.push_back([this] {
            castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
            files(kSomeMeshes, "light-models.png");
        });
        steps.push_back([this] { tab(Tool::Tab::Fields, "light-fields.png"); });
        steps.push_back([this] {
            tool()->go(true);
            tool()->go(true);
            tab(Tool::Tab::Bytes, "light-bytes.png");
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
    Clock::time_point from;

    static Tool* tool() { return compare_tool(); }

    void next() {
        log.flush();
        if (at < steps.size()) {
            const auto step = steps[at++];   // a step may add to the list
            return step();
        }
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

    void open() {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        place_compare_window(right_edge(), 40, 1320, 820);   // at the right edge of the screens, until it is see-through
        from = Clock::now();
        open_compare_window();
        log << "window made in " << ms_since(from) << " ms\n";
        wait_until([] { return tool() && compare_top(); }, [this, work] {
            hide_under(compare_top());
            place_compare_window(work.left + 40, work.top + 40, 1320, 820);
            hide_under(compare_top());
            next();
        });
    }

    void pair(uint32_t left, uint32_t right) {
        from = Clock::now();
        tool()->set(0, left);
        tool()->set(1, right);
    }
    void files(const uint32_t (&f)[2], const char* file) {
        pair(cm::base_of_file_id(f[0]), cm::base_of_file_id(f[1]));
        settle(file);
    }

    /// When all of it is compared, its result goes to the log and a picture is taken.
    void settle(const std::string& file) {
        wait_until([] { return !tool()->busy(); }, [this, file] {
            const Tool::Times& t = tool()->times();
            log << file << ": " << tool()->title(0) << " | " << tool()->title(1) << ": " << tool()->words() << " [" << tool()->status() << "] after " << ms_since(from)
                << " ms (read " << t.read[0] << " + " << t.read[1] << ", facts " << t.facts << ", fields " << t.fields << ", bytes " << t.bytes << ")\n";
            for (int i : {0, 1})
                if (tool()->failed(i)) log << "  side " << i << ": " << tool()->about(i) << "\n";
            shoot(file);
        }, 180000);
    }

    void tab(Tool::Tab t, const std::string& file) {
        from = Clock::now();
        if (!tool()->has_tab(t)) {
            log << file << ": no such tab\n";
            return next();
        }
        tool()->set_tab(t);
        settle(file);
    }

    void clip() {
        const auto* r = tool()->result();
        if (!r || !r->model) return;
        for (const auto& c : r->model->clips)
            if (c.left && c.right) {
                log << "plays " << c.name << " on both\n";
                return compare_play(c.name);
            }
        log << "no clip both have\n";
    }

    /// Every way to look at one more pair.
    void own(const std::string& name, uint32_t left, uint32_t right) {
        std::vector<std::function<void()>> more{[this, name, left, right] {
            pair(left, right);
            settle(name + ".png");
        }, [this, name] {
            if (!tool()->result() || !tool()->result()->picture) return next();
            compare_picture_view(1, 0);
            shoot(name + "-wipe.png");
        }, [this, name] {
            if (!tool()->result() || !tool()->result()->picture) return next();
            compare_picture_view(3, 0);
            shoot(name + "-difference.png");
        }, [this, name] {
            if (!tool()->result() || !tool()->result()->picture) return next();
            compare_picture_view(0, 1, 4, 0.4f, 0.4f);
            shoot(name + "-alpha-close.png");
        }, [this, name] {
            if (tool()->result() && tool()->result()->picture) compare_picture_view(0, 0);
            tab(Tool::Tab::Fields, name + "-fields.png");
        }, [this, name] {
            if (!tool()->has_tab(Tool::Tab::Fields)) return next();
            tool()->set_changes_only(true);
            tool()->go(true);
            tool()->go(true);
            shoot(name + "-changes.png");
        }, [this, name] {
            tool()->set_changes_only(false);
            tab(Tool::Tab::Bytes, name + "-bytes.png");
        }, [this, name] {
            tool()->go(true);
            tool()->go(true);
            shoot(name + "-bytes-next.png");
        }, [this] {
            if (tool()->has_tab(Tool::Tab::Look)) tool()->set_tab(Tool::Tab::Look);
            next();
        }};
        steps.insert(steps.begin() + static_cast<ptrdiff_t>(at), more.begin(), more.end());
        next();
    }

    void shoot(const std::string& file, int wait_ms = 500) {
        const auto until = Clock::now() + milliseconds(wait_ms);
        wait_until([until] {
            // Under other windows it is not asked to paint by itself.
            RedrawWindow(compare_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, [this, file] {
            std::vector<Overlay> panes;   // the 3D pictures are no part of the window's own
            std::error_code ec;
            for (int i : {0, 1}) {
                castlemist::ui::ModelSurface* v = compare_view(i);
                Overlay o;
                o.bmp_path = (dir / ("view" + std::to_string(i) + ".bmp")).string();
                if (v && v->save_frame(o.bmp_path, o.screen)) panes.push_back(o);
            }
            if (!save_window_png(compare_top(), (dir / file).string(), panes)) log << file << " FAILED\n";
            for (const Overlay& o : panes) std::filesystem::remove(o.bmp_path, ec);
            next();
        }, 60000, 20);
    }
};

std::unique_ptr<FileCompareTour> g_tour;

} // namespace

void start_file_compare_tour(App& app, const std::string& dir) { g_tour = std::make_unique<FileCompareTour>(app, dir); }
void stop_file_compare_tour() { g_tour.reset(); }

} // namespace castlemist::shell
