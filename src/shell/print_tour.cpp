/// @file
/// @brief CASTLEMIST_SHELL_PRINT_TOUR=<dir>: Export for 3D printing, start to finish (print_window.h).
///
/// Makes a print of a character in the Character Ripper and of a model in the main view, each
/// through its own command, and saves it with the file window answered by the tour. Like the
/// photo tour it never runs with a real key: the character needs CASTLEMIST_RIPPER_FIXTURE and
/// CASTLEMIST_KEY_DIR. CASTLEMIST_SHELL_PRINT_TOUR_BASE=<base id>: the model. print-tour.txt
/// says what each became, and how long the window stood still.

#include "print_window.h"

#include "shell_app.h"
#include "shell_win32.h"
#include "tool_windows.h"

#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_character.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <vector>

namespace castlemist::shell {
namespace {

namespace cm = castlemist::ui::shell;
namespace eg = castlemist::exportgltf;
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Then = std::function<void()>;

long long ms_since(Clock::time_point t) { return std::chrono::duration_cast<milliseconds>(Clock::now() - t).count(); }

class PrintTour {
public:
    PrintTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "print-tour.txt");
        // Only a strip of each window shows, at the right edge of the screens.
        edge = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) - 12;
        place_print_window(edge, 60);
        if (const char* base = std::getenv("CASTLEMIST_SHELL_PRINT_TOUR_BASE"); base && *base) {
            steps.push_back([this, id = static_cast<uint32_t>(std::strtoul(base, nullptr, 10))](Then t) { open_model(id, t); });
            steps.push_back([this](Then t) { print("model", eg::PrintStand::Square, t); });
        }
        const char* fixture = std::getenv("CASTLEMIST_RIPPER_FIXTURE");
        const char* keys = std::getenv("CASTLEMIST_KEY_DIR");
        if (fixture && *fixture && keys && *keys) {
            cm::use_ripper_fixture(fixture);
            steps.push_back([this](Then t) { open_character(t); });
            steps.push_back([this](Then t) { print("character", eg::PrintStand::Round, t); });
        } else {
            log << "no fixture account: no character\n";
        }
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] { next(); }, 180000);
    }
    ~PrintTour() { cm::PrintTool::ask = old_ask; }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::function<void(Then)>> steps;
    size_t at = 0;
    slint::Timer timer, heart;
    Clock::time_point beat = Clock::now();
    int edge = 0;
    long long slowest = 0;   ///< the longest the event loop stood still, ms
    std::function<std::optional<std::wstring>(HWND, const std::wstring&)> old_ask = cm::PrintTool::ask;

    void next() {
        log.flush();
        if (at >= steps.size()) {
            log << "done\n";
            log.close();
            return cm::request_close();
        }
        const size_t i = at++;
        steps[i]([this] { next(); });
    }
    void wait_ms(int ms, Then then) { timer.start(slint::TimerMode::SingleShot, milliseconds(ms), std::move(then)); }
    void wait_until(std::function<bool()> cond, Then then, int budget_ms) {
        const auto start = Clock::now();
        auto poll = std::make_shared<std::function<void()>>();
        *poll = [this, cond, then, start, budget_ms, poll] {
            const bool late = ms_since(start) > budget_ms;
            if (late) log << "  (waited " << budget_ms << " ms without the condition)\n";
            if (cond() || late) then();
            else timer.start(slint::TimerMode::SingleShot, milliseconds(30), *poll);
        };
        (*poll)();
    }
    /// Lays the 3D picture, which Slint does not draw, over the window's.
    void add_view(std::vector<uint8_t>& rgba, int w, int h) {
        castlemist::ui::ModelSurface* s = print_tool() ? print_tool()->surface() : nullptr;
        const std::filesystem::path bmp = dir / "view.bmp";
        RECT at{};
        if (!s || !s->save_frame(bmp.string(), at)) return;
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
        MapWindowPoints(nullptr, print_top(), reinterpret_cast<POINT*>(&at), 2);
        for (int y = std::max(0, -static_cast<int>(at.top)); y < tall && at.top + y < h; ++y)
            for (int x = std::max(0, -static_cast<int>(at.left)); x < bw && at.left + x < w; ++x) {
                const uint8_t* p = &file[from + static_cast<size_t>(bh > 0 ? tall - 1 - y : y) * static_cast<size_t>(row) + static_cast<size_t>(x) * 3];
                uint8_t* q = &rgba[(static_cast<size_t>(at.top + y) * static_cast<size_t>(w) + static_cast<size_t>(at.left + x)) * 4];
                q[0] = p[2], q[1] = p[1], q[2] = p[0];
            }
    }
    /// The window as Slint draws it: most of it is off the screens, where Windows keeps no picture.
    void shot(const slint::Window* (*ui)(), const std::string& name, Then then) {
        wait_ms(700, [this, ui, name, then] {
            const auto px = ui() ? ui()->take_snapshot() : std::nullopt;
            bool ok = false;
            if (px) {
                std::vector<uint8_t> rgba;
                rgba.reserve(static_cast<size_t>(px->width()) * px->height() * 4);
                for (const slint::Rgba8Pixel& p : *px) rgba.insert(rgba.end(), {p.r, p.g, p.b, 255});
                if (ui == print_ui) add_view(rgba, static_cast<int>(px->width()), static_cast<int>(px->height()));
                ok = save_png_rgba((dir / name).string(), static_cast<int>(px->width()), static_cast<int>(px->height()), rgba);
            }
            log << "window " << name << (ok ? " ok" : " FAILED") << std::endl;
            then();
        });
    }

    void open_model(uint32_t base, Then then) {
        app.open_base(base);
        wait_until([this, base] { return app.applied_base == base && cm::print_source_ready(); }, [this, then] {
            app.run_command("export.print3d");
            then();
        }, 120000);
    }

    void open_character(Then then) {
        open_ripper_window(app.top);
        wait_until([] { return ripper_tool() != nullptr; }, [this, then] {
            place_tool_window(ripper_top(), edge, 40, 1500, 860);
            open_keys_window(ripper_top(), [] {
                if (cm::RipperTool* t = ripper_tool()) t->reload_keys();
            });
            wait_until([] { return keys_tool() != nullptr; }, [this, then] {
                keys_tool()->set_name("Fixture account");
                keys_tool()->set_field_text(L"00000000-FIXTURE-NOT-A-REAL-KEY-000000000000");
                keys_tool()->save();
                close_tool_window(keys_top());
                ripper_tool()->fetch_characters();
                wait_until([] { return !ripper_tool()->busy(); }, [this, then] {
                    ripper_tool()->select_character(0);
                    wait_until([] {
                        cm::RipperTool* t = ripper_tool();
                        return !t->busy() && t->has_character() && !t->preview_busy() && t->previews_done() > 0;
                    }, [this, then] {
                        shot(ripper_ui, "ripper.png", [this, then] {
                            ripper_print();
                            then();
                        });
                    }, 600000);
                }, 60000);
            }, 20000);
        }, 20000);
    }

    void print(const std::string& name, eg::PrintStand stand, Then then) {
        const auto drawn = [](cm::PrintTool::Picture what) {
            return [what] { return print_tool() && print_tool()->busy() == cm::PrintTool::Busy::No && print_tool()->picture() == what; };
        };
        slowest = 0;
        beat = Clock::now();
        heart.start(slint::TimerMode::Repeated, milliseconds(5), [this] {
            slowest = std::max(slowest, ms_since(beat));
            beat = Clock::now();
        });
        wait_until(drawn(cm::PrintTool::Picture::Before), [this, name, stand, drawn, then] {
            if (!print_tool()) return then();
            log << name << ": opening, the window waited " << slowest << " ms at most\n";
            shot(print_ui, name + "-1-choices.png", [this, name, stand, drawn, then] {
                eg::PrintOptions o = print_tool()->options();
                o.stand = stand;
                if (stand == eg::PrintStand::Square) o.glow = eg::PrintExtra::Separate;
                print_tool()->set_options(o);
                slowest = 0;
                beat = Clock::now();
                const auto start = Clock::now();
                print_tool()->make();
                shot(print_ui, name + "-2-making.png", [this, name, start, drawn, then] {
                    wait_until(drawn(cm::PrintTool::Picture::Finished), [this, name, start, then] {
                        heart.stop();
                        if (!print_tool()) return then();
                        log << name << ": " << ms_since(start) << " ms, the window waited " << slowest << " ms at most\n"
                            << print_tool()->result_text() << "\n" << print_tool()->left_out_text() << "\n" << print_tool()->status() << "\n";
                        shot(print_ui, name + "-3-made.png", [this, name, then] {
                            if (!print_tool()->result() || print_tool()->result()->extra.triangles.empty()) return save(name, then);
                            print_tool()->show_files(cm::PrintTool::Files::Separate);
                            shot(print_ui, name + "-3-separate.png", [this, name, then] { save(name, then); });
                        });
                    }, 600000);
                });
            });
        }, 60000);
    }

    void save(const std::string& name, Then then) {
        cm::PrintTool::ask = [path = (dir / (name + ".stl")).wstring()](HWND, const std::wstring&) -> std::optional<std::wstring> { return path; };
        print_tool()->save();
        wait_until([] { return !print_tool() || print_tool()->busy() == cm::PrintTool::Busy::No; }, [this, name, then] {
            if (print_tool()) log << name << ": " << print_tool()->status() << "\n";
            shot(print_ui, name + "-4-saved.png", [then] {
                close_print_window();
                then();
            });
        }, 60000);
    }
};

std::unique_ptr<PrintTour> g_tour;

} // namespace

void start_print_tour(App& app, const std::string& dir) { g_tour = std::make_unique<PrintTour>(app, dir); }
void stop_print_tour() { g_tour.reset(); }

} // namespace castlemist::shell
