/// @file
/// @brief The cinematic viewer's screenshot tour (shell_cinematic.h, make_cinematic_tour).
///
/// CASTLEMIST_SHELL_TOUR_CINE=<dir>: once the archive and its index are open, opens each
/// cinematic in turn and shows its timeline, a group's tracks, the timeline zoomed, its
/// dialogue (playing the first voice with the samples silenced) and its resources. For
/// one with a movie it also switches to the classic movie player and back. First it opens
/// the second scene while the first loads, and the third while the second plays. Writes a PNG
/// of each view into <dir> with tour.txt (what was opened and what the viewer listed),
/// and closes the application. With CASTLEMIST_SHELL_TOUR_SECOND it ends with that archive,
/// opened while the first scene plays, and the first archive again. Driven from timers, as the other tours.
///
/// CASTLEMIST_SHELL_TOUR_CINE_BASES=<baseId,...> names the cinematics; by default the
/// one of gw2rustbrowser's shot 16 (its "ID 45782" is file id 45782, base 64935 here)
/// one with voiced lines (base 60922), one with a movie (base 331637) and the largest
/// cinematic. An entry that does not open as a cinematic is logged and skipped.

#include "shell_cinematic.h"
#include "shell_cinematic_stage.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/theme.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <utility>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
namespace ex = castlemist::extract;

class CineTour {
public:
    CineTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "tour.txt");
        log << std::unitbuf;
        app.cinematic->set_muted(true);
        log << "playback muted (the samples are zeroed before they reach the device)\n";
        // The tour switches to the movie and back: none of that is the user's choice.
        cm::set_cinematic_movie_store({});
        cm::set_cinematic_look_store({});
        log << "the Movie and Look choices are kept in memory only (the saved ones are not read or written)\n";
        fit_on_screen();
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; },
                   [this] {
                       log << "catalogue " << (app.cat ? app.cat->rows() : 0) << " rows\n";
                       build();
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
    bool skip = false;  ///< the entry on show did not open as a cinematic
    slint::Timer timer;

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
            app.cinematic->stop();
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
    void wait_settled(std::function<void()> then, int budget_ms = 240000) {
        const auto start = Clock::now();
        wait_until([this] { return app.cinematic->settled(); }, [this, then, start] {
            wait_ms(150, [this, then, start] {
                if (!app.cinematic->settled()) return wait_settled(then);
                log << "  settled after " << std::chrono::duration_cast<milliseconds>(Clock::now() - start).count() << " ms\n";
                then();
            });
        }, budget_ms);
    }
    void shot(const std::string& name, std::function<void()> then) {
        const bool was = app.ui->get_inspector_open();
        app.ui->set_inspector_open(false);
        wait_ms(700, [this, name, then, was] {
            const bool ok = save_window_png(app.top, (dir / name).string(), {});
            log << "shot " << name << (ok ? " ok" : " FAILED") << "\n";
            app.ui->set_inspector_open(was);
            then();
        });
    }
    void open(uint32_t base, std::function<void()> then) {
        const auto asked = Clock::now();
        app.open_base(base);
        wait_until([this, base] { return app.applied_base == base; }, [this, then, asked] {
            log << "  entry applied after " << std::chrono::duration_cast<milliseconds>(Clock::now() - asked).count()
                << " ms, viewer " << app.viewer_id << ", view kind " << app.view_kind << "\n";
            wait_ms(100, then);
        });
    }
    std::vector<uint32_t> bases() {
        std::vector<uint32_t> out;
        if (const char* v = std::getenv("CASTLEMIST_SHELL_TOUR_CINE_BASES"); v && *v) {
            std::stringstream in(v);
            std::string part;
            while (std::getline(in, part, ','))
                if (const uint32_t b = static_cast<uint32_t>(std::strtoul(part.c_str(), nullptr, 10))) out.push_back(b);
            return out;
        }
        out.push_back(64935);
        out.push_back(60922);
        out.push_back(331637);
        if (app.cat) {
            uint32_t best = 0;
            uint64_t size = 0;
            for (uint32_t r = 0; r < app.cat->rows(); ++r)
                if (app.cat->kind_of_row(r) == cm::Kind::Cinematic && app.cat->size[r] > size) {
                    size = app.cat->size[r];
                    best = app.cat->base_id[r];
                }
            if (best && best != 64935 && best != 60922 && best != 331637) out.push_back(best);
        }
        return out;
    }

    void report(uint32_t base) {
        const cm::CinematicState* s = app.cinematic->state();
        if (!s || !s->view) {
            log << "  NOT open in the cinematic viewer\n";
            return;
        }
        const ex::CinematicView& v = *s->view;
        if (!v.ok) {
            log << "  ERROR \"" << v.error << "\"\n";
            return;
        }
        log << "  base " << base << ": CSCN v" << v.version << ", " << v.pointerSize * 8 << "-bit, " << v.sequence.size() << " sequences (start "
            << v.startIndex << "), " << v.groupCount() << " groups, " << v.trackCount() << " tracks, " << v.curveKeyCount() << " curve keys, "
            << v.flagKeyCount() << " flag keys, " << v.triggerKeyCount() << " triggers, " << v.text.size() << " texts, " << s->lines.size()
            << " lines, " << s->resources.size() << " resources\n";
        for (size_t i = 0; i < v.sequence.size(); ++i) log << "    sequence " << cm::cine_sequence_label(v, static_cast<int>(i)) << "\n";
        log << "  summary: " << cm::cine_sequence_summary(v, app.cinematic->sequence()) << "\n";
        const auto& rows = app.cinematic->group_rows();
        log << "  " << rows.size() << " group rows; the first 12:\n";
        for (size_t i = 0; i < rows.size() && i < 12; ++i)
            log << "    " << rows[i].kind << " | " << rows[i].name << " | " << rows[i].tip << "\n";
        if (!s->lookup_error.empty()) log << "  lookup ERROR \"" << s->lookup_error << "\"\n";
    }

    /// Jumps forth and back while it stands, then while it plays.
    void jumps(std::function<void()> done) {
        CinematicStage& stage = app.cinematic->stage();
        stage.seek(8.0);
        const double forth = stage.time();
        stage.seek(2.0);
        const double back = stage.time();
        stage.toggle_play();
        wait_ms(1500, [this, &stage, forth, back, done] {
            const double on = stage.time();
            stage.seek(5.0);
            wait_ms(1500, [this, &stage, forth, back, on, done] {
                log << "    jumps: to 8 s: " << forth << ", back to 2 s: " << back << ", 1.5 s later: " << on << ", to 5 s while it plays, 1.5 s later: "
                    << stage.time() << "\n";
                stage.pause();
                done();
            });
        });
    }

    /// The next scene while one still loads, and while one plays; then a tab without one.
    void switches(const std::vector<uint32_t>& list) {
        for (size_t i = 0; i + 1 < list.size() && i < 2; ++i) {
            const bool plays = i == 1;
            steps.push_back([this, first = list[i], then = list[i + 1], plays](auto done) {
                open(first, [this, then, plays, done] {
                    app.cinematic->select_tab(3);
                    CinematicStage& stage = app.cinematic->stage();
                    wait_until([&stage, plays] { return stage.state() && (!plays || !stage.state()->loading); }, [this, &stage, then, plays, done] {
                        if (plays) stage.toggle_play();
                        wait_ms(plays ? 1500 : 200, [this, &stage, then, plays, done] {
                            const bool loading = stage.state() && stage.state()->loading;
                            open(then, [this, &stage, then, plays, loading, done] {
                                app.cinematic->select_tab(3);
                                wait_until([&stage] { return stage.state() && !stage.state()->loading; }, [this, &stage, then, plays, loading, done] {
                                    log << "cinematic " << then << " while the one before " << (plays ? "plays" : loading ? "loads" : "had just loaded") << ": \""
                                        << stage.state()->error << "\", at " << stage.time() << " s\n";
                                    app.cinematic->select_tab(0);
                                    done();
                                }, 240000);
                            });
                        });
                    }, 240000);
                });
            });
        }
    }

    /// Another archive while a scene plays, then the first archive and the scene again.
    void other_archive(uint32_t base, const std::filesystem::path& second) {
        steps.push_back([this, base, second](auto done) {
            CinematicStage& stage = app.cinematic->stage();
            const auto played = [this, &stage, base](const char* name, std::function<void()> then) {
                open(base, [this, &stage, base, name, then] {
                    app.cinematic->select_tab(3);
                    wait_until([&stage] { return stage.state() && !stage.state()->loading; }, [this, &stage, base, name, then] {
                        stage.toggle_play();
                        wait_ms(2000, [this, &stage, base, name, then] {
                            log << name << ": cinematic " << base << " at " << stage.time() << " s \"" << (stage.state() ? stage.state()->error : "no scene") << "\"\n";
                            shot(std::string("archive-") + name + ".png", then);
                        });
                    }, 240000);
                });
            };
            played("before", [this, &stage, played, second, done] {
                const std::wstring first = cm::archive_path();
                log << (cm::open_archive(second.wstring()) ? "another archive opened\n" : "another archive NOT opened\n");
                wait_ms(6000, [this, &stage, played, first, done] {
                    log << "  " << (app.cat ? app.cat->rows() : 0) << " rows, scene " << (stage.state() ? "still there" : "gone") << ", at " << stage.time() << " s\n";
                    shot("archive-other.png", [this, played, first, done] {
                        log << (cm::open_archive(first) ? "the first one again\n" : "the first one NOT opened\n");
                        wait_ms(1000, [this, played, done] {
                            wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; }, [played, done] { played("again", done); });
                        });
                    });
                });
            });
        });
    }

    /// The 3D tab in each other look, at the time where it stands.
    void stage_looks(const std::string& tag, size_t i, std::function<void()> done) {
        using Look = castlemist::render::WorldShading;
        static constexpr std::pair<Look, const char*> kLooks[] = {
            {Look::Geometry, "geometry"}, {Look::Shader, "shader"}, {Look::InGame, "ingame"}, {Look::Materials, "materials"}};
        CinematicStage& stage = app.cinematic->stage();
        if (i == std::size(kLooks)) {
            app.cinematic->select_tab(0);
            return done();
        }
        stage.set_look(kLooks[i].first);
        const double at = stage.time();
        wait_until([&stage] { return !stage.state() || !stage.state()->loading; }, [this, &stage, tag, i, done, at] {
            wait_ms(4000, [this, &stage, tag, i, done, at] {
                const auto* s = stage.state();
                log << "    look " << kLooks[i].second << (s && s->look_ready ? ": ready" : ": NOT ready") << ", \"" << (s ? s->look_note : std::string())
                    << "\"" << (stage.time() == at ? "" : ", the time MOVED") << "\n";
                shot(tag + "-cine-3d-" + kLooks[i].second + ".png", [this, tag, i, done] {
                    if (kLooks[i].first != Look::InGame) return stage_looks(tag, i + 1, done);
                    // The same in the light theme, of this run only: nothing is saved.
                    castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);
                    shot(tag + "-cine-3d-ingame-light.png", [this, tag, i, done] {
                        castlemist::ui::load_theme_preference();
                        stage_looks(tag, i + 1, done);
                    });
                });
            });
        }, 240000);
    }

    void build() {
        const std::vector<uint32_t> list = bases();
        switches(list);
        int n = 0;
        for (uint32_t base : list) {
            const std::string tag = (n < 9 ? "0" : "") + std::to_string(n + 1);
            ++n;
            steps.push_back([this, base](auto done) {
                log << "cinematic " << base << "\n";
                open(base, [this, done] {
                    skip = app.viewer_id.rfind("cinematic.timeline", 0) != 0;
                    if (skip) log << "  SKIPPED: not shown by the cinematic timeline\n";
                    wait_settled(done);
                });
            });
            steps.push_back([this, base, tag](auto done) {
                if (skip) return done();
                report(base);
                app.cinematic->select_tab(0);
                shot(tag + "-cine-timeline.png", done);
            });
            // A group with triggers (or the most keys) opened, and the window zoomed in.
            steps.push_back([this, tag](auto done) {
                if (skip) return done();
                const auto& rows = app.cinematic->group_rows();
                int pick = -1;
                size_t best = 0;
                for (size_t i = 0; i < rows.size(); ++i) {
                    const size_t score = rows[i].triggers * 1000 + rows[i].curves + rows[i].flags;
                    if (score > best) best = score, pick = static_cast<int>(i);
                }
                if (pick < 0) return done();
                log << "  open group " << rows[static_cast<size_t>(pick)].name << " (" << rows[static_cast<size_t>(pick)].tip << ")\n";
                app.cinematic->click_group(pick);
                shot(tag + "-cine-tracks.png", [this, tag, done] {
                    app.cinematic->zoom(3.0f, 0.25f);
                    shot(tag + "-cine-zoomed.png", [this, done] {
                        app.cinematic->fit();
                        app.cinematic->close_detail();
                        done();
                    });
                });
            });
            steps.push_back([this, tag](auto done) {
                if (skip) return done();
                app.cinematic->select_tab(1);
                const auto& lines = app.cinematic->line_rows();
                log << "  dialogue: " << lines.size() << " lines\n";
                for (size_t i = 0; i < lines.size() && i < 40; ++i)
                    log << "    " << lines[i].time << " | " << lines[i].style << " | " << lines[i].voice << " | " << (lines[i].speaker.empty() ? "-" : lines[i].speaker)
                        << " | " << lines[i].text << "\n";
                int play = -1;
                for (size_t i = 0; i < lines.size(); ++i)
                    if (lines[i].playable) {
                        play = static_cast<int>(i);
                        break;
                    }
                if (play >= 0) app.cinematic->play_line(play);
                wait_settled([this, tag, done] {
                    if (const cm::CinematicState* s = app.cinematic->state()) {
                        const cm::CinePlayback& b = s->playback;
                        log << "  playback: " << (b.ready ? "in the player" : "none") << ", \"" << b.label << "\", " << b.codec << ", " << b.seconds
                            << " s" << (b.error.empty() ? "" : ", ERROR \"" + b.error + "\"") << "\n";
                    }
                    shot(tag + "-cine-dialogue.png", done);
                });
            });
            steps.push_back([this, tag](auto done) {
                if (skip) return done();
                app.cinematic->stop();
                app.cinematic->select_tab(2);
                const auto& res = app.cinematic->resource_rows();
                log << "  resources: " << res.size() << "\n";
                for (size_t i = 0; i < res.size() && i < 40; ++i)
                    log << "    " << res[i].file << " | " << res[i].kind << " | " << res[i].name << " | " << res[i].via << " | " << res[i].uses << "\n";
                shot(tag + "-cine-resources.png", [this, done] {
                    app.cinematic->select_tab(0);
                    done();
                });
            });
            // The scene in 3D: loaded, played for some seconds (its voices muted), stopped.
            steps.push_back([this, tag](auto done) {
                if (skip) return done();
                app.cinematic->select_tab(3);
                CinematicStage& stage = app.cinematic->stage();
                wait_until([&stage] { return stage.state() && !stage.state()->loading; }, [this, &stage, tag, done] {
                    const auto* s = stage.state();
                    log << "  3D: " << (s && s->error.empty() ? "ready" : "nothing") << (s && s->map ? ", in its map" : ", no map") << ", \""
                        << (s ? s->error + s->missing : std::string()) << "\"\n";
                    if (!s || !s->error.empty()) {
                        app.cinematic->select_tab(0);
                        return done();
                    }
                    stage.toggle_play();
                    wait_ms(6000, [this, &stage, tag, done] {
                        const cm::CinematicState* c = app.cinematic->state();
                        log << "    after 6 s: at " << stage.time() << " s, voice \"" << (c ? c->playback.label + c->playback.error : std::string())
                            << "\"\n";
                        shot(tag + "-cine-3d.png", [this, &stage, tag, done] {
                            stage.pause();
                            jumps([this, tag, done] { stage_looks(tag, 0, done); });
                        });
                    });
                });
            });
            // The classic movie player one action away, and back.
            steps.push_back([this, tag](auto done) {
                if (skip || (!cm::cinematic_has_movie() && !cm::cinematic_movie())) return done();
                app.run_command("view.cinematic-movie");
                wait_ms(400, [this, tag, done] {
                    log << "  Movie: viewer " << app.viewer_id << ", view kind " << app.view_kind << " ("
                        << (app.view_kind == 4 ? "the media bar" : "NO media bar") << ")\n";
                    // The bar drives the movie: Play, then Pause, then a seek to the middle
                    // (muted while the tour runs, as it was found after).
                    auto bar = [this](const char* what) {
                        const cm::ControlState p = cm::control_state(cm::Control::VideoPlay);
                        const cm::ControlState k = cm::control_state(cm::Control::VideoSeek);
                        const cm::ControlState t = cm::control_state(cm::Control::VideoTime);
                        log << "    " << what << ": Play " << (p.applies ? "shown" : "hidden") << " \"" << to_utf8(p.text)
                            << "\", seek " << k.value << "/" << k.max << ", time \"" << to_utf8(t.text) << "\"\n";
                    };
                    bar("paused");
                    const bool was_muted = cm::control_state(cm::Control::VideoMute).checked;
                    if (!was_muted) cm::control_click(cm::Control::VideoMute);
                    cm::control_click(cm::Control::VideoPlay);
                    app.refresh_controls();
                    wait_ms(1500, [this, tag, done, bar, was_muted] {
                        bar("after Play");
                        log << "    its music: " << cm::film_music_text() << "\n";
                        shot(tag + "-cine-movie.png", [this, done, bar, was_muted] {
                            cm::control_click(cm::Control::VideoPlay);
                            app.refresh_controls();
                            bar("after Pause");
                            const cm::ControlState k = cm::control_state(cm::Control::VideoSeek);
                            cm::control_set(cm::Control::VideoSeek, k.max / 2, true);
                            wait_ms(400, [this, done, bar, was_muted] {
                                bar("after a seek to the middle");
                                log << "    its music: " << cm::film_music_text() << "\n";
                                if (!was_muted) cm::control_click(cm::Control::VideoMute);
                                app.run_command("view.cinematic-timeline");
                                wait_settled([this, done] {
                                    log << "  Timeline: viewer " << app.viewer_id << ", view kind " << app.view_kind << "\n";
                                    done();
                                });
                            });
                        });
                    });
                });
            });
        }
        if (const char* second = std::getenv("CASTLEMIST_SHELL_TOUR_SECOND"); second && !list.empty()) other_archive(list.front(), second);
    }
};

} // namespace

std::shared_ptr<void> make_cinematic_tour(App& app, const std::string& dir) { return std::make_shared<CineTour>(app, dir); }

} // namespace castlemist::shell
