/// @file
/// @brief CASTLEMIST_SHELL_INDEX_TOUR=<dir>: updates an index from an older version as a user
/// does, from the Filters panel: once stopped, once to the end. Writes a PNG of each step into
/// <dir>, dark and light, and what the status bar said, and closes the application.

#include "shell_app.h"
#include "shell_similar.h"
#include "shell_win32.h"

#include "castlemist/ui/theme.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;

struct IndexTour {
    struct Step {
        std::function<bool()> ready;
        std::function<void()> act;
    };
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<Step> steps;
    size_t at = 0;
    int rest = 0;            // ticks since the last step
    std::string said;
    Clock::time_point start = Clock::now();
    slint::Timer timer;

    const FactFilters& facts() const { return app.ui->global<FactFilters>(); }
    bool idle() const { return app.cat && app.cat->indexed && !app.ui->get_status_busy(); }
    bool running() const { return app.index_build.running; }

    void node(std::string_view path) {
        for (int i = 0; app.cat && i < static_cast<int>(app.cat->nodes.size()); ++i)
            if (app.cat->path_of_node(i) == path) return app.select_node(i);
    }
    void line(const std::string& text) {
        log << std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count() / 1000.0 << "  " << text << "\n";
        log.flush();
    }
    void theme(bool light) {   // of this run only: nothing is saved
        castlemist::ui::apply_theme(light ? castlemist::ui::ThemeMode::Light : castlemist::ui::ThemeMode::Dark);
    }
    void shoot(const std::string& name) {
        bool ok = false;
        if (const auto picture = app.ui->window().take_snapshot()) {
            std::vector<uint8_t> rgba;
            rgba.reserve(static_cast<size_t>(picture->width()) * picture->height() * 4);
            for (const slint::Rgba8Pixel& p : *picture) rgba.insert(rgba.end(), {p.r, p.g, p.b, uint8_t{255}});
            ok = save_png_rgba((dir / (name + ".png")).string(), static_cast<int>(picture->width()),
                               static_cast<int>(picture->height()), rgba);
        }
        line(name + (ok ? " ok" : " FAILED") + " | " + std::string(std::string_view(facts().get_matches())) + " | " +
             std::string(std::string_view(facts().get_note())) + " | " +
             std::string(std::string_view(app.ui->global<SimilarView>().get_title())) + " | " +
             std::string(std::string_view(app.ui->global<MaterialsView>().get_notice_text())));
    }
    void then(std::function<void()> act) { steps.push_back({[] { return true; }, std::move(act)}); }
    void once(std::function<bool()> ready, std::function<void()> act) { steps.push_back({std::move(ready), std::move(act)}); }
    /// The models' list with its filter and one model's page, then the materials, in both looks.
    void both(const std::string& name) {
        then([this] { node("Models"); });
        then([this, name] { theme(false), shoot(name + "-models-dark"), theme(true); });
        then([this, name] { shoot(name + "-models-light"), node("Materials"); });
        then([this, name] { shoot(name + "-materials-light"), theme(false); });
        then([this, name] { shoot(name + "-materials-dark"), node("Models"); });
    }

    IndexTour(App& a, const char* folder) : app(a), dir(folder) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "index-tour.txt");
        once([this] { return idle(); }, [this] { node("Models / Meshes"); });
        then([this] {
            if (!facts().get_open()) facts().invoke_toggle();
            facts().invoke_edit_number(0, "50,000");
            if (app.rows->view && !app.rows->view->empty()) app.similar->show(app.cat->base_id[(*app.rows->view)[0]]);
        });
        once([this] { return idle(); }, [] {});
        both("old");
        then([this] { line("update"), facts().invoke_update_index(); });
        once([this] { return app.index_build.part >= 0 && app.index_build.can_stop; }, [this] {
            line("stop");
            app.ui->invoke_status_stop();
        });
        once([this] { return !running(); }, [this] { shoot("stopped"); });
        then([this] { line("update"), facts().invoke_update_index(); });
        once([this] { return app.index_build.part >= 0.3f; }, [] {});
        both("running");
        once([this] { return !running() && idle() && facts().get_matches() != ""; }, [this] { line("done"); });
        both("done");
        timer.start(slint::TimerMode::Repeated, std::chrono::milliseconds(200), [this] { tick(); });
    }

    void tick() {
        const std::string now(std::string_view(app.ui->get_status_task()));
        if (now != said) line("status: " + (said = now));
        if (at < steps.size()) {
            if (++rest < 6 || !steps[at].ready()) return;
            rest = 0;
            return steps[at++].act();
        }
        timer.stop();
        line("end");
        cm::request_close();
    }
};

} // namespace

std::shared_ptr<void> start_index_tour(App& app) {
    const char* folder = std::getenv("CASTLEMIST_SHELL_INDEX_TOUR");
    return folder && *folder ? std::make_shared<IndexTour>(app, folder) : nullptr;
}

} // namespace castlemist::shell
