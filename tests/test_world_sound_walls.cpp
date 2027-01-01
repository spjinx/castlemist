/// @file
/// @brief Tests for walls and water between the listener and a sound (castlemist/world/sound_walls.h).
///        The rays are drawn from a fixed seed.

#include "test_framework.h"

#include "castlemist/world/frame.h"
#include "castlemist/world/sound_walls.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace cw = castlemist::world;

namespace {

constexpr float kMetre = 1.0f / static_cast<float>(cw::kMetresPerMapUnit);
const float kEar[3] = {0, 0, 0};

/// A wall across the x axis @p x metres ahead, from @p lo to @p hi metres sideways, 40 m high.
std::vector<float> wall(float x, float lo, float hi) {
    x *= kMetre, lo *= kMetre, hi *= kMetre;
    const float h = 20 * kMetre;
    return {x, lo, -h, x, hi, -h, x, hi, h, x, lo, -h, x, hi, h, x, lo, h};
}

cw::WallTarget at(uint64_t key, float x, float y = 0, float up = 0) { return {key, {x * kMetre, y * kMetre, -up * kMetre}}; }

float dull(const cw::SoundWalls& w, uint64_t key) {
    const auto it = w.dull().find(key);
    return it != w.dull().end() ? it->second : 0.0f;
}

cw::WaterBody sea(float up) {
    cw::Water w;
    w.hasHavkSurfaceZ = true;
    w.havkFlags = 1;
    w.havkSurfaceZ = -up * kMetre;
    cw::WaterBody b;
    b.set(w);
    return b;
}

} // namespace

CM_TEST(sound_walls, the_game_s_numbers) {
    // In the same place 0.3 to 0.8, else 0.75 to 0.95, from 3 to 250 m.
    CHECK_NEAR(cw::wall_loss(3, true), 0.3, 1e-5);
    CHECK_NEAR(cw::wall_loss(250, true), 0.8, 1e-5);
    CHECK_NEAR(cw::wall_loss(126.5f, false), 0.85, 1e-5);
    CHECK_NEAR(cw::wall_loss(900, false), 0.95, 1e-5);
    CHECK_NEAR(cw::water_loss(1), 0, 1e-5);
    CHECK_NEAR(cw::water_loss(3), 0.475, 1e-5);
    CHECK_NEAR(cw::water_loss(50), 0.95, 1e-5);
}

CM_TEST(sound_walls, four_hits_make_a_sound_dull_and_one_miss_clears_it) {
    const auto index = cw::CollisionIndex::from_triangles(wall(5, -50, 50), {});
    cw::SoundWalls w;
    w.step(&index, {}, nullptr, kEar, {at(1, 20)});
    CHECK_EQ(w.rays(), cw::kWallTurns);
    CHECK_NEAR(dull(w, 1), 0.2, 1e-5);   // the fourth and the fifth ray: a tenth each
    for (int i = 0; i < 2; ++i) w.step(&index, {}, nullptr, kEar, {at(1, 20)});
    CHECK_NEAR(dull(w, 1), cw::wall_loss(20, true), 1e-4);
    // Past the end of the wall: clear at the next look, over the same time.
    const float beside[3] = {0, 80 * kMetre, 0};
    w.step(&index, {}, nullptr, beside, {at(1, 20, 80)});
    CHECK_NEAR(dull(w, 1), 0, 1e-6);   // 0.33 is less than the half it may change in a step
}

CM_TEST(sound_walls, a_sound_just_at_an_edge_may_waver_and_beside_it_it_does_not) {
    // The points of its rays lie on both sides of the edge: some hit, some do not. So it is in the game.
    size_t restless = 0, all = 0;
    for (float edge = -1; edge <= 1.001f; edge += 0.05f, ++all) {   // the wall's end, from side to side
        const auto index = cw::CollisionIndex::from_triangles(wall(5, -50, edge), {});
        cw::SoundWalls w;
        int jumps = 0;
        float before = 0;
        for (int i = 0; i < 600; ++i) {   // a minute
            w.step(&index, {}, nullptr, kEar, {at(1, 20)});
            jumps += i > 5 && std::fabs(dull(w, 1) - before) > 0.25f;
            before = dull(w, 1);
        }
        restless += jumps > 0;
        if (edge < -0.1f) CHECK_NEAR(before, 0, 1e-6);
        if (edge > 0.1f) CHECK_NEAR(before, cw::wall_loss(20, true), 1e-4);
    }
    std::printf("  it wavers at %zu of %zu places of the edge, 5 cm apart\n", restless, all);
    CHECK(restless <= 4);
}

CM_TEST(sound_walls, with_no_time_each_sound_still_gets_its_turn) {
    const auto index = cw::CollisionIndex::from_triangles(wall(5, -200, 200), {});
    std::vector<cw::WallTarget> many;
    for (uint64_t k = 0; k < 10; ++k) many.push_back(at(k, 20));
    cw::SoundWalls w;
    for (int i = 0; i < 50; ++i) {
        w.step(&index, {}, nullptr, kEar, many, 0);   // one ray in each step
        CHECK_EQ(w.rays(), size_t(1));
    }
    CHECK_EQ(w.dull().size(), size_t(10));
    CHECK_NEAR(dull(w, 3), cw::wall_loss(20, true), 1e-4);
}

CM_TEST(sound_walls, only_what_stands_between_counts) {
    const auto index = cw::CollisionIndex::from_triangles(wall(30, -50, 50), {});
    cw::SoundWalls w;
    const std::vector<cw::WallTarget> targets = {at(1, 20), at(2, 2), at(3, 300), at(4, 40), at(5, -40)};
    for (int i = 0; i < 20; ++i) w.step(&index, {}, nullptr, kEar, targets);
    CHECK_NEAR(dull(w, 1), 0, 1e-6);   // before it
    CHECK_NEAR(dull(w, 2), 0, 1e-6);   // too near for a ray
    CHECK_NEAR(dull(w, 3), 0, 1e-6);   // too far for one
    CHECK(dull(w, 4) > 0.3f);
    CHECK_NEAR(dull(w, 5), 0, 1e-6);
    CHECK_EQ(w.rays(), 3 * cw::kWallTurns);
    cw::WallTarget through = at(4, 40);   // the file says no wall counts for it
    through.walls = false;
    for (int i = 0; i < 2; ++i) w.step(&index, {}, nullptr, kEar, {through});
    CHECK_EQ(w.rays(), size_t(0));
    CHECK_NEAR(dull(w, 4), 0, 1e-6);
}

CM_TEST(sound_walls, another_room_is_duller) {
    const auto index = cw::CollisionIndex::from_triangles(wall(5, -50, 50), {});
    cw::SoundWalls::Areas rooms(1);
    const float a = 10 * kMetre, b = 30 * kMetre;
    rooms[0].points = {a, -a, 0, b, -a, 0, b, a, 0, a, a, 0};
    rooms[0].height = 100 * kMetre;
    const cw::WallTarget t = at(1, 20);
    CHECK_EQ(cw::room_at(rooms, t.pos), 0);
    CHECK_EQ(cw::room_at(rooms, kEar), -1);
    cw::SoundWalls w;
    for (int i = 0; i < 6; ++i) w.step(&index, rooms, nullptr, kEar, {t});
    CHECK_NEAR(dull(w, 1), cw::wall_loss(20, false), 1e-4);
}

CM_TEST(sound_walls, a_thing_does_not_cover_itself_and_a_wall_nobody_sees_covers_nothing) {
    // Three walls: the thing's own, one nobody sees, and another thing's.
    cw::WorldScene scene;
    scene.props.resize(2);
    scene.props[0].own = 7;
    scene.props[1].own = 8;
    scene.collision.instances.resize(3);
    scene.collision.instances[0].group = "prop", scene.collision.instances[0].token = 7;
    scene.collision.instances[1].group = "obs";
    scene.collision.instances[2].group = "prop", scene.collision.instances[2].token = 8;
    const cw::PropHulls hulls(scene);
    CHECK_EQ(hulls.unseen().size(), size_t(1));
    CHECK(hulls.of(0) && *hulls.of(0) == std::vector<uint32_t>{0});
    CHECK(!hulls.of(UINT32_MAX) && !hulls.of(2));
    const auto dull_behind = [&](std::vector<uint32_t> things) {
        std::vector<float> all;
        std::vector<uint32_t> of;
        for (const uint32_t t : things) {
            const std::vector<float> one = wall(5 + static_cast<float>(t), -50, 50);
            all.insert(all.end(), one.begin(), one.end());
            of.insert(of.end(), 2, t);
        }
        const auto index = cw::CollisionIndex::from_triangles(all, {}, of);
        cw::SoundWalls w(hulls);
        cw::WallTarget t = at(1, 20);
        t.prop = 0;
        for (int i = 0; i < 6; ++i) w.step(&index, {}, nullptr, kEar, {t});
        return dull(w, 1);
    };
    CHECK_NEAR(dull_behind({0}), 0, 1e-6);
    CHECK_NEAR(dull_behind({0, 1}), 0, 1e-6);
    CHECK(dull_behind({0, 1, 2}) > 0.3f);
}

CM_TEST(sound_walls, the_water_s_surface_covers_what_is_on_its_other_side) {
    const cw::WaterBody water = sea(0);
    const float above[3] = {0, 0, -2 * kMetre}, below[3] = {0, 0, 2 * kMetre};
    cw::SoundWalls w;
    w.step(nullptr, {}, &water, above, {at(1, 9, 0, -1), at(2, 9, 0, 1), at(3, 9, 0, -20)});
    CHECK_NEAR(dull(w, 1), cw::water_loss(3), 1e-4);
    CHECK_NEAR(dull(w, 2), 0, 1e-6);
    CHECK_NEAR(dull(w, 3), 0.95, 1e-4);
    CHECK_EQ(w.rays(), size_t(0));
    for (int i = 0; i < 2; ++i) w.step(nullptr, {}, &water, below, {at(1, 9, 0, -1), at(2, 9, 0, 1)});
    CHECK_NEAR(dull(w, 1), 0, 1e-6);
    CHECK_NEAR(dull(w, 2), cw::water_loss(3), 1e-4);
}

CM_TEST(sound_walls, never_more_rays_in_a_step_than_the_cap_and_each_sound_gets_its_turn) {
    const auto index = cw::CollisionIndex::from_triangles(wall(5, -200, 200), {});
    std::vector<cw::WallTarget> many;
    for (uint64_t k = 0; k < 100; ++k) many.push_back(at(k * 3, 20 + static_cast<float>(k) * 0.1f));
    cw::SoundWalls w;
    for (int i = 0; i < 12; ++i) {   // more than four rays each, 64 a step
        w.step(&index, {}, nullptr, kEar, many);
        CHECK_EQ(w.rays(), cw::kWallRays);
    }
    CHECK_EQ(w.dull().size(), size_t(100));
}
