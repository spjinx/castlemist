/// @file
/// @brief The Map window as the browser shell shows it: the D3D11 world view as a
///        bare native child, and every control around it drawn by the shell.
/// @ingroup ui
///
/// The classic Map window (src/ui/map_window.cpp) stays the owner of the view,
/// the loaders and every rule. Hosted by the shell (map_open_hosted) it is a
/// child of the shell's own Map window and shows the world view only; its
/// toolbar, warnings pane and status line still exist, without room, and keep
/// working. The shell draws one control for each (MapControl) and drives the
/// classic control exactly as a click would: a check box toggles and its parent
/// gets BN_CLICKED, the Foliage menu's choice arrives as its WM_COMMAND. So the
/// Fog setting still lands in HKCU, Shader and In-game still exclude each other,
/// Walk still needs collision, and the walk-mode mouse rule is untouched: all of
/// that is the classic window's own code.
///
/// The classic window has no Geometry button: Geometry is Materials, Shader and
/// In-game all off. The shell offers the four looks as one group; a pick there
/// is the classic clicks that reach it (map_shading_clicks).
///
/// GW2_MAPWIN and its GW2_MAPWIN_* hooks open the classic window, as before:
/// a headless run never goes through the host.
///
/// classic_map_controls() lists every control of the classic window with the
/// shell control that stands for it; tests/test_ui_shell_map_particles.cpp checks
/// that each maps.
///
/// Every function here runs on the UI thread.

#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace castlemist::ui::shell {

// ------------------------------------------------------------------ host --

/// What the shell does for the Map window. Set once the shell's window exists;
/// empty hooks (the classic window, --classic, a build without the shell) leave
/// everything as it was.
struct MapHost {
    /// A Map window was asked for (Tools > Map Window, Open in Map Window, the
    /// prompt): show the shell's Map window, then call map_open_hosted.
    std::function<void(uint32_t file_id)> open;
    /// Tools > Map Window...: ask for a map fileId (@p initial: the selected map's,
    /// or 0), then call map_open.
    std::function<void(uint32_t initial)> prompt;
    /// The hosted view is gone (closed, replaced by another map, device lost).
    std::function<void()> closed;
    /// A click in the view hit placement @p prop (index into the scene's props). True:
    /// the prop list took it; false: its model opens in the main window (shell_map_props.h).
    std::function<bool(uint32_t prop)> prop_picked;
    /// N (+1), P (-1) and Esc (0: take the choice off) in the view.
    std::function<void(int by)> prop_step;
    /// Ctrl+G in the view: the search for a place (shell_map_tools.h).
    std::function<void()> find_place;
};
void set_map_host(MapHost host);

/// Opens the Map window on @p file_id, as Tools > Map Window does after its
/// prompt (through MapHost::open when the shell hosts it).
void map_open(uint32_t file_id);
/// Opens the Map window on @p file_id looking at map-space point @p pos (a Game
/// Content Portal start point): at once when that map is already open and loaded,
/// else once its world has loaded. @p settle: pos[2] is a guess, the ground nearest to it counts.
void map_open_at(uint32_t file_id, const float pos[3], float radius, bool settle = false);
/// The same in front of prop number @p prop of the map file, which stands at @p pos and shows model file
/// @p model_file; it is painted green, and chosen in the prop list when that is open.
void map_open_at_prop(uint32_t file_id, uint32_t model_file, uint32_t prop, const float pos[3]);
/// The open window's map, where its camera is and which way it looks. False without a loaded map.
bool map_camera(uint32_t& file_id, float pos[3], float ahead[3]);
/// Creates the classic Map window on @p file_id as a bare child of @p host (the
/// shell's Map window). Hidden until map_place. False when it could not be made
/// (no archive, no Direct3D device: the classic code has said why).
bool map_open_hosted(HWND host, uint32_t file_id);
/// Starts what the first map needs, on other threads, while the user still types its name.
void map_prepare();
/// Destroys the hosted view (the shell's window is closing). MapHost::closed follows.
void map_close();
bool map_is_open();
/// The map the open window shows, or 0.
uint32_t map_file_id();
/// Moves the view over @p r (client pixels of the host) and shows it.
void map_place(const RECT& r);
void map_hide();
/// Gives the world view the keyboard (WASD, Tab, Space, F).
void map_focus_view();
/// Opens the homestead layout at @p path (detail/homestead_open.h). Returns at once.
void map_open_layout(const std::wstring& path);
/// Layouts dropped on the shell's Map window @p host open; again for each new native window.
void map_accept_drops(HWND host);
/// The screenshot tour: frames the view on the map's props from nearby, as
/// GW2_MAPWIN_FOCUS=props frames the headless capture. False with nothing to frame.
bool map_frame_props();

/// The prompt's rule, as the classic prompt has it: a whole number from 1 to
/// 4294967295 (spaces around it ignored); anything else is refused.
std::optional<uint32_t> parse_map_file_id(const std::wstring& text);

/// The parts of the shell's prompt (src/shell/ui/map_window_ui.slint, MapPrompt).
enum class MapPromptPart : int { Hint, Input, Open, Cancel, Count };
/// One control of the classic prompt (map_window_prompt.cpp, ask_file_id).
struct ClassicMapPromptControl {
    unsigned id;          ///< IDOK or IDCANCEL; 0 for the label and the edit box, which have none
    const char* classic;  ///< what the classic prompt shows
    MapPromptPart shell;  ///< the part of the shell's prompt that stands for it
    const char* key;      ///< the key that does the same in both prompts, or ""
};
/// Every control of the classic prompt: the label, the edit box, Open and Cancel.
const std::vector<ClassicMapPromptControl>& classic_map_prompt_controls();

// -------------------------------------------------------------- controls --

/// The shell's Map window controls. src/shell/ui/map_window_ui.slint (global MapCtl)
/// numbers them the same way, and the shell (shell_tools_map.cpp) checks it at start.
enum class MapControl : int {
    // Navigation
    Walk, Fly, ResetView,
    // The look: one group
    ShadeGeometry, ShadeMaterials, ShadeShader, ShadeInGame,
    // Look options
    Fog, Motion, Sky, SkyApprox,
    // Layers
    Terrain, Props, Collision, Water, Foliage, FoliageColliders, FoliageAll,
    // What the props do
    Effects, Sounds,
    // Panes
    Warnings, WarningsText, Status, Help,
    // A homestead layout: its layer, open one, look at it, take it away, what was placed
    Homestead, HomesteadOpen, HomesteadFrame, HomesteadOff, HomesteadText,
    // The world map's markers (their kinds and list: castlemist/ui/shell_map_markers.h)
    Markers,
    // The game's colour filter: a look option
    Filter,
    // The second kind of weather some zones have: in the sky's menu, with SkyApprox
    EventWeather,
    // The map's baked sun shadows
    Shadows,
    // The running game's character (what the view does with it: castlemist/ui/shell_map_live.h)
    Follow,
    // The echo of the sounds, beside them
    Echo,
    // Walking with the game's field of view, beside Walk and Fly
    GameView,
    // Walking: on foot or on a mount (its choices: map_travel)
    Travel,
    // The map's wind in the plants: a look option, beside Motion
    Wind,
    // Walls and water make sounds dull, beside Echo
    Walls,
    // How many of the game's last picture steps the In-game look has: beside Filter
    Picture,
    // Walking: whose body is on show (its choices: map_who)
    Who,
    Count,
    None = -1  ///< classic_map_controls(): no shell control of its own
};
inline constexpr int kMapControlCount = static_cast<int>(MapControl::Count);

enum class MapControlKind : int { Button, Toggle, Label };

/// One control of the classic Map window.
struct ClassicMapControl {
    unsigned id;          ///< its ID_MW_* (detail/app_state.h); 0 for the keys line, which has none
    const char* classic;  ///< what the classic window labels it
    MapControl shell;     ///< the shell control that stands for it, or None
    const char* why_none; ///< for None: why it needs no control of its own
};
/// Every control of the classic Map window: the toolbar, the Foliage button's two
/// menu items, the warnings pane, the status line, the keys line and the view.
const std::vector<ClassicMapControl>& classic_map_controls();

/// A shell control that stands for no classic control of its own, and what it is
/// made of instead (ShadeGeometry).
struct DerivedMapControl {
    MapControl shell;
    const char* from;
};
const std::vector<DerivedMapControl>& derived_map_controls();

const char* map_control_label(MapControl c);
MapControlKind map_control_kind(MapControl c);

/// What the shell shows for one control, read off the classic control.
struct MapControlState {
    bool enabled = false;
    bool checked = false;  ///< toggles; the four looks: the current one
    std::wstring text;     ///< Sky: "Sky: Day"; Foliage: "Foliage: Colliders"; the panes: their text
    std::wstring tip;      ///< a tooltip that depends on the map (Effects, Sounds, Markers, EventWeather, Shadows, Echo, Walls); else empty
};
MapControlState map_control_state(MapControl c);
/// What one click on the shell control does: the classic click (or clicks) behind it.
void map_control_click(MapControl c);

/// How the walker gets around: on foot or on a mount.
struct MapTravelChoice {
    std::string text;      ///< its name, a tab, its key
    bool on = false;       ///< the one it uses now
    bool enabled = true;   ///< false: this archive does not have it
};
struct MapTravel {
    bool walking = false;                   ///< with false there is nothing to choose
    std::vector<MapTravelChoice> choices;   ///< by castlemist::world::Ride; the last one is the switch for a view that shakes
    float energy[2] = {-1, -1};             ///< a mount's energy left, 0..1, and the height the skyscale has left; below 0: none
};
MapTravel map_travel();
/// What a mount's key does: gets on it, or for 0 back on foot. The last choice: turns its switch.
void map_travel_pick(int choice);

/// Who can walk on the map: nobody, a saved look, a plain character of each race. Empty while nobody walks.
std::vector<MapTravelChoice> map_who();
/// That one, as map_who() gave them last.
void map_who_pick(int choice);

/// The classic clicks (ShadeMaterials, ShadeShader, ShadeInGame: one toggle of
/// that check box each) that take the look from the check boxes' state to
/// @p target, in order. Empty when it is the look already. Pure.
std::vector<MapControl> map_shading_clicks(bool materials, bool shader, bool in_game, MapControl target);
/// The look the classic window shows for its three check boxes (In-game wins,
/// then Shader, then Materials; none: Geometry). Pure.
MapControl map_shading_of(bool materials, bool shader, bool in_game);

// ---------------------------------------------------------------- status --

/// The status line, the warnings pane and the loading progress.
struct MapStatus {
    bool open = false;
    uint32_t file_id = 0;
    std::wstring line;                ///< the classic status line, whole
    std::vector<std::wstring> parts;  ///< its parts (split_map_status)
    std::wstring warnings;            ///< the warnings pane's text, one per line
    int warning_count = 0;
    std::wstring stage;               ///< what is loading, or what loaded
    bool loading = false;             ///< the world, its models or its collision are still coming
    bool failed = false;
    float progress = -1.0f;           ///< 0..1 while models load; below 0 with nothing to count
    bool walking = false;
};
MapStatus map_status();

/// The classic status line's parts: split at its "  |  " separators, trimmed,
/// empty parts dropped. Pure.
std::vector<std::wstring> split_map_status(const std::wstring& line);
/// How many warnings a warnings-pane text holds: its non-empty lines, or 0 for
/// the pane's "(no warnings)" and "(loading...)". Pure.
int count_map_warnings(const std::wstring& text);
/// The loading bar. Below 0 before the world is in (nothing to count yet), then
/// models done / models total, and 1 once they are all in. Pure.
float map_load_progress(bool world_loaded, size_t models_done, size_t models_total, bool models_finished);

} // namespace castlemist::ui::shell
