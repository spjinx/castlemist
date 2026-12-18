/// @file
/// @brief WorldView's In-game shading: the device-free rules
///        (src/render/world_ingame.h) that replace the Shader pass's range
///        and instance cap.

#include "test_framework.h"

#include "world_ingame.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <limits>
#include <vector>

using namespace castlemist::render;

CM_TEST(world_ingame, lod_follows_screen_size) {
    // radius 10: 0.20 of the distance at 50, 0.06 at ~167, 0.02 at 500.
    CHECK_EQ(game_lod(10, 40.0f * 40.0f, 4), 0);
    CHECK_EQ(game_lod(10, 100.0f * 100.0f, 4), 1);
    CHECK_EQ(game_lod(10, 300.0f * 300.0f, 4), 2);
    CHECK_EQ(game_lod(10, 1000.0f * 1000.0f, 4), 3);
    // Clamped to the LODs the model has.
    CHECK_EQ(game_lod(10, 1000.0f * 1000.0f, 2), 1);
    CHECK_EQ(game_lod(10, 1000.0f * 1000.0f, 1), 0);
    CHECK_EQ(game_lod(10, 1000.0f * 1000.0f, 0), 0);
    // At the camera, and with a bad distance: LOD 0.
    CHECK_EQ(game_lod(10, 0.0f, 4), 0);
    CHECK_EQ(game_lod(10, std::numeric_limits<float>::infinity(), 4), 0);
    CHECK_EQ(game_lod(10, std::nanf(""), 4), 0);
}

CM_TEST(world_ingame, budget_starts_unlimited_and_holds_under_target) {
    GameDrawBudget b;
    CHECK(b.unlimited());
    b.update(8.0f, 30000, 30000);   // fast: stays unlimited
    CHECK(b.unlimited());
    b.update(17.0f, 30000, 30000);  // within 10 % of the 16 ms target: no change
    CHECK(b.unlimited());
}

CM_TEST(world_ingame, budget_shrinks_to_what_fits_the_target) {
    GameDrawBudget b;
    b.update(32.0f, 10000, 12000);   // twice the target: half the draws
    CHECK_EQ(b.allowance, 5000);
    b.update(64.0f, 5000, 12000);    // never below the floor
    CHECK_EQ(b.allowance, 2000);
    // A frame with fewer draws than the floor leaves it alone.
    GameDrawBudget c;
    c.update(40.0f, 1500, 1500);
    CHECK(c.unlimited());
}

CM_TEST(world_ingame, budget_grows_back_then_unlimited_once_all_fit) {
    GameDrawBudget b;
    b.update(32.0f, 10000, 12000);
    CHECK_EQ(b.allowance, 5000);
    b.update(10.0f, 5000, 12000);    // well under: +25 % (+64)
    CHECK_EQ(b.allowance, 5000 * 5 / 4 + 64);
    b.update(14.0f, 6314, 12000);    // between 0.8 and 1.1 of the target: hold
    CHECK_EQ(b.allowance, 5000 * 5 / 4 + 64);
    b.update(10.0f, 6000, 6000);     // every candidate fitted: unlimited
    CHECK(b.unlimited());
}

CM_TEST(world_ingame, budget_off_and_bad_frames) {
    GameDrawBudget b;
    b.targetMs = 0;                  // no budget: always unlimited
    b.update(500.0f, 50000, 50000);
    CHECK(b.unlimited());
    GameDrawBudget c;
    c.update(32.0f, 10000, 12000);
    c.update(std::nanf(""), 1, 2);   // ignored
    c.update(0.0f, 1, 2);
    CHECK_EQ(c.allowance, 5000);
    c.reset();
    CHECK(c.unlimited());
}

CM_TEST(world_ingame, terrain_vertices_route_page_and_ground_uvs) {
    // 3x3 samples, 100 units apart, flat at z = 5: east +x, south -y.
    std::vector<float> pos, nrm;
    for (int j = 0; j < 3; ++j)
        for (int i = 0; i < 3; ++i) {
            pos.insert(pos.end(), {100.0f * i, 200.0f - 100.0f * j, 5.0f});
            nrm.insert(nrm.end(), {0.0f, 0.0f, -1.0f});
        }
    const float off[2] = {0.25f, 0.5f};
    const std::vector<GameTerrainVtx> v = game_terrain_vertices(3, pos, nrm, off, 0.25f, 8.0f);
    CHECK_EQ(v.size(), size_t(9));
    // Corner (0,0): the page sub-rect's origin, ground 0.
    CHECK_NEAR(v[0].u0, 0.25f, 1e-6f);
    CHECK_NEAR(v[0].v0, 0.5f, 1e-6f);
    CHECK_NEAR(v[0].u1, 0.0f, 1e-6f);
    // Sample (2,1): s = 1, t = 0.5.
    const GameTerrainVtx& e = v[1 * 3 + 2];
    CHECK_NEAR(e.u0, 0.25f + 0.25f, 1e-6f);
    CHECK_NEAR(e.v0, 0.5f + 0.125f, 1e-6f);
    CHECK_NEAR(e.u1, 8.0f, 1e-6f);
    CHECK_NEAR(e.v1, 4.0f, 1e-6f);
    CHECK_NEAR(e.u2, e.u1, 1e-6f);
    CHECK_NEAR(e.v2, e.v1, 1e-6f);
    CHECK_NEAR(e.px, 200.0f, 1e-6f);
    CHECK_NEAR(e.py, 100.0f, 1e-6f);
    CHECK_NEAR(e.nz, -1.0f, 1e-6f);
    // Tangent east, bitangent south, unit, at an edge and inside.
    for (const GameTerrainVtx* q : {&v[0], &v[4], &e}) {
        CHECK_NEAR(q->tx, 1.0f, 1e-6f);
        CHECK_NEAR(q->ty, 0.0f, 1e-6f);
        CHECK_NEAR(q->by, -1.0f, 1e-6f);
        CHECK_NEAR(q->bx, 0.0f, 1e-6f);
    }
}

CM_TEST(world_ingame, terrain_vertices_follow_the_slope_and_reject_bad_input) {
    // A ramp rising 100 per 100 east: the tangent is (1, 0, 1)/sqrt2.
    std::vector<float> pos, nrm;
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 2; ++i) {
            pos.insert(pos.end(), {100.0f * i, 100.0f - 100.0f * j, 100.0f * i});
            nrm.insert(nrm.end(), {0.0f, 0.0f, -1.0f});
        }
    const float off[2] = {0, 0};
    const std::vector<GameTerrainVtx> v = game_terrain_vertices(2, pos, nrm, off, 1.0f, 1.0f);
    CHECK_EQ(v.size(), size_t(4));
    CHECK_NEAR(v[0].tx, 0.70710678f, 1e-5f);
    CHECK_NEAR(v[0].tz, 0.70710678f, 1e-5f);
    // Short arrays and fewer than 2 samples: nothing.
    CHECK(game_terrain_vertices(1, pos, nrm, off, 1.0f, 1.0f).empty());
    CHECK(game_terrain_vertices(3, pos, nrm, off, 1.0f, 1.0f).empty());
    nrm.pop_back();
    CHECK(game_terrain_vertices(2, pos, nrm, off, 1.0f, 1.0f).empty());
}

CM_TEST(world_ingame, fog_uniforms_follow_grsetfog) {
    GameHaze h;
    const float nearC[4] = {0.2f, 0.3f, 0.4f, 0.9f}, farC[4] = {0.6f, 0.7f, 0.8f, 1.0f},
                hc[4] = {0.5f, 0.5f, 0.5f, 0.25f};
    std::copy(nearC, nearC + 4, h.nearColor);
    std::copy(farC, farC + 4, h.farColor);
    std::copy(hc, hc + 4, h.heightColor);
    h.distRange[0] = 1000; h.distRange[1] = 5000;
    h.heightRange[0] = -200; h.heightRange[1] = 300;
    h.depthCue = 0.001f;
    const GameFog f = game_fog_uniforms(h);
    for (int k = 0; k < 4; ++k) {
        CHECK_NEAR(f.nearMinusFar[k], nearC[k] - farC[k], 1e-6f);
        CHECK_NEAR(f.colorFar[k], farC[k], 1e-6f);
        CHECK_NEAR(f.colorHeight[k], hc[k], 1e-6f);
        CHECK_NEAR(f.depthCue[k], 0.001f, 1e-9f);
    }
    CHECK_NEAR(f.param0[0], 1.0f / 4000.0f, 1e-9f);
    CHECK_NEAR(f.param0[1], -0.25f, 1e-6f);
    CHECK_NEAR(f.param0[2], 1.0f / 500.0f, 1e-9f);
    CHECK_NEAR(f.param0[3], 0.4f, 1e-6f);
    // Empty and inverted ranges: no term.
    h.distRange[1] = 1000;
    h.heightRange[1] = -500;
    const GameFog g = game_fog_uniforms(h);
    for (int k = 0; k < 4; ++k) CHECK_EQ(g.param0[k], 0.0f);
}

CM_TEST(world_ingame, fog_eval_is_vscalculatefog) {
    GameHaze h;
    for (int k = 0; k < 3; ++k) { h.nearColor[k] = 0.2f; h.farColor[k] = 0.8f; }
    h.nearColor[3] = h.farColor[3] = 1;
    h.distRange[0] = 1000; h.distRange[1] = 3000;
    const GameFog f = game_fog_uniforms(h);   // no height fog: heightColor.a = 0
    float o[4];
    game_fog_eval(f, 500, 0, o);   // before the start: none
    CHECK_NEAR(o[3], 0.0f, 1e-6f);
    game_fog_eval(f, 1000, 0, o);
    CHECK_NEAR(o[3], 0.0f, 1e-6f);
    // One range past the start: 1 - 2^-1, colour far + (near - far) * (1 - 0.5).
    game_fog_eval(f, 3000, 0, o);
    CHECK_NEAR(o[3], 0.5f, 1e-5f);
    CHECK_NEAR(o[0], (0.8f - 0.6f * 0.5f) * 0.5f, 1e-5f);
    // Far away: towards 1 and the far colour.
    game_fog_eval(f, 1e6f, 0, o);
    CHECK_NEAR(o[3], 1.0f, 1e-5f);
    CHECK_NEAR(o[0], 0.8f, 1e-4f);
    // Height fog, capped by FogColorHeight.a and scaled by distance * depthCue.
    h.heightColor[0] = 1; h.heightColor[3] = 0.5f;
    h.heightRange[0] = 0; h.heightRange[1] = 100;
    h.depthCue = 0.01f;
    h.distRange[1] = 1000;   // distance fog off
    const GameFog g = game_fog_uniforms(h);
    game_fog_eval(g, 50, 1e4f, o);   // deep in the height range, 50 units away: 0.5 cap * 0.5 cue
    CHECK_NEAR(o[3], 0.25f, 1e-5f);
    CHECK_NEAR(o[0], 0.25f, 1e-5f);
    game_fog_eval(g, 500, 1e4f, o);  // cue saturates at 1
    CHECK_NEAR(o[3], 0.5f, 1e-5f);
}

CM_TEST(world_ingame, fog_linear_ramp_meets_the_game_curve_half_way) {
    GameHaze h;
    h.farColor[3] = h.nearColor[3] = 1;
    h.distRange[0] = 1000; h.distRange[1] = 3000;
    const GameFog f = game_fog_uniforms(h);
    float s = -1, e = -1;
    CHECK(game_fog_linear_ramp(f, s, e));
    CHECK_NEAR(s, 1000.0f, 1e-2f);
    CHECK_NEAR(e, 5000.0f, 1e-2f);
    float o[4];
    game_fog_eval(f, 3000, 0, o);
    CHECK_NEAR(o[3], (3000.0f - s) / (e - s), 1e-5f);   // both 0.5 at d1
    // No distance term: nothing written.
    h.distRange[1] = 1000;
    s = e = -1;
    CHECK_FALSE(game_fog_linear_ramp(game_fog_uniforms(h), s, e));
    CHECK_EQ(s, -1.0f);
}
