/// @file
/// @brief The new-version line and the Settings card (shell_new_version.h).
///
/// CASTLEMIST_SHELL_NEW_VERSION_TOUR=<dir> shows both with a made-up release and made-up
/// settings (nothing is asked, read or saved), writes a PNG of each step into <dir>, dark
/// and light, and closes the application.

#include "shell_new_version.h"

#include "shell_app.h"
#include "shell_win32.h"
#include "shown_text.h"
#include "wiki_hook.h"

#include "castlemist/ui/shell_new_version.h"
#include "castlemist/ui/theme.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <vector>

namespace castlemist::shell {
namespace {

using std::chrono::milliseconds;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

/// The release after this program's, from an answer written here.
cm::NewVersionHost made_up_host(std::ofstream& log) {
    auto next = cm::parse_version(CASTLEMIST_VERSION_STRING).value_or(cm::VersionNumber{});
    ++next[2];
    const std::string body = R"({"draft":false,"prerelease":false,"tag_name":"v)" + cm::version_text(next) +
                             R"(","html_url":")" + cm::kReleasePages + "tag/v" + cm::version_text(next) + "\"}";
    auto numbers = std::make_shared<std::map<std::wstring, uint32_t>>();
    auto texts = std::make_shared<std::map<std::wstring, std::string>>();
    auto clock = std::make_shared<uint32_t>(1000000);
    cm::NewVersionHost h;
    h.now = [clock] { return *clock += 100; };
    h.read_number = [numbers](const wchar_t* name) -> std::optional<uint32_t> {
        const auto it = numbers->find(name);
        return it == numbers->end() ? std::nullopt : std::optional(it->second);
    };
    h.write_number = [numbers](const wchar_t* name, uint32_t v) { (*numbers)[name] = v; };
    h.read_text = [texts](const wchar_t* name) { return (*texts)[name]; };
    h.write_text = [texts](const wchar_t* name, const std::string& v) { (*texts)[name] = v; };
    h.may_ask = [] { return true; };
    h.ask = [body] { return castlemist::character::HttpResponse{200, body, ""}; };
    h.run = [](std::function<void()> work) { return work(), true; };
    h.open_page = [&log](const std::string& url) { log << "opens " << url << "\n"; };
    return h;
}

} // namespace

struct NewVersionPanel::Impl {
    App& app;
    std::ofstream log;                      // the tour's
    std::filesystem::path dir;
    std::vector<std::function<void()>> steps;
    size_t at = 0;
    slint::Timer timer;
    cm::NewVersionNotice notice;
    cm::NewVersionNotice::State shown;

    Impl(App& a, const char* tour)
        : app(a), notice(CASTLEMIST_VERSION_STRING, tour ? made_up_host(log) : cm::app_new_version_host()) {
        const auto& g = app.ui->global<NewVersion>();
        g.on_see_it([this] { notice.open_page(); });
        g.on_dismiss([this] { notice.dismiss(), show(); });
        g.on_switch_asked([this] { notice.set_on(!notice.state().on), show(); });
        g.on_check_now([this] { notice.check_now(), show(); });
        // The card's other switch.
        const auto& w = app.ui->global<Wiki>();
        w.set_on(cm::wiki_pages().on());
        w.on_switch_asked([this] {
            auto& pages = cm::wiki_pages();
            pages.set_on(!pages.on());
            wake_wiki();
            app.ui->global<Wiki>().set_on(pages.on());
        });
        g.set_names_on(cm::names_online());
        g.on_names_asked([this] {
            cm::set_names_online(!cm::names_online());
            app.ui->global<NewVersion>().set_names_on(cm::names_online());
        });
        show();
        if (tour) start_tour(tour);
    }

    void show() {
        const auto& s = notice.state();
        if (s == shown) return;
        shown = s;
        const auto& g = app.ui->global<NewVersion>();
        g.set_on(s.on);
        g.set_checking(s.checking);
        g.set_version(ss(s.version));
        g.set_answer(ss(s.answer));
        g.set_answer_newer(s.answer_newer);
    }

    // ---- the tour ----

    void start_tour(const char* folder) {
        dir = folder;
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "new-version-tour.txt");
        const auto& g = app.ui->global<NewVersion>();
        for (const bool light : {false, true}) {
            const std::string theme = light ? "light" : "dark";
            steps.push_back([light] {
                // Of this run only: nothing is saved.
                castlemist::ui::apply_theme(light ? castlemist::ui::ThemeMode::Light : castlemist::ui::ThemeMode::Dark);
            });
            steps.push_back([this, theme] { shoot("line-" + theme); });
            steps.push_back([this] { width(1000); });
            steps.push_back([this, theme] { shoot("line-1000px-" + theme); });
            steps.push_back([this] { width(1456), open(); });
            steps.push_back([this, theme] { shoot("settings-" + theme); });
            steps.push_back([this, &g] { g.invoke_check_now(); });
            steps.push_back([this, theme] { shoot("settings-newer-" + theme); });
            steps.push_back([this, &g] { g.set_settings_open(false); });
        }
        steps.push_back([this, &g] { g.invoke_see_it(), g.invoke_dismiss(); });
        steps.push_back([this] { shoot("line-closed"); });
        steps.push_back([this, &g] { open(), g.invoke_switch_asked(); });
        steps.push_back([this] { shoot("settings-off"); });
        timer.start(slint::TimerMode::Repeated, milliseconds(1500), [this] {
            if (!app.cat || !app.cat->indexed || app.ui->get_status_busy() || (at == 0 && shown.version.empty())) return;
            if (at < steps.size()) return steps[at++]();
            timer.stop();
            log << "done\n";
            log.close();
            cm::request_close();
        });
    }
    void open() { app.ui->global<NewVersion>().set_settings_open(true); }
    void width(int w) {
        RECT r{};
        GetWindowRect(app.top, &r);
        SetWindowPos(app.top, nullptr, 0, 0, w, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    void shoot(const std::string& name) {
        // Drawn by Slint itself: the window may be at the edge of the screen, or under others.
        bool ok = false;
        if (const auto picture = app.ui->window().take_snapshot()) {
            std::vector<uint8_t> rgba;
            rgba.reserve(static_cast<size_t>(picture->width()) * picture->height() * 4);
            for (const slint::Rgba8Pixel& p : *picture) rgba.insert(rgba.end(), {p.r, p.g, p.b, uint8_t{255}});
            ok = save_png_rgba((dir / (name + ".png")).string(), static_cast<int>(picture->width()), static_cast<int>(picture->height()), rgba);
        }
        log << name << (ok ? " ok" : " FAILED") << " | line \"" << shown.version << "\" | answer \"" << shown.answer << "\"\n";
        log.flush();
    }
};

NewVersionPanel::NewVersionPanel(App& app) {
    const char* tour = std::getenv("CASTLEMIST_SHELL_NEW_VERSION_TOUR");
    i_ = std::make_unique<Impl>(app, tour && *tour ? tour : nullptr);
}
NewVersionPanel::~NewVersionPanel() = default;

void NewVersionPanel::tick() {
    i_->notice.tick(!i_->app.ui->get_status_busy());
    i_->show();
}

void NewVersionPanel::open_settings() {
    i_->app.focus_shell();
    i_->open();
}

} // namespace castlemist::shell
