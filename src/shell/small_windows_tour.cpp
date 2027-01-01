/// @file
/// @brief CASTLEMIST_SHELL_SMALL_TOUR=<dir>: every tool window at its smallest size (tool_windows.h).
///
/// Opens the windows of the table in castlemist/ui/shell_windows.h one after the other, makes each as small as it lets
/// itself be made and saves <command>-dark.png and <command>-light.png. With <dir>/windows.txt only those of its lines:
/// "command", then "size=960x560" (of the program's own pixels, before the screen's scaling) for that size instead, "find=<words>" for what
/// the NPC catalogue, Mounts and more and All chat links show, "tab=" and "part=" for a tab or a line there (of Mounts and
/// more the first creature of several models, on that one), "name=" for the pictures' name.
/// small-tour.txt has the sizes.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_chat_links.h"
#include "castlemist/ui/shell_mounts.h"
#include "castlemist/ui/shell_npc.h"
#include "castlemist/ui/shell_windows.h"
#include "castlemist/ui/theme.h"

#include <algorithm>
#include <chrono>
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

struct Stop {
    std::string command, name, find;
    int width = 0, height = 0, tab = -1, part = -1;
};

class SmallTour {
public:
    SmallTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "small-tour.txt");
        if (std::ifstream in(dir / "windows.txt"); in) {
            for (std::string line; std::getline(in, line);) {
                std::istringstream words(line);
                Stop s;
                if (!(words >> s.command)) continue;
                for (std::string w; words >> w;) {
                    if (w.starts_with("size=")) std::sscanf(w.c_str(), "size=%dx%d", &s.width, &s.height);
                    else if (w.starts_with("find=")) s.find = w.substr(5);
                    else if (w.starts_with("name=")) s.name = w.substr(5);
                    else if (w.starts_with("tab=")) s.tab = std::atoi(w.c_str() + 4);
                    else if (w.starts_with("part=")) s.part = std::atoi(w.c_str() + 5);
                }
                stops.push_back(std::move(s));
            }
        } else {
            // Not those that ask for a file, go online or are no window of their own.
            static constexpr std::string_view kNot[] = {"tools.pose", "tools.map-window", "tools.homestead", "tools.setup", "tools.data-status",
                                                        "tools.download-names", "shell.settings"};
            for (const cm::WindowRow& w : cm::windows())
                if (std::ranges::find(kNot, w.id) == std::end(kNot)) stops.push_back({.command = std::string(w.id), .name = {}, .find = {}});
        }
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] { next(); }, 180000);
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<Stop> stops;
    size_t at = 0;
    slint::Timer timer;
    std::vector<HWND> before;
    HWND top = nullptr;

    void wait_until(std::function<bool()> cond, std::function<void()> then, int budget_ms) {
        const auto start = Clock::now();
        timer.start(slint::TimerMode::Repeated, milliseconds(50), [this, cond, then, start, budget_ms] {
            const bool late = Clock::now() - start > milliseconds(budget_ms);
            if (!cond() && !late) return;
            const auto go = then;   // stopping the timer lets go of this function
            timer.stop();
            go();
        });
    }
    void rest(int ms, std::function<void()> then) {
        const auto until = Clock::now() + milliseconds(ms);
        wait_until([this, until] {
            if (IsWindow(top)) RedrawWindow(top, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, std::move(then), ms + 10000);
    }
    static std::vector<HWND> tops() {
        std::vector<HWND> out;
        EnumWindows([](HWND w, LPARAM p) -> BOOL {
            DWORD process = 0;
            GetWindowThreadProcessId(w, &process);
            if (process == GetCurrentProcessId() && IsWindowVisible(w) && (GetWindowLongPtrW(w, GWL_STYLE) & WS_CAPTION) == WS_CAPTION)
                reinterpret_cast<std::vector<HWND>*>(p)->push_back(w);
            return TRUE;
        }, reinterpret_cast<LPARAM>(&out));
        return out;
    }

    void next() {
        log.flush();
        if (at >= stops.size()) {
            log << "done\n";
            log.close();
            return cm::request_close();
        }
        castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Dark);   // of this run only: nothing is saved
        before = tops();
        top = nullptr;
        app.run_command(stops[at].command);
        wait_until([this] {
            for (const HWND w : tops())
                if (std::ranges::find(before, w) == before.end()) top = w;
            return top != nullptr;
        }, [this] {
            if (!top) {
                log << stops[at].command << ": no window\n";
                ++at;
                return next();
            }
            rest(at ? 14000 : 30000, [this] { fill(); });   // the first one waits for the names too
        }, 20000);
    }

    void fill() {
        const Stop& s = stops[at];
        if (s.command == "tools.npc" && npc_tool()) {
            if (s.tab >= 0) npc_tab(s.tab);
            if (!s.find.empty()) {
                npc_search_box(s.find);
                npc_tool()->set_filter(s.find);
                npc_tool()->select_npc(0, true);
            }
        } else if (s.command == "tools.chat-links" && chat_links_tool() && !s.find.empty()) {
            chat_links_search_box(s.find);
            chat_links_tool()->search(s.find);
            return rest(3000, [this] {
                if (stops[at].part >= 0) chat_links_tool()->pick_part(stops[at].part);
                else if (chat_links_tool()->row_count()) chat_links_tool()->pick(0);
                rest(4000, [this] { small(); });
            });
        }
        if (cm::MountTool* t = s.command == "tools.mounts" && (s.part >= 0 || !s.find.empty()) ? mount_tool() : nullptr) {
            mute_mounts();
            t->pick_side(cm::kEveryMountKind);
            if (!s.find.empty()) mounts_search_box(s.find);
            size_t row = 0;
            while (s.part >= 0 && row + 1 < t->row_count() && t->at(row)->models.size() < 2) ++row;
            t->pick(static_cast<int>(row));
            if (s.part > 0) t->step_model(s.part);
            log << t->picked().title << ": " << t->picked().models << " models\n";
            return rest(12000, [this] { small(); });
        }
        rest(s.find.empty() ? 200 : 6000, [this] { small(); });
    }

    void small() {
        const Stop& s = stops[at];
        const double scale = GetDpiForWindow(top) / 96.0;
        const char* forced = std::getenv("SLINT_SCALE_FACTOR");
        const double k = forced && *forced ? std::atof(forced) : scale;
        RECT outer{}, inner{};
        GetWindowRect(top, &outer);
        GetClientRect(top, &inner);
        const int frame_w = outer.right - outer.left - inner.right, frame_h = outer.bottom - outer.top - inner.bottom;
        // What it stops at when its edge is dragged: a size set from here is not held back.
        MINMAXINFO least{};
        least.ptMinTrackSize = {60, 60};
        SendMessageW(top, WM_GETMINMAXINFO, 0, reinterpret_cast<LPARAM>(&least));
        const int w = s.width ? static_cast<int>(s.width * k) + frame_w : least.ptMinTrackSize.x;
        const int h = s.height ? static_cast<int>(s.height * k) + frame_h : least.ptMinTrackSize.y;
        SetWindowPos(top, nullptr, 20, 20, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
        rest(1800, [this, k] {
            RECT c{};
            GetClientRect(top, &c);
            log << stops[at].command << ": " << static_cast<int>(c.right / k + 0.5) << " x " << static_cast<int>(c.bottom / k + 0.5) << " at " << k * 100 << " %\n";
            shoot("dark");
            castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);
            rest(1800, [this] {
                shoot("light");
                PostMessageW(top, WM_CLOSE, 0, 0);
                rest(800, [this] {
                    ++at;
                    next();
                });
            });
        });
    }
    void shoot(const char* theme) {
        const Stop& s = stops[at];
        const std::string file = (s.name.empty() ? s.command : s.name) + "-" + theme + ".png";
        if (!save_window_png(top, (dir / file).string(), {})) log << file << " FAILED\n";
    }
};

std::unique_ptr<SmallTour> g_tour;

} // namespace

void start_small_windows_tour(App& app, const std::string& dir) { g_tour = std::make_unique<SmallTour>(app, dir); }
void stop_small_windows_tour() { g_tour.reset(); }

} // namespace castlemist::shell
