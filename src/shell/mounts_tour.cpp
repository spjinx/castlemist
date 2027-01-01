/// @file
/// @brief CASTLEMIST_SHELL_MOUNTS_TOUR=<dir>: the screenshot tour of Tools > Mounts and more
///        (tool_windows.h).
///
/// Opens the window over the open archive, picks one of every kind, dyes one, seats riders, plays
/// moves and saves a model. Each stop writes a PNG into <dir>; mounts-tour.txt has the numbers.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_mounts.h"
#include "castlemist/ui/shell_riders.h"
#include "castlemist/ui/theme.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Tool = cm::MountTool;
using Kind = cm::MountKind;

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

class MountsTour {
public:
    MountsTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "mounts-tour.txt");
        steps = {
            [this] { open(); },
            [this] {
                wait_until([] { return tool()->row_count() > 0; }, [this] {
                    log << "the list after " << ms_since(opened) << " ms (reading took " << tool()->times().list << " ms)\n";
                    next();
                });
            },
            [this] {
                wait_until([] { return tool()->status().find("names") == std::string::npos && !tool()->busy() && tool()->view_note().empty(); }, [this] {
                    log << "names and the first model with its colors after " << ms_since(opened) << " ms: " << tool()->status() << "\n";
                    for (const Tool::SideRow& s : tool()->side()) log << "  " << s.label << ": " << s.count << "\n";
                    wait_pictures("first.png");
                }, 600000);
            },
            [this] { pick(Kind::Skyscale, 3, "skyscale.png"); },
            [this] { dye(); },
            [this] { dye_search(); },
            [this] {
                tool()->set_dye_filter("");
                tool()->own_dyes();
                settle([this] { shoot("own-dyes.png"); });
            },
            [this] { ride(Kind::Raptor, 0, castlemist::ripper::rider_race("Norn"), 1, "Run", "rider-raptor.png"); },
            [this] { ride(Kind::SiegeTurtle, 0, castlemist::ripper::rider_race("Charr"), 0, "Walk", "rider-turtle.png"); },
            [this] { ride(Kind::Skiff, 0, castlemist::ripper::rider_race("Human"), 1, "Run", "rider-skiff.png"); },
            [this] { ride(Kind::Glider, 1, castlemist::ripper::rider_race("Human"), 1, nullptr, "rider-glider.png"); },
            [this] { ride(Kind::Glider, 8, castlemist::ripper::rider_race("Asura"), 0, nullptr, "rider-glider-asura.png"); },
            [this] {
                tool()->set_rider(static_cast<int>(cm::RiderWho::Mine));
                log << "my character: " << tool()->rider_note() << "\n";
                tool()->set_rider(0);
                pick(Kind::Griffon, 7, nullptr);
            },
            [this] { move("Dive", 0.5f, "griffon-dive.png"); },
            [this] { pick(Kind::RollerBeetle, 2, "roller-beetle.png"); },
            [this] { pick(Kind::Warclaw, 2, "warclaw.png"); },
            [this] { move("Run", 4.0f, "warclaw-runs.png"); },   // long enough to be heard
            [this] { pick(Kind::JadeBot, 1, "jade-bot.png"); },
            [this] { pick(Kind::MailCarrier, 1, nullptr); },
            [this] { move("Send mail", 2.0f, "mail-carrier.png"); },
            [this] { pick(Kind::MailCarrier, 0, "mail-carrier-first.png"); },
            [this] { pick(Kind::Door, 0, nullptr); },
            [this] { move("Open", 0.2f, "door-opens.png"); },
            [this] { after(3000, "door-open.png"); },
            [this] { move("Close", 2.0f, "door-closed.png"); },
            [this] { pick(Kind::Door, 3, nullptr); },
            [this] { move("Open", 3.0f, "door-fourth.png"); },
            [this] { pick(Kind::FishingRod, 2, nullptr); },
            [this] { move("Cast", 1.5f, "fishing-rod.png"); },
            [this] { pick(Kind::Tool, 45, "gathering-tool.png"); },
            [this] { pick(Kind::Finisher, 3, nullptr); },
            [this] { move(nullptr, 1.5f, "finisher.png"); },
            [this] { pick(Kind::Other, 4, "chair.png"); },
            [this] {
                tool()->pick_side(cm::kEveryMountKind);
                mounts_search_box("dragon");
                log << "search \"dragon\": " << tool()->status() << "\n";
                wait_pictures("search.png");
            },
            [this] {
                mounts_search_box("zzzz nothing");
                shoot("nothing.png");
            },
            [this] {
                mounts_search_box("");
                castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                pick(Kind::Warclaw, 2, "light.png");
            },
            [this] {
                tool()->open_dye_slot(0);
                scroll_mounts(120);
                shoot("light-dyes.png");
            },
            [this] { several("models.png"); },
            [this] {
                resize(1280, 720);   // as small as it gets
                wait_pictures("small-models.png");
            },
            [this] { pick(Kind::Warclaw, 2, "small.png"); },
            [this] {
                resize(1440, 840);
                wait_pictures(nullptr);
            },
            [this] {
                scroll_mounts(0);
                tool()->set_dye(0, 1);
                settle([this] { save(false); });
            },
            [this] { save(true); },
            [this] {
                tool()->open_model();
                shoot_main("opened-dyed.png");
            },
            [this] {
                tool()->show("glider", 13);
                settle([this] {
                    log << "shown by number: " << tool()->picked().title << ", " << tool()->picked().line << "\n";
                    tool()->open_model();
                    shoot_main("opened-file.png");
                });
            },
            [this] {
                close_mounts_window();
                open();
            },
            [this] {
                wait_until([] { return tool()->row_count() > 0; }, [this] {
                    log << "opened again: the list after " << ms_since(opened) << " ms\n";
                    next();
                });
            },
        };
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] { next(); }, 180000);
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::function<void()>> steps;
    size_t at = 0;
    slint::Timer timer;
    Clock::time_point opened;

    static Tool* tool() { return mount_tool(); }

    void next() {
        log.flush();
        if (at < steps.size()) return steps[at++]();
        log << "done\n";
        log.close();
        cm::request_close();
    }
    void wait_until(std::function<bool()> cond, std::function<void()> then, int budget_ms = 60000, int every_ms = 5) {
        const auto start = Clock::now();
        timer.start(slint::TimerMode::Repeated, milliseconds(every_ms), [this, cond, then, start, budget_ms] {
            const bool late = Clock::now() - start > milliseconds(budget_ms);
            if (!cond() && !late) return;
            if (late) log << "  (waited " << budget_ms << " ms without the condition)\n";
            const auto go = then;   // stopping the timer lets go of this function
            timer.stop();
            go();
        });
    }
    void settle(std::function<void()> then) {
        wait_until([] { return !tool()->busy() && tool()->view_note().empty(); }, std::move(then), 180000);
    }

    void open() {
        // At the right edge of the screens, until it is see-through.
        const int right = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        place_mounts_window(right - 12, 40, 1440, 840);
        opened = Clock::now();
        mute_mounts();
        open_mounts_window();
        log << "window made in " << ms_since(opened) << " ms\n";
        wait_until([] { return tool() && mounts_top() && tool()->surface(); }, [this] {
            // See-through and under every other window: it is drawn whole there, and in nobody's way.
            const HWND w = mounts_top();
            SetWindowLongPtrW(w, GWL_EXSTYLE, GetWindowLongPtrW(w, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
            SetLayeredWindowAttributes(w, 0, 1, LWA_ALPHA);
            RECT work{};
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
            place_mounts_window(work.left + 40, work.top + 40, 1440, 840);
            SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            next();
        });
    }

    void wait_pictures(const char* file) {
        const auto until = Clock::now() + milliseconds(200);   // the grid asks when it is drawn
        wait_until([until] {
            RedrawWindow(mounts_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until && !tool()->pictures_waiting();
        }, [this, file] { file ? shoot(file) : next(); }, 60000, 15);
    }

    /// The one @p skip after the first of its kind.
    void pick(Kind kind, size_t skip, const char* file) {
        tool()->pick_side(static_cast<int>(kind));
        if (!tool()->row_count()) {
            log << cm::mount_kind_name(kind) << ": none\n";
            return next();
        }
        const auto t = Clock::now();
        tool()->pick(static_cast<int>(std::min(skip, tool()->row_count() - 1)));
        settle([this, t, file, kind] {
            const Tool::Picked& p = tool()->picked();
            log << cm::mount_kind_name(kind) << ": " << p.title << ", " << p.line << ", " << p.files << "; model in " << ms_since(t) << " ms ("
                << tool()->times().model << " on the worker), " << tool()->moves().size() << " moves, dyes " << tool()->can_dye() << " " << tool()->dye_note()
                << " " << tool()->view_text() << "\n   ";
            for (size_t i = 0; i < tool()->moves().size() && i < 14; ++i) log << " " << tool()->moves()[i].label << " [" << tool()->moves()[i].clip << "]";
            log << "\n";
            if (file) wait_pictures(file);
            else next();
        });
    }

    /// The first thing that has more than one model.
    void several(const char* file) {
        for (const Kind kind : {Kind::MailCarrier, Kind::Finisher, Kind::Tool, Kind::Other}) {
            tool()->pick_side(static_cast<int>(kind));
            for (size_t i = 0; i < tool()->row_count(); ++i) {
                tool()->pick(static_cast<int>(i));
                if (tool()->picked().models > 1) return pick(kind, i, file);
            }
        }
        next();
    }
    void resize(int w, int h) {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        place_mounts_window(work.left + 40, work.top + 40, w, h);
    }

    void dye() {
        tool()->open_dye_slot(0);
        const auto& all = tool()->palette();
        log << "palette of " << all.size() << " dyes, on cell " << tool()->palette_current() << "\n";
        if (!all.empty()) tool()->pick_dye(static_cast<int>(all.size() * 2 / 3));
        settle([this] {
            log << "dyed \"" << tool()->dyes()[0].name << "\" in " << tool()->times().dye << " ms\n";
            shoot("dyed.png");
        });
    }
    void dye_search() {
        tool()->set_dye_filter("sky");
        log << "dyes with \"sky\": " << tool()->palette().size() << "\n";
        shoot("dye-search.png");
    }

    void ride(Kind kind, size_t skip, int race, int sex, const char* label, const char* file) {
        tool()->set_rider(static_cast<int>(cm::RiderWho::First) + race * 2 + sex);
        tool()->pick_side(static_cast<int>(kind));
        tool()->pick(static_cast<int>(skip));
        settle([this, label, file] {
            log << file << ": " << tool()->picked().title << ", rider on " << tool()->rider_on() << " in " << tool()->times().rider << " ms " << tool()->rider_note() << "\n";
            move(label, 0.4f, file);
        });
    }

    /// Plays the move with this label (null: the first) and looks at it after @p seconds.
    void move(const char* label, float seconds, const char* file) {
        const auto& all = tool()->moves();
        const auto it = std::ranges::find_if(all, [&](const cm::MountMove& m) { return !label || m.label == label; });
        if (it == all.end()) log << file << ": no move \"" << (label ? label : "") << "\"\n";
        else tool()->pick_move(static_cast<int>(it - all.begin()));
        after(static_cast<int>(seconds * 1000), file);
    }
    void after(int ms, const char* file) {
        const auto until = Clock::now() + milliseconds(ms);
        wait_until([until] {
            RedrawWindow(tool()->surface()->window(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, [this, file] {
            tool()->set_playing(false);
            log << "  " << file << ": " << tool()->surface()->clip_name(tool()->surface()->clip()) << " at " << tool()->move_time() << " of " << tool()->move_length()
                << " s, sounds so far " << mount_sounds() << " " << tool()->rider_note() << "\n";
            shoot(file, [] { tool()->set_playing(true); });
        }, 60000, 10);
    }

    void save(bool fbx) {
        const std::filesystem::path to = dir / "export";
        std::error_code ec;
        std::filesystem::create_directories(to, ec);
        const auto t = Clock::now();
        tool()->save(fbx, (fbx ? to : to / "model.glb").string());
        wait_until([] { return !tool()->saving(); }, [this, t, fbx] {
            log << (fbx ? "fbx" : "glb") << " after " << ms_since(t) << " ms: " << tool()->status() << "\n";
            shoot(fbx ? "saved-fbx.png" : "saved.png");
        }, 600000);
    }

    /// The main window, once it has had time to show what it was asked to open.
    void shoot_main(const char* file) {
        const auto until = Clock::now() + milliseconds(9000);
        wait_until([until] { return Clock::now() > until; }, [this, file] {
            Overlay view;
            view.bmp_path = (dir / "view.bmp").string();
            std::vector<Overlay> overlays;
            if (cm::save_model_view(view.bmp_path, view.screen)) overlays.push_back(view);
            if (!save_window_png(app.top, (dir / file).string(), overlays)) log << file << " FAILED\n";
            std::error_code ec;
            std::filesystem::remove(view.bmp_path, ec);
            next();
        }, 60000, 50);
    }

    void shoot(const char* file, std::function<void()> then = {}) {
        const auto until = Clock::now() + milliseconds(700);
        wait_until([until] {
            // Under other windows it is not asked to paint by itself.
            RedrawWindow(mounts_top(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return Clock::now() > until;
        }, [this, file, then] {
            Overlay view;
            view.bmp_path = (dir / "view.bmp").string();
            std::vector<Overlay> overlays;
            if (tool()->has_view() && tool()->surface()->save_frame(view.bmp_path, view.screen)) overlays.push_back(view);
            if (!save_window_png(mounts_top(), (dir / file).string(), overlays)) log << file << " FAILED\n";
            std::error_code ec;
            std::filesystem::remove(view.bmp_path, ec);
            if (then) then();
            next();
        }, 60000, 20);
    }
};

std::unique_ptr<MountsTour> g_tour;

} // namespace

void start_mounts_tour(App& app, const std::string& dir) { g_tour = std::make_unique<MountsTour>(app, dir); }
void stop_mounts_tour() { g_tour.reset(); }

} // namespace castlemist::shell
