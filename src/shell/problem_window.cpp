#include "problem_window.h"

#include "shell_tools.h"
#include "shell_win32.h"
#include "problem.h"

#include "castlemist/core/write_atomic.h"
#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_problem.h"
#include "castlemist/ui/shell_tools.h"
#include "castlemist/ui/theme.h"

#include <chrono>
#include <memory>

namespace castlemist::shell {
namespace {
namespace cm = castlemist::ui::shell;
using namespace std::chrono_literals;

struct ReportWindow {
    slint::ComponentHandle<cmproblem::ProblemWindow> ui = cmproblem::ProblemWindow::create();
    cm::ProblemReport snapshot;
    cm::Palette palette{};
    slint::Timer native, theme;
    HWND top = nullptr;

    void colours() {
        palette = cm::palette();
        apply_theme(ui->global<cmproblem::Theme>(), palette, icon_font_family());
        if (top) cm::apply_titlebar(top);
    }

    void preview(const slint::SharedString& note) {
        ui->set_result("");
        ui->set_report(slint::SharedString(std::string_view(snapshot.preview(to_wide(std::string(std::string_view(note)))))));
    }

    void save() {
        const auto text = ui->get_report();
        const auto path = cm::pick_save_file(top, L"Save problem report", L"Text file (*.txt)\0*.txt\0", L"txt", L"castlemist-report.txt");
        if (!path) return;
        std::string why;
        ui->set_result(core::write_atomic(*path, std::string_view(text), why) ? "Report saved." : "Could not save. Try another folder.");
    }

    void open(HWND owner, bool gpu, unsigned scale) {
        snapshot = cm::problem_report(gpu, scale);
        colours();
        preview(ui->get_note());
        ui->on_edited([this](slint::SharedString note) { preview(note); });
        ui->on_copy_report([this] {
            const auto text = ui->get_report();
            ui->set_result(copy_text(top, to_wide(std::string(std::string_view(text)))) ? "Report copied." : "Could not copy. Try again.");
        });
        ui->on_save([this] { save(); });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_problem_window(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
        ui->show();
        native.start(slint::TimerMode::Repeated, 10ms, [this, owner] {
            top = reinterpret_cast<HWND>(ui->window().win32_hwnd());
            if (!top) return;
            native.stop();
            make_window_opaque(top);
            castlemist::ui::pace_paints(top);
            if (owner) {
                SetWindowLongPtrW(top, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(owner));
                dress_tool_window(top, owner);
            }
        });
        theme.start(slint::TimerMode::Repeated, 500ms, [this] {
            if (!same_palette(cm::palette(), palette)) colours();
        });
    }
};
std::unique_ptr<ReportWindow> window;
} // namespace

void open_problem_window(HWND owner, bool gpu, unsigned scale) {
    if (window) {
        window->snapshot = cm::problem_report(gpu, scale);   // what is open now, the note stays
        window->preview(window->ui->get_note());
        if (window->top) raise_tool_window(window->top);
        return;
    }
    window = std::make_unique<ReportWindow>();
    window->open(owner, gpu, scale);
}

void close_problem_window() {
    if (!window) return;
    window->ui->hide();
    window.reset();
}

// The tour runs before startup, without loading preferences, opening the archive
// or asking the network for anything. Take Slint's pixels, never the desktop.
int problem_tour(const std::string& dir) {
    std::filesystem::create_directories(dir);
    castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Dark);
    open_problem_window(nullptr, false, 0);
    window->ui->set_note("I opened a model and the preview was blank.");
    window->preview(window->ui->get_note());
    slint::Timer timer;
    int step = 0, saved = 0;
    timer.start(slint::TimerMode::Repeated, 700ms, [&] {
        if (auto image = window->ui->window().take_snapshot()) {
            std::vector<uint8_t> rgba;
            for (const slint::Rgba8Pixel& p : *image) rgba.insert(rgba.end(), {p.r, p.g, p.b, uint8_t{255}});
            const auto path = std::filesystem::path(dir) / (step ? "report-light.png" : "report-dark.png");
            if (save_png_rgba(path.string(), image->width(), image->height(), rgba)) ++saved;
        }
        if (++step == 2) slint::quit_event_loop();
        else {
            castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);
            window->colours();
        }
    });
    slint::run_event_loop();
    timer.stop();
    close_problem_window();
    return saved == 2 ? 0 : 1;
}

} // namespace castlemist::shell
