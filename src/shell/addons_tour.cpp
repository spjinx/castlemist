/// @file
/// @brief CASTLEMIST_SHELL_ADDONS_TOUR=<dir>: the screenshot tour of Tools > Add-ons (tool_windows.h).
///
/// Shows the list, switches every add-on in it on, opens a material of the archive and runs each
/// add-on that is for it. So it only starts with settings of its own (CASTLEMIST_KEY_DIR): what
/// the user has is never switched on by it. addons-tour.txt has what each one answered.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_addons.h"
#include "castlemist/ui/theme.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <utility>
#include <vector>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

constexpr uint32_t kMaterialFile = 157432;

class AddonsTour {
public:
    AddonsTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "addons-tour.txt");
        steps = {
            [this] {
                place_addon_windows(60, 60, 900, 640);
                open_addons_window();
                wait_until([] { return addons_top() && addon_tool() && addon_tool()->looked(); }, [this] { shoot(addons_top, "list-off.png"); });
            },
            [this] {
                for (const auto& r : addon_tool()->rows())
                    if (r.can_switch) {
                        addon_ask(r.id);
                        break;
                    }
                shoot(addons_top, "switch-on.png");
            },
            [this] {
                addon_ask({});
                for (const auto& r : addon_tool()->rows()) addon_tool()->switch_on(r.id);
                wait_until([] { return !addon_tool()->looking(); }, [this] { shoot(addons_top, "list-on.png"); });
            },
            [this] {
                const uint32_t before = app.applied_serial;
                app.open_base(cm::base_of_file_id(kMaterialFile));
                wait_until([this, before] { return app.applied_serial != before && cm::bytes_on_show(); }, [this] {
                    for (const auto& [id, name] : addon_buttons()) log << "button: " << id << " " << name << "\n";
                    for (const auto& o : addon_tool()->offers({"packfile", "AMAT"})) ids.push_back(o.id);
                    shoot([] { return static_cast<HWND>(nullptr); }, "main.png");
                });
            },
            [this] { run(0, ""); },
            [this] {
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                shoot(addons_top, "light-list.png");
            },
            [this] { run(0, "light-"); },
        };
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] { next(); }, 180000);
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::function<void()>> steps;
    std::vector<std::string> ids;
    size_t at = 0;
    slint::Timer timer;

    void next() {
        log.flush();
        if (at < steps.size()) return steps[at++]();
        log << "done\n";
        log.close();
        cm::request_close();
    }
    void wait_until(std::function<bool()> cond, std::function<void()> then, int budget_ms = 60000, int every_ms = 10) {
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

    /// One after another: a picture while it works when it takes long, then one of each part.
    void run(size_t i, const std::string& before) {
        if (i >= ids.size()) return next();
        addon_clicked("addon:" + ids[i], 0, 0);
        const auto until = Clock::now() + milliseconds(1500);
        const auto rest = [this, i, before] {
            wait_until([] { return !addon_tool()->run().running; }, [this, i, before] {
                const cm::AddonRun& r = addon_tool()->run();
                log << ids[i] << ": " << r.seconds << " s, " << r.parts.size() << " parts, error \"" << r.error << "\", left out \"" << r.notes << "\"\n";
                part(i, 0, before);
            });
        };
        wait_until([until] { return !addon_tool()->run().running || Clock::now() > until; }, [this, i, before, rest] {
            if (addon_tool()->run().running) shoot(addon_answer_top, before + "running-" + ids[i] + ".png", rest);
            else rest();
        });
    }
    void part(size_t i, size_t tab, const std::string& before) {
        const cm::AddonRun& r = addon_tool()->run();
        if (tab && tab >= r.parts.size()) return run(i + 1, before);
        addon_answer_tab(static_cast<int>(tab));
        shoot(addon_answer_top, before + ids[i] + "-" + std::to_string(tab) + ".png", [this, i, tab, before] { part(i, tab + 1, before); });
    }

    /// @p window null: the main window.
    void shoot(const std::function<HWND()>& window, const std::string& file, std::function<void()> then = {}) {
        const auto until = Clock::now() + milliseconds(900);
        const auto which = [this, window] { return window() ? window() : app.top; };
        wait_until([until, which] {
            // Under other windows it is not asked to paint by itself.
            RedrawWindow(which(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, [this, which, file, then = std::move(then)] {
            Overlay view;
            view.bmp_path = (dir / "view.bmp").string();
            std::vector<Overlay> overlays;
            if (which() == addon_answer_top() && addon_surface() && addon_surface()->save_frame(view.bmp_path, view.screen)) overlays.push_back(view);
            if (!save_window_png(which(), (dir / file).string(), overlays)) log << file << " FAILED\n";
            std::error_code ec;
            std::filesystem::remove(view.bmp_path, ec);
            if (then) then();
            else next();
        }, 60000, 20);
    }
};

std::unique_ptr<AddonsTour> g_tour;

} // namespace

void start_addons_tour(App& app, const std::string& dir) {
    const char* own = std::getenv("CASTLEMIST_KEY_DIR");
    if (own && *own) g_tour = std::make_unique<AddonsTour>(app, dir);
}
void stop_addons_tour() { g_tour.reset(); }

} // namespace castlemist::shell
