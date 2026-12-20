/// @file
/// @brief The command line's screenshot tour (shell_cli.h, make_cli_tour).
///
/// CASTLEMIST_SHELL_TOUR_CLI=<dir>: once an archive is open, shows Help >
/// Command-line reference (all of it, one command unfolded, the developer hooks),
/// the command bar with matches and with a whole line typed, the argument forms of
/// a reading and of a writing command, and the Output panel after `info` and
/// `lookup` ran on the open archive. Writes a PNG of each into <dir> with tour.txt
/// (what each step did, the runs' exit codes), then closes the application.
/// Nothing it runs writes a file. Driven from timers, never by blocking the loop.

#include "shell_app.h"
#include "shell_cli.h"
#include "shell_win32.h"

#include "castlemist/core/cli_reference.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>

namespace castlemist::shell {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

class CliTour {
public:
    CliTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)), g(a.ui->global<Cli>()) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "tour.txt");
        fit_on_screen();
        build();
        // With the index's tree when there is one; the plain list after a minute without.
        wait_until([this] { return cm::archive_loaded() && app.cat && app.cat->indexed && !app.list_busy; },
                   [this] {
                       log << "archive " << (cm::archive_loaded() ? "open" : "NOT open") << ", index " << (cm::index_open() ? "open" : "not open")
                           << ", catalogue " << (app.cat ? app.cat->rows() : 0) << " rows\n";
                       next();
                   },
                   60000);
    }

private:
    App& app;
    std::filesystem::path dir;
    const Cli& g;
    std::ofstream log;
    std::vector<std::function<void(std::function<void()>)>> steps;
    size_t at = 0;
    slint::Timer timer;

    void fit_on_screen() {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        const int w = std::min(1440, static_cast<int>(work.right - work.left) - 40);
        const int h = std::min(900, static_cast<int>(work.bottom - work.top) - 40);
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
    void wait_until(std::function<bool()> cond, std::function<void()> then, int budget_ms) {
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
    void shot(const char* name, std::function<void()> then) {
        wait_ms(600, [this, name, then] {
            const bool ok = save_window_png(app.top, (dir / name).string());
            log << "shot " << name << (ok ? " ok" : " FAILED") << "\n";
            log.flush();
            then();
        });
    }
    void type_in_bar(const std::string& text) {
        app.ui->set_search_text(slint::SharedString(std::string_view(text)));
        app.cli->on_search(text);
        app.ui->invoke_focus_search_at(static_cast<int>(text.size()));
        log << "bar \"" << text << "\": " << g.get_matches()->row_count() << " matches, note \""
            << std::string_view(g.get_bar_note().data(), g.get_bar_note().size()) << "\"" << (g.get_bar_note_error() ? " (refused)" : "") << "\n";
    }
    void report_run(const char* what) {
        if (app.cli->history().empty()) {
            log << what << ": NO run in the history\n";
            return;
        }
        const CliRunState& run = *app.cli->history().front();
        size_t links = 0;
        for (const cm::JsonRow& r : run.shown) links += r.link.empty() ? 0 : 1;
        log << what << ": \"" << run.line << "\" state " << run.state << " (1 = succeeded), exit " << run.exit_code << ", " << run.seconds
            << " s, " << (run.tree.is_json() ? "JSON" : "text") << ", " << run.shown.size() << " rows on show, " << links
            << " path links, " << run.log.size() << " message lines; history " << app.cli->history().size() << "\n";
    }

    void build() {
        namespace ref = castlemist::cli;
        steps.push_back([this](auto done) {
            // An entry on show, so the forms have a selection to fill in.
            app.activate(0, true);
            wait_until([this] { return app.applied_base != 0 && app.applied_base == app.selected_base; },
                       [this, done] {
                           log << "selected base " << app.selected_base << "\n";
                           done();
                       },
                       20000);
        });
        steps.push_back([this](auto done) {
            app.run_command("shell.cli-reference");
            log << "reference: " << g.get_cards()->row_count() << " commands in " << g.get_groups()->row_count() << " groups, "
                << ref::env_hooks().size() << " hooks\n";
            shot("01-reference.png", done);
        });
        steps.push_back([this](auto done) {
            g.set_reference_query("lookup");
            g.invoke_reference_filter();
            log << "reference search \"lookup\": " << g.get_cards()->row_count() << " commands\n";
            shot("02-reference-search.png", done);
        });
        steps.push_back([this](auto done) {
            g.set_reference_query("");
            g.set_reference_group(static_cast<int>(g.get_groups()->row_count()) - 1);
            g.invoke_reference_filter();
            log << "developer hooks: " << g.get_hooks()->row_count() << " listed, open " << (g.get_hooks_open() ? "yes" : "no") << "\n";
            shot("03-reference-hooks.png", done);
        });
        steps.push_back([this](auto done) {
            g.set_reference_open(false);
            app.run_command("shell.command-bar");
            type_in_bar("> look");
            shot("04-command-bar.png", done);
        });
        steps.push_back([this](auto done) {
            type_in_bar("> gw2dat_cli lookup --base-id " + std::to_string(app.selected_base));
            shot("05-command-bar-line.png", done);
        });
        steps.push_back([this](auto done) {
            // Refused: another program's line, and a flag the command does not have.
            type_in_bar("> cmd.exe /c dir");
            log << "  run_typed: " << (app.cli->run_typed("cmd.exe /c dir") ? "RAN (wrong)" : "refused") << "\n";
            type_in_bar("> lookup --no-such-flag 1");
            log << "  run_typed: " << (app.cli->run_typed("lookup --no-such-flag 1") ? "RAN (wrong)" : "refused") << "\n";
            shot("06-command-bar-refused.png", done);
        });
        steps.push_back([this](auto done) {
            app.cli->close_bar();
            if (const ref::Command* c = ref::find_command("gw2dat_cli", "lookup")) app.cli->open_form(cm::make_form(*c, app.cli->context()));
            log << "form lookup: " << g.get_fields()->row_count() << " fields, line \""
                << std::string_view(g.get_form_line().data(), g.get_form_line().size()) << "\"\n";
            shot("07-form.png", done);
        });
        steps.push_back([this](auto done) {
            const ref::Command* c = ref::find_command("gw2dat_cli", "extract");
            if (c) app.cli->open_form(cm::make_form(*c, app.cli->context()));
            log << "form extract (writes files, not run): " << (c ? "shown" : "NOT in the table") << ", line \""
                << std::string_view(g.get_form_line().data(), g.get_form_line().size()) << "\"\n";
            shot("08-form-writes.png", done);
        });
        steps.push_back([this](auto done) {
            g.invoke_form_cancel();
            const bool ok = app.cli->run_typed("gw2dat_cli info");
            log << "run info: " << (ok ? "started" : "NOT started") << "\n";
            wait_until([this] { return !app.cli->running(); },
                       [this, done] {
                           report_run("info");
                           shot("09-output-info.png", done);
                       },
                       60000);
        });
        steps.push_back([this](auto done) {
            const bool ok = app.cli->run_typed("lookup --base-id " + std::to_string(app.selected_base));
            log << "run lookup: " << (ok ? "started" : "NOT started") << "\n";
            wait_until([this] { return !app.cli->running(); },
                       [this, done] {
                           report_run("lookup");
                           shot("10-output-lookup.png", done);
                       },
                       60000);
        });
    }
};

std::shared_ptr<CliTour> make_cli_tour(App& app, const std::string& dir) { return std::make_shared<CliTour>(app, dir); }

} // namespace castlemist::shell
