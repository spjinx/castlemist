/// @file
/// @brief CASTLEMIST_SHELL_EMBLEM_TOUR=<dir>: the screenshot tour of Tools > Guild emblem
///        (tool_windows.h).
///
/// Opens the window over the open archive and walks it: an emblem, other dyes, a search, the
/// smallest window, every model that takes an emblem and the light theme. <dir>/emblems.txt, when it is there, has a line for each
/// emblem to save as emblem-<line>.png: background, its dye, emblem, its two dyes, flips. It never
/// asks for a guild and never touches the clipboard.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_emblem.h"
#include "castlemist/ui/theme.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <vector>

namespace castlemist::shell {
namespace {

namespace rp = castlemist::ripper;
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Tool = cm::EmblemTool;

class EmblemTour {
public:
    EmblemTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "emblem-tour.txt");
        steps = {
            [this] { open(); },
            [this] { show({2, 40, {473, 673, 71}, rp::kFlipBackgroundX | rp::kFlipBackgroundY}, "window.png"); },
            [this] {
                tool()->set_every_dye(true);
                tool()->set_channel(1);
                tool()->set_under(cm::EmblemUnder::White);
                show({5, 239, {27, 146, 443}, rp::kFlipForegroundX}, "every-dye.png");
            },
            [this] {
                tool()->set_every_dye(false);
                tool()->set_under(cm::EmblemUnder::Clear);
                tool()->set_search(true, "13");
                show({0, 131, {27, 11, 443}, 0}, "search.png");
            },
            [this] {
                tool()->set_search(true, "");
                tool()->set_solid(false);
                place_emblem_window(kLeft, kTop, 960, 600);
                show({12, 60, {130, 443, 146}, 0}, "small.png");
            },
            [this] {
                place_emblem_window(kLeft, kTop, 1120, 720);
                tool()->set_solid(true);
                tool()->set_emblem({2, 40, {473, 673, 71}, rp::kFlipBackgroundX | rp::kFlipBackgroundY});
                on_model(1);
            },
            [this] {
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                place_emblem_window(kLeft, kTop, 1120, 720);
                tool()->set_solid(true);
                show({2, 40, {473, 673, 71}, rp::kFlipBackgroundX | rp::kFlipBackgroundY}, "light.png");
            },
            [this] {
                for (int i = 0; i < 3; ++i) tool()->random();
                tool()->back();
                show(tool()->emblem(), "random.png");
            },
            [this] { listed(); },
        };
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] { next(); }, 180000);
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::function<void()>> steps;
    std::vector<rp::Emblem> list;
    size_t at = 0;
    slint::Timer timer;
    static constexpr int kLeft = 40, kTop = 40;

    static Tool* tool() { return emblem_tool(); }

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
    static bool every_picture() {
        for (const bool foreground : {false, true})
            for (const uint32_t id : tool()->shown(foreground))
                if (id != Tool::kNone && !tool()->thumb(foreground, id).valid()) return false;
        return tool()->picture().valid();
    }

    // See-through and under every other window: it is drawn whole there, and in nobody's way.
    static void see_through(HWND w) {
        SetWindowLongPtrW(w, GWL_EXSTYLE, GetWindowLongPtrW(w, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
        SetLayeredWindowAttributes(w, 0, 1, LWA_ALPHA);
        SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    void open() {
        const int right = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        place_emblem_window(right - 12, 40, 1120, 720);
        const auto started = Clock::now();
        const auto since = [started] { return std::chrono::duration_cast<milliseconds>(Clock::now() - started).count(); };
        open_emblem_window();
        log << "the opener took " << since() << " ms\n";
        wait_until([] { return tool() && emblem_top() && tool()->ready() && tool()->picture().valid(); }, [this, since] {
            log << "the first emblem after " << since() << " ms, " << tool()->total(false) << " backgrounds, " << tool()->total(true) << " emblems, "
                << tool()->dyes().size() << " dyes: " << tool()->status() << "\n";
            see_through(emblem_top());
            place_emblem_window(kLeft, kTop, 1120, 720);
            wait_until([] { return every_picture(); }, [this, since] {
                log << "every small picture after " << since() << " ms\n";
                next();
            });
        }, 300000);
    }

    void set(const rp::Emblem& e, std::function<void()> then) {
        tool()->set_emblem(e);
        const auto start = Clock::now();
        wait_until([start] { return !tool()->busy() && Clock::now() - start > milliseconds(400); }, std::move(then));
    }
    void show(const rp::Emblem& e, const char* file) {
        set(e, [this, file] {
            RedrawWindow(emblem_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            const bool ok = save_window_png(emblem_top(), (dir / file).string(), {});
            log << file << (ok ? "" : " (picture FAILED)") << "\n";
            next();
        });
    }

    // Each model that takes an emblem, then the picture again.
    void on_model(int which) {
        tool()->show_on(which);
        if (which > static_cast<int>(std::size(rp::kEmblemModels))) {
            tool()->show_on(0);
            return next();
        }
        wait_until([] { return tool()->model_ready() && !tool()->busy(); }, [this, which] {
            const auto start = Clock::now();
            wait_until([start] { return Clock::now() - start > milliseconds(1200); }, [this, which] {
                RedrawWindow(emblem_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
                std::vector<Overlay> overlays;
                Overlay o;
                o.bmp_path = (dir / "view.bmp").string();
                if (tool()->surface() && tool()->surface()->save_frame(o.bmp_path, o.screen)) overlays.push_back(o);
                const std::string file = "model-" + std::to_string(which) + ".png";
                const bool ok = save_window_png(emblem_top(), (dir / file).string(), overlays);
                std::error_code ec;
                std::filesystem::remove(dir / "view.bmp", ec);
                log << file << " " << rp::kEmblemModels[which - 1].name << (ok && !overlays.empty() ? "" : " (picture FAILED)") << "\n";
                on_model(which + 1);
            });
        });
    }

    void listed() {
        std::ifstream in(dir / "emblems.txt");
        rp::Emblem e;
        for (int flips = 0; in >> e.background >> e.colors[0] >> e.foreground >> e.colors[1] >> e.colors[2] >> flips;) {
            e.flips = static_cast<uint8_t>(flips);
            list.push_back(e);
        }
        one(0);
    }
    void one(size_t i) {
        if (i >= list.size()) return next();
        set(list[i], [this, i] {
            const cm::ImagePixels& p = tool()->picture();
            const std::string file = "emblem-" + std::to_string(i + 1) + ".png";
            const bool ok = p.valid() && save_png_rgba((dir / file).string(), p.width, p.height, *p.rgba);
            log << file << (ok ? "" : " (FAILED)") << "\n";
            one(i + 1);
        });
    }
};

std::unique_ptr<EmblemTour> g_tour;

} // namespace

void start_emblem_tour(App& app, const std::string& dir) { g_tour = std::make_unique<EmblemTour>(app, std::filesystem::path(to_wide(dir))); }
void stop_emblem_tour() { g_tour.reset(); }

} // namespace castlemist::shell
