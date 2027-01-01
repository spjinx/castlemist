/// @file
/// @brief CASTLEMIST_SHELL_TOOLS_TOUR=<dir>: the screenshot tour of the shell's own
///        tool windows (tool_windows.h).
///
/// Opens the NPC catalogue on the open archive, previews an NPC with a body
/// model and one whose race body is dressed from its look, then the Character
/// Ripper with a character previewed, its composition and its look editor. Each
/// stop writes a PNG into <dir>, and tools-tour.txt says what happened.
///
/// The Ripper's stop needs an account, and the tour never uses a real one:
/// CASTLEMIST_RIPPER_FIXTURE=<dir> names canned API answers (the shape of
/// tests/data/character), and CASTLEMIST_KEY_DIR must point the key store at a
/// scratch folder, where the tour saves a made-up key through the key manager.
/// Without both, the Ripper's stop is skipped and the log says so. The tour never
/// saves a look.
///
/// CASTLEMIST_SHELL_ARMOR_TOUR=<dir> walks the Armor sets window the same way.
///
/// The pictures are DWM's copies of the windows (save_window_png), and the log
/// counts the frames Slint drew on each. When they were first taken (2026-12-18)
/// that copy was white wherever a GPU renderer had drawn, on the shell's main
/// window as well, so they were taken with SLINT_BACKEND=winit-software.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/model_sounds.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_armor.h"
#include "castlemist/character/dress_store.h"
#include "castlemist/character/manifest_json.h"
#include "castlemist/ui/shell_character.h"
#include "castlemist/ui/shell_npc.h"
#include "castlemist/ui/theme.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using castlemist::ui::ModelSurface;

class ToolsTour {
public:
    ToolsTour(App& a, std::filesystem::path d, bool armor) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "tools-tour.txt");
        const char* f = std::getenv("CASTLEMIST_TOOLS_TOUR_NPC");
        if (f && *f) npc_filter = f;
        if (armor) build_armor();
        else build();
        // Once the index's category tree is on show: the archive and its index are open.
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [this] {
            log << "archive and index open: " << (app.cat && app.cat->indexed ? "yes" : "NO") << "\n";
            next();
        }, 180000);
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::function<void(std::function<void()>)>> steps;
    size_t at = 0;
    slint::Timer timer;
    std::string npc_filter;

    void next() {
        log.flush();
        if (at >= steps.size()) return finish();
        const size_t i = at++;
        steps[i]([this] { next(); });
    }
    void finish() {
        log << "done\n";
        log.close();
        cm::request_close();
    }
    void wait_ms(int ms, std::function<void()> then) { timer.start(slint::TimerMode::SingleShot, milliseconds(ms), std::move(then)); }
    void wait_until(std::function<bool()> cond, std::function<void()> then, int budget_ms) {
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
    void fit(HWND top, int want_w, int want_h) {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        const int w = std::min(want_w, static_cast<int>(work.right - work.left) - 80);
        const int h = std::min(want_h, static_cast<int>(work.bottom - work.top) - 80);
        place_tool_window(top, work.left + 40, work.top + 40, w, h);
        log << "  window " << w << " x " << h << " in a work area of " << (work.right - work.left) << " x "
            << (work.bottom - work.top) << "\n";
    }
    void shot(HWND top, ModelSurface* surface, const std::string& name, std::function<void()> then) {
        if (!top) {
            log << "shot " << name << " FAILED (no window)\n";
            return then();
        }
        wait_ms(700, [this, top, surface, name, then] {
            // The 3D view as its renderer last drew it, pasted over the capture.
            std::vector<Overlay> overlays;
            Overlay o;
            o.bmp_path = (dir / "view.bmp").string();
            if (surface && surface->save_frame(o.bmp_path, o.screen)) overlays.push_back(o);
            const bool ok = save_window_png(top, (dir / name).string(), overlays);
            RECT wr{};
            GetWindowRect(top, &wr);
            log << "shot " << name << (ok ? " ok" : " FAILED") << " (" << (wr.right - wr.left) << " x " << (wr.bottom - wr.top)
                << ", " << (app.gpu ? "window frames " + std::to_string(tool_window_frames(top)) + " on the GPU renderer"
                                    : std::string("software renderer"))
                << ", 3D view " << (overlays.empty() ? "NOT captured" : "captured") << ", frames drawn "
                << (surface ? surface->frames() : 0) << ")\n";
            std::error_code ec;
            std::filesystem::remove(dir / "view.bmp", ec);
            then();
        });
    }

    // The first creature of the kind wanted: a body model ("model N"), or a race body.
    int find_group(bool model, int skip = 0) const {
        const cm::NpcTool* t = npc_tool();
        if (!t) return -1;
        for (size_t i = 0; i < t->groups().size(); ++i) {
            const std::string& l = t->groups()[i].label;
            const bool is_model = l.rfind("model ", 0) == 0;
            if (l == "(no body)" || t->groups()[i].key == cm::NpcTool::kAllKey) continue;
            if (is_model == model && skip-- == 0) return static_cast<int>(i);
        }
        return -1;
    }

    // A body model worth a picture: the list's most used ones include placeholders
    // of a couple of triangles, so the tour moves on to the next until one has a body.
    void npc_stop(bool model, const char* file, std::function<void()> then, int skip = 0) {
        cm::NpcTool* t = npc_tool();
        const int g = find_group(model, skip);
        if (!t || g < 0) {
            log << file << ": no " << (model ? "body-model" : "race-body") << " creature in the list\n";
            return then();
        }
        t->select_group(g);
        t->select_npc(0, true);
        const auto started = Clock::now();
        wait_until([] {
            const cm::NpcTool* t = npc_tool();
            return !t || (t->preview_id() != 0 && !t->preview_busy());
        }, [this, model, file, then, started, skip] {
            cm::NpcTool* t = npc_tool();
            if (!t) return then();
            if (model && skip < 12 && (!t->surface() || t->surface()->stats().triangles < 2000)) {
                log << file << ": \"" << t->groups()[static_cast<size_t>(t->group())].label << "\" has "
                    << (t->surface() ? t->surface()->stats().triangles : 0) << " triangles, trying the next body model\n";
                return npc_stop(model, file, then, skip + 1);
            }
            const cm::NpcTool::NpcRow row = t->npc_row(t->npc());
            log << file << ": creature \"" << t->groups()[static_cast<size_t>(t->group())].label << "\", NPC "
                << row.id << " " << row.name << ", preview after "
                << std::chrono::duration_cast<milliseconds>(Clock::now() - started).count() << " ms: " << t->preview_note()
                << " | clips " << t->clips().size() << ", model on show " << (t->surface() && t->surface()->has_model() ? "yes" : "NO")
                << "\n";
            shot(npc_top(), t->surface(), file, then);
        }, 180000);
    }

    // ---- the Armor sets window (CASTLEMIST_SHELL_ARMOR_TOUR)

    static long long ms_since(Clock::time_point t) { return std::chrono::duration_cast<milliseconds>(Clock::now() - t).count(); }

    // Runs @p change on the tool, waits for the preview it asks for, logs it and takes a picture.
    void armor_stop(const char* file, std::function<bool(cm::ArmorTool&)> change, std::function<void()> then) {
        cm::ArmorTool* t = armor_tool();
        if (!t) return then();
        const unsigned before = t->previews_done();
        const auto started = Clock::now();
        if (!change(*t)) {
            log << file << ": NOT found | " << t->status() << "\n";
            return then();
        }
        const long long ui_ms = ms_since(started);
        wait_until([before] {
            const cm::ArmorTool* t = armor_tool();
            return !t || (!t->preview_busy() && t->previews_done() > before);
        }, [this, file, then, started, ui_ms] {
            cm::ArmorTool* t = armor_tool();
            if (!t) return then();
            log << file << ": UI " << ui_ms << " ms, preview after " << ms_since(started) << " ms: " << t->preview_note()
                << " | model on show " << (t->surface() && t->surface()->has_model() ? "yes" : "NO") << " | " << t->status() << "\n";
            for (const cm::ArmorTool::PieceRow& p : t->pieces())
                log << "    " << p.slot << ": " << p.name << (p.note.empty() ? "" : " (" + p.note + ")") << "\n";
            shot(armor_top(), t->surface(), file, then);
        }, 180000);
    }

    void build_armor() {
        steps.push_back([this](std::function<void()> then) {
            log << "Armor sets\n";
            const auto started = Clock::now();
            open_armor_window(app.top);
            wait_until([] { return armor_tool() != nullptr; }, [this, then, started] {
                fit(armor_top(), 1440, 900);
                // The first time: the content map is built from the archive.
                const auto listed = [this, then, started] {
                    wait_until([] {
                        const cm::ArmorTool* t = armor_tool();
                        return !t || t->loaded();
                    }, [this, then, started] {
                        cm::ArmorTool* t = armor_tool();
                        if (!t) return then();
                        log << "  list after " << ms_since(started) << " ms: " << t->count_text() << " | " << t->status() << "\n";
                        shot(armor_top(), t->surface(), "armor-list.png", then);
                    }, 1500000);
                };
                if (!armor_tool() || armor_tool()->loaded() || armor_tool()->busy()) return listed();
                log << "  no content map yet: " << armor_tool()->status() << "\n";
                shot(armor_top(), armor_tool()->surface(), "armor-no-map.png", listed);
            }, 20000);
        });
        const auto pick = [](cm::ArmorTool& t, const char* name, int weight) {
            t.set_weight(-1);
            const int row = t.find_row(name, weight);
            t.select_set(row, true);
            t.set_weight(weight);   // brings the picked row into the list on show
            return row >= 0;
        };
        steps.push_back([this, pick](std::function<void()> then) {
            armor_stop("armor-draconic.png", [pick](cm::ArmorTool& t) { return pick(t, "Draconic", castlemist::armor::Heavy); }, then);
        });
        steps.push_back([this](std::function<void()> then) {
            armor_stop("armor-dyed.png", [this](cm::ArmorTool& t) {
                t.open_channel(0);
                if (t.palette().empty()) return false;
                // A blue and a gold, by name; the last dye of the palette stands in for one that is gone.
                const auto dye = [&t](const char* name) {
                    for (const cm::ArmorTool::DyeCell& d : t.palette())
                        if (d.name == name) return d.id;
                    return t.palette().back().id;
                };
                const uint32_t gold = dye("Gold");
                t.set_dye(1, gold);
                // As the user does it: find the name, click the cell.
                t.set_dye_filter("cobalt");
                log << "  palette \"cobalt\": " << t.palette().size() << " dyes\n";
                t.pick_dye(0);
                t.set_dye_filter("");
                log << "  palette: " << t.palette().size() << " dyes, picked cell " << t.palette_current() << "\n";
                return true;
            }, then);
        });
        steps.push_back([this](std::function<void()> then) {
            armor_stop("armor-piece-off.png", [](cm::ArmorTool& t) {
                t.open_channel(-1);
                t.set_piece_on(0, false);
                return t.pieces()[0].fits;
            }, then);
        });
        steps.push_back([this, pick](std::function<void()> then) {
            armor_stop("armor-charr.png", [pick](cm::ArmorTool& t) {
                t.clear_dyes();
                t.set_race(1);
                return pick(t, "Magus", castlemist::armor::Light);
            }, then);
        });
        steps.push_back([this](std::function<void()> then) {
            armor_stop("armor-asura.png", [](cm::ArmorTool& t) {
                t.set_race(0);
                t.set_female(true);
                return true;
            }, then);
        });
        // The search as it is typed, over every group there is.
        steps.push_back([this](std::function<void()> then) {
            cm::ArmorTool* t = armor_tool();
            if (!t) return then();
            t->set_full_only(false);
            t->set_weight(-1);
            log << "search, every set (" << t->count_text() << "):";
            const std::string text = "sheepskin";
            for (size_t n = 1; n <= text.size(); ++n) {
                const auto started = Clock::now();
                t->set_filter(text.substr(0, n));
                log << " " << std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - started).count() << " us";
            }
            log << " | " << t->count_text() << "\n";
            armor_stop("armor-search.png", [](cm::ArmorTool& t) {
                t.select_set(0, true);
                return t.set_count() > 0;
            }, then);
        });
        for (const auto kind : {cm::ArmorTool::Export::Character, cm::ArmorTool::Export::Pieces, cm::ArmorTool::Export::VRChat})
            steps.push_back([this, kind](std::function<void()> then) {
                cm::ArmorTool* t = armor_tool();
                if (!t) return then();
                const auto started = Clock::now();
                t->export_set(kind, kind == cm::ArmorTool::Export::Character ? (dir / "set.glb").wstring() : dir.wstring());
                wait_until([] {
                    const cm::ArmorTool* t = armor_tool();
                    return !t || !t->busy();
                }, [this, then, started, kind] {
                    const cm::ArmorTool* t = armor_tool();
                    if (t) log << "export after " << ms_since(started) << " ms: " << t->status() << "\n";
                    if (!t || kind != cm::ArmorTool::Export::Character) return then();
                    shot(armor_top(), armor_tool()->surface(), "armor-export.png", then);
                }, 600000);
            });
        steps.push_back([this](std::function<void()> then) {
            close_tool_window(armor_top());
            wait_ms(300, then);
        });
    }

    void build() {
        // ---- the NPC catalogue
        steps.push_back([this](std::function<void()> then) {
            log << "NPC catalogue\n";
            const auto started = Clock::now();
            open_npc_window(app.top);
            wait_until([] { return npc_tool() != nullptr; }, [this, then, started] {
                fit(npc_top(), 1400, 860);
                // The first time: the content map and the catalogue are built from the archive.
                wait_until([] {
                    const cm::NpcTool* t = npc_tool();
                    return !t || (!t->busy() && !t->groups().empty());
                }, [this, then, started] {
                    const cm::NpcTool* t = npc_tool();
                    log << "  catalogue after " << ms_since(started) << " ms: " << (t ? t->groups().size() : 0) << " creatures | "
                        << (t ? t->status() : std::string()) << "\n";
                    wait_until([] {
                        const cm::NpcTool* t = npc_tool();
                        return !t || !t->reading();
                    }, [this, then, started] {
                        const cm::NpcTool* t = npc_tool();
                        log << "  names and lines after " << ms_since(started) << " ms | " << (t ? t->status() : std::string()) << "\n";
                        then();
                    }, 600000);
                }, 1500000);
            }, 20000);
        });
        steps.push_back([this](std::function<void()> then) {
            if (cm::NpcTool* t = npc_tool(); t && !npc_filter.empty()) {
                const auto started = Clock::now();
                t->set_filter(npc_filter);
                log << "  filter \"" << npc_filter << "\": " << t->groups().size() << " creatures in " << ms_since(started) << " ms\n";
            }
            npc_tool()->set_by_family(false);   // the stops go by body
            npc_stop(true, "npc-model.png", then);
        });
        // What a search finds and what the NPC uses; then what the first named one that speaks says.
        steps.push_back([this](std::function<void()> then) {
            cm::NpcTool* t = npc_tool();
            if (!t || !npc_filter.empty()) return then();
            const std::string word = "queen";
            const auto started = Clock::now();
            t->set_filter(word);
            log << "  search \"" << word << "\": " << t->npc_count() << " NPCs in " << ms_since(started) << " ms\n";
            npc_search_box(word);
            npc_tab(3);
            t->select_npc(0, true);
            wait_until([] {
                const cm::NpcTool* t = npc_tool();
                return !t || !t->preview_busy();
            }, [this, then] {
                cm::NpcTool* t = npc_tool();
                if (!t) return then();
                log << "  NPC " << t->preview_id() << ": " << t->uses().size() << " uses\n";
                shot(npc_top(), t->surface(), "npc-uses.png", then);
            }, 180000);
        });
        steps.push_back([this](std::function<void()> then) {
            cm::NpcTool* t = npc_tool();
            if (!t || !npc_filter.empty()) return then();
            npc_search_box("");
            t->set_filter("");
            t->select_group(0);
            int row = 0;
            while (row + 1 < static_cast<int>(t->npc_count()) && !t->npc_row(row).lines) ++row;
            const std::string id = std::to_string(t->npc_row(row).id);   // its number picks it
            npc_search_box(id);
            t->set_filter(id);
            npc_tab(4);
            t->select_npc(0, true);
            const auto started = Clock::now();
            wait_until([] {
                const cm::NpcTool* t = npc_tool();
                return !t || (!t->preview_busy() && std::all_of(t->lines().begin(), t->lines().end(), [](const auto& l) { return l.checked; }));
            }, [this, then, started] {
                cm::NpcTool* t = npc_tool();
                if (!t) return then();
                size_t open = 0, play = 0;
                for (const cm::NpcTool::LineRow& l : t->lines()) open += l.open, play += l.state == cm::PackVoice::Play;
                log << "  NPC " << t->preview_id() << ": " << t->lines().size() << " lines, " << open << " open, " << play
                    << " with a sound that plays, after " << ms_since(started) << " ms\n";
                shot(npc_top(), t->surface(), "npc-lines.png", [then] {
                    npc_tab(0);
                    npc_search_box("");
                    if (cm::NpcTool* t = npc_tool()) t->set_filter("");
                    then();
                });
            }, 180000);
        });
        steps.push_back([this](std::function<void()> then) { npc_stop(false, "npc-race-body.png", then); });
        steps.push_back([this](std::function<void()> then) {
            close_tool_window(npc_top());
            wait_ms(300, then);
        });

        // ---- the Character Ripper, on a fixture account
        steps.push_back([this](std::function<void()> then) {
            const char* fixture = std::getenv("CASTLEMIST_RIPPER_FIXTURE");
            const char* keys = std::getenv("CASTLEMIST_KEY_DIR");
            if (!fixture || !*fixture || !keys || !*keys) {
                log << "Character Ripper SKIPPED: set CASTLEMIST_RIPPER_FIXTURE (canned API answers) and CASTLEMIST_KEY_DIR "
                       "(a scratch key store); the tour never uses a real key\n";
                at = steps.size();
                return then();
            }
            log << "Character Ripper (fixture account, scratch key store)\n";
            cm::use_ripper_fixture(fixture);
            open_ripper_window(app.top);
            wait_until([] { return ripper_tool() != nullptr; }, [this, then] {
                fit(ripper_top(), 1500, 900);
                then();
            }, 20000);
        });
        // A made-up key, saved through the key manager into the scratch store.
        steps.push_back([this](std::function<void()> then) {
            open_keys_window(ripper_top(), [] {
                if (cm::RipperTool* t = ripper_tool()) t->reload_keys();
            });
            wait_until([] { return keys_tool() != nullptr; }, [this, then] {
                cm::KeysTool* k = keys_tool();
                if (!k) {
                    log << "  key manager did not open\n";
                    return then();
                }
                k->set_name("Fixture account");
                k->set_field_text(L"00000000-FIXTURE-NOT-A-REAL-KEY-000000000000");
                k->save();
                log << "  key manager: " << k->names().size() << " key(s) saved | " << k->message() << "\n";
                shot(keys_top(), nullptr, "ripper-keys.png", [this, then] {
                    close_tool_window(keys_top());
                    wait_ms(300, then);
                });
            }, 20000);
        });
        steps.push_back([this](std::function<void()> then) {
            cm::RipperTool* t = ripper_tool();
            if (!t) return then();
            log << "  keys listed: " << t->keys().size() << "\n";
            t->fetch_characters();
            wait_until([] {
                const cm::RipperTool* t = ripper_tool();
                return !t || !t->busy();
            }, [this, then] {
                cm::RipperTool* t = ripper_tool();
                if (!t) return then();
                log << "  characters: " << t->characters().size() << " | " << t->status() << "\n";
                int pick = t->characters().empty() ? -1 : 0;
                for (size_t i = 0; i < t->characters().size(); ++i)
                    if (t->characters()[i] == "Test Character") pick = static_cast<int>(i);
                if (pick < 0) return then();
                t->select_character(pick);
                const auto started = Clock::now();
                wait_until([] {
                    const cm::RipperTool* t = ripper_tool();
                    return !t || (!t->busy() && t->has_character() && !t->preview_busy() && t->previews_done() > 0);
                }, [this, then, started] {
                    cm::RipperTool* t = ripper_tool();
                    if (!t) return then();
                    log << "  " << t->status() << "\n  preview after "
                        << std::chrono::duration_cast<milliseconds>(Clock::now() - started).count() << " ms: " << t->preview_note()
                        << " | model on show " << (t->surface() && t->surface()->has_model() ? "yes" : "NO") << "\n";
                    for (const cm::RipperTool::PartRow& p : t->parts())
                        log << "    part " << p.name << ": " << p.status << (p.reason.empty() ? "" : " (" + p.reason + ")") << "\n";
                    shot(ripper_top(), t->surface(), "ripper-character.png", then);
                }, 600000);
            }, 60000);
        });
        // CASTLEMIST_SHELL_TOUR_SET=sounds: the View page with the sounds on, at volume 0 while the idle plays.
        if (const char* set = std::getenv("CASTLEMIST_SHELL_TOUR_SET"); set && std::string(set) == "sounds") {
            steps.push_back([this](std::function<void()> then) {
                cm::RipperTool* t = ripper_tool();
                if (!t || !t->has_character()) return then();
                ripper_show_page(3);
                cm::set_model_sound_volume(0);
                cm::set_model_sounds(true);
                const unsigned before = t->previews_done();
                t->idle_pose();
                wait_until([before] {
                    const cm::RipperTool* t = ripper_tool();
                    return !t || (!t->preview_busy() && t->previews_done() > before && t->sound_note().find("clip") != std::string::npos);
                }, [this, then] {
                    cm::RipperTool* t = ripper_tool();
                    if (!t) return then();
                    log << "  sounds: " << t->sound_note() << "\n";
                    t->pause_on_frame(3);
                    cm::set_model_sound_volume(50);   // paused: nothing plays
                    shot(ripper_top(), t->surface(), "ripper-sounds.png", [this, then] {
                        castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // never saved
                        if (cm::RipperTool* t = ripper_tool()) t->pause_on_frame(4);
                        shot(ripper_top(), ripper_tool() ? ripper_tool()->surface() : nullptr, "ripper-sounds-light.png", [this, then] {
                            castlemist::ui::load_theme_preference();   // the saved one, with its own colour
                            cm::set_model_sounds(false);
                            then();
                        });
                    });
                }, 120000);
            });
            return;
        }
        steps.push_back([this](std::function<void()> then) {
            cm::RipperTool* t = ripper_tool();
            if (!t || !t->has_character()) return then();
            ripper_show_page(1);
            shot(ripper_top(), t->surface(), "ripper-composition.png", then);
        });
        // Dress up: the lists, four looks from the scratch look file, then the light theme and a narrow window.
        steps.push_back([this](std::function<void()> then) {
            cm::RipperTool* t = ripper_tool();
            if (!t || !t->has_character()) return then();
            ripper_show_page(4);
            t->dress().open();
            wait_until([] { return !ripper_tool() || !ripper_tool()->dress().rows().empty(); }, [this, then] {
                cm::RipperTool* t = ripper_tool();
                if (!t) return then();
                log << "  dress up: " << t->dress().rows().size() << " skins | " << t->dress().note() << "\n";
                shot(ripper_top(), t->surface(), "ripper-dress.png", then);
            }, 600000);
        });
        for (const int look : {1, 2, 3, 4})
            steps.push_back([this, look](std::function<void()> then) {
                namespace ch = castlemist::character;
                cm::RipperTool* t = ripper_tool();
                if (!t || !t->has_character() || t->characters().empty()) return then();
                ch::DressLook l;
                if (look == 1) {
                    l.set("Coat", {1314u, {473, 1682, 473, 1682}});
                    l.set("Leggings", {691u, {}});
                    l.set("WeaponA1", {4679u, {}});
                } else if (look == 2) {
                    l.set("Coat", {694u, {1682, 1682, 1682, 1682}});
                    l.set("Gloves", {1357u, {}});
                    l.set("Backpack", {2351u, {}});
                    l.set("Helm", {0u, {}});
                } else if (look == 4) {
                    l.set("Coat", {1314u, {}});
                    l.infusion = 88522;   // Crystal Infusion
                } else {
                    l.set("Outfit", {17u, {473, 0, 0, 0}});
                }
                const std::string name = "Look " + std::to_string(look);
                ch::DressStore store;
                store.load(ch::default_dress_file(), nullptr);
                store.set(t->dress().dressed().manifest.name, name, l);
                store.save(ch::default_dress_file(), nullptr);
                const unsigned before = t->previews_done();
                const auto started = Clock::now();
                t->dress().load_look(name);
                wait_until([before] {
                    const cm::RipperTool* t = ripper_tool();
                    return !t || (!t->preview_busy() && t->previews_done() > before);
                }, [this, then, look, started] {
                    cm::RipperTool* t = ripper_tool();
                    if (!t) return then();
                    log << "  look " << look << " on show after "
                        << std::chrono::duration_cast<milliseconds>(Clock::now() - started).count() << " ms | " << t->dress().note() << "\n";
                    // For character-assemble. Not by save_manifest: its status line would be in the picture.
                    std::ofstream(dir / ("look" + std::to_string(look) + ".json"), std::ios::binary)
                        << castlemist::character::manifest_to_json(t->dress().dressed().manifest).dump(2) << '\n';
                    t->dress().select_slot(look == 1 ? 2 : look == 2 ? 6 : look == 3 ? 13 : static_cast<int>(t->dress().slots().size()) - 1);
                    if (look == 1 || look == 3) t->dress().open_channel(0);
                    shot(ripper_top(), t->surface(), "ripper-dress-look" + std::to_string(look) + ".png", then);
                }, 120000);
            });
        steps.push_back([this](std::function<void()> then) {
            cm::RipperTool* t = ripper_tool();
            if (!t || !t->has_character()) return then();
            castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // never saved
            t->dress().load_look("Look 1");
            t->dress().select_slot(2);
            wait_ms(4000, [this, then] {
                shot(ripper_top(), ripper_tool() ? ripper_tool()->surface() : nullptr, "ripper-dress-light.png", [this, then] {
                    fit(ripper_top(), 1000, 760);
                    shot(ripper_top(), ripper_tool() ? ripper_tool()->surface() : nullptr, "ripper-dress-light-narrow.png", [this, then] {
                        castlemist::ui::load_theme_preference();
                        fit(ripper_top(), 1500, 900);
                        if (cm::RipperTool* t = ripper_tool()) t->dress().reset_all();
                        wait_until([] { return !ripper_tool() || !ripper_tool()->preview_busy(); }, then, 60000);
                    });
                });
            });
        });
        steps.push_back([this](std::function<void()> then) {
            cm::RipperTool* t = ripper_tool();
            if (!t || !t->has_character()) return then();
            ripper_show_page(2);
            wait_until([] {
                const cm::RipperTool* t = ripper_tool();
                return !t || (t->options() != nullptr && !t->options_pending());
            }, [this, then] {
                cm::RipperTool* t = ripper_tool();
                if (!t) return then();
                log << "  look pictures: " << (t->options() ? t->options()->size() : 0) << " | " << t->status() << "\n";
                shot(ripper_top(), t->surface(), "ripper-look.png", then);
            }, 600000);
        });
        // A look change, composed again: the preview follows the choices (nothing is saved).
        steps.push_back([this](std::function<void()> then) {
            cm::RipperTool* t = ripper_tool();
            if (!t || !t->has_character() || !t->options() || t->options()->size() < 2) return then();
            const unsigned before = t->previews_done();
            t->set_look_tab(1);
            wait_until([] {
                const cm::RipperTool* t = ripper_tool();
                return !t || (t->options() != nullptr && !t->options_pending());
            }, [this, then, before] {
                cm::RipperTool* t = ripper_tool();
                if (!t || !t->options() || t->options()->size() < 2) return then();
                size_t drawn = 0;
                for (const auto& im : *t->options()) drawn += im.w > 0 && im.h > 0 && !im.px.empty();
                log << "  hair pictures: " << t->options()->size() << ", " << drawn << " with pixels ("
                    << t->options()->front().w << " x " << t->options()->front().h << ", "
                    << t->options()->front().px.size() << " bytes) | " << t->status() << "\n";
                shot(ripper_top(), t->surface(), "ripper-look-hair.png", [this, then, before] {
                cm::RipperTool* t = ripper_tool();
                if (!t || !t->options() || t->options()->size() < 2) return then();
                t->pick_option(static_cast<int>(t->options()->size()) > 3 ? 3 : 1);
                wait_until([before] {
                    const cm::RipperTool* t = ripper_tool();
                    return !t || (!t->preview_busy() && t->previews_done() > before);
                }, [this, then, before] {
                    cm::RipperTool* t = ripper_tool();
                    if (!t) return then();
                    log << "  after another hair: previews composed " << t->previews_done() << " (was " << before << "), look unsaved "
                        << (t->look_dirty() ? "yes" : "no") << " | " << t->preview_note() << "\n";
                    shot(ripper_top(), t->surface(), "ripper-look-changed.png", then);
                }, 600000);
                });
            }, 600000);
        });
        // Away to another tab and back: the pictures of a tab already rendered come back at once.
        steps.push_back([this](std::function<void()> then) {
            cm::RipperTool* t = ripper_tool();
            if (!t || !t->has_character() || t->look_tab() != 1 || !t->options()) return then();
            t->set_look_tab(2);
            wait_until([] {
                const cm::RipperTool* t = ripper_tool();
                return !t || (t->options() != nullptr && !t->options_pending());
            }, [this, then] {
                cm::RipperTool* t = ripper_tool();
                if (!t) return then();
                const size_t ears = t->options() ? t->options()->size() : 0;
                t->set_look_tab(1);
                log << "  ear pictures: " << ears << ", then back to hair: "
                    << (t->options() ? t->options()->size() : 0) << " pictures, "
                    << (t->options_pending() ? "rendering" : "already there") << "\n";
                wait_ms(300, [this, then] {
                    cm::RipperTool* t = ripper_tool();
                    if (!t) return then();
                    shot(ripper_top(), t->surface(), "ripper-look-back.png", [this, then] {
                        const auto mode = castlemist::ui::g_theme_mode;
                        castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // never saved
                        shot(ripper_top(), ripper_tool() ? ripper_tool()->surface() : nullptr, "ripper-look-light.png", [then, mode] {
                            castlemist::ui::apply_theme(mode, castlemist::ui::g_theme_custom_accent);
                            then();
                        });
                    });
                });
            }, 600000);
        });
        // The face details: every slider as saved, then all at one end and at the other.
        for (const int percent : {50, 0, 100})
            steps.push_back([this, percent](std::function<void()> then) {
                cm::RipperTool* t = ripper_tool();
                if (!t || !t->has_character()) return then();
                t->set_look_tab(4);
                const auto rows = t->face_sliders();
                size_t dead = 0;
                for (size_t i = 0; i < rows.size(); ++i) {
                    dead += !rows[i].note.empty();
                    t->set_face_slider(static_cast<int>(i), percent, true);
                }
                wait_ms(500, [this, then, percent, dead] {
                    wait_until([] {
                        const cm::RipperTool* t = ripper_tool();
                        return !t || (!t->face_busy() && !t->preview_busy());
                    }, [this, then, percent, dead] {
                        cm::RipperTool* t = ripper_tool();
                        if (!t) return then();
                        log << "  face details at " << percent << " %: " << t->face_sliders().size() << " sliders, " << dead
                            << " do nothing here\n";
                        shot(ripper_top(), t->surface(), "ripper-face-" + std::to_string(percent) + ".png", then);
                    }, 60000);
                });
            });
        steps.push_back([this](std::function<void()> then) {
            close_tool_window(ripper_top());
            wait_ms(300, then);
        });
    }
};

std::unique_ptr<ToolsTour> g_tour;

} // namespace

static void start_tour(App& app, const std::string& dir, bool armor) {
    // On the next turn: the shell is still starting when the tool windows are installed.
    slint::invoke_from_event_loop([&app, dir, armor] {
        if (!g_tour && !app.quitting) g_tour = std::make_unique<ToolsTour>(app, std::filesystem::path(dir), armor);
    });
}

void start_tools_tour(App& app, const std::string& dir) { start_tour(app, dir, false); }
void start_armor_tour(App& app, const std::string& dir) { start_tour(app, dir, true); }

void stop_tools_tour() { g_tour.reset(); }

} // namespace castlemist::shell
