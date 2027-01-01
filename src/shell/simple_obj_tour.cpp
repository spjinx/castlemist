/// @file
/// @brief CASTLEMIST_SHELL_SIMPLE_OBJ_TOUR=<dir>: the simple .obj export, start to finish (simple_obj_window.h).
///
/// Opens each model of CASTLEMIST_SHELL_SIMPLE_OBJ_TOUR_BASES (base ids, commas between) in the main
/// view, runs the export's command, takes pictures of the window before and after, and saves
/// the file with the file window answered by the tour. simple-obj-tour.txt says what each became.

#include "simple_obj_window.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/model_surface.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <sstream>
#include <vector>

namespace castlemist::shell {
namespace {

namespace cm = castlemist::ui::shell;
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Then = std::function<void()>;

class SimpleObjTour {
public:
    SimpleObjTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "simple-obj-tour.txt");
        // Only a strip of the window shows, at the right edge of the screens.
        place_simple_obj_window(GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) - 12, 60);
        const char* list = std::getenv("CASTLEMIST_SHELL_SIMPLE_OBJ_TOUR_BASES");
        std::istringstream in(list ? list : "");
        for (std::string id; std::getline(in, id, ',');)
            if (const auto base = static_cast<uint32_t>(std::strtoul(id.c_str(), nullptr, 10))) bases.push_back(base);
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] { next(); }, 180000);
    }
    ~SimpleObjTour() { cm::SimpleObjTool::ask = old_ask; }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<uint32_t> bases;
    size_t at = 0;
    slint::Timer timer;
    std::function<std::optional<std::wstring>(HWND, const std::wstring&)> old_ask = cm::SimpleObjTool::ask;

    void wait_until(std::function<bool()> cond, Then then, int budget_ms) {
        const auto start = Clock::now();
        auto poll = std::make_shared<std::function<void()>>();
        *poll = [this, cond, then, start, budget_ms, poll] {
            const bool late = Clock::now() - start > milliseconds(budget_ms);
            if (late) log << "  (waited " << budget_ms << " ms without the condition)\n";
            if (cond() || late) then();
            else timer.start(slint::TimerMode::SingleShot, milliseconds(30), *poll);
        };
        (*poll)();
    }
    static bool idle() { return simple_obj_tool() && !simple_obj_tool()->busy(); }

    void next() {
        log.flush();
        if (at >= bases.size()) {
            log << "done\n";
            log.close();
            return cm::request_close();
        }
        const uint32_t base = bases[at++];
        app.open_base(base);
        wait_until([this, base] { return app.applied_base == base && cm::simple_obj_ready(); }, [this, base] {
            app.run_command("export.simple-obj");
            wait_until([] { return idle() && simple_obj_tool()->result(); }, [this, base] {
                if (!simple_obj_tool()) return next();
                show(std::to_string(base), 0);
            }, 60000);
        }, 60000);
    }

    /// The pictures: before, simple, simple in lines, very simple; then the file.
    void show(const std::string& name, int step) {
        cm::SimpleObjTool* t = simple_obj_tool();
        if (!t) return next();
        static constexpr const char* const kNames[] = {"-1-before.png", "-2-simple.png", "-3-lines.png", "-4-very-simple.png"};
        if (step == 4) return save(name);
        t->show_before(step == 0);
        t->show_lines(step == 2);
        if (step == 3) pick_simple_obj_choice(0);
        wait_until([] { return idle(); }, [this, name, step] {
            log << name << kNames[step] << ": " << simple_obj_tool()->result_text() << "\n" << simple_obj_tool()->note() << "\n";
            shot(name + kNames[step], [this, name, step] { show(name, step + 1); });
        }, 60000);
    }

    void save(const std::string& name) {
        cm::SimpleObjTool::ask = [path = (dir / (name + ".obj")).wstring()](HWND, const std::wstring&) -> std::optional<std::wstring> { return path; };
        simple_obj_tool()->save();
        wait_until([] { return idle(); }, [this, name] {
            log << name << ": " << simple_obj_tool()->status() << "\n";
            shot(name + "-5-saved.png", [this] {
                close_simple_obj_window();
                next();
            });
        }, 60000);
    }

    /// Lays the 3D picture, which Slint does not draw, over the window's.
    void add_view(std::vector<uint8_t>& rgba, int w, int h) {
        castlemist::ui::ModelSurface* s = simple_obj_tool() ? simple_obj_tool()->surface() : nullptr;
        const std::filesystem::path bmp = dir / "view.bmp";
        RECT place{};
        if (!s || !s->save_frame(bmp.string(), place)) return;
        std::vector<uint8_t> file;
        {
            std::ifstream f(bmp, std::ios::binary);
            file.assign(std::istreambuf_iterator<char>(f), {});
        }
        std::error_code ec;
        std::filesystem::remove(bmp, ec);
        if (file.size() < 54) return;
        const auto number = [&](size_t o) {
            int32_t v = 0;
            std::memcpy(&v, &file[o], 4);
            return v;
        };
        const int bw = number(18), bh = number(22), tall = std::abs(bh), row = (bw * 3 + 3) / 4 * 4;
        const auto from = static_cast<size_t>(number(10));
        if (bw <= 0 || file.size() < from + static_cast<size_t>(row) * static_cast<size_t>(tall)) return;
        MapWindowPoints(nullptr, simple_obj_top(), reinterpret_cast<POINT*>(&place), 2);
        for (int y = std::max(0, -static_cast<int>(place.top)); y < tall && place.top + y < h; ++y)
            for (int x = std::max(0, -static_cast<int>(place.left)); x < bw && place.left + x < w; ++x) {
                const uint8_t* p = &file[from + static_cast<size_t>(bh > 0 ? tall - 1 - y : y) * static_cast<size_t>(row) + static_cast<size_t>(x) * 3];
                uint8_t* q = &rgba[(static_cast<size_t>(place.top + y) * static_cast<size_t>(w) + static_cast<size_t>(place.left + x)) * 4];
                q[0] = p[2], q[1] = p[1], q[2] = p[0];
            }
    }

    /// The window as Slint draws it: most of it is off the screens, where Windows keeps no picture.
    void shot(const std::string& name, Then then) {
        timer.start(slint::TimerMode::SingleShot, milliseconds(700), [this, name, then] {
            const auto px = simple_obj_ui() ? simple_obj_ui()->take_snapshot() : std::nullopt;
            bool ok = false;
            if (px) {
                std::vector<uint8_t> rgba;
                rgba.reserve(static_cast<size_t>(px->width()) * px->height() * 4);
                for (const slint::Rgba8Pixel& p : *px) rgba.insert(rgba.end(), {p.r, p.g, p.b, 255});
                add_view(rgba, static_cast<int>(px->width()), static_cast<int>(px->height()));
                ok = save_png_rgba((dir / name).string(), static_cast<int>(px->width()), static_cast<int>(px->height()), rgba);
            }
            log << "window " << name << (ok ? " ok" : " FAILED") << std::endl;
            then();
        });
    }
};

std::unique_ptr<SimpleObjTour> g_tour;

} // namespace

void start_simple_obj_tour(App& app, const std::string& dir) { g_tour = std::make_unique<SimpleObjTour>(app, dir); }
void stop_simple_obj_tour() { g_tour.reset(); }

} // namespace castlemist::shell
