/// @file
/// @brief The audio viewers' screenshot tour (shell_audio.h, make_audio_tour).
///
/// CASTLEMIST_SHELL_TOUR_AUDIO=<dir>: once the archive and its index are open, opens a
/// voice bank index, picks a bank and plays one of its voices, sorts a standalone bank by duration, then opens a sound
/// script, opens a sound and plays it, shows its triggers, and picks a value of a handler. Everything plays with
/// the samples silenced (the transport runs, nothing is heard). Writes a PNG of each
/// view into <dir> with tour.txt (what was opened and what the viewer listed), and
/// closes the application. Driven from timers, as the other tours, never by blocking
/// the event loop.
///
/// What to open, each optional:
///   CASTLEMIST_SHELL_TOUR_AUDIO_INDEX   base id of the ABIX entry (default: the largest)
///   CASTLEMIST_SHELL_TOUR_AUDIO_BANK    bank number to pick (default: the list's first)
///   CASTLEMIST_SHELL_TOUR_AUDIO_SCRIPT  base id of the AMSP entry (default: the first
///                                       mid-sized script of the index)

#include "shell_audio.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/theme.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
namespace ex = castlemist::extract;

class AudioTour {
public:
    AudioTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "tour.txt");
        log << std::unitbuf;
        app.audio->set_muted(true);   // nothing is heard: the samples are silence
        log << "playback muted (the samples are zeroed before they reach the device)\n";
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
            app.audio->stop();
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
    void wait_settled(std::function<void()> then, int budget_ms = 180000) {
        const auto start = Clock::now();
        wait_until([this] { return app.audio->settled(); }, [this, then, start] {
            wait_ms(150, [this, then, start] {
                if (!app.audio->settled()) return wait_settled(then);
                log << "  settled after " << std::chrono::duration_cast<milliseconds>(Clock::now() - start).count() << " ms\n";
                then();
            });
        }, budget_ms);
    }
    void shot(const char* name, std::function<void()> then) {
        wait_ms(700, [this, name, then] {
            const bool ok = save_window_png(app.top, (dir / name).string(), {});
            log << "shot " << name << (ok ? " ok" : " FAILED") << "\n";
            log.flush();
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
    /// The same view with the inspector hidden, as wide as the window lets it be.
    void wide_shot(const char* name, std::function<void()> then) {
        const bool was = app.ui->get_inspector_open();
        app.ui->set_inspector_open(false);
        shot(name, [this, was, then] {
            app.ui->set_inspector_open(was);
            then();
        });
    }
    /// The same view with the preview pane at its splitter's minimum, 420 px, and the
    /// inspector hidden: the card at its narrowest (the review's case).
    void narrow_shot(const char* name, std::function<void()> then) {
        const float width = app.ui->get_preview_width();
        const bool was = app.ui->get_inspector_open();
        app.ui->set_inspector_open(false);
        app.ui->set_preview_width(420.0f);
        log << "  narrow: preview pane 420 px (was " << width << ")\n";
        shot(name, [this, width, was, then] {
            app.ui->set_preview_width(width);
            app.ui->set_inspector_open(was);
            wait_ms(300, then);
        });
    }
    void report_playback() {
        const cm::AudioState* s = app.audio->state();
        if (!s) return;
        const cm::AudioPlayback& b = s->playback;
        log << "  playback: " << (b.ready ? "in the player" : b.loading ? "loading" : "none") << ", \"" << b.label << "\"";
        if (b.ready) log << ", " << b.codec << ", " << b.seconds << " s, " << b.channels << " ch, " << b.sampleRate << " Hz, " << b.bytes << " bytes";
        if (b.ready || b.loading) log << ", gain " << b.tuning.volume << ", rate " << b.tuning.pitch;
        if (!b.error.empty()) log << ", ERROR \"" << b.error << "\"";
        log << "\n";
    }
    void report_rows(const char* what) {
        const auto& rows = app.audio->script_rows();
        log << "  " << what << ": " << rows.size() << " rows\n";
        for (const cm::ScriptRow& r : rows)
            log << "    " << std::string(static_cast<size_t>(r.depth) * 2, ' ') << r.name << " | " << r.chip << " | " << r.a << " | " << r.b
                << " | " << r.c << (r.unproven ? "  [UNPROVEN]" : "") << "\n";
    }

    void build() {
        // ---- 1. a voice bank index, a bank, a voice playing ----
        steps.push_back([this](auto done) {
            uint32_t base = env_number("CASTLEMIST_SHELL_TOUR_AUDIO_INDEX");
            if (!base) base = pick(cm::Kind::BankIndexes, 0, 0, true);
            log << "bank index " << base << "\n";
            open(base, done);
        });
        steps.push_back([this](auto done) { wait_settled(done); });
        steps.push_back([this](auto done) {
            const cm::AudioState* s = app.audio->state();
            if (!s || s->kind != 1) {
                log << "  NOT a bank index in the viewer\n";
                return done();
            }
            if (!s->error.empty()) log << "  ERROR \"" << s->error << "\"\n";
            if (s->index) {
                log << "  " << s->index->languages.size() << " language slots, " << s->index->used.size() << " banks used, longest list "
                    << s->index->bankSlots << "\n";
                for (const auto& l : s->index->languages) {
                    uint32_t here = 0, named = 0;
                    if (s->presence && l.slot < s->presence->size())
                        for (size_t b = 0; b < l.banks.size(); ++b)
                            if (l.banks[b]) {
                                ++named;
                                if (b < (*s->presence)[l.slot].size() && (*s->presence)[l.slot][b]) ++here;
                            }
                    log << "    slot " << l.slot << " " << l.name << ": " << l.banks.size() << " bank numbers, " << l.filled << " name a file, "
                        << here << " of " << named << " files in this archive" << (l.error.empty() ? "" : ", error " + l.error) << "\n";
                }
            }
            for (const cm::BankLanguageTab& t : app.audio->language_tabs()) log << "  tab " << t.label << " (" << t.banks << ")\n";
            const uint32_t bank = env_number("CASTLEMIST_SHELL_TOUR_AUDIO_BANK");
            if (bank) {
                app.audio->set_bank_filter("#" + std::to_string(bank));
                app.ui->global<AudioView>().set_bank_filter(slint::SharedString("#" + std::to_string(bank)));
            }
            wait_settled(done);
        });
        steps.push_back([this](auto done) {
            const cm::AudioState* s = app.audio->state();
            if (!s || s->kind != 1) return done();
            log << "  bank " << s->bank << " as slot " << s->language << " names it: file " << s->bank_file
                << (s->bank_error.empty() ? "" : ", \"" + s->bank_error + "\"") << "\n";
            const auto& rows = app.audio->sound_rows();
            if (s->bank_view) log << "  " << rows.size() << " sounds, " << s->bank_view->playable << " playable, " << s->bank_view->encrypted << " likely encrypted\n";
            for (const cm::BankSoundRow& r : rows)
                log << "    " << r.slot << "  voice " << r.voice << "  " << r.format << "  " << r.length << "  " << r.size << "  " << r.note << "\n";
            for (size_t i = 0; i < rows.size(); ++i)
                if (rows[i].playable) {
                    app.audio->play_sound(static_cast<int>(i));
                    break;
                }
            wait_settled([this, done] {
                report_playback();
                wait_ms(600, [this, done] {
                    shot("01-audio-index.png", [this, done] {
                        wide_shot("01b-audio-index-wide.png", [this, done] { narrow_shot("01c-audio-index-narrow.png", done); });
                    });
                });
            });
        });
        // The keys' rest timer against a filter edit (review finding 9): a bank moved to by
        // the keys, then the filter changed before the 70 ms rest; the bank must not turn
        // into whichever bank the new rows put at that position.
        steps.push_back([this](auto done) {
            const cm::AudioState* s = app.audio->state();
            if (!s || s->kind != 1 || !s->index || s->index->used.size() < 4) return done();
            const uint32_t target = s->index->used[3];
            app.audio->set_bank_filter("#" + std::to_string(target));
            wait_settled([this, target, done] {
                app.ui->global<AudioView>().invoke_bank_moved(0);
                app.audio->set_bank_filter("");
                wait_ms(250, [this, target, done] {
                    wait_settled([this, target, done] {
                        const cm::AudioState* s = app.audio->state();
                        const int bank = s ? s->bank : -1;
                        log << "rest timer against a filter edit: bank " << target << " asked, bank " << bank << " on show: "
                            << (bank == static_cast<int>(target) ? "kept" : "MOVED") << "\n";
                        done();
                    });
                });
            });
        });

        // A standalone bank opens directly on the same table, without the index.
        steps.push_back([this](auto done) {
            app.audio->stop();
            const uint32_t base = pick(cm::Kind::Banks, 0, 0, true);
            log << "soundbank " << base << "\n";
            open(base, done);
        });
        steps.push_back([this](auto done) { wait_settled(done); });
        steps.push_back([this](auto done) {
            const auto* s = app.audio->state();
            if (!s || s->kind != 3 || !s->bank_view) {
                log << "  no standalone bank in the viewer\n";
                return done();
            }
            log << "  " << app.audio->sound_rows().size() << " sounds\n";
            app.ui->global<AudioView>().invoke_sort_sounds(static_cast<int>(cm::BankColumn::Length));
            shot("01d-soundbank.png", [this, done] { wide_shot("01e-soundbank-wide.png", done); });
        });

        // ---- 2. a sound script: a sound opened and playing ----
        steps.push_back([this](auto done) {
            app.audio->stop();
            uint32_t base = env_number("CASTLEMIST_SHELL_TOUR_AUDIO_SCRIPT");
            if (!base) base = pick(cm::Kind::AudioScripts, 4000, 40000, false);
            log << "sound script " << base << "\n";
            open(base, done);
        });
        steps.push_back([this](auto done) { wait_settled(done); });
        steps.push_back([this](auto done) {
            const cm::AudioState* s = app.audio->state();
            if (!s || s->kind != 2) {
                log << "  NOT a sound script in the viewer\n";
                return done();
            }
            if (!s->error.empty()) log << "  ERROR \"" << s->error << "\"\n";
            if (s->script) log << "  " << s->script->rootType << ", " << cm::script_summary(*s->script) << "\n";
            for (const cm::ScriptTabInfo& t : app.audio->script_tabs()) log << "  tab " << t.label << " (" << t.count << ")\n";
            report_rows("Sounds");
            if (!app.audio->script_rows().empty()) app.audio->toggle_row(0);
            wait_settled(done);
        });
        steps.push_back([this](auto done) {
            if (app.audio->script_rows().empty()) return done();
            app.audio->play_row(0);
            wait_settled([this, done] {
                report_playback();
                report_rows("Sounds, the first opened");
                wait_ms(600, [this, done] {
                    shot("02-audio-script.png", [this, done] {
                        wide_shot("02b-audio-script-wide.png", [this, done] { narrow_shot("02c-audio-script-narrow.png", done); });
                    });
                });
            });
        });

        // ---- 2b. the sound's volume and pitch moved off the script's, then back ----
        steps.push_back([this](auto done) {
            const cm::AudioState* s = app.audio->state();
            const int sound = app.audio->tune_sound();
            if (!s || !s->script || sound < 0) {
                log << "  no sound for the tune bar\n";
                return done();
            }
            const ex::ScriptSound& snd = s->script->sounds[static_cast<size_t>(sound)];
            const cm::AudioTuning start = app.audio->tuning_of(sound);
            log << "tune bar: sound " << sound << " \"" << snd.label << "\", volume starts at " << start.volume << " ("
                << cm::tune_start(snd.volume, false).note << "), pitch at " << start.pitch << " (" << cm::tune_start(snd.pitch, true).note
                << ")\n";
            if (app.audio->state()->echo) {
                app.audio->toggle_echo();
                for (const cm::EchoChoice& c : cm::echo_choices(*app.audio->state()->echo, *app.audio->state()->script))
                    log << "echo place: " << c.label << (c.name == app.audio->echo_place() ? " (now)" : "") << "\n";
                log << "echo send " << cm::echo_send(*app.audio->state()->echo, snd) << "\n";
            }
            app.audio->tune_volume(50, true);    // 0.50
            app.audio->tune_pitch(233, true);    // x1.26, a third of an octave up
            // A short sound has ended by now (a playing one took the change already):
            // Play on its row plays its next file with the new values.
            if (!app.audio->state()->playback.loading && app.audio->state()->playback.tuning.pitch != app.audio->tuning_of(sound).pitch)
                for (size_t r = 0; r < app.audio->script_rows().size(); ++r)
                    if (app.audio->script_rows()[r].kind == cm::ScriptRowKind::Sound && app.audio->script_rows()[r].sound == sound) {
                        app.audio->play_row(static_cast<int>(r));
                        break;
                    }
            wait_settled([this, done, sound] {
                const cm::AudioTuning t = app.audio->tuning_of(sound);
                log << "  moved to volume " << t.volume << ", pitch " << t.pitch << "\n";
                report_playback();
                shot("02d-audio-script-tuned.png", [this, done, sound] {
                    app.audio->tune_reset(true);
                    app.audio->tune_reset(false);
                    wait_settled([this, done, sound] {
                        const cm::AudioTuning t = app.audio->tuning_of(sound);
                        log << "  reset to volume " << t.volume << ", pitch " << t.pitch << "\n";
                        report_playback();
                        done();
                    });
                });
            });
        });

        // ---- 3. its triggers, the first opened ----
        steps.push_back([this](auto done) {
            const auto& tabs = app.audio->script_tabs();
            if (tabs.size() < 2) return done();
            for (int t = 2; t < static_cast<int>(tabs.size()); ++t) {
                app.audio->select_script_tab(t);
                report_rows(tabs[static_cast<size_t>(t)].label.c_str());
            }
            app.audio->select_script_tab(1);
            if (!app.audio->script_rows().empty()) app.audio->toggle_row(0);
            report_rows("Triggers, the first opened");
            wide_shot("03-audio-triggers-wide.png", done);
        });

        // ---- 3b. who gets quieter, and the mixes with the one for under water opened, dark and light ----
        for (const cm::ScriptTab tab : {cm::ScriptTab::Quieter, cm::ScriptTab::Mixes})
            steps.push_back([this, tab](auto done) {
                const auto& tabs = app.audio->script_tabs();
                const auto it = std::find_if(tabs.begin(), tabs.end(), [&](const cm::ScriptTabInfo& t) { return t.tab == tab; });
                if (it == tabs.end()) return done();
                app.audio->select_script_tab(static_cast<int>(it - tabs.begin()));
                const auto& rows = app.audio->script_rows();
                for (int r = 0; r < static_cast<int>(rows.size()); ++r)
                    if (rows[static_cast<size_t>(r)].chip == "underwtr") {
                        app.audio->toggle_row(r);
                        break;
                    }
                report_rows(it->label.c_str());
                const bool mixes = tab == cm::ScriptTab::Mixes;
                wide_shot(mixes ? "03c-audio-mixes-dark.png" : "03b-audio-quieter-dark.png", [this, mixes, done] {
                    castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);   // of this run only: nothing is saved
                    wide_shot(mixes ? "03c-audio-mixes-light.png" : "03b-audio-quieter-light.png", [done] {
                        castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Dark);
                        done();
                    });
                });
            });

        // ---- 4. a handler with choices, opened; then its next value picked ----
        steps.push_back([this](auto done) {
            const auto& tabs = app.audio->script_tabs();
            const auto it = std::find_if(tabs.begin(), tabs.end(), [](const cm::ScriptTabInfo& t) { return t.tab == cm::ScriptTab::Handlers; });
            if (it == tabs.end()) return done();
            app.audio->select_script_tab(static_cast<int>(it - tabs.begin()));
            // One that picks by ground, else any with a choice.
            int row = -1;
            for (const bool ground : {true, false})
                for (int r = 0; row < 0 && r < static_cast<int>(app.audio->script_rows().size()); ++r) {
                    app.audio->click_row(r);
                    const auto& c = app.audio->choices();
                    if (!c.empty() && (!ground || c.front().name == "terraintype")) row = r;
                }
            if (row < 0) {
                log << "  no handler with a choice\n";
                return done();
            }
            app.audio->toggle_row(row);
            report_handler();
            shot("04-audio-handler.png", [this, done] {
                const ex::SoundChoice& c = app.audio->choices().front();
                app.audio->pick_choice(0, (c.picked + 1) % static_cast<int>(c.values.size()));
                wait_settled([this, done] {
                    report_handler();
                    report_playback();
                    wide_shot("04b-audio-handler-wide.png", [this, done] { narrow_shot("04c-audio-handler-narrow.png", done); });
                });
            });
        });
    }

    void report_handler() {
        const auto& v = app.ui->global<AudioView>();
        log << "handler: " << std::string(std::string_view(v.get_handler_line())) << "\n";
        for (const ex::SoundChoice& c : app.audio->choices()) {
            log << "  " << c.label << ":";
            for (size_t i = 0; i < c.values.size(); ++i) log << (i == static_cast<size_t>(c.picked) ? " [" : " ") << c.values[i].label << (i == static_cast<size_t>(c.picked) ? "]" : "");
            log << "\n";
        }
    }
};

} // namespace

std::shared_ptr<void> make_audio_tour(App& app, const std::string& dir) { return std::make_shared<AudioTour>(app, dir); }

} // namespace castlemist::shell
