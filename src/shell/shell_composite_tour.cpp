/// @file
/// @brief The composite data viewer's screenshot tour (shell_composite.h,
///        make_composite_tour).
///
/// CASTLEMIST_SHELL_TOUR_COMPOSITE=<dir>: once the archive and its index are open,
/// opens the Composite and photographs the file's overview (its atlas layouts), a
/// race's overview, its parts with one part drawn, the parts filtered, and its
/// variants with one opened. Writes a PNG of each into <dir> with tour.txt (what the
/// viewer listed), and closes the application. Driven from timers, as the other
/// tours, never by blocking the event loop.
///
/// What to open, each optional:
///   CASTLEMIST_SHELL_TOUR_COMPOSITE_RACE    the race to show (default AsuraMale)
///   CASTLEMIST_SHELL_TOUR_COMPOSITE_FILTER  the parts filter to show (default "coat")

#include "shell_composite.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_catalog.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

class CompositeTour {
public:
    CompositeTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "tour.txt");
        log << std::unitbuf;
        fit_on_screen();
        build();
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; },
                   [this] {
                       log << "catalogue " << (app.cat ? app.cat->rows() : 0) << " rows\n";
                       next();
                   },
                   120000);
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::function<void(std::function<void()>)>> steps;
    size_t at = 0;
    slint::Timer timer;

    static std::string env(const char* name, const char* fallback) {
        const char* v = std::getenv(name);
        return v && *v ? v : fallback;
    }
    CompositeViewer& viewer() { return *app.composite; }

    void fit_on_screen() {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        const int w = std::min(1600, static_cast<int>(work.right - work.left) - 40);
        const int h = std::min(940, static_cast<int>(work.bottom - work.top) - 40);
        app.ui->window().set_maximized(false);
        app.ui->window().set_position(slint::PhysicalPosition({static_cast<int32_t>(work.left + 20), static_cast<int32_t>(work.top + 20)}));
        app.ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
        log << "window " << w << " x " << h << ", renderer " << (app.gpu ? "GPU" : "software") << "\n";
    }
    void next() {
        if (at >= steps.size()) {
            log << "done\n";
            log.flush();
            cm::request_close();
            return;
        }
        auto& s = steps[at++];
        s([this] { wait_ms(50, [this] { next(); }); });
    }
    void wait_ms(int ms, std::function<void()> then) { timer.start(slint::TimerMode::SingleShot, milliseconds(ms), std::move(then)); }
    void wait_until(std::function<bool()> cond, std::function<void()> then, int budget_ms = 60000) {
        const auto start = Clock::now();
        auto poll = std::make_shared<std::function<void()>>();
        *poll = [this, cond, then, start, budget_ms, poll] {
            const bool late = std::chrono::duration_cast<milliseconds>(Clock::now() - start).count() > budget_ms;
            if (late) log << "  (waited " << budget_ms << " ms without the condition)\n";
            if (cond() || late) then();
            else timer.start(slint::TimerMode::SingleShot, milliseconds(40), *poll);
        };
        (*poll)();
    }
    void wait_settled(std::function<void()> then) {
        const auto start = Clock::now();
        wait_until([this] { return viewer().settled(); }, [this, then, start] {
            wait_ms(150, [this, then, start] {
                if (!viewer().settled()) return wait_settled(then);
                log << "  settled after " << std::chrono::duration_cast<milliseconds>(Clock::now() - start).count() << " ms\n";
                then();
            });
        }, 120000);
    }
    /// The view with the inspector hidden, as wide as the window lets it be.
    void shot(const char* name, std::function<void()> then) {
        const bool was = app.ui->get_inspector_open();
        app.ui->set_inspector_open(false);
        wait_ms(800, [this, name, then, was] {
            const bool ok = save_window_png(app.top, (dir / name).string(), {});
            log << "shot " << name << (ok ? " ok" : " FAILED") << "\n";
            app.ui->set_inspector_open(was);
            wait_ms(200, then);
        });
    }
    uint32_t pick() {
        if (!app.cat) return 0;
        for (uint32_t r = 0; r < app.cat->rows(); ++r)
            if (app.cat->kind_of_row(r) == cm::Kind::Composite) return app.cat->base_id[r];
        return 0;
    }

    void build() {
        steps.push_back([this](auto done) {
            const uint32_t base = pick();
            log << "composite " << base << "\n";
            if (!base) return done();
            const auto asked = Clock::now();
            app.open_base(base);
            wait_until([this, base] { return app.applied_base == base; }, [this, done, asked] {
                log << "  entry applied after " << std::chrono::duration_cast<milliseconds>(Clock::now() - asked).count()
                    << " ms, viewer " << app.viewer_id << ", view kind " << app.view_kind << "\n";
                wait_settled(done);
            });
        });
        steps.push_back([this](auto done) {
            const cm::CompositeState* s = viewer().state();
            if (!s || !s->doc) {
                log << "  NOT read: " << (s ? s->error : std::string("no session")) << "\n";
                return done();
            }
            log << "  " << cm::composite_summary(*s->doc) << "\n";
            for (const cm::RaceRow& r : cm::composite_race_rows(*s->doc)) log << "  race " << r.name << ": " << r.counts << "\n";
            for (const cm::AtlasView& a : cm::composite_atlases(*s->doc->comp)) log << "  atlas " << a.name << ": " << a.facts << "\n";
            shot("01-overview-atlases.png", done);
        });
        steps.push_back([this](auto done) {
            const cm::CompositeState* s = viewer().state();
            if (!s || !s->doc) return done();
            const std::string want = env("CASTLEMIST_SHELL_TOUR_COMPOSITE_RACE", "AsuraMale");
            int race = 0;
            for (size_t r = 0; r < s->doc->comp->races.size(); ++r)
                if (s->doc->comp->races[r].name == want) race = static_cast<int>(r);
            viewer().select_race(race);
            log << "race " << race << " " << s->doc->comp->races[static_cast<size_t>(race)].name << ": "
                << viewer().sections().size() << " overview sections\n";
            for (const cm::OverviewSection& sec : viewer().sections())
                log << "  " << sec.title << " " << sec.count << " (" << sec.cells.size() << " cells)\n";
            shot("02-race-overview.png", done);
        });
        steps.push_back([this](auto done) {
            // Scrolled to the skin patterns and animation overrides (shot 18).
            app.ui->global<CompositeView>().set_overview_scroll_y(-360.0f);
            shot("03-race-overview-scrolled.png", done);
        });
        steps.push_back([this](auto done) {
            viewer().select_tab(1);
            log << "parts: " << viewer().part_rows().size() << " rows\n";
            viewer().click_part(0);
            wait_settled(done);
        });
        steps.push_back([this](auto done) {
            const cm::CompositeState* s = viewer().state();
            if (s && s->preview) log << "  part 0: " << s->preview->mesh_note << "; " << s->preview->texture_note << "\n";
            if (s && !s->preview_error.empty()) log << "  part 0 ERROR " << s->preview_error << "\n";
            shot("04-parts-preview.png", done);
        });
        steps.push_back([this](auto done) {
            const std::string f = env("CASTLEMIST_SHELL_TOUR_COMPOSITE_FILTER", "coat");
            app.ui->global<CompositeView>().set_filter(slint::SharedString(f));
            viewer().set_filter(f);
            log << "filter \"" << f << "\": " << viewer().part_rows().size() << " rows\n";
            if (!viewer().part_rows().empty()) viewer().click_part(0);
            wait_settled(done);
        });
        steps.push_back([this](auto done) {
            const cm::CompositeState* s = viewer().state();
            if (s && s->preview) log << "  first: " << s->preview->mesh_note << "; " << s->preview->texture_note << "\n";
            shot("05-parts-filtered.png", done);
        });
        steps.push_back([this](auto done) {
            app.ui->global<CompositeView>().set_filter("");
            viewer().set_filter("");
            viewer().select_tab(2);
            log << "variants: " << viewer().variant_rows().size() << " rows\n";
            if (!viewer().variant_rows().empty()) viewer().click_variant(0);
            shot("06-variants.png", done);
        });
        steps.push_back([this](auto done) {
            viewer().select_race(-1);
            app.ui->set_preview_width(560.0f);
            log << "narrow: preview pane 560 px\n";
            shot("07-overview-narrow.png", done);
        });
    }
};

} // namespace

std::shared_ptr<void> make_composite_tour(App& app, const std::string& dir) {
    if (!app.composite) return nullptr;
    return std::make_shared<CompositeTour>(app, dir);
}

} // namespace castlemist::shell
