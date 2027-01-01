/// @file
/// @brief CASTLEMIST_SHELL_NPC_TOUR=<dir>: the screenshot tour of the NPC catalogue as a
///        creature book (tool_windows.h).
///
/// Opens the window over the open archive and index, times the searches and the filters, then
/// shows the page and the skills of each creature of CASTLEMIST_TOOLS_TOUR_NPC (numbers with
/// commas) in the dark and the light theme, and plays one skill and the fight in the Skill preview. Each stop
/// writes a PNG into <dir>; npc-tour.txt has the counts, the pages and the times.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_npc.h"
#include "castlemist/ui/shell_skills.h"
#include "castlemist/ui/theme.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Tool = cm::NpcTool;

double since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

class NpcTour {
public:
    NpcTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "npc-tour.txt");
        const char* ids = std::getenv("CASTLEMIST_TOOLS_TOUR_NPC");
        std::istringstream list(ids && *ids ? ids : "17094,20968");   // a boss and a polar bear
        castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Dark);   // of this run only: nothing is saved
        steps = {[this] { open(); }, [this] { measure(); }, [this] { shoot("families.png"); },
                 [this] {
                     tool()->set_by_family(false);
                     shoot("bodies.png", [] { tool()->set_by_family(true); });
                 },
                 [this] {
                     tool()->set_rank(static_cast<int>(castlemist::npc::Rank::Legendary));
                     tool()->set_has_skills(true);
                     shoot("legendary.png", [] {
                         tool()->set_rank(-1);
                         tool()->set_has_skills(false);
                     });
                 }};
        std::vector<std::string> npcs;
        for (std::string id; std::getline(list, id, ',');) npcs.push_back(id);
        for (const bool light : {false, true}) {
            steps.push_back([this, light] {
                castlemist::ui::apply_theme(light ? castlemist::ui::ThemeMode::Light : castlemist::ui::ThemeMode::Dark);   // of this run only: nothing is saved
                next();
            });
            for (const std::string& id : npcs)
                for (const int tab : {0, 1}) steps.push_back([this, id, tab, light] { page(id, tab, light); });
        }
        if (!npcs.empty()) steps.push_back([this, id = npcs.front()] { follow_skill(id); });
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] { next(); }, 180000);
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::function<void()>> steps;
    size_t at = 0;
    slint::Timer timer;
    HWND had_focus = nullptr;   ///< the window in use before this tour's opened
    static constexpr int kLeft = 40, kTop = 40;   // on the main screen

    static Tool* tool() { return npc_tool(); }
    static void paint() { RedrawWindow(npc_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW); }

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
    // See-through and under every other window: it is drawn whole there, and in nobody's way.
    static void see_through(HWND w) {
        SetWindowLongPtrW(w, GWL_EXSTYLE, GetWindowLongPtrW(w, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
        SetLayeredWindowAttributes(w, 0, 1, LWA_ALPHA);
        SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    // A window that opens takes the keyboard: it goes back to whoever had it.
    void give_focus_back() {
        DWORD process = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &process);
        if (process == GetCurrentProcessId() && had_focus && IsWindow(had_focus)) SetForegroundWindow(had_focus);
        log << "keyboard " << (process == GetCurrentProcessId() ? "taken and given back" : "left alone") << "\n";
    }

    void open() {
        // At the right edge of the screens, until it is see-through.
        const int right = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        const RECT edge{right - 12, 40, 1400, 860};
        had_focus = GetForegroundWindow();
        const auto started = Clock::now();
        open_npc_window(app.top, &edge);
        log << "the opener took " << since(started) << " ms of the window's thread\n";
        wait_until([] { return tool() && npc_top(); }, [this, started] {
            see_through(npc_top());
            give_focus_back();
            place_tool_window(npc_top(), kLeft, kTop, 1400, 860);
            wait_until([] { return !tool()->busy() && !tool()->groups().empty(); }, [this, started] {
                log << "the list after " << since(started) << " ms | " << tool()->status() << "\n";
                wait_until([] { return !tool()->reading(); }, [this, started] {
                    log << "the names, families and skills after " << since(started) << " ms | " << tool()->status() << "\n";
                    next();
                }, 600000);
            }, 1500000);
        }, 60000);
    }

    // How long each search and filter holds the window's thread, with every creature in the list.
    void measure() {
        const auto timed = [this](const std::string& what, const std::function<void()>& act) {
            const auto t = Clock::now();
            act();
            const double tool_ms = since(t);
            paint();
            log << "  " << what << ": " << tool_ms << " ms, drawn after " << since(t) << " ms, " << tool()->npc_count() << " NPCs, " << tool()->groups().size()
                << " groups\n";
        };
        for (const char* words : {"u", "undead", "queen", "fireball", "16123", "no such words", ""})
            timed("search \"" + std::string(words) + "\"", [&] { tool()->set_filter(words); });
        timed("named only", [] { tool()->set_named_only(true); });
        timed("everything", [] { tool()->set_named_only(false); });
        timed("has skills", [] { tool()->set_has_skills(true); });
        timed("and a body", [] { tool()->set_has_model(true); });
        timed("and is a champion", [] { tool()->set_rank(static_cast<int>(castlemist::npc::Rank::Champion)); });
        tool()->set_rank(-1);
        tool()->set_has_model(false);
        timed("everything", [] { tool()->set_has_skills(false); });
        timed("by body", [] { tool()->set_by_family(false); });
        timed("by family", [] { tool()->set_by_family(true); });
        next();
    }

    void page(const std::string& id, int tab, bool light) {
        npc_search_box(id);
        npc_tab(tab);
        const auto started = Clock::now();
        tool()->set_filter(id);
        tool()->select_npc(0, true);
        wait_until([tab] {
            if (tool()->preview_busy()) return false;
            for (int i = 0; tab == 1 && i < static_cast<int>(tool()->skills().size()) && i < 12; ++i)
                if (!tool()->skill_icon(i)) return false;
            return true;
        }, [this, id, tab, light, started] {
            log << "NPC " << tool()->preview_id() << " after " << since(started) << " ms | " << tool()->preview_note() << "\n";
            if (!light && tab == 0)
                for (const Tool::AboutRow& r : tool()->about()) log << "    " << r.what << ": " << r.value << "\n";
            if (!light && tab == 1)
                for (size_t i = 0; i < tool()->skills().size() && i < 12; ++i) {
                    const auto* icon = tool()->skill_icon(static_cast<int>(i));
                    log << "    " << tool()->skills()[i].name << " | " << tool()->skills()[i].detail << (icon && icon->width ? " | icon" : "") << "\n";
                }
            shoot("npc-" + id + (tab ? "-skills" : "-page") + (light ? "-light" : "-dark") + ".png");
        }, 180000);
    }

    // A click on a skill plays it in the Skill preview, and "Watch it fight" the whole fight.
    void follow_skill(const std::string& id) {
        tool()->set_filter(id);
        tool()->select_npc(0, true);
        if (tool()->skills().empty()) return next();
        mute_skill_preview();
        const int right = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        place_skill_preview_window(right - 12, 40, 1280, 760);
        const std::string name = tool()->skills()[0].name;
        had_focus = GetForegroundWindow();
        tool()->open_skill(0);
        wait_until([] { return skill_preview_top() != nullptr; }, [this, name] {
            see_through(skill_preview_top());
            place_skill_preview_window(kLeft, kTop, 1280, 760);
            give_focus_back();
            shown_in_preview("skill-in-preview.png", name, [this] {
                tool()->watch_fight();
                shown_in_preview("fight-in-preview.png", "the fight", [this] { next(); });
            });
        });
    }
    void shown_in_preview(const std::string& file, const std::string& what, std::function<void()> then) {
        const auto ready = [] { return skill_preview_tool() && (skill_preview_tool()->stage().ready || !skill_preview_tool()->stage().error.empty()); };
        wait_until(ready, [this, file, what, then] {
            log << what << " in the Skill preview: " << skill_preview_tool()->detail().name << " | " << skill_preview_tool()->page().name << " | "
                << skill_preview_tool()->clock().total << " s " << skill_preview_tool()->stage().error << "\n";
            const auto until = Clock::now() + milliseconds(4000);
            wait_until([until] {
                RedrawWindow(skill_preview_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
                return Clock::now() > until;
            }, [this, file, then] {
                const bool ok = save_window_png(skill_preview_top(), (dir / file).string(), {});
                log << file << (ok ? "" : " FAILED") << "\n";
                then();
            });
        }, 400000);
    }

    void shoot(const std::string& file, std::function<void()> after = {}) {
        const auto until = Clock::now() + milliseconds(1500);
        wait_until([until] {
            paint();   // under other windows it is not asked to paint by itself
            return Clock::now() > until;
        }, [this, file, after] {
            // The 3D view as its renderer last drew it, pasted over the capture.
            std::vector<Overlay> overlays;
            Overlay o;
            o.bmp_path = (dir / "view.bmp").string();
            if (auto* s = tool()->surface(); s && s->has_model() && s->save_frame(o.bmp_path, o.screen)) overlays.push_back(o);
            const bool ok = save_window_png(npc_top(), (dir / file).string(), overlays);
            std::error_code ec;
            std::filesystem::remove(dir / "view.bmp", ec);
            log << file << (ok ? "" : " FAILED") << " | " << tool()->status() << "\n";
            if (after) after();
            next();
        });
    }
};

std::unique_ptr<NpcTour> g_tour;

} // namespace

void start_npc_tour(App& app, const std::string& dir) { g_tour = std::make_unique<NpcTour>(app, dir); }
void stop_npc_tour() { g_tour.reset(); }

} // namespace castlemist::shell
