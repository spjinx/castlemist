/// @file
/// @brief The Particle viewer as the browser shell shows it: the classic Particle
///        Browser's lists, filters and inspector, and a live preview of its own.
/// @ingroup ui
///
/// The classic Particle Browser (src/ui/particle_browser.cpp) is a list beside the
/// main window: picking a row opens the model in the main preview, and the
/// browser's controls drive that preview's effects. The shell's Particle viewer
/// replaces the window outright and keeps everything it does: the two lists (the
/// same background scan and its cache file, the same content-pack read), the
/// search and filters (the same filter functions), every decoded emitter field
/// (the same describer), the 4 s statistics and their JSON, Copy ID and Export
/// for Unity. What changes: the effect plays in the viewer itself
/// (castlemist/ui/particle_preview.h), so the main preview stays on whatever it
/// shows; "Show in browser" opens the model there, as picking a row used to.
///
/// classic_particle_controls() lists every control of the classic window with the
/// shell control that stands for it; tests/test_ui_shell_map_particles.cpp checks
/// that each maps.
///
/// GW2_PARTICLES (and its _SOLO, _SHOT, _QUIT) opens the classic window, as
/// before: a headless run never goes through the host.
///
/// A session is the open viewer: particles_begin() to particles_end(). Every
/// function here runs on the UI thread; the scan, the pack read, the model load,
/// the statistics and the preview each have their own thread behind it.

#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace castlemist::ui::shell {

// ------------------------------------------------------------------ host --

/// What the shell does for the Particle viewer. Empty hooks (the classic window,
/// --classic, a build without the shell) leave everything as it was.
struct ParticleHost {
    /// View > Particle Browser..., once the archive, its index and the struct
    /// template are in (the classic code has said so otherwise): show the viewer.
    std::function<void()> open;
    /// The application is closing: end the session and hide the viewer.
    std::function<void()> close;
};
void set_particle_host(ParticleHost host);

// -------------------------------------------------------------- controls --

/// The shell's Particle viewer controls. src/shell/ui/particle_viewer_ui.slint
/// (global FxCtl) numbers them the same way, and the shell checks it at start.
enum class ParticleControl : int {
    // The lists
    Tabs, Search, List,
    FilterStreaks, FilterLightning, FilterMesh, FilterBursts, FilterTracks, Alignment, EffectClass,
    // The inspector
    Emitters, Notes,
    // The transport
    Play, Restart, Time, Seed, Speed,
    // Actions
    Export, CopyId, SaveStats, Status,
    // The shell's own: the preview and its view
    Preview, Loop, Grid, Markers, ResetView, ShowInBrowser, Shake,
    Count,
    None = -1
};
inline constexpr int kParticleControlCount = static_cast<int>(ParticleControl::Count);

/// One control of the classic Particle Browser.
struct ClassicParticleControl {
    unsigned id;           ///< its ID_PB_* (detail/particle_browser.h); 0 for the status line, which has none
    const char* classic;   ///< what the classic window calls it
    ParticleControl shell; ///< the shell control that stands for it
    const char* how;       ///< what the shell control does with it
};
/// Every control of the classic Particle Browser.
const std::vector<ClassicParticleControl>& classic_particle_controls();
/// The shell controls with no classic counterpart (the preview and its view).
const std::vector<ParticleControl>& added_particle_controls();
const char* particle_control_label(ParticleControl c);

// --------------------------------------------------------------- session --

/// Starts a session: the model scan (resumed from its cache file), as opening the
/// classic browser does. False without an archive, an index or a struct template.
bool particles_begin();
/// Ends it: stops the scan (saving how far it got), the loader and the preview.
void particles_end();
bool particles_running();
/// Another archive is open, or its index came or went, since the session began: it is over. Begin
/// another one when particles_begin() can.
bool particles_outdated();

// ------------------------------------------------------------------ list --

enum class ParticleTab : int { Models, Effects };

struct ParticleColumn {
    const char* title;
    int width;   ///< logical pixels; the last column takes what is left
};
/// Models: fileId, clouds, emitters, streaks, bolts, lights, mesh, bursts, tracks.
/// Effects: uid, class, kind, model, size, sound, children, codename.
const std::vector<ParticleColumn>& particle_columns(ParticleTab tab);
/// "any alignment", "0: faces alignmentDir", ... (the classic combo box's items).
const std::vector<const char*>& particle_alignment_items();
/// "any class", "audio", ... (the classic combo box's items).
const std::vector<const char*>& particle_class_items();
/// The cue the classic search box shows.
const char* particle_search_hint();

/// The list's filter bar: the tab, the search text and the filters of both tabs.
struct ParticleQuery {
    ParticleTab tab = ParticleTab::Models;
    std::string search;
    bool streaks = false, lightning = false, mesh = false, bursts = false, tracks = false;  ///< Models
    int alignment = 0;     ///< Models: an item of particle_alignment_items()
    int effect_class = 0;  ///< Effects: an item of particle_class_items()
};
/// Filters the current tab again. The first switch to Effects starts the content-pack read.
void particles_set_query(const ParticleQuery& q);
const ParticleQuery& particles_query();
size_t particles_row_count();
std::string particles_cell(size_t row, int column);
/// The model a row plays: a Models row's own fileId, an Effects row's model, a group's first one (0: it has none).
uint32_t particles_row_model(size_t row);

// ------------------------------------------------------------- selection --

/// Picks a row: its model is loaded off the UI thread and played in the preview.
/// A row without a model clears the preview.
void particles_select(size_t row);
/// Plays a model by its fileId (the tour, and a typed id with no row for it).
void particles_select_model(uint32_t file_id);
/// The row picked, or -1 (a filter may have hidden it).
int particles_selected_row();

/// A small picture for the details (RGBA8888, rows top to bottom).
struct ParticleImage {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
};

struct ParticleField {
    std::string group, label, value, meaning;
};

/// One emitter of the model on show.
struct ParticleEmitter {
    std::string title;     ///< "Emitter 0  -  cloud 0"
    std::string kind;      ///< how its particles face
    std::string texture, blend, spawn, lifetime, looping, colour, size;
    std::string note;      ///< why it is not drawn, or what stands in (starts "UNPROVEN: ")
    ParticleImage thumb, colour_strip, size_plot;
    bool drawable = true;  ///< false: the preview never draws it (a refraction emitter)
    bool shown = true;     ///< its Draw switch (the classic tree's check box)
    std::vector<ParticleField> fields;  ///< every decoded field (the classic tree's child lines)
};

/// The model on show and its inspector.
struct ParticleScene {
    uint64_t serial = 0;        ///< changes whenever anything below does
    uint32_t file_id = 0;       ///< 0: nothing picked
    bool loading = false;
    std::string error;          ///< why it could not be shown
    std::string summary;        ///< "3 emitters in 2 clouds, 1 light"
    std::vector<ParticleEmitter> emitters;
    std::vector<std::string> notes;  ///< what the preview approximates; each starts "UNPROVEN: " or "Warning: "
    std::string stats;          ///< the 4 s statistics text ("Running..." until they arrive)
    bool stats_ready = false;
};
const ParticleScene& particles_scene();
/// An emitter's Draw switch. All on draws all; otherwise only those on (the classic solo).
void particles_show_emitter(size_t index, bool shown);

// --------------------------------------------------------------- preview --

/// The newest preview frame, if one was drawn since the last call.
bool particles_take_frame(ParticleImage& out);
/// The preview's size on screen, in physical pixels (scaled down past 640).
void particles_set_view_size(int w, int h);
void particles_orbit(float dyaw, float dpitch);  ///< radians
void particles_zoom(float factor);
void particles_reset_view();

/// The time slider's range: 0 .. kParticleTimeSteps steps of 1/60 s (10 s), as the classic one.
inline constexpr int kParticleTimeSteps = 600;
/// "0.1x" ... "4x" (the classic combo box's items).
const std::vector<const char*>& particle_speed_items();

struct ParticleTransport {
    bool playing = true;
    int time_step = 0;        ///< the sim time in 1/60 s steps, at most kParticleTimeSteps
    std::string time_text;    ///< "1.23 s"
    int speed_item = 3;       ///< an item of particle_speed_items()
    uint32_t seed = 1;
    bool loop = true;         ///< replay a burst-only effect when it has run out
    bool replays = false;     ///< this model is one the loop replays
    bool grid = true, markers = true;
    bool shakes = false;      ///< the picked effect shakes the view in the game
    bool shaking = false;     ///< and here too
    std::string cost;         ///< the preview's cost line (particle_preview.h, cost_line)
    int live = 0, drawn = 0;
};
ParticleTransport particles_transport();
void particles_set_playing(bool playing);
void particles_restart();
/// The time slider: pauses and shows the effect at @p step (of kParticleTimeSteps).
void particles_seek(int step);
/// A new seed restarts the effect and runs the statistics again. 0 is refused.
void particles_set_seed(uint32_t seed);
void particles_set_speed_item(int item);
void particles_set_loop(bool on);
void particles_set_view_options(bool grid, bool markers);
void particles_set_shaking(bool on);   ///< the picked effect shakes the view (off at first)

// --------------------------------------------------------------- actions --

/// Copy ID: the picked row's first cell (a fileId or a uid) to the clipboard, owned by @p owner.
bool particles_copy_id(HWND owner);
/// Save stats...: asks for a file (owned by @p owner) and writes the statistics as JSON.
void particles_save_stats(HWND owner);
/// Show in browser: opens the picked model in the main preview, as picking a row
/// of the classic browser does.
bool particles_show_in_browser();
/// Export for Unity...: the main window's glTF model export, on the picked model
/// (opened in the main preview first when it is not the one there).
bool particles_export();

// ----------------------------------------------------------------- pulse --

/// What changed since the last pulse.
struct ParticlePulse {
    bool rows = false;   ///< the list (the scan found more, the effects arrived)
    bool scene = false;  ///< particles_scene()
};
/// Ten times a second: takes what the workers finished.
ParticlePulse particles_pulse();
/// The status line: the classic one ("Models: 120 shown of 4,812 with effects; scanned ...").
std::string particles_status();

} // namespace castlemist::ui::shell
