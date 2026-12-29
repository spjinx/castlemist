/// @file
/// @brief Tests for the Map window's pure input maths (src/ui/detail/map_window.h).

#include "test_framework.h"
#include "castlemist/extract/model_types.h"

#include "detail/map_window.h"
#include "detail/map_window_sounds.h"
#include "detail/map_window_loader.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <string>
#include <thread>

using namespace castlemist::ui;

namespace {

float dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float len3(const float a[3]) { return std::sqrt(dot3(a, a)); }

FlyState make_state() {
    FlyState s;
    s.pos[0] = 10; s.pos[1] = 20; s.pos[2] = -30;
    // Looking along a diagonal, level (up = -Z).
    const float r = 1.0f / std::sqrt(2.0f);
    s.fwd[0] = r; s.fwd[1] = r; s.fwd[2] = 0;
    s.up[0] = 0; s.up[1] = 0; s.up[2] = -1;
    s.speed = 100;
    return s;
}

} // namespace

CM_TEST(map_window, fly_forward_moves_along_fwd) {
    FlyState s = make_state();
    bool keys[8] = {};
    keys[MW_FWD] = true;
    // The brief's "dt 0.5, speed 100" would be clamped to dt 0.1 (see
    // fly_dt_clamped); the same 50-unit step at an unclamped dt:
    s.speed = 1000;
    CHECK(fly_step(s, keys, 0.05f));
    const float r = 1.0f / std::sqrt(2.0f);
    CHECK_NEAR(s.pos[0], 10 + r * 50, 1e-3);
    CHECK_NEAR(s.pos[1], 20 + r * 50, 1e-3);
    CHECK_NEAR(s.pos[2], -30, 1e-3);
}

CM_TEST(map_window, fly_up_is_world_up) {
    FlyState s = make_state();
    // Roll the camera 90 degrees: its own up now lies in the XY plane.
    s.fwd[0] = 1; s.fwd[1] = 0; s.fwd[2] = 0;
    s.up[0] = 0; s.up[1] = 1; s.up[2] = 0;
    bool keys[8] = {};
    keys[MW_UP] = true;
    CHECK(fly_step(s, keys, 0.05f));
    CHECK_NEAR(s.pos[0], 10, 1e-4);
    CHECK_NEAR(s.pos[1], 20, 1e-4);
    CHECK_NEAR(s.pos[2], -30 - 100 * 0.05f, 1e-4);   // world up is -Z

    FlyState d = make_state();
    bool down[8] = {};
    down[MW_DOWN] = true;
    fly_step(d, down, 0.05f);
    CHECK_NEAR(d.pos[2], -30 + 100 * 0.05f, 1e-4);
}

CM_TEST(map_window, fly_dt_clamped) {
    FlyState a = make_state(), b = make_state();
    bool keys[8] = {};
    keys[MW_RIGHT] = true;
    fly_step(a, keys, 5.0f);
    fly_step(b, keys, 0.1f);
    for (int i = 0; i < 3; ++i) CHECK_NEAR(a.pos[i], b.pos[i], 1e-4);
    // and it did move
    CHECK(std::fabs(a.pos[0] - 10) + std::fabs(a.pos[1] - 20) > 1.0f);
}

CM_TEST(map_window, fly_speed_modifiers) {
    FlyState fast = make_state(), slow = make_state();
    bool kf[8] = {}, ks[8] = {};
    kf[MW_UP] = kf[MW_FAST] = true;
    ks[MW_UP] = ks[MW_SLOW] = true;
    fly_step(fast, kf, 0.1f);
    fly_step(slow, ks, 0.1f);
    CHECK_NEAR(fast.pos[2], -30 - 100 * 6 * 0.1f, 1e-3);
    CHECK_NEAR(slow.pos[2], -30 - 100 * 0.15f * 0.1f, 1e-3);
    bool none[8] = {};
    FlyState still = make_state();
    CHECK_FALSE(fly_step(still, none, 0.1f));
}

CM_TEST(map_window, fly_mouse_pitch_past_vertical_no_flip) {
    FlyState s = make_state();
    // +200 degrees of pitch in 10-pixel steps (0.0032 rad per pixel).
    const float total = 200.0f * 3.14159265f / 180.0f;
    const int steps = static_cast<int>(total / (10 * 0.0032f));
    float prevFwd[3] = {s.fwd[0], s.fwd[1], s.fwd[2]};
    for (int i = 0; i < steps; ++i) {
        fly_mouse(s, 0, 10);
        CHECK_NEAR(len3(s.fwd), 1.0f, 1e-4);
        CHECK_NEAR(len3(s.up), 1.0f, 1e-4);
        CHECK_NEAR(dot3(s.fwd, s.up), 0.0f, 1e-4);
        // Each step turns by 0.032 rad: no sudden snap over the pole.
        CHECK(dot3(prevFwd, s.fwd) > std::cos(0.05f));
        prevFwd[0] = s.fwd[0]; prevFwd[1] = s.fwd[1]; prevFwd[2] = s.fwd[2];
    }
    // Past vertical: the camera now looks back over its start, upside down.
    const float r = 1.0f / std::sqrt(2.0f);
    const float start[3] = {r, r, 0};
    CHECK(dot3(s.fwd, start) < 0);
    CHECK(s.up[2] > 0);   // camera up points down the world (+Z)
}

CM_TEST(map_window, fly_mouse_drag_right_turns_right) {
    FlyState s = make_state();
    s.fwd[0] = 1; s.fwd[1] = 0; s.fwd[2] = 0;
    float right[3];
    fly_right(s, right);
    fly_mouse(s, 50, 0);
    CHECK(dot3(s.fwd, right) > 0.1f);
    CHECK_NEAR(s.fwd[2], 0, 1e-4);   // a level yaw stays level
}

CM_TEST(map_window, adjust_speed_clamps) {
    FlyState s = make_state();
    fly_adjust_speed(s, 1);
    CHECK_NEAR(s.speed, 125, 1e-3);
    fly_adjust_speed(s, -1000);
    CHECK_NEAR(s.speed, 1, 1e-6);
    fly_adjust_speed(s, 1000);
    CHECK_NEAR(s.speed, 200000, 1e-2);
}

CM_TEST(map_window, walk_delta_is_horizontal) {
    FlyState s = make_state();
    // Looking 45 degrees down: the walk step still has full length on XY.
    const float r = 1.0f / std::sqrt(2.0f);
    s.fwd[0] = r; s.fwd[1] = 0; s.fwd[2] = r;
    s.up[0] = r; s.up[1] = 0; s.up[2] = -r;
    bool keys[8] = {};
    keys[MW_FWD] = true;
    keys[MW_UP] = true;   // ignored in walk
    float hd[2];
    walk_delta(s, keys, 300, 0.1f, hd);
    CHECK_NEAR(hd[0], 30, 1e-3);
    CHECK_NEAR(hd[1], 0, 1e-3);
    bool none[8] = {};
    walk_delta(s, none, 300, 0.1f, hd);
    CHECK_NEAR(hd[0], 0, 1e-6);
    CHECK_NEAR(hd[1], 0, 1e-6);
}

CM_TEST(map_window, input_maps_movement_keys) {
    CHECK_EQ(map_win_key('W'), static_cast<int>(MW_FWD));
    CHECK_EQ(map_win_key('A'), static_cast<int>(MW_LEFT));
    CHECK_EQ(map_win_key('S'), static_cast<int>(MW_BACK));
    CHECK_EQ(map_win_key('D'), static_cast<int>(MW_RIGHT));
    CHECK_EQ(map_win_key('Q'), static_cast<int>(MW_DOWN));
    CHECK_EQ(map_win_key('E'), static_cast<int>(MW_UP));
    CHECK_EQ(map_win_key(VK_SHIFT), static_cast<int>(MW_FAST));
    CHECK_EQ(map_win_key(VK_CONTROL), static_cast<int>(MW_SLOW));
    CHECK_EQ(map_win_key('X'), -1);
}

CM_TEST(map_window, pool_size_is_hw_minus_one) {
    CHECK_EQ(mapwin_pool_size(0), 1);    // hardware_concurrency() may report 0
    CHECK_EQ(mapwin_pool_size(1), 1);
    CHECK_EQ(mapwin_pool_size(2), 1);
    CHECK_EQ(mapwin_pool_size(9), 8);
    CHECK_EQ(mapwin_pool_size(32), 31);
}

CM_TEST(map_window, wait_workers_waits_for_a_counted_thread) {
    CHECK(mapwin_wait_workers(0));   // nothing running yet
    std::atomic<bool> started{false}, release{false};
    std::thread t([&] {
        MapWinLiveThread live;   // the same RAII guard every worker body starts with
        started = true;
        while (!release) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    });
    while (!started) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK_FALSE(mapwin_wait_workers(50));   // times out while it runs
    release = true;
    t.join();
    CHECK(mapwin_wait_workers(1000));       // and succeeds once it ended
}

CM_TEST(map_window, texture_claims_once) {
    MapWinTextureClaims c;
    CHECK(c.claim(5));
    CHECK_FALSE(c.claim(5));   // already taken by another worker
    CHECK_FALSE(c.claim(0));   // no texture
    CHECK(c.claim(6));
}

CM_TEST(map_window, shading_text) {
    CHECK(mapwin_shading_is_geometry("geometry"));
    CHECK(mapwin_shading_is_geometry("GEOMETRY"));
    CHECK(!mapwin_shading_is_geometry("materials"));
    CHECK(!mapwin_shading_is_geometry(""));
    CHECK(!mapwin_shading_is_geometry("foo"));
}

CM_TEST(map_window, shading_from_text) {
    using castlemist::render::WorldShading;
    CHECK(mapwin_shading_from_text("shader") == WorldShading::Shader);
    CHECK(mapwin_shading_from_text("Shader") == WorldShading::Shader);
    CHECK(mapwin_shading_from_text("GEOMETRY") == WorldShading::Geometry);
    CHECK(mapwin_shading_from_text("materials") == WorldShading::Materials);
    CHECK(mapwin_shading_from_text("") == WorldShading::Materials);
    CHECK(mapwin_shading_from_text("shaders") == WorldShading::Materials);
    CHECK(mapwin_shading_from_text("ingame") == WorldShading::InGame);
    CHECK(mapwin_shading_from_text("In-Game") == WorldShading::InGame);
    CHECK(mapwin_shading_from_text("in game") == WorldShading::Materials);
}

CM_TEST(map_window, shading_names) {
    using castlemist::render::WorldShading;
    CHECK(std::string(mapwin_shading_name(WorldShading::Geometry)) == "geometry");
    CHECK(std::string(mapwin_shading_name(WorldShading::Materials)) == "materials");
    CHECK(std::string(mapwin_shading_name(WorldShading::Shader)) == "shader");
    CHECK(std::string(mapwin_shading_name(WorldShading::InGame)) == "ingame");
    // The name reads back as the same shading.
    for (WorldShading s : {WorldShading::Geometry, WorldShading::Materials, WorldShading::Shader, WorldShading::InGame})
        CHECK(mapwin_shading_from_text(mapwin_shading_name(s)) == s);
    CHECK(castlemist::render::world_shading_uses_game(WorldShading::Shader));
    CHECK(castlemist::render::world_shading_uses_game(WorldShading::InGame));
    CHECK(!castlemist::render::world_shading_uses_game(WorldShading::Materials));
    CHECK(!castlemist::render::world_shading_uses_game(WorldShading::Geometry));
}

// The Fog toggle's hook and saved preference (map_window.cpp): on unless told off.
CM_TEST(map_window, fog_hook_and_preference) {
    CHECK_EQ(mapwin_fog_from_text("off"), 0);
    CHECK_EQ(mapwin_fog_from_text("OFF"), 0);
    CHECK_EQ(mapwin_fog_from_text("0"), 0);
    CHECK_EQ(mapwin_fog_from_text("on"), 1);
    CHECK_EQ(mapwin_fog_from_text("1"), 1);
    CHECK_EQ(mapwin_fog_from_text(""), -1);      // unset: the window's default
    CHECK_EQ(mapwin_fog_from_text("maybe"), -1);
    CHECK(mapwin_fog_from_pref(std::nullopt));   // never saved: on
    CHECK(mapwin_fog_from_pref(1u));
    CHECK(!mapwin_fog_from_pref(0u));
    CHECK(castlemist::render::WorldMaterialSettings{}.fog);
    CHECK(MapWinHeadless{}.fog < 0);
}

CM_TEST(map_window, ingame_status_text) {
    using castlemist::render::WorldShading;
    castlemist::render::WorldViewStats st;
    st.shaderInstances = 1134;
    st.shaderDraws = 2564;
    st.shaderMB = 270.6f;
    CHECK(mapwin_shader_status(WorldShading::InGame, st) == L"in-game 1134 inst, 2564 draws, game 271 MB");
    // No draw budget: everything in view draws; animated props on their skinned
    // game shader are counted, and only missing shaders send props back to Materials.
    st.shaderSkinned = 226;
    st.shaderNoShader = 41;
    st.shaderAnimated = 54;
    CHECK(mapwin_shader_status(WorldShading::InGame, st) ==
          L"in-game 1134 inst, 2564 draws, 226 animated (95 to Materials: 0 pending, 41 no shader, 54 animated), "
          L"game 271 MB");
    // Terrain: the chunks in view on their game material, then failed AMATs.
    castlemist::render::WorldViewStats t;
    t.shaderMB = 12.0f;
    t.terrainGame = 40;
    t.terrainGameFallback = 2;
    CHECK(mapwin_shader_status(WorldShading::InGame, t) == L"in-game 0 inst, 0 draws, terrain 40/42 chunks, game 12 MB");
    t.shaderFoliageGame = 7;
    CHECK(mapwin_shader_status(WorldShading::InGame, t) ==
          L"in-game 0 inst, 0 draws, foliage 7, terrain 40/42 chunks, game 12 MB");
    t.shaderFoliageGame = 0;
    t.terrainAmatsFailed = 1;
    CHECK(mapwin_shader_status(WorldShading::InGame, t) ==
          L"in-game 0 inst, 0 draws, terrain 40/42 chunks (1 terrain AMAT failed), game 12 MB");
    // Water: on its game material, waiting for it, or failed (the Materials preset water stands in).
    t.terrainAmatsFailed = 0;
    t.waterGame = 1;
    t.waterGameState = 2;
    CHECK(mapwin_shader_status(WorldShading::InGame, t) ==
          L"in-game 0 inst, 0 draws, terrain 40/42 chunks, water game, game 12 MB");
    t.waterGame = 0;
    CHECK(mapwin_shader_status(WorldShading::InGame, t) == L"in-game 0 inst, 0 draws, terrain 40/42 chunks, game 12 MB");
    t.waterGameState = 1;
    CHECK(mapwin_shader_status(WorldShading::InGame, t) ==
          L"in-game 0 inst, 0 draws, terrain 40/42 chunks, water pending, game 12 MB");
    t.waterGameState = 3;
    CHECK(mapwin_shader_status(WorldShading::InGame, t) ==
          L"in-game 0 inst, 0 draws, terrain 40/42 chunks, water to Materials (failed), game 12 MB");
    t.waterGameState = 0;
    // The Shader text is unchanged by the In-game counts.
    st.shaderPending = st.shaderNoShader = st.shaderAnimated = 0;
    CHECK(mapwin_shader_status(WorldShading::Shader, st) == L"shader 1134 inst");
}

CM_TEST(map_window, shader_status_text) {
    using castlemist::render::WorldShading;
    castlemist::render::WorldViewStats st;
    st.shaderInstances = 412;
    CHECK(mapwin_shader_status(WorldShading::Materials, st).empty());
    CHECK(mapwin_shader_status(WorldShading::Shader, st) == L"shader 412 inst");
    st.shaderPending = 12;
    st.shaderNoShader = 20;
    st.shaderAnimated = 6;
    st.shaderCapped = 1;
    CHECK(mapwin_shader_status(WorldShading::Shader, st) ==
          L"shader 412 inst (39 to Materials: 12 pending, 20 no shader, 6 animated, 1 over cap)");
}

CM_TEST(map_window, foliage_from_text) {
    CHECK_EQ(mapwin_foliage_from_text(""), -1);
    CHECK_EQ(mapwin_foliage_from_text("bogus"), -1);
    CHECK_EQ(mapwin_foliage_from_text("off"), 0);
    CHECK_EQ(mapwin_foliage_from_text("OFF"), 0);
    CHECK_EQ(mapwin_foliage_from_text("colliders"), 1);
    CHECK_EQ(mapwin_foliage_from_text("Colliders"), 1);
    CHECK_EQ(mapwin_foliage_from_text("all"), 2);
}

CM_TEST(map_window, foliage_status_text) {
    castlemist::render::WorldViewStats st;
    st.foliageVisible = 312;
    st.foliagePlaced = 4381;
    CHECK(mapwin_foliage_status(st) == L"fol 312/4381");
}

CM_TEST(map_window, sky_button_cycles) {
    using castlemist::render::WorldSkyTime;
    CHECK(mapwin_next_sky(WorldSkyTime::Day) == WorldSkyTime::Night);
    CHECK(mapwin_next_sky(WorldSkyTime::Night) == WorldSkyTime::Off);
    CHECK(mapwin_next_sky(WorldSkyTime::Off) == WorldSkyTime::Day);
}

// GW2_MAPWIN_FOCUS=horizon: the framed camera, levelled so the horizon
// crosses the middle of the shot (the sky's upper half shows).
CM_TEST(map_window, level_camera_keeps_heading_and_position) {
    castlemist::render::WorldCamera c;
    c.pos[0] = 1; c.pos[1] = 2; c.pos[2] = -3000;
    c.fwd[0] = 0.6f; c.fwd[1] = 0.0f; c.fwd[2] = 0.8f;   // steeply down (+Z)
    c.up[0] = -0.8f; c.up[1] = 0; c.up[2] = 0.6f;
    mapwin_level_camera(c);
    CHECK_NEAR(c.fwd[0], 1.0f, 1e-6f);
    CHECK_NEAR(c.fwd[2], 0.0f, 1e-6f);
    CHECK_NEAR(c.up[2], -1.0f, 1e-6f);
    CHECK_EQ(c.pos[2], -3000.0f);
    castlemist::render::WorldCamera down;   // straight down: heading +X
    down.fwd[0] = 0; down.fwd[1] = 0; down.fwd[2] = 1;
    mapwin_level_camera(down);
    CHECK_NEAR(down.fwd[0], 1.0f, 1e-6f);
}

CM_TEST(map_window, material_status_text) {
    castlemist::render::WorldViewStats st;
    st.textures = 12;
    st.textureMB = 3.44f;
    st.animated = 5;
    st.unresolvedClips = 1;
    CHECK(mapwin_material_status(st) == L"tex 12 (3.4 MB)  anim 5/1");
    st.texturesFailed = 3;
    CHECK(mapwin_material_status(st) == L"tex 12 (3.4 MB)  anim 5/1 (3 failed)");
}

CM_TEST(map_window, clock_step) {
    CHECK(mapwin_clock_step(1.0, 0.05f, false) == 1.0);
    CHECK(std::fabs(mapwin_clock_step(1.0, 0.05f, true) - 1.05) < 1e-6);
    CHECK(std::fabs(mapwin_clock_step(1.0, 5.0f, true) - 1.1) < 1e-6);   // a stall adds at most 0.1
    CHECK(mapwin_clock_step(1.0, -2.0f, true) == 1.0);                    // negative dt is 0
}

// Walk mode looks like a person turning their head: yaw about WORLD up, pitch
// clamped short of vertical, and never any roll. Fly mode's free look lets
// circles of the mouse build up roll, which tipped the whole view in walk mode.
CM_TEST(map_window, walk_mouse_circles_never_roll) {
    FlyState s = make_state();
    s.fwd[0] = 1; s.fwd[1] = 0; s.fwd[2] = 0;
    s.up[0] = 0; s.up[1] = 0; s.up[2] = -1;
    // Hundreds of small circles: the motion that rolled the free-look camera.
    for (int i = 0; i < 4000; ++i) {
        const float a = static_cast<float>(i) * 0.3f;
        walk_mouse(s, 12 * std::cos(a), 12 * std::sin(a));
        float right[3];
        fly_right(s, right);
        CHECK_NEAR(right[2], 0.0f, 1e-4);   // right stays horizontal: no roll
        CHECK(s.up[2] < 0);                 // camera up stays on the world-up side
        CHECK_NEAR(len3(s.fwd), 1.0f, 1e-4);
        CHECK_NEAR(dot3(s.fwd, s.up), 0.0f, 1e-4);
    }
    // The same circles in fly mode do roll, which is why walk needs its own look.
    FlyState f = make_state();
    f.fwd[0] = 1; f.fwd[1] = 0; f.fwd[2] = 0;
    f.up[0] = 0; f.up[1] = 0; f.up[2] = -1;
    for (int i = 0; i < 4000; ++i) {
        const float a = static_cast<float>(i) * 0.3f;
        fly_mouse(f, 12 * std::cos(a), 12 * std::sin(a));
    }
    float fr[3];
    fly_right(f, fr);
    CHECK(std::fabs(fr[2]) > 0.05f);
}

CM_TEST(map_window, walk_mouse_turns_like_fly_and_clamps_pitch) {
    FlyState s = make_state();
    s.fwd[0] = 1; s.fwd[1] = 0; s.fwd[2] = 0;
    s.up[0] = 0; s.up[1] = 0; s.up[2] = -1;
    float right[3];
    fly_right(s, right);
    walk_mouse(s, 50, 0);
    CHECK(dot3(s.fwd, right) > 0.1f);   // drag right turns right
    CHECK_NEAR(s.fwd[2], 0, 1e-4);
    walk_mouse(s, 0, 40);
    CHECK(s.fwd[2] > 0.05f);            // drag down looks down (+Z is down)
    // Far past vertical either way: pitch stops short of straight down/up, no flip.
    for (int i = 0; i < 400; ++i) walk_mouse(s, 0, 20);
    CHECK(s.fwd[2] < 0.999f);
    CHECK(s.fwd[2] > 0.99f);
    CHECK(s.up[2] < 0);
    for (int i = 0; i < 800; ++i) walk_mouse(s, 0, -20);
    CHECK(s.fwd[2] > -0.999f);
    CHECK(s.fwd[2] < -0.99f);
    CHECK(s.up[2] < 0);
}

CM_TEST(map_window, level_roll_keeps_heading_and_pitch) {
    FlyState s = make_state();
    // A rolled, pitched fly camera: forward 30 degrees down toward +X, rolled 40 degrees.
    const float p = 30.0f * 3.14159265f / 180.0f;
    s.fwd[0] = std::cos(p); s.fwd[1] = 0; s.fwd[2] = std::sin(p);
    s.up[0] = std::sin(p); s.up[1] = 0; s.up[2] = -std::cos(p);
    fly_mouse(s, 0, 0);
    const float before[3] = {s.fwd[0], s.fwd[1], s.fwd[2]};
    // Roll it: rotate up about forward.
    const float c = std::cos(0.7f), sn = std::sin(0.7f);
    float right[3];
    fly_right(s, right);
    for (int k = 0; k < 3; ++k) s.up[k] = s.up[k] * c + right[k] * sn;
    level_roll(s);
    fly_right(s, right);
    CHECK_NEAR(right[2], 0.0f, 1e-4);
    CHECK(s.up[2] < 0);
    CHECK(dot3(s.fwd, before) > 0.9999f);
    // Straight down: heading is lost, but the basis stays valid.
    FlyState d = make_state();
    d.fwd[0] = 0; d.fwd[1] = 0; d.fwd[2] = 1;
    d.up[0] = 1; d.up[1] = 0; d.up[2] = 0;
    level_roll(d);
    CHECK_NEAR(len3(d.fwd), 1.0f, 1e-4);
    CHECK_NEAR(len3(d.up), 1.0f, 1e-4);
    CHECK_NEAR(dot3(d.fwd, d.up), 0.0f, 1e-4);
    CHECK(d.fwd[2] < 0.999f);
}

// A Game Content Portal start point belongs to the one open it was asked for: a window
// closed before its world loaded takes it along, so a later open of the same map does
// not fly to it; another map's or another archive's window drops it.
CM_TEST(map_window, look_at_belongs_to_one_open) {
    const float p[3] = {100, -200, -30};
    MapLookAt a;
    MapLookAt out;
    CHECK(a.ask(500, p, 150, 7));
    a.opened(500, 7, 41);   // the open it was asked for
    CHECK(!a.take(500, 40, out));   // another window
    a.closed(41);   // closed before its world loaded
    CHECK(a.file == 0u);
    a.opened(500, 7, 42);   // the same map opened by hand
    CHECK(!a.take(500, 42, out));

    // Claimed, then loaded: taken once.
    CHECK(a.ask(500, p, 150, 7));
    a.opened(500, 7, 43);
    a.closed(12);   // some older window closing changes nothing
    CHECK(a.take(500, 43, out));
    CHECK_EQ(out.pos[1], -200.0f);
    CHECK_EQ(out.radius, 150.0f);
    CHECK(!a.take(500, 43, out));

    // An open of another map, or of the same map in another archive, drops it.
    CHECK(a.ask(500, p, 150, 7));
    a.opened(501, 7, 44);
    CHECK(a.file == 0u);
    CHECK(a.ask(500, p, 150, 7));
    a.opened(500, 8, 45);
    CHECK(a.file == 0u);
    // A claimed request is not claimed again by a second window.
    CHECK(a.ask(500, p, 150, 7));
    a.opened(500, 7, 46);
    a.opened(500, 7, 47);
    CHECK(a.file == 0u);

    // Points that are not finite, and no map, are refused outright.
    const float nan3[3] = {std::nanf(""), 0, 0};
    const float inf3[3] = {0, INFINITY, 0};
    CHECK(!a.ask(500, nan3, 150, 7));
    CHECK(!a.ask(500, inf3, 150, 7));
    CHECK(!a.ask(500, p, std::nanf(""), 7));
    CHECK(!a.ask(0, p, 150, 7));
    CHECK(a.file == 0u);
}

// The clips a model's hidden parts are taken from: its plants count as a placement without one.
CM_TEST(map_window, a_models_clips_count_its_plants) {
    auto scene = std::make_shared<castlemist::world::WorldScene>();
    scene->models = {{10}, {11}, {12}};
    scene->props.resize(4);
    scene->props[0].animSequence = scene->props[1].animSequence = 463;
    scene->props[2].model = scene->props[3].model = 1;
    scene->props[2].animSequence = 463;
    const float cam[3] = {0, 0, 0};
    using Clips = std::vector<uint64_t>;
    {
        const castlemist::ui::MapWinModelQueue q(scene, cam);
        CHECK(q.clips_of(0) == Clips({463}));
        CHECK(q.clips_of(1) == Clips({463, 0}));   // one stands still
        CHECK(q.clips_of(2) == Clips({0}));
    }
    scene->zones.instances.resize(1);   // a plant of model 0
    const castlemist::ui::MapWinModelQueue q(scene, cam);
    CHECK(q.clips_of(0) == Clips({463, 0}));
}

// The Effects button: the last choice, on before there is one; its tip says why it is greyed.
CM_TEST(map_window, the_effects_button) {
    CHECK(mapwin_effects_from_pref(std::nullopt));
    CHECK(mapwin_effects_from_pref(1));
    CHECK_FALSE(mapwin_effects_from_pref(0));
    CHECK(mapwin_effects_tip(true) != mapwin_effects_tip(false));
}

// Workers ready the particles nearest the camera first, and stop when the window goes.
CM_TEST(map_window, effect_queue_takes_the_nearest) {
    auto s = std::make_shared<castlemist::world::WorldScene>();
    s->models.resize(3);
    for (int i = 0; i < 4; ++i) {
        castlemist::world::PropInstance p;
        p.model = static_cast<uint32_t>(i % 3);
        p.world[12] = 1000.0f * i;   // model 0 at 0 and 3000, 1 at 1000, 2 at 2000
        if (i == 0) p.animSequence = 5;
        s->props.push_back(p);
    }
    s->zones.instances.resize(1);   // a plant of model 2, far off
    s->zones.instances[0].model = 2;
    s->zones.instances[0].world[12] = -9000;
    MapWinEffectQueue q(s);
    for (uint32_t m : {0u, 1u, 2u}) q.add(m);
    const float eye[3] = {2900, 0, 0};
    q.look(eye);
    uint32_t m = 9;
    std::vector<uint64_t> n;
    const auto go = [] { return false; };
    CHECK(q.pop(m, n, go) && m == 0 && n == std::vector<uint64_t>({5, 0}));
    CHECK(q.pop(m, n, go) && m == 2 && n.size() == 2);
    CHECK_FALSE(q.pop(m, n, [] { return true; }));
    CHECK(q.pop(m, n, go) && m == 1);
    CHECK_FALSE(q.pop(m, n, [] { return true; }));   // empty: does not wait for ever
}

// The window's newest list of textures counts; one being decoded is not decoded twice.
CM_TEST(map_window, sharp_queue_follows_the_window) {
    MapWinSharpQueue q;
    const auto go = [] { return false; };
    uint32_t id = 0;
    CHECK(q.idle());
    q.want({5, 6});
    CHECK(q.pop(id, go) && id == 5);
    q.want({7, 5, 6});
    CHECK(q.pop(id, go) && id == 7);
    q.want({});
    CHECK_FALSE(q.pop(id, [] { return true; }));
    CHECK_FALSE(q.idle());   // 5 and 7 are being decoded
    for (uint32_t t : {5u, 7u}) {
        auto x = std::make_shared<CappedTexture>();
        x->fileId = t;
        x->mips.emplace_back(100);
        q.done(x);
    }
    CHECK_EQ(q.take(150).size(), size_t(1));   // 150 bytes' worth
    CHECK_FALSE(q.idle());
    CHECK_EQ(q.take(10).size(), size_t(1));    // always one
    CHECK(q.idle());
}

// Off, Effects readies nothing more; the window closing still ends the wait.
CM_TEST(map_window, effect_queue_pauses) {
    auto s = std::make_shared<castlemist::world::WorldScene>();
    s->models.resize(1);
    MapWinEffectQueue q(s);
    q.add(0);
    q.pause(true);
    std::atomic<int> got{0};
    std::atomic<bool> closed{false};
    auto take = [&] {
        uint32_t m = 9;
        std::vector<uint64_t> n;
        got = q.pop(m, n, [&] { return closed.load(); }) ? 1 : 2;
    };
    std::thread first(take);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK_EQ(got.load(), 0);
    q.pause(false);
    first.join();
    CHECK_EQ(got.load(), 1);
    q.add(0);
    q.pause(true);
    got = 0;
    std::thread second(take);
    closed = true;
    second.join();
    CHECK_EQ(got.load(), 2);
}

// The Sounds button: off until it was asked for once, greyed only when it is known to be of no use.
CM_TEST(map_window, the_sounds_button) {
    using castlemist::ui::MapWinSoundState;
    CHECK_FALSE(castlemist::ui::mapwin_sounds_from_pref(std::nullopt));
    CHECK_FALSE(castlemist::ui::mapwin_sounds_from_pref(0ul));
    CHECK(castlemist::ui::mapwin_sounds_from_pref(1ul));
    for (MapWinSoundState s : {MapWinSoundState::Unasked, MapWinSoundState::Reading, MapWinSoundState::Ready})
        CHECK(castlemist::ui::mapwin_sound_enabled(s));
    for (MapWinSoundState s : {MapWinSoundState::None, MapWinSoundState::NoIndex, MapWinSoundState::Failed}) {
        CHECK_FALSE(castlemist::ui::mapwin_sound_enabled(s));
        CHECK(castlemist::ui::mapwin_sound_tip(s) != castlemist::ui::mapwin_sound_tip(MapWinSoundState::Ready));
    }
    // Nothing found is only "none" when all of it could be read.
    castlemist::world::MapSoundSet set;
    CHECK(castlemist::ui::mapwin_sound_result(set, false) == MapWinSoundState::None);
    CHECK(castlemist::ui::mapwin_sound_result(set, true) == MapWinSoundState::Failed);
    set.unread = 1;
    CHECK(castlemist::ui::mapwin_sound_result(set, false) == MapWinSoundState::Failed);
    set.beds.emplace_back();
    CHECK(castlemist::ui::mapwin_sound_result(set, true) == MapWinSoundState::Ready);
}
