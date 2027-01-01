/// @file
/// @brief Tests for the echo of a place (world/echo_scan.h): the rays, what a closed room and an open
///        field come to, soft walls against hard ones, and which echo and how much a map sound gets.

#include "test_framework.h"

#include "castlemist/world/collision.h"
#include "castlemist/world/echo_scan.h"
#include "castlemist/world/frame.h"
#include "castlemist/world/map_sound_set.h"

#include <array>
#include <cmath>
#include <set>
#include <vector>

namespace cw = castlemist::world;

namespace {

constexpr float kMetre = 1.0f / static_cast<float>(cw::kMetresPerMapUnit);
const cw::EchoSurface kStone{true, 0.15f, 0.1f, 0.05f}, kSnow{true, 0.7f, 0.8f, 0.9f};

/// A box from -@p half to +@p half metres on each side, every wall with surface @p surface; the
/// floor only when @p floor_only.
cw::WorldScene box(float half, uint16_t surface, bool floor_only = false) {
    cw::WorldScene s;
    cw::CollisionMesh m;
    const float h = half * kMetre;
    for (int i = 0; i < 8; ++i)
        for (int a = 0; a < 3; ++a) m.verts.push_back(i >> a & 1 ? h : -h);
    // Two triangles a side. The floor (z = +h: up is -Z) comes first.
    m.indices = {4, 5, 7, 4, 7, 6};
    if (!floor_only) m.indices.insert(m.indices.end(), {0, 1, 3, 0, 3, 2, 0, 1, 5, 0, 5, 4, 2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4, 1, 3, 7, 1, 7, 5});
    m.surfaces = {surface};
    s.collision.meshes.push_back(m);
    cw::CollisionInstance inst;
    inst.world[0] = inst.world[5] = inst.world[10] = inst.world[15] = 1;
    s.collision.instances.push_back(inst);
    return s;
}

const float kMiddle[3] = {0.1f, 0.2f, 0.3f};

cw::EchoScan scan(const cw::WorldScene& s, const std::vector<cw::EchoSurface>& surfaces) {
    const cw::CollisionIndex idx = cw::CollisionIndex::build(s, false);
    cw::EchoScan e(surfaces, kStone);
    e.step(idx, kMiddle, cw::kEchoRays);
    return e;
}

} // namespace

CM_TEST(echo_scan, the_rays_look_all_around_and_mostly_up) {
    std::set<std::array<int, 3>> seen;
    int down = 0;
    for (int i = 0; i < cw::kEchoRays; ++i) {
        float d[3];
        cw::echo_ray(i, d);
        CHECK_NEAR(d[0] * d[0] + d[1] * d[1] + d[2] * d[2], 1, 1e-5);
        CHECK(-d[2] >= std::sin(-20.01f * 3.14159265f / 180) && -d[2] <= std::sin(80.01f * 3.14159265f / 180));
        down += d[2] > 0.01f;
        seen.insert({static_cast<int>(std::lround(d[0] * 1000)), static_cast<int>(std::lround(d[1] * 1000)), static_cast<int>(std::lround(d[2] * 1000))});
    }
    CHECK_EQ(seen.size(), size_t(cw::kEchoRays));
    CHECK_EQ(down, 2 * cw::kEchoColumns);
}

CM_TEST(echo_scan, a_closed_stone_room_rings) {
    const cw::EchoScan e = scan(box(20, 0), {kStone});
    CHECK(e.whole());
    const cw::EchoStats s = e.stats();
    CHECK_EQ(s.rays, size_t(cw::kEchoRays));
    CHECK_EQ(s.hits, s.rays);
    CHECK_NEAR(s.low, 0.15, 1e-4);
    CHECK(s.most > 20 && s.most < 35);
    const auto n = e.numbers();
    CHECK(n.has_value());
    if (!n) return;
    // By hand from the client's formula: size, times what comes back from the walls.
    const float size = 0.5f * (s.farDistance + s.most) / 100;
    CHECK_NEAR(n->decayTime, 5.5f * size * 0.81f / 0.95f, 0.01);
    CHECK(n->decayTime > 1.0f);
    CHECK_NEAR(n->decayHFRatio, 0.83, 1e-5);
    CHECK_NEAR(n->room, 2000 * std::log10(0.95 * 0.81 * (2.0 / 3) + 0.3), 1);
    CHECK_NEAR(n->reverb, 0, 1e-3);
}

CM_TEST(echo_scan, soft_walls_swallow_it) {
    const auto hard = scan(box(20, 0), {kStone, kSnow}).numbers(), soft = scan(box(20, 1), {kStone, kSnow}).numbers();
    CHECK(hard && soft);
    if (!hard || !soft) return;
    CHECK(soft->decayTime < hard->decayTime / 5);
    CHECK(soft->room < hard->room - 200);
    // A small room rings shorter than a big one.
    const auto small = scan(box(4, 0), {kStone}).numbers();
    CHECK(small && small->decayTime < hard->decayTime / 2);
}

CM_TEST(echo_scan, an_open_field_hardly_echoes) {
    const auto n = scan(box(150, 0, true), {kStone}).numbers();
    CHECK(n.has_value());
    if (!n) return;
    CHECK(n->decayTime < 0.25f);
    CHECK(n->room < -1000);
}

CM_TEST(echo_scan, a_surface_without_a_material_does_not_count) {
    const cw::EchoScan e = scan(box(20, cw::kNoSurface), {kStone});
    CHECK_EQ(e.stats().rays, size_t(0));
    CHECK_FALSE(e.numbers().has_value());
    const cw::EchoScan unknown = scan(box(20, 1), {kStone, cw::EchoSurface{}});
    CHECK_FALSE(unknown.numbers().has_value());
    // Nor is there an answer before every ray went out once.
    const cw::CollisionIndex idx = cw::CollisionIndex::build(box(20, 0), false);
    cw::EchoScan part({kStone}, kStone);
    part.step(idx, kMiddle, cw::kEchoRays - 1);
    CHECK_FALSE(part.numbers().has_value());
    part.step(idx, kMiddle, 1);
    CHECK(part.numbers().has_value());
}

CM_TEST(echo_scan, a_ray_tells_which_surface_it_hit) {
    cw::WorldScene s = box(10, 0);
    // One number per triangle now: the floor's two are 7, the rest 3.
    s.collision.meshes[0].surfaces.assign(12, 3);
    s.collision.meshes[0].surfaces[0] = s.collision.meshes[0].surfaces[1] = 7;
    const cw::CollisionIndex idx = cw::CollisionIndex::build(s, false);
    const float down[3] = {0, 0, 1}, up[3] = {0, 0, -1};
    const auto floor = idx.raycast(kMiddle, down, 1e5f), roof = idx.raycast(kMiddle, up, 1e5f);
    CHECK(floor && roof);
    if (!floor || !roof) return;
    CHECK_EQ(floor->surface, uint16_t(7));
    CHECK_EQ(roof->surface, uint16_t(3));
    const cw::CollisionIndex raw = cw::CollisionIndex::from_triangles({-10, -10, 5, 10, -10, 5, 0, 10, 5}, {});
    const auto hit = raw.raycast(kMiddle, down, 100);
    CHECK(hit && hit->surface == cw::kNoSurface);
}

CM_TEST(echo_scan, a_dropped_triangle_keeps_the_surfaces_in_step) {
    castlemist::model::Extractor::MapHavok h;
    h.present = true;
    castlemist::model::Extractor::MapCollision hull;
    hull.verts = {0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1};
    hull.indices = {0, 1, 2, 0, 1, 99, 0, 2, 3};
    hull.surfaces = {4, 5, 6};
    h.hulls.push_back(hull);
    hull.surfaces = {9};
    h.hulls.push_back(hull);
    hull.surfaces = {1, 2};   // neither one nor one each: not used
    h.hulls.push_back(hull);
    cw::WorldScene s;
    cw::build_collision(h, s);
    CHECK_EQ(s.collision.meshes.size(), size_t(3));
    CHECK(s.collision.meshes[0].surfaces == (std::vector<uint16_t>{4, 6}));
    CHECK(s.collision.meshes[1].surfaces == (std::vector<uint16_t>{9}));
    CHECK(s.collision.meshes[2].surfaces.empty());
}

CM_TEST(echo_scan, a_bed_turns_its_echo_on_and_a_sound_sends_more_from_afar) {
    cw::MapSoundSet set;
    set.rooms.resize(2);
    set.sounds.resize(1);
    cw::MapBedSound plain, cave;
    cave.room = 1;
    set.beds = {plain, cave};
    CHECK_EQ(cw::heard_room(set, {{0, 1.0f}}), -1);
    CHECK_EQ(cw::heard_room(set, {{0, 1.0f}, {1, 1.0f}}), 1);
    CHECK_EQ(cw::heard_room(set, {}), -1);

    cw::MapSoundDef d;
    CHECK_NEAR(cw::map_sound_echo(d, 5), 0, 1e-6);   // no curve, no level: dry
    d.echoLevel = 0.4f;
    d.echo.envelope = true;
    d.echo.scale = 30;
    d.echo.points = {{0.0f, 0.25f}, {1.0f, 1.0f}};
    CHECK_NEAR(cw::map_sound_echo(d, 0), 0.1, 1e-5);
    CHECK_NEAR(cw::map_sound_echo(d, 30), 0.4, 1e-5);
    CHECK_NEAR(cw::map_sound_echo(d, 15), 0.25, 1e-5);
}
