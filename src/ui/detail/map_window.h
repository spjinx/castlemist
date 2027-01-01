/// @file
/// @brief The Map window (Tools > Map Window...): a top-level window that
///        loads one map into a castlemist::world::WorldScene on worker threads
///        and lets the user fly or walk it in a castlemist::render::WorldView.
///
/// Also the window's pure input maths -- the fly camera and the walk delta --
/// so the ui suite can test them without a window. They follow the rules of
/// the old fly view (src/render/flycam.cpp) but keep their state in a
/// FlyState instead of that view's globals.
///
/// @warning Not a public header -- internal to `src/ui/`.

#pragma once

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "castlemist/render/world_view.h"
#include "castlemist/render/world_prep.h"
#include "castlemist/world/mover.h"
#include "castlemist/world/travel.h"

struct Gw2Dat;         // castlemist/native/gw2dat.h
struct ModelPreview;   // castlemist/extract/model_types.h
namespace castlemist::world { struct HomesteadPlan; }   // castlemist/world/homestead_lookup.h
namespace castlemist::armor { struct StandLook; }       // castlemist/armor/stand_figure.h

namespace castlemist::ui {

/// @brief Index of each movement key in the `keys[8]` arrays below
///        (the same order as the old fly view's FlyKey).
enum MapWinKey { MW_FWD = 0, MW_LEFT, MW_BACK, MW_RIGHT, MW_DOWN, MW_UP, MW_FAST, MW_SLOW, MW_KEY_COUNT };

/// @brief MapWinInput: the movement key a virtual-key code drives, or -1.
///        W/A/S/D move, Q down, E up, Shift fast, Ctrl slow.
int map_win_key(unsigned vk);

/// @brief A free camera in map space (up = -Z) with an explicit basis.
struct FlyState {
    float pos[3] = {0, 0, 0};
    float fwd[3] = {1, 0, 0};
    float up[3] = {0, 0, -1};
    float speed = 1000;   ///< map units per second
};

/// @brief Camera right (up x fwd, unit).
void fly_right(const FlyState& s, float out[3]);

/// @brief Moves the camera for one frame: W/S along `fwd`, A/D along right,
///        Q/E along WORLD up (-Z), never the rolled camera up. dt is clamped to
///        0.1 s; Shift scales the speed by 6, Ctrl by 0.15. True when it moved.
bool fly_step(FlyState& s, const bool keys[8], float dt);

/// @brief Mouse look: yaw about the camera's own up, pitch about its own right
///        (0.0032 rad per pixel; drag right turns right, drag down looks down).
///        No clamp: the view rotates through vertical without flipping.
void fly_mouse(FlyState& s, float dx, float dy);

/// @brief Walk-mode mouse look: yaw about WORLD up, pitch about the camera
///        right, clamped to 72 degrees above or below the horizon, and no roll
///        (right stays horizontal). Same directions as fly_mouse, at the
///        game's 0.12 degrees per pixel. Circling the mouse cannot tip the view.
void walk_mouse(FlyState& s, float dx, float dy);

/// @brief Removes roll and clamps pitch to walk mode's 72 degrees, keeping the
///        heading (from `up` when looking straight down or up).
void level_roll(FlyState& s);

/// @brief Wheel: speed *= 1.25^notches, clamped to [1, 200000].
void fly_adjust_speed(FlyState& s, float notches);

/// @brief What the keys ask of the walker: a character's run and the way the camera looks over
///        the ground. Ctrl walks; Shift goes @p fastSpeed instead, a speed to get around with.
///        Q/E are ignored.
castlemist::world::FootInput walk_input(const FlyState& s, const bool keys[8], float fastSpeed);

/// @brief How high over its feet a body of this height looks from in first person
///        (docs/research/gw2-engine-cameras.md, section 2.4).
float walk_eye_height(float body_height);

/// @brief The eye of the walker in first person, as the game moves it (the same note, 2.4 and 2.5):
///        it eases after the feet, so steps are smooth, and dips after a hard landing.
struct WalkEye {
    static constexpr float kEase = 20.0f;           ///< of the way that is left, a second
    static constexpr float kJumpOver = 5000.0f;     ///< a longer way is a jump, not a glide
    static constexpr float kHardLanding = 500.0f;   ///< landing faster than this makes it dip...
    static constexpr float kDip = 0.07f;            ///< ...by this times the speed
    static constexpr float kDipSeconds = 1.2f, kDipDown = 0.2f;   ///< in all, and the share of it that goes down

    float at[3] = {0, 0, 0};
    void start(const float feet[3], float height);
    /// @p dt seconds later. @p landed: how fast it fell when it landed just now, else 0.
    void step(const float feet[3], float height, float landed, float dt);

private:
    float fell_ = 0, since_ = 0;
};

/// @brief The status line's words for it: "  |  Walk  speed 294 (Shift: 1800)".
std::wstring walk_status(const bool keys[8], float fastSpeed);

/// @brief What the headless GW2_MAPWIN hook wants from the window: once every
///        model is loaded or failed (or after 600 s), render at 1280x720, save
///        `shotPath`, write one stats line to `statsPath`, close `quitWindow`.
struct MapWinHeadless {
    std::string shotPath;
    std::string statsPath;
    HWND quitWindow = nullptr;
    bool geometry = false;        ///< GW2_MAPWIN_SHADING=geometry
    bool shader = false;          ///< GW2_MAPWIN_SHADING=shader or ingame (waits for the shader pool too)
    bool inGame = false;          ///< GW2_MAPWIN_SHADING=ingame: In-game shading
    /// GW2_MAPWIN_FOG=on|off (mapwin_fog_from_text): the Fog toggle; -1 unset
    /// (on: a headless run never reads or writes the saved preference).
    int fog = -1;
    int filter = -1;              ///< GW2_MAPWIN_FILTER=on|off: the Filter toggle, as fog
    int wind = -1;                ///< GW2_MAPWIN_WIND=on|off: the Wind toggle, as fog
    /// GW2_MAPWIN_PICTURE (mapwin_picture_from_text): how many of the last picture steps, and those left out.
    castlemist::render::PictureLook picture = castlemist::render::PictureLook::High;
    uint32_t pictureOff = 0;
    /// GW2_MAPWIN_SKY=day|dusk|night|off and/or approx|proven (comma separated,
    /// parse_world_sky): the sky's time of day (Day when unset) and which bake
    /// it shows (the approximate sky when unset).
    castlemist::render::WorldSkyTime sky = castlemist::render::WorldSkyTime::Day;
    castlemist::render::WorldSkyKind skyKind = castlemist::render::WorldSkyKind::Approx;
    bool fixedTime = false;       ///< GW2_MAPWIN_TIME set: the clock stays at `time`
    double time = 0;
    float run = 0;                ///< GW2_MAPWIN_RUN: the map runs on that many seconds, 60 pictures each, before the shot
    bool focusAnimated = false;   ///< GW2_MAPWIN_FOCUS=animated: frame the nearest playing placement
    /// GW2_MAPWIN_FOCUS=props: a low camera over the densest cluster of props,
    /// looking at the horizon (WorldView::focus_props).
    bool focusProps = false;
    /// Frames timed after the shot (WorldView::bench), for the stats line.
    int benchFrames = 30;
    /// GW2_MAPWIN_SHADER_RANGE / GW2_MAPWIN_SHADER_MAX: override
    /// WorldMaterialSettings::shaderRange / shaderMaxInstances (measuring
    /// the Shader pass at other scales); <= 0 / < 0 keeps the default.
    float shaderRange = 0;
    int shaderMax = -1;
    /// GW2_MAPWIN_FOLIAGE=off|colliders|all (mapwin_foliage_from_text):
    /// -1 unset (what a new window shows in this look), 0 off, 1 Colliders, 2 All.
    int foliage = -1;
    /// GW2_MAPWIN_FOCUS=zonetree: frame the placed Collider instance nearest
    /// the start camera (WorldView::focus_zone_tree), Collision on, and log
    /// its screen rect as `treeRect`.
    bool focusZoneTree = false;
    bool focusHorizon = false;    ///< GW2_MAPWIN_FOCUS=horizon: the framed camera, levelled (mapwin_level_camera)
    /// GW2_MAPWIN_FOCUS=foliage (0.9) / foliagemax (1) / forest (1, Collider
    /// instances only): a ground-level view into the foliage tile at that
    /// quantile of placed density (WorldView::focus_foliage); < 0 = not asked.
    float focusFoliage = -1;
    bool focusForest = false;
    /// GW2_MAPWIN_FOLIAGE_SCALE: WorldView::set_foliage_distance_scale (the
    /// `foliageDistanceScale` view setting); <= 0 = unset (1).
    float foliageScale = 0;
    bool markers = false;         ///< GW2_MAPWIN_MARKERS=on: the world map's markers (off when unset, as the effects)
    std::string state;            ///< GW2_MAPWIN_STATE: what is on the map (world/map_states.h shown_by_words); a normal day when unset
    bool shadows = false;         ///< GW2_MAPWIN_SHADOWS=on: the map's baked sun shadows (off when unset)
    /// GW2_MAPWIN_FOLLOW=show|along|camera: Follow me, as this MapWinFollow; -1: off.
    int follow = -1;
    bool routes = false;          ///< GW2_MAPWIN_MARKERS=routes: only the routes of them
    /// GW2_MAPWIN_EFFECTS=on|off: the props' particles (off when unset: a headless run
    /// neither reads nor writes the saved preference).
    bool effects = false;
    int effectsMost = 0;          ///< GW2_MAPWIN_EFFECTS_MAX: the bench times the picture against one with at most that many particles
    bool event = false;           ///< GW2_MAPWIN_EVENT=on|off: the Event weather toggle (off when unset, never the saved one)
};

/// @brief GW2_MAPWIN_FOLIAGE's value (any case): "off" -> 0, "colliders" -> 1,
///        "all" -> 2; anything else -> -1 (unset).
int mapwin_foliage_from_text(const std::string& text);

/// @brief GW2_MAPWIN_FOG's value (any case): "off" or "0" -> 0, "on" or "1"
///        -> 1; anything else -> -1 (unset).
int mapwin_fog_from_text(const std::string& text);

/// @brief The Fog toggle a new Map window starts with from the saved
///        MapWindowFog preference (HKCU, ui_prefs.cpp): on when unset, off
///        only for a stored 0.
bool mapwin_fog_from_pref(std::optional<DWORD> stored);

/// @brief The Filter toggle's, from MapWindowFilter: on when unset, off only for a stored 0.
bool mapwin_filter_from_pref(std::optional<DWORD> stored);
/// @brief The Wind toggle's, from MapWindowWind: the same.
bool mapwin_wind_from_pref(std::optional<DWORD> stored);

/// @brief GW2_MAPWIN_PICTURE's value: "low", "medium" or "high", then the steps to leave out, as in "high,-rays,-eyes"
///        (corners, lift, shine, rays, edges, eyes). What it does not say stays as it was.
void mapwin_picture_from_text(const std::string& text, castlemist::render::PictureLook& look, uint32_t& off);
/// @brief The Picture choice from MapWindowPicture (1 low, 2 medium, 3 high); none: never chosen.
std::optional<castlemist::render::PictureLook> mapwin_picture_from_pref(std::optional<DWORD> stored);
DWORD mapwin_picture_pref(castlemist::render::PictureLook look);
/// @brief The one a click on the button takes after @p look: High, Medium, Low and High again.
castlemist::render::PictureLook mapwin_next_picture(castlemist::render::PictureLook look);
/// @brief "Low", "Medium" or "High".
const wchar_t* mapwin_picture_name(castlemist::render::PictureLook look);
/// @brief The look a graphics card can carry that takes @p ms for the steps of @p look: the same, or the next lower one.
castlemist::render::PictureLook mapwin_picture_for_speed(castlemist::render::PictureLook look, float ms);

/// @brief The Effects toggle a new Map window starts with from the saved MapWindowEffects
///        preference: on when unset, off only for a stored 0.
bool mapwin_effects_from_pref(std::optional<DWORD> stored);

/// @brief What the Foliage layer shows.
struct MapWinFoliage {
    bool on = true;
    castlemist::render::FoliageShow show = castlemist::render::FoliageShow::Colliders;
};

/// @brief What the Foliage layer of a new Map window shows in look @p s from the saved
///        MapWindowFoliage preference: 1 off, 2 Colliders, 3 All. Never saved (or any other
///        number): All in the looks that draw with the game's shaders, else Colliders.
MapWinFoliage mapwin_foliage_from_pref(std::optional<DWORD> stored, castlemist::render::WorldShading s);

/// @brief The number that keeps @p f in MapWindowFoliage.
DWORD mapwin_foliage_pref(const MapWinFoliage& f);

/// @brief The Event weather toggle's, from MapWindowEventWeather: off when unset, on only for a stored 1.
bool mapwin_event_from_pref(std::optional<DWORD> stored);

/// @brief What the Event weather switch does on this map: @p has, a zone names a second kind of weather
///        (docs/research/gw2-sky.md, "The second kind of weather"). Empty until @p loaded.
std::wstring mapwin_event_tip(bool loaded, bool has);

/// @brief The Effects button's tooltip; @p none: every model is in and none has particles.
std::wstring mapwin_effects_tip(bool none);

/// @brief Status-line text: L"fol %d/%d" (foliageVisible / foliagePlaced).
std::wstring mapwin_foliage_status(const castlemist::render::WorldViewStats& st);

/// @brief GW2_MAPWIN_SHADING's value: "geometry" -> Geometry, "shader" ->
///        Shader, "ingame" or "in-game" -> InGame (any case); anything else
///        -> Materials.
castlemist::render::WorldShading mapwin_shading_from_text(const std::string& text);

/// @brief The stats line's name of @p s: "geometry", "materials", "shader", "ingame".
const char* mapwin_shading_name(castlemist::render::WorldShading s);

/// @brief Status-line text for Shader shading: L"shader %d inst" and, when
///        any fell back, L" (%d to Materials: %d pending, %d no shader, %d
///        animated, %d over cap)". For InGame: L"in-game %d inst, %d draws",
///        L", %d animated" when animated placements draw on their game
///        skinned shaders, the fallbacks L" (%d to Materials: %d pending, %d
///        no shader, %d animated)" (animated: playing placements whose model
///        cannot skin on its game shaders), then L", foliage %d" (game-drawn
///        foliage), L", terrain %d/%d chunks" and L" (%d terrain shaders failed)"
///        when there are any, the water, then L", game %.0f MB". No draw
///        budget: every candidate in view draws. Empty for Geometry and
///        Materials.
std::wstring mapwin_shader_status(castlemist::render::WorldShading shading, const castlemist::render::WorldViewStats& st);

/// @brief Levels @p c: forward loses its vertical (z) part and up becomes
///        -Z, position kept; straight up or down looks along +X.
void mapwin_level_camera(castlemist::render::WorldCamera& c);

/// @brief The Sky button's next time of day: Day -> Dusk -> Night -> Off -> Day.
castlemist::render::WorldSkyTime mapwin_next_sky(castlemist::render::WorldSkyTime t);

/// @brief "geometry" (any case) -> true; anything else -> false (materials).
bool mapwin_shading_is_geometry(const std::string& text);

/// @brief Status-line text: L"tex %d (%.1f MB)  anim %d/%d" (animated / unresolvedClips).
std::wstring mapwin_material_status(const castlemist::render::WorldViewStats& st);

/// @brief One clock step: unchanged when @p motionOn is false; else adds dt clamped to [0, 0.1] s
///        (a stalled timer, e.g. a window drag, must not make the animation jump).
double mapwin_clock_step(double clock, float dt, bool motionOn);

/// @brief Opens the Map window on @p mapFileId (closing one already open).
///        The window is top-level and unowned; @p owner only parents message boxes.
///        Needs a loaded dat (g_app->data_gw2); the loader parses its own
///        copy from the same path, which the model pool then shares.
///        @p headless is copied.
void open_map_window(HWND owner, uint32_t mapFileId, const MapWinHeadless* headless = nullptr);
/// @brief open_map_window that keeps the start point mapwin_look_at() just stored for
///        this map, for the window it makes (open_map_window drops it).
void open_map_window_at(HWND owner, uint32_t mapFileId, const MapWinHeadless* headless = nullptr);

/// @brief What the browser shell registered to draw the Map window's chrome
///        (castlemist/ui/shell_map_window.h, set_map_host). All empty in the
///        classic window (--classic, CASTLEMIST_SLINT_SHELL=OFF): nothing changes.
struct MapWinHostHooks {
    /// open_map_window, not headless: the shell shows its Map window and calls
    /// open_map_window_hosted with it.
    std::function<void(uint32_t mapFileId)> open;
    /// prompt_map_window: the shell asks for the fileId (@p initial: the selected
    /// map's, or 0) and opens the window itself.
    std::function<void(uint32_t initial)> prompt;
    /// The hosted window was destroyed (closed, replaced, device lost).
    std::function<void()> closed;
    /// A left click in the hosted view hit placement @p prop (index into the scene's
    /// props). True: the shell's prop list took it; false: its model opens in the main
    /// window, as always.
    std::function<bool(uint32_t prop)> prop_picked;
    /// Ctrl+G in the hosted view: the search for a place to fly to.
    std::function<void()> find_place;
    /// N (+1) and P (-1) in the hosted view: the chosen prop's next or last placement;
    /// Esc (0): take the choice off.
    std::function<void(int by)> prop_step;
};
MapWinHostHooks& mapwin_host_hooks();

/// @brief Opens the Map window on @p mapFileId as a child of @p host (the
///        shell's Map window), bare: only the world view shows, hidden until
///        the shell places it. Every control still exists and works as in the
///        classic window. False when the window or its device could not be made.
bool open_map_window_hosted(HWND host, uint32_t mapFileId);

/// @brief The open Map window's controls and what its status shows, for the
///        shell's chrome (shell_map_window.cpp).
struct MapWinParts {
    HWND wnd = nullptr, surface = nullptr, status = nullptr, warnEdit = nullptr, help = nullptr;
    HWND walk = nullptr, fly = nullptr, terrain = nullptr, props = nullptr, collision = nullptr, water = nullptr,
         foliage = nullptr, materials = nullptr, shader = nullptr, inGame = nullptr, fog = nullptr, filter = nullptr, picture = nullptr, motion = nullptr,
         sky = nullptr, skyApprox = nullptr, reset = nullptr, warnings = nullptr, sounds = nullptr, echo = nullptr, effects = nullptr,
         homestead = nullptr, homesteadOpen = nullptr, homesteadFrame = nullptr, homesteadOff = nullptr, homesteadText = nullptr,
         markers = nullptr, eventWeather = nullptr, shadows = nullptr, follow = nullptr, gameView = nullptr, travel = nullptr, who = nullptr,
         wind = nullptr, walls = nullptr;
    bool bare = false;
    uint32_t mapFileId = 0;
    bool walking = false;
    bool foliageOn = false, foliageAll = false;
    bool foliageAllAllowed = false;   ///< the Foliage menu's All is not greyed
    std::wstring stage;               ///< the status line's first part
    bool failed = false;              ///< the world did not load
    std::wstring soundsTip;           ///< the Sounds button's tooltip: what it does, or why it is greyed
    std::wstring echoTip;             ///< the same for the Echo button
    std::wstring wallsTip;            ///< and for the Walls button
    std::wstring effectsTip;          ///< the same for the Effects button
    std::wstring markersTip;          ///< and for the Markers button
    std::wstring eventWeatherTip;     ///< and for the Event weather box
    std::wstring shadowsTip;          ///< and for the Shadows button
    bool worldLoaded = false, modelsFinished = false, collisionDone = false;
    size_t modelsDone = 0, modelsTotal = 0;   ///< loaded or failed, of the scene's models
};
/// @brief False when no Map window is open.
bool mapwin_parts(MapWinParts& out);

/// @brief How the walker of the open Map window travels, for the shell's menu and its bars.
struct MapWinTravelView {
    bool walking = false;
    castlemist::world::TravelNow now;
    std::shared_ptr<const castlemist::world::TravelKit> kit;   ///< null while the mounts are read
    bool shake = false;   ///< the view shakes with what the walker does
};
bool mapwin_travel(MapWinTravelView& out);
/// @brief As its key does: gets on that mount, or back on foot. Says so when it can't.
void mapwin_ride(castlemist::world::Ride ride);
/// @brief The view shakes with the siege turtle (detail/map_window_shake.h), and the next time too.
void mapwin_shake(bool on);

/// @brief Who can walk on the open map (detail/map_window_body.h), and that one from now on; empty when nobody walks.
struct WhoChoice;
struct WalkWho;
std::vector<WhoChoice> mapwin_who_choices();
void mapwin_choose_who(const WalkWho& who);

/// The homestead layout the open Map window shows, or null (detail/homestead_open.h).
std::shared_ptr<const castlemist::world::HomesteadPlan> mapwin_homestead();
/// @brief What placement @p prop of the layout says or holds, for a person; "" for any other. @p figure:
///        set when it is a figure on a stand.
std::string mapwin_prop_holds(uint32_t prop, std::shared_ptr<const castlemist::armor::StandLook>* figure = nullptr);
bool mapwin_is_open();
/// Shows @p text where the open Map window says what a layout came to, for @p seconds (0: until
/// something else is said). False without a window.
bool mapwin_say_homestead(const std::wstring& text, int seconds);
/// The window that opens next starts with the open one's switches, and with its camera when
/// @p camera (it is the same map again).
void mapwin_keep_look(bool camera);
/// Another archive is open: shows its state of the map on show, from the same spot. A map it does not
/// have stays on show, and the window says where it comes from.
void mapwin_follow_archive();

/// Frames the open Map window on its props, as GW2_MAPWIN_FOCUS=props frames the
/// headless capture (WorldView::focus_props from the whole-map camera). False
/// without a loaded world or with nothing to frame.
bool mapwin_frame_props();

/// What the prop list reads of the open Map window (shell_map_props.cpp). All empty
/// until its world has loaded. The worker pools share `dat` too: read-only.
struct MapWinPropSource {
    uint64_t gen = 0;       ///< the window's generation: another map, another number
    uint64_t archive = 0;   ///< archive_generation() when it opened
    std::shared_ptr<const castlemist::world::WorldScene> scene;
    std::shared_ptr<Gw2Dat> dat;
};
bool mapwin_prop_source(MapWinPropSource& out);
/// The preview the model pool delivered for scene model @p model, or null (still loading, failed).
std::shared_ptr<const ModelPreview> mapwin_model_preview(uint32_t model);
/// Paints model @p model green and flies to its placement @p prop (index into the
/// scene's props). False when the map has no such placement.
bool mapwin_show_prop(uint32_t model, uint32_t prop);
/// What can be picked of the open map, and what is on it now; null: no window, still loading, or nothing to pick.
const castlemist::world::MapChoices* mapwin_choices();
const castlemist::world::MapShown* mapwin_shown();
/// Another number for another map and after every change of mapwin_shown(); 0 without choices.
uint64_t mapwin_shown_stamp();
/// The choice in words (world::shown_by_words) when the open window shows this map; "" otherwise.
std::string mapwin_state_words(uint32_t mapFileId);
/// Puts row @p row on state @p state, or the whole map on one of these two.
inline constexpr int kMapWinNormalDay = -1, kMapWinEverything = -2;
void mapwin_pick_state(int row, int state = 0);
/// The classic window's menu of them under @p button; what is clicked is done at once.
void ask_state(HWND owner, HWND button, const castlemist::world::MapChoices& choices, const castlemist::world::MapShown& shown);
/// Flies to where the things of row @p row stand. False when there are none.
bool mapwin_show_choice(int row);
/// The open window's markers (map_window_markers.h), or null: no window, or a headless one without them.
class MapWinMarkers;
MapWinMarkers* mapwin_markers();
/// Chooses marker @p row and flies to it. False when there is no such marker.
bool mapwin_show_marker(int row);
/// Shows the kinds of @p kinds (a bit each) and keeps that for the next window.
void mapwin_set_marker_kinds(uint32_t kinds);
/// Puts the chosen marker's chat link on the clipboard. False without one.
bool mapwin_copy_marker_link();
/// The open window's tools (map_window_tools.h), or null: no window.
class MapWinTools;
MapWinTools* mapwin_tools();
/// What a game update changed on its map (map_window_changes.h), or null: no window.
class MapWinChanges;
MapWinChanges* mapwin_changes();
/// The paths creatures walk on it (map_window_paths.h), made when first asked for; null: no window, or its archive is not open yet.
class MapWinPaths;
MapWinPaths* mapwin_paths();
bool mapwin_has_paths();   ///< they were asked for
/// Flies on a clear way to where all of what goes @p reach far from @p at is in view. False without a world.
bool mapwin_fly_to(const float at[3], float reach);
/// The Collision layer on or off, and with @p by_kind in the colours of its kinds of ground. All kinds show again.
void mapwin_ground_look(bool on, bool by_kind);
/// The measuring tape. Off, its points go.
void mapwin_measure(bool on);
/// Puts its numbers on the clipboard. False under two points.
bool mapwin_measure_copy();
/// Flies to a point of the map on a clear way and puts a sign there. "" when it did, else why not.
std::string mapwin_go_to(const float at[3]);
/// What the open window knows of the running game's character (map_window_live.h), or null: no window.
class MapWinLive;
const MapWinLive* mapwin_live();
/// What its view does with the character (a MapWinFollow), kept for the next window. A click takes a
/// view that was moved by hand along again.
void mapwin_set_follow(int follow);
/// Opens the map the character is on. False when it is this one or not known.
bool mapwin_open_live_map();
/// Takes the green off.
void mapwin_clear_prop();

/// @brief What decoration a layout's piece can be switched to (a lamp: on and off).
struct MapWinPieceStates {
    std::vector<std::string> labels;   ///< in plain words; fewer than two: nothing to switch
    int state = -1;                    ///< the one it was given; -1: as it was placed
    int looks = -1;                    ///< the one it looks like; -1: none of them, or not known
    bool operator==(const MapWinPieceStates&) const = default;
};
/// The states of placement @p prop. Empty for anything but a decoration with some, and until its model is in.
MapWinPieceStates mapwin_piece_states(uint32_t prop);
/// The state after the one it shows: what a click switches it to. -1: it has none.
int mapwin_next_state(const MapWinPieceStates& states);
/// Puts it in state @p state (-1: as it was placed). False when it has no such state.
bool mapwin_switch_piece(uint32_t prop, int state);
/// The words for what it shows: "On", "As placed (on)", "As placed".
std::string mapwin_piece_words(const MapWinPieceStates& states);
/// The camera's place, for "the nearest placement first". False with no loaded map.
bool mapwin_camera_pos(float out[3]);

/// The camera for one prop (pure): looking down a little at the sphere (@p centre,
/// @p radius) from far enough to see all of it, from one of eight sides, the way
/// @p from faces first. @p clear (may be empty) says how much of the way from an eye
/// to the centre is open, 0..1: the first side that is open wins, else the most open;
/// when no side is open it tries again from higher up.
castlemist::render::WorldCamera mapwin_prop_camera(
    const castlemist::render::WorldCamera& from, const float centre[3], float radius,
    const std::function<float(const float eye[3], const float centre[3], float reach)>& clear);

/// Looks at map-space point @p pos (+X east, +Y north, up = -Z) from above and to the
/// south, a little farther than @p radius. True when the open window shows map
/// @p file of the open archive: it looks there now, or once its world has loaded.
/// Otherwise (false) the point waits for the next open_map_window_at(), which
/// claims it for the window it makes; open_map_window() and any open of another map
/// drop it, and so does closing that window before its world loads. A point not
/// finite is refused (false, nothing kept); one outside the map's rect is not
/// flown to (the window says so). @p settle: pos[2] is a guess, the ground nearest to it counts.
bool mapwin_look_at(uint32_t file, const float pos[3], float radius, bool settle = false);

/// The same for one prop, which is painted green too: @p model is its model's fileId, @p prop its number in
/// the map file, @p pos where it stands. The nearest one of that model when the number is another's.
bool mapwin_show_place(uint32_t file, uint32_t model, uint32_t prop, const float pos[3]);

/// Where the open window's camera is and which way it looks. False without a loaded map.
bool mapwin_camera(uint32_t& file, float pos[3], float ahead[3]);

/// The start point mapwin_look_at() keeps for a Map window, and the rules of which
/// window may use it: kept apart from the window so they are tested without one.
struct MapLookAt {
    uint32_t file = 0;      ///< 0: none
    float pos[3] = {0, 0, 0};
    float radius = 0;
    bool settle = false;    ///< pos[2] is a guess
    uint32_t model = 0;     ///< the fileId of the prop to show there; 0: only the spot
    uint32_t prop = 0;      ///< its number in WorldScene::props
    uint64_t archive = 0;   ///< archive_generation() when it was asked for
    uint64_t gen = 0;       ///< the window that claimed it; 0 until an open makes one

    static bool finite(const float p[3], float r) {
        return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]) && std::isfinite(r);
    }
    /// A new request, replacing any: false (nothing kept) for no file or a point not finite.
    bool ask(uint32_t f, const float p[3], float r, uint64_t arch, bool guess = false) {
        *this = {};
        if (!f || !finite(p, r)) return false;
        file = f;
        for (int k = 0; k < 3; ++k) pos[k] = p[k];
        radius = r;
        settle = guess;
        archive = arch;
        return true;
    }
    /// Window @p g of map @p f, archive @p arch, was made: it claims a request waiting
    /// for that map and archive; any other request is dropped.
    void opened(uint32_t f, uint64_t arch, uint64_t g) {
        if (!file) return;
        if (!gen && file == f && archive == arch) gen = g;
        else *this = {};
    }
    /// Window @p g closed: its request goes with it.
    void closed(uint64_t g) {
        if (file && gen == g) *this = {};
    }
    /// Window @p g loaded the world of map @p f: true, and the request is taken into
    /// @p out, when it is that window's.
    bool take(uint32_t f, uint64_t g, MapLookAt& out) {
        if (!file || !gen || gen != g || file != f) return false;
        out = *this;
        *this = {};
        return true;
    }
};

/// @brief The selected entry's fileId when it is a map (the prompt's default), else 0.
uint32_t mapwin_selected_map_file_id();

/// @brief Tools > Map Window...: asks for a map fileId (default: the selected
///        entry's fileId when it is a map) and opens the window on it.
void prompt_map_window(HWND owner);

/// @brief Destroys the Map window, if one is open (its WM_DESTROY bumps the
///        worker generation). The main window calls it from its own
///        WM_DESTROY: the Map window is not owned, so it is not destroyed
///        with the main window.
void close_map_window();

/// @brief Draws the open Map window's view once more and writes it to @p bmpPath
///        (a 24-bit BMP), with the view's place on the screen in @p screenRect.
///        False when no Map window is open or its view has no device. For the
///        browser shell's screenshot tour (PrintWindow cannot read a D3D surface).
bool save_map_window_view(const char* bmpPath, RECT* screenRect);

} // namespace castlemist::ui
