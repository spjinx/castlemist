/// @file
/// @brief CASTLEMIST_SHELL_ARCHIVE_TOUR (windows_panel.h): every tool window, eight at a time, while another
///        archive is opened and then the first one again. Pictures, the memory in use, and how many
///        archives' tables are in memory at each step.

#include "shell_app.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "tool_windows.h"
#include "windows_panel.h"

#include "castlemist/native/gw2dat.h"
#include "castlemist/ui/char_creator.h"
#include "castlemist/ui/shell_commands.h"
#include "castlemist/ui/shell_map_window.h"
#include "castlemist/ui/shell_windows.h"
#include "castlemist/ui/theme.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <vector>

#include <windows.h>
#include <psapi.h>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using std::chrono::seconds;

struct ArchiveTour {
    struct Step {
        seconds rest;   // after the step before
        std::function<void()> act;
    };
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::wstring first;
    std::vector<Step> steps;
    size_t at = 0;
    Clock::time_point since = Clock::now();
    slint::Timer timer, character;

    ArchiveTour(App& a, const std::string& folder) : app(a), dir(folder) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "archives.txt");
        plan();
        timer.start(slint::TimerMode::Repeated, milliseconds(500), [this] {
            if (!app.core_ready || app.ui->get_status_busy() || !cm::archive_loaded()) {
                since = Clock::now();
                return;
            }
            if (Clock::now() - since < steps[at].rest) return;
            steps[at++].act();
            since = Clock::now();
            if (at < steps.size()) return;
            timer.stop();
            log << "done\n";
            log.close();
            cm::request_close();
        });
    }

    void plan() {
        const char* const given = std::getenv("CASTLEMIST_SHELL_TOUR_SECOND");
        const std::wstring second = given ? std::filesystem::path(given).wstring() : std::wstring();
        const char* const only = std::getenv("CASTLEMIST_SHELL_TOUR_SET");
        steps.push_back({seconds(12), [this] {
            castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Dark, 0);
            first = cm::archive_path();
            note("no tool open");
        }});
        std::vector<std::vector<std::string>> rounds;
        for (const cm::WindowRow& w : cm::windows()) {
            const std::string id = w.id;
            if (only && (" " + std::string(only) + " ").find(" " + id + " ") == std::string::npos) continue;
            // These ask for a file, for an open model, or go online.
            if (w.needs != cm::WindowNeeds::Archive || id == "tools.homestead" || id == "tools.pose") continue;
            if (rounds.empty() || rounds.back().size() == 8) rounds.emplace_back();
            rounds.back().push_back(id);
        }
        for (size_t r = 0; r < rounds.size(); ++r) {
            const std::string name = std::to_string(r + 1);
            for (const std::string& id : rounds[r]) {
                steps.push_back({seconds(0), [this, id] { show(id); }});
                steps.push_back({seconds(5), [this, id] { note(id); }});
            }
            steps.push_back({seconds(25), [this, name] { shoot(name + "-first"); }});
            if (!second.empty()) {
                steps.push_back({seconds(0), [this, second] { open(second); }});
                steps.push_back({seconds(12), [this, name] { shoot(name + "-second"); }});
                steps.push_back({seconds(0), [this] { open(first); }});
                steps.push_back({seconds(35), [this, name] { shoot(name + "-again"); }});
            }
            if (r + 1 == rounds.size()) {
                steps.push_back({seconds(0), [] { castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light, 0); }});
                steps.push_back({seconds(4), [this] { shoot("again-light"); }});
            }
            steps.push_back({seconds(0), [this] {
                for (const HWND w : tool_windows(app.top)) PostMessageW(w, WM_CLOSE, 0, 0);
            }});
            steps.push_back({seconds(8), [this] { note("the tools closed"); }});
        }
    }

    // As the menu opens it; the Map Window with a homestead's map, Character Creation with a character.
    void show(const std::string& id) {
        if (id == "tools.map-window") return cm::map_open(3399578);
        app.run_command(id);
        if (id != "tools.character-editor") return;
        character.start(slint::TimerMode::Repeated, milliseconds(300), [this] {
            std::string error;
            if (!char_tool() || char_tool()->editor().races().empty()) return;
            character.stop();
            char_tool()->build(0, error);
        });
    }

    void open(const std::wstring& path) { log << (cm::open_archive(path) ? "opened " : "NOT opened ") << to_utf8(path) << "\n"; }

    void note(const std::string& what) {
        PROCESS_MEMORY_COUNTERS_EX m{};
        m.cb = sizeof m;
        GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof m);
        log << what << ": " << tool_windows(app.top).size() << " tools, " << (m.PrivateUsage >> 20) << " MB in use, "
            << open_dat_tables() << " archives' tables in memory, " << (app.cat ? app.cat->rows() : 0) << " rows in the list, "
            << (app.cat && app.cat->indexed ? "with" : "without") << " an index, character " << (char_tool() && char_tool()->live() ? "there" : "none") << "\n";
        log.flush();
    }

    void shoot(const std::string& name) {
        note(name);
        save_window_png(app.top, (dir / (name + "-0.png")).string());
        int n = 0;
        for (const HWND w : tool_windows(app.top)) {
            wchar_t title[128]{};
            GetWindowTextW(w, title, 128);
            const std::string file = name + "-" + std::to_string(++n) + ".png";
            log << "  " << file << " " << to_utf8(title) << (save_window_png(w, (dir / file).string()) ? "\n" : " FAILED\n");
        }
        log.flush();
    }
};

} // namespace

std::shared_ptr<void> make_archive_tour(App& app, const std::string& dir) { return std::make_shared<ArchiveTour>(app, dir); }

} // namespace castlemist::shell
