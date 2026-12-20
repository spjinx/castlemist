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
/// The pictures are DWM's copies of the windows (save_window_png), and the log
/// counts the frames Slint drew on each. When they were first taken (2026-12-18)
/// that copy was white wherever a GPU renderer had drawn, on the shell's main
/// window as well, so they were taken with SLINT_BACKEND=winit-software.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_character.h"
#include "castlemist/ui/shell_npc.h"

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
    ToolsTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "tools-tour.txt");
        const char* f = std::getenv("CASTLEMIST_TOOLS_TOUR_NPC");
        if (f && *f) npc_filter = f;
        build();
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
    void shot(HWND top, ModelSurface* surface, const char* name, std::function<void()> then) {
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
            if (l == "(no body)") continue;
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
            const cm::NpcTool::NpcRow* row = t->npc() >= 0 ? &t->npcs()[static_cast<size_t>(t->npc())] : nullptr;
            log << file << ": creature \"" << t->groups()[static_cast<size_t>(t->group())].label << "\", NPC "
                << (row ? std::to_string(row->id) + " " + row->codename : std::string("none")) << ", preview after "
                << std::chrono::duration_cast<milliseconds>(Clock::now() - started).count() << " ms: " << t->preview_note()
                << " | clips " << t->clips().size() << ", model on show " << (t->surface() && t->surface()->has_model() ? "yes" : "NO")
                << "\n";
            shot(npc_top(), t->surface(), file, then);
        }, 180000);
    }

    void build() {
        // ---- the NPC catalogue
        steps.push_back([this](std::function<void()> then) {
            log << "NPC catalogue\n";
            open_npc_window(app.top);
            wait_until([] { return npc_tool() != nullptr; }, [this, then] {
                fit(npc_top(), 1400, 860);
                // The first time: the content map and the catalogue are built from the archive.
                wait_until([] {
                    const cm::NpcTool* t = npc_tool();
                    return !t || (!t->busy() && !t->groups().empty());
                }, [this, then] {
                    const cm::NpcTool* t = npc_tool();
                    log << "  catalogue: " << (t ? t->groups().size() : 0) << " creatures | " << (t ? t->status() : std::string()) << "\n";
                    then();
                }, 1500000);
            }, 20000);
        });
        steps.push_back([this](std::function<void()> then) {
            if (cm::NpcTool* t = npc_tool(); t && !npc_filter.empty()) {
                t->set_filter(npc_filter);
                log << "  filter \"" << npc_filter << "\": " << t->groups().size() << " creatures\n";
            }
            npc_stop(true, "npc-model.png", then);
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
        steps.push_back([this](std::function<void()> then) {
            cm::RipperTool* t = ripper_tool();
            if (!t || !t->has_character()) return then();
            ripper_show_page(1);
            shot(ripper_top(), t->surface(), "ripper-composition.png", then);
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
                    shot(ripper_top(), t->surface(), "ripper-look-back.png", then);
                });
            }, 600000);
        });
        steps.push_back([this](std::function<void()> then) {
            close_tool_window(ripper_top());
            wait_ms(300, then);
        });
    }
};

std::unique_ptr<ToolsTour> g_tour;

} // namespace

void start_tools_tour(App& app, const std::string& dir) {
    // On the next turn: the shell is still starting when the tool windows are installed.
    slint::invoke_from_event_loop([&app, dir] {
        if (!g_tour && !app.quitting) g_tour = std::make_unique<ToolsTour>(app, std::filesystem::path(dir));
    });
}

void stop_tools_tour() { g_tour.reset(); }

} // namespace castlemist::shell
