/// @file
/// @brief Tools > Map Window...: one map in its own top-level window, loaded
///        on worker threads (map_window_loader.cpp) and drawn by a
///        castlemist::render::WorldView. Fly or walk it, toggle layers, click
///        a prop to open its model in the main window.
///
/// The pure input maths (FlyState, fly_step, fly_mouse, walk_input) is at the
/// top so the ui suite can test it; the rest is the window.

#include "detail/map_window.h"
#include "detail/app_state.h"
#include "detail/homestead_open.h"
#include "detail/map_window_body.h"
#include "detail/map_window_changes.h"
#include "detail/map_window_loader.h"
#include "detail/map_window_flight.h"
#include "detail/map_window_live.h"
#include "detail/map_window_still.h"
#include "detail/map_window_markers.h"
#include "detail/map_window_shadows.h"
#include "detail/map_window_sounds.h"
#include "detail/map_window_shake.h"
#include "detail/map_window_paths.h"
#include "detail/map_window_tools.h"
#include "detail/map_window_travel.h"
#include "detail/ride_picks.h"
#include "detail/posted_result.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_set>
#include <limits>
#include <utility>
#include <vector>

#include <windowsx.h>
#include <commctrl.h>

#include "castlemist/core/env.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/render/world_view.h"
#include "castlemist/ui/frame_meter.h"
#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_map_names.h"
#include "castlemist/render/world_sky.h"
#include "castlemist/world/dat_read.h"
#include "castlemist/world/stream.h"
#include "castlemist/world/terrain.h"
#include "castlemist/world/walk.h"

namespace castlemist::ui {

// ---------------------------------------------------------------------------
// Pure input maths (same rules as src/render/flycam.cpp, without its globals)
// ---------------------------------------------------------------------------

namespace {

constexpr float kWorldUp[3] = {0, 0, -1};
constexpr float kLookSens = 0.0032f;       // radians per pixel, flying
constexpr float kWalkLookSens = 0.0020944f; // walking: the game's 0.12 degrees
constexpr float kMaxDt = 0.1f;         // a stall must not teleport the camera
constexpr float kFastMul = 6.0f, kSlowMul = 0.15f;

void cross3(const float a[3], const float b[3], float o[3]) {
    const float x = a[1] * b[2] - a[2] * b[1], y = a[2] * b[0] - a[0] * b[2], z = a[0] * b[1] - a[1] * b[0];
    o[0] = x; o[1] = y; o[2] = z;
}
float dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
bool normalize3(float v[3]) {
    const float l = std::sqrt(dot3(v, v));
    if (l < 1e-8f) return false;
    v[0] /= l; v[1] /= l; v[2] /= l;
    return true;
}

/// Rodrigues: rotate @p v about the unit @p axis by @p ang.
void rotate_about(float v[3], const float axis[3], float ang) {
    const float c = std::cos(ang), s = std::sin(ang), d = dot3(axis, v);
    float cr[3];
    cross3(axis, v, cr);
    for (int k = 0; k < 3; ++k) v[k] = v[k] * c + cr[k] * s + axis[k] * d * (1.0f - c);
}

/// Re-orthonormalises the basis so float drift cannot skew it.
void renormalize(FlyState& s) {
    if (!normalize3(s.fwd)) { s.fwd[0] = 1; s.fwd[1] = 0; s.fwd[2] = 0; }
    float right[3];
    cross3(s.up, s.fwd, right);
    if (!normalize3(right)) {
        // up and forward went parallel: rebuild from the world axis forward is least aligned with.
        const float x[3] = {1, 0, 0};
        const float* a = std::fabs(s.fwd[2]) < 0.9f ? kWorldUp : x;
        cross3(a, s.fwd, right);
        normalize3(right);
    }
    cross3(s.fwd, right, s.up);
    normalize3(s.up);
}

float speed_mul(const bool keys[8]) {
    float m = 1.0f;
    if (keys[MW_FAST]) m *= kFastMul;
    if (keys[MW_SLOW]) m *= kSlowMul;
    return m;
}

} // namespace

int map_win_key(unsigned vk) {
    switch (vk) {
    case 'W': return MW_FWD;
    case 'A': return MW_LEFT;
    case 'S': return MW_BACK;
    case 'D': return MW_RIGHT;
    case 'Q': return MW_DOWN;
    case 'E': return MW_UP;
    case VK_SHIFT: return MW_FAST;
    case VK_CONTROL: return MW_SLOW;
    default: return -1;
    }
}

void fly_right(const FlyState& s, float out[3]) {
    cross3(s.up, s.fwd, out);
    normalize3(out);
}

bool fly_step(FlyState& s, const bool keys[8], float dt) {
    if (dt <= 0) return false;
    dt = std::min(dt, kMaxDt);
    float ax = 0, ay = 0, az = 0;
    if (keys[MW_FWD]) ax += 1;
    if (keys[MW_BACK]) ax -= 1;
    if (keys[MW_RIGHT]) ay += 1;
    if (keys[MW_LEFT]) ay -= 1;
    if (keys[MW_UP]) az += 1;
    if (keys[MW_DOWN]) az -= 1;
    if (ax == 0 && ay == 0 && az == 0) return false;
    float right[3];
    fly_right(s, right);
    const float d = s.speed * speed_mul(keys) * dt;
    // Forward/strafe follow the camera; Q/E stay on WORLD up so "gain
    // altitude" means altitude even when the camera is rolled.
    for (int k = 0; k < 3; ++k) s.pos[k] += (s.fwd[k] * ax + right[k] * ay + kWorldUp[k] * az) * d;
    return true;
}

void fly_mouse(FlyState& s, float dx, float dy) {
    // Yaw about the camera's OWN up and pitch about its OWN right: neither
    // axis is ever parallel to what it rotates, so there is no pole to clamp.
    float right[3];
    fly_right(s, right);
    if (dx != 0) rotate_about(s.fwd, s.up, dx * kLookSens);   // drag right -> turn right
    if (dy != 0) {
        const float a = dy * kLookSens;                       // drag down -> look down
        rotate_about(s.fwd, right, a);
        rotate_about(s.up, right, a);
    }
    renormalize(s);
}

namespace {

constexpr float kWalkMaxPitch = 72.0f * 3.14159265f / 180.0f;

/// Heading (radians in the XY plane) of the camera. Looking straight down or
/// up, forward has no XY part, so the screen's top edge (camera up) gives it.
float heading_of(const FlyState& s) {
    if (std::hypot(s.fwd[0], s.fwd[1]) > 1e-4f) return std::atan2(s.fwd[1], s.fwd[0]);
    const float sign = s.fwd[2] > 0 ? 1.0f : -1.0f;   // +Z is down: the top edge points ahead
    const float hx = sign * s.up[0], hy = sign * s.up[1];
    if (std::hypot(hx, hy) > 1e-4f) return std::atan2(hy, hx);
    return 0.0f;
}

/// Rebuilds a roll-free basis from heading and pitch (+pitch looks down, +Z).
void set_heading_pitch(FlyState& s, float heading, float pitch) {
    pitch = std::clamp(pitch, -kWalkMaxPitch, kWalkMaxPitch);
    s.fwd[0] = std::cos(pitch) * std::cos(heading);
    s.fwd[1] = std::cos(pitch) * std::sin(heading);
    s.fwd[2] = std::sin(pitch);
    float right[3];
    cross3(kWorldUp, s.fwd, right);   // horizontal: world up is never parallel at |pitch| <= 72
    normalize3(right);
    cross3(s.fwd, right, s.up);
    normalize3(s.up);
}

} // namespace

void level_roll(FlyState& s) {
    set_heading_pitch(s, heading_of(s), std::asin(std::clamp(s.fwd[2], -1.0f, 1.0f)));
}

void walk_mouse(FlyState& s, float dx, float dy) {
    // Same directions as fly_mouse: drag right turns right, drag down looks down.
    const float heading = heading_of(s) - dx * kWalkLookSens;
    const float pitch = std::asin(std::clamp(s.fwd[2], -1.0f, 1.0f)) + dy * kWalkLookSens;
    set_heading_pitch(s, heading, pitch);
}

void fly_adjust_speed(FlyState& s, float notches) {
    s.speed = std::clamp(s.speed * std::pow(1.25f, notches), 1.0f, 200000.0f);
}

castlemist::world::FootInput walk_input(const FlyState& s, const bool keys[8], float fastSpeed) {
    castlemist::world::FootInput in;
    in.forward = keys[MW_FWD];
    in.back = keys[MW_BACK];
    in.left = keys[MW_LEFT];
    in.right = keys[MW_RIGHT];
    const float heading = heading_of(s);
    in.look[0] = std::cos(heading);
    in.look[1] = std::sin(heading);
    if (keys[MW_FAST]) in.boost = std::max(1.0f, fastSpeed / in.speed);
    else if (keys[MW_SLOW]) in.speed = castlemist::world::kFootWalk;
    return in;
}

float walk_eye_height(float body_height) { return std::max(40.0f, 0.8f * body_height); }

void WalkEye::start(const float feet[3], float height) {
    for (int k = 0; k < 3; ++k) at[k] = feet[k];
    at[2] -= height;
    fell_ = 0;
}

void WalkEye::step(const float feet[3], float height, float landed, float dt) {
    if (dt <= 0) return;
    if (landed > kHardLanding) {
        fell_ = landed;
        since_ = 0;
    }
    float down = 0;
    if (fell_ > 0) {
        since_ += dt;
        const float part = since_ / kDipSeconds;
        if (part >= 1.0f) fell_ = 0;
        else down = kDip * fell_ * (part < kDipDown ? part / kDipDown : (1.0f - part) / (1.0f - kDipDown));
    }
    const float to[3] = {feet[0], feet[1], feet[2] - height + down};
    const float way = std::sqrt((to[0] - at[0]) * (to[0] - at[0]) + (to[1] - at[1]) * (to[1] - at[1]) + (to[2] - at[2]) * (to[2] - at[2]));
    // The game takes 20 x dt of the way in each picture; this is the same for short ones, at any rate.
    const float share = way > kJumpOver ? 1.0f : 1.0f - std::exp(-kEase * dt);
    for (int k = 0; k < 3; ++k) at[k] += (to[k] - at[k]) * share;
}

std::wstring walk_status(const bool keys[8], float fastSpeed) {
    const std::wstring fast = std::to_wstring(std::lround(fastSpeed));
    if (keys[MW_FAST]) return L"  |  Walk  fast " + fast;
    return L"  |  Walk  speed " + std::to_wstring(std::lround(keys[MW_SLOW] ? castlemist::world::kFootWalk : castlemist::world::kFootRun)) +
           L" (Shift: " + fast + L")";
}

// ---------------------------------------------------------------------------
// The window
// ---------------------------------------------------------------------------

namespace {

using Clock = std::chrono::steady_clock;
using castlemist::render::WorldLayer;

constexpr int kToolbarH = 34;
constexpr int kToolbarRowH = 28;   // each further row of the classic toolbar
constexpr int kStatusH = 22;
constexpr int kWarnW = 460;
constexpr int kSurfaceW = 1280, kSurfaceH = 720;   // the default (and headless) surface size
constexpr float kWalkFast = 1800;                  // ours: walking with Shift, inches a second, to get around; the wheel changes it
constexpr float kGameView = 50.0f * 3.14159265f / 180.0f;   // the game's field of view as it comes, up and down
constexpr const wchar_t* kFlyKeys = L"WASD move, Q/E down/up, Shift fast, Ctrl slow, right-drag look, wheel speed, Tab walk/fly, "
                                    L"click a prop to open it, F frame";
constexpr double kHeadlessTimeout = 600;           // seconds
/// The model queue re-sorts around the camera at most this often, and only
/// after the camera moved this far (map units) since the last sort.
constexpr double kReorderSeconds = 1.0;
constexpr float kReorderDistance = 500;

const wchar_t* kWndClass = L"Gw2MapWindow";
const wchar_t* kSurfaceClass = L"Gw2MapWindowSurface";

struct MapWin;
void tick(MapWin& m);

struct MapWin {
    std::unique_ptr<FrameTicker> frames;   ///< calls tick(), once per screen refresh
    HWND wnd = nullptr, surface = nullptr, status = nullptr, warnEdit = nullptr;
    /// The keys line at the end of the toolbar.
    HWND help = nullptr;
    /// Hosted by the browser shell (open_map_window_hosted): a child of the shell's
    /// Map window that shows the world view only; the shell draws the toolbar, the
    /// warnings pane and the status line (castlemist/ui/shell_map_window.h).
    bool bare = false;
    HWND bWalk = nullptr, bFly = nullptr, bTerrain = nullptr, bProps = nullptr, bColl = nullptr, bWater = nullptr, bMaterials = nullptr, bMotion = nullptr,
         bReset = nullptr, bWarn = nullptr, bShader = nullptr, bSky = nullptr, bSkyApprox = nullptr, bEvent = nullptr, bFoliage = nullptr,
         bInGame = nullptr, bFog = nullptr, bFilter = nullptr, bPicture = nullptr, bGameView = nullptr, bTravel = nullptr, bWho = nullptr, bSounds = nullptr, bEcho = nullptr, bWalls = nullptr, bEffects = nullptr,
         bHome = nullptr, bHomeOpen = nullptr, bHomeFrame = nullptr, bHomeOff = nullptr, homeText = nullptr,
         bStates = nullptr, bMarkers = nullptr, bMarkerKinds = nullptr, bShadows = nullptr, bFollow = nullptr, bFollowHow = nullptr,
         bWind = nullptr;
    std::unique_ptr<MapWinMarkers> markers;   ///< what the Markers button shows
    std::unique_ptr<MapWinShadows> shadows;   ///< and the Shadows button
    std::unique_ptr<MapWinLive> live;         ///< what the Follow me button shows
    MapWinTools tools;             ///< the ground by kind, the measuring tape, the place flown to
    MapWinFlight flight;                      ///< a vista's flight, while one is under way
    bool flightHidLive = false;               ///< the sign of Follow me, which it hides
    bool flightHidTools = false;              ///< and those of the Tools
    std::unique_ptr<MapWinChanges> changes;   ///< what a game update changed here
    std::unique_ptr<MapWinPaths> paths;       ///< the creatures on paths; null: nobody asked yet
    bool markersPressed = false;   ///< the user pressed it: say so when this map has none
    /// The homestead layout on the map (detail/homestead_open.h), and what it came to.
    std::shared_ptr<const castlemist::world::HomesteadPlan> homestead;
    std::shared_ptr<const HomesteadStandLooks> homeStands;
    size_t firstHome = 0;   ///< its first decoration among the scene's props
    std::wstring homeNote, homeCount;
    Clock::time_point homeSaidUntil = Clock::time_point::max();   ///< a refusal goes away again
    std::optional<castlemist::world::HomesteadReport> homeReport;
    std::optional<FlyState> startCamera;   ///< in place of the whole map: the camera of the window before
    int toolbarH = kToolbarH;   ///< grows when the classic toolbar wraps
    std::unique_ptr<MapWinSounds> sounds;   ///< what the Sounds button plays; null when headless
    uint64_t gen = 0;
    uint32_t mapFileId = 0;
    std::string datPath;
    uint64_t archive = 0;   ///< archive_generation() when it opened: which archive the scene is of

    castlemist::render::WorldView view;
    bool viewOk = false;
    ULONGLONG lastLoss = 0;   ///< lost_again()
    std::shared_ptr<const castlemist::world::WorldScene> scene;
    /// The ground alone, on show until the scene comes; null before it and after.
    std::shared_ptr<const castlemist::world::WorldScene> ground;
    FlyState groundCamera;   ///< the camera it was first shown from: one the user has not moved is set anew for the scene
    std::shared_ptr<castlemist::world::CollisionIndex> coll;
    /// What can be picked of this map (null: nothing), what is on it now, and how often that changed.
    std::shared_ptr<const castlemist::world::MapChoices> choices;
    castlemist::world::MapShown shown;
    uint64_t shownStamp = 0;
    std::string startState;   ///< in words, in place of a normal day: the window before had it, or GW2_MAPWIN_STATE
    std::unique_ptr<MapWinTravel> walker;
    MapWinMounts mounts;
    std::shared_ptr<const castlemist::world::TravelKit> kit;   ///< what `mounts` read
    /// How the user wants to travel: also from the next Walk on, or once the mounts are read.
    castlemist::world::Ride ride = castlemist::world::Ride::Foot;
    castlemist::world::Ride rideShown = castlemist::world::Ride::Foot;   ///< on the button and in the keys line
    bool walkShown = false, bodyShown = false;
    std::unique_ptr<MapWinBody> body;   ///< who walks, from the first Walk on
    bool bodyThere = false;             ///< the camera is behind it
    bool moves[MW_MOVE_COUNT] = {}, tapped[MW_MOVE_COUNT] = {};   ///< down now; pressed since the last picture
    /// Every model the pool delivered (kept to re-add after a lost device).
    std::vector<castlemist::render::WorldModelLoad> models;
    /// The prop list's choice (mapwin_show_prop), painted green; -1: none.
    int pickModel = -1, pickProp = -1;
    /// The prop flown to before its model came in, and the camera then: once more when its size is known.
    int placeProp = -1;
    FlyState placeCamera{};
    std::vector<uint32_t> switched;   ///< the layout's decorations not as they were placed, the last one first
    size_t modelsArrived = 0;
    int workers = 0, workersDone = 0;
    /// The models not yet taken by the pool; re-sorted around the camera in tick().
    std::shared_ptr<MapWinModelQueue> queue;
    float reorderPos[3] = {0, 0, 0};
    Clock::time_point lastReorder{};
    /// UI-thread time of each add_models batch (ms), for the headless stats.
    std::vector<float> addMs;
    /// Texture fileIds already being decoded (model pool + terrain thread).
    std::shared_ptr<MapWinTextureClaims> claims;
    /// The props' particles: the models the pool found to have some (nothing more is done with them
    /// until Effects is first on), then the queue that readies them and what came back (kept to
    /// re-add after a lost device).
    std::vector<uint32_t> effectModels;
    std::shared_ptr<MapWinEffectQueue> effectQueue;
    std::vector<castlemist::render::WorldEffectLoad> effectLoads;
    bool weatherIn = false;      ///< the textures of rain, snow and mist came
    double effectsSeconds = 0;   ///< from the open to the last of them
    /// The full-size textures around the camera (run_sharp).
    std::shared_ptr<MapWinSharpQueue> sharpQueue;
    Clock::time_point sharpAt{};   ///< when they were last listed
    int terrainTexThreads = 0;   ///< still decoding: the ground's, and the one for the rest of the scene's
    double groundTexturedSeconds = 0;   ///< from the open to the last of them
    bool collDone = false;   ///< the collision build came back (index or error)
    /// The parsed dat the world came from (shared with the pools): the sky
    /// thread and the shader pool, which may start later, read it too.
    std::shared_ptr<Gw2Dat> dat;
    // Sky: baked once per map on its thread (mapwin_start_sky), kept to
    // re-upload after a lost device.
    castlemist::render::WorldSkyTime skyTime = castlemist::render::WorldSkyTime::Day;
    castlemist::render::PictureLook picture = castlemist::render::PictureLook::High;
    bool pictureChosen = false;   ///< by the user, now or in an earlier window: a slow card does not change it
    /// Which bake is shown: the approximate sky by default (gw2-sky.md amendment 2026-10-17).
    castlemist::render::WorldSkyKind skyKind = castlemist::render::WorldSkyKind::Approx;
    std::vector<castlemist::render::WorldSkyImage> sky;        ///< proven-only bake
    std::vector<std::string> skyWarnings;
    std::vector<castlemist::render::WorldSkyImage> skyApprox;  ///< approximate bake
    std::vector<std::string> skyApproxWarnings;
    std::shared_ptr<const castlemist::render::WorldSkyLive> skyLive;   ///< what moves over skyApprox
    bool skyStarted = false, skyDone = false;
    double skySeconds = 0;
    float skyUploadMs = 0;
    // Shader shading: the pool that traces game materials starts the first
    // time Shader is selected; what it delivered is kept for a lost device.
    std::shared_ptr<MapWinModelQueue> shaderQueue;
    float shaderReorderPos[3] = {0, 0, 0};
    int shaderWorkers = 0, shaderWorkersDone = 0;
    bool shaderStarted = false;
    size_t shaderArrived = 0;
    std::vector<castlemist::render::WorldGameLoad> gameLoads;
    /// In-game terrain: the AMAT traces, started once In-game is selected, kept for a lost device.
    bool terrainGameStarted = false, terrainGameDone = false;
    std::vector<castlemist::render::WorldTerrainGameLoad> terrainLoads;
    std::vector<castlemist::render::WorldWaterGameLoad> waterLoads;   ///< the same thread's water material
    /// UI-thread ms of each shader batch (add_textures + add_game_materials).
    std::vector<float> shaderAddMs;
    /// The slowest render() (CPU, WorldViewStats::ms) since the window opened.
    float renderMsMax = 0;
    // Foliage (spec D6): until it is chosen it follows the look (mapwin_foliage_from_pref);
    // the grid is built on the world worker and handed to set_world, whose UI-thread time is kept.
    bool foliageChosen = false;
    bool foliageOn = true;
    castlemist::render::FoliageShow foliageShow = castlemist::render::FoliageShow::Colliders;
    float setWorldMs = 0;
    double foliageGridSeconds = 0;

    FlyState fly;
    float fovY = 1.15f, farDist = 40000;
    float ownFovY = 0;   ///< fovY from before Follow me took the game's; 0 while it has not
    bool walking = false;
    float walkFast = kWalkFast;
    WalkEye walkEye;            ///< the eye of the walker
    WalkShake shake;            ///< of its view
    bool gameView = false;      ///< walking with the game's field of view (the last choice is kept)
    bool keys[8] = {};
    bool dirty = true;
    double clock = 0;           /// the material clock (seconds); accumulates only while Motion is on
    bool warningsFinal = false; /// the warnings panel was refreshed after the last model

    bool rdrag = false, lpress = false;
    POINT last{}, ldown{};

    Clock::time_point opened = Clock::now(), lastTick = Clock::now();
    double choicesSeconds = 0;
    double worldSeconds = 0, collSeconds = 0, modelsSeconds = 0;
    double groundSeconds = 0;   ///< from the open to the first frame with the ground in it
    std::wstring stage = L"Loading map...";
    std::wstring message;
    Clock::time_point messageUntil{};
    std::string error;

    std::optional<MapWinHeadless> headless;
    bool captured = false;
};

MapWin* g_mw = nullptr;

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

castlemist::render::WorldCamera camera(const MapWin& m) {
    castlemist::render::WorldCamera c;
    for (int k = 0; k < 3; ++k) {
        c.pos[k] = m.fly.pos[k];
        c.fwd[k] = m.fly.fwd[k];
        c.up[k] = m.fly.up[k];
    }
    c.fovY = m.fovY;
    c.farDist = m.farDist;
    return c;
}

/// The camera the picture is drawn with: camera(), and the game's field of view if that is chosen for walking.
castlemist::render::WorldCamera shown_camera(const MapWin& m) {
    castlemist::render::WorldCamera c = camera(m);
    if (m.walking && m.gameView) c.fovY = kGameView;
    if (const auto by = m.shake.eye(); m.walking && (by[0] != 0 || by[1] != 0)) {
        const float along = std::max(std::hypot(c.fwd[0], c.fwd[1]), 1e-4f);
        c.pos[0] += -c.fwd[1] / along * by[0], c.pos[1] += c.fwd[0] / along * by[0];   // to the side
        c.pos[2] -= by[1];
    }
    return c;
}

void end_flight(MapWin& m, bool walk);

void set_camera(MapWin& m, castlemist::render::WorldCamera c) {
    if (m.flight.on()) {   // somewhere else: with the view angle from before the flight
        end_flight(m, false);
        c.fovY = m.fovY;
    }
    for (int k = 0; k < 3; ++k) {
        m.fly.pos[k] = c.pos[k];
        m.fly.fwd[k] = c.fwd[k];
        m.fly.up[k] = c.up[k];
    }
    m.fovY = c.fovY;
    m.farDist = c.farDist;
    renormalize(m.fly);
    m.dirty = true;
}

void flash(MapWin& m, const std::wstring& msg, int seconds = 6) {
    m.message = msg;
    m.messageUntil = Clock::now() + std::chrono::seconds(seconds);
}

size_t models_total(const MapWin& m) { return m.scene ? m.scene->models.size() : 0; }

/// Places the toolbar, surface, warnings panel and status line.
void layout(MapWin& m) {
    RECT rc;
    GetClientRect(m.wnd, &rc);
    const int W = rc.right, H = rc.bottom;
    if (m.bare) {
        // Every control stays (the shell drives them and reads them), without room.
        for (HWND c : {m.bWalk, m.bFly, m.bGameView, m.bTravel, m.bWho, m.bTerrain, m.bProps, m.bColl, m.bWater, m.bFoliage, m.bMaterials, m.bShader,
                       m.bInGame, m.bFog, m.bFilter, m.bPicture, m.bShadows, m.bMotion, m.bWind, m.bSky, m.bSkyApprox, m.bEvent, m.bReset, m.bWarn, m.bEffects, m.bSounds, m.bEcho, m.bWalls, m.bStates, m.bMarkers, m.bMarkerKinds, m.bFollow, m.bFollowHow, m.help,
                       m.bHome, m.bHomeOpen, m.bHomeFrame, m.bHomeOff, m.homeText, m.status, m.warnEdit})
            if (c) MoveWindow(c, 0, 0, 0, 0, FALSE);
        MoveWindow(m.surface, 0, 0, std::max(1, W), std::max(1, H), TRUE);
        return;
    }
    // The toolbar: from left to right, on to another row where the window ends.
    int x = 6, row = 0;
    for (HWND c : {m.bWalk, m.bFly, m.bGameView, m.bTravel, m.bWho, m.bTerrain, m.bProps, m.bColl, m.bWater, m.bFoliage, m.bHome, m.bEffects, m.bSounds, m.bEcho, m.bWalls, m.bStates, m.bMarkers, m.bMarkerKinds, m.bFollow, m.bFollowHow, m.bMaterials,
                   m.bShader, m.bInGame, m.bFog, m.bFilter, m.bPicture, m.bShadows, m.bMotion, m.bWind, m.bSky, m.bSkyApprox, m.bEvent, m.bReset, m.bWarn, m.bHomeOpen, m.bHomeFrame,
                   m.bHomeOff}) {
        if (!c) continue;
        RECT b;
        GetWindowRect(c, &b);
        const int w = b.right - b.left, h = b.bottom - b.top;
        if (x > 6 && x + w > W) { x = 6; ++row; }
        MoveWindow(c, x, 5 + row * kToolbarRowH, w, h, TRUE);
        x += w + (c == m.bWho || c == m.bFollowHow || c == m.bEvent || c == m.bWarn || c == m.bHomeOff ? 16 : 4);
    }
    MoveWindow(m.help, x, 10 + row * kToolbarRowH, std::max(1, W - x), 16, TRUE);
    m.toolbarH = kToolbarH + row * kToolbarRowH;
    const bool warn = SendMessageW(m.bWarn, BM_GETCHECK, 0, 0) == BST_CHECKED;
    const int surfH = std::max(1, H - m.toolbarH - kStatusH);
    const int warnW = warn ? std::min(kWarnW, W / 2) : 0;
    MoveWindow(m.surface, 0, m.toolbarH, std::max(1, W - warnW), surfH, TRUE);
    MoveWindow(m.warnEdit, W - warnW, m.toolbarH, warnW, surfH, TRUE);
    ShowWindow(m.warnEdit, warn ? SW_SHOW : SW_HIDE);
    MoveWindow(m.status, 6, H - kStatusH + 3, std::max(1, W - 12), kStatusH - 4, TRUE);
}

/// The button and the keys line, when the way to travel is another one than they say.
void show_ride(MapWin& m) {
    const auto ride = m.walker ? m.walker->traveler().riding() : castlemist::world::Ride::Foot;
    if (ride == m.rideShown && m.walking == m.walkShown && m.bodyThere == m.bodyShown) return;
    m.rideShown = ride;
    m.walkShown = m.walking;
    m.bodyShown = m.bodyThere;
    SetWindowTextW(m.bTravel, ride_label(ride).c_str());
    SetWindowTextW(m.help, m.walking ? travel_keys_line(ride, m.bodyThere).c_str() : kFlyKeys);
}

/// Gets on the mount the user wants, or off. Says why when that can't be.
void get_on(MapWin& m, castlemist::world::Ride ride) {
    using castlemist::world::Ride;
    m.ride = ride;
    if (!m.walking || !m.walker) return;
    if (ride != Ride::Foot && !m.kit) {
        flash(m, m.mounts.reading() ? ride_label(ride) + L": the mounts are still loading." : L"Mounts: this archive has none.");
        return;
    }
    if (!m.walker->traveler().ride(ride)) {
        flash(m, ride == Ride::Skiff ? L"Skiff: it needs water. Swim, then press 0 again." : ride_label(ride) + L": this archive does not have it.");
        m.ride = m.walker->traveler().riding();
    }
    show_ride(m);
    m.dirty = true;
}

void sync_mode_buttons(MapWin& m) {
    SendMessageW(m.bWalk, BM_SETCHECK, m.walking ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(m.bFly, BM_SETCHECK, m.walking ? BST_UNCHECKED : BST_CHECKED, 0);
    EnableWindow(m.bGameView, m.walking);
    EnableWindow(m.bTravel, m.walking);
    EnableWindow(m.bWho, m.walking);
    show_ride(m);
}

/// Ends the flight under way: the camera is back where it was. @p walk: and so is the walker.
void end_flight(MapWin& m, bool walk) {
    if (!m.flight.on()) return;
    const MapWinFlight::Before was = m.flight.stop();
    m.fly = was.fly;
    m.fovY = was.fovY;
    m.walking = walk && was.walking;
    sync_mode_buttons(m);
    m.view.set_curtain({});
    if (m.flightHidLive) m.view.live_signs().show(true);
    if (m.flightHidTools) m.view.tool_signs().show(true);
    m.flightHidLive = m.flightHidTools = false;
    if (m.pickModel >= 0) m.view.set_highlight(m.pickModel, m.pickProp);
    m.dirty = true;
}

void enter_fly(MapWin& m) {
    end_flight(m, false);
    m.walking = false;
    sync_mode_buttons(m);
    m.dirty = true;
}

constexpr wchar_t kCameraPref[] = L"MapWindowCamera";

/// The camera of the picture: behind the body when one is on show, else the walker's own eye.
void walk_eye(MapWin& m, const castlemist::world::TravelNow& now, const castlemist::world::WalkResult& r, float dt) {
    const bool there = m.body && m.body->ready();
    if (there) {
        castlemist::world::FollowCamera& c = m.walker->behind();
        if (!m.bodyThere) c.start(castlemist::world::FollowCamera::kFirstPerson);
        castlemist::world::FollowBody b;
        b.ride = now.ride;
        std::copy(now.feet, now.feet + 3, b.feet);
        b.height = m.walker->traveler().walker().height();
        b.landed = r.landed;
        b.moved = r.recovered;
        c.step(b, m.fly.fwd, dt);
        std::copy(c.eye(), c.eye() + 3, m.fly.pos);
    } else {
        std::copy(m.walkEye.at, m.walkEye.at + 3, m.fly.pos);
    }
    m.bodyThere = there;
}

/// Loads the walker's body and shows it, every tick; nobody's (or in Fly) is no work at all.
void run_body(MapWin& m) {
    if (!m.viewOk || !m.walker || !m.dat) return;
    if (m.walking && !m.body) {
        WalkWho who{WalkWho::Kind::Nobody, 2, 0, {}};
        if (m.headless) ride_picks_of_this_run();
        if (!m.headless) who = first_walk_who(saved_looks());
        else if (const auto asked = walk_who_from(widen(castlemist::core::env::text("GW2_MAPWIN_WHO")))) who = *asked;
        m.body = std::make_unique<MapWinBody>(m.dat, m.archive, m.gen);
        m.body->choose(who, m.view);
        SetWindowTextW(m.bWho, walk_who_label(who).c_str());
    }
    if (!m.body) return;
    const castlemist::world::Traveler& t = m.walker->traveler();
    if (m.body->tick(m.view, m.walking ? t.riding() : castlemist::world::Ride::Foot)) m.dirty = true;
    const float shows = m.walking && m.bodyThere ? m.walker->behind().body_shows() : 0.0f;
    m.body->show(m.view, t, shows);
    if (shows > 0) m.dirty = true;
    if (m.scene && m.coll) {
        const bool seen = IsWindowVisible(m.wnd) && !IsIconic(GetAncestor(m.wnd, GA_ROOT));
        m.body->hear(m.walking && m.bodyThere && seen && m.sounds && m.sounds->on(), t, {m.scene.get(), m.coll.get()}, m.fly.pos);
    }
}

void enter_walk(MapWin& m) {
    end_flight(m, false);
    if (m.walking && m.bodyThere) return sync_mode_buttons(m);   // the camera is not where it stands
    if (!m.coll || m.coll->empty()) {
        flash(m, m.coll ? L"Walk: this map has no collision." : L"Walk: collision is still building.");
        enter_fly(m);
        return;
    }
    if (!m.walker) {
        m.walker = std::make_unique<MapWinTravel>(m.coll, m.scene.get());
        if (!m.headless)
            if (const auto away = mapwin_camera_from_pref(read_ui_pref_dword(kCameraPref))) m.walker->behind().set_distance(*away);
        m.walker->traveler().equip(m.kit);
    }
    if (!m.walker->traveler().stand(m.fly.pos)) {
        flash(m, L"Walk: no ground under the camera; fly over the map first.");
        enter_fly(m);
        return;
    }
    // Over water: on the water, not on the ground below it.
    float feet[3];
    m.walker->traveler().walker().feet(feet);
    if (const float over = m.walker->traveler().walker().depth() - castlemist::world::kFloatsHigh; over > 0 && m.fly.pos[2] < feet[2] - over) {
        feet[2] -= over;
        m.walker->traveler().hang(feet);
    }
    if (!m.headless) m.mounts.want(m.dat, m.archive, m.gen);
    if (m.kit && !m.walker->traveler().ride(m.ride)) m.ride = castlemist::world::Ride::Foot;
    const castlemist::world::TravelNow now = m.walker->traveler().now();
    m.walkEye.start(now.feet, travel_eye_height(now.ride));
    std::copy(m.walkEye.at, m.walkEye.at + 3, m.fly.pos);
    level_roll(m.fly);   // stand up straight: a rolled fly camera keeps its heading
    if (m.body && m.body->ready()) {
        m.body->restart();
        m.body->step(m.walker->traveler(), {}, 0, {m.scene.get(), m.coll.get()});
        m.walker->behind().start();
        m.bodyThere = true;
        walk_eye(m, now, {}, 0);
    }
    m.walking = true;
    sync_mode_buttons(m);
    m.dirty = true;
}

/// The archive's mounts, once they are read; gets on the one that was asked for meanwhile.
void take_mounts(MapWin& m) {
    if (m.kit) return;
    m.kit = m.mounts.take();
    if (!m.kit || !m.walker) return;
    m.walker->traveler().equip(m.kit);
    if (m.ride != castlemist::world::Ride::Foot) get_on(m, m.ride);
}

/// The walker and its eye, @p dt seconds on with the keys that are down.
castlemist::world::WalkResult walk_on(MapWin& m, float dt) {
    castlemist::world::Traveler& t = m.walker->traveler();
    const castlemist::world::Ride before = t.riding();
    bool moves[MW_MOVE_COUNT];
    for (int k = 0; k < MW_MOVE_COUNT; ++k) moves[k] = std::exchange(m.tapped[k], false) || m.moves[k];
    const castlemist::world::TravelInput in = travel_input(m.fly, m.keys, moves, m.walkFast);
    const castlemist::world::WalkResult r = t.step(in, dt);
    const castlemist::world::TravelNow now = t.now();
    if (now.ride != before) m.ride = now.ride;   // deep water: it got off by itself
    const float eyes = travel_eye_height(now.ride);
    if (r.recovered) m.walkEye.start(now.feet, eyes);
    else m.walkEye.step(now.feet, eyes, r.landed, dt);
    if (m.body) {
        if (r.recovered) m.body->restart();
        m.body->step(t, in, dt, {m.scene.get(), m.coll.get()});
    }
    walk_eye(m, now, r, dt);
    show_ride(m);
    return r;
}

void render_now(MapWin& m);
void run_sharp(MapWin& m, bool now = false);

/// Picture @p n of a run that takes several: <shot>-<n>, with all that is in view as sharp as it gets.
bool step_picture(MapWin& m, int n) {
    if (castlemist::render::world_shading_uses_game(m.view.shading())) m.view.prepare_shader(shown_camera(m), 0);
    render_now(m);
    const auto from = Clock::now();
    do {
        run_sharp(m, true);
        Sleep(5);
    } while (m.sharpQueue && !m.sharpQueue->idle() && Clock::now() - from < std::chrono::seconds(20));
    render_now(m);
    std::string path = m.headless->shotPath;
    const size_t dot = path.rfind('.');
    path.insert(dot == std::string::npos ? path.size() : dot, "-" + std::to_string(n));
    return m.view.save_screenshot(path.c_str());
}

/// GW2_MAPWIN_STEPS (walk_steps): the walker does them, and takes a picture where they say so, beside the shot:
/// <shot>-1 and on, with what it did in <shot>.txt.
void walk_steps_shot(MapWin& m, const std::vector<WalkStep>& steps) {
    enter_walk(m);
    if (!m.walking) return;
    const auto settle = [&] {   // what the body and its mount still load
        const auto from = Clock::now();
        do {
            run_body(m);
            Sleep(2);
        } while (m.body && m.body->loading() && Clock::now() - from < std::chrono::seconds(180));
        run_body(m);
    };
    m.mounts.want(m.dat, m.archive, m.gen);
    for (int i = 0; !m.kit && m.mounts.reading() && i < 60000; ++i) Sleep(2);
    take_mounts(m);
    settle();
    std::ofstream log(m.headless->shotPath + ".txt");
    const auto say = [&log](const char* how, const auto&... what) {
        char line[512];
        std::snprintf(line, sizeof line, how, what...);
        log << line;
    };
    int shots = 0;
    float worst = 0;   // the farthest the eye went between two pictures, against what the feet did
    const auto on = [&] {
        const float eye[3] = {m.fly.pos[0], m.fly.pos[1], m.fly.pos[2]};
        float was[3];
        const auto& feet = m.walker->traveler();
        std::copy(feet.now().feet, feet.now().feet + 3, was);
        if (walk_on(m, 1.0f / 60.0f).gaveUp) return enter_fly(m);
        const castlemist::world::TravelNow now = feet.now();
        worst = std::max(worst, std::hypot(m.fly.pos[0] - eye[0], m.fly.pos[1] - eye[1], m.fly.pos[2] - eye[2]) -
                                    std::hypot(now.feet[0] - was[0], now.feet[1] - was[1], now.feet[2] - was[2]));
    };
    for (const WalkStep& s : steps) {
        if (!m.walking) break;
        switch (s.kind) {
        case WalkStep::Keys: {
            std::copy(std::begin(s.keys), std::end(s.keys), m.keys);
            std::copy(std::begin(s.moves), std::end(s.moves), m.moves);
            for (float t = 0; m.walking && t < s.v[0]; t += 1.0f / 60.0f) on();
            std::fill(std::begin(m.keys), std::end(m.keys), false);
            std::fill(std::begin(m.moves), std::end(m.moves), false);
            break;
        }
        case WalkStep::Ride:
            get_on(m, static_cast<castlemist::world::Ride>(static_cast<int>(s.v[0])));
            on();   // on it from the next step on
            settle();
            break;
        case WalkStep::Turn: walk_mouse(m.fly, s.v[0] / (57.29578f * kWalkLookSens), 0); break;
        case WalkStep::Look: walk_mouse(m.fly, 0, s.v[0] / (57.29578f * kWalkLookSens)); break;
        case WalkStep::Away: m.walker->behind().set_distance(s.v[0]); break;
        case WalkStep::Skin: {
            RidePick pick;
            pick.file = static_cast<uint32_t>(std::max(s.v[1], 0.0f));
            for (RideDye& d : pick.dyes) d.color = static_cast<uint32_t>(std::max(s.v[2], 0.0f));
            keep_ride_pick(static_cast<size_t>(s.v[0]), pick);
            settle();
            break;
        }
        case WalkStep::Go:
            m.walker->traveler().hang(s.v);
            m.walker->behind().start();
            if (m.body) m.body->restart();
            break;
        case WalkStep::Shot: {
            run_body(m);
            const bool ok = step_picture(m, ++shots);
            const castlemist::world::TravelNow now = m.walker->traveler().now();
            say("mapwin step %d: %s, %s, %s, %s, feet %.0f %.0f %.0f, eye %.0f away, jump %.1f, %s%s\n", shots, castlemist::world::ride_name(now.ride),
                        castlemist::world::doing_name(now.doing), m.body ? m.body->plays().c_str() : "", m.body ? m.body->stands().c_str() : "", now.feet[0], now.feet[1], now.feet[2],
                        m.walker->behind().distance(), worst, ok ? "saved" : "not saved", m.body ? (" " + wide_to_utf8(m.body->note())).c_str() : "");
            worst = 0;
            break;
        }
        case WalkStep::Bench: {   // with the body and without it, in turns
            std::vector<castlemist::render::WorldViewBench> with, without;
            for (int k = 0; k < 3; ++k)
                for (const bool shown : {true, false}) {
                    m.body->show(m.view, m.walker->traveler(), shown ? 1.0f : 0.0f);
                    castlemist::render::WorldViewBench b;
                    m.view.bench(shown_camera(m), static_cast<int>(s.v[0]), b);
                    (shown ? with : without).push_back(b);
                }
            for (size_t k = 0; k < with.size(); ++k)
                say("mapwin body cost %zu: gpu %.2f with, %.2f without; cpu %.2f with, %.2f without\n", k, with[k].gpuMedian, without[k].gpuMedian, with[k].cpuMedian, without[k].cpuMedian);
            break;
        }
        }
    }
}

/// GW2_MAPWIN_WALK=<seconds>: the shot is taken by a walker, who stood up under its camera and ran that long.
void walk_shot(MapWin& m) {
    if (const std::vector<WalkStep> steps = walk_steps(castlemist::core::env::text("GW2_MAPWIN_STEPS")); !steps.empty()) return walk_steps_shot(m, steps);
    const float seconds = std::min(castlemist::core::env::real("GW2_MAPWIN_WALK", -1.0f, -2.0f), 600.0f);
    if (seconds < 0) return;
    enter_walk(m);
    m.keys[MW_FWD] = true;
    for (float t = 0; m.walking && t < seconds; t += 1.0f / 60.0f)
        if (walk_on(m, 1.0f / 60.0f).gaveUp) enter_fly(m);
    m.keys[MW_FWD] = false;
    std::printf("mapwin walk: %s, eye %.0f %.0f %.0f\n", m.walking ? "on foot" : "no ground", m.fly.pos[0], m.fly.pos[1], m.fly.pos[2]);
}

/// GW2_MAPWIN_GLIDE=<seconds>: a glider opens where the camera is and leans back that long; its height is printed.
void glide_shot(MapWin& m) {
    const float seconds = std::min(castlemist::core::env::real("GW2_MAPWIN_GLIDE", -1.0f, -2.0f), 600.0f);
    if (seconds < 0) return;
    float from[3];
    std::copy(m.fly.pos, m.fly.pos + 3, from);
    enter_walk(m);
    if (!m.walking) return;
    m.walker->traveler().hang(from);
    m.tapped[MW_JUMP] = m.keys[MW_BACK] = true;
    constexpr int kFps = 50;
    for (int i = 0; m.walking && i <= static_cast<int>(seconds * kFps); ++i) {
        const castlemist::world::TravelNow now = m.walker->traveler().now();
        if (i % (kFps / 2) == 0)
            std::printf("mapwin glide: %.1f s, height %.0f, up %.0f, %s\n", static_cast<double>(i) / kFps, -now.feet[2], now.up, castlemist::world::doing_name(now.doing));
        if (walk_on(m, 1.0f / kFps).gaveUp) enter_fly(m);
    }
    m.keys[MW_BACK] = false;
}

/// A start point the Game Content Portal viewer asked for (mapwin_look_at). It belongs
/// to one open: the window that open makes claims it, and it goes with that window.
/// Any other open drops it, as does closing the window before its world loads.
MapLookAt g_look_at;

/// The ground at (p[0], p[1]) that is nearest to height p[2]: the terrain, a floor or a roof.
float ground_near(const MapWin& m, const float p[3]) {
    if (!m.scene) return p[2];
    bool on = false;
    const float land = castlemist::world::terrain_height_at(m.scene->terrain, p[0], p[1], &on);
    float best = on && std::isfinite(land) ? land : p[2], off = on && std::isfinite(land) ? std::fabs(land - p[2]) : 1e30f;
    if (!m.coll) return best;
    constexpr float kAbove = 20000, kReach = 40000;   // up is -Z
    const float down[3] = {0, 0, 1};
    float from[3] = {p[0], p[1], p[2] - kAbove};
    for (int i = 0; i < 32; ++i) {
        const auto hit = m.coll->raycast(from, down, p[2] + kReach - from[2]);
        if (!hit) break;
        const float z = from[2] + hit->t;
        if (std::fabs(z - p[2]) < off) best = z, off = std::fabs(z - p[2]);
        from[2] = z + 8;   // on under it
    }
    return best;
}

void look_at(MapWin& m, const float at[3], float radius, bool settle = false) {
    if (!MapLookAt::finite(at, radius)) return;
    const float p[3] = {at[0], at[1], settle ? ground_near(m, at) : at[2]};
    if (m.scene && m.scene->hasBounds) {
        const float* b = m.scene->bounds;
        if (p[0] < b[0] || p[0] > b[2] || p[1] < b[1] || p[1] > b[3]) {
            // A content object can name a small placeholder map: the spot is not on it.
            wchar_t buf[200];
            swprintf(buf, 200, L"That start point (%.0f, %.0f) lies outside map %u: the spot is not available here", p[0],
                     p[1], m.mapFileId);
            flash(m, buf, 10);
            return;
        }
    }
    castlemist::render::WorldCamera c = camera(m);
    const float d = std::clamp(radius * 3.0f, 800.0f, 20000.0f);
    // From the south and above (up is -Z), looking down onto the point.
    const float eye[3] = {p[0], p[1] - d, p[2] - d * 0.7f};
    float f[3] = {p[0] - eye[0], p[1] - eye[1], p[2] - eye[2]};
    const float len = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    for (int k = 0; k < 3; ++k) {
        c.pos[k] = eye[k];
        c.fwd[k] = len > 0 ? f[k] / len : (k == 1 ? 1.0f : 0.0f);
    }
    c.up[0] = 0, c.up[1] = 0, c.up[2] = -1;
    if (m.walking) {
        m.walking = false;
        sync_mode_buttons(m);
    }
    set_camera(m, c);
    m.fly.speed = std::clamp(d / 4.0f, 1.0f, 200000.0f);
    wchar_t buf[160];
    swprintf(buf, 160, L"Looking at %.0f, %.0f, %.0f (a start point)", p[0], p[1], p[2]);
    flash(m, buf, 8);
}

bool models_finished(const MapWin& m) {
    return m.scene && (m.modelsArrived >= models_total(m) || (m.workers > 0 && m.workersDone >= m.workers));
}

/// The Sounds button, every frame: what the map has is read when it is first on (it takes all the
/// content packs), and when that is nothing the button is greyed and the status line says why.
void run_sounds(MapWin& m) {
    if (!m.sounds) return;
    const bool checked = SendMessageW(m.bSounds, BM_GETCHECK, 0, 0) == BST_CHECKED;
    if (m.scene && checked) m.sounds->read(m.scene, m.dat);
    const MapWinSoundState state = m.sounds->state();
    const bool can = mapwin_sound_enabled(state);
    if (can != (IsWindowEnabled(m.bSounds) != FALSE)) {
        EnableWindow(m.bSounds, can ? TRUE : FALSE);
        if (!can) flash(m, mapwin_sound_tip(state) + L".", 10);
    }
    m.sounds->set_on(can && checked);
    for (const HWND b : {m.bEcho, m.bWalls})
        if ((can && checked) != (IsWindowEnabled(b) != FALSE)) EnableWindow(b, can && checked);
    m.sounds->set_walls(SendMessageW(m.bWalls, BM_GETCHECK, 0, 0) == BST_CHECKED);
    m.sounds->set_echo(SendMessageW(m.bEcho, BM_GETCHECK, 0, 0) == BST_CHECKED, m.coll);
    MapWinEar ear;
    for (int k = 0; k < 3; ++k) ear.pos[k] = m.fly.pos[k];
    fly_right(m.fly, ear.right);
    for (int k = 0; k < 3; ++k) ear.ahead[k] = m.fly.fwd[k];
    ear.night = m.skyTime == castlemist::render::WorldSkyTime::Night;
    ear.hidden = !IsWindowVisible(m.wnd) || IsIconic(GetAncestor(m.wnd, GA_ROOT));
    std::vector<MapWinSwitched> switched;
    if (m.viewOk && m.sounds->on())
        for (const uint32_t prop : m.switched) {
            const auto c = m.view.prop_clip(prop);
            switched.push_back({prop, m.view.prop_shows(prop).state, c.clip, c.seconds, c.duration});
        }
    m.sounds->tick(ear, switched);
}

/// The Effects button, every frame: greyed once every model is in, none has particles and there is no light, rain, snow or mist; first on, it
/// starts the threads that ready them. Off, nothing of this is loaded, stepped or drawn.
bool no_effects(const MapWin& m) { return m.effectModels.empty() && m.view.stats().lights == 0 && m.view.stats().weather == 0 && models_finished(m); }

void run_effects(MapWin& m) {
    if (!m.viewOk) return;
    const bool can = !no_effects(m);
    if (can != (IsWindowEnabled(m.bEffects) != FALSE)) EnableWindow(m.bEffects, can ? TRUE : FALSE);
    const bool on = can && SendMessageW(m.bEffects, BM_GETCHECK, 0, 0) == BST_CHECKED;
    if (on != m.view.effects()) {
        m.view.set_effects(on);
        if (m.effectQueue) m.effectQueue->pause(!on);
        m.dirty = true;
    }
    if (!on) return;
    if (!m.effectQueue && (!m.effectModels.empty() || m.view.stats().weather > 0) && m.dat) {
        m.effectQueue = std::make_shared<MapWinEffectQueue>(m.scene);
        if (m.choices)
            for (const auto& [model, clips] : castlemist::world::state_clips(*m.scene, *m.choices)) m.effectQueue->told.insert(model);
        m.effectQueue->look(m.fly.pos);
        for (uint32_t mi : m.effectModels) m.effectQueue->add(mi);
        mapwin_start_effects(m.wnd, m.gen, m.dat, m.effectQueue, m.claims);
    }
    if (m.effectQueue && m.effectLoads.size() < m.effectModels.size()) m.effectQueue->look(m.fly.pos);
}

/// The Markers button, every frame.
void run_markers(MapWin& m) {
    if (!m.viewOk || !m.markers) return;
    const bool on = SendMessageW(m.bMarkers, BM_GETCHECK, 0, 0) == BST_CHECKED && !m.flight.on();
    const float scale = m.headless ? 1.0f : static_cast<float>(GetDpiForWindow(m.surface)) / 96.0f;
    if (m.markers->tick(m.view.markers(), on, m.scene, m.dat, m.fly.pos, scale)) m.dirty = true;
    const MapWinMarkerState state = m.markers->state();
    const bool can = state != MapWinMarkerState::None && state != MapWinMarkerState::Failed;
    if (can == (IsWindowEnabled(m.bMarkers) != FALSE)) return;
    EnableWindow(m.bMarkers, can ? TRUE : FALSE);
    if (!can && (m.markersPressed || state == MapWinMarkerState::Failed)) flash(m, mapwin_marker_tip(state) + L".", 10);
}

MapWinTools::Frame tools_frame(MapWin& m) {
    MapWinTools::Frame f;
    f.view = &m.view;
    f.scene = m.scene.get();
    f.coll = m.coll.get();
    f.cam = shown_camera(m);
    f.shown = m.choices ? &m.shown : nullptr;
    f.shown_stamp = m.shownStamp;
    f.scale = m.headless ? 1.0f : static_cast<float>(GetDpiForWindow(m.surface)) / 96.0f;
    return f;
}

/// The tools, every frame.
void run_tools(MapWin& m) {
    if (m.viewOk && m.scene && m.tools.tick(tools_frame(m))) m.dirty = true;
}

MapWinPaths::Frame paths_frame(MapWin& m, float seconds) {
    MapWinPaths::Frame f;
    f.view = &m.view;
    f.scene = m.scene;
    f.coll = m.coll;
    f.cam = shown_camera(m);
    RECT r{};
    GetClientRect(m.surface, &r);
    f.aspect = static_cast<float>(std::max(r.right, 1L)) / static_cast<float>(std::max(r.bottom, 1L));
    f.scale = m.headless ? 1.0f : static_cast<float>(GetDpiForWindow(m.surface)) / 96.0f;
    f.seconds = seconds;
    f.shown_stamp = m.shownStamp;
    f.sounds = m.sounds && m.sounds->on() && IsWindowVisible(m.wnd) && !IsIconic(GetAncestor(m.wnd, GA_ROOT));
    f.flight = m.flight.on();
    return f;
}

/// The creatures on their paths, every frame; they stand still with Motion off.
void run_paths(MapWin& m, float dt) {
    if (!m.paths || !m.viewOk || !m.scene) return;
    if (m.paths->tick(paths_frame(m, SendMessageW(m.bMotion, BM_GETCHECK, 0, 0) == BST_CHECKED ? dt : 0.0f))) m.dirty = true;
}

/// GW2_MAPWIN_PATHS: the creatures walk, and a picture is taken where it says so, beside the shot: <shot>-1 and on.
std::string paths_shot(MapWin& m) {
    const std::string text = castlemist::core::env::text("GW2_MAPWIN_PATHS");
    MapWinPaths* paths = text.empty() ? nullptr : mapwin_paths();
    if (!paths) return {};
    for (const PathStepAsked& a : path_steps(text)) {
        const int at = paths->add(a.who);
        paths->set_run(at, a.run);
        paths->set_round(at, a.round);
        paths->set_points(at, a.points);
    }
    const auto from = Clock::now();
    do {
        paths->tick(paths_frame(m, 0));
        Sleep(2);
    } while (paths->loading() && Clock::now() - from < std::chrono::seconds(300));
    std::string said, word;
    std::istringstream in(text);
    float gone = 0;
    int shots = 0;
    while (in >> word) {
        while (!word.empty() && word.back() == ';') word.pop_back();
        const float n = word.find(':') == std::string::npos ? 0.0f : std::clamp(std::strtof(word.c_str() + word.find(':') + 1, nullptr), 0.0f, 600.0f);
        if (word == "lines") paths->show_lines(true);
        if (word.starts_with("at:")) {
            paths->pass(n - gone);
            gone = std::max(gone, n);
            paths->tick(paths_frame(m, 0));
            said += "after " + word.substr(3) + " s\n" + paths->report() + (step_picture(m, ++shots) ? "" : "not saved\n");
        }
        if (word.starts_with("bench:")) {   // with them and without, in turns
            for (int k = 0; k < 9; ++k) {
                castlemist::render::WorldViewBench with, without;
                for (const bool shown : {k % 2 == 0, k % 2 != 0}) {
                    paths->show(shown, paths_frame(m, 0));
                    m.view.bench(shown_camera(m), static_cast<int>(std::max(n, 1.0f)), shown ? with : without);
                }
                char line[200];
                std::snprintf(line, sizeof line, "paths cost %d: gpu %.2f with, %.2f without; cpu %.2f with, %.2f without\n", k, with.gpuMedian, without.gpuMedian,
                              with.cpuMedian, without.cpuMedian);
                said += line;
            }
            paths->show(true, paths_frame(m, 0));
            const auto t0 = Clock::now();
            for (int k = 0; k < 100; ++k) paths->tick(paths_frame(m, 1 / 60.0f));
            said += "a frame of them: " + std::to_string(std::chrono::duration<double, std::milli>(Clock::now() - t0).count() / 100) + " ms\n";
        }
        paths->show(true, paths_frame(m, 0));
    }
    return said;
}

/// The layer "What changed", every frame.
void run_changes(MapWin& m) {
    if (!m.viewOk || !m.scene) return;
    const float scale = m.headless ? 1.0f : static_cast<float>(GetDpiForWindow(m.surface)) / 96.0f;
    if (m.changes->tick({&m.view, m.scene, m.dat, g_app ? g_app->data_gw2.file_info.file_path : m.datPath, scale}, map_changes_env)) m.dirty = true;
}

/// GW2_MAPWIN_CHANGES=dat:<Gw2.dat>|map:<file id>|update, then ",<number>" to fly to that change of the list: the layer
/// "What changed" for the shot. What it found comes after the stats line.
std::string changes_shot(MapWin& m) {
    std::string want = castlemist::core::env::text("GW2_MAPWIN_CHANGES");
    if (want.empty()) return {};
    int go = -1;
    if (const size_t comma = want.rfind(','); comma != std::string::npos) go = std::atoi(want.c_str() + comma + 1), want.resize(comma);
    if (want.starts_with("dat:")) m.changes->pick(MapBefore{"", want.substr(4), 0});
    if (want.starts_with("map:")) m.changes->pick(MapBefore{"", "", static_cast<uint32_t>(std::strtoul(want.c_str() + 4, nullptr, 10))});
    m.changes->show(true);
    for (run_changes(m); m.changes->working(); run_changes(m)) Sleep(20);
    const castlemist::world::MapChanges* c = m.changes->changes();
    if (!c) return "changes: " + m.changes->note() + "\n";
    if (go >= 0 && static_cast<size_t>(go) < c->all.size()) {
        m.changes->choose(go);
        const auto& one = c->all[static_cast<size_t>(go)];
        mapwin_fly_to(one.at.data(), one.reach);
    }
    run_changes(m);
    return "changes: " + castlemist::world::changes_summary(*c) + "\n";
}

/// GW2_MAPWIN_COLLISION=plain|kinds[:<kind>]|walls, comma separated: the Collision layer for the shot, or the walls
/// you can not see. The kinds and their triangles come after the stats line.
std::string ground_shot(MapWin& m, int w, int h) {
    const std::string want = castlemist::core::env::text("GW2_MAPWIN_COLLISION");
    if (want.empty()) return {};
    m.tools.read(*m.scene);
    for (size_t at = 0; at <= want.size();) {
        const size_t end = std::min(want.find(',', at), want.size());
        const std::string one = want.substr(at, end - at);
        at = end + 1;
        if (one == "walls") m.tools.walls = true;
        else SendMessageW(m.bColl, BM_SETCHECK, BST_CHECKED, 0);
        if (one.compare(0, 5, "kinds") != 0) continue;
        m.tools.by_kind = true;
        m.tools.coloured = true;
        SendMessageW(m.bProps, BM_SETCHECK, BST_UNCHECKED, 0);   // as apply_layer_buttons does
        m.view.set_layer(WorldLayer::Props, false);
        const auto& kinds = m.tools.kinds().kinds;
        for (size_t k = 0; k < kinds.size(); ++k)
            if (one == "kinds:" + kinds[k].code) m.tools.only = static_cast<int>(k);
    }
    m.tools.watch = true;
    m.tools.pointer(w / 2, h / 2);   // says what is there
    m.tools.changed();
    m.view.set_layer(WorldLayer::Collision, SendMessageW(m.bColl, BM_GETCHECK, 0, 0) == BST_CHECKED);
    run_tools(m);
    std::string out = "ground walls=" + std::to_string(m.tools.unseen().walls) + "/" + std::to_string(m.tools.unseen().triangles);
    for (size_t k = 0; k < m.tools.counts().size(); ++k)
        if (m.tools.counts()[k]) out += " " + m.tools.kinds().kinds[k].code + "=" + std::to_string(m.tools.counts()[k]);
    return out + (m.tools.under().empty() ? "" : "\nmiddle: " + m.tools.under()) + "\n";
}

/// Lets the view read what shiny things mirror (WorldView::set_mirror_files).
void give_mirror_files(MapWin& m) {
    if (!m.dat || !m.viewOk) return;
    m.view.set_mirror_files([dat = m.dat](uint32_t file) {
        const MapWinLiveThread live;
        return castlemist::world::read_file_bytes(*dat, file).value_or(std::vector<uint8_t>{});
    });
}

/// The Shadows button, every frame.
void run_shadows(MapWin& m) {
    if (!m.viewOk || !m.shadows) return;
    const bool on = SendMessageW(m.bShadows, BM_GETCHECK, 0, 0) == BST_CHECKED;
    if (m.shadows->tick(m.view, on, m.scene, m.dat)) m.dirty = true;
    const MapWinShadowState state = m.shadows->state();
    const bool can = state != MapWinShadowState::None && state != MapWinShadowState::Failed;
    if (can == (IsWindowEnabled(m.bShadows) != FALSE)) return;
    EnableWindow(m.bShadows, can ? TRUE : FALSE);
    // Not for a map without the file: the button starts on, so every such map would say it.
    if (on && state == MapWinShadowState::Failed) flash(m, mapwin_shadow_tip(state) + L".", 10);
}

/// Full-size textures for what is near the camera: four times a second it lists the ones missing, and
/// every frame takes a few of those decoded. @p now lists them at once.
void run_sharp(MapWin& m, bool now) {
    if (!m.viewOk || !m.dat || !m.scene) return;
    if (m.sharpQueue)
        if (const auto got = m.sharpQueue->take(kMapWinBatchTextureBytes); !got.empty()) {
            m.view.add_sharp_textures(got);
            m.dirty = true;
        }
    if (!now && Clock::now() - m.sharpAt < std::chrono::milliseconds(250)) return;
    m.sharpAt = Clock::now();
    std::vector<uint32_t> ids = m.view.sharpen(m.fly.pos);
    std::erase_if(ids, [](uint32_t id) { return id >= kMapWinMadeTexture; });   // no file has them
    if (!m.sharpQueue) {
        if (ids.empty()) return;
        m.sharpQueue = std::make_shared<MapWinSharpQueue>();
        mapwin_start_sharp(m.gen, m.dat, m.sharpQueue);
    }
    m.sharpQueue->want(ids);
}

bool same_place(const FlyState& a, const FlyState& b) {
    for (int k = 0; k < 3; ++k)
        if (a.pos[k] != b.pos[k] || a.fwd[k] != b.fwd[k]) return false;
    return true;
}

void frame_map(MapWin& m) {
    if (!m.viewOk || (!m.scene && !m.ground)) return;
    float hint = 0;
    set_camera(m, m.view.frame_all(&hint));
    if (hint > 0) m.fly.speed = std::clamp(hint, 1.0f, 200000.0f);
    if (m.walking) enter_fly(m);
}

/// Something solid in the way from an eye to a point, for mapwin_prop_camera: how much of the way is open.
std::function<float(const float[3], const float[3], float)> open_way(const castlemist::world::CollisionIndex* coll) {
    return [coll](const float eye[3], const float centre[3], float reach) {
        if (!coll || coll->empty()) return 1.0f;
        const float dir[3] = {centre[0] - eye[0], centre[1] - eye[1], centre[2] - eye[2]};
        const auto hit = coll->raycast(eye, dir, reach);
        return hit && reach > 0 ? hit->t / reach : 1.0f;
    };
}

/// With My camera the view is as wide as the game's, and its own again after that.
void take_live_fov(MapWin& m) {
    const float before = m.fovY, game = m.live->fov();
    if (game > 0) {
        if (m.ownFovY <= 0) m.ownFovY = m.fovY;
        m.fovY = game;
    } else if (m.ownFovY > 0) {
        m.fovY = m.ownFovY;
        m.ownFovY = 0;
    }
    if (m.fovY != before) m.dirty = true;
}

/// The Follow me button, every frame, after the keys moved the view.
void run_live(MapWin& m) {
    if (!m.viewOk || !m.live || m.flight.on()) return;   // it waits for a flight to end
    if (SendMessageW(m.bFollow, BM_GETCHECK, 0, 0) != BST_CHECKED) {
        m.live->stop(m.view.live_signs());
        take_live_fov(m);
        return;
    }
    if (m.walking && m.live->follow() != MapWinFollow::Show) m.live->hand();
    MapWinLive::Frame f;
    f.now = std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
    f.ready = m.scene != nullptr;
    f.scale = m.headless ? 1.0f : static_cast<float>(GetDpiForWindow(m.surface)) / 96.0f;
    f.names = &shell::map_names();
    f.names_note = shell::map_names_status();
    f.any_map = m.headless.has_value() && f.names->empty();
    f.behind = [&m](const float centre[3], const float dir[3]) {
        castlemist::render::WorldCamera c = camera(m);
        std::copy_n(dir, 3, c.fwd);
        c = mapwin_prop_camera(c, centre, 220, open_way(m.coll.get()));
        FlyState to = m.fly;
        std::copy_n(c.pos, 3, to.pos);
        std::copy_n(c.fwd, 3, to.fwd);
        std::copy_n(c.up, 3, to.up);
        return to;
    };
    if (m.live->tick(m.view.live_signs(), m.fly, f)) m.dirty = true;
    take_live_fov(m);
}

/// The vista the World map window asked to fly, for the map it opens.
struct FlightAsk {
    uint32_t map_file = 0, vista = 0;
    uint64_t archive = 0;
};
FlightAsk g_flight_ask;

bool start_flight(MapWin& m, const castlemist::format::VistaFlight* f) {
    if (!m.viewOk || !m.scene || !m.dat) return false;
    if (!f || !f->file) {
        flash(m, L"No flight found for this vista.", 10);
        return false;
    }
    namespace ex = castlemist::extract;
    const auto bytes = castlemist::world::read_file_bytes(*m.dat, f->file);   // a few kilobytes
    const ex::CinematicView view = bytes ? ex::read_cinematic(*bytes) : ex::CinematicView{};
    const int scene = ex::cinematic_camera_sequence(view);
    // With everything in, only the new place's materials are waited for; a map that has just opened needs longer.
    if (!m.flight.start(ex::make_cinematic_play(view, scene), f->file, f->sure != castlemist::format::FlightSure::Sure,
                        flight_left_out(view, scene), {m.fly, m.fovY, m.walking}, models_finished(m) ? 3 : 25)) {
        flash(m, L"This vista's flight could not be read.", 10);
        return false;
    }
    m.walking = false;   // the walker stands where it is
    for (bool& k : m.keys) k = false;
    for (bool& k : m.moves) k = false;
    m.view.set_highlight(-1);
    m.flightHidLive = m.flightHidLive || m.view.live_signs().shown();
    m.view.live_signs().show(false);
    m.flightHidTools = m.flightHidTools || m.view.tool_signs().shown();
    m.view.tool_signs().show(false);
    m.lastReorder = {};
    m.dirty = true;
    return true;
}

/// A flight that was asked for before the map was open.
void take_flight_ask(MapWin& m) {
    if (!g_flight_ask.vista || g_flight_ask.map_file != m.mapFileId || g_flight_ask.archive != m.archive || !m.scene || !m.markers) return;
    m.markers->want();
    const auto flights = m.markers->flights();
    if (!flights) return;
    const uint32_t vista = std::exchange(g_flight_ask, {}).vista;
    if (const auto set = m.markers->set())
        for (size_t i = 0; i < set->rows.size(); ++i)
            if (set->rows[i].kind == castlemist::format::MarkerKind::Vista && set->rows[i].id == vista) m.markers->choose(static_cast<int>(i));
    start_flight(m, flights->of(m.mapFileId, vista));
}

/// A flight, every frame. True: it has the camera.
bool run_flight(MapWin& m, float dt) {
    if (!m.viewOk) return false;
    take_flight_ask(m);
    if (!m.flight.on()) return false;
    const auto st = m.view.stats();
    const bool ready = models_finished(m) && (!castlemist::render::world_shading_uses_game(m.view.shading()) || st.shaderPending == 0);
    const FlyState was = m.fly;
    const float fov = m.fovY;
    if (!m.flight.step(dt, ready, m.fly, m.fovY)) {
        end_flight(m, true);
        return true;
    }
    if (m.view.set_curtain(m.flight.curtain()) || fov != m.fovY || !same_place(was, m.fly)) m.dirty = true;
    return true;
}

/// The keys and the mouse during a flight: Space pauses, Esc, a move key or a click ends it. True: that was all.
bool flight_input(MapWin& m, UINT msg, WPARAM key) {
    if (!m.flight.on()) return false;
    switch (msg) {
    case WM_KEYDOWN:
        if (key == VK_SPACE) {
            m.flight.pause(!m.flight.paused() && !m.flight.waiting());   // while it waits: start now
            return true;
        }
        if (const int k = map_win_key(static_cast<unsigned>(key)); key != VK_ESCAPE && !(k >= 0 && k < MW_FAST)) return false;
        end_flight(m, true);
        return true;
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
        SetFocus(m.surface);
        end_flight(m, true);
        return true;
    case WM_MOUSEMOVE:
    case WM_MOUSEWHEEL: return true;
    default: return false;
    }
}

/// The camera on the layout's decorations, most of them in view. False without any.
bool frame_homestead(MapWin& m) {
    float c[3], r = 0;
    if (!m.viewOk || !m.scene || !castlemist::world::homestead_sphere(*m.scene, c, r)) return false;
    if (m.walking) enter_fly(m);
    set_camera(m, mapwin_prop_camera(camera(m), c, r, open_way(m.coll.get())));
    m.fly.speed = std::clamp(r / 2, 200.0f, 5000.0f);
    return true;
}

/// What the layout came to, for the status line and the shell's strip.
void show_home_text(MapWin& m, const std::wstring& text, int seconds = 0) {
    SetWindowTextW(m.homeText, text.c_str());
    m.homeSaidUntil = seconds ? Clock::now() + std::chrono::seconds(seconds) : Clock::time_point::max();
}
void refresh_home_text(MapWin& m) {
    show_home_text(m, m.homeNote + (m.homeNote.empty() || m.homeCount.empty() ? L"" : L" ") + m.homeCount);
}

/// Every model is in: a decoration whose model could not be read is not there either.
void count_unread_decorations(MapWin& m) {
    if (!m.homestead || !m.scene) return;
    std::unordered_set<uint32_t> bad;
    for (const auto& l : m.models)
        if (!l.preview && l.model < m.scene->models.size() && m.scene->models[l.model].stand < 0) bad.insert(m.scene->models[l.model].fileId);
    if (bad.empty()) return;
    m.homeReport = castlemist::world::homestead_report(m.homestead->layout, [&](uint32_t d) {
        const uint32_t f = m.homestead->model_of(d);
        return bad.count(f) ? 0u : f;
    });
    m.homeCount = widen(castlemist::world::homestead_summary(*m.homeReport));
    refresh_home_text(m);
}

void apply_layer_buttons(MapWin& m) {
    auto on = [](HWND b) { return SendMessageW(b, BM_GETCHECK, 0, 0) == BST_CHECKED; };
    // The props stand around what is solid of them and hide its colours. Their button shows that they are off,
    // and they come back with the colours gone.
    if (const bool now = m.tools.by_kind && on(m.bColl); now != m.tools.coloured) {
        m.tools.coloured = now;
        if (now && on(m.bProps)) {
            m.tools.props_back = true;
            SendMessageW(m.bProps, BM_SETCHECK, BST_UNCHECKED, 0);
        } else if (!now && std::exchange(m.tools.props_back, false)) {
            SendMessageW(m.bProps, BM_SETCHECK, BST_CHECKED, 0);
        }
    }
    m.view.set_layer(WorldLayer::Terrain, on(m.bTerrain));
    m.view.set_layer(WorldLayer::Props, on(m.bProps));
    m.view.set_layer(WorldLayer::Collision, on(m.bColl));
    if (!m.bare && !m.headless && m.tools.walls != on(m.bColl)) {   // the classic window has no button of their own for them
        m.tools.walls = on(m.bColl);
        m.tools.changed();
    }
    m.view.set_layer(WorldLayer::Water, on(m.bWater));
    m.view.set_layer(WorldLayer::Homestead, on(m.bHome));
    // The second kind of weather some zones name: greyed on a map without one, its check kept.
    EnableWindow(m.bEvent, m.view.has_event_weather());
    m.view.set_event_weather(on(m.bEvent));
    m.dirty = true;
}

/// The prop @p at means: its number, else the nearest of its model; -1 when the map has none.
int prop_of(const castlemist::world::WorldScene& scene, const MapLookAt& at) {
    const auto is = [&](size_t i) { return scene.models[scene.props[i].model].fileId == at.model; };
    if (at.prop < scene.props.size() && is(at.prop)) return static_cast<int>(at.prop);
    int best = -1;
    float near2 = std::numeric_limits<float>::max();
    for (size_t i = 0; i < scene.props.size(); ++i) {
        if (!is(i)) continue;
        float d2 = 0;
        for (int k = 0; k < 3; ++k) d2 += (scene.props[i].pos[k] - at.pos[k]) * (scene.props[i].pos[k] - at.pos[k]);
        if (d2 < near2) near2 = d2, best = static_cast<int>(i);
    }
    return best;
}

void apply_shown(MapWin& m, bool fade);

/// What was asked for before the world was in, or asks for now.
void go_to(MapWin& m, const MapLookAt& at) {
    const int prop = at.model && m.scene ? prop_of(*m.scene, at) : -1;
    if (prop < 0) return look_at(m, at.pos, at.radius, at.settle);
    if (SendMessageW(m.bProps, BM_GETCHECK, 0, 0) != BST_CHECKED) {
        SendMessageW(m.bProps, BM_SETCHECK, BST_CHECKED, 0);
        apply_layer_buttons(m);
    }
    // Not there on a normal day: its festival or version comes on.
    if (m.choices)
        if (const int row = castlemist::world::bring_prop(*m.choices, static_cast<uint32_t>(prop), m.shown); row >= 0) {
            apply_shown(m, true);
            const castlemist::world::MapChoice& r = m.choices->rows[static_cast<size_t>(row)];
            const int state = m.shown.picked[static_cast<size_t>(row)];
            flash(m, L"Now on the map: " + widen(r.name + (state >= 0 ? ", " + r.states[static_cast<size_t>(state)].name : std::string())) + L".", 8);
        }
    const auto& hooks = mapwin_host_hooks();
    if (!m.bare || !hooks.prop_picked || !hooks.prop_picked(static_cast<uint32_t>(prop)))   // the list takes it when it is open
        mapwin_show_prop(m.scene->props[static_cast<size_t>(prop)].model, static_cast<uint32_t>(prop));
    float centre[3], radius;
    m.placeProp = m.view.prop_sphere(static_cast<uint32_t>(prop), centre, radius) ? -1 : prop;
    m.placeCamera = m.fly;
}

/// The Foliage split button: its label, and the layer and sub-mode in the view.
void apply_foliage(MapWin& m) {
    const bool all = m.foliageShow == castlemist::render::FoliageShow::All;
    SetWindowTextW(m.bFoliage, !m.foliageOn ? L"Foliage: Off" : all ? L"Foliage: All" : L"Foliage: Colliders");
    m.view.set_layer(WorldLayer::Foliage, m.foliageOn);
    m.view.set_foliage_show(m.foliageShow);
    m.dirty = true;
}

/// A click on the Foliage button or its menu: from now on the look does not change it, and the next
/// window starts with it.
void foliage_chosen(MapWin& m) {
    m.foliageChosen = true;
    apply_foliage(m);
    if (!m.headless) write_ui_pref_dword(L"MapWindowFoliage", mapwin_foliage_pref({m.foliageOn, m.foliageShow}));
}

/// The Foliage button's drop-down: Colliders / All, the current one checked.
/// All is greyed while the scene's scatter mode is Colliders (phase 1).
void foliage_menu(MapWin& m) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    const bool all = m.foliageShow == castlemist::render::FoliageShow::All;
    const bool allOk = m.scene && m.scene->zones.mode != castlemist::world::ZoneScatterMode::Colliders;
    AppendMenuW(menu, MF_STRING | (all ? 0u : MF_CHECKED), ID_MW_FOLIAGE_COLLIDERS, L"Colliders");
    AppendMenuW(menu, MF_STRING | (all ? MF_CHECKED : 0u) | (allOk ? 0u : MF_GRAYED), ID_MW_FOLIAGE_ALL, L"All");
    RECT rc;
    GetWindowRect(m.bFoliage, &rc);
    // Without TPM_RETURNCMD the choice comes back as WM_COMMAND.
    TrackPopupMenu(menu, TPM_LEFTALIGN | TPM_TOPALIGN, rc.left, rc.bottom, 0, m.wnd, nullptr);
    DestroyMenu(menu);
}

/// The scene warnings, then the view's own (UNPROVEN settings, missing water preset).
void refresh_warnings(MapWin& m) {
    if (!m.scene) return;
    std::wstring warn;
    for (const std::string& w : m.scene->warnings) warn += widen(w) + L"\r\n";
    if (m.viewOk)
        for (const std::string& w : m.view.warnings()) warn += widen(w) + L"\r\n";
    const bool approx = m.skyKind == castlemist::render::WorldSkyKind::Approx;
    for (const std::string& w : approx ? m.skyApproxWarnings : m.skyWarnings) warn += widen(w) + L"\r\n";
    if (warn.empty()) warn = L"(no warnings)";
    SetWindowTextW(m.warnEdit, warn.c_str());
}

/// Starts the shader pool once (Shader selected, a scene and its dat in hand).
void start_shader_pool(MapWin& m) {
    if (m.shaderStarted || !m.scene || !m.dat || m.scene->models.empty()) return;
    m.shaderStarted = true;
    m.shaderQueue = std::make_shared<MapWinModelQueue>(m.scene, m.fly.pos, m.choices.get());
    for (int k = 0; k < 3; ++k) m.shaderReorderPos[k] = m.fly.pos[k];
    m.shaderWorkers = mapwin_start_shader_models(m.wnd, m.gen, m.dat, m.shaderQueue, m.claims);
}

/// Starts the terrain AMAT traces once (In-game selected, a scene and its dat in hand).
void start_terrain_game(MapWin& m) {
    if (m.terrainGameStarted || !m.scene || !m.dat || m.scene->terrain.chunks.empty()) return;
    m.terrainGameStarted = true;
    mapwin_start_terrain_game(m.wnd, m.gen, m.dat, m.scene, m.claims);
}

/// The baked modes of the bake the Approx sky toggle selects.
const std::vector<castlemist::render::WorldSkyImage>& current_sky(const MapWin& m) {
    return m.skyKind == castlemist::render::WorldSkyKind::Approx ? m.skyApprox : m.sky;
}

/// Gives the view the chosen sky; the Proven one is a picture only.
void show_sky(MapWin& m) {
    m.view.set_sky(current_sky(m), m.skyKind == castlemist::render::WorldSkyKind::Approx ? m.skyLive : nullptr);
}

void sync_sky_button(MapWin& m) {
    std::wstring t = L"Sky: ";
    switch (m.skyTime) {
    case castlemist::render::WorldSkyTime::Day: t += L"Day"; break;
    case castlemist::render::WorldSkyTime::Dusk: t += L"Dusk"; break;
    case castlemist::render::WorldSkyTime::Night: t += L"Night"; break;
    default: t += L"Off"; break;
    }
    SetWindowTextW(m.bSky, t.c_str());
    SendMessageW(m.bSkyApprox, BM_SETCHECK,
                 m.skyKind == castlemist::render::WorldSkyKind::Approx ? BST_CHECKED : BST_UNCHECKED, 0);
}

void apply_shading_buttons(MapWin& m) {
    auto on = [](HWND b) { return SendMessageW(b, BM_GETCHECK, 0, 0) == BST_CHECKED; };
    using castlemist::render::WorldShading;
    const WorldShading s = on(m.bInGame) ? WorldShading::InGame
                           : on(m.bShader) ? WorldShading::Shader
                           : on(m.bMaterials) ? WorldShading::Materials : WorldShading::Geometry;
    m.view.set_shading(s);
    if (castlemist::render::world_shading_uses_game(s)) start_shader_pool(m);
    if (s == WorldShading::InGame) start_terrain_game(m);
    if (const MapWinFoliage f = mapwin_foliage_from_pref(std::nullopt, s);
        !m.foliageChosen && (f.on != m.foliageOn || f.show != m.foliageShow)) {
        m.foliageOn = f.on;
        m.foliageShow = f.show;
        apply_foliage(m);
    }
    m.view.set_motion(on(m.bMotion));
    // The Wind toggle: the untextured look keeps every plant still.
    EnableWindow(m.bWind, s != WorldShading::Geometry);
    m.view.set_wind(on(m.bWind));
    // The Fog toggle: every look's fog (In-game's game-shader fog, the
    // Materials and Geometry distance fog).
    if (const bool fog = on(m.bFog); fog != m.view.material_settings().fog) {
        castlemist::render::WorldMaterialSettings ms = m.view.material_settings();
        ms.fog = fog;
        m.view.set_material_settings(ms);
    }
    // The Filter toggle: the game's own glow, tint and colours, which only In-game draws.
    EnableWindow(m.bFilter, s == WorldShading::InGame);
    if (const bool filter = on(m.bFilter); filter != m.view.material_settings().colourFilter) {
        castlemist::render::WorldMaterialSettings ms = m.view.material_settings();
        ms.colourFilter = filter;
        m.view.set_material_settings(ms);
    }
    EnableWindow(m.bPicture, s == WorldShading::InGame);
    SetWindowTextW(m.bPicture, (std::wstring(L"Picture: ") + mapwin_picture_name(m.picture)).c_str());
    if (castlemist::render::WorldMaterialSettings ms = m.view.material_settings(); ms.picture != m.picture || m.headless) {
        ms.picture = m.picture;
        ms.stepsOff = m.headless ? m.headless->pictureOff : 0;
        ms.eyeSettled = m.headless.has_value();   // a headless picture does not hang on how long it ran
        m.view.set_material_settings(ms);
    }
    m.view.set_sky_time(m.skyTime);
    sync_sky_button(m);
    refresh_warnings(m);
    m.dirty = true;
}

void headless_capture(MapWin& m);

/// GW2_MAPWIN_FOCUS=zonetree (spec D6 "Headless"): WorldView::focus_zone_tree
/// on the Collider instance nearest the start camera @p cam, from 4x its
/// radius, with the Collision layer on. Only the view direction is chosen
/// here. frame_all's steep view, stepped back from, lands inside hills and
/// map-edge walls, whose collision (drawn from both faces) then fills the
/// shot. So the camera looks 15 degrees below the horizon (as focus_props)
/// from one of eight headings, the start view's first, taking the first
/// whose sight line to the tree (up to 3 radii, short of the tree's own
/// collider) hits nothing in @p coll, else the one whose first hit is
/// farthest. Two probes in opposite directions give the tree's sphere centre
/// and 4x radius (their midpoint and half their distance). False, @p cam and
/// @p rect untouched, when no Collider instance is placed.
bool focus_zone_tree_shot(castlemist::render::WorldView& v, const castlemist::world::CollisionIndex* coll,
                          castlemist::render::WorldCamera& cam, int rect[4]) {
    const castlemist::render::WorldCamera start = cam;
    const float pc = std::cos(0.2618f), ps = std::sin(0.2618f);   // 15 degrees; +z is down
    auto look = [&](float heading) {
        cam = start;   // the same start point, so the same nearest tree
        const float hx = std::cos(heading), hy = std::sin(heading);
        cam.fwd[0] = hx * pc; cam.fwd[1] = hy * pc; cam.fwd[2] = ps;
        cam.up[0] = hx * ps; cam.up[1] = hy * ps; cam.up[2] = -pc;
    };
    const float h0 = (std::fabs(start.fwd[0]) + std::fabs(start.fwd[1]) > 1e-4f)
                         ? std::atan2(start.fwd[1], start.fwd[0]) : 0.0f;
    constexpr float kPi = 3.14159265f;
    int r[4];
    look(h0);
    if (!v.focus_zone_tree(cam, r)) {
        cam = start;
        return false;
    }
    const float a[3] = {cam.pos[0], cam.pos[1], cam.pos[2]};
    look(h0 + kPi);
    v.focus_zone_tree(cam, r);
    const float centre[3] = {0.5f * (a[0] + cam.pos[0]), 0.5f * (a[1] + cam.pos[1]), 0.5f * (a[2] + cam.pos[2])};
    const float dx = a[0] - cam.pos[0], dy = a[1] - cam.pos[1], dz = a[2] - cam.pos[2];
    const float back = 0.5f * std::sqrt(dx * dx + dy * dy + dz * dz);   // 4x the radius
    float best = h0, bestFree = -1;
    for (int k = 0; k < 8; ++k) {
        const float heading = h0 + static_cast<float>(k) * kPi / 4;
        look(heading);
        v.focus_zone_tree(cam, r);
        if (!coll) { best = heading; break; }
        const float dir[3] = {centre[0] - cam.pos[0], centre[1] - cam.pos[1], centre[2] - cam.pos[2]};
        const float maxT = 0.75f * back;
        const auto hit = coll->raycast(cam.pos, dir, maxT);
        const float free = hit ? hit->t : maxT;
        if (free > bestFree) { bestFree = free; best = heading; }
        if (!hit) break;
    }
    look(best);
    v.focus_zone_tree(cam, r);
    for (int k = 0; k < 4; ++k) rect[k] = r[k];
    return true;
}

/// GW2_MAPWIN_FOCUS=animatedclear (map-game-look-plan.md §8 shots): the
/// placement WorldView::focus_animated frames (the playing animated one
/// nearest the start camera @p cam), from 4x its radius as there, but looked
/// at 15 degrees below the horizon from one of eight headings, chosen as
/// focus_zone_tree_shot chooses: the start view's first, the first whose
/// sight line hits nothing in @p coll, else the one whose first hit is
/// farthest. (focus_animated alone steps back along frame_all's steep view,
/// which often puts a roof or a hill between the camera and the prop.)
/// False, @p cam untouched, when nothing animated is placed.
bool focus_animated_clear_shot(castlemist::render::WorldView& v, const castlemist::world::CollisionIndex* coll,
                               castlemist::render::WorldCamera& cam) {
    const castlemist::render::WorldCamera start = cam;
    const float pc = std::cos(0.2618f), ps = std::sin(0.2618f);   // 15 degrees; +z is down
    auto look = [&](float heading) {
        cam = start;   // the same start point, so the same placement
        const float hx = std::cos(heading), hy = std::sin(heading);
        cam.fwd[0] = hx * pc; cam.fwd[1] = hy * pc; cam.fwd[2] = ps;
        cam.up[0] = hx * ps; cam.up[1] = hy * ps; cam.up[2] = -pc;
        return v.focus_animated(cam);
    };
    const float h0 = (std::fabs(start.fwd[0]) + std::fabs(start.fwd[1]) > 1e-4f)
                         ? std::atan2(start.fwd[1], start.fwd[0]) : 0.0f;
    constexpr float kPi = 3.14159265f;
    if (!look(h0)) {
        cam = start;
        return false;
    }
    const float a[3] = {cam.pos[0], cam.pos[1], cam.pos[2]};
    look(h0 + kPi);
    const float centre[3] = {0.5f * (a[0] + cam.pos[0]), 0.5f * (a[1] + cam.pos[1]), 0.5f * (a[2] + cam.pos[2])};
    const float dx = a[0] - cam.pos[0], dy = a[1] - cam.pos[1], dz = a[2] - cam.pos[2];
    const float back = 0.5f * std::sqrt(dx * dx + dy * dy + dz * dz);   // 4x the radius
    float best = h0, bestFree = -1;
    for (int k = 0; k < 8; ++k) {
        const float heading = h0 + static_cast<float>(k) * kPi / 4;
        look(heading);
        if (!coll) { best = heading; break; }
        const float dir[3] = {centre[0] - cam.pos[0], centre[1] - cam.pos[1], centre[2] - cam.pos[2]};
        const float maxT = 0.75f * back;
        const auto hit = coll->raycast(cam.pos, dir, maxT);
        const float free = hit ? hit->t : maxT;
        if (free > bestFree) { bestFree = free; best = heading; }
        if (!hit) break;
    }
    look(best);
    return true;
}

/// GW2_MAPWIN_FOCUS=effects[:<model fileId>]: the prop with particles nearest the start camera @p cam (of that
/// model), seen from a little above and from the first of eight sides with nothing of @p coll in the way (else
/// the one with the most room).
void focus_effects_shot(MapWin& m, castlemist::render::WorldCamera& cam) {
    const std::string want = castlemist::core::env::text("GW2_MAPWIN_FOCUS");
    if (want != "effects" && want.rfind("effects:", 0) != 0) return;
    int model = -1;
    if (unsigned long file = 0; std::sscanf(want.c_str(), "effects:%lu", &file) == 1) {
        for (size_t i = 0; i < m.scene->models.size() && model < 0; ++i)
            if (m.scene->models[i].fileId == file) model = static_cast<int>(i);
        if (model < 0) return;
    }
    float centre[3], radius = 0;
    if (!m.view.effect_sphere(cam.pos, model, centre, radius)) return;
    const float back = std::max(3 * radius, 150.0f), pc = std::cos(0.2618f), ps = std::sin(0.2618f);   // 15 degrees down
    float bestFree = -1;
    for (int k = 0; k < 8; ++k) {
        const float heading = static_cast<float>(k) * 3.14159265f / 4, hx = std::cos(heading), hy = std::sin(heading);
        const float dir[3] = {hx * pc, hy * pc, ps}, maxT = 0.75f * back;   // short of the prop itself
        const float at[3] = {centre[0] - dir[0] * back, centre[1] - dir[1] * back, centre[2] - dir[2] * back};
        const auto hit = m.coll ? m.coll->raycast(at, dir, maxT) : decltype(m.coll->raycast(at, dir, maxT)){};
        const float free = hit ? hit->t : maxT;
        if (free <= bestFree) continue;
        bestFree = free;
        std::copy_n(at, 3, cam.pos);
        cam.fwd[0] = hx * pc; cam.fwd[1] = hy * pc; cam.fwd[2] = ps;
        cam.up[0] = hx * ps; cam.up[1] = hy * ps; cam.up[2] = -pc;
        if (!hit) break;
    }
}

/// No device: as a first-time creation failure, a message (none when
/// headless, which writes its ok=0 stats line instead), then the window
/// closes. The close is posted, not done here, because callers of
/// render_now keep using @p m until they return.
void device_failed(MapWin& m, const char* why) {
    m.viewOk = false;
    m.error = why;
    if (m.headless) {
        if (!m.captured) headless_capture(m);
    } else {
        MessageBoxW(m.wnd, L"The graphics card was reset and the map could not be shown again. Open the Map Window again to see it.",
                    L"Map Window", MB_ICONERROR);
    }
    PostMessageW(m.wnd, WM_CLOSE, 0, 0);
}

/// Before the view gets the scene: what its states can tell the props to play.
void tell_clips(MapWin& m, const castlemist::world::MapChoices* choices) {
    m.view.set_told_clips(choices ? castlemist::world::state_clips(*m.scene, *choices) : std::map<uint32_t, std::vector<uint64_t>>{});
}

/// Puts m.shown on the view, under the walker's feet and in the sounds. @p fade: as the game changes it.
void apply_shown(MapWin& m, bool fade) {
    if (!m.choices || !m.scene) return;
    ++m.shownStamp;
    const std::vector<uint8_t> open = castlemist::world::open_collision(*m.scene, m.shown);
    if (m.viewOk) {
        m.view.set_shown(m.shown, fade && !m.headless);
        m.view.set_open_collision(open);
    }
    if (m.coll) {
        const auto held = m.sounds ? m.sounds->hold_place() : std::unique_lock<std::mutex>();
        m.coll->hide_things(open);
    }
    if (m.sounds) m.sounds->set_shown(m.shown);
    m.dirty = true;
}

/// After a removed device: a new device, the world again, every model kept.
void recover_device(MapWin& m) {
    if (lost_again(m.lastLoss) || !m.view.create(m.surface)) {
        device_failed(m, "Direct3D device lost and could not be recreated");
        return;
    }
    RECT rc;
    GetClientRect(m.surface, &rc);
    m.view.resize(rc.right, rc.bottom);
    if (m.body) m.body->lost();
    if (m.scene) {
        // The worker's grid went to the old world; a rare reset rebuilds it here.
        tell_clips(m, m.choices.get());
        m.view.set_world(*m.scene);
        give_mirror_files(m);
        apply_shown(m, false);
        if (!m.models.empty()) m.view.add_models(m.models);
        m.view.add_effects(m.effectLoads);
        if (!m.gameLoads.empty()) m.view.add_game_materials(m.gameLoads);
        if (!m.terrainLoads.empty()) m.view.add_terrain_game_materials(m.terrainLoads);
        for (const auto& l : m.waterLoads) m.view.add_water_game_material(l);
        m.view.set_highlight(m.pickModel, m.pickProp);
    } else if (m.ground) {
        m.view.set_world(*m.ground);
    }
    if (m.markers) m.markers->device_reset();
    if (m.shadows) m.shadows->device_reset();
    if (m.live) m.live->device_reset();
    m.tools.device_reset();
    m.changes->device_reset();
    if (m.paths) m.paths->device_reset();
    if (!current_sky(m).empty()) show_sky(m);
    apply_layer_buttons(m);
    apply_foliage(m);
    apply_shading_buttons(m);
    if (m.headless && m.headless->fixedTime) m.view.set_time(m.headless->time);
    // create() dropped the texture cache with the old device; the decoded
    // textures were not kept, so they stay gone (terrain, props and water fall back).
    flash(m, L"The graphics device was reset; the map was reloaded onto a new one. "
             L"Textures are not restored after a device reset; reopen the window to see them.",
          10);
}

void render_now(MapWin& m) {
    if (!m.viewOk) return;
    if (m.view.device_lost()) recover_device(m);
    if (!m.viewOk || m.view.device_lost()) return;
    {
        FrameMeter meter(MeteredView::Map);
        m.view.render(shown_camera(m));
    }
    const auto st = m.view.stats();
    m.renderMsMax = std::max(m.renderMsMax, st.ms);
    if (m.groundSeconds == 0 && st.chunks > 0)
        m.groundSeconds = std::chrono::duration<double>(Clock::now() - m.opened).count();
    m.dirty = false;
    // Never chosen: High, unless the graphics card is too slow for it.
    constexpr int kEnoughFrames = 30;
    if (!m.headless && !m.pictureChosen && st.stepsGpuFrames >= kEnoughFrames)
        if (const auto can = mapwin_picture_for_speed(m.picture, st.stepsGpuMs); can != m.picture) {
            m.picture = can;
            apply_shading_buttons(m);
            flash(m, std::wstring(L"Picture is now ") + mapwin_picture_name(can) + L": this graphics card is slow with more.", 15);
        }
}

void update_status(MapWin& m) {
    if (Clock::now() > m.homeSaidUntil) refresh_home_text(m);
    const auto st = m.view.stats();
    std::wstring s = m.stage;
    wchar_t buf[512];
    if (m.scene) {
        swprintf(buf, 512, L"  |  models %d/%zu", st.modelsLoaded + st.modelsFailed + st.modelsEmpty,
                 models_total(m));
        s += buf;
        if (st.modelsFailed) {
            swprintf(buf, 512, L" (%d failed)", st.modelsFailed);
            s += buf;
        }
        s += L"  |  " + mapwin_material_status(st);
        const std::wstring sh = mapwin_shader_status(m.view.shading(), st);
        if (!sh.empty()) s += L"  |  " + sh;
        if (!st.fog) s += L"  |  fog off";
        if (m.view.shading() != castlemist::render::WorldShading::Geometry && m.skyTime != castlemist::render::WorldSkyTime::Off) {
            if (!m.skyDone) s += L"  |  sky baking...";
            else if (st.skyMode < 0) s += L"  |  no sky";
            else if (m.skyTime != castlemist::render::WorldSkyTime::Dusk &&
                     (m.skyTime == castlemist::render::WorldSkyTime::Night) != (st.skyMode == 1))
                s += st.skyMode == 0 ? L"  |  sky: day (no night sky)" : L"  |  sky: night (no day sky)";
        }
        if (st.foliageInstances > 0) s += L"  |  " + mapwin_foliage_status(st);
        swprintf(buf, 512, L"  |  vis %d  draws %d  %d ktri  %.1f ms", st.visible, st.draws, st.ktris, st.ms);
        s += buf;
    }
    if (m.sounds)
        if (const std::wstring heard = m.sounds->status(); !heard.empty()) s += L"  |  " + heard;
    swprintf(buf, 512, L"  |  pos %.0f, %.0f, %.0f", m.fly.pos[0], m.fly.pos[1], m.fly.pos[2]);
    s += buf;
    s += m.walking && m.walker ? travel_status(m.walker->traveler().now(), m.keys, m.walkFast) : L"  |  Fly  speed " + std::to_wstring(std::lround(m.fly.speed));
    if (m.walking && m.body)
        if (const std::wstring note = m.body->note(); !note.empty()) s += L"  |  " + note;
    if (m.flight.on()) s += widen("  |  Flight " + flight_clock(m.flight.time()) + " / " + flight_clock(m.flight.length()) + ", Space pauses, Esc ends it");
    if (!m.message.empty() && Clock::now() < m.messageUntil) s += L"  |  " + m.message;
    if (!m.bare && m.live && SendMessageW(m.bFollow, BM_GETCHECK, 0, 0) == BST_CHECKED) s += L"  |  " + m.live->words();
    if (!m.bare) {   // the shell has a line of its own for it
        wchar_t home[400] = L"";
        if (GetWindowTextW(m.homeText, home, 400)) s += std::wstring(L"  |  ") + home;
    }
    wchar_t cur[1024];
    GetWindowTextW(m.status, cur, 1024);
    if (s != cur) SetWindowTextW(m.status, s.c_str());
}

/// GW2_MAPWIN_FOCUS=prop:<model fileId>[:<n>[:<gap>]]: the camera the prop list flies to for
/// the model's placement number n (0 first, scene order), without its green; with a gap, moved
/// ahead until something solid is that far in front.
void focus_prop_shot(MapWin& m) {
    const std::string want = castlemist::core::env::text("GW2_MAPWIN_FOCUS");
    unsigned long file = 0, n = 0, gap = 0;
    if (std::sscanf(want.c_str(), "prop:%lu:%lu:%lu", &file, &n, &gap) < 1) return;
    for (size_t i = 0; i < m.scene->props.size(); ++i) {
        const uint32_t mi = m.scene->props[i].model;
        if (m.scene->models[mi].fileId != file || n-- > 0) continue;
        mapwin_show_prop(mi, static_cast<uint32_t>(i));
        mapwin_clear_prop();
        if (gap && m.coll) {
            castlemist::render::WorldCamera cam = camera(m);
            const auto hit = m.coll->raycast(cam.pos, cam.fwd, 1e6f);
            const float t = hit ? hit->t - static_cast<float>(gap) : 0.0f;
            for (int k = 0; k < 3; ++k) cam.pos[k] += cam.fwd[k] * std::max(t, 0.0f);
            set_camera(m, cam);
        }
        return;
    }
}

/// GW2_MAPWIN_FOCUS=marker:<name>: the camera the marker list flies to for the first marker of that name.
void focus_marker_shot(MapWin& m) {
    const std::string want = castlemist::core::env::text("GW2_MAPWIN_FOCUS");
    if (want.compare(0, 7, "marker:") != 0 || !m.markers || !m.markers->set()) return;
    const auto& rows = m.markers->set()->rows;
    for (size_t i = 0; i < rows.size(); ++i)
        if (rows[i].name == want.substr(7)) {
            mapwin_show_marker(static_cast<int>(i));
            return;
        }
}

/// GW2_MAPWIN_FLIGHT=<vista>[:<second>,<second>...]: pictures of the vista's flight beside the shot, named
/// <shot>-1 and on. Without seconds: after the fade in, halfway, and before the fade out. <vista>:run flies
/// it at its own speed and times each picture. What there is to tell goes to @p f.
void flight_shots(MapWin& m, std::ofstream& f) {
    const std::string want = castlemist::core::env::text("GW2_MAPWIN_FLIGHT");
    unsigned long vista = 0;
    if (std::sscanf(want.c_str(), "%lu", &vista) != 1 || !m.viewOk || !m.markers || !m.markers->flights()) return;
    const castlemist::format::VistaFlight* v = m.markers->flights()->of(m.mapFileId, static_cast<uint32_t>(vista));
    f << "flight vista=" << vista << " file=" << (v ? v->file : 0) << " sure=" << (v ? static_cast<int>(v->sure) : -1);
    if (!start_flight(m, v)) {
        f << " none\n";
        return;
    }
    m.view.markers().show(false);
    f << " away=" << v->away << " margin=" << v->margin << " length=" << m.flight.length() << " note=\"" << m.flight.note() << "\"\n";
    const std::string rest = want.find(':') == std::string::npos ? std::string() : want.substr(want.find(':') + 1);
    const auto show = [&](double t) {
        m.flight.pause(true);
        m.flight.seek(t);
        m.flight.step(0, true, m.fly, m.fovY);
        m.view.set_curtain(m.flight.curtain());
    };
    const auto settle = [&] {
        const auto from = Clock::now();
        do {
            render_now(m);
            if (castlemist::render::world_shading_uses_game(m.view.shading())) m.view.prepare_shader(camera(m), 0);
            run_sharp(m, true);
            Sleep(5);
        } while (((m.sharpQueue && !m.sharpQueue->idle()) || m.view.stats().shaderPending > 0) && Clock::now() - from < std::chrono::seconds(60));
        render_now(m);
    };
    if (rest == "run") {
        // The same places without the flight, to compare: 40 pictures standing at each of five.
        std::vector<float> still;
        for (int i = 1; i <= 5; ++i) {
            show(m.flight.length() * i / 6);
            settle();
            for (int k = 0; k < 40; ++k) {
                const auto from = Clock::now();
                m.view.set_time(m.clock += 0.03f);
                render_now(m);
                still.push_back(std::chrono::duration<float, std::milli>(Clock::now() - from).count());
            }
        }
        std::sort(still.begin(), still.end());
        f << "flight_still ms_median=" << still[still.size() / 2] << " ms_95=" << still[still.size() * 95 / 100] << "\n";
        show(0);
        settle();
        m.flight.pause(false);
        std::vector<float> ms;
        auto last = Clock::now();
        for (bool on = true; on;) {
            const auto now = Clock::now();
            const float dt = std::chrono::duration<float>(now - last).count();
            last = now;
            ms.push_back(dt * 1000);
            on = m.flight.step(dt, true, m.fly, m.fovY);
            m.view.set_curtain(m.flight.curtain());
            m.view.set_time(m.clock += dt);
            run_sharp(m);
            render_now(m);
        }
        ms.erase(ms.begin());
        std::sort(ms.begin(), ms.end());
        if (!ms.empty())
            f << "flight_run pictures=" << ms.size() << " ms_median=" << ms[ms.size() / 2] << " ms_95=" << ms[ms.size() * 95 / 100]
              << " ms_99=" << ms[ms.size() * 99 / 100] << " ms_max=" << ms.back() << "\n";
    } else {
        std::vector<double> at;
        for (size_t i = 0; i < rest.size(); i = std::min(rest.find(',', i), rest.size() - 1) + 1) at.push_back(std::strtod(rest.c_str() + i, nullptr));
        if (at.empty()) {
            const double length = m.flight.length();
            const auto clear = [&](double t) { show(t); return m.flight.curtain()[3] < 0.02f; };
            double a = 0, b = length;
            while (a < length / 2 && !clear(a)) a += 0.05;
            while (b > length / 2 && !clear(b)) b -= 0.05;
            at = {a, length / 2, b};
        }
        const std::string path = m.headless->shotPath;
        const size_t dot = path.rfind('.');
        for (size_t i = 0; i < at.size(); ++i) {
            show(at[i]);
            settle();
            const std::string to = path.substr(0, dot) + "-" + std::to_string(i + 1) + (dot == std::string::npos ? "" : path.substr(dot));
            const bool ok = m.view.save_screenshot(to.c_str());
            float ground = 0;
            if (m.scene) ground = castlemist::world::terrain_height_at(m.scene->terrain, m.fly.pos[0], m.fly.pos[1]);
            f << "flight_shot t=" << at[i] << " ok=" << ok << " pos=" << m.fly.pos[0] << "," << m.fly.pos[1] << "," << m.fly.pos[2] << " ground=" << ground
              << " up=" << m.fly.up[2] << " fov=" << m.fovY * 57.29578f << " over=" << m.flight.curtain()[3] << "\n";
        }
    }
    end_flight(m, true);
}

/// GW2_MAPWIN_FOCUS=homestead: the layout, as the Frame layout button; eye:x,y,z,turn,tilt: from a
/// place in map space, turned from +X towards +Y and tilted down, in radians.
void focus_homestead_shot(MapWin& m) {
    const std::string want = castlemist::core::env::text("GW2_MAPWIN_FOCUS");
    if (want == "homestead") frame_homestead(m);
    float p[3], turn = 0, tilt = 0;
    if (std::sscanf(want.c_str(), "eye:%f,%f,%f,%f,%f", &p[0], &p[1], &p[2], &turn, &tilt) != 5) return;
    set_heading_pitch(m.fly, turn, tilt);
    std::copy_n(p, 3, m.fly.pos);
    m.dirty = true;
}

/// The median of the turns' medians, the worst of their worst.
castlemist::render::WorldViewBench middle_bench(const std::vector<castlemist::render::WorldViewBench>& turns) {
    using Bench = castlemist::render::WorldViewBench;
    Bench out;
    for (const auto& [median, worst] : {std::pair{&Bench::cpuMedian, &Bench::cpuMax}, std::pair{&Bench::cyclesMedian, &Bench::cyclesMax}, std::pair{&Bench::gpuMedian, &Bench::gpuMax},
                                        std::pair{&Bench::wallMedian, &Bench::wallMax}}) {
        std::vector<float> v;
        for (const Bench& t : turns) {
            v.push_back(t.*median);
            out.*worst = std::max(out.*worst, t.*worst);
        }
        std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2), v.end());
        out.*median = v[v.size() / 2];
    }
    return out;
}

/// The lowest median of the turns, each number by itself.
castlemist::render::WorldViewBench quickest_turn(const std::vector<castlemist::render::WorldViewBench>& turns) {
    castlemist::render::WorldViewBench out = turns.front();
    for (const auto& t : turns) {
        out.cpuMedian = std::min(out.cpuMedian, t.cpuMedian);
        out.gpuMedian = std::min(out.gpuMedian, t.gpuMedian);
    }
    return out;
}

/// GW2_MAPWIN: one frame at 1280x720 (or GW2_MAPWIN_SIZE), the BMP, one stats line, then quit.
void headless_capture(MapWin& m) {
    m.captured = true;
    const double elapsed = std::chrono::duration<double>(Clock::now() - m.opened).count();
    bool shot = false;
    int animRect[4] = {-1, -1, -1, -1};
    int treeRect[4] = {-1, -1, -1, -1};
    castlemist::render::WorldViewBench benchNoFol, benchNoWater, benchNoFx, benchNoMarkers, benchWind, benchNoWind, benchLow, benchMirror, benchNoMirror, benchLive, benchNoLive, benchLamps, benchNoLamps, benchMost, benchFewer;
    int particlesMost = 0, particlesFewer = 0;
    float quickMost = 0, quickFewer = 0, fxCycles[4] = {};   // of the effects alone: most, fewer; in the wind, without
    castlemist::render::WorldViewBench quick, quickNone;   // the turn other programs disturbed least, of the last pair measured
    bool benchedNoFol = false, benchedNoWater = false;
    int shaderLeft = 0;
    float shaderPrepMs = 0, stepsGpuMs = 0;
    castlemist::render::WorldViewBench bench;
    int warmFrames = 0;
    float warmWorstMs = 0, warmBuildMax = 0, warmSeconds = 0, sharpSeconds = 0;
    std::string ground;
    if (m.viewOk && m.scene) {
        int w = kSurfaceW, h = kSurfaceH;
        if (std::sscanf(castlemist::core::env::text("GW2_MAPWIN_SIZE").c_str(), "%dx%d", &w, &h) != 2 ||
            std::min(w, h) < 64 || std::max(w, h) > 8192)
            w = kSurfaceW, h = kSurfaceH;
        MoveWindow(m.surface, 0, kToolbarH, w, h, FALSE);
        m.view.resize(w, h);
        // The capture camera: the whole map, or (GW2_MAPWIN_FOCUS=animated)
        // framed on the nearest playing animated placement.
        float hint = 0;
        castlemist::render::WorldCamera cam = m.view.frame_all(&hint);
        if (m.headless->focusAnimated) m.view.focus_animated(cam);
        if (m.headless->focusProps) m.view.focus_props(cam);
        focus_effects_shot(m, cam);
        if (m.headless->focusFoliage >= 0) m.view.focus_foliage(cam, m.headless->focusFoliage, m.headless->focusForest);
        if (m.headless->focusZoneTree && focus_zone_tree_shot(m.view, m.coll.get(), cam, treeRect))
            SendMessageW(m.bColl, BM_SETCHECK, BST_CHECKED, 0);   // focus_zone_tree turned the layer on
        if (m.headless->focusHorizon) mapwin_level_camera(cam);
        // GW2_MAPWIN_FOCUS=water (In-game water shots, map-game-look-plan.md
        // §7): read here, not in the application's hook struct, so the map
        // code alone carries it.
        if (castlemist::core::env::text("GW2_MAPWIN_FOCUS") == "water") m.view.focus_water(cam);
        // GW2_MAPWIN_FOCUS=animatedclear (In-game animated-prop shots, §8): read here likewise.
        if (castlemist::core::env::text("GW2_MAPWIN_FOCUS") == "animatedclear")
            focus_animated_clear_shot(m.view, m.coll.get(), cam);
        set_camera(m, cam);
        focus_prop_shot(m);
        focus_homestead_shot(m);
        focus_marker_shot(m);
        walk_shot(m);
        glide_shot(m);
        ground = changes_shot(m);
        ground += ground_shot(m, w, h);
        ground += paths_shot(m);
        if (m.live) {
            m.live->set_follow(static_cast<MapWinFollow>(m.headless->follow));   // from the shot's camera
            run_live(m);
        }
        run_markers(m);   // for the camera of the shot
        const std::string mirror = castlemist::core::env::text("GW2_MAPWIN_MIRROR");
        m.view.show_mirror(mirror != "off");
        m.view.settle_mirror(camera(m));
        if (m.headless->fixedTime) m.view.set_time(m.headless->time);
        // Shader: everything in range is built before the shot (no budget),
        // timed apart from the interactive per-frame budget.
        if (castlemist::render::world_shading_uses_game(m.view.shading())) {
            // First as the window does it: presented frames, each building
            // within render()'s budget, until nothing in view waits (at most
            // 600 frames). The worst frame is the UI-thread stall.
            const auto w0 = Clock::now();
            for (; warmFrames < 600; ++warmFrames) {
                render_now(m);
                const auto ws = m.view.stats();
                warmWorstMs = std::max(warmWorstMs, ws.ms + ws.shaderBuildMs);
                warmBuildMax = std::max(warmBuildMax, ws.shaderBuildMs);
                if (ws.shaderPending == 0) break;
            }
            warmSeconds = std::chrono::duration<float>(Clock::now() - w0).count();
            // Then whatever is in range but out of view, with no budget.
            const auto p0 = Clock::now();
            shaderLeft = m.view.prepare_shader(camera(m), 0);
            shaderPrepMs = std::chrono::duration<float, std::milli>(Clock::now() - p0).count();
        }
        // The full-size textures around the camera, all of them (at most a minute).
        const auto s0 = Clock::now();
        render_now(m);   // the plants in view
        do {
            run_sharp(m, true);
            Sleep(5);
        } while (m.sharpQueue && !m.sharpQueue->idle() && Clock::now() - s0 < std::chrono::seconds(60));
        sharpSeconds = std::chrono::duration<float>(Clock::now() - s0).count();
        render_now(m);
        for (int i = 1, n = static_cast<int>(m.headless->run * 60); i <= n; ++i) {   // smoke rises, the wind carries it
            m.view.set_time((m.headless->fixedTime ? m.headless->time : m.clock) + i / 60.0);
            render_now(m);
        }
        shot = m.view.save_screenshot(m.headless->shotPath.c_str());
        int r[4];
        if (m.view.animated_screen_rect(camera(m), r))
            for (int k = 0; k < 4; ++k) animRect[k] = r[k];
        stepsGpuMs = m.view.stats().stepsGpuMs;   // the turns below start its count again
        if (m.headless->benchFrames > 0) {
            m.view.bench(camera(m), m.headless->benchFrames, bench);
            // The same frames without foliage: the difference is the foliage's cost.
            if (m.foliageOn) {
                m.view.set_layer(WorldLayer::Foliage, false);
                benchedNoFol = m.view.bench(camera(m), m.headless->benchFrames, benchNoFol);
                m.view.set_layer(WorldLayer::Foliage, true);
            }
            // And without the effects or the markers, in turns with them: what else the PC does then weighs on both alike.
            const auto in_turns = [&](const auto& show, castlemist::render::WorldViewBench& none) {
                constexpr int kTurns = 15;
                std::vector<castlemist::render::WorldViewBench> with(kTurns), without(kTurns);
                for (int i = 0; i < kTurns; ++i)
                    for (const bool on : {i % 2 == 0, i % 2 != 0}) {
                        show(on);
                        m.view.bench(camera(m), std::max(m.headless->benchFrames / 4, 1), (on ? with : without)[i]);
                    }
                bench = middle_bench(with);
                none = middle_bench(without);
                quick = quickest_turn(with);
                quickNone = quickest_turn(without);
                show(true);
            };
            // The cycles of the effects alone, two ways of showing them in turns, picture by picture as the window draws them.
            const auto effects_in_turns = [&](const auto& show, float out[2]) {
                std::vector<float> each[2];
                double at = m.view.time();
                for (int i = 0; i < 4 * std::max(m.headless->benchFrames, 8); ++i) {
                    show(i % 4 < 2);   // two of a kind: the first one picks by what the other left
                    m.view.set_time(at += 1 / 60.0);
                    render_now(m);
                    if (i % 2) each[i % 4 < 2 ? 0 : 1].push_back(m.view.stats().effectMcycles);
                }
                show(true);
                for (int k = 0; k < 2; ++k) {
                    std::sort(each[k].begin(), each[k].end());
                    out[k] = each[k][each[k].size() / 2];
                }
            };
            if (m.headless->wind == 1) {   // asked for by name: it takes as long as all the rest
                in_turns([&](bool on) { m.view.set_wind(on); }, benchNoWind);
                benchWind = bench;
                if (m.view.effects()) effects_in_turns([&](bool on) { m.view.set_wind(on); }, fxCycles + 2);
            }
            if (mirror == "bench") {
                in_turns([&](bool on) { m.view.show_mirror(on); }, benchNoMirror);
                benchMirror = bench;
            }
            if (m.view.markers().shown()) in_turns([&](bool on) { m.view.markers().show(on); }, benchNoMarkers);
            if (m.view.effects()) {
                in_turns([&](bool on) { m.view.set_effects(on); }, benchNoFx);
                render_now(m);   // stats() of a frame with them again
                if (const int fewer = m.headless->effectsMost; fewer > 0) {
                    const auto shows = [&](bool on) { m.view.set_effects_most(on ? 0 : static_cast<size_t>(fewer)); };
                    in_turns(shows, benchFewer);
                    benchMost = bench;
                    quickMost = quick.gpuMedian, quickFewer = quickNone.gpuMedian;
                    effects_in_turns(shows, fxCycles);
                    shows(false), render_now(m), particlesFewer = m.view.stats().particles;
                    shows(true), render_now(m), particlesMost = m.view.stats().particles;
                }
            }
            // And without the live shadows.
            if (const auto look = m.view.material_settings(); m.view.stats().liveDraws) {
                in_turns([&](bool on) {
                    castlemist::render::WorldMaterialSettings ms = look;
                    if (!on) ms.stepsOff |= castlemist::render::kStepLive | castlemist::render::kStepTouch;
                    m.view.set_material_settings(ms);
                }, benchNoLive);
                benchLive = quick;
                benchNoLive = quickNone;
                render_now(m);   // stats() of a frame with them again
            }
            // And without the shadows of the lamps.
            if (const auto look = m.view.material_settings(); m.view.stats().lampShadows) {
                in_turns([&](bool on) {
                    castlemist::render::WorldMaterialSettings ms = look;
                    if (!on) ms.stepsOff |= castlemist::render::kStepLamps;
                    m.view.set_material_settings(ms);
                }, benchNoLamps);
                benchLamps = quick;
                benchNoLamps = quickNone;
                render_now(m);
            }
            // And with the Picture choice on Low.
            if (const auto look = m.view.material_settings(); m.view.stats().pictureSteps)
                in_turns([&](bool on) {
                    castlemist::render::WorldMaterialSettings ms = look;
                    if (!on) ms.picture = castlemist::render::PictureLook::Low;
                    m.view.set_material_settings(ms);
                }, benchLow);
            // And without water: its cost (In-game: the reflection, the copies and the water draw).
            if (m.view.layer(WorldLayer::Water)) {
                m.view.set_layer(WorldLayer::Water, false);
                benchedNoWater = m.view.bench(camera(m), m.headless->benchFrames, benchNoWater);
                m.view.set_layer(WorldLayer::Water, true);
                render_now(m);   // stats() of a frame with water again
            }
        }
    }
    const auto st = m.view.stats();
    std::vector<float> add = m.addMs;
    std::sort(add.begin(), add.end());
    const float addMax = add.empty() ? 0.0f : add.back();
    const float addMedian = add.empty() ? 0.0f : add[add.size() / 2];
    std::vector<float> sadd = m.shaderAddMs;
    std::sort(sadd.begin(), sadd.end());
    const float saddMax = sadd.empty() ? 0.0f : sadd.back();
    const float saddMedian = sadd.empty() ? 0.0f : sadd[sadd.size() / 2];
    const char* shadingName = mapwin_shading_name(m.view.shading());
    char extra[2048];
    std::snprintf(extra, sizeof extra,
                  "sky=%s skyKind=%s skyMode=%d skyModes=%zu skyLayers=%d skyFlares=%d sky_s=%.2f sky_upload_ms=%.2f "
                  "shaderInstances=%d shaderDraws=%d shaderPending=%d shaderNoShader=%d shaderAnimated=%d "
                  "shaderCapped=%d shaderSkinned=%d shaderSkinModelsFailed=%d shaderSkinModelsUnskinned=%d "
                  "fog=%d filter=%d underWater=%d shaderMB=%.1f shaderModels=%d "
                  "shaderModelsFailed=%d shaderPrograms=%d shaderLightStandIns=%d "
                  "shaderLeft=%d shader_prep_ms=%.1f shader_build_ms_max=%.2f shader_batches=%zu "
                  "shader_add_ms_median=%.2f shader_add_ms_max=%.2f render_ms_max=%.2f bench_frames=%d "
                  "bench_cpu_ms=%.2f/%.2f bench_gpu_ms=%.2f/%.2f bench_wall_ms=%.2f/%.2f "
                  "warm_frames=%d warm_s=%.2f warm_frame_ms_max=%.2f warm_build_ms_max=%.2f cam=%.0f,%.0f,%.0f adapter=\"%s\" "
                  "terrainGame=%d terrainGameFallback=%d terrainAmats=%d terrainAmatsFailed=%d "
                  "terrainChunksBuilt=%d terrainChunksFailed=%d gameFog=%d shaderFoliageGame=%d shaderFoliageFading=%d "
                  "shaderFoliagePending=%d shaderFoliageNoShader=%d skyMB=%.1f eventWeather=%d billboards=%d springs=%d plantsMoved=%d "
                  "picture=%ls pictureSteps=%u ownNormalDraws=%d standInNormalDraws=%d steps_gpu_ms=%.2f ",
                  castlemist::render::world_sky_time_name(m.skyTime), castlemist::render::world_sky_kind_name(m.skyKind),
                  st.skyMode, current_sky(m).size(), st.skyLayers, st.skyFlares, m.skySeconds,
                  m.skyUploadMs, st.shaderInstances, st.shaderDraws, st.shaderPending, st.shaderNoShader,
                  st.shaderAnimated, st.shaderCapped, st.shaderSkinned, st.shaderSkinModelsFailed,
                  st.shaderSkinModelsUnskinned, st.fog ? 1 : 0, st.filterDraws, st.underWater ? 1 : 0, st.shaderMB, st.shaderModels,
                  st.shaderModelsFailed, st.shaderPrograms,
                  st.shaderLightStandIns, shaderLeft, shaderPrepMs, st.shaderBuildMsMax, sadd.size(), saddMedian, saddMax,
                  m.renderMsMax, m.headless->benchFrames, bench.cpuMedian, bench.cpuMax, bench.gpuMedian,
                  bench.gpuMax, bench.wallMedian, bench.wallMax, warmFrames, warmSeconds, warmWorstMs, warmBuildMax, m.fly.pos[0], m.fly.pos[1], m.fly.pos[2],
                  m.viewOk ? m.view.adapter().c_str() : "", st.terrainGame, st.terrainGameFallback, st.terrainAmats,
                  st.terrainAmatsFailed, st.terrainChunksBuilt, st.terrainChunksFailed, st.gameFog, st.shaderFoliageGame,
                  st.shaderFoliageFading, st.shaderFoliagePending, st.shaderFoliageNoShader, st.skyMB,
                  m.view.has_event_weather() ? (m.view.event_weather() ? 1 : 0) : -1, st.billboards, st.springs, st.plantsMoved,
                  mapwin_picture_name(m.picture), st.pictureSteps, st.ownNormalDraws, st.standInNormalDraws, stepsGpuMs);
    char fol[1024];
    std::snprintf(fol, sizeof fol,
                  "foliageInstances=%d foliagePlaced=%d foliageVisible=%d foliageDraws=%d foliageKtris=%d "
                  "foliageTiles=%d foliageCapped=%d foliageCullMs=%.2f zoneTrees=%d zoneUnlinked=%d shaderFoliage=%d "
                  "treeRect=%d,%d,%d,%d foliage=%s foliageFadeQuality=%.2f set_world_ms=%.2f foliage_grid_s=%.3f "
                  "bench_nofoliage_cpu_ms=%.2f/%.2f bench_nofoliage_gpu_ms=%.2f/%.2f "
                  "waterGame=%d waterGameState=%d waterReflDraws=%d waterMB=%.2f "
                  "bench_nowater_cpu_ms=%.2f/%.2f bench_nowater_gpu_ms=%.2f/%.2f ",
                  st.foliageInstances, st.foliagePlaced, st.foliageVisible, st.foliageDraws, st.foliageKtris,
                  st.foliageTiles, st.foliageCapped, st.foliageCullMs, st.zoneTrees, st.zoneUnlinked, st.shaderFoliage,
                  treeRect[0], treeRect[1], treeRect[2], treeRect[3],
                  !m.foliageOn ? "off" : m.foliageShow == castlemist::render::FoliageShow::All ? "all" : "colliders",
                  m.view.foliage_fade_quality_scale(), m.setWorldMs, m.foliageGridSeconds, benchedNoFol ? benchNoFol.cpuMedian : 0.0f,
                  benchedNoFol ? benchNoFol.cpuMax : 0.0f, benchedNoFol ? benchNoFol.gpuMedian : 0.0f,
                  benchedNoFol ? benchNoFol.gpuMax : 0.0f, st.waterGame, st.waterGameState, st.waterReflDraws,
                  st.waterMB, benchedNoWater ? benchNoWater.cpuMedian : 0.0f,
                  benchedNoWater ? benchNoWater.cpuMax : 0.0f, benchedNoWater ? benchNoWater.gpuMedian : 0.0f,
                  benchedNoWater ? benchNoWater.gpuMax : 0.0f);
    const castlemist::world::WindNow blows = m.view.wind_now();
    char fx[3500];
    std::snprintf(fx, sizeof fx,
                  "effects=%d effectModelsFound=%zu effectModels=%d effectPlacements=%d effectsShown=%d particles=%d lights=%d lightsShown=%d volumeLights=%d volumeLightsShown=%d volumeMB=%.1f portalLights=%d weather=%d weatherShown=%d effectFill=%.1f effectMs=%.2f "
                  "effects_s=%.2f bench_noeffects_cpu_ms=%.2f/%.2f bench_noeffects_gpu_ms=%.2f/%.2f "
                  "bench_noeffects_wall_ms=%.2f/%.2f bench_nomarkers_cpu_ms=%.2f/%.2f bench_nomarkers_gpu_ms=%.2f/%.2f "
                  "wind=%.0f,%.0f,%.0f bench_wind_ms=%.2f/%.2f/%.2f bench_nowind_ms=%.2f/%.2f/%.2f bench_wind_mcycles=%.2f/%.2f "
                  "bench_most_ms=%.2f/%.2f/%.2f bench_fewer_ms=%.2f/%.2f/%.2f bench_most_mcycles=%.2f/%.2f bench_most_quickest_gpu_ms=%.2f/%.2f particles_most=%d/%d effects_mcycles=%.2f/%.2f effects_wind_mcycles=%.2f/%.2f bench_lowpicture_cpu_ms=%.2f/%.2f bench_lowpicture_gpu_ms=%.2f/%.2f bench_quickest_cpu_ms=%.2f/%.2f bench_quickest_gpu_ms=%.2f/%.2f "
                  "bench_live_ms=%.2f/%.2f bench_nolive_ms=%.2f/%.2f liveCasters=%d liveDraws=%d liveMs=%.2f bench_lamps_ms=%.2f/%.2f bench_nolamps_ms=%.2f/%.2f lampShadows=%d lampCasters=%d lampPictures=%d lampDraws=%d sharpTextures=%d sharpMB=%.1f sharp_s=%.2f homestead=%zu/%zu shadows=%d shadowMB=%.1f shadow_s=%.3f stateRows=%zu state=\"%.200s\" propsThere=%lld states_s=%.3f "
                  "mirrorPoints=%d mirrorPoint=%d mirrorMaterials=%d mirrorMB=%.1f mirrorMs=%.2f bench_mirror_ms=%.2f/%.2f/%.2f bench_nomirror_ms=%.2f/%.2f/%.2f ",
                  st.effects ? 1 : 0, m.effectModels.size(), st.effectModels, st.effectPlacements, st.effectsShown, st.particles, st.lights, st.lightsShown, st.volumeLights, st.volumeLightsShown, st.volumeMB, st.portalLights, st.weather, st.weatherShown,
                  st.effectFill, st.effectMs, m.effectsSeconds, benchNoFx.cpuMedian, benchNoFx.cpuMax, benchNoFx.gpuMedian, benchNoFx.gpuMax,
                  benchNoFx.wallMedian, benchNoFx.wallMax, benchNoMarkers.cpuMedian, benchNoMarkers.cpuMax,
                  benchNoMarkers.gpuMedian, benchNoMarkers.gpuMax,
                  blows.dir[0] * blows.force(), blows.dir[1] * blows.force(), blows.dir[2] * blows.force(), benchWind.cpuMedian, benchWind.gpuMedian, benchWind.wallMedian,
                  benchNoWind.cpuMedian, benchNoWind.gpuMedian, benchNoWind.wallMedian, benchWind.cyclesMedian, benchNoWind.cyclesMedian,
                  benchMost.cpuMedian, benchMost.gpuMedian, benchMost.wallMedian, benchFewer.cpuMedian, benchFewer.gpuMedian, benchFewer.wallMedian,
                  benchMost.cyclesMedian, benchFewer.cyclesMedian, quickMost, quickFewer, particlesMost, particlesFewer,
                  fxCycles[0], fxCycles[1], fxCycles[2], fxCycles[3], benchLow.cpuMedian, benchLow.cpuMax, benchLow.gpuMedian, benchLow.gpuMax,
                  quick.cpuMedian, quickNone.cpuMedian, quick.gpuMedian, quickNone.gpuMedian,
                  benchLive.cpuMedian, benchLive.gpuMedian, benchNoLive.cpuMedian, benchNoLive.gpuMedian, st.liveCasters, st.liveDraws, st.liveMs,
                  benchLamps.cpuMedian, benchLamps.gpuMedian, benchNoLamps.cpuMedian, benchNoLamps.gpuMedian, st.lampShadows, st.lampCasters, st.lampPictures, st.lampDraws,
                  st.sharpTextures, st.sharpMB, sharpSeconds,
                  m.homeReport ? m.homeReport->placed : 0, m.homeReport ? m.homeReport->total : 0,
                  st.shadows ? 1 : 0, st.shadowMB, m.shadows ? m.shadows->seconds() : 0.0,
                  m.choices ? m.choices->rows.size() : size_t(0), mapwin_state_words(m.mapFileId).c_str(),
                  static_cast<long long>(m.choices ? std::count_if(m.shown.prop.begin(), m.shown.prop.end(), [](uint8_t p) { return p != 0; })
                                                   : m.scene ? static_cast<std::ptrdiff_t>(m.scene->props.size()) : 0),
                  m.choicesSeconds, st.mirrorPoints, st.mirrorPoint, st.mirrorMaterials, st.mirrorMB, st.mirrorMs, benchMirror.cpuMedian, benchMirror.gpuMedian,
                  benchMirror.wallMedian, benchNoMirror.cpuMedian, benchNoMirror.gpuMedian, benchNoMirror.wallMedian);
    char line[7424];
    std::snprintf(line, sizeof line,
                  "map=%u ok=%d models=%zu loaded=%d failed=%d empty=%d props=%zu visible=%d draws=%d ktris=%d ms=%.2f "
                  "chunks=%d collisionTris=%zu warnings=%zu ground_s=%.3f groundtex_s=%.2f world_s=%.2f collision_s=%.2f models_s=%.2f total_s=%.2f "
                  "add_batches=%zu add_ms_median=%.2f add_ms_max=%.2f "
                  "shading=%s time=%.2f textures=%d textureMB=%.1f texturesFailed=%d animated=%d unresolvedClips=%d clipsFailedDecode=%d "
                  "chunksUntextured=%d materialsUntextured=%d waterPreset=%d animRect=%d,%d,%d,%d "
                  "swappedProps=%d swapSets=%d %s%s%sshot=%d timeout=%d error=\"%s\"\n",
                  m.mapFileId, (m.scene && m.viewOk) ? 1 : 0, models_total(m), st.modelsLoaded, st.modelsFailed, st.modelsEmpty,
                  m.scene ? m.scene->props.size() : size_t(0), st.visible, st.draws, st.ktris, st.ms, st.chunks,
                  m.coll ? m.coll->triangle_count() : size_t(0), m.scene ? m.scene->warnings.size() : size_t(0),
                  m.groundSeconds, m.groundTexturedSeconds, m.worldSeconds, m.collSeconds, m.modelsSeconds, elapsed, add.size(), addMedian, addMax,
                  shadingName,
                  m.view.time(), st.textures, st.textureMB, st.texturesFailed, st.animated, st.unresolvedClips, st.clipsFailedDecode,
                  st.chunksUntextured, st.materialsUntextured, st.waterPreset ? 1 : 0, animRect[0], animRect[1],
                  animRect[2], animRect[3], st.swappedProps, st.swapSets, extra, fol, fx, shot ? 1 : 0,
                  elapsed >= kHeadlessTimeout ? 1 : 0, m.error.c_str());
    if (std::ofstream f(m.headless->statsPath, std::ios::binary); f) {
        f << line << ground;
        flight_shots(m, f);
    }
    if (m.headless->quitWindow) PostMessageW(m.headless->quitWindow, WM_CLOSE, 0, 0);
}

void maybe_capture(MapWin& m) {
    if (!m.headless || m.captured) return;
    const double elapsed = std::chrono::duration<double>(Clock::now() - m.opened).count();
    const bool failed = !m.error.empty() && !m.scene;
    const bool modelsDone = m.scene && (m.modelsArrived >= models_total(m) ||
                                        (m.workers > 0 && m.workersDone >= m.workers));
    const bool texturesDone = m.terrainTexThreads == 0;
    const bool skyDone = !m.skyStarted || m.skyDone;
    // Shader: the traced game materials too (every worker done, or all models in).
    const bool shaderDone = !m.headless->shader || !m.scene || m.scene->models.empty() ||
                            (m.shaderStarted && (m.shaderArrived >= models_total(m) ||
                                                 (m.shaderWorkers > 0 && m.shaderWorkersDone >= m.shaderWorkers))) &&
                            (!m.terrainGameStarted || m.terrainGameDone);
    // The colour layers' textures come after the models: the workers' last posts.
    const bool layersDone = !modelsDone || m.workers <= 0 || m.workersDone >= m.workers;
    if (!failed && modelsDone) run_effects(m);
    const bool effectsDone = !m.headless->effects || (m.effectLoads.size() >= m.effectModels.size() && (m.weatherIn || !m.effectQueue));
    const bool flown = !castlemist::core::env::text("GW2_MAPWIN_FLIGHT").empty();
    if (flown && m.markers) m.markers->want();
    const bool markersDone = !m.markers || (!m.headless->markers && !flown) || (m.markers->settled() && (!flown || m.markers->flights()));
    const bool shadowsDone = !m.headless->shadows || !m.shadows || m.shadows->settled();
    // A game that never comes does not hold the shot up for good.
    const bool liveDone = !m.live || elapsed > 60 || m.live->state() == MapWinLiveState::Here || m.live->state() == MapWinLiveState::Elsewhere;
    if (failed || (modelsDone && m.collDone && texturesDone && layersDone && skyDone && shaderDone && effectsDone && markersDone && shadowsDone && liveDone) || elapsed >= kHeadlessTimeout)
        headless_capture(m);
}

/// Decodes @p scene's ground textures and decals that no thread has yet.
void start_terrain_textures(MapWin& m, std::shared_ptr<Gw2Dat> dat, std::shared_ptr<const castlemist::world::WorldScene> scene) {
    if (!m.claims) m.claims = std::make_shared<MapWinTextureClaims>();
    ++m.terrainTexThreads;
    mapwin_start_terrain_textures(m.wnd, m.gen, std::move(dat), std::move(scene), m.claims);
}

/// The ground alone, a moment after the open: drawn, and flown over, until the scene takes its place (on_world).
void on_ground(MapWin& m, std::unique_ptr<MapWinGroundMsg> r) {
    if (m.scene || !m.error.empty() || !m.viewOk) return;
    m.ground = std::move(r->scene);
    m.view.set_world(*m.ground);
    apply_layer_buttons(m);
    if (m.startCamera) m.fly = *m.startCamera;
    else frame_map(m);
    m.groundCamera = m.fly;
    start_terrain_textures(m, std::move(r->dat), m.ground);
    m.stage = L"Map " + std::to_wstring(m.mapFileId) + L": the ground is here, loading the rest...";
    m.dirty = true;
    update_status(m);
}

/// The map as it looks on a normal day, or as startState says.
void start_shown(MapWin& m, std::shared_ptr<const castlemist::world::MapChoices> choices) {
    m.choices = std::move(choices);
    EnableWindow(m.bStates, m.choices != nullptr);
    if (!m.choices) return;
    std::string why;
    if (!castlemist::world::shown_by_words(*m.scene, *m.choices, m.startState, m.shown, why)) {
        if (m.headless) m.error = "GW2_MAPWIN_STATE: " + why;
        m.shown = castlemist::world::show_normal_day(*m.scene, *m.choices);
    }
    apply_shown(m, false);
}

void on_world(MapWin& m, std::unique_ptr<MapWinWorldMsg> r) {
    m.worldSeconds = r->seconds;
    m.choicesSeconds = r->choicesSeconds;
    if (!r->scene) {
        m.error = r->error;
        m.stage = L"Load failed: " + widen(r->error);
        SetWindowTextW(m.warnEdit, m.stage.c_str());
        update_status(m);
        maybe_capture(m);
        return;
    }
    m.scene = std::move(r->scene);
    // Someone already flying over the ground is left where they are.
    const bool flown = m.ground && !m.headless && (!same_place(m.fly, m.groundCamera));
    const bool hadGround = m.ground != nullptr;
    m.ground.reset();
    m.firstHome = r->firstHome;
    if (r->homestead) {
        m.homeReport = std::move(r->homestead);
        m.homeCount = widen(castlemist::world::homestead_summary(*m.homeReport));
        for (HWND b : {m.bHome, m.bHomeFrame}) EnableWindow(b, m.homeReport->placed > 0);
        refresh_home_text(m);
    }
    m.foliageGridSeconds = r->foliageSeconds;
    if (m.viewOk) {
        // The grid was built on the worker: set_world only takes it over (< 50 ms, spec Performance).
        const auto t0 = Clock::now();
        tell_clips(m, r->choices.get());
        m.view.set_world(*m.scene, std::move(r->foliage), std::move(r->groundDecals), hadGround);
        m.setWorldMs = std::chrono::duration<float, std::milli>(Clock::now() - t0).count();
        start_shown(m, std::move(r->choices));
        apply_layer_buttons(m);
        if (!flown) {
            // Not again after the ground: its props can reach so far out that the view would jump far back.
            if (!hadGround || m.headless) frame_map(m);
            if (m.startCamera) m.fly = *m.startCamera;
            else if (m.homestead) frame_homestead(m);
        }
        if (MapLookAt at; g_look_at.take(m.mapFileId, m.gen, at)) go_to(m, at);
    }
    refresh_warnings(m);
    wchar_t buf[256];
    swprintf(buf, 256, L"Map %u: world in %.1f s, %zu models, %zu props, %zu warnings; loading models...", m.mapFileId,
             r->seconds, m.scene->models.size(), m.scene->props.size(), m.scene->warnings.size());
    m.stage = buf;
    mapwin_start_collision(m.wnd, m.gen, m.scene);
    // Textures: the terrain thread starts first so it claims the terrain's;
    // each model worker then decodes the diffuse textures nobody claimed yet.
    if (!m.claims) m.claims = std::make_shared<MapWinTextureClaims>();
    m.dat = r->dat;
    give_mirror_files(m);
    if (r->dat) {
        mapwin_start_sky(m.wnd, m.gen, r->dat, m.scene, m.mapFileId);
        m.skyStarted = true;
        start_terrain_textures(m, r->dat, m.scene);
    }
    if (!m.scene->models.empty()) {
        m.queue = std::make_shared<MapWinModelQueue>(m.scene, m.fly.pos, m.choices.get());
        for (int k = 0; k < 3; ++k) m.reorderPos[k] = m.fly.pos[k];
        m.lastReorder = Clock::now();
        m.workers = mapwin_start_models(m.wnd, m.gen, std::move(r->dat), m.queue, m.claims, m.homeStands, m.datPath);
    }
    if (m.viewOk && castlemist::render::world_shading_uses_game(m.view.shading())) start_shader_pool(m);
    if (m.viewOk && m.view.shading() == castlemist::render::WorldShading::InGame) start_terrain_game(m);
    m.dirty = true;
    update_status(m);
    maybe_capture(m);
}

void on_collision(MapWin& m, std::unique_ptr<MapWinCollisionMsg> r) {
    m.collDone = true;
    m.coll = std::move(r->index);
    if (m.coll && m.choices) m.coll->hide_things(castlemist::world::open_collision(*m.scene, m.shown));
    m.collSeconds = r->seconds;
    m.walker.reset();
    const bool any = m.coll && !m.coll->empty();
    EnableWindow(m.bWalk, any ? TRUE : FALSE);
    if (!r->error.empty()) {
        flash(m, L"Collision build failed: " + widen(r->error) + L"; Walk is off.", 30);
        return;
    }
    wchar_t buf[160];
    if (any)
        swprintf(buf, 160, L"Collision ready (%zu triangles, %.1f s): Walk is available (Tab).", m.coll->triangle_count(),
                 r->seconds);
    else
        swprintf(buf, 160, L"This map has no collision: Walk is off.");
    flash(m, buf, 8);
}

/// The terrain-texture thread's batches: uploaded (and timed) like a model batch.
void on_textures(MapWin& m, std::unique_ptr<MapWinTexturesMsg> r) {
    if (!r->textures.empty() && m.viewOk) {
        const auto t0 = Clock::now();
        m.view.add_textures(r->textures);
        m.addMs.push_back(std::chrono::duration<float, std::milli>(Clock::now() - t0).count());
        m.dirty = true;
    }
    if (r->done && --m.terrainTexThreads == 0)
        m.groundTexturedSeconds = std::chrono::duration<double>(Clock::now() - m.opened).count();
    maybe_capture(m);
}

void on_sky(MapWin& m, std::unique_ptr<MapWinSkyMsg> r) {
    m.skyDone = true;
    m.skySeconds = r->seconds;
    m.skyWarnings = std::move(r->warnings);
    m.sky = std::move(r->modes);
    m.skyApproxWarnings = std::move(r->approxWarnings);
    m.skyApprox = std::move(r->approxModes);
    m.skyLive = std::move(r->live);
    if (m.viewOk) {
        const auto t0 = Clock::now();
        show_sky(m);
        m.skyUploadMs = std::chrono::duration<float, std::milli>(Clock::now() - t0).count();
    }
    refresh_warnings(m);
    m.dirty = true;
    maybe_capture(m);
}

void on_shader(MapWin& m, std::unique_ptr<MapWinShaderMsg> r) {
    if (!r->batch.empty() || !r->textures.empty()) {
        if (m.viewOk) {
            const auto t0 = Clock::now();
            m.view.add_textures(r->textures);
            m.view.add_game_materials(r->batch);
            m.shaderAddMs.push_back(std::chrono::duration<float, std::milli>(Clock::now() - t0).count());
        }
        m.shaderArrived += r->batch.size();
        for (auto& g : r->batch) m.gameLoads.push_back(std::move(g));
        m.dirty = true;
    }
    if (r->terrainDone) m.terrainGameDone = true;
    if (!r->terrain.empty()) {
        if (m.viewOk) m.view.add_terrain_game_materials(r->terrain);
        for (auto& t : r->terrain) m.terrainLoads.push_back(std::move(t));
        m.dirty = true;
    }
    for (auto& l : r->water) {
        if (m.viewOk) m.view.add_water_game_material(l);
        m.waterLoads.push_back(std::move(l));
        m.dirty = true;
    }
    if (r->workerDone) ++m.shaderWorkersDone;
    maybe_capture(m);
}

void on_models(MapWin& m, std::unique_ptr<MapWinModelsMsg> r) {
    if (!r->batch.empty() || !r->textures.empty()) {
        if (m.viewOk) {
            // Textures first, so the batch's models find theirs; both count
            // in the batch's UI-thread time. The textures are not kept (a
            // device reset does not restore them).
            const auto t0 = Clock::now();
            m.view.add_textures(r->textures);
            m.view.add_models(r->batch);
            m.addMs.push_back(std::chrono::duration<float, std::milli>(Clock::now() - t0).count());
        }
        m.modelsArrived += r->batch.size();
        for (const auto& p : r->batch) {
            if (!p.preview || (p.preview->clouds.empty() && p.preview->effectLights.empty() && p.preview->lightning.empty())) continue;
            m.effectModels.push_back(p.model);
            if (m.effectQueue) m.effectQueue->add(p.model);
        }
        for (auto& p : r->batch) m.models.push_back(std::move(p));
        m.dirty = true;
        if (float centre[3], radius; m.placeProp >= 0 && m.viewOk && m.view.prop_sphere(static_cast<uint32_t>(m.placeProp), centre, radius)) {
            const uint32_t prop = static_cast<uint32_t>(std::exchange(m.placeProp, -1));
            if (m.pickProp == static_cast<int>(prop) && same_place(m.fly, m.placeCamera)) mapwin_show_prop(m.scene->props[prop].model, prop);
        }
    }
    if (r->workerDone) ++m.workersDone;
    if (m.scene && (m.modelsArrived >= models_total(m) || (m.workers && m.workersDone >= m.workers))) {
        if (m.modelsSeconds == 0)
            m.modelsSeconds = std::chrono::duration<double>(Clock::now() - m.opened).count() - m.worldSeconds;
        const auto st = m.view.stats();
        wchar_t buf[256];
        // One without a mesh is loaded: its particles or sounds are all it has.
        swprintf(buf, 256, L"Map %u: %d models loaded, %d failed (models %.1f s after the world)", m.mapFileId,
                 st.modelsLoaded + st.modelsEmpty, st.modelsFailed, m.modelsSeconds);
        m.stage = buf;
        if (!m.warningsFinal) {   // once the last model is in, the view's warnings are settled
            m.warningsFinal = true;
            refresh_warnings(m);
            count_unread_decorations(m);
        }
    }
    maybe_capture(m);
}

void on_effects(MapWin& m, std::unique_ptr<MapWinEffectsMsg> r) {
    if (m.viewOk) {
        m.view.add_textures(r->textures);
        m.view.add_effects(r->batch);
    }
    for (auto& l : r->batch) m.effectLoads.push_back(std::move(l));
    if (r->weather) m.weatherIn = true;
    if (m.effectLoads.size() >= m.effectModels.size())
        m.effectsSeconds = std::chrono::duration<double>(Clock::now() - m.opened).count();
    m.dirty = true;
    maybe_capture(m);
}

void tick(MapWin& m) {
    const auto now = Clock::now();
    const float dt = std::chrono::duration<float>(now - m.lastTick).count();
    m.lastTick = now;
    take_mounts(m);
    if (!run_flight(m, dt) && (m.scene || m.ground)) {
        if (m.walking && m.walker) {
            const float before[3] = {m.fly.pos[0], m.fly.pos[1], m.fly.pos[2]};
            const castlemist::world::WalkResult r = walk_on(m, dt);
            if (m.shake.step(m.walker->traveler().now(), dt)) m.dirty = true;
            if (r.gaveUp) {
                flash(m, L"Walk: fell through the map and found no ground to recover to; back to Fly.", 10);
                enter_fly(m);
            } else if (r.recovered) {
                flash(m, L"Walk: fell through; returned to the last safe spot.");
            }
            if (before[0] != m.fly.pos[0] || before[1] != m.fly.pos[1] || before[2] != m.fly.pos[2]) m.dirty = true;
        } else if (fly_step(m.fly, m.keys, dt)) {
            m.dirty = true;
        }
    }
    run_body(m);
    run_sounds(m);
    run_effects(m);
    run_live(m);
    run_markers(m);
    run_tools(m);
    run_changes(m);
    run_paths(m, dt);
    run_shadows(m);
    run_sharp(m);
    // Stream around the live camera: re-sort what the pool has not taken yet.
    if (m.queue && now - m.lastReorder >= std::chrono::duration<double>(kReorderSeconds)) {
        const float dx = m.fly.pos[0] - m.reorderPos[0], dy = m.fly.pos[1] - m.reorderPos[1],
                    dz = m.fly.pos[2] - m.reorderPos[2];
        if (dx * dx + dy * dy + dz * dz > kReorderDistance * kReorderDistance) {
            if (m.queue->queue.remaining() == 0) {
                m.queue.reset();   // all taken; the workers keep their own reference
            } else {
                m.queue->queue.reorder(m.fly.pos);
                for (int k = 0; k < 3; ++k) m.reorderPos[k] = m.fly.pos[k];
            }
        }
        if (m.shaderQueue) {   // the shader pool follows the camera the same way
            const float sx = m.fly.pos[0] - m.shaderReorderPos[0], sy = m.fly.pos[1] - m.shaderReorderPos[1],
                        sz = m.fly.pos[2] - m.shaderReorderPos[2];
            if (sx * sx + sy * sy + sz * sz > kReorderDistance * kReorderDistance) {
                if (m.shaderQueue->queue.remaining() == 0) {
                    m.shaderQueue.reset();
                } else {
                    m.shaderQueue->queue.reorder(m.fly.pos);
                    for (int k = 0; k < 3; ++k) m.shaderReorderPos[k] = m.fly.pos[k];
                }
            }
        }
        m.lastReorder = now;
    }
    // Shader: game materials still to build in range keep the frames coming
    // (render() builds a few per frame within its budget).
    if (m.viewOk && castlemist::render::world_shading_uses_game(m.view.shading()) &&
        m.view.stats().shaderPending > 0)
        m.dirty = true;
    // The material clock. A fixed headless time was set once at open and never
    // changes, so nothing to do; otherwise it runs while Motion is on.
    if (m.viewOk && !(m.headless && m.headless->fixedTime)) {
        m.clock = mapwin_clock_step(m.clock, dt, SendMessageW(m.bMotion, BM_GETCHECK, 0, 0) == BST_CHECKED);
        m.view.set_time(m.clock);
        if (m.view.animating()) m.dirty = true;
    }
    if (m.viewOk && m.view.fading()) m.dirty = true;
    if (m.dirty && IsWindowVisible(m.wnd) && !IsIconic(m.wnd)) render_now(m);
}

void clear_keys(MapWin& m) {
    for (bool& k : m.keys) k = false;
    for (bool& k : m.moves) k = false;
    for (bool& k : m.tapped) k = false;
}

void pick_at(MapWin& m, int x, int y) {
    if (!m.scene || !m.viewOk) return;
    if (const int sign = m.view.markers().pick(x, y); sign >= 0 && m.markers) {   // signs lie over the props
        m.markers->choose(sign);
        if (const MapWinMarkerRow* row = m.markers->chosen_row()) flash(m, mapwin_marker_words(*row), 15);
        return;
    }
    int i = m.view.pick(x, y, shown_camera(m));
    if (i >= 0 && static_cast<size_t>(i) < m.scene->props.size())   // a figure is its stand
        if (const uint32_t on = m.scene->props[static_cast<size_t>(i)].on; on < m.scene->props.size()) i = static_cast<int>(on);
    if (i < 0 || static_cast<size_t>(i) >= m.scene->props.size()) {
        flash(m, L"Nothing picked (props must be loaded and the Props layer on).");
        return;
    }
    // A decoration with states: the click switches it, as in the game. With the prop list open the first click
    // chooses it there, and one more switches it.
    const auto prop = static_cast<uint32_t>(i);
    const auto click_switches = [&] {
        const int next = mapwin_next_state(mapwin_piece_states(prop));
        if (next < 0 || !mapwin_switch_piece(prop, next)) return false;
        flash(m, L"Switched to: " + widen(mapwin_piece_words(mapwin_piece_states(prop))), 6);
        return true;
    };
    if (m.pickProp == i && click_switches()) return;
    if (m.bare && mapwin_host_hooks().prop_picked && mapwin_host_hooks().prop_picked(prop)) return;
    if (click_switches()) return;
    const uint32_t mi = m.scene->props[static_cast<size_t>(i)].model;
    const uint32_t fid = mi < m.scene->models.size() ? m.scene->models[mi].fileId : 0;
    wchar_t buf[160];
    swprintf(buf, 160, L"Picked prop %d: model fileId %u (opened in the main window).", i, fid);
    flash(m, buf, 10);
    navigate_to_file_id(fid);
}

LRESULT CALLBACK SurfaceProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    MapWin* m = g_mw;
    if (!m || m->surface != hwnd) return DefWindowProcW(hwnd, msg, wparam, lparam);
    if (flight_input(*m, msg, wparam)) return 0;
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        EndPaint(hwnd, &ps);
        m->dirty = true;
        return 0;
    }
    case WM_SIZE:
        if (m->viewOk) m->view.resize(LOWORD(lparam), HIWORD(lparam));
        m->dirty = true;
        return 0;
    case WM_GETDLGCODE: return DLGC_WANTALLKEYS;
    case WM_KEYDOWN:
    case WM_KEYUP: {
        const bool down = msg == WM_KEYDOWN;
        const int k = map_win_key(static_cast<unsigned>(wparam));
        if (k >= 0) m->keys[k] = down;
        if (const int move = map_win_move_key(static_cast<unsigned>(wparam)); move >= 0) {
            m->moves[move] = down;
            m->tapped[move] |= down && m->walking;
        }
        if (down && !(lparam & (1 << 30))) {   // first press, not auto-repeat
            if (const auto ride = map_win_ride_key(static_cast<unsigned>(wparam)); ride && m->walking) get_on(*m, *ride);
            switch (wparam) {
            case VK_TAB: if (m->walking) enter_fly(*m); else enter_walk(*m); break;
            case 'F': frame_map(*m); break;
            case 'G':
                if (m->bare && GetKeyState(VK_CONTROL) < 0 && mapwin_host_hooks().find_place) mapwin_host_hooks().find_place();
                break;
            case 'N':
            case 'P':
            case VK_ESCAPE:
                if (wparam == VK_ESCAPE && m->tools.measuring) {   // that first, and the choices stay
                    mapwin_measure(false);
                    break;
                }
                if (wparam == VK_ESCAPE && m->paths && m->paths->drawing() >= 0) {
                    m->paths->draw(std::nullopt);
                    break;
                }
                if (wparam == VK_ESCAPE) m->tools.set_goal(std::nullopt);
                if (wparam == VK_ESCAPE && m->markers) m->markers->choose(-1);
                if (m->bare && mapwin_host_hooks().prop_step)
                    mapwin_host_hooks().prop_step(wparam == 'N' ? 1 : wparam == 'P' ? -1 : 0);
                break;
            }
        }
        return 0;
    }
    case WM_KILLFOCUS: clear_keys(*m); return 0;
    case WM_RBUTTONDOWN:
        SetFocus(hwnd);
        m->rdrag = true;
        m->last = {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        SetCapture(hwnd);
        return 0;
    case WM_RBUTTONUP:
        m->rdrag = false;
        if (!m->lpress) ReleaseCapture();
        return 0;
    case WM_LBUTTONDOWN:
        SetFocus(hwnd);
        m->lpress = true;
        m->ldown = {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        SetCapture(hwnd);
        return 0;
    case WM_LBUTTONUP: {
        const bool was = m->lpress;
        m->lpress = false;
        if (!m->rdrag) ReleaseCapture();
        const int x = GET_X_LPARAM(lparam), y = GET_Y_LPARAM(lparam);
        if (was && std::abs(x - m->ldown.x) <= 4 && std::abs(y - m->ldown.y) <= 4) {
            if (!m->tools.measuring && m->paths && m->paths->drawing() >= 0) {
                if (m->viewOk)
                    if (const std::wstring why = m->paths->click(paths_frame(*m, 0), x, y); !why.empty()) flash(*m, why);
            } else if (!m->tools.measuring) pick_at(*m, x, y);
            else if (m->scene && m->viewOk)
                if (const std::wstring why = m->tools.click(tools_frame(*m), x, y); !why.empty()) flash(*m, why);
        }
        return 0;
    }
    case WM_CAPTURECHANGED:
        m->rdrag = m->lpress = false;
        return 0;
    case WM_SETCURSOR:
        if (!(m->tools.measuring || (m->paths && m->paths->drawing() >= 0)) || LOWORD(lparam) != HTCLIENT) break;
        SetCursor(LoadCursorW(nullptr, IDC_CROSS));
        return TRUE;
    case WM_MOUSEMOVE:
        m->tools.pointer(GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam));
        if (m->tools.watch) {
            TRACKMOUSEEVENT leave{sizeof(leave), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&leave);
        }
        if (m->rdrag) {
            const POINT p{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
            const float dx = static_cast<float>(p.x - m->last.x), dy = static_cast<float>(p.y - m->last.y);
            m->last = p;
            if (dx != 0 || dy != 0) {
                if (m->walking) walk_mouse(m->fly, dx, dy);   // no roll while walking
                else fly_mouse(m->fly, dx, dy);
                m->dirty = true;
            }
        } else if (m->markers && m->viewOk) {
            const int sign = m->view.markers().pick(GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam));
            if (m->markers->hover(sign) && sign >= 0) {
                TRACKMOUSEEVENT leave{sizeof(leave), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&leave);
            }
        }
        return 0;
    case WM_MOUSELEAVE:
        m->tools.pointer_left();
        if (m->markers) m->markers->hover(-1);
        return 0;
    case WM_MOUSEWHEEL: {
        const float notches = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wparam)) / WHEEL_DELTA;
        if (m->walking && m->bodyThere && !m->keys[MW_FAST]) {
            m->walker->behind().wheel(notches);
            if (!m->headless) write_ui_pref_dword(kCameraPref, mapwin_camera_pref(m->walker->behind().wanted()));
            m->dirty = true;
        } else if (m->walking) m->walkFast = std::clamp(m->walkFast * std::pow(1.25f, notches), castlemist::world::kFootRun, 20000.0f);
        else fly_adjust_speed(m->fly, notches);
        return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

void destroy_state(HWND hwnd) {
    if (!g_mw || g_mw->wnd != hwnd) return;
    if (g_mw->headless && !g_mw->captured) {
        // Closed (by hand, or with the main window) before the capture: say
        // so in the stats line rather than leaving no trace of the run.
        g_mw->error = "window closed before the capture";
        g_mw->viewOk = false;   // no render while being destroyed; ok=0
        headless_capture(*g_mw);
    }
    mapwin_next_generation();   // stop every worker of this window; late posts are dropped
    g_look_at.closed(g_mw->gen);   // its start point goes with it
    // Payloads already queued for this window would be discarded with it,
    // unfreed: take them out now. (Range: WORLD..SHADER, all six; then the two outside it.)
    static_assert(WM_APP_MAPWIN_MODELS > WM_APP_MAPWIN_WORLD && WM_APP_MAPWIN_COLLISION > WM_APP_MAPWIN_MODELS &&
                  WM_APP_MAPWIN_TEXTURES == WM_APP_MAPWIN_COLLISION + 1 &&
                  WM_APP_MAPWIN_SKY == WM_APP_MAPWIN_TEXTURES + 1 && WM_APP_MAPWIN_SHADER == WM_APP_MAPWIN_SKY + 1);
    MSG q;
    while (take_posted(q, hwnd, WM_APP_MAPWIN_WORLD, WM_APP_MAPWIN_SHADER))
        mapwin_free_payload(q.message, q.lParam);
    for (const UINT msg : {WM_APP_MAPWIN_EFFECTS, WM_APP_MAPWIN_GROUND})
        while (take_posted(q, hwnd, msg, msg)) mapwin_free_payload(q.message, q.lParam);
    refuse_file_drops(hwnd);
    g_mw->frames.reset();
    KillTimer(hwnd, TIMER_MW_STATUS);
    const bool hosted = g_mw->bare;
    delete g_mw;
    g_mw = nullptr;
    // The shell's Map window goes with the view it hosted.
    if (hosted && mapwin_host_hooks().closed) mapwin_host_hooks().closed();
}

/// Takes ownership of a worker payload; null unless it belongs to this window.
template <class T>
std::unique_ptr<T> take(LPARAM lparam, const MapWin* m) {
    std::unique_ptr<T> p(reinterpret_cast<T*>(lparam));
    if (!p || !m || p->gen != m->gen || mapwin_generation() != m->gen) return nullptr;
    return p;
}

LRESULT CALLBACK MapWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    MapWin* m = (g_mw && g_mw->wnd == hwnd) ? g_mw : nullptr;
    switch (msg) {
    case WM_APP_MAPWIN_GROUND:
        if (auto r = take<MapWinGroundMsg>(lparam, m)) on_ground(*m, std::move(r));
        return 0;
    case WM_APP_MAPWIN_WORLD:
        if (auto r = take<MapWinWorldMsg>(lparam, m)) on_world(*m, std::move(r));
        return 0;
    case WM_APP_MAPWIN_COLLISION:
        if (auto r = take<MapWinCollisionMsg>(lparam, m)) on_collision(*m, std::move(r));
        return 0;
    case WM_APP_MAPWIN_MODELS:
        if (auto r = take<MapWinModelsMsg>(lparam, m)) on_models(*m, std::move(r));
        return 0;
    case WM_APP_MAPWIN_TEXTURES:
        if (auto r = take<MapWinTexturesMsg>(lparam, m)) on_textures(*m, std::move(r));
        return 0;
    case WM_APP_MAPWIN_SKY:
        if (auto r = take<MapWinSkyMsg>(lparam, m)) on_sky(*m, std::move(r));
        return 0;
    case WM_APP_MAPWIN_SHADER:
        if (auto r = take<MapWinShaderMsg>(lparam, m)) on_shader(*m, std::move(r));
        return 0;
    case WM_APP_MAPWIN_EFFECTS:
        if (auto r = take<MapWinEffectsMsg>(lparam, m)) on_effects(*m, std::move(r));
        return 0;
    case WM_SIZE:
        if (wparam == SIZE_MINIMIZED) return 0;   // keep the surface (and swap chain) at its size
        if (m) layout(*m);
        return 0;
    case WM_GETMINMAXINFO: {
        auto* mm = reinterpret_cast<MINMAXINFO*>(lparam);
        mm->ptMinTrackSize = {640, 360};
        return 0;
    }
    case WM_TIMER:
        if (!m) return 0;
        if (wparam == TIMER_MW_STATUS) {
            update_status(*m);
            maybe_capture(*m);
        }
        return 0;
    case WM_COMMAND:
        if (!m) break;
        switch (LOWORD(wparam)) {
        case ID_MW_WALK: enter_walk(*m); break;
        case ID_MW_FLY: enter_fly(*m); break;
        case ID_MW_TRAVEL:
            if (m->bare || !m->walking || !m->walker) break;   // the shell has a menu of its own
            {
                bool shake = m->shake.on;
                if (const auto ride = ask_ride(hwnd, m->bTravel, m->walker->traveler().riding(), m->kit.get(), shake)) mapwin_ride(*ride);
                else if (shake != m->shake.on) mapwin_shake(shake);
            }
            break;
        case ID_MW_WHO:
            if (m->bare || !m->walking) break;   // the shell has a menu of its own
            if (const auto who = ask_who(hwnd, m->bWho, mapwin_who_choices())) mapwin_choose_who(*who);
            break;
        case ID_MW_GAME_VIEW:
            m->gameView = SendMessageW(m->bGameView, BM_GETCHECK, 0, 0) == BST_CHECKED;
            m->dirty = true;
            if (!m->headless) write_ui_pref_dword(L"MapWindowGameView", m->gameView ? 1u : 0u);
            break;
        case ID_MW_TERRAIN:
        case ID_MW_PROPS:
        case ID_MW_COLLISION:
        case ID_MW_WATER:
        case ID_MW_HOMESTEAD: apply_layer_buttons(*m); break;
        case ID_MW_HOMESTEAD_OPEN: ask_homestead_layout(hwnd); break;
        case ID_MW_HOMESTEAD_FRAME: frame_homestead(*m); break;
        case ID_MW_HOMESTEAD_OFF: remove_homestead_layout(); break;
        case ID_MW_SHADER:
        case ID_MW_INGAME:
            // Shader and In-game are alternatives: checking one clears the other.
            if (SendMessageW(reinterpret_cast<HWND>(lparam), BM_GETCHECK, 0, 0) == BST_CHECKED)
                SendMessageW(LOWORD(wparam) == ID_MW_SHADER ? m->bInGame : m->bShader, BM_SETCHECK, BST_UNCHECKED, 0);
            apply_shading_buttons(*m);
            break;
        case ID_MW_MATERIALS:
        case ID_MW_MOTION: apply_shading_buttons(*m); break;
        case ID_MW_FOG:
            apply_shading_buttons(*m);
            // Kept for the next window (HKCU, ui_prefs.cpp); a headless run leaves it alone.
            if (!m->headless)
                write_ui_pref_dword(L"MapWindowFog",
                                    SendMessageW(m->bFog, BM_GETCHECK, 0, 0) == BST_CHECKED ? 1u : 0u);
            break;
        case ID_MW_FILTER:
            apply_shading_buttons(*m);
            if (!m->headless)
                write_ui_pref_dword(L"MapWindowFilter",
                                    SendMessageW(m->bFilter, BM_GETCHECK, 0, 0) == BST_CHECKED ? 1u : 0u);
            break;
        case ID_MW_WIND:
            apply_shading_buttons(*m);
            if (!m->headless)
                write_ui_pref_dword(L"MapWindowWind", SendMessageW(m->bWind, BM_GETCHECK, 0, 0) == BST_CHECKED ? 1u : 0u);
            break;
        case ID_MW_PICTURE:
            m->picture = mapwin_next_picture(m->picture);
            m->pictureChosen = true;
            apply_shading_buttons(*m);
            if (!m->headless) write_ui_pref_dword(L"MapWindowPicture", mapwin_picture_pref(m->picture));
            break;
        case ID_MW_EVENT:
            apply_layer_buttons(*m);
            if (!m->headless)
                write_ui_pref_dword(L"MapWindowEventWeather",
                                    SendMessageW(m->bEvent, BM_GETCHECK, 0, 0) == BST_CHECKED ? 1u : 0u);
            break;
        case ID_MW_SOUNDS:
            run_sounds(*m);   // off: silent before the click is over
            if (!m->headless)
                write_ui_pref_dword(L"MapWindowSounds",
                                    SendMessageW(m->bSounds, BM_GETCHECK, 0, 0) == BST_CHECKED ? 1u : 0u);
            break;
        case ID_MW_ECHO:
            run_sounds(*m);
            if (!m->headless)
                write_ui_pref_dword(L"MapWindowEcho", SendMessageW(m->bEcho, BM_GETCHECK, 0, 0) == BST_CHECKED ? 1u : 0u);
            break;
        case ID_MW_WALLS:
            run_sounds(*m);
            if (!m->headless)
                write_ui_pref_dword(L"MapWindowWalls", SendMessageW(m->bWalls, BM_GETCHECK, 0, 0) == BST_CHECKED ? 1u : 0u);
            break;
        case ID_MW_EFFECTS:
            run_effects(*m);
            if (!m->headless)
                write_ui_pref_dword(L"MapWindowEffects",
                                    SendMessageW(m->bEffects, BM_GETCHECK, 0, 0) == BST_CHECKED ? 1u : 0u);
            break;
        case ID_MW_MARKERS:
            m->markersPressed = true;
            run_markers(*m);
            if (!m->headless)
                write_ui_pref_dword(L"MapWindowMarkers",
                                    SendMessageW(m->bMarkers, BM_GETCHECK, 0, 0) == BST_CHECKED ? 1u : 0u);
            break;
        case ID_MW_SHADOWS:
            run_shadows(*m);
            if (!m->headless)
                write_ui_pref_dword(L"MapWindowShadows",
                                    SendMessageW(m->bShadows, BM_GETCHECK, 0, 0) == BST_CHECKED ? 1u : 0u);
            break;
        case ID_MW_MARKER_KINDS:
            if (!m->markers) break;
            if (const int k = ask_marker_kind(hwnd, m->bMarkerKinds, *m->markers); k == kMarkerMenuCopy) mapwin_copy_marker_link();
            else if (k >= 0) mapwin_set_marker_kinds(m->markers->kinds() ^ (1u << k));
            break;
        case ID_MW_STATES:
            if (m->choices) ask_state(hwnd, m->bStates, *m->choices, m->shown);
            break;
        case ID_MW_FOLLOW:
            run_live(*m);
            m->dirty = true;
            if (!m->headless)
                write_ui_pref_dword(L"MapWindowFollowMe",
                                    SendMessageW(m->bFollow, BM_GETCHECK, 0, 0) == BST_CHECKED ? 1u : 0u);
            break;
        case ID_MW_FOLLOW_HOW:
            if (!m->live) break;
            if (const int k = ask_follow(hwnd, m->bFollowHow, *m->live); k == kFollowMenuOpen) {
                mapwin_open_live_map();   // this window is gone then
                return 0;
            } else if (k >= 0) {
                mapwin_set_follow(k);
            }
            break;
        case ID_MW_SKY:
            m->skyTime = mapwin_next_sky(m->skyTime);
            apply_shading_buttons(*m);
            break;
        case ID_MW_SKY_APPROX:
            m->skyKind = SendMessageW(m->bSkyApprox, BM_GETCHECK, 0, 0) == BST_CHECKED
                             ? castlemist::render::WorldSkyKind::Approx
                             : castlemist::render::WorldSkyKind::Proven;
            if (m->viewOk && m->skyDone) show_sky(*m);
            apply_shading_buttons(*m);
            break;
        case ID_MW_FOLIAGE:
            m->foliageOn = !m->foliageOn;
            foliage_chosen(*m);
            break;
        case ID_MW_FOLIAGE_COLLIDERS:
        case ID_MW_FOLIAGE_ALL:
            m->foliageShow = LOWORD(wparam) == ID_MW_FOLIAGE_ALL ? castlemist::render::FoliageShow::All
                                                                 : castlemist::render::FoliageShow::Colliders;
            m->foliageOn = true;   // choosing a sub-mode shows it
            foliage_chosen(*m);
            break;
        case ID_MW_RESET: frame_map(*m); break;
        case ID_MW_WARNINGS: layout(*m); break;   // the panel never keeps focus
        default: return DefWindowProcW(hwnd, msg, wparam, lparam);
        }
        SetFocus(m->surface);   // keys (WASD, Space) go back to the view after any toolbar command
        return 0;
    case WM_NOTIFY: {
        const auto* nh = reinterpret_cast<const NMHDR*>(lparam);
        if (m && nh && nh->hwndFrom == m->bFoliage && nh->code == BCN_DROPDOWN) {
            foliage_menu(*m);
            return 0;
        }
        break;
    }
    case WM_ACTIVATE: {
        const LRESULT r = DefWindowProcW(hwnd, msg, wparam, lparam);
        if (m && LOWORD(wparam) != WA_INACTIVE) SetFocus(m->surface);
        return r;
    }
    case WM_CLOSE: DestroyWindow(hwnd); return 0;
    case WM_DESTROY: destroy_state(hwnd); return 0;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

void register_classes() {
    static bool registered = false;
    if (registered) return;
    WNDCLASSW wc{};
    wc.lpfnWndProc = MapWndProc;
    wc.hInstance = g_hinstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.lpszClassName = kWndClass;
    wc.hIcon = LoadIconW(g_hinstance, MAKEINTRESOURCEW(1));
    RegisterClassW(&wc);
    WNDCLASSW sc{};
    sc.lpfnWndProc = SurfaceProc;
    sc.hInstance = g_hinstance;
    sc.hCursor = LoadCursorW(nullptr, IDC_CROSS);
    sc.hbrBackground = nullptr;   // Direct3D paints it
    sc.lpszClassName = kSurfaceClass;
    RegisterClassW(&sc);
    registered = true;
}

} // namespace

bool mapwin_shading_is_geometry(const std::string& text) {
    if (text.size() != 8) return false;
    static const char kWord[] = "geometry";
    for (size_t i = 0; i < 8; ++i)
        if (std::tolower(static_cast<unsigned char>(text[i])) != kWord[i]) return false;
    return true;
}

castlemist::render::WorldShading mapwin_shading_from_text(const std::string& text) {
    std::string t;
    for (char c : text) t.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    if (t == "geometry") return castlemist::render::WorldShading::Geometry;
    if (t == "shader") return castlemist::render::WorldShading::Shader;
    if (t == "ingame" || t == "in-game") return castlemist::render::WorldShading::InGame;
    return castlemist::render::WorldShading::Materials;
}

int mapwin_fog_from_text(const std::string& text) {
    std::string t;
    for (char c : text) t.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    if (t == "off" || t == "0") return 0;
    if (t == "on" || t == "1") return 1;
    return -1;
}

bool mapwin_fog_from_pref(std::optional<DWORD> stored) { return !stored || *stored != 0; }

bool mapwin_filter_from_pref(std::optional<DWORD> stored) { return !stored || *stored != 0; }

bool mapwin_wind_from_pref(std::optional<DWORD> stored) { return !stored || *stored != 0; }

void mapwin_picture_from_text(const std::string& text, castlemist::render::PictureLook& look, uint32_t& off) {
    using namespace castlemist::render;
    static constexpr std::pair<const char*, PictureLook> kLooks[] = {{"low", PictureLook::Low}, {"medium", PictureLook::Medium}, {"high", PictureLook::High}};
    static constexpr std::pair<const char*, uint32_t> kSteps[] = {{"-corners", kStepCorners}, {"-lift", kStepLift}, {"-shine", kStepShine},
                                                                  {"-rays", kStepRays}, {"-edges", kStepEdges}, {"-eyes", kStepEye},
                                                                  {"-live", kStepLive}, {"-touch", kStepTouch}, {"-lamps", kStepLamps}};
    for (size_t at = 0; at <= text.size();) {
        const size_t end = std::min(text.find(',', at), text.size());
        std::string word;
        for (char c : text.substr(at, end - at))
            if (c != ' ') word.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        for (const auto& [name, v] : kLooks)
            if (word == name) look = v;
        for (const auto& [name, v] : kSteps)
            if (word == name) off |= v;
        at = end + 1;
    }
}

std::optional<castlemist::render::PictureLook> mapwin_picture_from_pref(std::optional<DWORD> stored) {
    if (!stored || *stored < 1 || *stored > 3) return std::nullopt;
    return static_cast<castlemist::render::PictureLook>(*stored - 1);
}

DWORD mapwin_picture_pref(castlemist::render::PictureLook look) { return static_cast<DWORD>(look) + 1; }

castlemist::render::PictureLook mapwin_next_picture(castlemist::render::PictureLook look) {
    using castlemist::render::PictureLook;
    return look == PictureLook::High ? PictureLook::Medium : look == PictureLook::Medium ? PictureLook::Low : PictureLook::High;
}

const wchar_t* mapwin_picture_name(castlemist::render::PictureLook look) {
    using castlemist::render::PictureLook;
    return look == PictureLook::High ? L"High" : look == PictureLook::Medium ? L"Medium" : L"Low";
}

castlemist::render::PictureLook mapwin_picture_for_speed(castlemist::render::PictureLook look, float ms) {
    using castlemist::render::PictureLook;
    constexpr float kSlow = 8;   // half of what a frame at 60 a second has
    if (ms <= kSlow || look == PictureLook::Low) return look;
    return look == PictureLook::High ? PictureLook::Medium : PictureLook::Low;
}

bool mapwin_effects_from_pref(std::optional<DWORD> stored) { return !stored || *stored != 0; }

MapWinFoliage mapwin_foliage_from_pref(std::optional<DWORD> stored, castlemist::render::WorldShading s) {
    using castlemist::render::FoliageShow;
    const bool all = stored == 3u || (stored != 2u && castlemist::render::world_shading_uses_game(s));
    return {stored != 1u, all ? FoliageShow::All : FoliageShow::Colliders};
}

DWORD mapwin_foliage_pref(const MapWinFoliage& f) {
    return !f.on ? 1u : f.show == castlemist::render::FoliageShow::All ? 3u : 2u;
}

bool mapwin_event_from_pref(std::optional<DWORD> stored) { return stored && *stored != 0; }

std::wstring mapwin_event_tip(bool loaded, bool has) {
    if (!loaded) return {};
    return has ? L"Event weather: the storm, battle or other weather some places here have. The game's files do not say when it shows."
               : L"Event weather: no place on this map has a second kind of weather";
}

std::wstring mapwin_effects_tip(bool none) {
    return none ? L"This map has no effects of its own" : L"Show the fire, smoke, water, dust, lightning and lamp light near you, and rain, snow and mist";
}

const char* mapwin_shading_name(castlemist::render::WorldShading s) {
    switch (s) {
    case castlemist::render::WorldShading::Geometry: return "geometry";
    case castlemist::render::WorldShading::Shader: return "shader";
    case castlemist::render::WorldShading::InGame: return "ingame";
    default: return "materials";
    }
}

std::wstring mapwin_shader_status(castlemist::render::WorldShading shading, const castlemist::render::WorldViewStats& st) {
    if (shading == castlemist::render::WorldShading::InGame) {
        wchar_t buf[256];
        swprintf(buf, 256, L"in-game %d inst, %d draws", st.shaderInstances, st.shaderDraws);
        std::wstring s = buf;
        if (st.shaderSkinned > 0) {
            swprintf(buf, 256, L", %d animated", st.shaderSkinned);
            s += buf;
        }
        const int back = st.shaderPending + st.shaderNoShader + st.shaderAnimated;
        if (back > 0) {
            swprintf(buf, 256, L" (%d to Materials: %d pending, %d no shader, %d animated)", back, st.shaderPending,
                     st.shaderNoShader, st.shaderAnimated);
            s += buf;
        }
        if (st.shaderFoliageGame > 0) {
            swprintf(buf, 256, L", foliage %d", st.shaderFoliageGame);
            s += buf;
        }
        if (st.terrainGame + st.terrainGameFallback > 0) {
            swprintf(buf, 256, L", terrain %d/%d chunks", st.terrainGame, st.terrainGame + st.terrainGameFallback);
            s += buf;
        }
        if (st.terrainAmatsFailed > 0) {
            swprintf(buf, 256, L" (%d terrain shaders failed)", st.terrainAmatsFailed);
            s += buf;
        }
        // The water: on its game material, or the Materials preset water standing in.
        if (st.waterGame > 0) s += L", water game";
        else if (st.waterGameState == 1) s += L", water pending";
        else if (st.waterGameState == 3) s += L", water to Materials (failed)";
        swprintf(buf, 256, L", game %.0f MB", st.shaderMB);
        return s + buf;
    }
    if (shading != castlemist::render::WorldShading::Shader) return {};
    wchar_t buf[192];
    swprintf(buf, 192, L"shader %d inst", st.shaderInstances);
    std::wstring s = buf;
    const int back = st.shaderPending + st.shaderNoShader + st.shaderAnimated + st.shaderCapped;
    if (back > 0) {
        swprintf(buf, 192, L" (%d to Materials: %d pending, %d no shader, %d animated, %d over cap)", back,
                 st.shaderPending, st.shaderNoShader, st.shaderAnimated, st.shaderCapped);
        s += buf;
    }
    return s;
}

void mapwin_level_camera(castlemist::render::WorldCamera& c) {
    float f[2] = {c.fwd[0], c.fwd[1]};
    float l = std::sqrt(f[0] * f[0] + f[1] * f[1]);
    if (!(l > 1e-6f)) { f[0] = 1; f[1] = 0; l = 1; }
    c.fwd[0] = f[0] / l;
    c.fwd[1] = f[1] / l;
    c.fwd[2] = 0;
    c.up[0] = 0;
    c.up[1] = 0;
    c.up[2] = -1;
}

castlemist::render::WorldSkyTime mapwin_next_sky(castlemist::render::WorldSkyTime t) {
    using castlemist::render::WorldSkyTime;
    return t == WorldSkyTime::Day ? WorldSkyTime::Dusk : t == WorldSkyTime::Dusk ? WorldSkyTime::Night : t == WorldSkyTime::Night ? WorldSkyTime::Off : WorldSkyTime::Day;
}

double mapwin_clock_step(double clock, float dt, bool motionOn) {
    if (!motionOn) return clock;
    return clock + std::clamp(dt, 0.0f, 0.1f);
}

std::wstring mapwin_material_status(const castlemist::render::WorldViewStats& st) {
    wchar_t buf[96];
    swprintf(buf, 96, L"tex %d (%.1f MB)  anim %d/%d", st.textures, st.textureMB, st.animated, st.unresolvedClips);
    std::wstring s = buf;
    if (st.texturesFailed > 0) s += L" (" + std::to_wstring(st.texturesFailed) + L" failed)";
    return s;
}

int mapwin_foliage_from_text(const std::string& text) {
    std::string t;
    for (char c : text) t.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    if (t == "off") return 0;
    if (t == "colliders") return 1;
    if (t == "all") return 2;
    return -1;
}

std::wstring mapwin_foliage_status(const castlemist::render::WorldViewStats& st) {
    wchar_t buf[64];
    swprintf(buf, 64, L"fol %d/%d", st.foliageVisible, st.foliagePlaced);
    return buf;
}

void close_map_window() {
    if (g_mw) DestroyWindow(g_mw->wnd);
}

bool save_map_window_view(const char* bmpPath, RECT* screenRect) {
    if (!g_mw || !g_mw->viewOk || !g_mw->surface) return false;
    render_now(*g_mw);
    if (!g_mw->view.save_screenshot(bmpPath)) return false;
    if (screenRect) GetWindowRect(g_mw->surface, screenRect);
    return true;
}

namespace {

/// What mapwin_keep_look() hands on to the next window.
struct Look {
    uint32_t mapFileId = 0;
    std::vector<std::pair<int, bool>> checks;   ///< by control id
    castlemist::render::WorldSkyTime skyTime{};
    castlemist::render::WorldSkyKind skyKind{};
    castlemist::render::PictureLook picture{};
    bool foliageChosen = false, foliageOn = true;
    castlemist::render::FoliageShow foliageShow{};
    std::optional<FlyState> camera;
    std::string state;   ///< what was on the map, in words
};
std::optional<Look> g_keep;

/// GW2_MAPWIN_HOMESTEAD=<layout.xml>: read, looked up in the content map beside the program, here
/// and now (nobody waits for a headless run). False, with why, when it cannot be shown.
bool headless_homestead(MapWin& m) {
    const std::string path = castlemist::core::env::text("GW2_MAPWIN_HOMESTEAD");
    if (path.empty()) return true;
    auto plan = std::make_shared<castlemist::world::HomesteadPlan>();
    if (!castlemist::world::read_homestead_plan(std::filesystem::path(std::u8string(path.begin(), path.end())), *plan, m.error))
        return false;
    if (!content_map_usable()) {
        m.error = "no content_map.bin of these game files beside the program";
        return false;
    }
    castlemist::world::resolve_homestead(g_app->data_gw2, *plan);
    m.homeStands = find_stand_looks(g_app->data_gw2, *plan);
    m.homestead = std::move(plan);
    return true;
}

/// open_map_window's body. @p host: null for the classic top-level window; else
/// the shell's Map window, whose child this one becomes, bare (MapWin::bare).
bool open_map_window_in(HWND owner, uint32_t mapFileId, const MapWinHeadless* headless, HWND host) {
    HomesteadForWindow home = take_homestead(mapFileId);
    const std::optional<Look> look = std::move(g_keep);
    g_keep.reset();
    if (g_mw) DestroyWindow(g_mw->wnd);   // one map window at a time
    if (!g_app || !g_app->dat_loaded) {
        MessageBoxW(owner, L"Open the .dat first (File > Open .dat...).", L"Map Window", MB_ICONINFORMATION);
        return false;
    }
    register_classes();

    auto* m = new MapWin;
    m->mapFileId = mapFileId;
    m->datPath = g_app->data_gw2.file_info.file_path;
    // To show the map as it was before a game update: its old file, in this archive or another.
    std::optional<MftData> oldEntry;
    m->changes = take_map_changes(mapFileId, m->datPath, oldEntry);
    m->archive = archive_generation();
    m->gen = mapwin_next_generation();
    // A start point waiting for this open is claimed by this window; any other is stale.
    g_look_at.opened(mapFileId, m->archive, m->gen);
    if (headless) m->headless = *headless, m->startState = headless->state;
    m->bare = host != nullptr;
    g_mw = m;

    // A client area that fits the toolbar, a 1280x720 surface and the status line.
    RECT r{0, 0, kSurfaceW, kToolbarH + kSurfaceH + kStatusH};
    const DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    AdjustWindowRectEx(&r, style, FALSE, 0);
    read_map_names();
    const std::wstring title = L"Map Window - " + utf8_to_wide(shell::map_file_title(shell::map_names(), mapFileId));
    // Not owned by the main window: an owned window always stays above its
    // owner and minimises with it, which would hide the preview a pick opens
    // there. The main window destroys it explicitly instead (close_map_window).
    if (host) {
        // A child of the shell's window, hidden until the shell places it over
        // its viewport (shell::map_place).
        RECT hc{};
        GetClientRect(host, &hc);
        m->wnd = CreateWindowExW(0, kWndClass, title.c_str(), WS_CHILD | WS_CLIPCHILDREN, 0, 0, std::max<LONG>(64, hc.right),
                                 std::max<LONG>(64, hc.bottom), host, nullptr, g_hinstance, nullptr);
    } else {
        m->wnd = CreateWindowExW(0, kWndClass, title.c_str(), style, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left,
                                 r.bottom - r.top, nullptr, nullptr, g_hinstance, nullptr);
    }
    if (!m->wnd) {
        g_mw = nullptr;
        delete m;
        return false;
    }

    HFONT font = reinterpret_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    auto mk = [&](const wchar_t* cls, const wchar_t* txt, DWORD st, int x, int y, int w, int h, UINT_PTR id,
                  DWORD ex = 0) {
        HWND c = CreateWindowExW(ex, cls, txt, WS_CHILD | WS_VISIBLE | st, x, y, w, h, m->wnd,
                                 reinterpret_cast<HMENU>(id), g_hinstance, nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        return c;
    };
    int x = 6;
    const int y = 5, h = 24;
    auto next = [&](int w) { int at = x; x += w + 4; return at; };
    m->bWalk = mk(L"BUTTON", L"Walk", BS_AUTORADIOBUTTON | BS_PUSHLIKE | WS_GROUP, next(60), y, 60, h, ID_MW_WALK);
    m->bFly = mk(L"BUTTON", L"Fly", BS_AUTORADIOBUTTON | BS_PUSHLIKE, next(60), y, 60, h, ID_MW_FLY);
    // Walking with the game's field of view (off by default; the last choice is kept in HKCU).
    m->bGameView = mk(L"BUTTON", L"Game view", BS_AUTOCHECKBOX | WS_GROUP, next(85), y, 85, h, ID_MW_GAME_VIEW);
    EnableWindow(m->bGameView, FALSE);   // until you walk
    m->bTravel = mk(L"BUTTON", ride_label(castlemist::world::Ride::Foot).c_str(), BS_PUSHBUTTON, next(95), y, 95, h, ID_MW_TRAVEL);
    EnableWindow(m->bTravel, FALSE);
    m->bWho = mk(L"BUTTON", L"No body", BS_PUSHBUTTON, next(115), y, 115, h, ID_MW_WHO);
    EnableWindow(m->bWho, FALSE);
    x += 12;
    m->bTerrain = mk(L"BUTTON", L"Terrain", BS_AUTOCHECKBOX | WS_GROUP, next(70), y, 70, h, ID_MW_TERRAIN);
    m->bProps = mk(L"BUTTON", L"Props", BS_AUTOCHECKBOX, next(60), y, 60, h, ID_MW_PROPS);
    m->bColl = mk(L"BUTTON", L"Collision", BS_AUTOCHECKBOX, next(75), y, 75, h, ID_MW_COLLISION);
    m->bWater = mk(L"BUTTON", L"Water", BS_AUTOCHECKBOX, next(60), y, 60, h, ID_MW_WATER);
    // Click: Foliage on / off; the arrow: the Colliders / All sub-mode (spec D6).
    m->bFoliage = mk(L"BUTTON", L"Foliage: Colliders", BS_SPLITBUTTON, next(125), y, 125, h, ID_MW_FOLIAGE);
    m->bMaterials = mk(L"BUTTON", L"Materials", BS_AUTOCHECKBOX | BS_PUSHLIKE, next(75), y, 75, h, ID_MW_MATERIALS);
    m->bShader = mk(L"BUTTON", L"Shader", BS_AUTOCHECKBOX | BS_PUSHLIKE, next(65), y, 65, h, ID_MW_SHADER);
    m->bInGame = mk(L"BUTTON", L"In-game", BS_AUTOCHECKBOX | BS_PUSHLIKE, next(65), y, 65, h, ID_MW_INGAME);
    // Fog on / off for every look (on by default; the last choice is kept in HKCU).
    m->bFog = mk(L"BUTTON", L"Fog", BS_AUTOCHECKBOX | BS_PUSHLIKE, next(45), y, 45, h, ID_MW_FOG);
    m->bFilter = mk(L"BUTTON", L"Filter", BS_AUTOCHECKBOX | BS_PUSHLIKE, next(50), y, 50, h, ID_MW_FILTER);
    // The game's last picture steps: High, Medium or Low, the next with each click (the last choice is kept in HKCU).
    m->bPicture = mk(L"BUTTON", L"Picture: High", BS_PUSHBUTTON, next(110), y, 110, h, ID_MW_PICTURE);
    // The map's baked sun shadows (off by default; the last choice is kept in HKCU).
    m->bShadows = mk(L"BUTTON", L"Shadows", BS_AUTOCHECKBOX | BS_PUSHLIKE, next(70), y, 70, h, ID_MW_SHADOWS);
    m->bMotion = mk(L"BUTTON", L"Motion", BS_AUTOCHECKBOX | BS_PUSHLIKE, next(65), y, 65, h, ID_MW_MOTION);
    m->bWind = mk(L"BUTTON", L"Wind", BS_AUTOCHECKBOX | BS_PUSHLIKE, next(50), y, 50, h, ID_MW_WIND);
    m->bSky = mk(L"BUTTON", L"Sky: Day", BS_PUSHBUTTON, next(75), y, 75, h, ID_MW_SKY);
    // Checked: the approximate sky (labelled inputs); unchecked: the proven-only bake.
    m->bSkyApprox = mk(L"BUTTON", L"Approx sky", BS_AUTOCHECKBOX | BS_PUSHLIKE, next(80), y, 80, h, ID_MW_SKY_APPROX);
    m->bEvent = mk(L"BUTTON", L"Event weather", BS_AUTOCHECKBOX, next(100), y, 100, h, ID_MW_EVENT);
    // The props' particles (the last choice is kept in HKCU).
    m->bEffects = mk(L"BUTTON", L"Effects", BS_AUTOCHECKBOX, next(65), y, 65, h, ID_MW_EFFECTS);
    // The sounds near the camera (off by default; the last choice is kept in HKCU).
    m->bSounds = mk(L"BUTTON", L"Sounds", BS_AUTOCHECKBOX, next(65), y, 65, h, ID_MW_SOUNDS);
    // A normal day, a festival, a version of the keeps: greyed on a map that always looks the same.
    m->bStates = mk(L"BUTTON", L"On the map...", BS_PUSHBUTTON, next(95), y, 95, h, ID_MW_STATES);
    EnableWindow(m->bStates, FALSE);   // until the map is read
    // The world map's markers (the last choice is kept in HKCU).
    m->bMarkers = mk(L"BUTTON", L"Markers", BS_AUTOCHECKBOX, next(70), y, 70, h, ID_MW_MARKERS);
    m->bMarkerKinds = mk(L"BUTTON", L"Marker kinds...", BS_PUSHBUTTON, next(100), y, 100, h, ID_MW_MARKER_KINDS);
    // The character of the running game (off by default; the last choices are kept in HKCU).
    m->bFollow = mk(L"BUTTON", L"Follow me", BS_AUTOCHECKBOX, next(75), y, 75, h, ID_MW_FOLLOW);
    m->bFollowHow = mk(L"BUTTON", L"Follow how...", BS_PUSHBUTTON, next(90), y, 90, h, ID_MW_FOLLOW_HOW);
    m->bEcho = mk(L"BUTTON", L"Echo", BS_AUTOCHECKBOX, next(55), y, 55, h, ID_MW_ECHO);
    EnableWindow(m->bEcho, FALSE);   // until Sounds is on
    m->bWalls = mk(L"BUTTON", L"Walls", BS_AUTOCHECKBOX, next(55), y, 55, h, ID_MW_WALLS);
    EnableWindow(m->bWalls, FALSE);
    SendMessageW(m->bWalls, BM_SETCHECK, BST_CHECKED, 0);
    x += 12;
    m->bReset = mk(L"BUTTON", L"Reset", BS_PUSHBUTTON, next(70), y, 70, h, ID_MW_RESET);
    m->bWarn = mk(L"BUTTON", L"Warnings", BS_AUTOCHECKBOX | BS_PUSHLIKE, next(80), y, 80, h, ID_MW_WARNINGS);
    // A homestead layout: its layer, open one, look at it, take it away; the text is part of the status line.
    m->homestead = std::move(home.plan);
    m->homeStands = std::move(home.stands);
    m->homeNote = std::move(home.note);
    // The archive and the ground are read while the controls and the device are made; what is posted waits
    // for the message loop.
    const bool planOk = !m->headless || headless_homestead(*m);
    if (planOk) mapwin_start_world(m->wnd, m->gen, m->datPath, mapFileId, m->homestead, oldEntry);
    m->bHome = mk(L"BUTTON", L"Decorations", BS_AUTOCHECKBOX, next(95), y, 95, h, ID_MW_HOMESTEAD);
    m->bHomeOpen = mk(L"BUTTON", L"Open layout...", BS_PUSHBUTTON, next(95), y, 95, h, ID_MW_HOMESTEAD_OPEN);
    m->bHomeFrame = mk(L"BUTTON", L"Frame layout", BS_PUSHBUTTON, next(90), y, 90, h, ID_MW_HOMESTEAD_FRAME);
    m->bHomeOff = mk(L"BUTTON", L"Take layout away", BS_PUSHBUTTON, next(110), y, 110, h, ID_MW_HOMESTEAD_OFF);
    m->homeText = mk(L"STATIC", L"", SS_LEFT | SS_NOPREFIX, 0, 0, 0, 0, ID_MW_HOMESTEAD_TEXT);
    ShowWindow(m->homeText, SW_HIDE);
    for (HWND b : {m->bHome, m->bHomeFrame}) EnableWindow(b, FALSE);   // until its decorations are placed
    EnableWindow(m->bHomeOff, m->homestead != nullptr);
    refresh_home_text(*m);
    x += 12;
    m->help = mk(L"STATIC", kFlyKeys,
       SS_LEFT | SS_ENDELLIPSIS, x, y + 5, 2000, 16, 0);
    EnableWindow(m->bWalk, FALSE);   // until the collision index arrives
    SendMessageW(m->bFly, BM_SETCHECK, BST_CHECKED, 0);
    for (HWND b : {m->bTerrain, m->bProps, m->bWater, m->bMaterials, m->bMotion, m->bHome})
        SendMessageW(b, BM_SETCHECK, BST_CHECKED, 0);
    if (m->headless && m->headless->geometry) SendMessageW(m->bMaterials, BM_SETCHECK, BST_UNCHECKED, 0);
    if (m->headless && m->headless->shader)
        SendMessageW(m->headless->inGame ? m->bInGame : m->bShader, BM_SETCHECK, BST_CHECKED, 0);
    {
        const bool fog = m->headless ? m->headless->fog != 0 : mapwin_fog_from_pref(read_ui_pref_dword(L"MapWindowFog"));
        SendMessageW(m->bFog, BM_SETCHECK, fog ? BST_CHECKED : BST_UNCHECKED, 0);
        m->shake.on = !m->headless && read_ui_pref_dword(L"MapWindowShake").value_or(0) != 0;
        m->gameView = !m->headless && read_ui_pref_dword(L"MapWindowGameView").value_or(0) != 0;
        SendMessageW(m->bGameView, BM_SETCHECK, m->gameView ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    {
        const bool filter = m->headless ? m->headless->filter != 0 : mapwin_filter_from_pref(read_ui_pref_dword(L"MapWindowFilter"));
        SendMessageW(m->bFilter, BM_SETCHECK, filter ? BST_CHECKED : BST_UNCHECKED, 0);
        const bool wind = m->headless ? m->headless->wind != 0 : mapwin_wind_from_pref(read_ui_pref_dword(L"MapWindowWind"));
        SendMessageW(m->bWind, BM_SETCHECK, wind ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    if (m->headless) {
        m->picture = m->headless->picture;
    } else if (const auto stored = mapwin_picture_from_pref(read_ui_pref_dword(L"MapWindowPicture"))) {
        m->picture = *stored;
        m->pictureChosen = true;
    }
    {
        const bool event = m->headless ? m->headless->event : mapwin_event_from_pref(read_ui_pref_dword(L"MapWindowEventWeather"));
        SendMessageW(m->bEvent, BM_SETCHECK, event ? BST_CHECKED : BST_UNCHECKED, 0);
        EnableWindow(m->bEvent, FALSE);   // until the map is read
    }
    {
        const bool fx = m->headless ? m->headless->effects : mapwin_effects_from_pref(read_ui_pref_dword(L"MapWindowEffects"));
        SendMessageW(m->bEffects, BM_SETCHECK, fx ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    if (m->headless) {
        EnableWindow(m->bSounds, FALSE);   // a headless run is silent
    } else {
        m->sounds = std::make_unique<MapWinSounds>(m->gen, m->archive);
        SendMessageW(m->bSounds, BM_SETCHECK, mapwin_sounds_from_pref(read_ui_pref_dword(L"MapWindowSounds")) ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(m->bEcho, BM_SETCHECK, mapwin_sounds_from_pref(read_ui_pref_dword(L"MapWindowEcho")) ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(m->bWalls, BM_SETCHECK, mapwin_walls_from_pref(read_ui_pref_dword(L"MapWindowWalls")) ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    if (!m->headless || m->headless->markers || castlemist::core::env::is_set("GW2_MAPWIN_FLIGHT")) {
        m->markers = std::make_unique<MapWinMarkers>(m->gen, m->archive, mapFileId);
        const bool on = m->headless ? m->headless->markers : mapwin_markers_from_pref(read_ui_pref_dword(L"MapWindowMarkers"));
        SendMessageW(m->bMarkers, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
        if (!m->headless) m->markers->set_kinds(mapwin_marker_kinds_from_pref(read_ui_pref_dword(L"MapWindowMarkerKindsOff")));
        else if (m->headless->routes) m->markers->set_kinds(1u << static_cast<int>(castlemist::format::MarkerKind::Route));
    }
    if (!m->headless || m->headless->shadows) {
        m->shadows = std::make_unique<MapWinShadows>(m->gen);
        const bool on = m->headless || mapwin_shadows_from_pref(read_ui_pref_dword(L"MapWindowShadows"));
        SendMessageW(m->bShadows, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    if (!m->headless || m->headless->follow >= 0) {
        const bool on = m->headless || mapwin_live_from_pref(read_ui_pref_dword(L"MapWindowFollowMe"));
        const MapWinFollow how = m->headless ? static_cast<MapWinFollow>(m->headless->follow)
                                             : mapwin_follow_from_pref(read_ui_pref_dword(L"MapWindowFollowMode"));
        const std::string block = castlemist::core::env::text("CASTLEMIST_MUMBLE_LINK");
        m->live = std::make_unique<MapWinLive>(mapFileId, how, block.empty() ? castlemist::world::kLiveBlockName : widen(block));
        SendMessageW(m->bFollow, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    if (m->headless) m->skyTime = m->headless->sky;
    if (m->headless) m->skyKind = m->headless->skyKind;
    SendMessageW(m->bSkyApprox, BM_SETCHECK,
                 m->skyKind == castlemist::render::WorldSkyKind::Approx ? BST_CHECKED : BST_UNCHECKED, 0);
    if (!m->headless) {
        const std::optional<DWORD> stored = read_ui_pref_dword(L"MapWindowFoliage");
        const MapWinFoliage f = mapwin_foliage_from_pref(stored, castlemist::render::WorldShading::Materials);
        m->foliageChosen = stored && mapwin_foliage_pref(f) == *stored;   // any other number: never chosen
        m->foliageOn = f.on;
        m->foliageShow = f.show;
    } else if (m->headless->foliage >= 0) {
        m->foliageChosen = true;
        m->foliageOn = m->headless->foliage > 0;
        if (m->headless->foliage == 2) m->foliageShow = castlemist::render::FoliageShow::All;
    }

    if (look && !m->headless && look->mapFileId == mapFileId) {
        for (const auto& [id, on] : look->checks)
            SendMessageW(GetDlgItem(m->wnd, id), BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
        m->skyTime = look->skyTime;
        m->skyKind = look->skyKind;
        m->picture = look->picture;
        m->foliageChosen = look->foliageChosen;
        m->foliageOn = look->foliageOn;
        m->foliageShow = look->foliageShow;
        m->startCamera = look->camera;
        m->startState = look->state;
    }

    m->surface = CreateWindowExW(0, kSurfaceClass, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, kToolbarH, kSurfaceW,
                                 kSurfaceH, m->wnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(ID_MW_SURFACE)),
                                 g_hinstance, nullptr);
    m->warnEdit = mk(L"EDIT", L"(loading...)",
                     ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL | WS_HSCROLL | ES_AUTOHSCROLL, 0, 0, 10,
                     10, ID_MW_WARN_EDIT, WS_EX_CLIENTEDGE);
    ShowWindow(m->warnEdit, SW_HIDE);
    m->status = mk(L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS | SS_NOPREFIX, 6, 0, 10, 16, ID_MW_STATUS);
    layout(*m);

    m->viewOk = m->view.create(m->surface);
    if (m->viewOk && m->headless && m->headless->foliageScale > 0)
        m->view.set_foliage_distance_scale(m->headless->foliageScale);
    if (!m->viewOk) {
        if (!m->headless)
            MessageBoxW(owner, L"Could not create a Direct3D 11 device for the Map window.", L"Map Window", MB_ICONERROR);
        if (m->headless) {
            m->error = "Direct3D device creation failed";
            headless_capture(*m);
        }
        DestroyWindow(m->wnd);
        return false;
    }
    RECT rc;
    GetClientRect(m->surface, &rc);
    m->view.resize(rc.right, rc.bottom);
    apply_layer_buttons(*m);
    apply_foliage(*m);
    apply_shading_buttons(*m);
    if (m->headless && m->headless->fixedTime) m->view.set_time(m->headless->time);
    if (m->headless && (m->headless->shaderRange > 0 || m->headless->shaderMax >= 0)) {
        castlemist::render::WorldMaterialSettings ms = m->view.material_settings();
        if (m->headless->shaderRange > 0) ms.shaderRange = m->headless->shaderRange;
        if (m->headless->shaderMax >= 0) ms.shaderMaxInstances = m->headless->shaderMax;
        m->view.set_material_settings(ms);
    }
    // GW2_MAPWIN_WATER=materials: In-game keeps the Materials preset water (the
    // before shot of map-game-look-plan.md §7); read here so the map code alone carries it.
    if (m->headless && castlemist::core::env::text("GW2_MAPWIN_WATER") == "materials") {
        castlemist::render::WorldMaterialSettings ms = m->view.material_settings();
        ms.inGameWater = false;
        m->view.set_material_settings(ms);
    }

    if (!planOk) {
        headless_capture(*m);
        DestroyWindow(m->wnd);
        return false;
    }
    if (!m->headless) accept_file_drops(m->wnd, open_dropped_layout);
    if (!host) ShowWindow(m->wnd, SW_SHOW);
    SetFocus(m->surface);
    update_status(*m);
    m->frames = std::make_unique<FrameTicker>([] {
        if (g_mw) tick(*g_mw);
    });
    m->frames->run(m->wnd);
    SetTimer(m->wnd, TIMER_MW_STATUS, 250, nullptr);
    return true;
}

} // namespace

MapWinHostHooks& mapwin_host_hooks() {
    static MapWinHostHooks hooks;
    return hooks;
}

void open_map_window(HWND owner, uint32_t mapFileId, const MapWinHeadless* headless) {
    g_look_at = {};   // an open of its own: no start point waiting from the portal viewer
    g_flight_ask = {};   // nor a flight
    forget_homestead();   // nor a layout
    g_keep.reset();
    open_map_window_at(owner, mapFileId, headless);
}

void open_map_window_at(HWND owner, uint32_t mapFileId, const MapWinHeadless* headless) {
    // In the browser shell the window around the view is the shell's own: it
    // shows that window and comes back through open_map_window_hosted. A
    // headless run (GW2_MAPWIN) keeps the classic window, as --classic does.
    if (!headless && mapwin_host_hooks().open) {
        if (!g_app || !g_app->dat_loaded) {
            MessageBoxW(owner, L"Open the .dat first (File > Open .dat...).", L"Map Window", MB_ICONINFORMATION);
            return;
        }
        mapwin_host_hooks().open(mapFileId);
        return;
    }
    open_map_window_in(owner, mapFileId, headless, nullptr);
}

bool open_map_window_hosted(HWND host, uint32_t mapFileId) {
    return host && open_map_window_in(host, mapFileId, nullptr, host);
}

std::shared_ptr<const castlemist::world::HomesteadPlan> mapwin_homestead() { return g_mw ? g_mw->homestead : nullptr; }

std::string mapwin_prop_holds(uint32_t prop, std::shared_ptr<const castlemist::armor::StandLook>* figure) {
    if (figure) figure->reset();
    if (!g_mw || !g_mw->homestead || prop < g_mw->firstHome) return {};
    const castlemist::world::HomesteadPlan& plan = *g_mw->homestead;
    size_t at = g_mw->firstHome;
    for (size_t i = 0; i < plan.layout.props.size(); ++i) {
        const castlemist::world::HomesteadProp& h = plan.layout.props[i];
        if (plan.model_of(h.decoration) == 0 || at++ != prop) continue;
        const int32_t k = i < plan.standOf.size() ? plan.standOf[i] : -1;
        if (k >= 0 && g_mw->homeStands && static_cast<size_t>(k) < g_mw->homeStands->size()) {
            const castlemist::armor::StandLook& look = (*g_mw->homeStands)[static_cast<size_t>(k)];
            if (figure && !look.manifest.race.empty())
                *figure = std::shared_ptr<const castlemist::armor::StandLook>(g_mw->homeStands, &look);
            return stand_text(look);
        }
        return payload_text(h);
    }
    return {};
}

bool mapwin_is_open() { return g_mw != nullptr; }

bool mapwin_say_homestead(const std::wstring& text, int seconds) {
    if (!g_mw || g_mw->headless) return false;
    show_home_text(*g_mw, text, seconds);
    return true;
}

void mapwin_keep_look(bool camera) {
    g_keep.reset();
    if (!g_mw || g_mw->headless) return;
    const MapWin& m = *g_mw;
    Look k;
    k.mapFileId = m.mapFileId;
    for (HWND b : {m.bTerrain, m.bProps, m.bColl, m.bWater, m.bMaterials, m.bShader, m.bInGame, m.bMotion, m.bSkyApprox, m.bEvent, m.bWarn})
        k.checks.emplace_back(GetDlgCtrlID(b), SendMessageW(b, BM_GETCHECK, 0, 0) == BST_CHECKED);
    k.skyTime = m.skyTime;
    k.skyKind = m.skyKind;
    k.picture = m.picture;
    k.foliageChosen = m.foliageChosen;
    k.foliageOn = m.foliageOn;
    k.foliageShow = m.foliageShow;
    if (camera && m.scene) k.camera = m.flight.on() ? m.flight.before().fly : m.fly;
    k.state = mapwin_state_words(m.mapFileId);
    g_keep = std::move(k);
}

void mapwin_follow_archive() {
    static uint64_t followed = 0;   // the archive this was settled for
    if (!g_mw || g_mw->headless || !g_app || !g_app->dat_loaded || g_mw->archive == archive_generation() || followed == archive_generation()) return;
    const uint32_t file = g_mw->mapFileId;
    if (!get_by_base_id(g_app->data_gw2, file)) {
        followed = archive_generation();
        show_home_text(*g_mw, L"This map is not in the Gw2.dat that is open now. It is from the one opened before.");
        return;
    }
    if (g_mw->homestead && !g_app->index_loaded) {   // its decorations are found with the index: called again then
        show_home_text(*g_mw, L"This map is from the Gw2.dat opened before. The layout needs the index of the open one (File menu).");
        return;
    }
    followed = archive_generation();
    if (g_mw->homestead && open_homestead_again()) return;   // its layout is looked up in these files first
    mapwin_keep_look(true);
    open_map_window_at(g_app->hwnd_main, file);
}

bool mapwin_frame_props() {
    if (!g_mw || !g_mw->viewOk || !g_mw->scene) return false;
    MapWin& m = *g_mw;
    float hint = 0;
    castlemist::render::WorldCamera cam = m.view.frame_all(&hint);
    if (!m.view.focus_props(cam)) return false;
    if (m.walking) enter_fly(m);
    set_camera(m, cam);
    return true;
}

bool mapwin_prop_source(MapWinPropSource& out) {
    out = {};
    if (!g_mw || !g_mw->viewOk || !g_mw->scene) return false;
    out.gen = g_mw->gen;
    out.archive = g_mw->archive;
    out.scene = g_mw->scene;
    out.dat = g_mw->dat;
    return true;
}

const castlemist::world::MapChoices* mapwin_choices() { return g_mw && g_mw->scene ? g_mw->choices.get() : nullptr; }
const castlemist::world::MapShown* mapwin_shown() { return mapwin_choices() ? &g_mw->shown : nullptr; }
uint64_t mapwin_shown_stamp() { return mapwin_choices() ? (g_mw->gen << 24) + g_mw->shownStamp : 0; }

std::string mapwin_state_words(uint32_t mapFileId) {
    if (!mapwin_choices() || g_mw->mapFileId != mapFileId) return {};
    return castlemist::world::words_of(*g_mw->choices, g_mw->shown);
}

void mapwin_pick_state(int row, int state) {
    const castlemist::world::MapChoices* c = mapwin_choices();
    if (!c || row >= static_cast<int>(c->rows.size())) return;
    castlemist::world::MapShown next = g_mw->shown;
    if (row >= 0) castlemist::world::pick_state(*c, static_cast<size_t>(row), state, next);
    else next = row == kMapWinNormalDay ? castlemist::world::show_normal_day(*g_mw->scene, *c) : castlemist::world::show_everything(*g_mw->scene, *c);
    if (next == g_mw->shown) return;
    g_mw->shown = std::move(next);
    apply_shown(*g_mw, true);
}

bool mapwin_show_choice(int row) {
    const castlemist::world::MapChoices* c = mapwin_choices();
    if (!c || !g_mw->viewOk || row < 0 || row >= static_cast<int>(c->rows.size())) return false;
    MapWin& m = *g_mw;
    float at[3], reach = 0;
    if (!castlemist::world::choice_place(*m.scene, *c, static_cast<size_t>(row), m.shown, at, reach)) return false;
    const castlemist::render::WorldCamera cam = mapwin_prop_camera(camera(m), at, std::clamp(reach, 400.0f, 6000.0f), open_way(m.coll.get()));
    if (m.walking) enter_fly(m);
    set_camera(m, cam);
    return true;
}

std::shared_ptr<const ModelPreview> mapwin_model_preview(uint32_t model) {
    if (g_mw)
        for (const auto& l : g_mw->models)
            if (l.model == model) return l.preview;
    return nullptr;
}

bool mapwin_show_prop(uint32_t model, uint32_t prop) {
    if (!g_mw || !g_mw->viewOk || !g_mw->scene) return false;
    MapWin& m = *g_mw;
    if (prop >= m.scene->props.size() || m.scene->props[prop].model != model) return false;
    const castlemist::world::PropInstance& p = m.scene->props[prop];
    m.pickModel = static_cast<int>(model);
    m.pickProp = static_cast<int>(prop);
    m.view.set_highlight(m.pickModel, m.pickProp);
    m.dirty = true;
    // Its model may still be loading: then its place, and a guess at its size.
    float c[3] = {p.world[12], p.world[13], p.world[14]}, r = 300;
    m.view.prop_sphere(prop, c, r);
    if (!std::isfinite(c[0]) || !std::isfinite(c[1]) || !std::isfinite(c[2]) || !std::isfinite(r)) return true;
    const castlemist::render::WorldCamera cam = mapwin_prop_camera(camera(m), c, r, open_way(m.coll.get()));
    if (m.walking) enter_fly(m);
    set_camera(m, cam);
    // Slow enough to look around it; a speed the user already set lower stays.
    const float d = std::sqrt((cam.pos[0] - c[0]) * (cam.pos[0] - c[0]) + (cam.pos[1] - c[1]) * (cam.pos[1] - c[1]) +
                              (cam.pos[2] - c[2]) * (cam.pos[2] - c[2]));
    m.fly.speed = std::min(m.fly.speed, std::max(d, 300.0f));
    return true;
}

MapWinPieceStates mapwin_piece_states(uint32_t prop) {
    MapWinPieceStates out;
    if (!g_mw || !g_mw->viewOk || !g_mw->scene) return out;
    const auto list = g_mw->view.prop_states(prop);
    const castlemist::render::WorldPropShows shows = g_mw->view.prop_shows(prop);
    for (size_t i = 0; i < list.size(); ++i) {
        out.labels.push_back(list[i].label);
        if (list[i].token == shows.state) out.state = static_cast<int>(i);
        if (list[i].token == shows.looks) out.looks = static_cast<int>(i);
    }
    return out;
}

int mapwin_next_state(const MapWinPieceStates& s) {
    if (s.labels.size() < 2) return -1;
    return (s.looks + 1) % static_cast<int>(s.labels.size());
}

bool mapwin_switch_piece(uint32_t prop, int state) {
    if (!g_mw || !g_mw->viewOk) return false;
    MapWin& m = *g_mw;
    const auto list = m.view.prop_states(prop);
    if (state >= static_cast<int>(list.size())) return false;
    if (!m.view.set_prop_state(prop, state < 0 ? 0 : list[static_cast<size_t>(state)].token)) return false;
    std::erase(m.switched, prop);
    if (state >= 0) m.switched.insert(m.switched.begin(), prop);
    m.dirty = true;
    return true;
}

std::string mapwin_piece_words(const MapWinPieceStates& s) {
    const auto label = [&](int i) { return i >= 0 && static_cast<size_t>(i) < s.labels.size() ? s.labels[static_cast<size_t>(i)] : std::string(); };
    if (s.state >= 0) return label(s.state);
    std::string looks = label(s.looks);
    if (looks.empty()) return "As placed";
    if (looks[0] >= 'A' && looks[0] <= 'Z') looks[0] = static_cast<char>(looks[0] - 'A' + 'a');
    return "As placed (" + looks + ")";
}

MapWinMarkers* mapwin_markers() { return g_mw ? g_mw->markers.get() : nullptr; }

bool mapwin_show_marker(int row) {
    if (!g_mw || !g_mw->viewOk || !g_mw->scene || !g_mw->markers || !g_mw->markers->set()) return false;
    MapWin& m = *g_mw;
    const auto& rows = m.markers->set()->rows;
    if (row < 0 || static_cast<size_t>(row) >= rows.size()) return false;
    const MapWinMarkerRow& r = rows[static_cast<size_t>(row)];
    m.markers->choose(row);
    if (r.look_at) {
        const float dx = (*r.look_at)[0] - r.pos[0], dy = (*r.look_at)[1] - r.pos[1], dz = (*r.look_at)[2] - r.pos[2];
        if (m.walking) enter_fly(m);
        set_heading_pitch(m.fly, std::atan2(dy, dx), std::atan2(dz, std::hypot(dx, dy)));
        std::copy_n(r.pos, 3, m.fly.pos);
        m.dirty = true;
        flash(m, mapwin_marker_words(r), 15);
        return true;
    }
    const castlemist::render::WorldCamera cam = mapwin_prop_camera(camera(m), r.pos, std::max(400.0f, r.reach * 0.6f), open_way(m.coll.get()));
    if (m.walking) enter_fly(m);
    set_camera(m, cam);
    m.fly.speed = std::min(m.fly.speed, std::max(1000.0f, r.reach));
    flash(m, mapwin_marker_words(r), 15);
    // With the markers off nothing would say which place it is.
    if (m.view.markers().shown()) m.tools.set_goal(std::nullopt);
    else m.tools.set_goal(MapPoint{r.pos[0], r.pos[1], r.pos[2]}, widen(r.name));
    return true;
}

MapWinTools* mapwin_tools() { return g_mw ? &g_mw->tools : nullptr; }
MapWinChanges* mapwin_changes() { return g_mw ? g_mw->changes.get() : nullptr; }
MapWinPaths* mapwin_paths() {
    if (g_mw && !g_mw->paths && g_mw->dat) g_mw->paths = std::make_unique<MapWinPaths>(g_mw->dat, g_mw->archive, g_mw->gen);
    return g_mw ? g_mw->paths.get() : nullptr;
}
bool mapwin_has_paths() { return g_mw && g_mw->paths; }

void mapwin_ground_look(bool on, bool by_kind) {
    if (!g_mw) return;
    MapWin& m = *g_mw;
    if (on) m.tools.by_kind = by_kind;
    m.tools.only = -1;
    m.tools.changed();
    SendMessageW(m.bColl, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
    if (m.viewOk) apply_layer_buttons(m);
}

void mapwin_measure(bool on) {
    if (!g_mw || g_mw->tools.measuring == on) return;
    MapWin& m = *g_mw;
    m.tools.measuring = on;
    m.tools.changed();
    m.tools.clear_points();
    if (on) flash(m, L"Measure: click where it starts, then where it ends.");
}

bool mapwin_measure_copy() {
    if (!g_mw || g_mw->tools.points().size() < 2) return false;
    const bool ok = copy_marker_text(g_mw->wnd, widen(measure_text(g_mw->tools.points())));
    flash(*g_mw, ok ? L"Copied the numbers" : L"The numbers could not be copied");
    return ok;
}

std::string mapwin_go_to(const float at[3]) {
    if (!g_mw || !g_mw->viewOk || !g_mw->scene) return "The map is still loading.";
    MapWin& m = *g_mw;
    if (const float* b = m.scene->bounds; m.scene->hasBounds && (at[0] < b[0] || at[0] > b[2] || at[1] < b[1] || at[1] > b[3])) {
        char say[200];
        std::snprintf(say, sizeof say, "That is not on this map: it goes from %.0f, %.0f to %.0f, %.0f.", b[0], b[1], b[2], b[3]);
        return say;
    }
    const castlemist::render::WorldCamera cam = mapwin_prop_camera(camera(m), at, 400, open_way(m.coll.get()));
    if (m.walking) enter_fly(m);
    set_camera(m, cam);
    m.fly.speed = std::min(m.fly.speed, 1000.0f);
    wchar_t name[80];
    swprintf(name, 80, L"%.0f, %.0f, %.0f", at[0], at[1], at[2]);
    m.tools.set_goal(MapPoint{at[0], at[1], at[2]}, name);
    flash(m, std::wstring(L"At ") + name);
    return {};
}

bool mapwin_fly_to(const float at[3], float reach) {
    if (!g_mw || !g_mw->viewOk || !g_mw->scene) return false;
    MapWin& m = *g_mw;
    const castlemist::render::WorldCamera cam = mapwin_prop_camera(camera(m), at, std::clamp(reach, 150.0f, 12000.0f), open_way(m.coll.get()));
    if (m.walking) enter_fly(m);
    set_camera(m, cam);
    m.fly.speed = std::min(m.fly.speed, 1000.0f);
    return true;
}

void mapwin_set_marker_kinds(uint32_t kinds) {
    if (!g_mw || !g_mw->markers) return;
    g_mw->markers->set_kinds(kinds);
    if (!g_mw->headless) write_ui_pref_dword(L"MapWindowMarkerKindsOff", mapwin_marker_kinds_to_pref(kinds));
}

bool mapwin_copy_marker_link() {
    const MapWinMarkerRow* row = g_mw && g_mw->markers ? g_mw->markers->chosen_row() : nullptr;
    if (!row || row->link.empty()) return false;
    const bool ok = copy_marker_text(g_mw->wnd, widen(row->link));
    flash(*g_mw, ok ? L"Copied " + widen(row->link) : L"The chat link could not be copied");
    return ok;
}

MapWinVistaFlight mapwin_vista_flight() {
    MapWinVistaFlight out;
    const MapWinMarkerRow* row = g_mw && g_mw->markers ? g_mw->markers->chosen_row() : nullptr;
    if (!row || row->kind != castlemist::format::MarkerKind::Vista) return out;
    out.vista = true;
    const auto flights = g_mw->markers->flights();
    out.known = flights != nullptr;
    if (const castlemist::format::VistaFlight* f = flights ? flights->of(g_mw->mapFileId, row->id) : nullptr) {
        out.file = f->file;
        out.guess = f->sure == castlemist::format::FlightSure::Guess;
    }
    return out;
}

bool mapwin_fly_vista() {
    const MapWinVistaFlight v = mapwin_vista_flight();
    if (!v.vista || !v.known) return false;
    return start_flight(*g_mw, g_mw->markers->flights()->of(g_mw->mapFileId, g_mw->markers->chosen_row()->id));
}

MapWinFlight* mapwin_flight() { return g_mw && g_mw->flight.on() ? &g_mw->flight : nullptr; }

void mapwin_end_flight() {
    if (g_mw) end_flight(*g_mw, true);
}

void mapwin_ask_flight(uint32_t map_file, uint32_t vista) { g_flight_ask = {map_file, vista, archive_generation()}; }

const MapWinLive* mapwin_live() { return g_mw ? g_mw->live.get() : nullptr; }

void mapwin_set_follow(int follow) {
    if (!g_mw || !g_mw->live || follow < 0 || follow >= kMapWinFollows) return;
    MapWin& m = *g_mw;
    if (m.walking && follow != static_cast<int>(MapWinFollow::Show)) enter_fly(m);
    m.live->set_follow(static_cast<MapWinFollow>(follow));
    if (!m.headless) write_ui_pref_dword(L"MapWindowFollowMode", static_cast<DWORD>(follow));
    m.dirty = true;
}

bool mapwin_open_live_map() {
    const uint32_t file = g_mw && g_mw->live ? g_mw->live->other_file() : 0;
    if (!file) return false;
    open_map_window(g_app ? g_app->hwnd_main : nullptr, file);
    return true;
}

bool mapwin_view(FlyState& at, float& fov, uint64_t* gen) {
    if (!g_mw || !g_mw->viewOk || !g_mw->scene) return false;
    at = g_mw->fly;
    fov = g_mw->fovY;
    if (gen) *gen = g_mw->gen;
    return true;
}

bool mapwin_set_view(const FlyState& at, float fov) {
    if (!g_mw || !g_mw->viewOk || !g_mw->scene) return false;
    MapWin& m = *g_mw;
    end_flight(m, false);
    if (m.walking) enter_fly(m);
    if (m.live) {   // it would take the view away again, and its width
        if (m.live->follow() != MapWinFollow::Show) m.live->hand();
        take_live_fov(m);
    }
    const float speed = m.fly.speed;
    m.fly = at;
    m.fly.speed = speed;
    renormalize(m.fly);
    m.fovY = fov;
    m.dirty = true;
    return true;
}

int mapwin_left() {
    if (!g_mw) return -1;
    MapWin& m = *g_mw;
    if (!m.viewOk || !m.scene || m.view.device_lost()) return -1;
    int left = 0;
    if (!models_finished(m)) left += std::max(1, static_cast<int>(models_total(m) - std::min(models_total(m), m.modelsArrived)));
    left += m.terrainTexThreads > 0;
    left += m.skyStarted && !m.skyDone;
    left += m.workers > 0 && m.workersDone < m.workers;   // the last colour layers
    if (castlemist::render::world_shading_uses_game(m.view.shading())) {
        left += m.shaderStarted && m.shaderWorkers > 0 && m.shaderWorkersDone < m.shaderWorkers;
        left += m.terrainGameStarted && !m.terrainGameDone;
        left += m.view.prepare_shader(camera(m), 10);   // nothing is drawn while the view is hidden
    }
    left += m.sharpQueue && !m.sharpQueue->idle();
    return left;
}

bool mapwin_still(int width, int height, std::vector<uint8_t>& rgba) {
    if (!g_mw || !g_mw->viewOk || !g_mw->scene || width <= 0 || height <= 0) return false;
    MapWin& m = *g_mw;
    if (m.view.device_lost()) return false;
    // Only the map: no signs, no green.
    castlemist::render::WorldMarkers *const signs[] = {&m.view.markers(), &m.view.live_signs(), &m.view.tool_signs()};
    const bool shown[] = {signs[0]->shown(), signs[1]->shown(), signs[2]->shown()};
    for (auto* s : signs) s->show(false);
    if (m.pickModel >= 0) m.view.set_highlight(-1);
    m.view.resize(width, height);
    m.view.render(shown_camera(m));
    const bool ok = m.view.read_pixels(rgba) && rgba.size() == static_cast<size_t>(width) * static_cast<size_t>(height) * 4;
    RECT r{};
    GetClientRect(m.surface, &r);
    m.view.resize(std::max<LONG>(r.right, 1), std::max<LONG>(r.bottom, 1));
    if (m.pickModel >= 0) m.view.set_highlight(m.pickModel, m.pickProp);
    for (size_t k = 0; k < std::size(signs); ++k) signs[k]->show(shown[k]);
    m.dirty = true;
    return ok;
}

void mapwin_clear_prop() {
    if (!g_mw) return;
    g_mw->pickModel = g_mw->pickProp = -1;
    if (g_mw->viewOk) g_mw->view.set_highlight(-1);
    g_mw->dirty = true;
}

bool mapwin_camera_pos(float out[3]) {
    if (!g_mw || !g_mw->scene) return false;
    for (int k = 0; k < 3; ++k) out[k] = g_mw->fly.pos[k];
    return true;
}

castlemist::render::WorldCamera mapwin_prop_camera(
    const castlemist::render::WorldCamera& from, const float centre[3], float radius,
    const std::function<float(const float eye[3], const float centre[3], float reach)>& clear) {
    constexpr float kPi = 3.14159265f;
    const float r = std::isfinite(radius) ? std::max(radius, 10.0f) : 300.0f;
    // The whole sphere in the vertical field of view, with some room round it; a
    // map-sized prop (a sky dome, a far mountain) stays inside the far plane.
    const float half = std::clamp(from.fovY * 0.5f, 0.1f, 1.5f);
    const float back = std::min(std::max(r / std::sin(half) * 1.25f, 120.0f), std::max(from.farDist * 0.5f, 120.0f));
    const float h0 = std::fabs(from.fwd[0]) + std::fabs(from.fwd[1]) > 1e-4f ? std::atan2(from.fwd[1], from.fwd[0]) : 0.0f;
    auto look = [&](float heading, float pitch) {
        castlemist::render::WorldCamera c = from;
        const float hx = std::cos(heading), hy = std::sin(heading), pc = std::cos(pitch), ps = std::sin(pitch);
        c.fwd[0] = hx * pc; c.fwd[1] = hy * pc; c.fwd[2] = ps;   // +Z is down
        c.up[0] = hx * ps; c.up[1] = hy * ps; c.up[2] = -pc;
        for (int k = 0; k < 3; ++k) c.pos[k] = centre[k] - c.fwd[k] * back;
        return c;
    };
    castlemist::render::WorldCamera best = look(h0, 0.35f);
    if (!clear) return best;
    // Up to the prop's own sphere: its own walls do not count as in the way.
    const float reach = std::max(back - r, back * 0.1f);
    float most = -1;
    for (const float pitch : {0.35f, 0.96f})
        for (int k = 0; k < 8; ++k) {
            const castlemist::render::WorldCamera c = look(h0 + static_cast<float>(k) * kPi / 4, pitch);
            const float open = clear(c.pos, centre, reach);
            if (open >= 1.0f) return c;
            if (open > most) { most = open; best = c; }
        }
    return best;
}

bool mapwin_camera(uint32_t& file, float pos[3], float ahead[3]) {
    if (!g_mw || !g_mw->scene) return false;
    file = g_mw->mapFileId;
    for (int k = 0; k < 3; ++k) pos[k] = g_mw->fly.pos[k], ahead[k] = g_mw->fly.fwd[k];
    return true;
}

namespace {

/// g_look_at was just asked for: at once when its map is on show, else it waits.
bool go_or_wait() {
    const uint32_t file = g_look_at.file;
    const uint64_t archive = g_look_at.archive;
    // The open window serves only when it shows that map of this same archive.
    if (g_mw && g_mw->mapFileId == file && g_mw->archive == archive) {
        if (g_mw->viewOk && g_mw->scene) {
            go_to(*g_mw, std::exchange(g_look_at, {}));
            return true;
        }
        if (g_mw->viewOk) {
            g_look_at.opened(file, archive, g_mw->gen);   // still loading that world: there once loaded
            return true;
        }
    }
    return false;   // kept for the open the caller makes next (open_map_window_at)
}

} // namespace

bool mapwin_look_at(uint32_t file, const float pos[3], float radius, bool settle) {
    return g_look_at.ask(file, pos, radius, archive_generation(), settle) && go_or_wait();
}

bool mapwin_show_place(uint32_t file, uint32_t model, uint32_t prop, const float pos[3]) {
    if (!g_look_at.ask(file, pos, 300, archive_generation())) return false;
    g_look_at.model = model;
    g_look_at.prop = prop;
    return go_or_wait();
}

bool mapwin_travel(MapWinTravelView& out) {
    out = {};
    if (!g_mw) return false;
    out.walking = g_mw->walking && g_mw->walker;
    if (out.walking) out.now = g_mw->walker->traveler().now();
    out.kit = g_mw->kit;
    out.shake = g_mw->shake.on;
    return true;
}

void mapwin_ride(castlemist::world::Ride ride) {
    if (g_mw) get_on(*g_mw, ride);
}

std::vector<WhoChoice> mapwin_who_choices() {
    if (!g_mw || !g_mw->walking || !g_mw->body) return {};
    return who_choices(g_mw->body->who(), saved_looks());
}

void mapwin_choose_who(const WalkWho& who) {
    if (!g_mw || !g_mw->body) return;
    MapWin& m = *g_mw;
    m.body->choose(who, m.view);
    m.bodyThere = m.bodyThere && m.body->ready();
    SetWindowTextW(m.bWho, walk_who_label(who).c_str());
    if (!m.headless) keep_walk_who(who);
    show_ride(m);
    m.dirty = true;
}

void mapwin_shake(bool on) {
    if (!g_mw) return;
    g_mw->shake.on = on;
    if (!on) g_mw->shake.clear();
    g_mw->dirty = true;
    if (!g_mw->headless) write_ui_pref_dword(L"MapWindowShake", on ? 1u : 0u);
}

bool mapwin_parts(MapWinParts& out) {
    if (!g_mw) return false;
    const MapWin& m = *g_mw;
    out = MapWinParts{};
    out.wnd = m.wnd;
    out.surface = m.surface;
    out.status = m.status;
    out.warnEdit = m.warnEdit;
    out.help = m.help;
    out.walk = m.bWalk;
    out.fly = m.bFly;
    out.gameView = m.bGameView;
    out.travel = m.bTravel;
    out.who = m.bWho;
    out.terrain = m.bTerrain;
    out.props = m.bProps;
    out.collision = m.bColl;
    out.water = m.bWater;
    out.foliage = m.bFoliage;
    out.materials = m.bMaterials;
    out.shader = m.bShader;
    out.inGame = m.bInGame;
    out.fog = m.bFog;
    out.filter = m.bFilter;
    out.picture = m.bPicture;
    out.motion = m.bMotion;
    out.wind = m.bWind;
    out.sky = m.bSky;
    out.skyApprox = m.bSkyApprox;
    out.eventWeather = m.bEvent;
    out.eventWeatherTip = mapwin_event_tip(m.scene || m.ground, IsWindowEnabled(m.bEvent) != FALSE);
    out.reset = m.bReset;
    out.warnings = m.bWarn;
    out.effects = m.bEffects;
    out.homestead = m.bHome;
    out.homesteadOpen = m.bHomeOpen;
    out.homesteadFrame = m.bHomeFrame;
    out.homesteadOff = m.bHomeOff;
    out.homesteadText = m.homeText;
    out.effectsTip = mapwin_effects_tip(no_effects(m));
    out.markers = m.bMarkers;
    out.markersTip = mapwin_marker_tip(m.markers ? m.markers->state() : MapWinMarkerState::Unasked);
    out.shadows = m.bShadows;
    out.shadowsTip = mapwin_shadow_tip(m.shadows ? m.shadows->state() : MapWinShadowState::Unasked);
    out.follow = m.bFollow;
    out.sounds = m.bSounds;
    out.echo = m.bEcho;
    out.echoTip = mapwin_echo_tip(m.sounds && m.sounds->on());
    out.walls = m.bWalls;
    out.wallsTip = mapwin_walls_tip(m.sounds && m.sounds->on());
    out.soundsTip = m.sounds ? mapwin_sound_tip(m.sounds->state()) : L"";
    out.bare = m.bare;
    out.mapFileId = m.mapFileId;
    out.walking = m.walking;
    out.foliageOn = m.foliageOn;
    out.foliageAll = m.foliageShow == castlemist::render::FoliageShow::All;
    out.foliageAllAllowed = m.scene && m.scene->zones.mode != castlemist::world::ZoneScatterMode::Colliders;
    out.stage = m.stage;
    out.failed = !m.error.empty() && !m.scene;
    out.worldLoaded = m.scene != nullptr;
    out.modelsTotal = models_total(m);
    if (m.viewOk) {
        const auto st = m.view.stats();
        out.modelsDone = static_cast<size_t>(std::max(0, st.modelsLoaded + st.modelsFailed + st.modelsEmpty));
    }
    out.modelsFinished = models_finished(m);
    out.collisionDone = m.collDone;
    return true;
}

} // namespace castlemist::ui
