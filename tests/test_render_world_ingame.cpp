/// @file
/// @brief WorldView's In-game shading: the device-free rules
///        (src/render/world_ingame.h): LOD, terrain vertices, fog and the Fog
///        toggle, water, and the skinned bone palette.

#include "test_framework.h"

#include "detail/mesh_bake.h"
#include "world_camera.h"
#include "world_ingame.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <vector>

using namespace castlemist::render;

// Nearer than the game's own switch distances a prop keeps the game's finer LOD, measured to its edge.
CM_TEST(world_ingame, lod_keeps_the_games_distances) {
    const float at[2] = {3500, 7500};
    CHECK_EQ(game_lod(100, 1000.0f * 1000.0f, 4), 1);
    CHECK_EQ(game_lod(100, 1000.0f * 1000.0f, 4, at), 0);
    CHECK_EQ(game_lod(100, 5000.0f * 5000.0f, 4, at), 1);
    CHECK_EQ(game_lod(100, 9000.0f * 9000.0f, 4, at), 2);
    CHECK_EQ(game_lod(6000, 9000.0f * 9000.0f, 4, at), 0);     // a big one whose wall is 3000 off
    CHECK_EQ(game_lod(10, 2000.0f * 2000.0f, 4, at), 3);       // a speck
    const float now[2] = {0, 0};
    CHECK_EQ(game_lod(10, 40.0f * 40.0f, 4, now), 0);          // never coarser than by its size
}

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

CM_TEST(world_ingame, fog_off_zeroes_the_game_fog_so_it_weighs_nothing) {
    // A thick haze: the fog weighs most of the colour a few thousand units out.
    GameHaze h;
    const float nearC[4] = {0.2f, 0.3f, 0.4f, 1.0f}, farC[4] = {0.6f, 0.7f, 0.8f, 1.0f},
                hc[4] = {0.5f, 0.5f, 0.5f, 1.0f};
    std::copy(nearC, nearC + 4, h.nearColor);
    std::copy(farC, farC + 4, h.farColor);
    std::copy(hc, hc + 4, h.heightColor);
    h.distRange[0] = 500; h.distRange[1] = 1500;
    h.heightRange[0] = -2000; h.heightRange[1] = 0;
    h.depthCue = 0.01f;
    const GameFog haze = game_fog_uniforms(h);
    float on[4], off[4];
    game_fog_eval(game_fog_for_frame(&haze, true), 5000.0f, -500.0f, on);
    CHECK(on[3] > 0.9f);   // the toggle on passes the haze through
    // Off, and with no haze at all (Shader shading): every uniform zero, and
    // VSCalculateFog's weight 0 at every distance and height, so the
    // material colour is left alone.
    for (const GameFog& f : {game_fog_for_frame(&haze, false), game_fog_for_frame(nullptr, true)}) {
        for (int k = 0; k < 4; ++k) {
            CHECK_EQ(f.param0[k], 0.0f);
            CHECK_EQ(f.colorFar[k], 0.0f);
            CHECK_EQ(f.nearMinusFar[k], 0.0f);
            CHECK_EQ(f.colorHeight[k], 0.0f);
            CHECK_EQ(f.depthCue[k], 0.0f);
        }
        for (float d : {0.0f, 800.0f, 40000.0f, 1e7f})
            for (float z : {-5000.0f, 0.0f, 3000.0f}) {
                game_fog_eval(f, d, z, off);
                for (int k = 0; k < 4; ++k) CHECK_EQ(off[k], 0.0f);
            }
        // And the Materials fallbacks get no ramp from it.
        float s = -1, e = -1;
        CHECK_FALSE(game_fog_linear_ramp(f, s, e));
    }
}

CM_TEST(world_ingame, fog_off_ramp_leaves_the_materials_looks_unfogged) {
    // The Materials shaders' factor: 0 before start, 1 past end.
    CHECK_NEAR(world_fog_factor(100.0f, 22000.0f, 40000.0f), 0.0f, 1e-6f);
    CHECK_NEAR(world_fog_factor(31000.0f, 22000.0f, 40000.0f), 0.5f, 1e-6f);
    CHECK_NEAR(world_fog_factor(90000.0f, 22000.0f, 40000.0f), 1.0f, 1e-6f);
    // Off: 0 at any distance a camera can see (and past the largest far plane).
    float s = 0, e = 0;
    world_fog_ramp_off(s, e);
    CHECK(std::isfinite(s) && std::isfinite(e) && e > s);
    for (float d : {0.0f, 1000.0f, 40000.0f, 1e6f, 1e9f}) CHECK_EQ(world_fog_factor(d, s, e), 0.0f);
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

// TEXCOORD1 and TEXCOORD2 repeat as often as the chunk's tiling byte of that UV set says, centred.
CM_TEST(world_ingame, terrain_vertices_use_each_uv_sets_repeats) {
    std::vector<float> pos, nrm;
    for (int j = 0; j < 3; ++j)
        for (int i = 0; i < 3; ++i) {
            pos.insert(pos.end(), {100.0f * i, 200.0f - 100.0f * j, 5.0f});
            nrm.insert(nrm.end(), {0.0f, 0.0f, -1.0f});
        }
    const float off[2] = {0.0f, 0.0f};
    const std::vector<GameTerrainVtx> v = game_terrain_vertices(3, pos, nrm, off, 0.25f, 1.0f, 4.0f);
    CHECK_EQ(v.size(), size_t(9));
    if (v.size() != 9) return;
    // Set 1, one repeat: the game's s * 1 - 1/2. Corner (0,0) is the texture's centre.
    CHECK_NEAR(v[0].u1, -0.5f, 1e-6f);
    CHECK_NEAR(v[0].v1, -0.5f, 1e-6f);
    CHECK_NEAR(v[4].u1, 0.0f, 1e-6f);    // the chunk's centre
    CHECK_NEAR(v[8].u1, 0.5f, 1e-6f);
    // Set 2, four repeats: no visible shift.
    CHECK_NEAR(v[0].u2, 0.0f, 1e-6f);
    CHECK_NEAR(v[8].u2, 4.0f, 1e-6f);
    CHECK_NEAR(v[8].v2, 4.0f, 1e-6f);
    // 0 repeats: one point of the texture for the whole chunk.
    const std::vector<GameTerrainVtx> z = game_terrain_vertices(3, pos, nrm, off, 0.25f, 0.0f, 0.0f);
    for (const GameTerrainVtx& q : z) CHECK(q.u1 == 0.0f && q.v1 == 0.0f && q.u2 == 0.0f && q.v2 == 0.0f);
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

// ---- In-game water (map-game-look-plan.md §7) ----

CM_TEST(world_ingame, water_depth_alpha_saturates_over_the_attenuation) {
    CHECK_EQ(int{game_water_depth_alpha(0, 12)}, 0);
    CHECK_EQ(int{game_water_depth_alpha(6, 12)}, 128);   // 127.5 rounds up
    CHECK_EQ(int{game_water_depth_alpha(12, 12)}, 255);
    CHECK_EQ(int{game_water_depth_alpha(500, 12)}, 255);
    CHECK_EQ(int{game_water_depth_alpha(-3, 12)}, 0);    // ground above the water
    CHECK_EQ(int{game_water_depth_alpha(std::nanf(""), 12)}, 0);
    CHECK_EQ(int{game_water_depth_alpha(1, 0)}, 255);    // no attenuation: all deep
}

CM_TEST(world_ingame, water_mesh_covers_the_cells_below_the_plane) {
    // 5 x 4 samples, 10 units apart, water at z = 0 (up is -Z: z > 0 is under water).
    // Only the sample (3, 2) dips below: the four cells around it are kept.
    std::vector<float> z(5 * 4, -5.0f);
    z[2 * 5 + 3] = 24.0f;
    const float origin[2] = {100, 50}, step[2] = {10, 10};
    GameWaterMesh m = game_water_mesh(z, 5, 4, origin, step, 0, 12, 64);
    CHECK_EQ(m.cells, 4);
    CHECK_EQ(m.indices.size(), size_t{24});
    CHECK_EQ(m.verts.size(), size_t{9});   // the 3 x 3 corners, shared
    bool sawDeep = false;
    for (const GameWaterVtx& v : m.verts) {
        CHECK_NEAR(v.pz, 0.0f, 0.0f);
        CHECK_NEAR(v.nz, -1.0f, 0.0f);
        CHECK(v.px >= 120 && v.px <= 140);
        CHECK(v.py <= 40 && v.py >= 20);   // rows run towards -y (HeightGrid)
        if (v.px == 130 && v.py == 30) {
            CHECK_EQ(int{v.rgba[3]}, 255);   // 24 deep, attenuation 12
            sawDeep = true;
        } else {
            CHECK_EQ(int{v.rgba[3]}, 0);     // ground above the water
        }
    }
    CHECK(sawDeep);
    for (size_t i = 0; i < m.indices.size(); ++i) CHECK(m.indices[i] < m.verts.size());
    // Facing up (-Z) seen from above: the first triangle's normal.
    const GameWaterVtx &a = m.verts[m.indices[0]], &b = m.verts[m.indices[1]], &c = m.verts[m.indices[2]];
    const float nz = (b.px - a.px) * (c.py - a.py) - (b.py - a.py) * (c.px - a.px);
    CHECK(nz != 0);
    // Coarsened to 2 x 2 cells (every 2nd sample): the dip at column 3 lies
    // inside the east cells and on row 2, the edge both share: both kept.
    m = game_water_mesh(z, 5, 4, origin, step, 0, 12, 2);
    CHECK_EQ(m.cells, 2);
    CHECK_EQ(m.verts.size(), size_t{6});
    // No terrain (not finite) is open water, deep.
    std::vector<float> hole(5 * 4, -5.0f);
    hole[0] = std::nanf("");
    m = game_water_mesh(hole, 5, 4, origin, step, 0, 12, 64);
    CHECK_EQ(m.cells, 1);
    for (const GameWaterVtx& v : m.verts)
        CHECK_EQ(int{v.rgba[3]}, (v.px == 100 && v.py == 50) ? 255 : 0);
    // Bounds past the grid ([100, 140] x [20, 50]): four deep quads around it.
    const float bounds[4] = {0, 0, 200, 100};
    m = game_water_mesh(z, 5, 4, origin, step, 0, 12, 64, bounds);
    CHECK_EQ(m.cells, 4 + 4);
    CHECK_EQ(m.verts.size(), size_t{9 + 16});
    double area = 0;
    for (size_t t = 24; t < m.indices.size(); t += 3) {
        const GameWaterVtx &p = m.verts[m.indices[t]], &q = m.verts[m.indices[t + 1]], &r = m.verts[m.indices[t + 2]];
        area += std::fabs((q.px - p.px) * (r.py - p.py) - (q.py - p.py) * (r.px - p.px)) * 0.5;
        CHECK_EQ(int{p.rgba[3]}, 255);
    }
    CHECK_NEAR(area, 200.0 * 100.0 - 40.0 * 30.0, 1e-3);   // the bounds less the grid
    // Bounds inside the grid add nothing.
    const float inside[4] = {110, 25, 130, 45};
    CHECK_EQ(game_water_mesh(z, 5, 4, origin, step, 0, 12, 64, inside).cells, 4);
    // Dry everywhere, or a bad grid: nothing.
    std::vector<float> dry(20, -1.0f);
    CHECK(game_water_mesh(dry, 5, 4, origin, step, 0, 12, 64).indices.empty());
    CHECK(game_water_mesh(z, 5, 5, origin, step, 0, 12, 64).indices.empty());
    CHECK(game_water_mesh(z, 1, 20, origin, step, 0, 12, 64).indices.empty());
}

// The picture in the water is only drawn when some of the water can be in the picture.
CM_TEST(world_ingame, water_is_in_view_when_a_square_of_it_is) {
    // Two pools, 30000 apart along x.
    GameWaterMesh m;
    for (const float x : {0.0f, 30000.0f})
        for (const float at : {0.0f, 100.0f, 200.0f}) {
            GameWaterVtx v{};
            v.px = x + at, v.py = at == 100 ? 100.0f : 0.0f;
            m.indices.push_back(static_cast<uint32_t>(m.verts.size()));
            m.verts.push_back(v);
        }
    const auto boxes = game_water_boxes(m);
    CHECK_EQ(boxes.size(), size_t{2});
    for (const auto& b : boxes)
        for (size_t c = 0; c < 3; ++c) CHECK(b[c] < b[c + 3]);
    const auto seen = [&](float x, float turn, float tilt) {
        WorldCamera cam;
        cam.pos[0] = x, cam.pos[1] = 0, cam.pos[2] = -500;
        cam.fwd[0] = std::cos(turn) * std::cos(tilt), cam.fwd[1] = std::sin(turn) * std::cos(tilt), cam.fwd[2] = std::sin(tilt);
        cam.farDist = 6000;
        float planes[6][4];
        frustum_planes(world_camera_viewproj(cam, 16.0f / 9.0f), planes);
        return any_box_in_view(boxes, planes);
    };
    // Whichever way the camera looks: seen in some direction next to a pool, in none between the two.
    int close = 0, between = 0, all = 0;
    for (float turn = 0; turn < 6.2f; turn += 0.4f)
        for (float tilt = -1.2f; tilt < 1.3f; tilt += 0.4f) ++all, close += seen(-3000, turn, tilt), between += seen(15000, turn, tilt);
    CHECK(close > 0);
    CHECK(close < all);
    CHECK_EQ(between, 0);
    CHECK(game_water_boxes({}).empty());
}

CM_TEST(world_ingame, water_uniforms_map_the_preset) {
    castlemist::model::Extractor::MapEnvWater w;
    w.bumpTile[0] = 5; w.bumpTile[1] = 10;
    w.bumpSpeed[0] = 0.25f; w.bumpSpeed[1] = 1.0f;
    w.bumpAngle[0] = 90; w.bumpAngle[1] = 0;
    w.bumpScale[0] = 0.2f; w.bumpScale[1] = 0.3f;
    w.patternTile = 2; w.patternSpeed = 0.5f; w.patternAngle = 180;
    w.distortAmount = 0.01f; w.surfaceFresnel = 4.5f; w.bumpAmount = 64; w.patternEdge = 0.4f;
    w.patternColor[2] = 51;
    const uint8_t shallow[4] = {0x10, 0x20, 0x30, 0x00}, deep[4] = {0x40, 0x50, 0x60, 0xFF};
    for (int k = 0; k < 4; ++k) { w.surfaceShallowColor[k] = shallow[k]; w.surfaceDeepColor[k] = deep[k]; }
    const GameWaterUniforms u = game_water_uniforms(w, 3.0, 3072, true);
    CHECK_NEAR(u.prmv[0], 5.0f / 3072, 1e-7f);
    CHECK_NEAR(u.prmv[1], 10.0f / 3072, 1e-7f);
    CHECK_NEAR(u.prme[0], 2.0f / 3072, 1e-7f);
    // speed * tile / 96 a second. Bump 0 along 90 degrees (+y), bump 1 along +x.
    CHECK_NEAR(u.prmd[0], 0.0f, 1e-5f);
    CHECK_NEAR(u.prmd[1], 0.25f * 5 * 3 / 96, 1e-5f);
    CHECK_NEAR(u.prmd[2], 1.0f * 10 * 3 / 96, 1e-5f);
    CHECK_NEAR(u.prmd[3], 0.0f, 1e-5f);
    // Pattern along 180 degrees: a negative offset wraps.
    CHECK_NEAR(u.prmv[2], 1 - 0.5f * 2 * 3 / 96, 1e-5f);
    CHECK_NEAR(u.prmp[0], 0.2f, 1e-7f);
    CHECK_NEAR(u.prmp[1], 0.3f, 1e-7f);
    CHECK_NEAR(u.prmp[2], 64.0f / 1024, 1e-7f);
    CHECK_NEAR(u.prmp[3], 4.5f, 1e-7f);
    // Colours B, G, R, A.
    CHECK_NEAR(u.clrs[0], 0x30 / 255.0f, 1e-6f);
    CHECK_NEAR(u.clrs[2], 0x10 / 255.0f, 1e-6f);
    CHECK_NEAR(u.clrs[3], 0.4f, 1e-6f);   // patternEdge
    CHECK_NEAR(u.clrd[0], 0x60 / 255.0f, 1e-6f);
    CHECK_NEAR(u.clrd[3], 0.0f, 1e-6f);
    CHECK_NEAR(u.clrp[0], 2 * 51 / 255.0f, 1e-6f);   // twice the stored pattern colour
    for (float b : u.blurry) CHECK_NEAR(b, 0.0f, 0.0f);   // the planar reflection alone
    // A map with 64 ground cells a chunk: half the unit, the same speed over the ground.
    const GameWaterUniforms f = game_water_uniforms(w, 3.0, 1536, true);
    CHECK_NEAR(f.prmv[0], 5.0f / 1536, 1e-7f);
    CHECK_NEAR(f.prmd[1], 0.25f * 5 * 3 / 48, 1e-5f);
    // No tile unit: no tiling, nothing non-finite.
    const GameWaterUniforms z = game_water_uniforms(w, 3.0, 0, true);
    CHECK_NEAR(z.prmv[0], 0.0f, 0.0f);
    CHECK(std::isfinite(z.prmd[1]));
}

namespace {
// Row-vector point * Mat4 -> clip (x, y, z, w).
void clip_of(const Mat4& m, float x, float y, float z, float out[4]) {
    for (int j = 0; j < 4; ++j) out[j] = x * m.m[j] + y * m.m[4 + j] + z * m.m[8 + j] + m.m[12 + j];
}
} // namespace

CM_TEST(world_ingame, water_mirror_draws_the_reflection_upside_down) {
    // A camera 300 above water at z = 100 (up is -Z), looking north and 20 degrees down.
    WorldCamera c;
    c.pos[0] = 50; c.pos[1] = 60; c.pos[2] = -200;
    const float p = 0.35f;
    c.fwd[0] = 0; c.fwd[1] = std::cos(p); c.fwd[2] = std::sin(p);
    c.up[0] = 0; c.up[1] = std::sin(p); c.up[2] = -std::cos(p);
    c.farDist = 20000;
    const WorldCamera m = game_water_mirror(c, 100);
    CHECK_NEAR(m.pos[2], 400.0f, 1e-3f);
    CHECK_NEAR(m.fwd[2], -std::sin(p), 1e-6f);
    const float aspect = 1.5f;
    const Mat4 VP = world_camera_viewproj(c, aspect), MVP = world_camera_viewproj(m, aspect);
    // A point above the water seen in the main view at screen (x, y) lands in
    // the mirror view at its reflection's screen point with y flipped: the
    // shader's (u, 1 - v) undoes that.
    const float q[3] = {300, 2500, -350};             // above the water
    const float r[3] = {q[0], q[1], 2 * 100 - q[2]};  // its reflection
    float a[4], b[4];
    clip_of(VP, r[0], r[1], r[2], a);    // where the main view sees the reflection
    clip_of(MVP, q[0], q[1], q[2], b);   // where the mirror view draws the point
    CHECK(a[3] > 0 && b[3] > 0);
    CHECK_NEAR(b[0] / b[3], a[0] / a[3], 1e-3f);
    CHECK_NEAR(b[1] / b[3], -(a[1] / a[3]), 1e-3f);
    // Right-handed: right = cross(up, fwd) keeps its sense in x.
    Vec3 f0, r0, u0, f1, r1, u1;
    world_camera_basis(c, f0, r0, u0);
    world_camera_basis(m, f1, r1, u1);
    CHECK_NEAR(r1.x, r0.x, 1e-5f);
    CHECK_NEAR(r1.y, r0.y, 1e-5f);
    CHECK_NEAR(r1.z, -r0.z, 1e-5f);
}

CM_TEST(world_ingame, water_oblique_clip_cuts_at_the_plane) {
    WorldCamera c;
    c.pos[0] = 0; c.pos[1] = 0; c.pos[2] = -300;
    const float p = 0.3f;
    c.fwd[0] = std::cos(p); c.fwd[1] = 0; c.fwd[2] = std::sin(p);
    c.up[0] = std::sin(p); c.up[1] = 0; c.up[2] = -std::cos(p);
    c.farDist = 10000;
    const float planeZ = 0, aspect = 1.6f;
    const WorldCamera m = game_water_mirror(c, planeZ);
    Mat4 vp = world_camera_viewproj(m, aspect);
    const Mat4 orig = vp;
    CHECK(game_water_oblique(vp, m, aspect, planeZ, 0));
    // x, y, w unchanged.
    for (int i = 0; i < 4; ++i) {
        CHECK_NEAR(vp.m[i * 4 + 0], orig.m[i * 4 + 0], 0.0f);
        CHECK_NEAR(vp.m[i * 4 + 3], orig.m[i * 4 + 3], 0.0f);
    }
    float o[4];
    // On the plane: clip z = 0 (the near plane); just above: z >= 0; below: z < 0.
    clip_of(vp, 2000, 100, 0, o);
    CHECK_NEAR(o[2], 0.0f, 1e-3f);
    clip_of(vp, 2000, 100, -50, o);
    CHECK(o[2] > 0 && o[2] <= o[3]);
    clip_of(vp, 2000, 100, 50, o);
    CHECK(o[2] < 0);
    // Every far corner above the water stays inside the far plane.
    Vec3 f, r, u;
    world_camera_basis(m, f, r, u);
    const float hh = m.farDist * std::tan(m.fovY * 0.5f), hw = hh * aspect;
    int above = 0;
    for (int k = 0; k < 4; ++k) {
        const float sx = (k & 1) ? 1.0f : -1.0f, sy = (k & 2) ? 1.0f : -1.0f;
        float q[3];
        q[0] = m.pos[0] + f.x * m.farDist + r.x * hw * sx + u.x * hh * sy;
        q[1] = m.pos[1] + f.y * m.farDist + r.y * hw * sx + u.y * hh * sy;
        q[2] = m.pos[2] + f.z * m.farDist + r.z * hw * sx + u.z * hh * sy;
        if (q[2] >= planeZ) continue;
        ++above;
        clip_of(vp, q[0], q[1], q[2], o);
        CHECK(o[2] <= o[3] * (1 + 1e-4f));
    }
    CHECK(above > 0);
    // The main camera looking straight up at the sky: its mirror looks
    // straight down from under the water, every far corner is under it.
    WorldCamera sky = c;
    sky.fwd[0] = 0; sky.fwd[1] = 0; sky.fwd[2] = -1;
    sky.up[0] = 1; sky.up[1] = 0; sky.up[2] = 0;
    const WorldCamera ms = game_water_mirror(sky, planeZ);
    Mat4 vs = world_camera_viewproj(ms, aspect);
    const Mat4 vsOrig = vs;
    CHECK(!game_water_oblique(vs, ms, aspect, planeZ, 0));
    for (int i = 0; i < 16; ++i) CHECK_NEAR(vs.m[i], vsOrig.m[i], 0.0f);
}

CM_TEST(world_ingame, water_screen_dims_make_the_shaders_depth_maths_work) {
    float sd[4];
    game_water_screen_dims(800, 400, 40000, sd);
    CHECK_NEAR(sd[0], 1.0f / 800, 1e-9f);
    CHECK_NEAR(sd[1], 1.0f / 400, 1e-9f);
    CHECK_NEAR(sd[2], world_camera_near(40000), 0.0f);
    CHECK_NEAR(sd[3], 40000.0f, 0.0f);
    const float n = sd[2], f = sd[3];
    const Mat4 P = perspective(1.0f, 2.0f, n, f);
    for (const float vz : {5.0f, 100.0f, 2500.0f, 39000.0f}) {
        const float cz = vz * P.m[10] + P.m[14], cw = vz;   // view (0, 0, vz)
        const float d = cz / cw;
        // The depth resolve: view depth / far.
        // (float clip z loses ~1e-4 of it, as the GPU's would)
        CHECK_NEAR(game_water_linear_depth(d, n, f), vz / f, 1e-3f * (vz / f) + 1e-6f);
        // PS 3's refraction test: zw.x / (zw.y - d (zw.y - zw.x)) is the same quantity.
        const float lin = sd[2] / (sd[3] - d * (sd[3] - sd[2]));
        CHECK_NEAR(lin, vz / f, 1e-3f * (vz / f) + 1e-6f);
    }
    // The shore fade: depth * far - near - clip z of the water is the scene's
    // view depth past the water (here 30 units past a surface at 2000).
    const float waterVz = 2000, sceneVz = 2030;
    const float sceneD = (sceneVz * P.m[10] + P.m[14]) / sceneVz;
    const float waterClipZ = waterVz * P.m[10] + P.m[14];
    const float fade = game_water_linear_depth(sceneD, n, f) * f - n - waterClipZ;
    CHECK_NEAR(fade, sceneVz - waterVz, 0.5f);
}

// Animated props on their game shaders (map-game-look-plan.md §8): which VS
// variant a mesh takes, as BgfxDraw_MeshDrawLoop picks it from the FVF.
CM_TEST(world_ingame, mesh_skin_kind_follows_the_fvf) {
    // Smooth: weights (0x2) and group indices (0x4), e.g. the gate's 0x70087.
    CHECK(game_mesh_skin_kind(true, 0x70087u) == GameSkinKind::Smooth);
    CHECK(game_mesh_skin_kind(true, kGameFvfWeights | kGameFvfGroup) == GameSkinKind::Smooth);
    // Rigid attach: skinned (one bone) without both flags.
    CHECK(game_mesh_skin_kind(true, 0x70081u) == GameSkinKind::Rigid);
    CHECK(game_mesh_skin_kind(true, 0x70083u) == GameSkinKind::Rigid);   // weights only
    CHECK(game_mesh_skin_kind(true, 0x70085u) == GameSkinKind::Rigid);   // group only
    // No skin: the plain VS whatever the FVF says.
    CHECK(game_mesh_skin_kind(false, 0x70087u) == GameSkinKind::Static);
    CHECK(game_mesh_skin_kind(false, 0u) == GameSkinKind::Static);
}

namespace {

// Row-vector p * M (translation in the last row), as the pose and world use.
void xform(const Mat4& m, const float p[3], float out[3]) {
    for (int c = 0; c < 3; ++c) out[c] = p[0] * m.m[c] + p[1] * m.m[4 + c] + p[2] * m.m[8 + c] + m.m[12 + c];
}

Mat4 scale_mat(float s) {
    Mat4 r = identity();
    r.m[0] = r.m[5] = r.m[10] = s;
    return r;
}

std::vector<float> pose_of(std::initializer_list<Mat4> bones) {
    std::vector<float> v;
    for (const Mat4& b : bones) v.insert(v.end(), b.m, b.m + 16);
    return v;
}

} // namespace

CM_TEST(world_ingame, bone_palette_blends_like_the_skinned_vs) {
    // Two bones: a move along x, and a turn about y then a lift; the instance is
    // scaled and placed in the world.
    const Mat4 b0 = translate({10, 0, 0});
    const Mat4 b1 = mul(rotY(0.7f), translate({0, 0, 5}));
    const Mat4 world = mul(scale_mat(2.0f), translate({100, 200, 300}));
    const std::vector<float> pose = pose_of({b0, b1});
    std::vector<float> pal;
    CHECK(game_bone_palette(pose, world, 255, pal));
    CHECK_EQ(pal.size(), 32u);
    if (pal.size() != 32u) return;
    // The bgfx layout: entry b is transpose(pose_b * world).
    const Mat4 c1 = mul(b1, world);
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) CHECK_NEAR(pal[16 + i * 4 + j], c1.m[j * 4 + i], 1e-5f);

    const float p[3] = {1, 2, 3};
    float e0[3], e1[3], got[3];
    xform(mul(b0, world), p, e0);
    xform(c1, p, e1);
    // One bone, full weight: p * pose_b * world.
    {
        const uint32_t idx[4] = {1, 0, 0, 0};
        const float wt[4] = {1, 0, 0, 0};
        game_skin_point(pal, 2, idx, wt, p, got);
        for (int c = 0; c < 3; ++c) CHECK_NEAR(got[c], e1[c], 1e-3f);
    }
    // Two bones: the weighted sum, not renormalised (the DXBC has no divide).
    {
        const uint32_t idx[4] = {0, 1, 0, 0};
        const float wt[4] = {0.25f, 0.75f, 0, 0};
        game_skin_point(pal, 2, idx, wt, p, got);
        for (int c = 0; c < 3; ++c) CHECK_NEAR(got[c], 0.25f * e0[c] + 0.75f * e1[c], 1e-3f);
        const float half[4] = {0.25f, 0.25f, 0, 0};
        game_skin_point(pal, 2, idx, half, p, got);
        for (int c = 0; c < 3; ++c) CHECK_NEAR(got[c], 0.25f * e0[c] + 0.25f * e1[c], 1e-3f);
    }
    // An index past the palette adds nothing.
    {
        const uint32_t idx[4] = {7, 0, 0, 0};
        const float wt[4] = {1, 0, 0, 0};
        game_skin_point(pal, 2, idx, wt, p, got);
        for (int c = 0; c < 3; ++c) CHECK_NEAR(got[c], 0.0f, 0.0f);
    }
}

CM_TEST(world_ingame, bone_palette_rejects_bad_poses_and_clamps_to_the_slots) {
    std::vector<float> pal{1, 2, 3};
    CHECK(!game_bone_palette({}, identity(), 255, pal));
    CHECK(pal.empty());
    CHECK(!game_bone_palette(std::vector<float>(15, 0.0f), identity(), 255, pal));
    CHECK(!game_bone_palette(pose_of({identity()}), identity(), 0, pal));
    // Three bones into a two-slot palette: the first two.
    CHECK(game_bone_palette(pose_of({identity(), translate({1, 0, 0}), translate({2, 0, 0})}), identity(), 2, pal));
    CHECK_EQ(pal.size(), 32u);
    if (pal.size() != 32u) return;
    CHECK_NEAR(pal[16 + 3], 1.0f, 0.0f);   // transposed: x translation at row 0, column 3
}

CM_TEST(world_ingame, rigid_world_folds_the_bone_into_the_instance) {
    const Mat4 b = mul(rotY(1.1f), translate({0, 4, 0}));
    const Mat4 world = translate({50, 60, 70});
    const std::vector<float> pose = pose_of({identity(), b});
    const Mat4 r = game_rigid_world(pose, 1, world);
    const Mat4 e = mul(b, world);
    for (int i = 0; i < 16; ++i) CHECK_NEAR(r.m[i], e.m[i], 1e-5f);
    // No such bone: the instance world as it is.
    const Mat4 n = game_rigid_world(pose, 5, world);
    for (int i = 0; i < 16; ++i) CHECK_NEAR(n.m[i], world.m[i], 0.0f);
    const Mat4 neg = game_rigid_world(pose, -1, world);
    for (int i = 0; i < 16; ++i) CHECK_NEAR(neg.m[i], world.m[i], 0.0f);
}
