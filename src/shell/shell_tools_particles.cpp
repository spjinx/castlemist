/// @file
/// @brief The shell's Particle viewer (shell_tools.h): a Slint window over the
///        particle session of castlemist/ui/shell_particles.h.
///
/// Everything the window shows is read from the session: the rows (a model that
/// asks for each row's cells as it scrolls into view), the picked model's
/// emitters, notes and statistics, the transport, and the preview's newest frame.
/// Ten times a second this file takes what the session's workers finished; the
/// frames are taken at the screen's pace. Nothing here is a native child window:
/// the preview is an image.
///
/// The session lives while the window is open: closing it stops the scan (saving
/// how far it got), the loader and the preview.

#include "shell_tools.h"

#include "drawn_side.h"
#include "shell_app.h"
#include "shell_ticker.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "particle_viewer_ui.h"  // generated from ui/particle_viewer_ui.slint

#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/frame_meter.h"
#include "castlemist/ui/shell_particles.h"
#include "castlemist/ui/shell_windows.h"
#include "castlemist/ui/theme.h"
#include "shell_swap.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <utility>
#include <vector>

namespace castlemist::shell {
namespace {

namespace fui = castlemist_fx_ui;
using std::chrono::milliseconds;
using PC = cm::ParticleControl;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

slint::Image to_image(const cm::ParticleImage& p) {
    if (p.w <= 0 || p.h <= 0 || p.rgba.size() < static_cast<size_t>(p.w) * p.h * 4) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(p.w), static_cast<uint32_t>(p.h));
    std::memcpy(buf.begin(), p.rgba.data(), static_cast<size_t>(p.w) * p.h * 4);
    return slint::Image(buf);
}

/// The list's rows, read from the session as Slint asks for them.
class RowModel : public slint::Model<fui::FxRow> {
public:
    size_t row_count() const override { return count; }
    std::optional<fui::FxRow> row_data(size_t i) const override {
        if (i >= count) return {};
        std::vector<slint::SharedString> cells;
        cells.reserve(static_cast<size_t>(columns));
        for (int c = 0; c < columns; ++c) cells.push_back(ss(cm::particles_cell(i, c)));
        fui::FxRow r{};
        r.cells = std::make_shared<slint::VectorModel<slint::SharedString>>(std::move(cells));
        return r;
    }
    void reset(size_t n, int cols) {
        count = n;
        columns = cols;
        notify_reset();
    }

private:
    size_t count = 0;
    int columns = 0;
};

struct FxTool {
    App& app;
    slint::ComponentHandle<fui::ParticleViewer> win = fui::ParticleViewer::create();
    std::shared_ptr<RowModel> rows = std::make_shared<RowModel>();
    std::shared_ptr<slint::VectorModel<fui::FxColumn>> columns = std::make_shared<slint::VectorModel<fui::FxColumn>>();
    std::shared_ptr<slint::VectorModel<fui::FxEmitter>> emitters = std::make_shared<slint::VectorModel<fui::FxEmitter>>();
    std::shared_ptr<slint::VectorModel<fui::FxNote>> notes = std::make_shared<slint::VectorModel<fui::FxNote>>();
    bool ids_ok = false;
    bool open_now = false;       ///< the window is shown
    bool waiting = false;        ///< the open archive has no index to read
    cm::ParticleQuery kept_query;
    uint32_t kept_model = 0;     ///< the model that played, for the next session
    HWND hwnd = nullptr;         ///< the Slint window's, while it is shown
    HWND placed = nullptr;       ///< the native window already put in its place once
    cm::Palette palette{};
    bool palette_set = false;
    uint64_t scene_serial = ~0ull;
    uint32_t scene_file = 0;     ///< the model the cards' unfolded field lists belong to
    std::vector<bool> unfolded;
    uint32_t seed_shown = 0;
    int view_w = 0, view_h = 0;
    cm::ParticleImage frame;
    uint64_t frames_shown = 0;
    slint::Timer open_timer, poll_timer, search_timer;
    ShellTicker frame_ticker{[this] { take_frame(); }};

    explicit FxTool(App& a) : app(a) {}

    void wire() {
        // The Slint side must number the controls as the ui layer does.
        const auto& ids = win->global<fui::FxCtl>();
        ids_ok = ids.get_count() == cm::kParticleControlCount && ids.get_tabs() == static_cast<int>(PC::Tabs) &&
                 ids.get_search() == static_cast<int>(PC::Search) && ids.get_list() == static_cast<int>(PC::List) &&
                 ids.get_filter_streaks() == static_cast<int>(PC::FilterStreaks) &&
                 ids.get_filter_lightning() == static_cast<int>(PC::FilterLightning) &&
                 ids.get_filter_mesh() == static_cast<int>(PC::FilterMesh) &&
                 ids.get_filter_bursts() == static_cast<int>(PC::FilterBursts) &&
                 ids.get_filter_tracks() == static_cast<int>(PC::FilterTracks) &&
                 ids.get_alignment() == static_cast<int>(PC::Alignment) &&
                 ids.get_effect_class() == static_cast<int>(PC::EffectClass) &&
                 ids.get_emitters() == static_cast<int>(PC::Emitters) && ids.get_notes() == static_cast<int>(PC::Notes) &&
                 ids.get_play() == static_cast<int>(PC::Play) && ids.get_restart() == static_cast<int>(PC::Restart) &&
                 ids.get_time() == static_cast<int>(PC::Time) && ids.get_seed() == static_cast<int>(PC::Seed) &&
                 ids.get_speed() == static_cast<int>(PC::Speed) && ids.get_export() == static_cast<int>(PC::Export) &&
                 ids.get_copy_id() == static_cast<int>(PC::CopyId) && ids.get_save_stats() == static_cast<int>(PC::SaveStats) &&
                 ids.get_status() == static_cast<int>(PC::Status) && ids.get_preview() == static_cast<int>(PC::Preview) &&
                 ids.get_loop() == static_cast<int>(PC::Loop) && ids.get_grid() == static_cast<int>(PC::Grid) &&
                 ids.get_markers() == static_cast<int>(PC::Markers) && ids.get_reset_view() == static_cast<int>(PC::ResetView) &&
                 ids.get_show_in_browser() == static_cast<int>(PC::ShowInBrowser) && ids.get_shake() == static_cast<int>(PC::Shake);

        win->set_columns(columns);
        win->set_rows(rows);
        win->set_emitters(emitters);
        win->set_notes(notes);
        win->set_search_hint(cm::particle_search_hint());
        win->set_time_max(cm::kParticleTimeSteps);

        win->global<fui::Theme>().on_rescaled([this] { slint::invoke_from_event_loop([this] { rescaled(); }); });
        win->on_tab_selected([this](int tab) {
            if (!open_now) return;
            cm::ParticleQuery q = cm::particles_query();
            q.tab = tab == 1 ? cm::ParticleTab::Effects : cm::ParticleTab::Models;
            apply_query(q);
        });
        win->on_search_edited([this](slint::SharedString) {
            // Not on every key: the filter runs over every scanned model.
            search_timer.start(slint::TimerMode::SingleShot, milliseconds(250), [this] {
                if (!open_now) return;
                cm::ParticleQuery q = cm::particles_query();
                q.search = std::string(std::string_view(win->get_search_text()));
                apply_query(q);
            });
        });
        win->on_row_activated([this](int row) {
            if (!open_now || row < 0 || static_cast<size_t>(row) >= cm::particles_row_count()) return;
            cm::particles_select(static_cast<size_t>(row));
            show_scene();
        });
        win->on_orbit([this](float dx, float dy) {
            if (open_now) cm::particles_orbit(dx * 0.01f, dy * 0.01f);
        });
        win->on_zoom([this](float delta) {
            // A wheel notch (about 120 logical pixels) is a fifth nearer or farther.
            if (open_now) cm::particles_zoom(std::exp(-std::clamp(delta, -600.0f, 600.0f) * 0.0015f));
        });
        win->on_seek([this](int step, bool) {
            if (!open_now) return;
            cm::particles_seek(step);
            show_transport();
        });
        win->on_seed_accepted([this](slint::SharedString text) { take_seed(std::string(std::string_view(text))); });
        win->on_emitter_shown([this](int i) {
            if (!open_now || i < 0 || static_cast<size_t>(i) >= cm::particles_scene().emitters.size()) return;
            cm::particles_show_emitter(static_cast<size_t>(i), !cm::particles_scene().emitters[static_cast<size_t>(i)].shown);
            show_scene();
        });
        win->on_emitter_open([this](int i) {
            if (i < 0 || static_cast<size_t>(i) >= emitters->row_count()) return;
            fui::FxEmitter e = *emitters->row_data(static_cast<size_t>(i));
            e.open = !e.open;
            if (static_cast<size_t>(i) < unfolded.size()) unfolded[static_cast<size_t>(i)] = e.open;
            emitters->set_row_data(static_cast<size_t>(i), e);
        });
        win->on_click([this](int id) { click(id); });
        win->on_choice_open([this](int id, float x, float y) { choose(id, x, y); });
        win->window().on_close_requested([this] {
            end();
            return slint::CloseRequestResponse::HideWindow;
        });
    }

    void theme() {
        const cm::Palette p = cm::palette();
        if (palette_set && same_palette(p, palette)) return;
        palette = p;
        palette_set = true;
        apply_theme(win->global<fui::Theme>(), p, icon_font_family());
        if (hwnd) cm::apply_titlebar(hwnd);
    }

    // ---- the window and its session ----

    /// View > Particle Browser...: the classic code has checked the archive, its index
    /// and the struct template.
    void open() {
        if (app.quitting) return;
        if (open_now) {
            raise_tool_window(hwnd);
            return;
        }
        if (!cm::particles_begin()) return;
        open_now = true;
        waiting = false;
        kept_model = 0;
        theme();
        scene_serial = ~0ull;
        seed_shown = 0;
        view_w = view_h = 0;
        frames_shown = 0;
        win->set_frame({});
        win->set_search_text(ss(cm::particles_query().search));
        show_query();
        show_rows();
        show_scene();
        show_transport();
        (void)win->window().set_rendering_notifier([](slint::RenderingState state, slint::GraphicsAPI) { swap_without_waiting(state); });
        win->show();
        // The native window exists once the event loop has made it.
        open_timer.start(slint::TimerMode::Repeated, milliseconds(10), [this] {
            const HWND h = reinterpret_cast<HWND>(win->window().win32_hwnd());
            if (!h) return;
            open_timer.stop();
            hwnd = h;
            castlemist::ui::pace_paints(h);
            dress_tool_window(hwnd, app.top, hwnd != placed);
            placed = hwnd;
            raise_tool_window(hwnd);
            frame_ticker.run(hwnd);
        });
        poll_timer.start(slint::TimerMode::Repeated, milliseconds(100), [this] { poll(); });
    }

    /// Ends the session; the window is hidden by whoever asked.
    void end() {
        open_timer.stop();
        poll_timer.stop();
        frame_ticker.stop();
        search_timer.stop();
        if (open_now) cm::particles_end();
        open_now = false;
        hwnd = nullptr;   // asked for again at the next show
    }

    void hide() {
        end();
        win->hide();
    }

    // ---- what the session says ----

    /// The session reads the archive and the index it began with. For others it ends, and begins again
    /// as soon as it can: with the same search and filters, and the model that played.
    bool follow() {
        if (cm::particles_running()) {
            if (!cm::particles_outdated()) return true;
            kept_query = cm::particles_query();
            if (cm::particles_scene().file_id) kept_model = cm::particles_scene().file_id;
            cm::particles_end();
        }
        const bool begun = cm::particles_begin();
        if (begun) {
            cm::particles_set_query(kept_query);
            if (kept_model) cm::particles_select_model(std::exchange(kept_model, 0));
            view_w = view_h = 0;
        } else if (waiting) {
            return false;
        }
        waiting = !begun;
        show_query();
        show_rows();
        show_scene();
        show_transport();
        if (waiting) {
            win->set_empty_text(ss(cm::archive_loaded() ? cm::needs_index() : cm::needs_dat()));
            win->set_status("");
        }
        return begun;
    }

    void poll() {
        if (!open_now || app.quitting) return;
        theme();
        if (!follow()) return;
        const cm::ParticlePulse pulse = cm::particles_pulse();
        if (pulse.rows) show_rows();
        if (pulse.scene || cm::particles_scene().serial != scene_serial) show_scene();
        show_transport();
        const slint::SharedString status = ss(cm::particles_status());
        if (win->get_status() != status) win->set_status(status);
        // The preview is drawn at the size it is shown at (the player caps it).
        const float s = win->window().scale_factor();
        const int w = static_cast<int>(std::lround(win->get_view_w() * s));
        const int h = static_cast<int>(std::lround(win->get_view_h() * s));
        if (w > 0 && h > 0 && (w != view_w || h != view_h)) {
            view_w = w;
            view_h = h;
            cm::particles_set_view_size(w, h);
        }
    }

    void take_frame() {
        if (!open_now) return;
        if (!cm::particles_take_frame(frame)) return;
        castlemist::ui::FrameMeter meter(castlemist::ui::MeteredView::Particles);
        win->set_frame(to_image(frame));
        ++frames_shown;
    }

    void apply_query(const cm::ParticleQuery& q) {
        cm::particles_set_query(q);
        show_query();
        show_rows();
    }

    /// The filter bar and the column heads, from the session's query.
    void show_query() {
        const cm::ParticleQuery& q = cm::particles_query();
        win->set_tab(q.tab == cm::ParticleTab::Effects ? 1 : 0);
        win->set_f_streaks(q.streaks);
        win->set_f_lightning(q.lightning);
        win->set_f_mesh(q.mesh);
        win->set_f_bursts(q.bursts);
        win->set_f_tracks(q.tracks);
        const auto& align = cm::particle_alignment_items();
        const auto& classes = cm::particle_class_items();
        const size_t a = static_cast<size_t>(std::clamp(q.alignment, 0, static_cast<int>(align.size()) - 1));
        const size_t c = static_cast<size_t>(std::clamp(q.effect_class, 0, static_cast<int>(classes.size()) - 1));
        win->set_alignment_text(align.empty() ? "" : align[a]);
        win->set_alignment_active(q.alignment > 0);
        win->set_class_text(classes.empty() ? "" : classes[c]);
        win->set_class_active(q.effect_class > 0);
        std::vector<fui::FxColumn> cols;
        float x = 0;
        for (const cm::ParticleColumn& col : cm::particle_columns(q.tab)) {
            fui::FxColumn fc{};
            fc.title = col.title;
            fc.x = x;
            fc.width = static_cast<float>(col.width);
            x += fc.width;
            cols.push_back(fc);
        }
        columns->set_vector(std::move(cols));
    }

    void show_rows() {
        const cm::ParticleQuery& q = cm::particles_query();
        const size_t n = cm::particles_row_count();
        rows->reset(n, static_cast<int>(cm::particle_columns(q.tab).size()));
        const int picked = cm::particles_selected_row();
        if (win->get_current_row() != picked) win->set_current_row(picked);
        const char* empty = "";
        if (!n) {
            const bool filtered = !q.search.empty() || q.streaks || q.lightning || q.mesh || q.bursts || q.tracks ||
                                  q.alignment > 0 || q.effect_class > 0;
            if (filtered) empty = "Nothing matches the search and the filters.";
            else if (q.tab == cm::ParticleTab::Effects) empty = "Reading the effects…";
            else empty = "Looking for models with effects…";
        }
        win->set_empty_text(empty);
    }

    slint::Image card_picture(const cm::ParticleImage& p) const {
        const float side = win->global<fui::Drawn>().get_emitter();
        return fitted_image(win, side, side, p.w, p.h, p.rgba);
    }

    /// The window went to a screen of another scale.
    void rescaled() {
        const auto& sc = cm::particles_scene();
        if (!open_now || sc.emitters.size() != emitters->row_count()) return;
        for (size_t i = 0; i < sc.emitters.size(); ++i) {
            fui::FxEmitter e = *emitters->row_data(i);
            e.thumb = card_picture(sc.emitters[i].thumb);
            emitters->set_row_data(i, e);
        }
    }

    /// The picked model: its heading, cards, notes and statistics.
    void show_scene() {
        const cm::ParticleScene& sc = cm::particles_scene();
        scene_serial = sc.serial;
        const bool playing_model = sc.file_id != 0 && !sc.loading && sc.error.empty();
        win->set_has_model(playing_model);
        win->set_model_loading(sc.loading);
        win->set_model_title(sc.file_id ? ss("Model " + std::to_string(sc.file_id)) : slint::SharedString());
        win->set_model_summary(ss(sc.summary));
        std::string message;
        if (!sc.file_id) message = sc.error.empty() ? "Pick a row to play its effects here." : sc.error;
        else if (sc.loading) message = "Loading model " + std::to_string(sc.file_id) + "…";
        else if (!sc.error.empty()) message = sc.error;
        else if (sc.emitters.empty() && !sc.notes.empty()) message = sc.notes.front();
        win->set_model_message(ss(message));
        if (!playing_model) win->set_frame({});

        if (sc.file_id != scene_file) {
            scene_file = sc.file_id;
            unfolded.assign(sc.emitters.size(), false);
        }
        unfolded.resize(sc.emitters.size(), false);
        std::vector<fui::FxEmitter> cards;
        cards.reserve(sc.emitters.size());
        for (size_t i = 0; i < sc.emitters.size(); ++i) {
            const cm::ParticleEmitter& e = sc.emitters[i];
            fui::FxEmitter c{};
            c.title = ss(e.title);
            c.kind = ss(e.kind);
            c.texture = ss(e.texture);
            c.blend = ss(e.blend);
            c.spawn = ss(e.spawn);
            c.lifetime = ss(e.lifetime);
            c.looping = ss(e.looping);
            c.colour = ss(e.colour);
            c.size = ss(e.size);
            c.note = ss(e.note);
            c.thumb = card_picture(e.thumb);
            c.colour_strip = to_image(e.colour_strip);
            c.size_plot = to_image(e.size_plot);
            c.drawable = e.drawable;
            c.shown = e.shown;
            c.open = unfolded[i];
            std::vector<fui::FxField> fields;
            fields.reserve(e.fields.size());
            for (const cm::ParticleField& f : e.fields) {
                fui::FxField ff{};
                ff.group = ss(f.group);
                ff.label = ss(f.label);
                ff.value = ss(f.value);
                ff.meaning = ss(f.meaning);
                fields.push_back(ff);
            }
            c.fields = std::make_shared<slint::VectorModel<fui::FxField>>(std::move(fields));
            cards.push_back(c);
        }
        emitters->set_vector(std::move(cards));

        // Each note says what it is by how it starts (particle_preview.h).
        std::vector<fui::FxNote> ns;
        bool close = false;
        for (const std::string& n : sc.notes) {
            fui::FxNote note{};
            static constexpr std::string_view kUnproven = "UNPROVEN: ", kWarning = "Warning: ";
            if (n.rfind(kUnproven, 0) == 0) {   // for our own notes: one plain line stands for all of them
                if (std::exchange(close, true)) continue;
                note.text = "This is close to the game, but not the same in every detail.";
            } else if (n.rfind(kWarning, 0) == 0) {
                note.tag = "WARNING";
                note.text = ss(n.substr(kWarning.size()));
            } else {
                note.text = ss(n);
            }
            ns.push_back(note);
        }
        notes->set_vector(std::move(ns));
        win->set_stats(ss(sc.stats));
        win->set_stats_ready(sc.stats_ready);
    }

    void show_transport() {
        const cm::ParticleTransport t = cm::particles_transport();
        if (win->get_playing() != t.playing) win->set_playing(t.playing);
        if (win->get_time_step() != t.time_step) win->set_time_step(t.time_step);
        const slint::SharedString time = ss(t.time_text);
        if (win->get_time_text() != time) win->set_time_text(time);
        const auto& speeds = cm::particle_speed_items();
        if (!speeds.empty()) {
            const slint::SharedString speed = speeds[static_cast<size_t>(std::clamp(t.speed_item, 0, static_cast<int>(speeds.size()) - 1))];
            if (win->get_speed_text() != speed) win->set_speed_text(speed);
        }
        // The seed box is the user's while they type in it: only a new seed is written.
        if (t.seed != seed_shown) {
            seed_shown = t.seed;
            win->set_seed_text(ss(std::to_string(t.seed)));
        }
        if (win->get_loop() != t.loop) win->set_loop(t.loop);
        if (win->get_replays() != t.replays) win->set_replays(t.replays);
        if (win->get_grid() != t.grid) win->set_grid(t.grid);
        if (win->get_markers() != t.markers) win->set_markers(t.markers);
        if (win->get_has_shake() != t.shakes) win->set_has_shake(t.shakes);
        if (win->get_shaking() != t.shaking) win->set_shaking(t.shaking);
        const slint::SharedString cost = ss(t.cost);
        if (win->get_cost() != cost) win->set_cost(cost);
    }

    // ---- what the user does ----

    /// The seed box: a whole number from 1 to 4294967295 restarts the effect with it;
    /// anything else puts the current seed back.
    void take_seed(const std::string& text) {
        if (!open_now) return;
        const cm::ParticleTransport t = cm::particles_transport();
        char* end_at = nullptr;
        const unsigned long long v = std::strtoull(text.c_str(), &end_at, 10);
        const bool ok = end_at && end_at != text.c_str() && *end_at == '\0' && v >= 1 && v <= 0xFFFFFFFFull;
        if (ok && static_cast<uint32_t>(v) != t.seed) {
            cm::particles_set_seed(static_cast<uint32_t>(v));
            show_scene();
        }
        seed_shown = 0;   // written again, as the session has it
        show_transport();
    }

    void click(int id) {
        if (!open_now || id < 0 || id >= cm::kParticleControlCount) return;
        const cm::ParticleTransport t = cm::particles_transport();
        cm::ParticleQuery q = cm::particles_query();
        switch (static_cast<PC>(id)) {
        case PC::FilterStreaks: q.streaks = !q.streaks; apply_query(q); break;
        case PC::FilterLightning: q.lightning = !q.lightning; apply_query(q); break;
        case PC::FilterMesh: q.mesh = !q.mesh; apply_query(q); break;
        case PC::FilterBursts: q.bursts = !q.bursts; apply_query(q); break;
        case PC::FilterTracks: q.tracks = !q.tracks; apply_query(q); break;
        case PC::Play: cm::particles_set_playing(!t.playing); break;
        case PC::Restart:
            // With the seed as typed, as the classic Restart reads its seed box.
            take_seed(std::string(std::string_view(win->get_seed_text())));
            cm::particles_restart();
            break;
        case PC::Loop: cm::particles_set_loop(!t.loop); break;
        case PC::Grid: cm::particles_set_view_options(!t.grid, t.markers); break;
        case PC::Markers: cm::particles_set_view_options(t.grid, !t.markers); break;
        case PC::ResetView: cm::particles_reset_view(); break;
        case PC::Shake: cm::particles_set_shaking(!t.shaking); break;
        case PC::CopyId: cm::particles_copy_id(hwnd); break;
        case PC::SaveStats:
            // On the next turn: the file dialog runs its own message loop.
            slint::invoke_from_event_loop([this] {
                if (open_now && hwnd) cm::particles_save_stats(hwnd);
            });
            break;
        case PC::ShowInBrowser: cm::particles_show_in_browser(); break;
        case PC::Export: cm::particles_export(); break;
        default: break;
        }
        show_transport();
        const slint::SharedString status = ss(cm::particles_status());
        if (win->get_status() != status) win->set_status(status);
    }

    /// A choice's items as a native menu under its button.
    void choose(int id, float x, float y) {
        if (!open_now || !hwnd) return;
        const POINT at = tool_to_screen(hwnd, win->window().scale_factor(), x, y);
        cm::ParticleQuery q = cm::particles_query();
        if (id == static_cast<int>(PC::Alignment)) {
            const int pick = pick_from_menu(hwnd, cm::particle_alignment_items(), q.alignment, at);
            if (pick < 0 || !open_now) return;
            q.alignment = pick;
            apply_query(q);
        } else if (id == static_cast<int>(PC::EffectClass)) {
            const int pick = pick_from_menu(hwnd, cm::particle_class_items(), q.effect_class, at);
            if (pick < 0 || !open_now) return;
            q.effect_class = pick;
            apply_query(q);
        } else if (id == static_cast<int>(PC::Speed)) {
            const int pick = pick_from_menu(hwnd, cm::particle_speed_items(), cm::particles_transport().speed_item, at);
            if (pick < 0 || !open_now) return;
            cm::particles_set_speed_item(pick);
            show_transport();
        }
    }
};

std::unique_ptr<FxTool> g_fx;

} // namespace

void install_particle_tool(App& app) {
    if (g_fx) return;
    g_fx = std::make_unique<FxTool>(app);
    g_fx->wire();
    if (!g_fx->ids_ok) return;   // the classic Particle Browser stays
    cm::ParticleHost host;
    host.open = [] {
        if (g_fx) g_fx->open();
    };
    host.close = [] {
        if (g_fx) g_fx->hide();
    };
    cm::set_particle_host(std::move(host));
}

void close_particle_tool() {
    if (!g_fx) return;
    cm::set_particle_host({});
    g_fx->hide();
    g_fx.reset();
}

// ------------------------------------------------------------------- tour --

namespace {

/// The tour's step for the viewer: waits on a timer, never blocks the loop.
struct FxTour : std::enable_shared_from_this<FxTour> {
    App& app;
    std::filesystem::path dir;
    std::ostream& log;
    std::function<void()> done;
    slint::Timer timer;
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    uint32_t model = 0;
    std::vector<uint32_t> more;   // shown after it, two pictures of each
    static constexpr uint32_t kTourModel = 81603;
    bool reopened = false;

    FxTour(App& a, std::filesystem::path d, std::ostream& l, std::function<void()> f)
        : app(a), dir(std::move(d)), log(l), done(std::move(f)) {}

    double waited_s() const { return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(); }
    void after(int ms, std::function<void()> then) { timer.start(slint::TimerMode::SingleShot, milliseconds(ms), std::move(then)); }
    void until(std::function<bool()> cond, int budget_ms, std::function<void(bool)> then) {
        auto self = shared_from_this();
        const auto t0 = std::chrono::steady_clock::now();
        auto poll = std::make_shared<std::function<void()>>();
        *poll = [self, cond, budget_ms, then, t0, poll] {
            const bool late = std::chrono::steady_clock::now() - t0 > milliseconds(budget_ms);
            if (cond() || late) then(!late);
            else self->timer.start(slint::TimerMode::SingleShot, milliseconds(50), *poll);
        };
        (*poll)();
    }
    void shot(const char* name) {
        const HWND w = g_fx ? g_fx->hwnd : nullptr;
        const bool ok = w && save_window_png(w, (dir / name).string());
        RECT wr{};
        if (w) GetWindowRect(w, &wr);
        const cm::ParticleTransport t = cm::particles_transport();
        log << "shot " << name << (ok ? " ok" : " FAILED") << " (" << (wr.right - wr.left) << " x " << (wr.bottom - wr.top)
            << "): t " << t.time_text << ", " << (t.playing ? "playing" : "paused") << ", " << t.live << " live, " << t.drawn
            << " drawn, frames shown " << (g_fx ? g_fx->frames_shown : 0) << "\n";
        log << "  cost: " << t.cost << "\n";
        log.flush();
    }
    /// A row worth showing: several emitters, sprites rather than streaks or bolts, and
    /// emitters that keep spawning (not bursts alone), among the first rows found.
    int pick_row() const {
        const size_t n = std::min<size_t>(cm::particles_row_count(), 600);
        int best = -1, best_score = -1;
        for (size_t i = 0; i < n; ++i) {
            const int emitters = std::atoi(cm::particles_cell(i, 2).c_str());
            const int streaks = std::atoi(cm::particles_cell(i, 3).c_str());
            const int bolts = std::atoi(cm::particles_cell(i, 4).c_str());
            const int bursts = std::atoi(cm::particles_cell(i, 7).c_str());
            if (emitters < 2 || emitters > 8) continue;
            const int score = emitters * 4 - streaks * 3 - bolts * 3 - bursts * 2;
            if (score > best_score) {
                best_score = score;
                best = static_cast<int>(i);
            }
        }
        if (best < 0 && n) best = 0;
        return best;
    }
    void next_model() {
        if (more.empty()) return finish();
        model = more.front();
        more.erase(more.begin());
        if (more.empty()) castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light, 0);   // not saved
        start = std::chrono::steady_clock::now();
        cm::particles_select_model(model);
        g_fx->show_rows();
        auto self = shared_from_this();
        until([self] { const cm::ParticleScene& sc = cm::particles_scene();
                       return sc.file_id == self->model && !sc.loading && (!sc.error.empty() || cm::particles_transport().time_step >= 30); },
              60000, [self](bool) {
                  const cm::ParticleScene& sc = cm::particles_scene();
                  self->log << "  model " << self->model << " after " << self->waited_s() << " s: " << sc.summary << " " << sc.error << "\n";
                  self->shot(("05-fx-" + std::to_string(self->model) + "-a.png").c_str());
                  self->after(1700, [self] {
                      self->shot(("05-fx-" + std::to_string(self->model) + "-b.png").c_str());
                      self->next_model();
                  });
              });
    }
    /// Closes the viewer; the first time round, opens it once more and closes that too.
    void finish() {
        auto self = shared_from_this();
        const HWND was = g_fx ? g_fx->hwnd : nullptr;
        if (was) PostMessageW(was, WM_CLOSE, 0, 0);
        until([] { return !cm::particles_running(); }, 15000, [self, was](bool ok) {
            self->log << "particle viewer closed: " << (ok ? "yes" : "NO") << "\n";
            self->log.flush();
            if (self->reopened || !ok) return self->after(300, [self] { self->done(); });
            self->reopened = true;
            self->after(300, [self, was] {
                self->app.run_command("view.particle-browser");
                self->until([] { return g_fx && g_fx->hwnd && cm::particles_running(); }, 30000, [self, was](bool open) {
                    self->log << "particle viewer opened again: " << (open ? "yes" : "NO");
                    if (open) self->log << " (" << (g_fx->hwnd == was ? "the same native window" : "a new native window") << "), "
                                        << cm::particles_row_count() << " rows from the scan's cache file";
                    self->log << "\n";
                    if (!open) return self->done();
                    self->after(500, [self] { self->finish(); });
                });
            });
        });
    }
    void play() {
        auto self = shared_from_this();
        // The model in, its first second played.
        until(
            [self] {
                const cm::ParticleScene& sc = cm::particles_scene();
                return sc.file_id == self->model && !sc.loading &&
                       (!sc.error.empty() || (g_fx->frames_shown > 30 && cm::particles_transport().time_step >= 60));
            },
            90000, [self](bool ok) {
                const cm::ParticleScene& sc = cm::particles_scene();
                self->log << "  model " << self->model << ": " << (ok && sc.error.empty() ? "playing" : "NOT playing") << " after "
                          << self->waited_s() << " s" << (sc.error.empty() ? "" : "; error: " + sc.error) << "\n";
                self->log << "  " << sc.summary << "\n";
                for (const cm::ParticleEmitter& e : sc.emitters) {
                    self->log << "    " << e.title << " | " << e.kind << " | texture " << e.texture << " | blend " << e.blend
                              << " | spawn " << e.spawn << " | lifetime " << e.lifetime << " | looping " << e.looping << "\n";
                    if (!e.note.empty()) self->log << "      " << e.note << "\n";
                }
                self->log << "  notes (" << sc.notes.size() << "):\n";
                for (const std::string& n : sc.notes) self->log << "    " << n << "\n";
                // Two frames, a little apart: the same effect, moved on.
                self->after(1200, [self] {
                    self->shot("05-particle-viewer-a.png");
                    self->after(450, [self] {
                        self->shot("05-particle-viewer-b.png");
                        // The transport through the shell's own buttons.
                        const int step_before = cm::particles_transport().time_step;
                        g_fx->click(static_cast<int>(PC::Play));
                        const bool paused = !cm::particles_transport().playing;
                        g_fx->click(static_cast<int>(PC::Restart));
                        g_fx->click(static_cast<int>(PC::Play));
                        const bool resumed = cm::particles_transport().playing;
                        self->after(700, [self, paused, resumed, step_before] {
                            const cm::ParticleTransport t = cm::particles_transport();
                            self->log << "  Pause " << (paused ? "ok" : "FAILED") << ", Restart and Play " << (resumed ? "ok" : "FAILED")
                                      << " (t " << step_before << " steps before, " << t.time_step << " after 0.7 s)\n";
                            const cm::ParticleScene& sc2 = cm::particles_scene();
                            self->log << "  statistics " << (sc2.stats_ready ? "ready" : "not ready yet") << "\n";
                            self->next_model();
                        });
                    });
                });
            });
    }
    void run() {
        auto self = shared_from_this();
        log << "particle viewer (shell): FxCtl numbering " << (g_fx && g_fx->ids_ok ? "ok" : "MISMATCH (classic window)") << "\n";
        log << "view.particle-browser: " << (app.run_command("view.particle-browser") ? "routed" : "NOT routed") << "\n";
        until([] { return g_fx && g_fx->hwnd && cm::particles_running(); }, 30000, [self](bool ok) {
            if (!ok) {
                self->log << "particle viewer: the shell's window did not open\n";
                return self->done();
            }
            wchar_t title[200] = L"";
            GetWindowTextW(g_fx->hwnd, title, 200);
            self->log << "particle viewer: \"" << to_utf8(title) << "\"\n";
            // The model: named, or one known to show well (five emitters, a few percent of the
            // frame lit); if that one is not in this archive, a row of the scan.
            const char* named = std::getenv("CASTLEMIST_SHELL_TOUR_FX");
            for (const char* p = named ? named : ""; *p;) {
                char* end = nullptr;
                if (const unsigned long id = std::strtoul(p, &end, 10)) self->more.push_back(static_cast<uint32_t>(id));
                p = *end ? end + 1 : end;
            }
            self->model = self->more.empty() ? kTourModel : self->more.front();
            if (!self->more.empty()) self->more.erase(self->more.begin());
            self->log << "  model " << self->model << (named ? " (CASTLEMIST_SHELL_TOUR_FX)" : " (the tour's own)") << "\n";
            cm::particles_select_model(self->model);
            g_fx->show_rows();
            self->until(
                [self] {
                    const cm::ParticleScene& sc = cm::particles_scene();
                    return sc.file_id == self->model && !sc.loading;
                },
                60000, [self](bool) {
                    const cm::ParticleScene& sc = cm::particles_scene();
                    if (sc.file_id == self->model && !sc.loading && sc.error.empty() && !sc.emitters.empty()) return self->play();
                    self->log << "  model " << self->model << " does not play here (" << (sc.error.empty() ? "no emitters" : sc.error)
                              << "): picking a row of the scan\n";
                    self->from_scan();
                });
        });
    }
    void from_scan() {
        auto self = shared_from_this();
        // The scan (resumed from its cache file when there is one) has to find some.
        until([] { return cm::particles_row_count() >= 40; }, 180000, [self](bool) {
            const int row = self->pick_row();
            self->log << "  rows after " << self->waited_s() << " s: " << cm::particles_row_count() << "; status: "
                      << cm::particles_status() << "\n";
            if (row < 0) {
                self->log << "  no model with particle effects found: nothing to play\n";
                self->shot("05-particle-viewer-a.png");
                return self->finish();
            }
            self->model = cm::particles_row_model(static_cast<size_t>(row));
            self->log << "  picked row " << row << ": model " << self->model << " (" << cm::particles_cell(static_cast<size_t>(row), 2)
                      << " emitters)\n";
            cm::particles_select(static_cast<size_t>(row));
            g_fx->win->set_current_row(row);
            g_fx->win->invoke_reveal_row(row);
            self->play();
        });
    }
};

} // namespace

void tour_particle_viewer(App& app, const std::filesystem::path& dir, std::ostream& log, std::function<void()> done) {
    std::make_shared<FxTour>(app, dir, log, std::move(done))->run();
}

} // namespace castlemist::shell
