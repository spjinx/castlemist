/// @file
/// @brief The animation viewers' screenshot tour (shell_anim.h, make_anim_tour).
///
/// CASTLEMIST_SHELL_TOUR_ANIM=<dir>: once the archive and its index are open, opens
/// an animation file and plays a clip that has events, then opens the animation
/// graph, opens a machine and plays one of its states. Writes a PNG of each into
/// <dir> with tour.txt (what was opened, what the viewer listed and every event of
/// the clips played), and closes the application. Driven from timers, as the
/// shell's own tour (shell_tour.cpp), never by blocking the event loop.
///
/// What to open, each optional:
///   CASTLEMIST_SHELL_TOUR_ANIM_CLIP     base id of the animation file
///   CASTLEMIST_SHELL_TOUR_ANIM_NAME     the clip to play (its name; default: the first with events)
///   CASTLEMIST_SHELL_TOUR_ANIM_MODEL    file id of the model to play on (default: the viewer's own choice)
///   CASTLEMIST_SHELL_TOUR_ANIM_GRAPH    base id of the anic entry (default: the index's)
///   CASTLEMIST_SHELL_TOUR_ANIM_MACHINE  machine to open (default: the one bound to the clip's model)
///   CASTLEMIST_SHELL_TOUR_ANIM_STATE    state to play (default: "Ground Idle", else the first that plays)
///   CASTLEMIST_SHELL_TOUR_ANIM_SEQ      a sequence to play from the Sequences list, for a third shot
///   CASTLEMIST_SHELL_TOUR_ANIM_RIGS     base ids, comma separated: in place of the above, opens each
///                                       and shoots what the model picker and the summary say (rig-<base>.png);
///                                       a model with meshes, which the viewer does not open, gets what
///                                       its decoded file would make them say in tour.txt
///   CASTLEMIST_SHELL_TOUR_ANIM_PAD      base ids, comma separated: in place of the above, opens the Move
///                                       panel for each model and shoots its round pad: the first standing,
///                                       between walk and run, on a diagonal, to the side, in another stance
///                                       and on a slope, dark and light; the others between two clips

#include "shell_anim.h"

#include "shell_app.h"
#include "shell_move.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_model_info.h"
#include "castlemist/ui/shell_move.h"
#include "castlemist/ui/theme.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
namespace ex = castlemist::extract;
using std::chrono::milliseconds;

class AnimTour {
public:
    AnimTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "tour.txt");
        log << std::unitbuf;  // every line reaches the file, also when the run is cut short
        fit_on_screen();
        build();
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; },
                   [this] {
                       log << "catalogue " << (app.cat ? app.cat->rows() : 0) << " rows, indexed "
                           << (app.cat && app.cat->indexed ? "yes" : "NO") << "\n";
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
    uint32_t clip_base = 0, graph_base = 0, clip_host = 0;

    static std::string env(const char* name) {
        const char* v = std::getenv(name);
        return v ? v : "";
    }
    static uint32_t env_number(const char* name) { return static_cast<uint32_t>(std::strtoul(env(name).c_str(), nullptr, 10)); }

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
    /// The viewer has nothing left to load, and what it posted has arrived (two looks
    /// apart, so a result still on its way to the UI thread is not missed).
    void wait_settled(std::function<void()> then, int budget_ms = 180000) {
        const auto start = Clock::now();
        wait_until([this] { return app.anim->settled(); }, [this, then, start] {
            wait_ms(150, [this, then, start] {
                if (!app.anim->settled()) return wait_settled(then);
                log << "  settled after " << std::chrono::duration_cast<milliseconds>(Clock::now() - start).count() << " ms\n";
                then();
            });
        }, budget_ms);
    }
    void shot(const char* name, std::function<void()> then) {
        wait_ms(700, [this, name, then] {
            std::vector<Overlay> overlays;
            Overlay o;
            o.bmp_path = (dir / "view.bmp").string();
            if (cm::save_model_view(o.bmp_path, o.screen)) overlays.push_back(o);
            const bool ok = save_window_png(app.top, (dir / name).string(), overlays);
            log << "shot " << name << (ok ? " ok" : " FAILED") << ", 3D view " << (overlays.empty() ? "not on show" : "pasted")
                << ", playhead " << app.anim->time() << " of " << app.anim->duration() << " s\n";
            log.flush();
            std::error_code ec;
            std::filesystem::remove(dir / "view.bmp", ec);
            then();
        });
    }
    void open(uint32_t base, std::function<void()> then) {
        if (!base || !app.cat) {
            log << "  no entry to open\n";
            return then();
        }
        auto it = app.cat->row_of_base.find(base);
        if (it != app.cat->row_of_base.end()) app.select_node(app.cat->leaf_node[app.cat->leaf[it->second]]);
        wait_until([this] { return !app.list_busy; }, [this, base, then] {
            int pos = -1;
            auto it = app.cat->row_of_base.find(base);
            if (it != app.cat->row_of_base.end()) {
                const auto& v = *app.rows->view;
                auto f = std::find(v.begin(), v.end(), it->second);
                if (f != v.end()) pos = static_cast<int>(f - v.begin());
            }
            log << "  base " << base << " at list row " << pos << " of " << app.rows->view->size() << "\n";
            const auto asked = Clock::now();
            if (pos >= 0) {
                app.ui->set_current_row(pos);
                app.ui->invoke_ensure_row_visible(pos);
                app.activate(pos, true);
            } else {
                app.open_base(base);
            }
            wait_until([this, base] { return app.applied_base == base; }, [this, then, asked] {
                log << "  entry applied after " << std::chrono::duration_cast<milliseconds>(Clock::now() - asked).count()
                    << " ms, viewer " << app.viewer_id << ", view kind " << app.view_kind << "\n";
                wait_ms(100, then);
            });
        });
    }
    void report() {
        const cm::AnimState* s = app.anim->state();
        if (!s) {
            log << "  no animation session\n";
            return;
        }
        log << "  kind " << s->kind << ", host " << (s->host ? (s->host_self ? app.anim->self_host_label() : "file " + std::to_string(s->host_file)) : "none")
            << (app.anim->host_on_show() ? " (in the 3D view)" : "") << ", candidates " << s->host_candidates.size();
        if (!s->status.empty()) log << ", status \"" << s->status << "\"";
        if (!s->error.empty()) log << ", ERROR \"" << s->error << "\"";
        log << "\n";
        if (s->clip) {
            log << "  clip \"" << s->clip_name << "\", " << s->duration << " s, bone tracks " << s->fit.matched << " of " << s->fit.tracks
                << " on the model, from file " << s->clip_file << ", events " << s->events.size() << ", markers "
                << app.anim->timeline().markers.size() << "\n";
            for (const cm::AnimEventRow& r : app.anim->timeline().rows)
                log << "    " << r.time << "  " << r.kind << "  " << r.name << "  " << r.payload << "\n";
        } else {
            log << "  no clip\n";
        }
        log.flush();
    }

    /// What the model picker and the summary say of @p base, from the file itself
    /// (also for a model with meshes, which opens in the model view, not here).
    void rig_report(uint32_t base) {
        const auto& v = app.ui->global<AnimView>();
        const cm::AnimState* s = app.anim->state();
        const bool here = s && s->kind == 1 && s->base == base;
        log << "  viewer " << (here ? "the animation viewer" : "not the animation viewer (view kind " + std::to_string(app.view_kind) + ")") << "\n";
        if (here) log << "  picker \"" << std::string(v.get_host_label().data(), v.get_host_label().size()) << "\", summary \""
                      << std::string(v.get_summary().data(), v.get_summary().size()) << "\"\n";
        try {
            cm::AnimSession::Env env = cm::anim_session_env(to_utf8(cm::archive_path()));
            const std::shared_ptr<const nlohmann::json> tpl = env.tpl ? env.tpl() : nullptr;
            const std::unique_ptr<cm::AnimSource> src = env.open ? env.open() : nullptr;
            if (!tpl || !src) {
                log << "  (no template or archive for the file's own facts)\n";
                return;
            }
            const ex::AnimFileView f = ex::read_anim_file(src->read_base(base), *tpl);
            log << "  file: skeleton " << (f.hasSkeleton ? "own" : "none") << ", external rig " << f.externalSkeleton << ", meshes "
                << (f.hasGeometry ? "yes" : "no") << ", own clips " << f.ownClips << ", own animations " << cm::anim_own_animations(f) << "\n";
            for (size_t i = 0; i < f.ownClips && i < f.clips.size() && i < 8; ++i)
                log << "    own clip " << f.clips[i].name << (f.clips[i].token == cm::kAnimRestClipToken ? " (the rest clip)" : "") << "\n";
            log << "  as the picker would say it: \"" << cm::anim_self_host_label(f, false, [this](uint32_t id) {
                const std::string name = cm::viewer_name_of_file(id);
                return name.empty() ? "Model file " + std::to_string(id) : name + "  (file " + std::to_string(id) + ")";
            }) << "\", summary \"" << cm::anim_file_summary(f) << "\"\n";
        } catch (const std::exception& e) {
            log << "  (the file's own facts did not read: " << e.what() << ")\n";
        }
    }

    static std::vector<uint32_t> env_numbers(const char* name) {
        std::vector<uint32_t> out;
        const std::string list = env(name);
        for (size_t i = 0; i < list.size();) {
            const size_t j = std::min(list.find(',', i), list.size());
            if (const uint32_t b = static_cast<uint32_t>(std::strtoul(list.substr(i, j - i).c_str(), nullptr, 10))) out.push_back(b);
            i = j + 1;
        }
        return out;
    }

    /// The dot goes to a place of the pad; a while later the clips in use go to the log and into a picture.
    void pad_shot(float right, float ahead, const std::string& name) {
        steps.push_back([this, right, ahead, name](auto done) {
            MovePanel& move = app.anim->move();
            move.ask(right, ahead);
            wait_ms(1500, [this, name, done] {
                if (const auto* pad = app.anim->move().pad()) {
                    log << name << ": " << cm::pad_speed_label(pad->right(), pad->ahead());
                    for (size_t i = 0; i < pad->shares().size(); ++i)
                        if (pad->shares()[i] > 0.005f)
                            log << ", " << pad->tree().places[i].state << " " << static_cast<int>(pad->shares()[i] * 100.0f + 0.5f) << "%";
                    log << "\n";
                }
                shot_named(name + ".png", done);
            });
        });
    }
    void pad_step(std::function<void()> f) {
        steps.push_back([f = std::move(f)](auto done) {
            f();
            done();
        });
    }
    void open_pad(uint32_t base) {
        steps.push_back([this, base](auto done) {
            log << "pad " << base << "\n";
            app.anim->move().ask(0, 0);
            open(base, done);
        });
        steps.push_back([this](auto done) { wait_until([this] { return app.anim->state() && app.anim->state()->kind == 3; }, done, 60000); });
        steps.push_back([this](auto done) {
            app.ui->set_inspector_open(true);
            app.ui->set_inspector_tab(2);
            app.anim->set_clip_mode(2);
            const auto asked = Clock::now();
            wait_until([this] { return app.anim->move().active() && !app.anim->move().busy(); }, [this, done, asked] {
                log << "  read after " << std::chrono::duration_cast<milliseconds>(Clock::now() - asked).count() << " ms, "
                    << (app.anim->move().pad() ? std::to_string(app.anim->move().pad()->tree().places.size()) + " places" : "no pad") << "\n";
                app.anim->move().set_pad(true);
                done();
            }, 90000);
        });
    }
    bool build_pads() {
        const std::vector<uint32_t> bases = env_numbers("CASTLEMIST_SHELL_TOUR_ANIM_PAD");
        if (bases.empty()) return false;
        const auto theme = [this](castlemist::ui::ThemeMode mode) {
            pad_step([mode] { castlemist::ui::apply_theme(mode); });
        };
        for (size_t i = 0; i < bases.size(); ++i) {
            const std::string name = "pad-" + std::to_string(bases[i]);
            open_pad(bases[i]);
            if (i) {
                pad_shot(0.0f, 1.5f, name);
                continue;
            }
            pad_shot(0.0f, 0.0f, name + "-standing");
            pad_shot(0.0f, 3.65f, name + "-walk-run");
            pad_shot(2.6f, 2.6f, name + "-diagonal");
            pad_shot(5.3f, 0.0f, name + "-side");
            theme(castlemist::ui::ThemeMode::Light);
            pad_shot(0.0f, 0.0f, name + "-standing-light");
            pad_shot(0.0f, 3.65f, name + "-walk-run-light");
            theme(castlemist::ui::ThemeMode::Dark);
            // With the feet on a slope and the head to the camera; the loose parts swing already.
            pad_step([] {
                castlemist::extract::SlopedGround g;
                g.on = true;
                g.slope = 20.0f;
                cm::set_ground_under(g);
                cm::set_look_at_camera(true);
            });
            pad_shot(0.0f, 2.0f, name + "-slope");
            pad_step([this] {
                const cm::GroundUnder ground = cm::ground_under();
                const cm::LookAtCamera look = cm::look_at_camera();
                log << "  on the slope " << (ground.ok ? "yes" : "no") << " " << ground.note << ", looks at the camera "
                    << (look.ok && look.on ? "yes" : "no") << " " << look.note << ", swinging " << (cm::swinging_parts().on ? "on" : "off") << (cm::plant_wind().ok ? cm::plant_wind().on ? ", wind on" : ", wind off" : "") << "\n";
                cm::set_ground_under({});
                cm::set_look_at_camera(false);
            });
            steps.push_back([this](auto done) {
                app.anim->move().set_stance('s');
                wait_until([this] { return !app.anim->move().busy(); }, done, 90000);
            });
            pad_shot(0.0f, 3.65f, name + "-staff");
        }
        return true;
    }

    bool build_rigs() {
        const std::vector<uint32_t> bases = env_numbers("CASTLEMIST_SHELL_TOUR_ANIM_RIGS");
        for (const uint32_t base : bases) {
            steps.push_back([this, base](auto done) {
                log << "rig " << base << "\n";
                open(base, done);
            });
            steps.push_back([this, base](auto done) {
                const cm::AnimState* s = app.anim->state();
                if (s && s->kind == 1 && s->base == base) return wait_settled(done);
                wait_ms(1500, done);  // a model view: its own load
            });
            steps.push_back([this, base](auto done) {
                rig_report(base);
                report();
                const std::string name = "rig-" + std::to_string(base) + ".png";
                shot_named(name, done);
            });
        }
        return !bases.empty();
    }
    void shot_named(const std::string& name, std::function<void()> then) {
        names.push_back(name);
        shot(names.back().c_str(), std::move(then));
    }
    std::deque<std::string> names;  // shot() keeps the name's pointer until it fires

    void build() {
        if (build_rigs() || build_pads()) return;
        // ---- 1. an animation file, a clip with events playing ----
        steps.push_back([this](auto done) {
            clip_base = env_number("CASTLEMIST_SHELL_TOUR_ANIM_CLIP");
            if (!clip_base && app.cat) {
                // Any mid-sized animation (a MODL with an ANIM chunk and no GEOM).
                for (uint32_t r = 0; r < app.cat->rows() && !clip_base; ++r)
                    if (app.cat->kind_of_row(r) == cm::Kind::Animations && app.cat->size[r] > 200000 &&
                        app.cat->size[r] < 3000000)
                        clip_base = app.cat->base_id[r];
            }
            graph_base = env_number("CASTLEMIST_SHELL_TOUR_ANIM_GRAPH");
            if (!graph_base) graph_base = app.anim->graph_base();
            log << "animation file " << clip_base << ", graph " << graph_base << "\n";
            open(clip_base, done);
        });
        steps.push_back([this](auto done) { wait_settled(done); });
        steps.push_back([this](auto done) {
            const cm::AnimState* s = app.anim->state();
            if (s && s->file) log << "  " << cm::anim_file_summary(*s->file) << "; rows " << app.anim->clip_rows().size() << "\n";
            report();
            const uint32_t named = env_number("CASTLEMIST_SHELL_TOUR_ANIM_MODEL");
            // The models that use the file arrive when the session's host map is read
            // (seconds, once): the first of them shows the clip on a mesh.
            const auto asked = Clock::now();
            wait_until([this, named] {
                const cm::AnimState* st = app.anim->state();
                return named || !st || !st->host_candidates.empty();
            }, [this, done, named, asked] {
                const cm::AnimState* st = app.anim->state();
                const uint32_t model = named ? named : st && !st->host_candidates.empty() ? st->host_candidates.front() : 0;
                log << "  models known to use the file after " << std::chrono::duration_cast<milliseconds>(Clock::now() - asked).count()
                    << " ms: " << (st ? st->host_candidates.size() : 0) << "\n";
                if (!model) return done();
                log << "  picking model file " << model << "\n";
                app.anim->pick_host(model, false);
                wait_settled(done);
            }, 90000);
        });
        steps.push_back([this](auto done) {
            const auto& rows = app.anim->clip_rows();
            const std::string want = env("CASTLEMIST_SHELL_TOUR_ANIM_NAME");
            int row = -1;
            for (size_t i = 0; i < rows.size() && row < 0; ++i)
                if (rows[i].clip < 0) continue;  // a stance's heading
                else if (want.empty() ? rows[i].flags.find("event") != std::string::npos : rows[i].name == want) row = static_cast<int>(i);
            for (size_t i = 0; i < rows.size() && row < 0; ++i)
                if (rows[i].clip >= 0) row = static_cast<int>(i);
            if (row < 0) {
                log << "  no clip to play\n";
                return done();
            }
            log << "  clicking clip row " << row << " \"" << rows[static_cast<size_t>(row)].name << "\": " << rows[static_cast<size_t>(row)].detail
                << " | " << rows[static_cast<size_t>(row)].flags << "\n";
            const auto asked = Clock::now();
            app.anim->click_clip(row);
            wait_settled([this, done, asked] {
                log << "  clip on show " << std::chrono::duration_cast<milliseconds>(Clock::now() - asked).count() << " ms after the click\n";
                report();
                if (const cm::AnimState* s = app.anim->state()) clip_host = s->host ? s->host_file : 0;
                // Slow, so the shot catches a pose in mid-clip whenever it is taken.
                app.anim->set_speed(0.25f);
                done();
            });
        });
        steps.push_back([this](auto done) { shot("01-anim-clip.png", done); });
        steps.push_back([this](auto done) {  // the transport, as the buttons drive it
            const float before = app.anim->time();
            app.anim->toggle_play();
            const float paused = app.anim->time();
            wait_ms(300, [this, done, before, paused] {
                log << "  transport: playing moved the playhead (" << before << " s at the shot), paused it holds: "
                    << (app.anim->time() == paused ? "ok" : "FAILED") << "\n";
                app.anim->seek(0.5f, true);
                log << "  seek to the middle: " << app.anim->time() << " of " << app.anim->duration() << " s\n";
                app.anim->toggle_play();
                app.anim->set_speed(1.0f);
                done();
            });
        });

        // ---- 2. the graph: a machine opened, a state's clip playing ----
        steps.push_back([this](auto done) {
            log << "animation graph " << graph_base << "\n";
            open(graph_base, done);
        });
        steps.push_back([this](auto done) { wait_settled(done); });
        steps.push_back([this](auto done) {
            const cm::AnimState* s = app.anim->state();
            if (!s || !s->graph) {
                log << "  the graph did not open\n";
                report();
                return done();
            }
            log << "  " << cm::anim_graph_summary(*s->graph) << "; rows " << app.anim->graph_rows().size() << "\n";
            // The machine of the model the clip played on, unless one is named.
            int machine = env("CASTLEMIST_SHELL_TOUR_ANIM_MACHINE").empty() ? -1 : static_cast<int>(env_number("CASTLEMIST_SHELL_TOUR_ANIM_MACHINE"));
            for (const auto& m : s->graph->set.models)
                if (machine < 0 && clip_host && m.modelFileId == clip_host) machine = static_cast<int>(m.machineIndex);
            if (machine < 0) machine = 0;
            const auto& rows = app.anim->graph_rows();
            for (size_t i = 0; i < rows.size(); ++i)
                if (rows[i].kind == cm::AnimNodeKind::Machine && rows[i].machine == machine) {
                    log << "  opening \"" << rows[i].text << "\": " << rows[i].detail << "\n";
                    app.anim->toggle_node(static_cast<int>(i));
                    break;
                }
            std::string want = env("CASTLEMIST_SHELL_TOUR_ANIM_STATE");
            if (want.empty()) want = "Ground Idle";
            const auto& open_rows = app.anim->graph_rows();
            int state = -1, first = -1;
            for (size_t i = 0; i < open_rows.size(); ++i) {
                if (open_rows[i].kind != cm::AnimNodeKind::State || open_rows[i].machine != machine || !open_rows[i].playable) continue;
                if (first < 0) first = static_cast<int>(i);
                if (state < 0 && open_rows[i].text == want) state = static_cast<int>(i);
            }
            if (state < 0) state = first;
            if (state < 0) {
                log << "  machine " << machine << " has no state that plays a clip\n";
                return done();
            }
            log << "  rows with the machine open " << open_rows.size() << "; clicking state \"" << open_rows[static_cast<size_t>(state)].text
                << "\": " << open_rows[static_cast<size_t>(state)].detail << "\n";
            // Its actions and transitions on show too.
            app.anim->toggle_node(state);
            const auto asked = Clock::now();
            app.anim->click_node(state);
            app.ui->template global<AnimView>().set_graph_scroll_y(-std::max(0, state - 2) * kRowHeight);
            wait_settled([this, done, asked] {
                log << "  clip on show " << std::chrono::duration_cast<milliseconds>(Clock::now() - asked).count() << " ms after the click\n";
                report();
                app.anim->set_speed(0.25f);
                done();
            });
        });
        steps.push_back([this](auto done) { shot("02-anim-graph.png", done); });

        // ---- 3. the sequence list (optional): a variant with its steps ----
        steps.push_back([this](auto done) {
            const std::string seq = env("CASTLEMIST_SHELL_TOUR_ANIM_SEQ");
            const cm::AnimState* s = app.anim->state();
            if (seq.empty() || !s || !s->graph) return done();
            app.anim->set_graph_mode(1);
            app.anim->set_graph_filter(seq);
            const auto& rows = app.anim->graph_rows();
            log << "sequences matching \"" << seq << "\": " << rows.size() << "\n";
            if (rows.empty()) return done();
            app.anim->toggle_node(0);
            log << "  clicking \"" << rows[0].text << "\": " << rows[0].detail << "\n";
            app.anim->click_node(0);
            wait_settled([this, done] {
                report();
                shot("03-anim-sequence.png", done);
            });
        });
    }
};

} // namespace

std::shared_ptr<void> make_anim_tour(App& app, const std::string& dir) { return std::make_shared<AnimTour>(app, dir); }

} // namespace castlemist::shell
