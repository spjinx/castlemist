/// @file
/// @brief CASTLEMIST_SHELL_MENUS_TOUR (windows_panel.h): the menus, the hotbar and the start
///        page in pictures. Nothing is read from or saved to the settings.
///
/// Without a Gw2.dat it shows the page as a new user has it. With one it also opens a model
/// (CASTLEMIST_SHELL_TOUR_MODEL, else the first of the list) under the page, and some windows
/// from the hotbar.

#include "shell_app.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "windows_panel.h"

#include "castlemist/ui/shell_commands.h"
#include "castlemist/ui/theme.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <thread>
#include <vector>

namespace castlemist::shell {
namespace {

using std::chrono::milliseconds;

struct MenusTour {
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::function<void()>> steps;
    size_t at = 0;
    int waited = 0;
    slint::Timer timer;
    std::thread watcher;
    uint32_t model = 0;
    HWND first = nullptr;

    MenusTour(App& a, const std::string& folder) : app(a), dir(folder) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "menus.txt");
        start();
    }
    ~MenusTour() {
        if (watcher.joinable()) watcher.join();
    }

    void plan() {
        list_menus();
        const bool dat = cm::archive_loaded();
        const std::string is = dat ? "" : "-no-dat";
        const auto& g = app.ui->global<Windows>();
        add([this] { size(1456, 860), theme(castlemist::ui::ThemeMode::Dark); });
        add([this, is] { shoot("start-dark" + is); });
        add([this] { theme(castlemist::ui::ThemeMode::Light); });
        add([this, is] { shoot("start-light" + is); });
        add([this] { theme(castlemist::ui::ThemeMode::Custom, RGB(0xE8, 0x8A, 0x2A)); });
        add([this, is] { shoot("start-own-accent" + is); });
        add([this] { theme(castlemist::ui::ThemeMode::Dark), size(1000, 600); });
        add([this, is] { shoot("start-small" + is); });
        add([this] { menu(-1, "menu-folded"); });
        if (!dat) return;

        add([this] { size(1600, 900); });
        for (int i = 0; i < 8; ++i) add([this, i] { menu(i, "menu-" + std::to_string(i + 1)); });
        add([this, &g] { g.set_query("map"), g.invoke_query_edited("map"); });
        add([this] { shoot("search-dark"); });
        add([this, &g] { g.set_query(""), g.invoke_query_edited(""), g.invoke_pin("tools.recipes", true), g.invoke_pin("tools.museum", true); });
        add([this, &g] { g.invoke_pick_asked(), g.set_picker_open(true); });
        add([this] { shoot("add-dark"); });
        add([this] { theme(castlemist::ui::ThemeMode::Light); });
        add([this] { shoot("add-light"); });
        add([this, &g] { g.set_picker_open(false); });
        add([this] { open_model(); });
        add([this] { shoot("file-light"); });
        add([this] { theme(castlemist::ui::ThemeMode::Dark); });
        add([this] { shoot("file-dark"); });
        add([this] { app.run_command("shell.windows"); });
        add([this] { shoot("page-over-file"); });
        add([this] {
            app.ui->window().dispatch_key_press_event("\x1b");
            log << "Esc: the page over the file is " << (app.ui->global<Windows>().get_page_asked() ? "still there\n" : "away\n");
        });
        add([this] { shoot("file-again"); });
        add([this] { app.run_command("shell.hotbar"); });
        add([this] { shoot("no-hotbar"); });
        add([this] { app.run_command("shell.hotbar"); });
        for (const char* id : {"tools.collectibles", "tools.favorites"}) twice(id);
        add([this] {
            app.focus_shell();
            press(WM_SYSKEYDOWN, WM_SYSKEYUP, VK_F10, 0x44);
        });
        add([this] { press(WM_KEYDOWN, WM_KEYUP, VK_RIGHT, 0x14D); });
        add([this] { shoot("menu-keys"); });
        add([this] {
            app.run_command("shell.tour");
            for (int i = 0; i < 5; ++i) app.ui->global<FirstTour>().invoke_next();
        });
        add([this] { shoot("short-tour-menus"); });
        add([this] { size(1000, 600); });
        add([this] { shoot("short-tour-menu-folded"); });
        add([this] { app.ui->global<FirstTour>().invoke_end(); });
    }

    void add(std::function<void()> step) { steps.push_back(std::move(step)); }

    void start() {
        timer.start(slint::TimerMode::Repeated, milliseconds(1500), [this] {
            if (!app.core_ready || app.ui->get_status_busy()) return;
            if (steps.empty()) {   // a Gw2.dat may be on its way still
                if (cm::archive_loaded() || ++waited > 5) plan();
                return;
            }
            if (model && app.applied_base != model) return;
            if (at < steps.size()) return steps[at++]();
            timer.stop();
            log << "done\n";
            log.close();
            for (const HWND w : tool_windows(app.top)) PostMessageW(w, WM_CLOSE, 0, 0);
            cm::request_close();
        });
    }

    void list_menus() {
        const HMENU bar = cm::core_menu();
        for (int i = 0; i < GetMenuItemCount(bar); ++i) {
            wchar_t name[64]{};
            GetMenuStringW(bar, static_cast<UINT>(i), name, 64, MF_BYPOSITION);
            log << to_utf8(name) << ": " << cm::menu_command_ids(GetSubMenu(bar, i)).size() << " commands\n";
        }
    }

    /// Of this run only: nothing is saved.
    static void theme(castlemist::ui::ThemeMode mode, COLORREF accent = 0) { castlemist::ui::apply_theme(mode, accent); }

    /// A real key, as Windows sends it. @p scan: its place on the keyboard.
    void press(UINT down, UINT up, WPARAM key, LPARAM scan) {
        PostMessageW(app.top, down, key, 1 | scan << 16);
        PostMessageW(app.top, up, key, static_cast<LPARAM>(0xC0000001) | scan << 16);
    }

    void size(int w, int h) {
        const float s = app.ui->window().scale_factor();
        SetWindowPos(app.top, nullptr, 0, 0, static_cast<int>(w * s), static_cast<int>(h * s), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    void shoot(const std::string& name) {
        std::vector<Overlay> overlays;
        Overlay o;
        o.bmp_path = (dir / "window.bmp").string();
        if (save_window_controls(app.ui->window(), app.top, o.bmp_path, o.screen)) overlays.push_back(o);
        o.bmp_path = (dir / "view.bmp").string();
        if (app.ui->get_has_entry() && !app.ui->get_overlay_open() && cm::save_model_view(o.bmp_path, o.screen)) overlays.push_back(o);
        const bool ok = save_window_png(app.top, (dir / (name + ".png")).string(), overlays);
        log << name << (ok ? " ok" : " FAILED") << ", page " << app.ui->global<Windows>().get_page_asked() << ", file "
            << app.ui->get_has_entry() << "\n";
        log.flush();
    }

    /// The menu's own loop runs until it is closed: another thread takes the picture and closes it.
    void menu(int which, const std::string& name) {
        if (watcher.joinable()) watcher.join();
        watcher = std::thread([top = app.top, file = (dir / (name + ".png")).string()] {
            HWND popup = nullptr;
            for (int i = 0; i < 40 && !popup; ++i) {
                Sleep(50);
                popup = FindWindowW(L"#32768", nullptr);
                DWORD process = 0;
                if (popup && (GetWindowThreadProcessId(popup, &process), process != GetCurrentProcessId())) popup = nullptr;
            }
            Sleep(400);
            if (popup) save_window_png(popup, file);
            PostMessageW(top, WM_CANCELMODE, 0, 0);
        });
        app.show_menu(which, 100, 40);
        log << name << "\n";
    }

    void open_model() {
        const char* asked = std::getenv("CASTLEMIST_SHELL_TOUR_MODEL");
        uint32_t base = asked ? static_cast<uint32_t>(std::strtoul(asked, nullptr, 10)) : 0;
        for (uint32_t r = 0; app.cat && r < app.cat->rows() && !base; ++r)
            if (cm::is_mesh_kind(app.cat->kind_of_row(r)) && app.cat->size[r] > 400000) base = app.cat->base_id[r];
        if (!base) return;
        model = base;
        log << "model " << base << "\n";
        app.open_base(base);
    }

    /// Opens @p id from the hotbar two times: the second brings the same window to the front.
    void twice(const std::string& id) {
        add([this, id] { app.ui->global<Windows>().invoke_open(slint::SharedString(id)); });
        add([this] { first = tool_windows(app.top).empty() ? nullptr : tool_windows(app.top).front(); });
        add([this, id] { app.ui->global<Windows>().invoke_open(slint::SharedString(id)); });
        add([this, id] {
            const std::vector<HWND> open = tool_windows(app.top);
            log << id << " two times: " << open.size() << " window(s), " << (first && !open.empty() && open.front() == first ? "the same one\n" : "NOT the same one\n");
            for (const HWND w : open) PostMessageW(w, WM_CLOSE, 0, 0);
        });
        add([] {});   // it closes
    }
};

} // namespace

std::shared_ptr<void> make_menus_tour(App& app, const std::string& dir) { return std::make_shared<MenusTour>(app, dir); }

} // namespace castlemist::shell
