/// @file
/// @brief Tests for terrain_blend, page_uv, ground_uv (world/terrain_blend.h) and resolve_prop_clip (world/anim.h).

#include "test_framework.h"

#include "castlemist/world/anim.h"
#include "castlemist/world/collision.h"
#include "castlemist/world/surface_rules.h"
#include "castlemist/world/terrain.h"
#include "castlemist/world/walk.h"
#include "castlemist/world/terrain_blend.h"

#include <cmath>
#include <cstdint>
#include <vector>

using namespace castlemist::world;

namespace {

bool near(float a, float b, float e = 1e-5f) { return std::fabs(a - b) <= e; }

TerrainBlendInput base() {
    TerrainBlendInput in;
    in.picker = {{0, 0, 0, 0}};
    in.modx = {{0.5f, 0.5f, 0, 0}};
    const float g[4][4] = {{0.2f, 0.4f, 0.6f, 0.5f}, {0.9f, 0.1f, 0.3f, 0.5f},
                           {0.1f, 0.8f, 0.2f, 0.5f}, {0.7f, 0.6f, 0.05f, 0.5f}};
    for (int i = 0; i < 4; ++i)
        for (int c = 0; c < 4; ++c) in.ground[i].rgba[c] = g[i][c];
    return in;
}

bool rgb_is(const float a[3], const BlendTexel& t) {
    return near(a[0], t.rgba[0]) && near(a[1], t.rgba[1]) && near(a[2], t.rgba[2]);
}

} // namespace

CM_TEST(terrain_blend, one_hot_pickers_select_each_ground) {
    const float pick[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    const int slot[4] = {3, 2, 1, 0};
    for (int i = 0; i < 4; ++i) {
        auto in = base();
        for (int c = 0; c < 4; ++c) in.picker.rgba[c] = pick[i][c];
        float alb[3], w[4];
        terrain_blend(in, alb, w);
        CHECK(rgb_is(alb, in.ground[slot[i]]));
        for (int s = 0; s < 4; ++s) CHECK(near(w[s], s == slot[i] ? 1.0f : 0.0f));
    }
}

CM_TEST(terrain_blend, all_zero_picker_is_color) {
    auto in = base();
    float alb[3], w[4];
    terrain_blend(in, alb, w);
    CHECK(rgb_is(alb, in.ground[0]));
    CHECK(near(w[0], 1) && near(w[1], 0) && near(w[2], 0) && near(w[3], 0));
}

CM_TEST(terrain_blend, alpha_biases_weight) {
    auto in = base();
    in.picker = {{0, 0, 0.5f, 0.5f}};
    in.ground[0].rgba[3] = 0;
    in.ground[1].rgba[3] = 1;
    float alb[3], w[4];
    terrain_blend(in, alb, w);
    CHECK(near(w[0] / w[1], 0.01f / 1.01f));
    CHECK(w[2] == 0 && w[3] == 0);
    CHECK(near(w[0] + w[1] + w[2] + w[3], 1));
}

CM_TEST(terrain_blend, modx_half_is_neutral) {
    auto in = base();
    in.ground[0].rgba[0] = 0.2f; in.ground[0].rgba[1] = 0.4f; in.ground[0].rgba[2] = 0.6f;
    float alb[3], w[4];
    terrain_blend(in, alb, w);
    CHECK(near(alb[0], 0.2f) && near(alb[1], 0.4f) && near(alb[2], 0.6f));
}

CM_TEST(terrain_blend, modx_g_zero_is_grey_at_luminance) {
    auto in = base();
    in.ground[0].rgba[0] = 0.2f; in.ground[0].rgba[1] = 0.4f; in.ground[0].rgba[2] = 0.6f;
    in.modx = {{0.5f, 0, 0, 0}};
    float alb[3], w[4];
    terrain_blend(in, alb, w);
    for (int c = 0; c < 3; ++c) CHECK(near(alb[c], 0.362f));
}

CM_TEST(terrain_blend, absent_slot_gets_no_weight) {
    auto in = base();
    in.picker = {{1, 0, 0, 0}};
    in.present[3] = false;
    in.ground[3] = {{0, 0, 0, 0}};
    float alb[3], w[4];
    terrain_blend(in, alb, w);
    CHECK(rgb_is(alb, in.ground[0]));
    CHECK(near(w[0], 1) && w[3] == 0);
    for (float v : alb) CHECK(std::isfinite(v));
    for (float v : w) CHECK(std::isfinite(v));
}

CM_TEST(terrain_blend, page_uv_covers_sub_rect) {
    TerrainMaterial m;
    m.pickerOffset[0] = 0.25f; m.pickerOffset[1] = 0.75f; m.pickerScale = 0.25f;
    float uv[2];
    page_uv(m, 0, 0, uv);       CHECK(near(uv[0], 0.25f) && near(uv[1], 0.75f));
    page_uv(m, 1, 1, uv);       CHECK(near(uv[0], 0.5f) && near(uv[1], 1.0f));
    page_uv(m, 0.5f, 0.5f, uv); CHECK(near(uv[0], 0.375f) && near(uv[1], 0.875f));
}

CM_TEST(terrain_blend, ground_uv_repeats) {
    float uv[2];
    ground_uv(0.5f, 0.25f, 8, uv);
    CHECK(near(uv[0], 4) && near(uv[1], 2));
    CHECK(kGroundRepeatsPerChunk == 8.0f);
    // 8 is exactly (s, t) * 8, as before the stored number was used: no shift.
    ground_uv(0.3f, 0.7f, 8, uv);
    CHECK(uv[0] == 0.3f * 8.0f && uv[1] == 0.7f * 8.0f);
}

// The game writes (s, t) * n - n / 2: the pattern is centred on the chunk. With wrap
// addressing only frac(n / 2) shows: nothing for 2, 4, 8; half a texture for 1.
CM_TEST(terrain_blend, ground_uv_is_centred) {
    CHECK_EQ(ground_uv_shift(8), 0.0f);
    CHECK_EQ(ground_uv_shift(4), 0.0f);
    CHECK_EQ(ground_uv_shift(2), 0.0f);
    CHECK_EQ(ground_uv_shift(1), 0.5f);
    CHECK_EQ(ground_uv_shift(0), 0.0f);
    float uv[2];
    ground_uv(0.5f, 0.5f, 1, uv);      // the chunk's centre is the texture's corner (0 mod 1)
    CHECK(near(uv[0], 0) && near(uv[1], 0));
    ground_uv(0.0f, 1.0f, 1, uv);      // the chunk's corners are the texture's centre
    CHECK(near(uv[0], -0.5f) && near(uv[1], 0.5f));
    for (float n : {1.0f, 2.0f, 4.0f, 8.0f}) {   // equal to the game's formula up to whole repeats
        ground_uv(0.3f, 0.9f, n, uv);
        const float gu = 0.3f * n - n / 2, gv = 0.9f * n - n / 2;
        CHECK(near(uv[0] - gu, std::round(uv[0] - gu)) && near(uv[1] - gv, std::round(uv[1] - gv)));
    }
    // 0 repeats: every point of the chunk reads the same texel.
    ground_uv(0.1f, 0.8f, 0, uv);
    CHECK(uv[0] == 0.0f && uv[1] == 0.0f);
    ground_uv(0.9f, 0.2f, 0, uv);
    CHECK(uv[0] == 0.0f && uv[1] == 0.0f);
}

// A chunk's repeats: its stored tiling byte of the UV set the slot is drawn with; 8 where it stores none.
CM_TEST(terrain_blend, ground_repeats_from_the_stored_tiling) {
    castlemist::world::TerrainMaterial m;
    CHECK_EQ(ground_repeats(m, 0), 8.0f);              // nothing stored: the common 8
    CHECK_EQ(ground_repeats(m, 0, 3.0f), 3.0f);        // or the caller's fallback
    m.tilingCount = 3;
    m.tiling[0] = 8; m.tiling[1] = 1; m.tiling[2] = 4;
    for (int k = 0; k < 4; ++k) CHECK_EQ(ground_repeats(m, k), 1.0f);   // tiling[0] is never used
    CHECK_EQ(ground_repeats_of_set(m, 1), 1.0f);
    CHECK_EQ(ground_repeats_of_set(m, 2), 4.0f);
    CHECK_EQ(ground_repeats_of_set(m, 0), 8.0f);       // set 0 is the page UV: not tiled, the fallback
    m.groundUvSet[0] = 2;                              // a shader that draws the first texture with the third set
    CHECK_EQ(ground_repeats(m, 0), 4.0f);
    CHECK_EQ(ground_repeats(m, 1), 1.0f);
    m.tiling[1] = 0;                                   // a stored 0 is a number, not "unknown"
    CHECK_EQ(ground_repeats(m, 1), 0.0f);
    m.tilingCount = 1;                                 // an old version with one byte: unknown
    CHECK_EQ(ground_repeats(m, 1), 8.0f);
    // The five terrain shaders whose first ground texture is on the third UV set.
    for (uint32_t id : {184991u, 197591u, 293481u, 1151160u, 1840602u}) CHECK_EQ(terrain_slot0_uv_set(id), 2);
    for (uint32_t id : {187795u, 184989u, 421456u, 0u}) CHECK_EQ(terrain_slot0_uv_set(id), 1);
    // All 27 shaders whose UV sets were read are known; any other id is not (terrain.cpp warns once per map).
    size_t known = 0;
    for (uint32_t id : {197591u, 187795u, 184989u, 421456u, 679005u, 195296u, 908244u, 198157u, 1151160u, 184796u,
                        190649u, 969752u, 184993u, 274867u, 196664u, 198156u, 450157u, 293481u, 184991u, 2065708u,
                        1262387u, 283811u, 465193u, 196663u, 283812u, 1840602u, 274862u})
        known += terrain_shader_known(id);
    CHECK_EQ(known, size_t(27));
    CHECK_FALSE(terrain_shader_known(0));
    CHECK_FALSE(terrain_shader_known(123456));
}

CM_TEST(anim, resolve_exact_hit) {
    const std::vector<uint64_t> t = {192720390330ull, 463, 6351};
    CHECK(resolve_prop_clip(t, 463) == 1);
}

CM_TEST(anim, resolve_miss) {
    const std::vector<uint64_t> t = {192720390330ull, 463, 6351};
    CHECK(resolve_prop_clip(t, 464399) == -1);
}

CM_TEST(anim, resolve_zero_token) {
    const std::vector<uint64_t> t = {0, 463};
    CHECK(resolve_prop_clip(t, 0) == -1);
}

// Map 506592's vortex 506583: "off" (0x18CF) and three suffixed "on" clips, 04 / 12 / 08 in the
// token's top nibble (intro 0 -> 1.5, outro 1.5 -> 0, loop holding 1.5 of its texmult).
CM_TEST(anim, resolve_sequence_exact_hit_is_one_clip) {
    const std::vector<uint64_t> t = {192720390330ull, 463, 6351};
    CHECK(resolve_prop_sequence(t, 463) == std::vector<int>{1});
}

CM_TEST(anim, resolve_sequence_suffixed_intro_then_loop) {
    const std::vector<uint64_t> t = {0x18CFull, 0x40000000000001CFull, 0xC0000000000001CFull, 0x80000000000001CFull};
    CHECK(resolve_prop_sequence(t, 0x1CF) == (std::vector<int>{1, 3}));
}

CM_TEST(anim, resolve_sequence_suffixed_loop_only) {
    const std::vector<uint64_t> t = {0x18CFull, 0x80000000000001CFull};
    CHECK(resolve_prop_sequence(t, 0x1CF) == std::vector<int>{1});
}

CM_TEST(anim, resolve_sequence_miss_and_zero) {
    const std::vector<uint64_t> t = {0x18CFull, 0x40000000000001CFull};
    CHECK(resolve_prop_sequence(t, 464399).empty());
    CHECK(resolve_prop_sequence(t, 0).empty());
}

// ---- shared pure rules (surface_rules.h, collision.h, terrain.h) ----

namespace {
WorldScene tri_scene() {
    WorldScene s;
    CollisionMesh m;
    m.verts = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    m.indices = {0, 1, 2};
    s.collision.meshes.push_back(m);
    for (int i = 0; i < 2; ++i) {
        CollisionInstance inst;
        inst.mesh = 0;
        inst.world[0] = inst.world[5] = inst.world[10] = inst.world[15] = 1;
        inst.world[12] = i == 0 ? 0.0f : 5.0f;
        s.collision.instances.push_back(inst);
    }
    return s;
}
} // namespace

CM_TEST(surface, collision_triangles_match_index) {
    const WorldScene s = tri_scene();
    std::vector<float> tris;
    for (size_t i = 0; i < s.collision.instances.size(); ++i) collision_instance_triangles(s, i, tris);
    CHECK_EQ(tris.size(), size_t(18));
    const CollisionIndex a = CollisionIndex::from_triangles(tris, {});
    const CollisionIndex b = CollisionIndex::build(s, false);
    CHECK_EQ(a.triangle_count(), b.triangle_count());
    CHECK_EQ(b.triangle_count(), size_t(2));
    const float d[3] = {0, 0, 1};
    for (float x : {0.2f, 5.2f}) {
        const float o[3] = {x, 0.2f, -10};
        const auto ha = a.raycast(o, d, 100);
        const auto hb = b.raycast(o, d, 100);
        CHECK(ha.has_value());
        CHECK(hb.has_value());
        CHECK_EQ(ha->t, hb->t);
    }
}

CM_TEST(surface, bad_index_skipped) {
    WorldScene s = tri_scene();
    s.collision.meshes[0].indices = {0, 1, 9};
    std::vector<float> tris;
    collision_instance_triangles(s, 0, tris);
    CHECK(tris.empty());
}

CM_TEST(surface, terrain_texture_ids_order) {
    Terrain t;
    t.chunks.resize(2);
    t.chunks[0].material.textureFileIds = {11, 12, 0, 0};
    t.chunks[0].material.normalFileIds = {21, 0, 0, 0};
    t.chunks[0].material.pickerFileId = 31;
    t.chunks[0].material.picker2FileId = 32;
    t.chunks[1].material.textureFileIds = {11, 13, 0, 0};
    const std::vector<uint32_t> all = terrain_texture_ids(t);
    CHECK((all == std::vector<uint32_t>{11, 12, 21, 31, 32, 13}));
    const std::vector<size_t> only{1};
    CHECK((terrain_texture_ids(t, &only) == std::vector<uint32_t>{11, 13}));
}

CM_TEST(anim, prop_play_once_or_round) {
    using castlemist::world::PropPlay;
    using castlemist::world::prop_play_at;
    const std::vector<uint64_t> t{0x40000000000001CFull, 0x80000000000001CFull, 0xC0000000000001CFull};
    CHECK(castlemist::world::resolve_prop_sequence(t, 0x1CF) == (std::vector<int>{0, 1}));
    CHECK(castlemist::world::resolve_prop_sequence(t, 0x1CF, true) == (std::vector<int>{0, 1, 2}));
    const std::vector<float> d{2.0f, 3.0f, 1.0f};
    const PropPlay round{{0, 1}, false}, once{{0, 1, 2}, true}, door{{1}, true};
    CHECK(prop_play_at(round, d, 1.5).clip == 0);
    CHECK(prop_play_at(round, d, 12.0).clip == 1);
    CHECK(prop_play_at(round, d, 12.0).seconds == 10.0);   // the pose wraps it
    CHECK(prop_play_at(once, d, 4.0).clip == 1);
    CHECK(prop_play_at(once, d, 100.0).clip == 2);
    CHECK(prop_play_at(door, d, 1.0).seconds == 1.0);
    const double end = prop_play_at(door, d, 100.0).seconds;
    CHECK(end < 3.0 && end > 2.999);
    CHECK(prop_play_at({}, d, 1.0).clip == -1);
}
