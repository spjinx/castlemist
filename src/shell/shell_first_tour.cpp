/// @file
/// @brief The short tour in the main window (shell_first_tour.h).
///
/// CASTLEMIST_SHELL_FIRST_TOUR=<dir> shows the offer and every step as a new user would see
/// them (nothing is read from or saved to the settings), light and dark, then in a small
/// window, writes a PNG of each into <dir>, and closes the application. With a Gw2.dat open it
/// shows a model first (CASTLEMIST_SHELL_TOUR_MODEL picks it).

#include "shell_first_tour.h"

#include "shell_app.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "castlemist/ui/shell_first_tour.h"
#include "castlemist/ui/theme.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <vector>

namespace castlemist::shell {
namespace {

using std::chrono::milliseconds;

slint::SharedString ss(std::string_view s) { return castlemist::shell::shown_text(s); }

/// A first start, for the pictures.
cm::FirstTourHost made_up_host(std::ofstream& log) {
    cm::FirstTourHost h = cm::app_first_tour_host();
    h.used_before = [] { return false; };
    h.may_offer = [] { return true; };
    h.keep_offered = [&log] { log << "the offer is saved as made\n"; };
    return h;
}

} // namespace

struct FirstTourPanel::Impl {
    App& app;
    std::ofstream log;   // the pictures'
    std::filesystem::path dir;
    std::vector<std::function<void()>> steps;
    size_t at = 0;
    uint32_t model = 0;
    slint::Timer timer;
    cm::FirstTour tour;
    cm::FirstTour::State shown;
    std::string text;    // the step's words on show

    Impl(App& a, const char* shots) : app(a), tour(shots ? made_up_host(log) : cm::app_first_tour_host()) {
        const auto& g = app.ui->global<FirstTour>();
        g.on_accept([this] { tour.accept(), show(); });
        g.on_decline([this] { tour.decline(), show(); });
        g.on_next([this] { tour.next(), show(); });
        g.on_back([this] { tour.back(), show(); });
        g.on_end([this] { tour.end(), show(); });
        g.on_place([](TourBox part, float win_w, float win_h, float card_w, float card_h) {
            const cm::TourSpot s = cm::tour_place({part.x, part.y, part.w, part.h}, win_w, win_h, card_w, card_h);
            TourSpot out{};
            out.framed = s.framed;
            out.frame = TourBox{};
            out.frame.x = s.frame.x, out.frame.y = s.frame.y, out.frame.w = s.frame.w, out.frame.h = s.frame.h;
            out.x = s.x, out.y = s.y;
            out.covers = s.covers;
            return out;
        });
        if (shots) start_shots(shots);
    }

    cm::TourFacts facts() const {
        cm::TourFacts f;
        f.archive = cm::archive_loaded();
        f.entry = app.ui->get_has_entry();
        for (size_t i = 0; i < app.actions->row_count(); ++i) f.can_export = f.can_export || app.actions->row_data(i)->id == "@export";
        return f;
    }

    void show() {
        const cm::FirstTour::State& s = tour.state();
        const auto& g = app.ui->global<FirstTour>();
        const bool began = s.running && !shown.running, ended = !s.running && shown.running;
        if (s.running) {
            const auto all = cm::first_tour_steps();
            const cm::TourStep& step = all[s.step];
            if (const std::string t = cm::tour_text(step, facts()); t != text || began || s.step != shown.step) {
                text = t;
                g.set_part(ss(step.part));
                g.set_title(ss(step.title));
                g.set_text(ss(t));
                g.set_count(ss(std::to_string(s.step + 1) + " of " + std::to_string(all.size())));
                g.set_first(s.step == 0);
                g.set_last(s.step + 1 == all.size());
            }
        }
        if (s == shown) return;
        shown = s;
        g.set_offer(s.offer);
        g.set_running(s.running);
        if (began || ended) app.focus_shell();
        if (began) app.ui->invoke_show_tour();
    }

    cm::TourScene scene() const {
        cm::TourScene s;
        s.busy = app.ui->get_status_busy();
        s.asking = !app.top || !IsWindowVisible(app.top) || IsIconic(app.top) || !IsWindowEnabled(app.top) ||
                   app.ui->get_overlay_open() || !tool_windows(app.top).empty();
        return s;
    }

    // ---- the pictures ----

    void start_shots(const char* folder) {
        dir = folder;
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "first-tour.txt");
        steps.push_back([this] { size(1456, 860); });
        steps.push_back([this] { theme(false); });
        steps.push_back([this] { shoot("offer-dark"); });
        steps.push_back([this] { theme(true); });
        steps.push_back([this] { shoot("offer-light"); });
        steps.push_back([this] { open_model(); });
        steps.push_back([this] {
            log << "the offer is " << (tour.state().offer ? "still there\n" : "away while the model loads\n");
            tour.state().offer ? app.ui->global<FirstTour>().invoke_accept() : start();
        });
        walk("light");
        steps.push_back([this] { theme(false), start(); });
        walk("dark");
        steps.push_back([this] { size(1000, 600), start(); });
        walk("small");
        steps.push_back([this] { log << "after the last step the tour runs: " << tour.state().running << "\n"; });
        // The keys: in the main window, and in the native view, which has them after a click into it.
        steps.push_back([this] {
            start();
            for (const char* k : {"\n", "\n", "\n"}) app.ui->window().dispatch_key_press_event(k);
            log << "Enter three times: step " << tour.state().step + 1 << "\n";
            if (const HWND core = cm::core_window()) PostMessageW(core, WM_KEYDOWN, VK_LEFT, 0);
        });
        steps.push_back([this] {
            log << "Left in the native view: step " << tour.state().step + 1 << "\n";
            app.ui->window().dispatch_key_press_event("\x1b");
            log << "Esc: the tour runs: " << tour.state().running << "\n";
        });
        // Every 1.5 s, so that a frame is drawn, and the fade is over, before each picture.
        timer.start(slint::TimerMode::Repeated, milliseconds(1500), [this] {
            if (!app.core_ready || app.ui->get_status_busy()) return;
            if (at == 2 && !tour.state().offer) return;   // the offer comes by itself
            if (model && app.applied_base != model) return;
            if (at < steps.size()) return steps[at++]();
            timer.stop();
            log << "done\n";
            log.close();
            cm::request_close();
        });
    }
    /// A picture of each step, then the end by the last step's own button.
    void walk(const std::string& what) {
        for (size_t i = 0; i < cm::first_tour_steps().size(); ++i) {
            steps.push_back([this, what, i] { shoot(what + "-" + std::to_string(i + 1) + "-" + cm::first_tour_steps()[i].part); });
            steps.push_back([this] { app.ui->global<FirstTour>().invoke_next(); });
        }
    }
    /// Of this run only: nothing is saved.
    static void theme(bool light) { castlemist::ui::apply_theme(light ? castlemist::ui::ThemeMode::Light : castlemist::ui::ThemeMode::Dark); }
    void size(int w, int h) {
        const float s = app.ui->window().scale_factor();
        SetWindowPos(app.top, nullptr, 0, 0, static_cast<int>(w * s), static_cast<int>(h * s), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    /// CASTLEMIST_SHELL_TOUR_MODEL, else the first creature with a name and a middling size.
    void open_model() {
        if (!app.cat) {
            log << "no Gw2.dat is open: the steps say what will be there\n";
            return;
        }
        const char* asked = std::getenv("CASTLEMIST_SHELL_TOUR_MODEL");
        uint32_t base = asked ? static_cast<uint32_t>(std::strtoul(asked, nullptr, 10)) : 0;
        const cm::Catalog& c = *app.cat;
        for (uint32_t r = 0; r < c.rows() && !base; ++r) {
            if (!cm::is_mesh_kind(c.kind_of_row(r)) || c.size[r] < 400000 || c.size[r] > 3000000) continue;
            const auto named = c.asset_names.find(r);
            if (named != c.asset_names.end() && named->second.path.find("Creature") != std::string::npos) base = c.base_id[r];
        }
        if (!base) return;
        model = base;
        log << "model " << base << "\n";
        app.open_base(base);
    }
    void shoot(const std::string& name) {
        RedrawWindow(app.top, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        std::vector<Overlay> overlays;
        Overlay o;
        o.bmp_path = (dir / "view.bmp").string();
        if (app.ui->get_has_entry() && !app.ui->get_overlay_open() && cm::save_model_view(o.bmp_path, o.screen)) overlays.push_back(o);
        const bool ok = save_window_png(app.top, (dir / (name + ".png")).string(), overlays);
        const auto& s = tour.state();
        log << name << (ok ? " ok" : " FAILED") << " | " << (s.offer ? "the offer" : s.running ? text : std::string("no tour")) << "\n";
        log.flush();
    }

    void start() { tour.start(), show(); }
};

FirstTourPanel::FirstTourPanel(App& app) {
    const char* shots = std::getenv("CASTLEMIST_SHELL_FIRST_TOUR");
    i_ = std::make_unique<Impl>(app, shots && *shots ? shots : nullptr);
}
FirstTourPanel::~FirstTourPanel() = default;

void FirstTourPanel::tick() {
    i_->tour.tick(i_->scene());
    i_->show();
}

void FirstTourPanel::start() { i_->start(); }

bool FirstTourPanel::running() const { return i_->tour.state().running; }

bool FirstTourPanel::key(unsigned vk) {
    if (!running()) return false;
    if (vk == VK_ESCAPE) i_->tour.key(cm::TourKey::End);
    else if (vk == VK_RETURN || vk == VK_RIGHT) i_->tour.key(cm::TourKey::Next);
    else if (vk == VK_LEFT) i_->tour.key(cm::TourKey::Back);
    else return false;
    i_->show();
    return true;
}

} // namespace castlemist::shell
