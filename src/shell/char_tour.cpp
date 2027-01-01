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

#include "closet_panel.h"
#include "shell_anim.h"
#include "shell_app.h"
#include "shell_move.h"
#include "shell_win32.h"

#include "castlemist/extract/character_sound.h"
#include "castlemist/format/chat_link.h"
#include "castlemist/media/audio_player.h"
#include "castlemist/native/gw2model_types.hpp"
#include "castlemist/render/character_rig.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/ui/char_creator.h"
#include "castlemist/ui/char_wardrobe.h"
#include "castlemist/ui/model_sounds.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_chat_links.h"
#include "castlemist/ui/shell_npc.h"
#include "castlemist/ui/theme.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <thread>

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
            const auto view = [&](ce::CharCreator* c, const char* file) {
                Overlay o;
                o.bmp_path = (dir / file).string();
                if (c && c->save_frame(o.bmp_path, o.screen)) overlays.push_back(o);
            };
            const bool two = char_closet() && char_closet()->comparing();
            view(two ? char_closet()->side()->left() : t, "view.bmp");
            if (two) view(char_closet()->side()->right(), "view2.bmp");
            const bool ok = save_window_png(char_top(), (dir / name).string(), overlays);
            RECT wr{};
            GetWindowRect(char_top(), &wr);
            log << name << (ok ? " ok" : " FAILED") << " (" << (wr.right - wr.left) << " x " << (wr.bottom - wr.top) << ", 3D view "
                << (overlays.empty() ? "NOT captured" : "captured") << ", frames " << t->frames() << ") " << t->note() << "\n";
            std::error_code ec;
            std::filesystem::remove(dir / "view.bmp", ec);
            std::filesystem::remove(dir / "view2.bmp", ec);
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

    // One of the random buttons (-1: Undo, -2: Redo), and how long it took.
    void random(int what, const std::string& name, Then then) {
        const unsigned long long before = char_tool()->frames();
        if (what < 0) char_undo(what == -2);
        else char_random(what);
        wait_free([] { return !char_tool() || !char_tool()->changing(); }, [this, what, name, before, then] {
            const auto& ed = char_tool()->editor();
            log << (what == -2 ? "redo" : what < 0 ? "undo" : "random " + std::to_string(what)) << ": " << std::chrono::duration_cast<milliseconds>(Clock::now() - from).count()
                << " ms, longest stop " << still_ms << " ms, passed over " << ed.passed_over() << ", frames meanwhile "
                << char_tool()->frames() - before << "\n";
            if (name.empty()) return then();
            shot(name, then);
        });
    }
    // CASTLEMIST_SHELL_TOUR_SET=random: the random buttons alone.
    void random_steps() {
        using Slot = castlemist::render::character::Slot;
        steps.push_back([this](Then then) {
            open([this, then] {
                size(1360, 820);
                char_tool()->seed(4);
                race("HumanFemale", [this, then] { find(Slot::Chest, "", then); });
            });
        });
        steps.push_back([this](Then then) { shot("50-before.png", then); });
        steps.push_back([this](Then then) { random(0, "51-random-armor.png", then); });
        steps.push_back([this](Then then) { random(1, "52-random-weapons.png", then); });
        steps.push_back([this](Then then) { random(3, "53-random-dyes.png", then); });
        steps.push_back([this](Then then) {
            size(1080, 620);   // the smallest
            random(2, "54-random-look-smallest.png", then);
        });
        // The tip of a button: the pointer over "Weapons".
        steps.push_back([this](Then then) {
            RECT r{};
            GetClientRect(char_top(), &r);
            const float scale = static_cast<float>(GetDpiForWindow(char_top())) / 96.0f;
            char_point(264 + 150, static_cast<float>(r.bottom) / scale - 44 - 24);
            shot("55-tip.png", [this, then] {
                char_point(20, 20);
                then();
            });
        });
        // Two in a row: the second one comes. Then all the way back.
        steps.push_back([this](Then then) {
            char_random(2);
            random(0, "56-two-in-a-row.png", then);
        });
        for (int i = 0; i < 4; ++i) steps.push_back([this](Then then) { random(-1, "", then); });
        steps.push_back([this](Then then) { random(-1, "57-all-back.png", then); });
        steps.push_back([this](Then then) { wear(Slot::Outfit, "", then); });
        steps.push_back([this](Then then) { random(0, "58-random-outfit.png", then); });
        steps.push_back([this](Then then) {
            close_tool_window(char_top());
            wait_ms(300, then);
        });
    }

    // Waits for the character of a wardrobe link, and says what the window says of it.
    void dressed(const std::string& name, Then then) {
        wait_ms(300, [this, name, then] {
            wait_until([] { return char_tool() && char_tool()->live() && !char_tool()->building(); }, [this, name, then] {
                auto& ed = char_tool()->editor();
                log << name << ": " << ed.races()[static_cast<size_t>(ed.race())] << "\n";
                shot(name, then);
            }, 180000);
        });
    }
    // CASTLEMIST_SHELL_TOUR_SET=undo: undo and redo by button and by key.
    void undo_steps() {
        using Slot = castlemist::render::character::Slot;
        const auto say = [this](const std::string& what) {
            const ce::CharCreator* t = char_tool();
            log << what << ": race " << t->editor().race() << ", chest " << t->editor().equipped(Slot::Chest) << ", shoulders " << t->editor().equipped(Slot::Shoulders)
                << " | " << t->undo_tip() << " | " << t->redo_tip() << " | typed \"" << char_typed() << "\"\n";
        };
        const auto key = [this, say](const char* k, bool ctrl, bool shift, const std::string& name) {
            steps.push_back([this, say, k, ctrl, shift, name](Then then) {
                char_key(k, ctrl, shift);
                wait_ms(150, [this, say, k, ctrl, shift, name, then] {
                    wait_free([] { return !char_tool() || (!char_tool()->changing() && !char_tool()->building()); }, [this, say, k, ctrl, shift, name, then] {
                        say(std::string(ctrl ? "Ctrl+" : "") + (shift ? "Shift+" : "") + k);
                        if (name.empty()) return then();
                        shot(name, then);
                    });
                });
            });
        };
        const auto tip = [this](float from_right, const char* name) {
            steps.push_back([this, from_right, name](Then then) {
                RECT r{};
                GetClientRect(char_top(), &r);
                const float scale = static_cast<float>(GetDpiForWindow(char_top())) / 96.0f;
                char_point(static_cast<float>(r.right) / scale - from_right, static_cast<float>(r.bottom) / scale - 22);
                shot(name, [this, then] {
                    char_point(20, 20);
                    then();
                });
            });
        };
        steps.push_back([this](Then then) {
            open([this, then] {
                size(1360, 820);
                race("HumanFemale", then);
            });
        });
        steps.push_back([this](Then then) { wear(Slot::Chest, "draconic", then); });
        steps.push_back([this](Then then) { wear(Slot::Legs, "draconic", then); });
        steps.push_back([this](Then then) { find(Slot::Shoulders, "", [this, then] { shot("80-before.png", then); }); });
        steps.push_back([this, say](Then then) {
            wear(Slot::Shoulders, "draconic", [this, say, then] {
                say("shoulders on");
                shot("81-changed.png", then);
            });
        });
        tip(265, "82-undo-tip.png");
        key("z", true, false, "83-undone.png");
        tip(195, "84-redo-tip.png");
        key("y", true, false, "85-redone.png");
        key("z", true, false, "");
        key("Z", true, true, "");
        // In the search box Ctrl+Z is the text's.
        steps.push_back([this](Then then) {
            char_find("");
            char_click(1180, 161);
            then();
        });
        for (const char* k : {"a", "b", "c"}) key(k, false, false, "");
        key("z", true, false, "86-typed.png");
        key("Z", true, true, "");
        // Back to the window with a click on a button: the character's again.
        steps.push_back([this, say](Then then) {
            char_show(0, static_cast<int>(Slot::Shoulders));
            wait_ms(300, [this, say, then] {
                say("another page");
                then();
            });
        });
        key("z", true, false, "");
        key("y", true, false, "");
        steps.push_back([this](Then then) { race("CharrMale", [this, then] { shot("87-another-race.png", then); }); });
        key("z", true, false, "88-race-undone.png");
        steps.push_back([this](Then then) {
            size(1080, 620);   // the smallest
            shot("89-smallest.png", then);
        });
        steps.push_back([this](Then then) {
            close_tool_window(char_top());
            wait_ms(300, then);
        });
    }
    // CASTLEMIST_SHELL_TOUR_SET=links: wardrobe links alone, the first one from All chat links.
    void link_steps() {
        using Slot = castlemist::render::character::Slot;
        const auto link = [](std::vector<castlemist::chat::LookLink::Slot> slots, uint16_t hidden) {
            castlemist::chat::LookLink l;
            l.slots = std::move(slots);
            l.shown = static_cast<uint16_t>(0x7fff & ~hidden);
            return castlemist::chat::encode_look(l);
        };
        const std::string dyed = link({{}, {}, {8420, {1659, 1653, 1657, 1664}}, {8367, {1659, 1653, 1657, 1664}}, {8368, {1659, 1653, 1657, 1664}},
            {8348, {1659, 1653, 1657, 1664}}, {8340, {1659, 1653, 1657, 1664}}, {8392, {1659, 1653, 1657, 1664}}, {}, {}, {}, {4094}, {}, {4047}, {}}, 0);
        const std::string outfit = link({{}, {}, {8420}, {8367}, {8368}, {8348}, {8340}, {8392}, {9, {1653, 1664, 1659, 1657}}, {}, {}, {4055}, {}, {}, {}}, 0);
        const std::string hidden = link({{}, {}, {9302}, {9260}, {9266}, {9257}, {9318}, {9300}, {}, {}, {}, {4047}, {4012}, {}, {}}, 1u << 5 | 1u << 7);
        steps.push_back([this, dyed](Then then) {
            open_chat_links_window();
            wait_until([] { return chat_links_tool() != nullptr; }, [this, dyed, then] {
                chat_links_tool()->search(dyed);
                wait_until([] { return chat_links_tool()->picked().can_look; }, [this, then] {
                    chat_links_tool()->open_look();
                    wait_until([] { return char_tool() != nullptr; }, [this, then] {
                        size(1080, 720);
                        dressed("60-from-all-chat-links.png", then);
                    }, 30000);
                }, 60000);
            }, 30000);
        });
        steps.push_back([this](Then then) {
            const auto& races = char_tool()->editor().races();
            char_build(static_cast<int>(std::find(races.begin(), races.end(), "CharrMale") - races.begin()));
            dressed("61-another-race.png", then);
        });
        steps.push_back([this, outfit](Then then) {
            char_link(outfit, false);
            shot("62-link-row.png", then);
        });
        steps.push_back([this, outfit](Then then) {
            char_link(outfit, true);
            dressed("63-outfit.png", then);
        });
        steps.push_back([this, hidden](Then then) {
            char_link(hidden, true);
            wait_ms(300, [this, then] {
                char_show(2, static_cast<int>(Slot::Head));
                dressed("64-hidden-helm.png", then);
            });
        });
        steps.push_back([this](Then then) {
            char_link("[&AgGqtgAA]", true);
            shot("65-another-kind-of-link.png", then);
        });
    }

    // CASTLEMIST_SHELL_TOUR_SET=closet: the Closet page alone. Its file goes where the other saved looks are:
    // set CASTLEMIST_KEY_DIR to a folder of its own.
    void closet_steps() {
        const auto link = [](std::vector<castlemist::chat::LookLink::Slot> slots) {
            castlemist::chat::LookLink l;
            l.slots = std::move(slots);
            l.shown = 0x7fff;
            return castlemist::chat::encode_look(l);
        };
        const std::string dyed = link({{}, {}, {8420, {1659, 1653, 1657, 1664}}, {8367, {1659, 1653, 1657, 1664}}, {8368, {1659, 1653, 1657, 1664}},
            {8348, {1659, 1653, 1657, 1664}}, {8340, {1659, 1653, 1657, 1664}}, {8392, {1659, 1653, 1657, 1664}}, {}, {}, {}, {4094}, {}, {}, {}});
        const std::string plain = link({{}, {}, {8420}, {8367}, {8368}, {}, {8340}, {8392}, {}, {}, {}, {4055}, {}, {}, {}});
        const std::string outfit = link({{}, {}, {8420}, {8367}, {8368}, {8348}, {8340}, {8392}, {9, {1653, 1664, 1659, 1657}}, {}, {}, {4055}, {}, {}, {}});
        const std::string heavy = link({{}, {}, {9302}, {9260}, {9266}, {9257}, {9318}, {9300}, {}, {}, {}, {4047}, {4012}, {}, {}});
        const auto step = [this](std::function<void()> does, std::string name) {
            steps.push_back([this, does, name](Then then) {
                does();
                wait_ms(400, [this, name, then] {
                    wait_free([] { return !char_closet() || (!char_closet()->busy() && !char_tool()->busy()); }, [this, name, then] {
                        log << name << ": " << std::chrono::duration_cast<milliseconds>(Clock::now() - from).count() << " ms, longest stop " << still_ms << " ms\n";
                        shot(name, then);
                    });
                });
            });
        };
        steps.push_back([this](Then then) {
            open([this, then] {
                size(1360, 820);
                race("HumanFemale", [this, then] {
                    char_show(4, -1);
                    shot("80-empty.png", then);
                });
            });
        });
        // Five looks of four races.
        for (const auto& [race_name, text] : std::vector<std::pair<const char*, std::string>>{
                 {"SylvariMale", outfit}, {"CharrMale", heavy}, {"AsuraFemale", heavy}, {"HumanFemale", plain}, {"HumanFemale", dyed}})
            steps.push_back([this, race_name = race_name, text = text](Then then) {
                race(race_name, [this, text, then] {
                    char_link(text, true);
                    wait_ms(300, [this, then] {
                        wait_until([] { return char_tool()->live() && !char_tool()->building(); }, [then] {
                            char_show(4, -1);
                            char_closet()->ask_name();
                            const auto look = ce::closet_look_on_show(char_tool()->editor());
                            char_closet()->save_as(look ? ce::closet_name_for(*look, char_closet()->store().looks()) : "Nothing");
                            then();
                        }, 180000);
                    });
                });
            });
        step([] {}, "81-saved.png");
        step([] { char_closet()->ask_name(); }, "82-name.png");
        const auto pick = [](size_t at) {
            const auto& looks = char_closet()->store().looks();
            if (at < looks.size()) char_closet()->pick(looks[at].name);
        };
        step([pick] { pick(1); char_closet()->compare(); }, "83-compare.png");
        step([] {
            char_tool()->set_camera(castlemist::ui::CharacterView::Camera::Face);
            char_show(4, -1);
        }, "84-compare-face.png");
        step([this] {
            size(1080, 620);   // the smallest
            char_tool()->set_camera(castlemist::ui::CharacterView::Camera::Preview);
            char_show(4, -1);
        }, "85-compare-smallest.png");
        step([] {
            const auto& looks = char_closet()->store().looks();
            if (looks.size() > 3) char_closet()->compare_with(looks[2].id, looks[3].id);
        }, "86-compare-two-saved.png");
        step([] { char_closet()->stop(); }, "87-smallest.png");
        step([this, pick] {
            size(1360, 820);
            pick(3);
            char_closet()->clothes();
        }, "88-only-the-clothes.png");
        step([pick] { pick(4); char_closet()->wear(); }, "89-worn.png");
        step([] { castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light); }, "90-light.png");   // of this run only
        step([pick] { pick(0); char_closet()->compare(); }, "91-light-compare.png");
        steps.push_back([this](Then then) {
            close_tool_window(char_top());
            main_view();
            wait_ms(300, then);
        });
    }

    // CASTLEMIST_SHELL_TOUR_SET=view: the cameras alone, in both renderers and with the Face page.
    void view_steps() {
        using Camera = castlemist::ui::CharacterView::Camera;
        const auto look = [this](Camera camera, const char* name) {
            steps.push_back([this, camera, name](Then then) {
                char_tool()->set_camera(camera);
                char_show(0, -1);
                shot(name, then);
            });
        };
        steps.push_back([this](Then then) {
            open([this, then] {
                size(1360, 820);
                race("NornFemale", then);
            });
        });
        steps.push_back([this](Then then) { shot("70-opens.png", then); });
        look(Camera::Free, "71-free.png");
        look(Camera::Preview, "72-game-preview.png");
        steps.push_back([this](Then then) {
            char_show(3, -1);   // to the face by itself
            shot("73-face-page.png", then);
        });
        look(Camera::Preview, "74-back.png");
        steps.push_back([this](Then then) {
            char_show(3, -1);   // the second time the camera stays
            shot("75-face-page-again.png", then);
        });
        steps.push_back([this](Then then) { mode(ce::PaneMode::Full, "76-full.png", then); });
        look(Camera::Face, "77-full-face.png");
        steps.push_back([this](Then then) {
            size(1080, 620);
            shot("78-smallest.png", then);
        });
        steps.push_back([this](Then then) {
            size(1360, 820);
            castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
            shot("79-light.png", then);
        });
    }

    // The NPC catalogue's "Wear this look", on NPCs by their number.
    static constexpr float kWearX = 280;
    void npc_shot(const std::string& name, Then then) {
        wait_ms(700, [this, name, then] {
            std::vector<Overlay> overlays;
            Overlay o;
            o.bmp_path = (dir / "view.bmp").string();
            cm::NpcTool* t = npc_tool();
            if (t && t->surface() && t->surface()->save_frame(o.bmp_path, o.screen)) overlays.push_back(o);
            const bool ok = save_window_png(npc_top(), (dir / name).string(), overlays);
            log << name << (ok ? " ok " : " FAILED ") << (t ? t->wear_blocker() : "") << "\n";
            std::error_code ec;
            std::filesystem::remove(dir / "view.bmp", ec);
            then();
        });
    }
    void pick_npc(uint32_t id, Then then) {
        cm::NpcTool* t = npc_tool();
        const std::string text = std::to_string(id);
        npc_search_box(text);
        t->set_filter(text);
        size_t row = 0;
        while (row + 1 < t->npc_count() && t->npc_row(static_cast<int>(row)).id != id) ++row;
        t->select_npc(static_cast<int>(row), true);
        wait_until([] { return !npc_tool() || !npc_tool()->preview_busy(); }, then, 120000);
    }
    // CASTLEMIST_SHELL_TOUR_SET=versions: a weapon with several versions, its list and each of them.
    void version_steps() {
        using Slot = castlemist::render::character::Slot;
        const auto still = [] { return !char_tool() || !char_tool()->changing(); };
        const auto put_on = [this, still](ce::SlotRequest rq, const std::string& name, Then then) {
            char_tool()->wear(Slot::MainHand, rq);
            wait_ms(200, [this, still, name, then] {
                wait_until(still, [this, name, then] {
                    char_show(0, static_cast<int>(Slot::MainHand));
                    const ce::SlotRequest* on = char_tool()->editor().request(Slot::MainHand);
                    log << name << ": skin " << (on ? on->text : "none") << ", version " << (on && on->version ? std::string(1, on->version) : "as it rests") << " of";
                    for (const auto& v : char_tool()->editor().versions(Slot::MainHand)) log << " " << v.name;
                    log << "\n";
                    shot(name, then);
                }, 60000);
            });
        };
        const auto weapon = [this, put_on](const char* skin, bool away, const std::string& name) {
            steps.push_back([put_on, skin, away, name](Then then) {
                ce::SlotRequest rq;
                rq.kind = ce::SourceKind::Skin;
                rq.text = skin;
                rq.wield = away ? 1 : 0;
                put_on(rq, name, then);
            });
        };
        const auto pick = [this, put_on](char letter, const std::string& name) {
            steps.push_back([put_on, letter, name](Then then) { put_on(char_tool()->editor().with_version(Slot::MainHand, letter), name, then); });
        };
        const auto list = [this](const std::string& name) {
            steps.push_back([this, name](Then then) {
                // The menu's own loop runs until it is closed: another thread takes the picture and closes it.
                std::thread([top = char_top(), file = (dir / name).string()] {
                    HWND menu = nullptr;
                    for (int i = 0; i < 60 && !menu; ++i) Sleep(50), menu = FindWindowW(L"#32768", nullptr);
                    Sleep(400);
                    if (menu) save_window_png(menu, file);
                    PostMessageW(top, WM_CANCELMODE, 0, 0);
                }).detach();
                char_versions();
                wait_ms(5000, then);
            });
        };
        steps.push_back([this](Then then) {
            open([this, then] {
                size(1360, 820);
                race("HumanFemale", then);
            });
        });
        weapon("7951", false, "01-plain.png");
        list("02-list-dark.png");
        pick('a', "03-red.png");
        pick('b', "04-green.png");
        pick('c', "05-blue.png");
        steps.push_back([this](Then then) {
            castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
            shot("06-blue-light.png", then);
        });
        list("07-list-light.png");
        steps.push_back([this](Then then) {
            char_undo(false);
            wait_ms(1500, [this, then] { shot("08-undo-light.png", then); });
        });
        weapon("4360", false, "09-day-light.png");
        pick('b', "10-night-light.png");
        steps.push_back([this](Then then) {
            castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Dark);
            shot("11-night-dark.png", then);
        });
        weapon("8420", false, "12-one-look.png");
    }

    // CASTLEMIST_SHELL_TOUR_SET=combat: the "In combat" button alone, grey, then on legendary armor.
    void combat_steps() {
        using Slot = castlemist::render::character::Slot;
        steps.push_back([this](Then then) {
            open([this, then] {
                size(1360, 820);
                race("HumanMale", [this, then] { shot("90-no-combat-look.png", then); });
            });
        });
        for (const auto& [slot, query] : std::initializer_list<std::pair<Slot, const char*>>{
                 {Slot::Chest, "perfected envoy breastplate"}, {Slot::Head, "perfected envoy helmet"}, {Slot::Shoulders, "perfected envoy pauldrons"}})
            steps.push_back([this, slot, query](Then then) { wear(slot, query, then); });
        const auto fight = [this](bool on, const char* name) {
            steps.push_back([this, on, name](Then then) {
                char_tool()->set_in_combat(on);
                char_show(0, -1);
                log << "a combat look: " << (char_tool()->has_combat_look() ? "yes" : "NO") << ", in combat: " << (char_tool()->in_combat() ? "yes" : "no") << "\n";
                wait_ms(5500, [this, name, then] { shot(name, then); });
            });
        };
        fight(false, "91-at-rest.png");
        fight(true, "92-in-combat.png");
        steps.push_back([this](Then then) { mode(ce::PaneMode::Shader, "93-in-combat-shader.png", then); });
        fight(true, "94-in-combat-shader-later.png");
        fight(false, "95-at-rest-shader.png");
    }

    // CASTLEMIST_SHELL_TOUR_SET=npc: an NPC's look alone.
    void npc_steps() {
        steps.push_back([this](Then then) {
            open_npc_window(app.top);
            wait_until([] { return npc_tool() && !npc_tool()->busy() && !npc_tool()->reading() && !npc_tool()->groups().empty(); }, [this, then] {
                RECT work{};
                SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
                place_tool_window(npc_top(), work.left + 40, work.top + 40, 1280, 760);
                // One with a model of its own: nothing to copy.
                cm::NpcTool* t = npc_tool();
                for (size_t g = 0; g < t->groups().size() && !(t->current() && t->current()->model); ++g) {
                    t->select_group(static_cast<int>(g));
                    t->select_npc(0, true);
                }
                wait_until([] { return !npc_tool()->preview_busy(); }, [this, then] {
                    npc_point(5, 5);
                    wait_ms(300, [this, then] {
                        npc_point(kWearX, 760 - 22);
                        npc_shot("70-npc-nothing-to-copy.png", then);
                    });
                }, 120000);
            }, 1500000);
        });
        steps.push_back([this](Then then) {
            npc_point(5, 5);
            pick_npc(5717, [this, then] {
                npc_point(kWearX, 760 - 22);
                npc_shot("71-npc-catalogue.png", [then] {
                    npc_point(5, 5);
                    then();
                });
            });
        });
        steps.push_back([this](Then then) {
            npc_tool()->wear(false);
            wait_until([] { return char_tool() != nullptr; }, [this, then] {
                size(1080, 720);
                dressed("72-clothes-only.png", then);
            }, 60000);
        });
        steps.push_back([this](Then then) {
            const auto& races = char_tool()->editor().races();
            char_build(static_cast<int>(std::find(races.begin(), races.end(), "CharrMale") - races.begin()));
            dressed("73-on-another-race.png", then);
        });
        steps.push_back([this](Then then) {
            pick_npc(1694, [this, then] {
                npc_tool()->wear(true);
                dressed("74-whole-look.png", [this, then] { mode(ce::PaneMode::Full, "75-whole-look-full.png", then); });
            });
        });
        steps.push_back([this](Then then) {
            castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
            mode(ce::PaneMode::Game11, "76-whole-look-light.png", [this, then] {
                npc_point(kWearX, 760 - 22);
                npc_shot("77-npc-catalogue-light.png", then);
            });
        });
    }

    // ---- the sounds of a character's moves, at volume 0: what is logged is what would be heard ----
    size_t voices = 0;
    void listen(int ms, Then then) {
        voices = 0;
        const auto until = Clock::now() + milliseconds(ms);
        wait_until([this, until] {
            voices = std::max(voices, castlemist::snd::voices_playing());
            return Clock::now() > until;
        }, std::move(then), ms + 5000);
    }
    void main_shot(const char* name, Then then) {
        wait_ms(900, [this, name, then] {
            std::vector<Overlay> overlays;
            Overlay o;
            o.bmp_path = (dir / "view.bmp").string();
            if (cm::save_model_view(o.bmp_path, o.screen)) overlays.push_back(o);
            const bool ok = save_window_png(app.top, (dir / name).string(), overlays);
            const cm::ModelSoundState s = cm::model_sound_state();
            log << name << (ok ? " ok" : " FAILED") << " | sounds " << (s.available ? "there" : "NOT there") << ", ground " << s.ground << " | "
                << s.note << "\n";
            std::error_code ec;
            std::filesystem::remove(dir / "view.bmp", ec);
            then();
        });
    }
    static bool runs(uint64_t clip) {   // the clip a body runs forward with, unarmed
        constexpr uint64_t kName = 0x0FFFFFFFFFFFFFFFull;
        return (clip & kName) == (castlemist::model::tokenizeBoneName("ugmrun    f") & kName);
    }
    void theme(castlemist::ui::ThemeMode mode) {   // of this run only: nothing is saved
        castlemist::ui::apply_theme(mode);
        app.apply_palette();
    }
    // CASTLEMIST_SHELL_TOUR_SET=sounds: a player model with the Move panel, then Character Creation.
    void sound_steps() {
        using Slot = castlemist::render::character::Slot;
        steps.push_back([this](Then then) {
            app.open_base(cm::base_of_file_id(16010));   // a human with a mesh and moves: it can run
            wait_until([] { return cm::model_sound_state().available; }, [this, then] {
                cm::set_model_sounds(true);
                cm::set_model_sound_volume(0);
                app.ui->set_inspector_open(true);
                app.ui->set_inspector_tab(2);
                app.ui->global<AnimView>().invoke_clip_mode_selected(2);
                wait_until([this] { return app.anim->move().active(); }, then, 120000);
            }, 120000);
        });
        steps.push_back([this](Then then) {
            app.anim->move().set_speed(294.0f);
            app.anim->move().run(true);
            listen(3000, [this, then] {
                log << "running: " << voices << " sounds at once\n";
                app.anim->move().run(false);
                listen(1500, [this, then] {
                    app.anim->move().set_fall(800.0f);
                    app.anim->move().jump();
                    listen(4000, [this, then] {
                        log << "jump and a long fall: " << voices << " sounds at once\n";
                        main_shot("s1-move-dark.png", then);
                    });
                });
            });
        });
        steps.push_back([this](Then then) {
            theme(castlemist::ui::ThemeMode::Light);
            cm::set_model_sound_ground("snw");
            main_shot("s2-move-light.png", [this, then] {
                app.ui->global<AnimView>().invoke_clip_mode_selected(0);
                cm::set_model_sound_volume(50);   // the bind pose: nothing plays
                main_shot("s3-strip-light.png", [this, then] {
                    theme(castlemist::ui::ThemeMode::Dark);
                    main_shot("s4-strip-dark.png", [then] {
                        cm::set_model_sound_volume(0);
                        cm::set_model_sound_ground("drt");
                        then();
                    });
                });
            });
        });
        // A creature without steps, whose switch is off at first, then a weapon skin with sounds of its own.
        steps.push_back([this](Then then) {
            cm::set_model_sound_volume(0);
            app.open_base(cm::base_of_file_id(2198743));
            wait_until([] { return cm::model_sound_state().steps; }, [this, then] {
                main_shot("s9-silent-off-dark.png", [this, then] {
                    log << "steps " << (cm::model_sound_state().steps_on ? "ON" : "off") << " at first\n";
                    app.ui->global<ModelPlayView>().invoke_steps_toggled();
                    main_shot("s10-silent-dark.png", [this, then] {
                        log << "steps " << (cm::model_sound_state().steps_on ? "on" : "OFF") << " after the click\n";
                        theme(castlemist::ui::ThemeMode::Light);
                        main_shot("s11-silent-light.png", then);
                    });
                });
            }, 60000);
        });
        steps.push_back([this](Then then) {
            app.open_base(cm::base_of_file_id(2596928));
            wait_until([] { return cm::model_sound_state().weapon; }, [this, then] {
                wait_ms(3000, [this, then] {
                    app.ui->global<ModelPlayView>().invoke_weapon_drawn(true);
                    listen(1000, [this, then] {
                        log << "drawn: " << voices << " sounds at once\n";
                        main_shot("s12-weapon-light.png", [this, then] {
                            theme(castlemist::ui::ThemeMode::Dark);
                            main_shot("s13-weapon-dark.png", then);
                        });
                    });
                });
            }, 60000);
        });
        // A race model: bones only, so the animation viewer has it.
        steps.push_back([this](Then then) {
            app.open_base(cm::base_of_file_id(castlemist::extract::character_body("charr", "male")->model));
            wait_until([this] { return cm::model_sound_state().available && app.anim->settled() && !app.anim->clip_rows().empty(); }, [this, then] {
                const cm::AnimState* const s = app.anim->state();
                for (size_t i = 0; s && s->file && i < app.anim->clip_rows().size(); ++i) {
                    const int clip = app.anim->clip_rows()[i].clip;
                    if (clip < 0 || !runs(s->file->clips[static_cast<size_t>(clip)].token)) continue;
                    app.ui->global<AnimView>().invoke_clip_clicked(static_cast<int>(i));
                    break;
                }
                listen(5000, [this, then] {
                    log << "animation viewer: " << voices << " sounds at once\n";
                    if (app.anim->playing()) app.anim->toggle_play();
                    cm::set_model_sound_volume(50);   // paused: nothing plays
                    main_shot("s7-race-dark.png", [this, then] {
                        theme(castlemist::ui::ThemeMode::Light);
                        cm::set_model_sound_ground("ice");
                        main_shot("s8-race-light.png", [this, then] {
                            theme(castlemist::ui::ThemeMode::Dark);
                            cm::set_model_sound_volume(0);
                            cm::set_model_sound_ground("drt");
                            then();
                        });
                    });
                });
            }, 120000);
        });
        steps.push_back([this](Then then) {
            open([this, then] {
                size(1360, 820);
                race("CharrMale", then);
            });
        });
        steps.push_back([this](Then then) { wear(Slot::Chest, "Perfected Envoy", then); });
        steps.push_back([this](Then then) { wear(Slot::Legs, "Perfected Envoy", then); });
        steps.push_back([this](Then then) {
            ce::CharCreator* t = char_tool();
            int run = -1;
            for (int i = 0; i < t->editor().clip_count(); ++i)
                if (runs(t->editor().clip_token(i))) run = i;
            log << "clip " << run << "\n";
            t->play_clip(run);
            char_show(0, -1);
            listen(4000, [this, then] {
                log << "in the window: " << voices << " sounds at once | " << char_tool()->sound_note() << "\n";
                char_tool()->pause_on_frame(6);
                cm::set_model_sound_volume(50);   // paused: nothing plays
                char_show(0, -1);
                shot("s5-creation-dark.png", [this, then] {
                    theme(castlemist::ui::ThemeMode::Light);
                    cm::set_model_sound_ground("snw");
                    char_show(0, -1);
                    shot("s6-creation-light.png", then);
                });
            });
        });
        // A sword with sounds of its own: put away and held by hand, then drawn and put away by clips.
        steps.push_back([this](Then then) {
            theme(castlemist::ui::ThemeMode::Dark);
            cm::set_model_sound_volume(0);
            wear(Slot::MainHand, "Aurene's Fang", [this, then] { wait_ms(3000, then); });   // its sounds are read
        });
        for (const auto wield : {castlemist::render::character::Wield::Stowed, castlemist::render::character::Wield::Held})
            steps.push_back([this, wield](Then then) {
                ce::CharCreator* t = char_tool();
                const ce::SlotRequest* worn = t->editor().request(Slot::MainHand);
                ce::SlotRequest rq = worn ? *worn : ce::SlotRequest{};
                rq.kind = ce::SourceKind::ModelFile;
                rq.text = std::to_string(t->editor().equipped(Slot::MainHand));
                rq.wield = static_cast<int>(wield);
                t->wear(Slot::MainHand, rq);
                char_show(0, -1);
                listen(4000, [this, wield, then] {
                    log << (wield == castlemist::render::character::Wield::Held ? "held" : "stowed") << ": " << voices << " sounds at once\n";
                    then();
                });
            });
        for (const char* name : {"wgmdraw", "wgmstow"})
            steps.push_back([this, name](Then then) {
                constexpr uint64_t kName = 0x0FFFFFFFFFFFFFFFull;
                ce::CharCreator* t = char_tool();
                int clip = -1;
                for (int i = 0; i < t->editor().clip_count(); ++i)
                    if ((t->editor().clip_token(i) & kName) == (castlemist::model::tokenizeBoneName(name) & kName)) clip = i;
                t->play_clip(clip);
                char_show(0, -1);
                listen(4000, [this, name, clip, then] {
                    log << name << " (clip " << clip << "): " << voices << " sounds at once | " << char_tool()->sound_note() << "\n";
                    then();
                });
            });
        steps.push_back([this](Then then) {
            cm::set_model_sounds(false);
            close_tool_window(char_top());
            wait_ms(300, then);
        });
    }

    // CASTLEMIST_SHELL_TOUR_SET=moves: the weapon sets, the poses, the round pad and the export row.
    void move_steps() {
        using Slot = castlemist::render::character::Slot;
        castlemist::chat::LookLink l;
        l.slots = {{}, {}, {8420, {1659, 1653, 1657, 1664}}, {8367, {1659, 1653, 1657, 1664}}, {8368, {1659, 1653, 1657, 1664}},
                   {8348, {1659, 1653, 1657, 1664}}, {8340, {1659, 1653, 1657, 1664}}, {8392, {1659, 1653, 1657, 1664}}, {}, {}, {}, {4094}, {}, {4047}, {}};
        l.shown = 0x7fff;
        const std::string link = castlemist::chat::encode_look(l);
        const auto still = [] { return !char_tool() || (!char_tool()->changing() && !char_tool()->building()); };
        const auto does = [this, still](std::function<void()> what, const char* name) {
            steps.push_back([this, still, what, name](Then then) {
                what();
                wait_ms(200, [this, still, name, then] {
                    wait_until(still, [this, name, then] {
                        const ce::CharCreator* t = char_tool();
                        log << name << ": set " << t->editor().weapon_set() << ", main hand " << t->editor().equipped(Slot::MainHand) << ", clip " << t->clip()
                            << ", pad " << (t->pad() ? "on" : "off") << " " << t->move_note() << " | " << t->undo_tip() << "\n";
                        shot(name, then);
                    }, 60000);
                });
            });
        };
        steps.push_back([this](Then then) {
            open([this, then] {
                size(1360, 820);
                race("HumanFemale", then);
            });
        });
        steps.push_back([this, link](Then then) {
            char_link(link, true);
            dressed("01-set-1.png", [then] {
                char_show(5, static_cast<int>(Slot::MainHand));
                then();
            });
        });
        does([] { char_pose(1); }, "02-weapon-ready.png");
        does([] { char_weapon_set(1); }, "03-set-2-ready.png");
        does([] { char_pose(4); }, "04-sitting.png");
        does([] { char_pose(3); }, "05-hero.png");
        does([] { char_move(); }, "06-pad-read.png");
        steps.push_back([this](Then then) {
            wait_until([] { return char_tool()->pad() || !char_tool()->moving_about(); }, [this, then] {
                char_tool()->ask(1.5f, 4.0f);
                wait_ms(1200, [this, then] { shot("07-run.png", then); });
            }, 90000);
        });
        does([] { castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light); }, "08-run-light.png");   // of this run only
        // Clothes and weapons change while it runs.
        steps.push_back([this](Then then) { wear(Slot::Chest, "draconic", [this, then] { shot("09-run-other-coat.png", then); }); });
        does([] { char_weapon_set(0); }, "10-run-set-1.png");
        steps.push_back([this](Then then) { wait_ms(3000, [this, then] { mode(ce::PaneMode::Full, "11-run-full.png", then); }); });
        does([] { char_move(); }, "12-stopped.png");
        steps.push_back([this](Then then) { mode(ce::PaneMode::Game11, "12-stopped-game.png", then); });
        does([] { char_weapon_set(2); }, "13-water-empty.png");
        steps.push_back([this](Then then) { find(Slot::MainHand, "", then); });
        steps.push_back([this](Then then) { random(1, "14-water-weapon.png", then); });
        does([] { char_exports(true); }, "15-exports-light.png");
        does([] { castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Dark); }, "16-exports-dark.png");
        does([] {
            char_tool()->edit([](ce::Editor& e) {
                std::string error;
                e.set_piece_color(Slot::Chest, ce::Rgb{200, 40, 40}, error);
                e.show_piece(Slot::Shoulders, false);
            });
            char_show(2, static_cast<int>(Slot::Chest));
        }, "17-exports-color-by-hand.png");
        steps.push_back([this](Then then) {
            size(1080, 620);   // the smallest
            char_show(5, -1);
            char_move();
            wait_until([] { return char_tool()->pad() || !char_tool()->moving_about(); }, [this, then] { shot("18-smallest.png", then); }, 90000);
        });
        steps.push_back([this](Then then) { race("CharrMale", [this, then] {
            wait_until([] { return char_tool()->pad() || !char_tool()->moving_about(); }, [this, then] {
                size(1360, 820);
                char_exports(false);
                char_show(5, -1);
                char_tool()->ask(0.0f, 5.0f);
                wait_ms(1200, [this, then] { shot("19-another-race-runs.png", then); });
            }, 90000);
        }); });
        steps.push_back([this](Then then) {
            close_tool_window(char_top());
            wait_ms(300, then);
        });
    }

    void build() {
        const char* only = std::getenv("CASTLEMIST_SHELL_TOUR_SET");
        if (only && std::string(only) == "combat") return combat_steps();
        if (only && std::string(only) == "versions") return version_steps();
        if (only && std::string(only) == "view") return view_steps();
        if (only && std::string(only) == "closet") return closet_steps();
        if (only && std::string(only) == "npc") return npc_steps();
        if (only && std::string(only) == "links") return link_steps();
        if (only && std::string(only) == "random") return random_steps();
        if (only && std::string(only) == "undo") return undo_steps();
        if (only && std::string(only) == "sounds") return sound_steps();
        if (only && std::string(only) == "moves") return move_steps();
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
