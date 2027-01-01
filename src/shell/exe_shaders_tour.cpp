/// @file
/// @brief CASTLEMIST_SHELL_EXE_SHADERS_TOUR=<dir>: the screenshot tour of Tools > Shaders in the
///        game program (tool_windows.h).
///
/// Opens the window over the program beside the open archive, then walks it: a file that is no
/// program, the list with a water shader and its other pictures, a compute shader, the grid, a search, a shader that materials of
/// the archive share, that material in the main window, the pictures, a save of a few shaders
/// into <dir>, and the light theme. Each stop writes a PNG into <dir>; exe-shaders-tour.txt has
/// the counts and the times.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_material.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_exe_shaders.h"
#include "castlemist/ui/theme.h"

#include <chrono>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Tool = cm::ExeShaderTool;
constexpr int kWidth = 1280, kHeight = 800;

class ExeShadersTour {
public:
    ExeShadersTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "exe-shaders-tour.txt");
        steps = {
            [this] { open(); },
            [this] { search("water", [this] { pick(1, 0, "comparing.png"); }); },
            [this] {   // a file that is no program
                tool()->choose(dir / "exe-shaders-tour.txt");
                read([this] { shoot("failed.png"); });
            },
            [this] {
                tool()->start();
                read([this] { next(); });
            },
            [this] { wait_until([] { return !tool()->comparing(); }, [this] {
                log << "read in " << tool()->times().read << " ms, compared in " << tool()->times().compare << " ms\n" << tool()->status() << "\n";
                next();
            }, 600000); },
            [this] { search("", [this] { pick(cm::kExeAll, 3, "all.png"); }); },
            [this] { search("wtr", [this] { pick(1, 0, "water.png"); }); },
            [this] {   // on another shape, and another of its pictures
                tool()->pictures().pick_shape(castlemist::render::StandInShape::Box);
                wait_until([] { return look().shape == castlemist::render::StandInShape::Box || look().fixed_shape; }, [this] { shoot("shape.png"); });
            },
            [this] {
                const std::string other = look().views.empty() ? "" : look().views.back();
                tool()->pictures().pick_view(other);
                wait_until([other] { return look().view == other; }, [this] { shoot("view.png"); });
            },
            [this] { search("transformcount", [this] { pick(0, 0, "vertex.png"); }); },
            [this] { search("", [this] { pick(2, 0, "compute.png"); }); },
            [this] {
                show_exe_shaders_grid(true);
                tool()->pick_tab(cm::kExeAll);   // the small pictures are those of the list
                const auto started = Clock::now();
                wait_until([] { return tool()->pictures().small_count() >= tool()->shaders()->shaders.size(); }, [this, started] {
                    log << tool()->pictures().small_count() << " small pictures; the last of them after " << std::chrono::duration_cast<milliseconds>(Clock::now() - started).count() << " ms in the grid\n";
                    pick(1, 120, "grid.png");
                }, 300000);
            },
            [this] { pick(0, 200, "grid-vertex.png"); },
            [this] { pick(cm::kExeAll, 1100, "grid-end.png"); },
            [this] {
                show_exe_shaders_grid(false);
                next();
            },
            [this] { search("shadow", [this] { pick(0, 0, "search.png"); }); },
            [this] {
                search("", [this] {
                    tool()->sort_by(cm::ExeColumn::Materials);
                    pick(1, 0, "materials.png");
                });
            },
            [this] { open_material(); },
            [this] { pick(cm::kExePictures, 0, "picture.png"); },
            [this] { search("nothing is called this", [this] { pick(cm::kExeAll, -1, "nothing.png"); }); },
            [this] { save(); },
            [this] {
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                tool()->sort_by(cm::ExeColumn::Use);
                search("sky", [this] { pick(1, 0, "light.png"); });
            },
            [this] {
                show_exe_shaders_grid(true);
                search("", [this] { pick(1, 120, "grid-light.png"); });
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

    static Tool* tool() { return exe_shaders_tool(); }
    static const castlemist::render::ShaderPicture& look() { return tool()->pictures().picture(); }

    void next() {
        log.flush();
        if (at < steps.size()) return steps[at++]();
        log << "done\n";
        log.close();
        cm::request_close();
    }
    void wait_until(std::function<bool()> cond, std::function<void()> then, int budget_ms = 60000) {
        const auto start = Clock::now();
        timer.start(slint::TimerMode::Repeated, milliseconds(20), [this, cond, then, start, budget_ms] {
            const bool late = Clock::now() - start > milliseconds(budget_ms);
            if (!cond() && !late) return;
            if (late) log << "  (waited " << budget_ms << " ms without the condition)\n";
            const auto go = then;   // stopping the timer lets go of this function
            timer.stop();
            go();
        });
    }
    void read(std::function<void()> then) {
        wait_until([] { return !tool()->reading(); }, std::move(then));
    }

    // See-through and under every other window: it is drawn whole there, and in nobody's way.
    static void see_through(HWND w) {
        SetWindowLongPtrW(w, GWL_EXSTYLE, GetWindowLongPtrW(w, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
        SetLayeredWindowAttributes(w, 0, 1, LWA_ALPHA);
    }
    void open() {
        // At the right edge of the screens, until it is see-through.
        const int right = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        place_exe_shaders_window(right - 12, 40, kWidth, kHeight);
        const auto started = Clock::now();
        open_exe_shaders_window();
        wait_until([] { return tool() && exe_shaders_top() && !tool()->reading(); }, [this, started] {
            log << "window with its list after " << std::chrono::duration_cast<milliseconds>(Clock::now() - started).count() << " ms (read "
                << tool()->times().read << ")\n" << (tool()->failed() ? tool()->empty_text() : tool()->status()) << "\n";
            see_through(exe_shaders_top());
            RECT work{};
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
            place_exe_shaders_window(work.left + 40, work.top + 40, kWidth, kHeight);
            SetWindowPos(exe_shaders_top(), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            next();
        });
    }

    void search(const std::string& text, std::function<void()> then) {
        search_exe_shaders(text);
        log << "search \"" << text << "\":";
        for (const Tool::Tab& t : tool()->tabs()) log << " " << t.label << " " << t.count << ",";
        log << "\n";
        then();
    }
    void pick(int tab, int row, const char* file) {
        tool()->pick_tab(tab);
        tool()->pick(row);
        // (In the grid the rows on show ask for theirs a moment after it scrolled there.)
        const auto from = Clock::now() + milliseconds(400);
        wait_until([from] {
            RedrawWindow(exe_shaders_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > from && exe_shaders_text_ready() && !tool()->pictures().drawing() && !tool()->pictures().waiting();
        }, [this, file] { shoot(file); });
    }

    // The picked shader's first material, in the main window.
    void open_material() {
        if (tool()->picked().files.empty()) {
            log << "no material shares a shader\n";
            return next();
        }
        const cm::ExeMaterial m = tool()->picked().files[0];
        see_through(app.top);
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        SetWindowPos(app.top, HWND_BOTTOM, work.left + 40, work.top + 40, 1456, 900, SWP_NOACTIVATE);
        tool()->open_material(0);
        const auto until = Clock::now() + milliseconds(6000);
        wait_until([this, until] {
            RedrawWindow(app.top, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, [this, m] {
            const bool ok = save_window_png(app.top, (dir / "viewer.png").string(), {});
            log << "opened " << m.base << " at its shader " << m.shader << (ok ? "" : " (picture FAILED)");
            const cm::MaterialState* s = app.material ? app.material->state() : nullptr;
            const int on_show = app.material ? app.material->shader() : -1;
            const bool there = s && s->doc && on_show >= 0 && static_cast<size_t>(on_show) < s->doc->shaders.size();
            const auto& mine = tool()->shaders()->shaders[static_cast<size_t>(tool()->picked().shader)];
            log << "; the viewer shows " << (s ? s->base : 0) << " at shader " << on_show << ", "
                << (there && castlemist::extract::same_shader(s->doc->shaders[static_cast<size_t>(on_show)].blob, mine.view.blob) ? "the same one" : "ANOTHER ONE")
                << "\n";
            next();
        });
    }

    void save() {
        tool()->pick_tab(cm::kExeAll);
        search_exe_shaders("");
        const size_t rows = tool()->row_count();
        const auto started = Clock::now();
        tool()->save_all(dir);
        wait_until([rows] { return tool()->pictures().saving().done > rows / 3; }, [this, rows, started] {
            log << "picked while it saves: " << tool()->status() << "\n";
            tool()->pick(40);
            steps.insert(steps.begin() + static_cast<std::ptrdiff_t>(at), [this, rows, started] { saved(rows, started); });
            shoot("saving.png");
        }, 300000);
    }
    void saved(size_t rows, Clock::time_point started) {
        wait_until([] { return !tool()->saving(); }, [this, rows, started] {
            log << "saving " << rows << ": " << tool()->status() << " after "
                << std::chrono::duration_cast<milliseconds>(Clock::now() - started).count() << " ms\n";
            next();
        }, 900000);
    }

    void shoot(const char* file) {
        const auto until = Clock::now() + milliseconds(1200);
        wait_until([until] {
            // Under other windows it is not asked to paint by itself.
            RedrawWindow(exe_shaders_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, [this, file] {
            const Tool::Picked& p = tool()->picked();
            const bool ok = save_window_png(exe_shaders_top(), (dir / file).string(), {});
            log << file << (ok ? "" : " FAILED") << " | " << p.title << " | " << p.facts << " | " << p.use << " | " << p.why << " | " << p.places
                << " | " << p.materials << " | " << p.passes << " | look: " << castlemist::render::shader_picture_kind_name(look().kind) << ", " << look().view << ", " << look().note
                << " | " << p.files.size() << " links | " << tool()->status() << "\n";
            next();
        });
    }
};

std::unique_ptr<ExeShadersTour> g_tour;

} // namespace

void start_exe_shaders_tour(App& app, const std::string& dir) { g_tour = std::make_unique<ExeShadersTour>(app, dir); }
void stop_exe_shaders_tour() { g_tour.reset(); }

} // namespace castlemist::shell
