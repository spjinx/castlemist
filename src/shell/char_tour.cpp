/// @file
/// @brief CASTLEMIST_SHELL_CHAR_TOUR=<dir>: the screenshot tour of the Character
///        Creation window (tool_windows.h).
///
/// Opens it from its menu command, builds a race, plays a clip and holds a frame, walks
/// the pane's display modes, resizes, closes and reopens, with another tool window open
/// beside it. Each stop writes a PNG into <dir>; char-tour.txt says what happened, and
/// whether the main window's own Game 1:1 view stayed as it was. The characters are made
/// up here: no account, no key and no saved look is read.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/render/character_rig.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/ui/char_creator.h"
#include "castlemist/ui/char_wardrobe.h"

#include <chrono>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

namespace ce = castlemist::ui::char_editor;
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using Then = std::function<void()>;

class CharTour {
public:
    CharTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "char-tour.txt");
        build();
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] { next(); }, 180000);
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::function<void(Then)>> steps;
    size_t at = 0;
    slint::Timer timer;

    void next() {
        log.flush();
        if (at >= steps.size()) {
            log << "done\n";
            log.close();
            return cm::request_close();
        }
        const size_t i = at++;
        steps[i]([this] { next(); });
    }
    Clock::time_point from, last_tick;
    long long still_ms = 0;

    void wait_ms(int ms, Then then) { timer.start(slint::TimerMode::SingleShot, milliseconds(ms), std::move(then)); }
    void wait_until(std::function<bool()> cond, Then then, int budget_ms) {
        const auto start = Clock::now();
        auto poll = std::make_shared<std::function<void()>>();
        *poll = [this, cond, then, start, budget_ms, poll] {
            const bool late = std::chrono::duration_cast<milliseconds>(Clock::now() - start).count() > budget_ms;
            if (late) log << "  (waited " << budget_ms << " ms without the condition)\n";
            if (cond() || late) then();
            else timer.start(slint::TimerMode::SingleShot, milliseconds(50), *poll);
        };
        (*poll)();
    }
    void size(int w, int h) {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        place_tool_window(char_top(), work.left + 40, work.top + 40, w, h);
    }
    void shot(const std::string& name, Then then) {
        wait_ms(700, [this, name, then] {
            ce::CharCreator* t = char_tool();
            if (!t) {
                log << name << " FAILED (no window)\n";
                return then();
            }
            std::vector<Overlay> overlays;
            Overlay o;
            o.bmp_path = (dir / "view.bmp").string();
            if (t->save_frame(o.bmp_path, o.screen)) overlays.push_back(o);
            const bool ok = save_window_png(char_top(), (dir / name).string(), overlays);
            RECT wr{};
            GetWindowRect(char_top(), &wr);
            log << name << (ok ? " ok" : " FAILED") << " (" << (wr.right - wr.left) << " x " << (wr.bottom - wr.top) << ", 3D view "
                << (overlays.empty() ? "NOT captured" : "captured") << ", frames " << t->frames() << ") " << t->note() << "\n";
            std::error_code ec;
            std::filesystem::remove(dir / "view.bmp", ec);
            then();
        });
    }
    void open(Then then) {
        app.run_command("tools.character-editor");
        wait_until([] { return char_tool() != nullptr; }, then, 30000);
    }
    // Builds a race, and logs how long that took and the longest the window stood still meanwhile.
    void race(const char* name, Then then) {
        ce::CharCreator* t = char_tool();
        std::string error = "no such race";
        const auto& races = t->editor().races();
        for (size_t i = 0; i < races.size(); ++i)
            if (races[i] == name) t->build(static_cast<int>(i), error = {});
        char_show(0, -1);
        wait_free(
            [] { return !char_tool() || !char_tool()->building(); },
            [this, name = std::string(name), error, then] {
                const bool ok = char_tool() && char_tool()->live();
                log << "build " << name << (ok ? " ok" : " FAILED: " + error) << ", "
                    << std::chrono::duration_cast<milliseconds>(Clock::now() - from).count() << " ms, longest stop " << still_ms
                    << " ms\n";
                then();
            });
    }
    // Waits, and times the longest the window stood still meanwhile (still_ms).
    void wait_free(std::function<bool()> done, Then then) {
        from = last_tick = Clock::now();
        still_ms = 0;
        wait_until(
            [this, done] {
                const auto now = Clock::now();
                still_ms = std::max<long long>(still_ms, std::chrono::duration_cast<milliseconds>(now - last_tick).count());
                last_tick = now;
                return done();
            },
            std::move(then), 120000);
    }
    // The main window's own view must hold nothing of the editor's.
    void main_view() {
        log << "main window's Game 1:1 view holds a character: "
            << (castlemist::gw2bgfxview::character_mode() ? "YES (wrong)" : "no") << ", views open: "
            << castlemist::gw2bgfxview::view_count() << "\n";
    }
    // Types in the wardrobe's search box; waits for the list and its icons.
    void find(castlemist::render::character::Slot slot, const std::string& query, Then then) {
        char_show(2, static_cast<int>(slot));
        wait_until(
            [] {
                using State = ce::CharWardrobe::State;
                return !char_wardrobe() || char_wardrobe()->state() == State::Ready || char_wardrobe()->state() == State::NoNames;
            },
            [this, slot, query, then] {
                const auto t = Clock::now();
                char_find(query);
                log << "find \"" << query << "\" for " << castlemist::render::character::slot_label(slot) << ": " << char_found()
                    << " of " << (char_wardrobe() ? char_wardrobe()->rows().size() : 0) << " skins, "
                    << std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - t).count() << " us "
                    << (char_wardrobe() ? char_wardrobe()->note() : "") << "\n";
                wait_ms(1200, then);
            },
            180000);
    }
    void wear(castlemist::render::character::Slot slot, const std::string& query, Then then) {
        find(slot, query, [this, slot, query, then] {
            const auto found = char_wardrobe() ? ce::find_in_wardrobe(char_wardrobe()->rows(), slot, query) : std::vector<uint32_t>{};
            char_wear(0);
            const std::string name = found.empty() ? "nothing" : ce::wardrobe_name(char_wardrobe()->rows()[found[0]]);
            wait_free([] { return !char_tool() || !char_tool()->changing(); }, [this, slot, name, then] {
                log << "  " << name << ": wears model " << char_tool()->editor().equipped(slot) << ", "
                    << std::chrono::duration_cast<milliseconds>(Clock::now() - from).count() << " ms, longest stop " << still_ms << " ms\n";
                then();
            });
        });
    }
    void mode(ce::PaneMode m, const std::string& name, Then then) {
        char_tool()->set_mode(m);
        char_show(0, -1);
        wait_until([] { return !char_tool() || !char_tool()->busy(); }, [this, name, then] { shot(name, then); }, 120000);
    }

    void build() {
        steps.push_back([this](Then then) {
            open([this, then] {
                size(1080, 720);
                shot("01-empty.png", then);
            });
        });
        steps.push_back([this](Then then) {
            race("HumanFemale", [this, then] {
                main_view();
                shot("02-built.png", then);
            });
        });
        // The Face page, one slider moved.
        steps.push_back([this](Then then) {
            char_tool()->editor().set_face_slider("Jaw Width", 1.0f);
            char_show(3, -1);
            shot("30-face-page.png", [this, then] {
                char_tool()->editor().reset_face();
                char_show(0, -1);
                then();
            });
        });
        steps.push_back([this](Then then) {
            ce::CharCreator* t = char_tool();
            std::vector<std::string> names;
            for (int i = 0; i < t->editor().clip_count(); ++i) names.push_back(t->editor().clip_name(i));
            const int idle = castlemist::ui::preview::idle_clip(names);
            t->play_clip(idle);
            wait_ms(1500, [this, then] {
                ce::CharCreator* t = char_tool();
                log << "clip " << t->editor().clip_label(t->clip()) << " after 1.5 s: " << ce::frame_text(t->frame(), t->frame_count())
                    << (t->playing() ? ", playing\n" : ", NOT playing\n");
                t->pause_on_frame(12);
                char_show(0, static_cast<int>(castlemist::render::character::Slot::Chest));
                log << "held: " << ce::frame_text(t->frame(), t->frame_count()) << "\n";
                shot("03-frame-held.png", then);
            });
        });
        steps.push_back([this](Then then) { mode(ce::PaneMode::Full, "04-full.png", then); });
        steps.push_back([this](Then then) {
            log << "after the switch: " << ce::frame_text(char_tool()->frame(), char_tool()->frame_count()) << "\n";
            char_tool()->set_skeleton(true);
            mode(ce::PaneMode::Wireframe, "05-wire-skeleton.png", then);
        });
        steps.push_back([this](Then then) {
            char_tool()->set_skeleton(false);
            char_tool()->set_grid(false);
            mode(ce::PaneMode::Shader, "06-shader-no-grid.png", then);
        });
        steps.push_back([this](Then then) {
            size(1440, 860);
            char_tool()->set_mode(ce::PaneMode::Game11);
            char_show(1, -1);
            shot("07-large-meshes.png", then);
        });
        // Started without a name file: the button that gets the names, and the list as they come in.
        steps.push_back([this](Then then) {
            using Slot = castlemist::render::character::Slot;
            find(Slot::Head, "", [this, then] {
                using State = ce::CharWardrobe::State;
                if (!char_wardrobe() || char_wardrobe()->state() != State::NoNames) return then();
                shot("22-no-names.png", [this, then] {
                    char_get_names();
                    log << "download: " << char_wardrobe()->note() << "\n";
                    shot("23-downloading.png", [this, then] {
                        wait_free([] { return !char_wardrobe() || char_wardrobe()->state() == State::Ready; }, [this, then] {
                            log << "first names on the list after "
                                << std::chrono::duration_cast<milliseconds>(Clock::now() - from).count() << " ms, still downloading: "
                                << (char_wardrobe()->downloading() ? "yes" : "no") << "\n";
                            find(Slot::Head, "", [this, then] { shot("24-names-came.png", then); });
                        });
                    });
                });
            });
        });
        // The wardrobe: a whole set by name, then a weapon and a back item.
        using Slot = castlemist::render::character::Slot;
        steps.push_back([this](Then then) {
            size(1080, 720);
            find(Slot::Chest, "", [this, then] { shot("11-wardrobe.png", then); });
        });
        for (const auto& [slot, query] : std::initializer_list<std::pair<Slot, const char*>>{
                 {Slot::Chest, "draconic coat"}, {Slot::Legs, "draconic legs"}, {Slot::Gloves, "draconic gauntlets"},
                 {Slot::Boots, "draconic boots"}, {Slot::Shoulders, "draconic pauldrons"}, {Slot::Head, "draconic helm"}})
            steps.push_back([this, slot, query](Then then) { wear(slot, query, then); });
        steps.push_back([this](Then then) { shot("12-wardrobe-worn.png", then); });
        steps.push_back([this](Then then) { mode(ce::PaneMode::Full, "13-worn-full.png", then); });
        steps.push_back([this](Then then) {
            char_tool()->set_mode(ce::PaneMode::Game11);
            wear(Slot::MainHand, "sword", [this, then] { shot("14-main-hand.png", then); });
        });
        // The bundles, under their line.
        steps.push_back([this](Then then) {
            find(Slot::MainHand, "bundle", [this, then] { shot("25-bundles.png", then); });
        });
        steps.push_back([this](Then then) {
            wear(Slot::Shield, "shield", [this, then] { shot("15-shield.png", then); });
        });
        steps.push_back([this](Then then) {
            char_tool()->remove(Slot::MainHand);
            char_tool()->remove(Slot::Shield);
            wear(Slot::Back, "wings", [this, then] { shot("16-back.png", then); });
        });
        steps.push_back([this](Then then) {
            wear(Slot::Outfit, "ninja", [this, then] {
                find(Slot::Head, "zzzz", [this, then] { shot("17-nothing-found.png", then); });
            });
        });
        // An outfit over it all, in each view; then off, and the armor is back.
        steps.push_back([this](Then then) {
            char_tool()->remove(Slot::Outfit);
            wait_until([] { return !char_tool() || !char_tool()->changing(); }, [this, then] {
                find(Slot::Outfit, "", [this, then] { shot("22-outfits.png", then); });
            }, 20000);
        });
        steps.push_back([this](Then then) { wear(Slot::Outfit, "mad king", [this, then] { shot("23-outfit-game11.png", then); }); });
        steps.push_back([this](Then then) { mode(ce::PaneMode::Full, "24-outfit-full.png", then); });
        steps.push_back([this](Then then) { mode(ce::PaneMode::Shader, "25-outfit-shader.png", then); });
        steps.push_back([this](Then then) { mode(ce::PaneMode::Wireframe, "26-outfit-wire.png", then); });
        // The Slot page: each slot shows its own model number, not the last slot's.
        steps.push_back([this](Then then) {
            char_show(0, static_cast<int>(Slot::Outfit));
            shot("28-slot-outfit.png", [this, then] {
                char_show(0, static_cast<int>(Slot::Hair));
                shot("29-slot-hair.png", then);
            });
        });
        steps.push_back([this](Then then) {
            char_tool()->set_mode(ce::PaneMode::Game11);
            char_tool()->remove(Slot::Outfit);
            wait_until([] { return !char_tool() || !char_tool()->changing(); }, [this, then] { shot("27-outfit-off.png", then); }, 20000);
        });
        // Beside another tool window with a 3D view of its own; then closed and opened again.
        steps.push_back([this](Then then) {
            open_ripper_window(app.top);
            wait_until([] { return ripper_tool() != nullptr; }, [this, then] {
                for (const int w : {1100, 1300, 1080}) size(w, 700);
                shot("08-beside-the-ripper.png", [this, then] {
                    close_tool_window(char_top());
                    main_view();
                    wait_ms(300, [this, then] {
                        open([this, then] {
                            size(1080, 720);
                            race("CharrMale", [this, then] {
                                close_tool_window(ripper_top());
                                shot("09-reopened.png", then);
                            });
                        });
                    });
                });
            }, 20000);
        });
        steps.push_back([this](Then then) { mode(ce::PaneMode::Full, "10-charr-full.png", then); });
        // The infusions, and one on in each view.
        steps.push_back([this](Then then) {
            char_tool()->set_mode(ce::PaneMode::Game11);
            char_show(2, castlemist::render::character::kSlotCount);
            wait_until([] { return char_wardrobe() && char_wardrobe()->state() == ce::CharWardrobe::State::Ready; }, [this, then] {
                char_find("");
                log << "infusions: " << char_found() << "\n";
                shot("31-infusions.png", [this, then] {
                    char_find("crystal");
                    char_wear(0);
                    wait_free([] { return !char_tool() || (char_tool()->editor().infusion() && !char_tool()->changing()); }, [this, then] {
                        log << "  infusion " << char_tool()->editor().infusion() << " on after "
                            << std::chrono::duration_cast<milliseconds>(Clock::now() - from).count() << " ms, longest stop " << still_ms << " ms\n";
                        shot("32-infusion-game11.png", then);
                    });
                });
            }, 180000);
        });
        steps.push_back([this](Then then) { mode(ce::PaneMode::Full, "33-infusion-full.png", then); });
        steps.push_back([this](Then then) { mode(ce::PaneMode::Shader, "34-infusion-shader.png", then); });
        // A set with no piece for a charr: dimmed, and a click says so.
        steps.push_back([this](Then then) {
            find(castlemist::render::character::Slot::Chest, "protector", [this, then] {
                char_wear(char_found() - 1);
                shot("18-charr-wardrobe.png", then);
            });
        });
        // The main window resized, and its archive opened again while a character is being built: the window
        // starts over, and builds on the new one.
        steps.push_back([this](Then then) {
            RECT was{};
            GetWindowRect(app.top, &was);
            for (const int w : {1300, 1000}) {
                SetWindowPos(app.top, nullptr, 0, 0, w, 760, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                UpdateWindow(app.top);
            }
            wait_ms(500, [this, was, then] {
                shot("19-main-resized.png", [this, was, then] {
                    SetWindowPos(app.top, nullptr, 0, 0, was.right - was.left, was.bottom - was.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                    std::string error;
                    char_tool()->build(0, error);
                    const bool opened = cm::open_archive(cm::archive_path());
                    log << "archive opened again during a build: " << (opened ? "ok" : "FAILED") << ", still building: "
                        << (char_tool()->building() ? "YES (wrong)" : "no") << ", a character: " << (char_tool()->live() ? "YES (wrong)" : "no")
                        << "\n";
                    shot("20-archive-opened-again.png", [this, then] {
                        race("AsuraMale", [this, then] { shot("21-built-on-it.png", then); });
                    });
                });
            });
        });
        steps.push_back([this](Then then) {
            close_tool_window(char_top());
            main_view();
            wait_ms(300, then);
        });
    }
};

std::unique_ptr<CharTour> g_tour;

} // namespace

void start_char_tour(App& app, const std::string& dir) {
    // On the next turn: the shell is still starting when the tool windows are installed.
    slint::invoke_from_event_loop([&app, dir] {
        if (!g_tour && !app.quitting) g_tour = std::make_unique<CharTour>(app, std::filesystem::path(dir));
    });
}

void stop_char_tour() { g_tour.reset(); }

} // namespace castlemist::shell
