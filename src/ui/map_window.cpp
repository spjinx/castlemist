/// @file
/// @brief Tools > Map Window...: one map in its own top-level window, loaded
///        on worker threads (map_window_loader.cpp) and drawn by a
///        castlemist::render::WorldView. Fly or walk it, toggle layers, click
///        a prop to open its model in the main window.
///
/// The pure input maths (FlyState, fly_step, fly_mouse, walk_delta) is at the
/// top so the ui suite can test it; the rest is the window.

#include "detail/map_window.h"
#include "detail/app_state.h"
#include "detail/homestead_open.h"
#include "detail/map_window_loader.h"
#include "detail/map_window_sounds.h"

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
#include <string>
#include <unordered_set>
#include <vector>

#include <windowsx.h>
#include <commctrl.h>

#include "castlemist/core/env.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/render/world_view.h"
#include "castlemist/ui/shell_map_names.h"
#include "castlemist/render/world_sky.h"
#include "castlemist/world/stream.h"
#include "castlemist/world/walk.h"

namespace castlemist::ui {

// ---------------------------------------------------------------------------
// Pure input maths (same rules as src/render/flycam.cpp, without its globals)
// ---------------------------------------------------------------------------

namespace {

constexpr float kWorldUp[3] = {0, 0, -1};
constexpr float kLookSens = 0.0032f;   // radians per pixel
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

constexpr float kWalkMaxPitch = 85.0f * 3.14159265f / 180.0f;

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
    cross3(kWorldUp, s.fwd, right);   // horizontal: world up is never parallel at |pitch| <= 85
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
    const float heading = heading_of(s) - dx * kLookSens;
    const float pitch = std::asin(std::clamp(s.fwd[2], -1.0f, 1.0f)) + dy * kLookSens;
    set_heading_pitch(s, heading, pitch);
}

void fly_adjust_speed(FlyState& s, float notches) {
    s.speed = std::clamp(s.speed * std::pow(1.25f, notches), 1.0f, 200000.0f);
}

void walk_delta(const FlyState& s, const bool keys[8], float walkSpeed, float dt, float out[2]) {
    out[0] = out[1] = 0;
    if (dt <= 0) return;
    dt = std::min(dt, kMaxDt);
    float ax = 0, ay = 0;
    if (keys[MW_FWD]) ax += 1;
    if (keys[MW_BACK]) ax -= 1;
    if (keys[MW_RIGHT]) ay += 1;
    if (keys[MW_LEFT]) ay -= 1;
    if (ax == 0 && ay == 0) return;
    float right[3];
    fly_right(s, right);
    float f[2] = {s.fwd[0], s.fwd[1]}, r[2] = {right[0], right[1]};
    auto norm2 = [](float v[2]) {
        const float l = std::sqrt(v[0] * v[0] + v[1] * v[1]);
        if (l < 1e-6f) { v[0] = v[1] = 0; return; }
        v[0] /= l; v[1] /= l;
    };
    norm2(f);
    norm2(r);
    float m[2] = {f[0] * ax + r[0] * ay, f[1] * ax + r[1] * ay};
    norm2(m);   // diagonal is not faster
    const float d = walkSpeed * speed_mul(keys) * dt;
    out[0] = m[0] * d;
    out[1] = m[1] * d;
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
constexpr float kWalkSpeed = 300;                  // map units per second, before Shift/Ctrl
constexpr double kHeadlessTimeout = 600;           // seconds
/// The model queue re-sorts around the camera at most this often, and only
/// after the camera moved this far (map units) since the last sort.
constexpr double kReorderSeconds = 1.0;
constexpr float kReorderDistance = 500;

const wchar_t* kWndClass = L"Gw2MapWindow";
const wchar_t* kSurfaceClass = L"Gw2MapWindowSurface";

struct MapWin {
    HWND wnd = nullptr, surface = nullptr, status = nullptr, warnEdit = nullptr;
    /// The keys line at the end of the toolbar.
    HWND help = nullptr;
    /// Hosted by the browser shell (open_map_window_hosted): a child of the shell's
    /// Map window that shows the world view only; the shell draws the toolbar, the
    /// warnings pane and the status line (castlemist/ui/shell_map_window.h).
    bool bare = false;
    HWND bWalk = nullptr, bFly = nullptr, bTerrain = nullptr, bProps = nullptr, bColl = nullptr, bWater = nullptr, bMaterials = nullptr, bMotion = nullptr,
         bReset = nullptr, bWarn = nullptr, bShader = nullptr, bSky = nullptr, bSkyApprox = nullptr, bFoliage = nullptr,
         bInGame = nullptr, bFog = nullptr, bSounds = nullptr, bEffects = nullptr,
         bHome = nullptr, bHomeOpen = nullptr, bHomeFrame = nullptr, bHomeOff = nullptr, homeText = nullptr;
    /// The homestead layout on the map (detail/homestead_open.h), and what it came to.
    std::shared_ptr<const castlemist::world::HomesteadPlan> homestead;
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
    std::shared_ptr<const castlemist::world::CollisionIndex> coll;
    std::unique_ptr<castlemist::world::Walker> walker;
    /// Every model the pool delivered (kept to re-add after a lost device).
    std::vector<castlemist::render::WorldModelLoad> models;
    /// The prop list's choice (mapwin_show_prop), painted green; -1: none.
    int pickModel = -1, pickProp = -1;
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
    bool weatherIn = false;      ///< the rain and snow's textures came
    double effectsSeconds = 0;   ///< from the open to the last of them
    /// The full-size textures around the camera (run_sharp).
    std::shared_ptr<MapWinSharpQueue> sharpQueue;
    Clock::time_point sharpAt{};   ///< when they were last listed
    bool terrainTexStarted = false, terrainTexDone = false;
    bool collDone = false;   ///< the collision build came back (index or error)
    /// The parsed dat the world came from (shared with the pools): the sky
    /// thread and the shader pool, which may start later, read it too.
    std::shared_ptr<Gw2Dat> dat;
    // Sky: baked once per map on its thread (mapwin_start_sky), kept to
    // re-upload after a lost device.
    castlemist::render::WorldSkyTime skyTime = castlemist::render::WorldSkyTime::Day;
    /// Which bake is shown: the approximate sky by default (gw2-sky.md amendment 2026-10-17).
    castlemist::render::WorldSkyKind skyKind = castlemist::render::WorldSkyKind::Approx;
    std::vector<castlemist::render::WorldSkyImage> sky;        ///< proven-only bake
    std::vector<std::string> skyWarnings;
    std::vector<castlemist::render::WorldSkyImage> skyApprox;  ///< approximate bake
    std::vector<std::string> skyApproxWarnings;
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
    // Foliage (spec D6): on after create(), Colliders; the grid is built on
    // the world worker and handed to set_world, whose UI-thread time is kept.
    bool foliageOn = true;
    castlemist::render::FoliageShow foliageShow = castlemist::render::FoliageShow::Colliders;
    float setWorldMs = 0;
    double foliageGridSeconds = 0;

    FlyState fly;
    float fovY = 1.15f, farDist = 40000;
    bool walking = false;
    float walkSpeed = kWalkSpeed;
    bool keys[8] = {};
    bool dirty = true;
    double clock = 0;           /// the material clock (seconds); accumulates only while Motion is on
    bool warningsFinal = false; /// the warnings panel was refreshed after the last model

    bool rdrag = false, lpress = false;
    POINT last{}, ldown{};

    Clock::time_point opened = Clock::now(), lastTick = Clock::now();
    double worldSeconds = 0, collSeconds = 0, modelsSeconds = 0;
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

void set_camera(MapWin& m, const castlemist::render::WorldCamera& c) {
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
        for (HWND c : {m.bWalk, m.bFly, m.bTerrain, m.bProps, m.bColl, m.bWater, m.bFoliage, m.bMaterials, m.bShader,
                       m.bInGame, m.bFog, m.bMotion, m.bSky, m.bSkyApprox, m.bReset, m.bWarn, m.bEffects, m.bSounds, m.help,
                       m.bHome, m.bHomeOpen, m.bHomeFrame, m.bHomeOff, m.homeText, m.status, m.warnEdit})
            if (c) MoveWindow(c, 0, 0, 0, 0, FALSE);
        MoveWindow(m.surface, 0, 0, std::max(1, W), std::max(1, H), TRUE);
        return;
    }
    // The toolbar: from left to right, on to another row where the window ends.
    int x = 6, row = 0;
    for (HWND c : {m.bWalk, m.bFly, m.bTerrain, m.bProps, m.bColl, m.bWater, m.bFoliage, m.bHome, m.bEffects, m.bSounds, m.bMaterials,
                   m.bShader, m.bInGame, m.bFog, m.bMotion, m.bSky, m.bSkyApprox, m.bReset, m.bWarn, m.bHomeOpen, m.bHomeFrame,
                   m.bHomeOff}) {
        if (!c) continue;
        RECT b;
        GetWindowRect(c, &b);
        const int w = b.right - b.left, h = b.bottom - b.top;
        if (x > 6 && x + w > W) { x = 6; ++row; }
        MoveWindow(c, x, 5 + row * kToolbarRowH, w, h, TRUE);
        x += w + (c == m.bFly || c == m.bSounds || c == m.bSkyApprox || c == m.bWarn || c == m.bHomeOff ? 16 : 4);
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

void sync_mode_buttons(MapWin& m) {
    SendMessageW(m.bWalk, BM_SETCHECK, m.walking ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(m.bFly, BM_SETCHECK, m.walking ? BST_UNCHECKED : BST_CHECKED, 0);
}

void enter_fly(MapWin& m) {
    m.walking = false;
    sync_mode_buttons(m);
    m.dirty = true;
}

void enter_walk(MapWin& m) {
    if (!m.coll || m.coll->empty()) {
        flash(m, m.coll ? L"Walk: this map has no collision." : L"Walk: collision is still building.");
        enter_fly(m);
        return;
    }
    if (!m.walker) m.walker = std::make_unique<castlemist::world::Walker>(m.coll.get(), castlemist::world::WalkParams{});
    float p[3] = {m.fly.pos[0], m.fly.pos[1], m.fly.pos[2]};
    m.walker->reset(p);   // clear motion before the snap, so the snap's ground state stands
    if (!m.walker->snap_to_ground(p)) {
        flash(m, L"Walk: no ground under the camera; fly over the map first.");
        enter_fly(m);
        return;
    }
    for (int k = 0; k < 3; ++k) m.fly.pos[k] = p[k];
    level_roll(m.fly);   // stand up straight: a rolled fly camera keeps its heading
    m.walking = true;
    sync_mode_buttons(m);
    m.dirty = true;
}

/// A start point the Game Content Portal viewer asked for (mapwin_look_at). It belongs
/// to one open: the window that open makes claims it, and it goes with that window.
/// Any other open drops it, as does closing the window before its world loads.
MapLookAt g_look_at;

void look_at(MapWin& m, const float p[3], float radius) {
    if (!MapLookAt::finite(p, radius)) return;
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
    MapWinEar ear;
    for (int k = 0; k < 3; ++k) ear.pos[k] = m.fly.pos[k];
    fly_right(m.fly, ear.right);
    ear.night = m.skyTime == castlemist::render::WorldSkyTime::Night;
    ear.hidden = !IsWindowVisible(m.wnd) || IsIconic(GetAncestor(m.wnd, GA_ROOT));
    m.sounds->tick(ear);
}

/// The Effects button, every frame: greyed once every model is in, none has particles and there is no light, rain or snow; first on, it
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
        m.effectQueue->look(m.fly.pos);
        for (uint32_t mi : m.effectModels) m.effectQueue->add(mi);
        mapwin_start_effects(m.wnd, m.gen, m.dat, m.effectQueue, m.claims);
    }
    if (m.effectQueue && m.effectLoads.size() < m.effectModels.size()) m.effectQueue->look(m.fly.pos);
}

/// Full-size textures for what is near the camera: four times a second it lists the ones missing, and
/// every frame takes a few of those decoded. @p now lists them at once.
void run_sharp(MapWin& m, bool now = false) {
    if (!m.viewOk || !m.dat || !m.scene) return;
    if (m.sharpQueue)
        if (const auto got = m.sharpQueue->take(kMapWinBatchTextureBytes); !got.empty()) {
            m.view.add_sharp_textures(got);
            m.dirty = true;
        }
    if (!now && Clock::now() - m.sharpAt < std::chrono::milliseconds(250)) return;
    m.sharpAt = Clock::now();
    const std::vector<uint32_t> ids = m.view.sharpen(m.fly.pos);
    if (!m.sharpQueue) {
        if (ids.empty()) return;
        m.sharpQueue = std::make_shared<MapWinSharpQueue>();
        mapwin_start_sharp(m.gen, m.dat, m.sharpQueue);
    }
    m.sharpQueue->want(ids);
}

void frame_map(MapWin& m) {
    if (!m.viewOk || !m.scene) return;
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
        if (!l.preview && l.model < m.scene->models.size()) bad.insert(m.scene->models[l.model].fileId);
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
    m.view.set_layer(WorldLayer::Terrain, on(m.bTerrain));
    m.view.set_layer(WorldLayer::Props, on(m.bProps));
    m.view.set_layer(WorldLayer::Collision, on(m.bColl));
    m.view.set_layer(WorldLayer::Water, on(m.bWater));
    m.view.set_layer(WorldLayer::Homestead, on(m.bHome));
    m.dirty = true;
}

/// The Foliage split button: its label, and the layer and sub-mode in the view.
void apply_foliage(MapWin& m) {
    const bool all = m.foliageShow == castlemist::render::FoliageShow::All;
    SetWindowTextW(m.bFoliage, !m.foliageOn ? L"Foliage: Off" : all ? L"Foliage: All" : L"Foliage: Colliders");
    m.view.set_layer(WorldLayer::Foliage, m.foliageOn);
    m.view.set_foliage_show(m.foliageShow);
    m.dirty = true;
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
    m.shaderQueue = std::make_shared<MapWinModelQueue>(m.scene, m.fly.pos);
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

void sync_sky_button(MapWin& m) {
    std::wstring t = L"Sky: ";
    switch (m.skyTime) {
    case castlemist::render::WorldSkyTime::Day: t += L"Day"; break;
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
    m.view.set_motion(on(m.bMotion));
    // The Fog toggle: every look's fog (In-game's game-shader fog, the
    // Materials and Geometry distance fog).
    if (const bool fog = on(m.bFog); fog != m.view.material_settings().fog) {
        castlemist::render::WorldMaterialSettings ms = m.view.material_settings();
        ms.fog = fog;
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

/// After a removed device: a new device, the world again, every model kept.
void recover_device(MapWin& m) {
    if (lost_again(m.lastLoss) || !m.view.create(m.surface)) {
        device_failed(m, "Direct3D device lost and could not be recreated");
        return;
    }
    RECT rc;
    GetClientRect(m.surface, &rc);
    m.view.resize(rc.right, rc.bottom);
    if (m.scene) {
        // The worker's grid went to the old world; a rare reset rebuilds it here.
        m.view.set_world(*m.scene);
        if (!m.models.empty()) m.view.add_models(m.models);
        m.view.add_effects(m.effectLoads);
        if (!m.gameLoads.empty()) m.view.add_game_materials(m.gameLoads);
        if (!m.terrainLoads.empty()) m.view.add_terrain_game_materials(m.terrainLoads);
        for (const auto& l : m.waterLoads) m.view.add_water_game_material(l);
        m.view.set_highlight(m.pickModel, m.pickProp);
    }
    if (!current_sky(m).empty()) m.view.set_sky(current_sky(m));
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
    m.view.render(camera(m));
    m.renderMsMax = std::max(m.renderMsMax, m.view.stats().ms);
    m.dirty = false;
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
            else if ((m.skyTime == castlemist::render::WorldSkyTime::Night) != (st.skyMode == 1))
                s += st.skyMode == 0 ? L"  |  sky: day (no night sky)" : L"  |  sky: night (no day sky)";
        }
        if (st.foliageInstances > 0) s += L"  |  " + mapwin_foliage_status(st);
        swprintf(buf, 512, L"  |  vis %d  draws %d  %d ktri  %.1f ms", st.visible, st.draws, st.ktris, st.ms);
        s += buf;
    }
    if (m.sounds)
        if (const std::wstring heard = m.sounds->status(); !heard.empty()) s += L"  |  " + heard;
    swprintf(buf, 512, L"  |  pos %.0f, %.0f, %.0f  |  %ls  speed %.0f", m.fly.pos[0], m.fly.pos[1], m.fly.pos[2],
             m.walking ? L"Walk" : L"Fly", m.walking ? m.walkSpeed : m.fly.speed);
    s += buf;
    if (!m.message.empty() && Clock::now() < m.messageUntil) s += L"  |  " + m.message;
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
    for (const auto& [median, worst] : {std::pair{&Bench::cpuMedian, &Bench::cpuMax}, std::pair{&Bench::gpuMedian, &Bench::gpuMax},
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

/// GW2_MAPWIN: one frame at 1280x720, the BMP, one stats line, then quit.
void headless_capture(MapWin& m) {
    m.captured = true;
    const double elapsed = std::chrono::duration<double>(Clock::now() - m.opened).count();
    bool shot = false;
    int animRect[4] = {-1, -1, -1, -1};
    int treeRect[4] = {-1, -1, -1, -1};
    castlemist::render::WorldViewBench benchNoFol, benchNoWater, benchNoFx;
    bool benchedNoFol = false, benchedNoWater = false;
    int shaderLeft = 0;
    float shaderPrepMs = 0;
    castlemist::render::WorldViewBench bench;
    int warmFrames = 0;
    float warmWorstMs = 0, warmBuildMax = 0, warmSeconds = 0, sharpSeconds = 0;
    if (m.viewOk && m.scene) {
        MoveWindow(m.surface, 0, kToolbarH, kSurfaceW, kSurfaceH, FALSE);
        m.view.resize(kSurfaceW, kSurfaceH);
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
        shot = m.view.save_screenshot(m.headless->shotPath.c_str());
        int r[4];
        if (m.view.animated_screen_rect(camera(m), r))
            for (int k = 0; k < 4; ++k) animRect[k] = r[k];
        if (m.headless->benchFrames > 0) {
            m.view.bench(camera(m), m.headless->benchFrames, bench);
            // The same frames without foliage: the difference is the foliage's cost.
            if (m.foliageOn) {
                m.view.set_layer(WorldLayer::Foliage, false);
                benchedNoFol = m.view.bench(camera(m), m.headless->benchFrames, benchNoFol);
                m.view.set_layer(WorldLayer::Foliage, true);
            }
            // And without the effects, in turns with them: what else the PC does then weighs on both alike.
            if (m.view.effects()) {
                constexpr int kTurns = 15;
                std::vector<castlemist::render::WorldViewBench> with(kTurns), without(kTurns);
                for (int i = 0; i < kTurns; ++i)
                    for (const bool on : {i % 2 == 0, i % 2 != 0}) {
                        m.view.set_effects(on);
                        m.view.bench(camera(m), std::max(m.headless->benchFrames / 4, 1), (on ? with : without)[i]);
                    }
                bench = middle_bench(with);
                benchNoFx = middle_bench(without);
                m.view.set_effects(true);
                render_now(m);   // stats() of a frame with them again
            }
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
                  "sky=%s skyKind=%s skyMode=%d skyModes=%zu sky_s=%.2f sky_upload_ms=%.2f "
                  "shaderInstances=%d shaderDraws=%d shaderPending=%d shaderNoShader=%d shaderAnimated=%d "
                  "shaderCapped=%d shaderSkinned=%d shaderSkinModelsFailed=%d shaderSkinModelsUnskinned=%d "
                  "fog=%d shaderMB=%.1f shaderModels=%d "
                  "shaderModelsFailed=%d shaderPrograms=%d shaderLightStandIns=%d "
                  "shaderLeft=%d shader_prep_ms=%.1f shader_build_ms_max=%.2f shader_batches=%zu "
                  "shader_add_ms_median=%.2f shader_add_ms_max=%.2f render_ms_max=%.2f bench_frames=%d "
                  "bench_cpu_ms=%.2f/%.2f bench_gpu_ms=%.2f/%.2f bench_wall_ms=%.2f/%.2f "
                  "warm_frames=%d warm_s=%.2f warm_frame_ms_max=%.2f warm_build_ms_max=%.2f cam=%.0f,%.0f,%.0f adapter=\"%s\" "
                  "terrainGame=%d terrainGameFallback=%d terrainAmats=%d terrainAmatsFailed=%d "
                  "terrainChunksBuilt=%d terrainChunksFailed=%d gameFog=%d shaderFoliageGame=%d shaderFoliageFading=%d "
                  "shaderFoliagePending=%d shaderFoliageNoShader=%d ",
                  castlemist::render::world_sky_time_name(m.skyTime), castlemist::render::world_sky_kind_name(m.skyKind),
                  st.skyMode, current_sky(m).size(), m.skySeconds,
                  m.skyUploadMs, st.shaderInstances, st.shaderDraws, st.shaderPending, st.shaderNoShader,
                  st.shaderAnimated, st.shaderCapped, st.shaderSkinned, st.shaderSkinModelsFailed,
                  st.shaderSkinModelsUnskinned, st.fog ? 1 : 0, st.shaderMB, st.shaderModels,
                  st.shaderModelsFailed, st.shaderPrograms,
                  st.shaderLightStandIns, shaderLeft, shaderPrepMs, st.shaderBuildMsMax, sadd.size(), saddMedian, saddMax,
                  m.renderMsMax, m.headless->benchFrames, bench.cpuMedian, bench.cpuMax, bench.gpuMedian,
                  bench.gpuMax, bench.wallMedian, bench.wallMax, warmFrames, warmSeconds, warmWorstMs, warmBuildMax, m.fly.pos[0], m.fly.pos[1], m.fly.pos[2],
                  m.viewOk ? m.view.adapter().c_str() : "", st.terrainGame, st.terrainGameFallback, st.terrainAmats,
                  st.terrainAmatsFailed, st.terrainChunksBuilt, st.terrainChunksFailed, st.gameFog, st.shaderFoliageGame,
                  st.shaderFoliageFading, st.shaderFoliagePending, st.shaderFoliageNoShader);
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
    char fx[800];
    std::snprintf(fx, sizeof fx,
                  "effects=%d effectModelsFound=%zu effectModels=%d effectPlacements=%d effectsShown=%d particles=%d lights=%d lightsShown=%d weather=%d weatherShown=%d effectFill=%.1f effectMs=%.2f "
                  "effects_s=%.2f bench_noeffects_cpu_ms=%.2f/%.2f bench_noeffects_gpu_ms=%.2f/%.2f "
                  "bench_noeffects_wall_ms=%.2f/%.2f sharpTextures=%d sharpMB=%.1f sharp_s=%.2f homestead=%zu/%zu ",
                  st.effects ? 1 : 0, m.effectModels.size(), st.effectModels, st.effectPlacements, st.effectsShown, st.particles, st.lights, st.lightsShown, st.weather, st.weatherShown,
                  st.effectFill, st.effectMs, m.effectsSeconds, benchNoFx.cpuMedian, benchNoFx.cpuMax, benchNoFx.gpuMedian, benchNoFx.gpuMax,
                  benchNoFx.wallMedian, benchNoFx.wallMax, st.sharpTextures, st.sharpMB, sharpSeconds,
                  m.homeReport ? m.homeReport->placed : 0, m.homeReport ? m.homeReport->total : 0);
    char line[5632];
    std::snprintf(line, sizeof line,
                  "map=%u ok=%d models=%zu loaded=%d failed=%d empty=%d props=%zu visible=%d draws=%d ktris=%d ms=%.2f "
                  "chunks=%d collisionTris=%zu warnings=%zu world_s=%.2f collision_s=%.2f models_s=%.2f total_s=%.2f "
                  "add_batches=%zu add_ms_median=%.2f add_ms_max=%.2f "
                  "shading=%s time=%.2f textures=%d textureMB=%.1f texturesFailed=%d animated=%d unresolvedClips=%d clipsFailedDecode=%d "
                  "chunksUntextured=%d materialsUntextured=%d waterPreset=%d animRect=%d,%d,%d,%d "
                  "swappedProps=%d swapSets=%d %s%s%sshot=%d timeout=%d error=\"%s\"\n",
                  m.mapFileId, (m.scene && m.viewOk) ? 1 : 0, models_total(m), st.modelsLoaded, st.modelsFailed, st.modelsEmpty,
                  m.scene ? m.scene->props.size() : size_t(0), st.visible, st.draws, st.ktris, st.ms, st.chunks,
                  m.coll ? m.coll->triangle_count() : size_t(0), m.scene ? m.scene->warnings.size() : size_t(0),
                  m.worldSeconds, m.collSeconds, m.modelsSeconds, elapsed, add.size(), addMedian, addMax,
                  shadingName,
                  m.view.time(), st.textures, st.textureMB, st.texturesFailed, st.animated, st.unresolvedClips, st.clipsFailedDecode,
                  st.chunksUntextured, st.materialsUntextured, st.waterPreset ? 1 : 0, animRect[0], animRect[1],
                  animRect[2], animRect[3], st.swappedProps, st.swapSets, extra, fol, fx, shot ? 1 : 0,
                  elapsed >= kHeadlessTimeout ? 1 : 0, m.error.c_str());
    if (std::ofstream f(m.headless->statsPath, std::ios::binary); f) f << line;
    if (m.headless->quitWindow) PostMessageW(m.headless->quitWindow, WM_CLOSE, 0, 0);
}

void maybe_capture(MapWin& m) {
    if (!m.headless || m.captured) return;
    const double elapsed = std::chrono::duration<double>(Clock::now() - m.opened).count();
    const bool failed = !m.error.empty() && !m.scene;
    const bool modelsDone = m.scene && (m.modelsArrived >= models_total(m) ||
                                        (m.workers > 0 && m.workersDone >= m.workers));
    const bool texturesDone = !m.terrainTexStarted || m.terrainTexDone;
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
    if (failed || (modelsDone && m.collDone && texturesDone && layersDone && skyDone && shaderDone && effectsDone) || elapsed >= kHeadlessTimeout)
        headless_capture(m);
}

void on_world(MapWin& m, std::unique_ptr<MapWinWorldMsg> r) {
    m.worldSeconds = r->seconds;
    if (!r->scene) {
        m.error = r->error;
        m.stage = L"Load failed: " + widen(r->error);
        SetWindowTextW(m.warnEdit, m.stage.c_str());
        update_status(m);
        maybe_capture(m);
        return;
    }
    m.scene = std::move(r->scene);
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
        m.view.set_world(*m.scene, std::move(r->foliage), std::move(r->groundDecals));
        m.setWorldMs = std::chrono::duration<float, std::milli>(Clock::now() - t0).count();
        apply_layer_buttons(m);
        frame_map(m);
        if (m.startCamera) m.fly = *m.startCamera;
        else if (m.homestead) frame_homestead(m);
        if (MapLookAt at; g_look_at.take(m.mapFileId, m.gen, at)) look_at(m, at.pos, at.radius);
    }
    refresh_warnings(m);
    wchar_t buf[256];
    swprintf(buf, 256, L"Map %u: world in %.1f s, %zu models, %zu props, %zu warnings; loading models...", m.mapFileId,
             r->seconds, m.scene->models.size(), m.scene->props.size(), m.scene->warnings.size());
    m.stage = buf;
    mapwin_start_collision(m.wnd, m.gen, m.scene);
    // Textures: the terrain thread starts first so it claims the terrain's;
    // each model worker then decodes the diffuse textures nobody claimed yet.
    m.claims = std::make_shared<MapWinTextureClaims>();
    m.dat = r->dat;
    if (r->dat) {
        mapwin_start_sky(m.wnd, m.gen, r->dat, m.scene, m.mapFileId);
        m.skyStarted = true;
        std::shared_ptr<Gw2Dat> dat = r->dat;   // copied: the model pool takes r->dat below
        mapwin_start_terrain_textures(m.wnd, m.gen, std::move(dat), m.scene, m.claims);
        m.terrainTexStarted = true;
    }
    if (!m.scene->models.empty()) {
        m.queue = std::make_shared<MapWinModelQueue>(m.scene, m.fly.pos);
        for (int k = 0; k < 3; ++k) m.reorderPos[k] = m.fly.pos[k];
        m.lastReorder = Clock::now();
        m.workers = mapwin_start_models(m.wnd, m.gen, std::move(r->dat), m.queue, m.claims);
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
    if (r->done) m.terrainTexDone = true;
    maybe_capture(m);
}

void on_sky(MapWin& m, std::unique_ptr<MapWinSkyMsg> r) {
    m.skyDone = true;
    m.skySeconds = r->seconds;
    m.skyWarnings = std::move(r->warnings);
    m.sky = std::move(r->modes);
    m.skyApproxWarnings = std::move(r->approxWarnings);
    m.skyApprox = std::move(r->approxModes);
    if (m.viewOk) {
        const auto t0 = Clock::now();
        m.view.set_sky(current_sky(m));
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
    if (m.scene) {
        if (m.walking && m.walker) {
            float hd[2];
            walk_delta(m.fly, m.keys, m.walkSpeed, dt, hd);
            const float before[3] = {m.fly.pos[0], m.fly.pos[1], m.fly.pos[2]};
            const castlemist::world::StepResult r = m.walker->step(m.fly.pos, hd, dt);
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
    run_sounds(m);
    run_effects(m);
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
    if (m.dirty && IsWindowVisible(m.wnd) && !IsIconic(m.wnd)) render_now(m);
}

void clear_keys(MapWin& m) {
    for (bool& k : m.keys) k = false;
}

void pick_at(MapWin& m, int x, int y) {
    if (!m.scene || !m.viewOk) return;
    const int i = m.view.pick(x, y, camera(m));
    if (i < 0 || static_cast<size_t>(i) >= m.scene->props.size()) {
        flash(m, L"Nothing picked (props must be loaded and the Props layer on).");
        return;
    }
    if (m.bare && mapwin_host_hooks().prop_picked && mapwin_host_hooks().prop_picked(static_cast<uint32_t>(i))) return;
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
        if (down && !(lparam & (1 << 30))) {   // first press, not auto-repeat
            switch (wparam) {
            case VK_TAB: if (m->walking) enter_fly(*m); else enter_walk(*m); break;
            case VK_SPACE: if (m->walking && m->walker) m->walker->jump(); break;
            case 'F': frame_map(*m); break;
            case 'N':
            case 'P':
            case VK_ESCAPE:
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
        if (was && std::abs(x - m->ldown.x) <= 4 && std::abs(y - m->ldown.y) <= 4) pick_at(*m, x, y);
        return 0;
    }
    case WM_CAPTURECHANGED:
        m->rdrag = m->lpress = false;
        return 0;
    case WM_MOUSEMOVE:
        if (m->rdrag) {
            const POINT p{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
            const float dx = static_cast<float>(p.x - m->last.x), dy = static_cast<float>(p.y - m->last.y);
            m->last = p;
            if (dx != 0 || dy != 0) {
                if (m->walking) walk_mouse(m->fly, dx, dy);   // no roll while walking
                else fly_mouse(m->fly, dx, dy);
                m->dirty = true;
            }
        }
        return 0;
    case WM_MOUSEWHEEL: {
        const float notches = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wparam)) / WHEEL_DELTA;
        if (m->walking) m->walkSpeed = std::clamp(m->walkSpeed * std::pow(1.25f, notches), 20.0f, 20000.0f);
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
    // unfreed: take them out now. (Range: WORLD..SHADER, all six.)
    static_assert(WM_APP_MAPWIN_MODELS > WM_APP_MAPWIN_WORLD && WM_APP_MAPWIN_COLLISION > WM_APP_MAPWIN_MODELS &&
                  WM_APP_MAPWIN_TEXTURES == WM_APP_MAPWIN_COLLISION + 1 &&
                  WM_APP_MAPWIN_SKY == WM_APP_MAPWIN_TEXTURES + 1 && WM_APP_MAPWIN_SHADER == WM_APP_MAPWIN_SKY + 1);
    MSG q;
    while (PeekMessageW(&q, hwnd, WM_APP_MAPWIN_WORLD, WM_APP_MAPWIN_SHADER, PM_REMOVE))
        mapwin_free_payload(q.message, q.lParam);
    while (PeekMessageW(&q, hwnd, WM_APP_MAPWIN_EFFECTS, WM_APP_MAPWIN_EFFECTS, PM_REMOVE))
        mapwin_free_payload(q.message, q.lParam);
    refuse_file_drops(hwnd);
    KillTimer(hwnd, TIMER_MW_FRAME);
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
        if (wparam == TIMER_MW_FRAME) tick(*m);
        else if (wparam == TIMER_MW_STATUS) {
            update_status(*m);
            maybe_capture(*m);
        }
        return 0;
    case WM_COMMAND:
        if (!m) break;
        switch (LOWORD(wparam)) {
        case ID_MW_WALK: enter_walk(*m); break;
        case ID_MW_FLY: enter_fly(*m); break;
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
        case ID_MW_SOUNDS:
            run_sounds(*m);   // off: silent before the click is over
            if (!m->headless)
                write_ui_pref_dword(L"MapWindowSounds",
                                    SendMessageW(m->bSounds, BM_GETCHECK, 0, 0) == BST_CHECKED ? 1u : 0u);
            break;
        case ID_MW_EFFECTS:
            run_effects(*m);
            if (!m->headless)
                write_ui_pref_dword(L"MapWindowEffects",
                                    SendMessageW(m->bEffects, BM_GETCHECK, 0, 0) == BST_CHECKED ? 1u : 0u);
            break;
        case ID_MW_SKY:
            m->skyTime = mapwin_next_sky(m->skyTime);
            apply_shading_buttons(*m);
            break;
        case ID_MW_SKY_APPROX:
            m->skyKind = SendMessageW(m->bSkyApprox, BM_GETCHECK, 0, 0) == BST_CHECKED
                             ? castlemist::render::WorldSkyKind::Approx
                             : castlemist::render::WorldSkyKind::Proven;
            if (m->viewOk && m->skyDone) m->view.set_sky(current_sky(*m));
            apply_shading_buttons(*m);
            break;
        case ID_MW_FOLIAGE:
            m->foliageOn = !m->foliageOn;
            apply_foliage(*m);
            break;
        case ID_MW_FOLIAGE_COLLIDERS:
        case ID_MW_FOLIAGE_ALL:
            m->foliageShow = LOWORD(wparam) == ID_MW_FOLIAGE_ALL ? castlemist::render::FoliageShow::All
                                                                 : castlemist::render::FoliageShow::Colliders;
            m->foliageOn = true;   // choosing a sub-mode shows it
            apply_foliage(*m);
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

bool mapwin_effects_from_pref(std::optional<DWORD> stored) { return !stored || *stored != 0; }

std::wstring mapwin_effects_tip(bool none) {
    return none ? L"This map has no effects of its own" : L"Show the fire, smoke, water, dust, lightning and lamp light near you, and rain and snow";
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
            swprintf(buf, 256, L" (%d terrain AMAT failed)", st.terrainAmatsFailed);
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
    return t == WorldSkyTime::Day ? WorldSkyTime::Night : t == WorldSkyTime::Night ? WorldSkyTime::Off : WorldSkyTime::Day;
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
    bool foliageOn = true;
    castlemist::render::FoliageShow foliageShow{};
    std::optional<FlyState> camera;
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
    m->archive = archive_generation();
    m->gen = mapwin_next_generation();
    // A start point waiting for this open is claimed by this window; any other is stale.
    g_look_at.opened(mapFileId, m->archive, m->gen);
    if (headless) m->headless = *headless;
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
    m->bMotion = mk(L"BUTTON", L"Motion", BS_AUTOCHECKBOX | BS_PUSHLIKE, next(65), y, 65, h, ID_MW_MOTION);
    m->bSky = mk(L"BUTTON", L"Sky: Day", BS_PUSHBUTTON, next(75), y, 75, h, ID_MW_SKY);
    // Checked: the approximate sky (labelled inputs); unchecked: the proven-only bake.
    m->bSkyApprox = mk(L"BUTTON", L"Approx sky", BS_AUTOCHECKBOX | BS_PUSHLIKE, next(80), y, 80, h, ID_MW_SKY_APPROX);
    // The props' particles (the last choice is kept in HKCU).
    m->bEffects = mk(L"BUTTON", L"Effects", BS_AUTOCHECKBOX, next(65), y, 65, h, ID_MW_EFFECTS);
    // The sounds near the camera (off by default; the last choice is kept in HKCU).
    m->bSounds = mk(L"BUTTON", L"Sounds", BS_AUTOCHECKBOX, next(65), y, 65, h, ID_MW_SOUNDS);
    x += 12;
    m->bReset = mk(L"BUTTON", L"Reset", BS_PUSHBUTTON, next(70), y, 70, h, ID_MW_RESET);
    m->bWarn = mk(L"BUTTON", L"Warnings", BS_AUTOCHECKBOX | BS_PUSHLIKE, next(80), y, 80, h, ID_MW_WARNINGS);
    // A homestead layout: its layer, open one, look at it, take it away; the text is part of the status line.
    m->homestead = std::move(home.plan);
    m->homeNote = std::move(home.note);
    m->bHome = mk(L"BUTTON", L"Homestead", BS_AUTOCHECKBOX, next(80), y, 80, h, ID_MW_HOMESTEAD);
    m->bHomeOpen = mk(L"BUTTON", L"Open layout...", BS_PUSHBUTTON, next(95), y, 95, h, ID_MW_HOMESTEAD_OPEN);
    m->bHomeFrame = mk(L"BUTTON", L"Frame layout", BS_PUSHBUTTON, next(90), y, 90, h, ID_MW_HOMESTEAD_FRAME);
    m->bHomeOff = mk(L"BUTTON", L"Take layout away", BS_PUSHBUTTON, next(110), y, 110, h, ID_MW_HOMESTEAD_OFF);
    m->homeText = mk(L"STATIC", L"", SS_LEFT | SS_NOPREFIX, 0, 0, 0, 0, ID_MW_HOMESTEAD_TEXT);
    ShowWindow(m->homeText, SW_HIDE);
    for (HWND b : {m->bHome, m->bHomeFrame}) EnableWindow(b, FALSE);   // until its decorations are placed
    EnableWindow(m->bHomeOff, m->homestead != nullptr);
    refresh_home_text(*m);
    x += 12;
    m->help = mk(L"STATIC",
       L"WASD move, Q/E down/up, Shift fast, Ctrl slow, right-drag look, wheel speed, Tab walk/fly, Space jump, "
       L"click a prop to open it, F frame",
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
    }
    if (m->headless) m->skyTime = m->headless->sky;
    if (m->headless) m->skyKind = m->headless->skyKind;
    SendMessageW(m->bSkyApprox, BM_SETCHECK,
                 m->skyKind == castlemist::render::WorldSkyKind::Approx ? BST_CHECKED : BST_UNCHECKED, 0);
    if (m->headless && m->headless->foliage >= 0) {
        m->foliageOn = m->headless->foliage > 0;
        if (m->headless->foliage == 2) m->foliageShow = castlemist::render::FoliageShow::All;
    }

    if (look && !m->headless && look->mapFileId == mapFileId) {
        for (const auto& [id, on] : look->checks)
            SendMessageW(GetDlgItem(m->wnd, id), BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
        m->skyTime = look->skyTime;
        m->skyKind = look->skyKind;
        m->foliageOn = look->foliageOn;
        m->foliageShow = look->foliageShow;
        m->startCamera = look->camera;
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

    if (m->headless && !headless_homestead(*m)) {
        headless_capture(*m);
        DestroyWindow(m->wnd);
        return false;
    }
    if (!m->headless) accept_file_drops(m->wnd, open_dropped_layout);
    if (!host) ShowWindow(m->wnd, SW_SHOW);
    SetFocus(m->surface);
    update_status(*m);
    SetTimer(m->wnd, TIMER_MW_FRAME, 16, nullptr);
    SetTimer(m->wnd, TIMER_MW_STATUS, 250, nullptr);
    mapwin_start_world(m->wnd, m->gen, m->datPath, mapFileId, m->homestead);
    return true;
}

} // namespace

MapWinHostHooks& mapwin_host_hooks() {
    static MapWinHostHooks hooks;
    return hooks;
}

void open_map_window(HWND owner, uint32_t mapFileId, const MapWinHeadless* headless) {
    g_look_at = {};   // an open of its own: no start point waiting from the portal viewer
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
    for (HWND b : {m.bTerrain, m.bProps, m.bColl, m.bWater, m.bMaterials, m.bShader, m.bInGame, m.bMotion, m.bSkyApprox, m.bWarn})
        k.checks.emplace_back(GetDlgCtrlID(b), SendMessageW(b, BM_GETCHECK, 0, 0) == BST_CHECKED);
    k.skyTime = m.skyTime;
    k.skyKind = m.skyKind;
    k.foliageOn = m.foliageOn;
    k.foliageShow = m.foliageShow;
    if (camera && m.scene) k.camera = m.fly;
    g_keep = std::move(k);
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

bool mapwin_look_at(uint32_t file, const float pos[3], float radius) {
    const uint64_t archive = archive_generation();
    if (!g_look_at.ask(file, pos, radius, archive)) return false;
    // The open window serves only when it shows that map of this same archive.
    if (g_mw && g_mw->mapFileId == file && g_mw->archive == archive) {
        if (g_mw->viewOk && g_mw->scene) {
            g_look_at = {};
            look_at(*g_mw, pos, radius);
            return true;
        }
        if (g_mw->viewOk) {
            g_look_at.opened(file, archive, g_mw->gen);   // still loading that world: there once loaded
            return true;
        }
    }
    return false;   // kept for the open the caller makes next (open_map_window_at)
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
    out.terrain = m.bTerrain;
    out.props = m.bProps;
    out.collision = m.bColl;
    out.water = m.bWater;
    out.foliage = m.bFoliage;
    out.materials = m.bMaterials;
    out.shader = m.bShader;
    out.inGame = m.bInGame;
    out.fog = m.bFog;
    out.motion = m.bMotion;
    out.sky = m.bSky;
    out.skyApprox = m.bSkyApprox;
    out.reset = m.bReset;
    out.warnings = m.bWarn;
    out.effects = m.bEffects;
    out.homestead = m.bHome;
    out.homesteadOpen = m.bHomeOpen;
    out.homesteadFrame = m.bHomeFrame;
    out.homesteadOff = m.bHomeOff;
    out.homesteadText = m.homeText;
    out.effectsTip = mapwin_effects_tip(no_effects(m));
    out.sounds = m.bSounds;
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
