/// @file
/// @brief The animation document cards' screenshot tour (shell_anim_docs.h,
///        make_anim_docs_tour).
///
/// CASTLEMIST_SHELL_TOUR_ANIMDOCS=<dir>: once the archive and its index are open, opens
/// the anic file on its sequence cards and picks a sequence; plays its first variant in
/// the animation graph's 3D view and turns back to the cards; opens the emote file and
/// picks an emote, plays its first variant on the card and turns to the Hex tab and
/// back (the 3D view has to be gone); opens a bone scale file, then two bone scale files in a row as
/// loose files (File > Open file; written to <dir> and deleted after); opens an
/// animation set (the animation viewer's clip list). Writes a PNG of each view into <dir> with tour.txt (what was
/// opened and what the cards listed), and closes the application. Driven from timers,
/// as the other tours, never by blocking the event loop.
///
/// What to pick, each optional:
///   CASTLEMIST_SHELL_TOUR_ANIMDOCS_SEQUENCE  the sequence filter (default "summon")
///   CASTLEMIST_SHELL_TOUR_ANIMDOCS_EMOTE     the emote filter (default "shake")
///   CASTLEMIST_SHELL_TOUR_ANIMDOCS_SKILL     a sequence: only its cards, then the one with the
///                                            most triggers at Slow, normal
///                                            and Quickness, the same second each time, held and
///                                            as the plain clip, in a wide and the smallest window

#include "shell_anim_docs.h"

#include "shell_anim.h"
#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_catalog.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

class AnimDocsTour {
public:
    AnimDocsTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "tour.txt");
        log << std::unitbuf;
        if (const std::string skill = env("CASTLEMIST_SHELL_TOUR_ANIMDOCS_SKILL", ""); !skill.empty()) {
            resize(1456, 900);
            build_skill(skill, "wide");
            steps.push_back([this](auto done) {
                resize(1000, 560);
                wait_ms(500, done);
            });
            build_skill(skill, "small");
        } else {
            fit_on_screen();
            build();
        }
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

    static std::string env(const char* name, const char* fallback) {
        const char* v = std::getenv(name);
        return v && *v ? v : fallback;
    }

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
    void resize(uint32_t w, uint32_t h) {
        app.ui->window().set_maximized(false);
        app.ui->window().set_size(slint::PhysicalSize({w, h}));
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
    void wait_docs(std::function<void()> then) {
        const auto start = Clock::now();
        wait_until([this] { return app.anim_docs->settled(); }, [this, then, start] {
            wait_ms(150, [this, then, start] {
                log << "  cards settled after " << std::chrono::duration_cast<milliseconds>(Clock::now() - start).count() << " ms\n";
                then();
            });
        }, 120000);
    }
    void wait_anim(std::function<void()> then) {
        const auto start = Clock::now();
        wait_until([this] { return app.anim->settled(); }, [this, then, start] {
            wait_ms(300, [this, then, start] {
                if (!app.anim->settled()) return wait_anim(then);
                log << "  animation viewer settled after "
                    << std::chrono::duration_cast<milliseconds>(Clock::now() - start).count() << " ms\n";
                then();
            });
        }, 240000);
    }
    void shot(std::string name, std::function<void()> then) {
        wait_ms(700, [this, name, then] {
            std::vector<Overlay> overlays;
            Overlay o;
            o.bmp_path = (dir / "view.bmp").string();
            // Only the 3D views have a readback to paste; the cards are Slint.
            if ((app.view_kind == 6 || app.view_kind == 7) && cm::save_model_view(o.bmp_path, o.screen)) overlays.push_back(o);
            // And the emote card's own.
            castlemist::ui::ModelSurface* emote = app.anim_docs->emote_player().surface();
            if (app.view_kind == 51 && emote && emote->save_frame(o.bmp_path, o.screen)) overlays.push_back(o);
            const bool ok = save_window_png(app.top, (dir / name).string(), overlays);
            log << "shot " << name << (ok ? " ok" : " FAILED") << ", viewer " << app.viewer_id << ", view kind "
                << app.view_kind << (overlays.empty() ? "" : ", 3D view pasted") << "\n";
            log.flush();
            std::error_code ec;
            std::filesystem::remove(dir / "view.bmp", ec);
            then();
        });
    }
    void wide_shot(const char* name, std::function<void()> then) {
        const bool was = app.ui->get_inspector_open();
        app.ui->set_inspector_open(false);
        shot(name, [this, was, then] {
            app.ui->set_inspector_open(was);
            then();
        });
    }
    uint32_t pick(cm::Kind kind, uint64_t min_size, uint64_t max_size, bool largest) {
        if (!app.cat) return 0;
        uint32_t base = 0;
        uint64_t best = 0;
        for (uint32_t r = 0; r < app.cat->rows(); ++r) {
            if (app.cat->kind_of_row(r) != kind) continue;
            const uint64_t size = app.cat->size[r];
            if (largest ? size > best : (size >= min_size && size <= max_size)) {
                base = app.cat->base_id[r];
                best = size;
                if (!largest) break;
            }
        }
        return base;
    }
    void open(uint32_t base, std::function<void()> then) {
        if (!base) {
            log << "  no entry to open\n";
            return then();
        }
        const auto asked = Clock::now();
        app.open_base(base);
        wait_until([this, base] { return app.applied_base == base; }, [this, then, asked] {
            log << "  entry applied after " << std::chrono::duration_cast<milliseconds>(Clock::now() - asked).count()
                << " ms, viewer " << app.viewer_id << ", view kind " << app.view_kind << "\n";
            wait_ms(100, then);
        });
    }
    std::filesystem::path loose_a, loose_b;
    /// The bone scale entry on show, written to <dir>/@p name; empty when there is none.
    std::filesystem::path save_loose(const char* name) {
        const cm::AnimDocEntry e = cm::anim_doc_entry();
        if (e.kind != 3 || !e.bytes) return {};
        const std::filesystem::path p = dir / name;
        std::ofstream out(p, std::ios::binary);
        out.write(reinterpret_cast<const char*>(e.bytes->data()), static_cast<std::streamsize>(e.bytes->size()));
        return out ? p : std::filesystem::path();
    }
    void report_state() {
        const cm::AnimDocsState* s = app.anim_docs->state();
        if (!s) return;
        log << "  state: kind " << s->kind << ", base " << s->base << (s->loading ? ", loading" : "")
            << (s->error.empty() ? "" : ", ERROR \"" + s->error + "\"") << "\n";
    }
    void report_cards() {
        for (const cm::SeqCard& c : app.anim_docs->cards()) {
            log << "    card " << c.name << " | " << c.facts << (c.flags.empty() ? "" : " | " + c.flags) << "\n";
            for (const cm::SeqSegment& g : c.segments) log << "      segment " << g.start << " +" << g.span << " " << g.label << "\n";
            for (const cm::SeqStepRow& r : c.steps)
                log << "      step " << r.index << " " << r.step << " type " << r.type << " " << r.duration << " x" << r.speed
                    << (r.velocity.empty() ? "" : " v " + r.velocity) << (r.flags.empty() ? "" : " flags " + r.flags) << "\n";
            for (const cm::SeqChip& k : c.chips) log << "      trigger " << k.text << "\n";
            if (!c.charge.empty()) log << "      " << c.charge << "\n";
        }
    }

    /// The skill row at three speeds. The window stays where it is.
    void build_skill(const std::string& name, const std::string& tag) {
        const auto picture = [tag](const std::string& what) { return "skill-" + tag + "-" + what + ".png"; };
        steps.push_back([this](auto done) {
            app.ui->set_inspector_open(false);
            open(pick(cm::Kind::AnimSequences, 0, 0, true), done);
        });
        steps.push_back([this](auto done) {
            app.run_command("view.anim-sequences");  // the graph may be on show
            wait_ms(1500, [this, done] { wait_docs(done); });
        });
        steps.push_back([this, name, picture](auto done) {
            app.anim_docs->set_filter(name);
            int row = app.anim_docs->seq_rows().empty() ? -1 : 0;
            for (size_t i = 0; i < app.anim_docs->seq_rows().size(); ++i)
                if (app.anim_docs->seq_rows()[i].name == name) row = static_cast<int>(i);
            app.anim_docs->click_item(row);
            report_cards();
            shot(picture("cards"), [this, picture, done] {
                app.ui->global<AnimDocsView>().set_cards_scroll_y(-260);  // to the first card's triggers
                shot(picture("triggers"), done);
            });
        });
        steps.push_back([this](auto done) {
            int best = 0;
            for (size_t i = 0; i < app.anim_docs->cards().size(); ++i)
                if (app.anim_docs->cards()[i].chips.size() > app.anim_docs->cards()[static_cast<size_t>(best)].chips.size())
                    best = static_cast<int>(i);
            app.anim_docs->play_card(best);
            wait_ms(1500, [this, done] { wait_anim([this, done] {
                if (const cm::AnimState* s = app.anim->state())
                    log << "  model " << s->host_file << ", clip \"" << s->clip_name << "\", " << s->duration << " s, skill "
                        << (s->skill ? "yes" : "NO") << ", \"" << s->status << "\" \"" << s->error << "\"\n";
                done();
            }); });
        });
        const auto at_speed = [this, picture](const char* what, double speed) {
            steps.push_back([this, picture, what, speed](auto done) {
                if (app.anim->playing()) app.anim->toggle_play();
                SkillBar& bar = app.anim->skill_bar();
                bar.set_speed(speed);
                app.anim->seek(app.anim->duration() > 0 ? 1.0f / app.anim->duration() : 0.0f, true);  // one second in
                log << "  " << what << ": " << bar.play().facts() << " | " << bar.play().note() << " | at " << app.anim->time()
                    << " s the clip is at " << bar.play().clip_time(app.anim->time()) << " s\n";
                for (const cm::AnimEventRow& r : app.anim->timeline().rows)
                    log << "    " << r.time << " " << r.kind << " " << r.name << " " << r.payload << "\n";
                shot(picture(what), done);
            });
        };
        at_speed("slow", castlemist::extract::kSlowSpeed);
        at_speed("normal", 1.0);
        at_speed("quick", castlemist::extract::kQuicknessSpeed);
        // The real clock: two seconds of playing are two seconds of the skill.
        steps.push_back([this, picture](auto done) {
            SkillBar& bar = app.anim->skill_bar();
            bar.set_speed(1.0);
            bar.set_repeats(0);
            app.anim->seek(0.0f, true);
            const auto start = Clock::now();
            app.anim->toggle_play();
            wait_ms(4000, [this, picture, done, start] {
                const cm::SkillPlay& play = app.anim->skill_bar().play();
                log << "  held for " << std::chrono::duration<double>(Clock::now() - start).count() << " s: " << play.passes_held()
                    << " passes of " << play.plan().onePass << " s, at " << app.anim->time() << " s\n";
                shot(picture("held"), done);
            });
        });
        steps.push_back([this, picture](auto done) {
            app.anim->skill_bar().set_repeats(1);
            app.anim->skill_bar().set_real(false);
            log << "  the plain clip: " << app.anim->duration() << " s\n";
            shot(picture("clip"), [this, done] {
                app.anim->skill_bar().set_real(true);
                done();
            });
        });
    }

    void build() {
        // ---- 1. the anic file's sequence cards ----
        steps.push_back([this](auto done) {
            const uint32_t base = pick(cm::Kind::AnimSequences, 0, 0, true);
            log << "anic " << base << "\n";
            open(base, done);
        });
        steps.push_back([this](auto done) { wait_docs(done); });
        steps.push_back([this](auto done) {
            report_state();
            log << "  sequences listed: " << app.anim_docs->seq_rows().size() << ", summary \""
                << std::string(app.ui->global<AnimDocsView>().get_list_summary()) << "\"\n";
            const std::string f = env("CASTLEMIST_SHELL_TOUR_ANIMDOCS_SEQUENCE", "summon");
            app.anim_docs->set_filter(f);
            log << "  filter \"" << f << "\": " << app.anim_docs->seq_rows().size() << " sequences\n";
            // The sequence named exactly so, else the first the filter keeps.
            int row = app.anim_docs->seq_rows().empty() ? -1 : 0;
            for (size_t i = 0; i < app.anim_docs->seq_rows().size(); ++i)
                if (app.anim_docs->seq_rows()[i].name == f) row = static_cast<int>(i);
            app.anim_docs->click_item(row);
            log << "  sequence row " << row << ": " << app.anim_docs->cards().size() << " cards\n";
            report_cards();
            wide_shot("10-anic-sequences.png", done);
        });
        steps.push_back([this](auto done) { shot("10-anic-sequences-inspector.png", done); });
        // ---- 2. a variant played in the 3D view, and back ----
        steps.push_back([this](auto done) {
            log << "play card 0 in 3D\n";
            app.anim_docs->play_card(0);
            wait_ms(300, [this, done] { wait_anim(done); });
        });
        steps.push_back([this](auto done) {
            log << "  view kind " << app.view_kind << ", viewer " << app.viewer_id << ", host "
                << (app.anim->host_on_show() ? "on show" : "none") << ", clip " << app.anim->duration() << " s\n";
            if (const cm::AnimState* s = app.anim->state())
                log << "  model " << s->host_file << ", clip \"" << s->clip_name << "\""
                    << (s->error.empty() ? "" : ", ERROR \"" + s->error + "\"") << "\n";
            shot("10b-anic-variant-in-3d.png", done);
        });
        steps.push_back([this](auto done) {
            app.run_command("view.anim-sequences");
            wait_ms(200, [this, done] { wait_docs([this, done] {
                log << "back to the cards: view kind " << app.view_kind << ", viewer " << app.viewer_id << "\n";
                done();
            }); });
        });
        // ---- 3. the emote file ----
        steps.push_back([this](auto done) {
            const uint32_t base = pick(cm::Kind::Emotes, 0, 0, true);
            log << "emoc " << base << "\n";
            open(base, done);
        });
        steps.push_back([this](auto done) { wait_docs(done); });
        steps.push_back([this](auto done) {
            report_state();
            log << "  emotes listed: " << app.anim_docs->emote_rows().size() << ", summary \""
                << std::string(app.ui->global<AnimDocsView>().get_list_summary()) << "\"\n";
            const std::string f = env("CASTLEMIST_SHELL_TOUR_ANIMDOCS_EMOTE", "shake");
            app.anim_docs->set_filter(f);
            int row = app.anim_docs->emote_rows().empty() ? -1 : 0;
            for (size_t i = 0; i < app.anim_docs->emote_rows().size(); ++i)
                if (app.anim_docs->emote_rows()[i].name == f) row = static_cast<int>(i);
            app.anim_docs->click_item(row);
            log << "  emote \"" << f << "\" row " << row << ": " << app.anim_docs->emote_variants().size() << " timings, "
                << std::string(app.ui->global<AnimDocsView>().get_clip_line()) << "\n";
            for (const cm::EmoteVariantRow& r : app.anim_docs->emote_variants())
                log << "    model " << r.file_label << " [" << r.kind << "] " << r.parts << " | blend " << r.blend << " | start "
                    << r.start << "\n";
            wide_shot("11-emoc-emotes.png", done);
        });
        // ---- 3b. a variant on its model, on the card; then another tab ----
        steps.push_back([this](auto done) {
            log << "play variant 0 on the card\n";
            app.anim_docs->play_emote_row(0);
            wait_until([this] { return app.anim_docs->emote_player().settled(); }, done, 120000);
        });
        steps.push_back([this](auto done) {
            wait_ms(500, [this, done] {
                EmotePlayer& player = app.anim_docs->emote_player();
                if (const cm::EmotePlay* p = player.state().play.get())
                    log << "  " << (p->message.empty() ? p->label + ", " + p->clip_names : "ERROR \"" + p->message + "\"") << " "
                        << p->note << "\n";
                log << "  " << (player.playing() ? "playing" : "NOT playing") << " at " << player.elapsed() << " s, 3D view "
                    << (player.surface() && IsWindowVisible(player.surface()->window()) ? "on show" : "HIDDEN") << "\n";
                wide_shot("11b-emoc-playing.png", done);
            });
        });
        steps.push_back([this](auto done) {
            app.run_command("view.tab-hex");
            wait_ms(500, [this, done] {
                log << "  on the Hex tab the 3D view is " << (app.anim_docs->emote_player().surface() ? "STILL THERE" : "gone") << "\n";
                app.run_command("view.tab-preview");
                wait_ms(300, done);
            });
        });
        // ---- 4. a bone scale file ----
        steps.push_back([this](auto done) {
            const uint32_t base = pick(cm::Kind::BoneScales, 0, 0, true);
            log << "bone scales " << base << "\n";
            open(base, done);
        });
        steps.push_back([this](auto done) { wait_docs(done); });
        steps.push_back([this](auto done) {
            report_state();
            log << "  " << std::string(app.ui->global<AnimDocsView>().get_summary()) << "\n";
            for (const cm::BoneScaleRow& r : app.anim_docs->bone_rows())
                log << "    " << static_cast<int>(r.kind) << " " << r.name << " | " << r.value << " | " << r.range << " | "
                    << r.rotate << " | " << r.scale << " | " << r.translate << "\n";
            wide_shot("bone-scales.png", done);
        });
        // ---- 4b. two bone scale files in a row, opened from disk: base 0 both ----
        steps.push_back([this](auto done) {
            loose_a = save_loose("loose-a.bone");
            const uint32_t other = pick(cm::Kind::BoneScales, 0, ~uint64_t(0), false);
            log << "loose bone scales: " << app.applied_base << " and " << other << "\n";
            if (!other || other == app.applied_base) return done();
            open(other, [this, done] {
                loose_b = save_loose("loose-b.bone");
                done();
            });
        });
        steps.push_back([this](auto done) {
            if (loose_a.empty() || loose_b.empty()) return done();
            cm::open_loose_file(loose_a.wstring());
            wait_ms(100, [this, done] { wait_docs([this, done] {
                log << "  loose a: applied base " << app.applied_base << ", "
                    << std::string(app.ui->global<AnimDocsView>().get_summary()) << "\n";
                cm::open_loose_file(loose_b.wstring());
                wait_ms(100, [this, done] { wait_docs([this, done] {
                    log << "  loose b: applied base " << app.applied_base << ", "
                        << std::string(app.ui->global<AnimDocsView>().get_summary()) << ", "
                        << app.anim_docs->bone_rows().size() << " rows\n";
                    wide_shot("bone-scales-loose.png", [this, done] {
                        std::error_code ec;
                        std::filesystem::remove(loose_a, ec);
                        std::filesystem::remove(loose_b, ec);
                        done();
                    });
                }); });
            }); });
        });
        // ---- 5. an animation set: the animation viewer's clip list ----
        steps.push_back([this](auto done) {
            const uint32_t base = pick(cm::Kind::AnimSets, 20000, 400000, false);
            log << "animation set " << base << "\n";
            open(base, done);
        });
        steps.push_back([this](auto done) { wait_anim(done); });
        steps.push_back([this](auto done) {
            const cm::AnimState* s = app.anim->state();
            if (s && s->file)
                log << "  " << cm::anim_file_summary(*s->file) << ", own rig " << (s->file->hasSkeleton ? "yes" : "no")
                    << ", rig reference " << s->file->externalSkeleton << ", host " << (app.anim->host_on_show() ? "on show" : "none")
                    << "\n";
            shot("anim-set.png", done);
        });
    }
};

} // namespace

std::shared_ptr<void> make_anim_docs_tour(App& app, const std::string& dir) {
    return std::make_shared<AnimDocsTour>(app, std::filesystem::path(dir));
}

} // namespace castlemist::shell
