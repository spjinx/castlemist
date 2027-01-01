/// @file
/// @brief Tests for CollisionIndex and raycast (world/walk.h) and for the body that walks on it
///        (world/map_walker.h).

#include "test_framework.h"

#include "castlemist/world/map_walker.h"
#include "castlemist/world/walk.h"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace castlemist::world;

namespace {

void quad(std::vector<float>& t, float x0, float y0, float x1, float y1, float z) {
    const float v[] = {x0, y0, z, x1, y0, z, x1, y1, z,
                       x0, y0, z, x1, y1, z, x0, y1, z};
    t.insert(t.end(), v, v + 18);
}

const float kDown[3] = {0, 0, 1};

} // namespace

CM_TEST(walk, raycast_hits_floor) {
    std::vector<float> tris;
    quad(tris, -100, -100, 100, 100, 0);
    const auto idx = CollisionIndex::from_triangles(tris, {});
    const float o[3] = {0, 0, -50};
    const auto hit = idx.raycast(o, kDown, 1000);
    CHECK(hit.has_value());
    if (!hit) return;
    CHECK_NEAR(hit->t, 50.0f, 1e-3f);
    CHECK_NEAR(hit->point[2], 0.0f, 1e-3f);
    CHECK(hit->normal[2] < 0);
}

CM_TEST(walk, raycast_misses_outside) {
    std::vector<float> tris;
    quad(tris, -100, -100, 100, 100, 0);
    const auto idx = CollisionIndex::from_triangles(tris, {});
    const float o[3] = {500, 0, -50};
    CHECK_FALSE(idx.raycast(o, kDown, 1000).has_value());
}

CM_TEST(walk, raycast_nearest_of_two) {
    std::vector<float> tris;
    quad(tris, -100, -100, 100, 100, 0);
    quad(tris, -100, -100, 100, 100, -20);
    const auto idx = CollisionIndex::from_triangles(tris, {});
    const float o[3] = {0, 0, -50};
    const auto hit = idx.raycast(o, kDown, 1000);
    CHECK(hit.has_value());
    if (hit) CHECK_NEAR(hit->t, 30.0f, 1e-3f);
}

CM_TEST(walk, raycast_crosses_cells) {
    std::vector<float> tris;
    for (int i = 0; i < 20; ++i)
        for (int j = 0; j < 20; ++j)
            quad(tris, -1000.0f + i * 100, -1000.0f + j * 100, -900.0f + i * 100, -900.0f + j * 100, 0);
    // vertical wall at x = 900
    const float w[] = {900, -1000, -200, 900, 1000, -200, 900, 1000, 0,
                       900, -1000, -200, 900, 1000, 0, 900, -1000, 0};
    tris.insert(tris.end(), w, w + 18);
    const auto idx = CollisionIndex::from_triangles(tris, {});
    const float o[3] = {-900, 0, -100}, d[3] = {1, 0, 0};
    const auto hit = idx.raycast(o, d, 5000);
    CHECK(hit.has_value());
    if (hit) CHECK_NEAR(hit->t, 1800.0f, 1e-2f);
}

CM_TEST(walk, raycast_mask) {
    std::vector<float> coll, terr;
    quad(coll, -100, -100, 100, 100, 0);
    quad(terr, -100, -100, 100, 100, -10);
    const auto idx = CollisionIndex::from_triangles(coll, terr);
    const float o[3] = {0, 0, -50};
    const auto c = idx.raycast(o, kDown, 1000, kHitCollision);
    const auto t = idx.raycast(o, kDown, 1000, kHitTerrain);
    CHECK(c.has_value());
    CHECK(t.has_value());
    if (c) { CHECK_NEAR(c->t, 50.0f, 1e-3f); CHECK(c->source == HitSource::Collision); }
    if (t) { CHECK_NEAR(t->t, 40.0f, 1e-3f); CHECK(t->source == HitSource::Terrain); }
}

CM_TEST(walk, build_from_scene_transforms_instances) {
    WorldScene scene;
    CollisionMesh mesh;
    mesh.verts = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    mesh.indices = {0, 1, 2};
    scene.collision.meshes.push_back(mesh);
    CollisionInstance inst;
    inst.mesh = 0;
    inst.world[0] = inst.world[5] = inst.world[10] = inst.world[15] = 1;
    inst.world[12] = 1000;
    scene.collision.instances.push_back(inst);
    const auto idx = CollisionIndex::build(scene, false);
    CHECK_EQ(idx.triangle_count(kHitCollision), (size_t)1);
    const float o[3] = {1000.2f, 0.2f, -10};
    CHECK(idx.raycast(o, kDown, 100).has_value());
}

CM_TEST(walk, build_includes_terrain) {
    WorldScene scene;
    TerrainChunk c;
    c.samples = 3;
    c.rect[0] = 0; c.rect[1] = 0; c.rect[2] = 200; c.rect[3] = 200;
    c.heights.assign(9, 5.0f);
    scene.terrain.present = true;
    scene.terrain.chunks.push_back(c);
    const auto idx = CollisionIndex::build(scene, true);
    CHECK_EQ(idx.triangle_count(kHitTerrain), (size_t)8);
    const float o[3] = {50, 50, -100};
    const auto hit = idx.raycast(o, kDown, 1000);
    CHECK(hit.has_value());
    if (hit) CHECK_NEAR(hit->point[2], 5.0f, 1e-3f);
    CHECK_EQ(CollisionIndex::build(scene, false).triangle_count(kHitTerrain), (size_t)0);
}

// A hole tile (TerrainChunk::holes) has no ground: the terrain export (world_cell.cpp) skips it, and so
// does the index, so the two agree ray for ray (rg1: Spirit Vale's terrain rays, R9 review).
CM_TEST(walk, build_skips_terrain_holes) {
    WorldScene scene;
    TerrainChunk c;
    c.samples = 3;   // 2 x 2 tiles of 100 units, row 0 north
    c.rect[0] = 0; c.rect[1] = 0; c.rect[2] = 200; c.rect[3] = 200;
    c.heights.assign(9, 5.0f);
    c.holes = {0, 1, 0, 0};   // the north-east tile
    scene.terrain.present = true;
    scene.terrain.chunks.push_back(c);
    const auto idx = CollisionIndex::build(scene, true);
    CHECK_EQ(idx.triangle_count(kHitTerrain), (size_t)6);
    const float ne[3] = {150, 150, -100}, nw[3] = {50, 150, -100}, se[3] = {150, 50, -100};
    CHECK(!idx.raycast(ne, kDown, 1000).has_value());
    CHECK(idx.raycast(nw, kDown, 1000).has_value());
    CHECK(idx.raycast(se, kDown, 1000).has_value());
}

namespace {

/// Vertical wall in the plane x = x, spanning y0..y1 and z0..z1.
void wall_x(std::vector<float>& t, float x, float y0, float y1, float z0, float z1) {
    const float v[] = {x, y0, z0, x, y1, z0, x, y1, z1,
                       x, y0, z0, x, y1, z1, x, y0, z1};
    t.insert(t.end(), v, v + 18);
}

/// Vertical wall in the plane y = y, spanning x0..x1 and z0..z1.
void wall_y(std::vector<float>& t, float y, float x0, float x1, float z0, float z1) {
    const float v[] = {x0, y, z0, x1, y, z0, x1, y, z1,
                       x0, y, z0, x1, y, z1, x0, y, z1};
    t.insert(t.end(), v, v + 18);
}

/// 20x20 floor of 100-unit quads over [-1000,1000]^2 at z = 0.
void floor_grid(std::vector<float>& t) {
    for (int i = 0; i < 20; ++i)
        for (int j = 0; j < 20; ++j)
            quad(t, -1000.0f + i * 100, -1000.0f + j * 100, -900.0f + i * 100, -900.0f + j * 100, 0);
}

} // namespace

CM_TEST(walk, raycast_negative_x_and_y) {
    std::vector<float> tris;
    floor_grid(tris);
    wall_x(tris, -900, -1000, 1000, -200, 0);
    wall_x(tris, 900, -1000, 1000, -200, 0);
    wall_y(tris, -900, -1000, 1000, -200, 0);
    wall_y(tris, 900, -1000, 1000, -200, 0);
    const auto idx = CollisionIndex::from_triangles(tris, {});
    const float o[3] = {0, 0, -100};
    const float mx[3] = {-1, 0, 0}, py[3] = {0, 1, 0}, my[3] = {0, -1, 0}, px[3] = {1, 0, 0};
    auto a = idx.raycast(o, mx, 5000);
    auto b = idx.raycast(o, py, 5000);
    auto c = idx.raycast(o, my, 5000);
    auto d = idx.raycast(o, px, 5000);
    CHECK(a.has_value()); CHECK(b.has_value()); CHECK(c.has_value()); CHECK(d.has_value());
    if (a) CHECK_NEAR(a->t, 900.0f, 1e-2f);
    if (b) CHECK_NEAR(b->t, 900.0f, 1e-2f);
    if (c) CHECK_NEAR(c->t, 900.0f, 1e-2f);
    if (d) CHECK_NEAR(d->t, 900.0f, 1e-2f);
    const float o2[3] = {500, 300, -100};
    auto e = idx.raycast(o2, my, 5000);
    auto f = idx.raycast(o2, mx, 5000);
    CHECK(e.has_value()); CHECK(f.has_value());
    if (e) CHECK_NEAR(e->t, 1200.0f, 1e-2f);
    if (f) CHECK_NEAR(f->t, 1400.0f, 1e-2f);
}

CM_TEST(walk, raycast_diagonal) {
    std::vector<float> tris;
    floor_grid(tris);
    wall_x(tris, 900, -1000, 1000, -200, 0);
    const auto idx = CollisionIndex::from_triangles(tris, {});
    const float o[3] = {-800, -800, -100}, d[3] = {1, 1, 0};
    const auto hit = idx.raycast(o, d, 10000);
    CHECK(hit.has_value());
    if (hit) {
        CHECK_NEAR(hit->t, 1700.0f * std::sqrt(2.0f), 0.05f);
        CHECK_NEAR(hit->point[0], 900.0f, 0.05f);
        CHECK_NEAR(hit->point[1], 900.0f, 0.05f);
    }
}

CM_TEST(walk, raycast_from_outside_grid) {
    std::vector<float> tris;
    floor_grid(tris);
    wall_x(tris, 900, -1000, 1000, -200, 0);
    const auto idx = CollisionIndex::from_triangles(tris, {});
    const float o[3] = {-3000, 0, -100}, d[3] = {1, 0, 0};
    const auto hit = idx.raycast(o, d, 10000);
    CHECK(hit.has_value());
    if (hit) CHECK_NEAR(hit->t, 3900.0f, 1e-2f);
    const float o2[3] = {-3000, -3500, -100}, d2[3] = {1, 1, 0};
    const auto hit2 = idx.raycast(o2, d2, 10000);
    CHECK(hit2.has_value());
    if (hit2) {
        CHECK_NEAR(hit2->t, 3900.0f * std::sqrt(2.0f), 0.05f);
        CHECK_NEAR(hit2->point[1], 400.0f, 0.05f);
    }
    // Same diagonal shifted so it passes beyond the wall's y span.
    const float o3[3] = {-3000, -2500, -100};
    CHECK_FALSE(idx.raycast(o3, d2, 10000).has_value());
}

CM_TEST(walk, build_terrain_sloped_asymmetric) {
    WorldScene scene;
    TerrainChunk c;
    c.samples = 3;
    c.rect[0] = 0; c.rect[1] = 0; c.rect[2] = 200; c.rect[3] = 400;
    c.heights = {0, 10, 20,
                 30, 5, -15,
                 40, 50, 60};
    scene.terrain.present = true;
    scene.terrain.chunks.push_back(c);
    const auto idx = CollisionIndex::build(scene, true);
    const float dx = 100, dy = 200;
    auto h = [&](int i, int j) { return c.heights[(size_t)j * 3 + i]; };
    // Sample rule: column i at x0 + i*dx, row j at y1 - j*dy. In a quad, u runs
    // east and v runs south from its (i, j) corner. The quad splits NE-SW, the
    // client's ground query (zone_scatter.cpp Ground::height, 4535 / 4535 collider
    // z; final review I2): (p00,p10,p01) when u + v <= 1, else (p10,p11,p01).
    for (int j = 0; j < 2; ++j) {
        for (int i = 0; i < 2; ++i) {
            const float us[] = {0.7f, 0.5f, 0.35f, 0.9f}, vs[] = {0.2f, 0.8f, 0.3f, 0.6f};
            for (int k = 0; k < 4; ++k) {
                const float u = us[k], v = vs[k];
                const float h00 = h(i, j), h10 = h(i + 1, j), h01 = h(i, j + 1), h11 = h(i + 1, j + 1);
                const float expect = u + v <= 1 ? h00 + u * (h10 - h00) + v * (h01 - h00)
                                                : h11 + (1 - u) * (h01 - h11) + (1 - v) * (h10 - h11);
                const float px = i * dx + u * dx;
                const float py = 400.0f - (j * dy + v * dy);
                const float o[3] = {px, py, -1000};
                const auto hit = idx.raycast(o, kDown, 5000);
                CHECK(hit.has_value());
                if (hit) CHECK_NEAR(hit->point[2], expect, 1e-2f);
            }
        }
    }
    // North-west corner is row 0 / column 0 (height 0), south-west is row 2 (height 40).
    const float nw[3] = {1, 399, -1000}, sw[3] = {1, 1, -1000}, ne[3] = {199, 399, -1000};
    auto a = idx.raycast(nw, kDown, 5000), b = idx.raycast(sw, kDown, 5000), e = idx.raycast(ne, kDown, 5000);
    CHECK(a.has_value()); CHECK(b.has_value()); CHECK(e.has_value());
    if (a) CHECK_NEAR(a->point[2], 0.0f, 0.5f);
    if (b) CHECK_NEAR(b->point[2], 40.0f, 0.5f);
    if (e) CHECK_NEAR(e->point[2], 20.0f, 0.5f);
}

namespace {

constexpr float kDt = 1.0f / 60.0f;
constexpr float kGap = 1.6f;            // the body stays this far from everything
constexpr float kAway = 24.0f + kGap;   // and its middle this far

FootInput ahead(float x, float y) {
    FootInput in;
    in.forward = true;
    const float l = std::hypot(x, y);
    in.look[0] = x / l;
    in.look[1] = y / l;
    return in;
}

/// A walker, where its feet are and what the last step said.
struct Walk {
    MapWalker w;
    float at[3] = {0, 0, 0};
    WalkResult last;
    explicit Walk(const CollisionIndex& idx) : w(&idx) {}
    bool stand(float x, float y, float z = 0) {
        const float from[3] = {x, y, z};
        const bool ok = w.stand(from);
        w.feet(at);
        return ok;
    }
    void hang(float z) {
        const float from[3] = {0, 0, z};
        w.hang(from);
        w.feet(at);
    }
    void go(const FootInput& in, float seconds, float dt = kDt) {
        for (int i = 0, n = static_cast<int>(std::lround(seconds / dt)); i < n; ++i) last = w.step(in, dt);
        w.feet(at);
    }
};

/// Big flat floor at z = 0.
CollisionIndex flat_floor() {
    std::vector<float> t;
    quad(t, -5000, -5000, 5000, 5000, 0);
    return CollisionIndex::from_triangles(t, {});
}
/// A floor up to x = 0, then a slope of @p degrees upward to x = 2000.
CollisionIndex slope(float degrees) {
    std::vector<float> t;
    quad(t, -2000, -2000, 0, 2000, 0);
    const float z = -2000.0f * std::tan(degrees * 0.017453293f);
    const float v[] = {0, -2000, 0, 2000, -2000, z, 2000, 2000, z, 0, -2000, 0, 2000, 2000, z, 0, 2000, 0};
    t.insert(t.end(), v, v + 18);
    return CollisionIndex::from_triangles(t, {});
}

} // namespace

CM_TEST(walk, walker_settles_on_flat_ground) {
    const auto idx = flat_floor();
    Walk k(idx);
    k.hang(-300);
    k.go({}, 2.0f);
    CHECK(k.last.grounded);
    CHECK(k.w.grounded());
    CHECK_NEAR(k.at[2], -kGap, 0.02f);
}

// Land at 1,000 over a cave with its floor at 0 and its ceiling at 300. Further west one 800 high.
CM_TEST(walk, walker_starts_on_the_floor_of_the_cave_it_is_in) {
    std::vector<float> cave, land;
    quad(cave, -500, -500, 500, 500, 0);
    quad(cave, -500, -500, 500, 500, -300);
    quad(cave, -1800, -500, -1000, 500, 0);
    quad(cave, -1800, -500, -1000, 500, -800);
    quad(land, -2000, -2000, 2000, 2000, -1000);
    const auto idx = CollisionIndex::from_triangles(cave, land);
    Walk k(idx);
    const auto stands = [&](float x, float z) {
        if (!k.stand(x, 0, z)) return 1e9f;
        k.go({}, 0.5f);
        return k.at[2];
    };
    CHECK_NEAR(stands(0, -150), -kGap, 0.02f);           // in the cave
    CHECK_NEAR(stands(0, -290), -kGap, 0.02f);           // close under its ceiling
    CHECK_NEAR(stands(-1400, -780), -kGap, 0.02f);       // the same in the high one
    CHECK_NEAR(stands(0, 30), -kGap, 0.02f);             // a little under its floor
    CHECK_NEAR(stands(0, -1500), -1000 - kGap, 0.02f);   // over the land
    CHECK_NEAR(stands(0, -960), -1000 - kGap, 0.02f);    // dipped into it
    CHECK_NEAR(stands(1000, -200), -1000 - kGap, 0.02f); // in the rock beside the cave, with nothing below
    CHECK_NEAR(stands(0, 5000), -1000 - kGap, 0.02f);    // far below everything
    CHECK(stands(3000, -200) == 1e9f);                   // beside the map
}

CM_TEST(walk, walker_goes_as_fast_as_the_game) {
    const auto idx = flat_floor();
    Walk k(idx);
    CHECK(k.stand(0, 0));
    k.go(ahead(1, 0), 1.0f);
    const float from = k.at[0];
    k.go(ahead(1, 0), 2.0f);
    CHECK_NEAR(k.at[0] - from, 2 * 294.0f, 1.0f);
    FootInput back = ahead(1, 0);
    back.forward = false;
    back.back = true;
    k.go(back, 1.0f);
    const float turned = k.at[0];
    k.go(back, 1.0f);
    CHECK_NEAR(turned - k.at[0], 105.0f, 0.5f);
}

CM_TEST(walk, walker_blocked_by_wall_and_slides) {
    std::vector<float> t;
    quad(t, -1000, -1000, 1000, 1000, 0);
    wall_x(t, 100, -1000, 1000, -400, 0);
    const auto idx = CollisionIndex::from_triangles(t, {});
    Walk k(idx);
    CHECK(k.stand(0, 0));
    k.go(ahead(1, 1), 2.0f);
    CHECK_NEAR(k.at[0], 100 - kAway, 0.02f);
    CHECK(k.at[1] > 200);
    CHECK_NEAR(k.at[2], -kGap, 0.02f);
}

CM_TEST(walk, walker_stays_in_a_corner_at_the_fast_speed_too) {
    std::vector<float> t;
    quad(t, -1000, -1000, 1000, 1000, 0);
    wall_x(t, 100, -1000, 1000, -400, 0);
    wall_y(t, 100, -1000, 1000, -400, 0);
    const auto idx = CollisionIndex::from_triangles(t, {});
    for (const float boost : {1.0f, 6.0f, 60.0f}) {
        Walk k(idx);
        CHECK(k.stand(0, 0));
        FootInput in = ahead(1, 0.7f);
        in.boost = boost;
        k.go(in, 2.0f);
        CHECK_NEAR(k.at[0], 100 - kAway, 0.05f);
        CHECK_NEAR(k.at[1], 100 - kAway, 0.05f);
    }
}

CM_TEST(walk, walker_landed_beside_a_wall_does_not_go_through_it) {
    // A fence on a floor: it lands with its middle one inch from the fence.
    std::vector<float> t;
    quad(t, -5000, -5000, 5000, 5000, 0);
    wall_x(t, 100, -5000, 5000, -60, 0);
    const auto idx = CollisionIndex::from_triangles(t, {});
    for (const float boost : {1.0f, 6.0f, 20.0f}) {
        Walk k(idx);
        const float from[3] = {99, 0, -30};
        k.w.hang(from);
        FootInput in = ahead(1, 0.3f);
        in.boost = boost;
        k.go(in, 1.0f);
        CHECK(k.at[0] < 100.0f);
        CHECK(k.at[1] > 50.0f);   // along it
    }
}

CM_TEST(walk, walker_climbs_low_step) {
    std::vector<float> t;
    quad(t, -1000, -1000, 1000, 1000, 0);
    quad(t, 50, -1000, 1000, 1000, -10);
    wall_x(t, 50, -1000, 1000, -10, 0);
    const auto idx = CollisionIndex::from_triangles(t, {});
    Walk k(idx);
    CHECK(k.stand(0, 0));
    k.go(ahead(1, 0), 1.0f);
    CHECK(k.at[0] > 100);
    CHECK_NEAR(k.at[2], -10.0f - kGap, 0.02f);
    k.go(ahead(-1, 0), 2.0f);   // and down again, without a fall
    CHECK(k.at[0] < 50);
    CHECK_NEAR(k.at[2], -kGap, 0.02f);
}

CM_TEST(walk, walker_climbs_24_and_no_more) {
    // Counted from the feet, and those stand 1.6 over the ground.
    for (const float high : {8.0f, 16.0f, 24.0f, 27.0f}) {
        std::vector<float> t;
        quad(t, -1000, -1000, 1000, 1000, 0);
        quad(t, 50, -1000, 1000, 1000, -high);
        wall_x(t, 50, -1000, 1000, -high, 0);
        const auto idx = CollisionIndex::from_triangles(t, {});
        Walk k(idx);
        CHECK(k.stand(0, 0));
        k.go(ahead(1, 0.3f), 1.0f);
        CHECK_EQ(k.at[0] > 100, high < 25);
        CHECK_NEAR(k.at[2], high < 25 ? -high - kGap : -kGap, 0.02f);
    }
}

CM_TEST(walk, walker_is_stopped_by_a_door_step_that_is_one_thing_with_the_house) {
    // A step 20 high between two door posts.
    std::vector<float> t;
    quad(t, -1000, -1000, 1000, 1000, 0);
    std::vector<uint32_t> one(t.size() / 9, 0), two = one;
    quad(t, 50, -1000, 1000, 1000, -20);
    wall_x(t, 50, -1000, 1000, -20, 0);
    one.resize(t.size() / 9, 1);
    two.resize(t.size() / 9, 1);
    wall_x(t, 50, 28, 1000, -200, 0);
    wall_x(t, 50, -1000, -28, -200, 0);
    one.resize(t.size() / 9, 1);
    two.resize(t.size() / 9, 2);
    for (const auto& things : {one, two}) {
        const auto idx = CollisionIndex::from_triangles(t, {}, things);
        Walk k(idx);
        CHECK(k.stand(0, 0));
        k.go(ahead(1, 0), 1.0f);
        CHECK_EQ(k.at[0] > 100, things == two);
        k.w.jump();
        k.go(ahead(1, 0), 1.0f);
        CHECK(k.at[0] > 100);
    }
}

CM_TEST(walk, a_moment_over_an_edge_it_can_still_jump) {
    std::vector<float> t;
    quad(t, -1000, -1000, 0, 1000, -500);
    quad(t, -1000, -1000, 2000, 1000, 0);
    const auto idx = CollisionIndex::from_triangles(t, {});
    for (const int late : {2, 7}) {
        Walk k(idx);
        CHECK(k.stand(-10, 0));
        const float dt = static_cast<float>(kFootStep);
        while (k.w.grounded()) k.go(ahead(1, 0), dt, dt);
        CHECK(k.at[0] > 0);
        for (int i = 1; i < late; ++i) k.go(ahead(1, 0), dt, dt);
        k.w.jump();
        k.go(ahead(1, 0), dt, dt);
        CHECK_EQ(k.w.mover().speed[2] > 0, late == 2);
    }
}

CM_TEST(walk, walker_blocked_by_high_step) {
    std::vector<float> t;
    quad(t, -1000, -1000, 1000, 1000, 0);
    quad(t, 50, -1000, 1000, 1000, -40);
    wall_x(t, 50, -1000, 1000, -40, 0);
    const auto idx = CollisionIndex::from_triangles(t, {});
    Walk k(idx);
    CHECK(k.stand(0, 0));
    k.go(ahead(1, 0), 1.0f);
    CHECK_NEAR(k.at[0], 50 - kAway, 0.02f);
    // A jump of 56 inches gets it up there.
    k.w.jump();
    k.go(ahead(1, 0), 1.0f);
    CHECK(k.at[0] > 60);
    CHECK_NEAR(k.at[2], -40.0f - kGap, 0.02f);
}

CM_TEST(walk, walker_climbs_50_degrees_and_slides_down_what_is_steeper) {
    for (const float degrees : {20.0f, 49.0f}) {
        const auto idx = slope(degrees);
        Walk k(idx);
        CHECK(k.stand(-50, 0));
        k.go(ahead(1, 0), 2.0f);
        CHECK(k.w.grounded());
        const float x = k.at[0], z = k.at[2];
        // The round bottom touches beside the feet, so they hang over the slope.
        CHECK_NEAR(z, 24 - kAway / std::cos(degrees * 0.017453293f) - x * std::tan(degrees * 0.017453293f), 0.1f);
        k.go(ahead(1, 0), 1.0f);   // as far along the ground as on level ground
        CHECK_NEAR(std::hypot(k.at[0] - x, k.at[2] - z), 294.0f, 2.0f);
        const float rest = k.at[0];
        k.go({}, 2.0f);            // and it stands there
        CHECK(k.at[0] - rest < 35.0f);   // about 22 to stop, 12 the picture is behind
        CHECK(k.w.grounded());
        CHECK_NEAR(k.w.mover().speed[0], 0.0f, 0.01f);
    }
    const auto idx = slope(55.0f);
    Walk up(idx);
    CHECK(up.stand(-100, 0));
    up.go(ahead(1, 0), 3.0f);
    CHECK(up.at[0] < 30.0f);
    CHECK(up.at[2] > 0.0f - 45.0f);
    Walk down(idx);
    CHECK(down.stand(1000, 0));
    CHECK_FALSE(down.w.grounded());
    const float x = down.at[0], z = down.at[2];
    // It falls along the slope. No key is down, so the rule of the air holds it back on the way ahead.
    down.go({}, 1.0f);
    CHECK(down.at[0] < x - 30.0f);
    CHECK(down.at[2] > z + 50.0f);
    CHECK_FALSE(down.w.grounded());
    const float slow = x - down.at[0], from = down.at[0];
    down.go(ahead(-1, 0), 1.0f);   // a key down the slope helps
    CHECK(from - down.at[0] > 2 * slow);
    down.go(ahead(-1, 0), 4.0f);
    CHECK(down.w.grounded());
    CHECK_NEAR(down.at[2], -kGap, 0.02f);
}

CM_TEST(walk, seams_in_a_steep_slope_carry_nobody) {
    // The same slope of 60 degrees as many small triangles: each seam is a rim, none is an edge.
    std::vector<float> t;
    const float rise = std::tan(60 * 0.017453293f);
    for (int i = 0; i < 100; ++i)
        for (int j = -5; j < 5; ++j) {
            const float x = i * 20.0f, X = x + 20, y = j * 20.0f, Y = y + 20, z = -x * rise, Z = -X * rise;
            const float v[] = {x, y, z, X, y, Z, X, Y, Z, x, y, z, X, Y, Z, x, Y, z};
            t.insert(t.end(), v, v + 18);
        }
    quad(t, -2000, -2000, 0, 2000, 0);
    const auto idx = CollisionIndex::from_triangles(t, {});
    Walk k(idx);
    const float from[3] = {1000, 3, 0};
    CHECK(k.w.stand(from));
    float before = 1000;
    for (int i = 0; i < 100; ++i) {
        k.go({}, 0.1f, 0.1f);
        if (k.at[0] < 60) break;
        CHECK_FALSE(k.last.grounded);
        if (i > 3) CHECK(before - k.at[0] > 3.0f);
        before = k.at[0];
    }
    CHECK(k.at[0] < 700);
}

CM_TEST(walk, walker_falls_off_ledge_and_lands) {
    std::vector<float> t;
    quad(t, -1000, -1000, 0, 1000, -500);
    quad(t, 0, -1000, 1000, 1000, 0);
    const auto idx = CollisionIndex::from_triangles(t, {});
    Walk k(idx);
    CHECK(k.stand(-10, 0));
    CHECK_NEAR(k.at[2], -500.0f - kGap, 0.02f);
    bool airborne = false;
    for (int i = 0; i < 120; ++i) {
        k.go(ahead(1, 0), kDt);
        airborne = airborne || !k.last.grounded;
    }
    CHECK(airborne);
    CHECK(k.w.grounded());
    CHECK_NEAR(k.at[2], -kGap, 0.02f);
}

CM_TEST(walk, jump_rises_then_lands_no_double_jump) {
    const auto idx = flat_floor();
    Walk k(idx);
    CHECK(k.stand(0, 0));
    k.w.jump();
    k.go({}, 0.1f);
    CHECK(k.w.mover().speed[2] > 0);
    CHECK(k.at[2] < 0.0f);
    float peak = 0;
    for (int i = 0; i < 240 && !k.w.grounded(); ++i) {
        k.w.jump();   // mid-air requests must be ignored
        k.go({}, kDt);
        peak = std::max(peak, -k.at[2]);
    }
    CHECK_NEAR(peak - kGap, 56.0f, 1.5f);
    k.go({}, 1.0f);
    CHECK(k.w.grounded());
    CHECK_NEAR(k.at[2], -kGap, 0.02f);
}

CM_TEST(walk, the_same_way_at_30_60_and_144_pictures_a_second) {
    // A run, a jump off a ledge, a fall and a slide along a wall.
    std::vector<float> t;
    quad(t, -1000, -1000, 200, 1000, -200);
    quad(t, 200, -1000, 3000, 1000, 0);
    wall_x(t, 900, -1000, 1000, -400, 0);
    const auto idx = CollisionIndex::from_triangles(t, {});
    float first[3] = {0, 0, 0};
    for (const int fps : {30, 60, 144}) {
        Walk k(idx);
        CHECK(k.stand(0, 0));
        const float dt = 1.0f / static_cast<float>(fps);
        k.go(ahead(1, 0.2f), 0.5f, dt);
        k.w.jump();
        k.go(ahead(1, 0.2f), 3.5f, dt);
        if (fps == 30) std::copy(k.at, k.at + 3, first);
        for (int a = 0; a < 3; ++a) CHECK_NEAR(k.at[a], first[a], 0.1f);
        CHECK_NEAR(k.at[0], 900 - kAway, 0.1f);
        CHECK_NEAR(k.at[2], -kGap, 0.02f);
    }
}

CM_TEST(walk, fall_safety_returns_to_safe_ground) {
    std::vector<float> t;
    quad(t, -100, -100, 100, 100, 0);
    const auto idx = CollisionIndex::from_triangles(t, {});
    Walk k(idx);
    CHECK(k.stand(0, 0));
    bool recovered = false;
    for (int i = 0; i < 300 && !recovered; ++i) {
        k.go(ahead(1, 0), kDt);
        recovered = k.last.recovered;
    }
    CHECK(recovered);
    CHECK_FALSE(k.last.gaveUp);
    CHECK(k.last.grounded);
    CHECK(k.at[0] > 100 && k.at[0] < 100 + kAway * 0.767f);
    CHECK(k.at[2] < 24 * 0.36f);   // on its round bottom, over the edge
}

CM_TEST(walk, a_long_fall_onto_ground_is_never_cut_short) {
    const auto idx = flat_floor();
    Walk k(idx);
    k.hang(-9000);
    float fastest = 0;
    float landed = 0;
    bool put_back = false, too_low = false;
    for (int i = 0; i < 150; ++i) {
        const float before = k.at[2];
        k.go({}, 0.1f, 0.1f);
        fastest = std::max(fastest, (k.at[2] - before) / 0.1f);
        landed = std::max(landed, k.last.landed);
        put_back = put_back || k.last.recovered || k.last.gaveUp;
        too_low = too_low || k.at[2] > 0.0f + 0.01f;
    }
    CHECK_NEAR(fastest, 1024.0f, 2.0f);
    CHECK_NEAR(landed, 1024.0f, 0.1f);
    CHECK_FALSE(put_back);
    CHECK_FALSE(too_low);
    CHECK(k.w.grounded());
    CHECK_NEAR(k.at[2], -kGap, 0.02f);
}

CM_TEST(walk, walker_no_geometry_never_grounded_and_reports) {
    const auto idx = CollisionIndex::from_triangles({}, {});
    Walk k(idx);
    CHECK_FALSE(k.stand(0, 0));
    bool gaveUp = false;
    for (int i = 0; i < 300; ++i) {
        k.go({}, kDt);
        CHECK_FALSE(k.last.grounded);
        gaveUp = gaveUp || k.last.gaveUp;
    }
    CHECK(gaveUp);
}

CM_TEST(walk, stand_from_below_finds_top_surface) {
    std::vector<float> t;
    quad(t, -100, -100, 100, 100, 0);
    quad(t, -100, -100, 100, 100, -300);
    const auto idx = CollisionIndex::from_triangles(t, {});
    Walk k(idx);
    CHECK(k.stand(0, 0, 500));
    CHECK_NEAR(k.at[2], -300.0f - kGap, 0.02f);
}

CM_TEST(walk, a_long_stop_is_no_long_step) {
    const auto idx = flat_floor();
    Walk a(idx), b(idx);
    a.hang(-2000);
    b.hang(-2000);
    a.go({}, 5.0f, 5.0f);
    b.go({}, 0.25f, 0.25f);
    for (int k = 0; k < 3; ++k) CHECK_NEAR(a.at[k], b.at[k], 1e-3f);
}

CM_TEST(walk, low_ceiling_is_not_ground_and_stops_a_jump) {
    std::vector<float> t;
    quad(t, -1000, -1000, 1000, 1000, 0);
    quad(t, -1000, -1000, 1000, 1000, -92);
    const auto idx = CollisionIndex::from_triangles(t, {});
    Walk k(idx);
    k.hang(0.0f);
    k.go({}, 0.5f);
    CHECK(k.w.grounded());
    CHECK_NEAR(k.at[2], -kGap, 0.02f);
    k.w.jump();
    float peak = 0;
    for (int i = 0; i < 60; ++i) {
        k.go({}, kDt);
        peak = std::max(peak, -k.at[2]);
    }
    CHECK_NEAR(peak, 92.0f - 70.0f - kGap, 0.2f);
    CHECK(k.w.grounded());
}

#include "castlemist/world/terrain.h"

// R13-2: the map window draws a chunk with terrain_grid_indices and walks and picks on CollisionIndex; both
// ask terrain_tile_is_hole, so a hole tile is in neither and the tile beside it in both. A walker steps off
// solid ground into the hole and falls; the control walk over the neighbouring tiles stays grounded.
CM_TEST(walk, map_window_draw_and_walk_agree_on_holes) {
    WorldScene scene;
    TerrainChunk c;
    c.samples = 4;   // 3 x 3 tiles of 100 units, row 0 north
    c.rect[0] = 0; c.rect[1] = 0; c.rect[2] = 300; c.rect[3] = 300;
    c.heights.assign(16, 5.0f);
    c.holes = {0, 0, 0,
               0, 1, 0,
               0, 0, 0};   // the middle tile
    scene.terrain.present = true;
    scene.terrain.chunksX = scene.terrain.chunksY = 1;
    scene.terrain.chunks.push_back(c);
    const auto idx = CollisionIndex::build(scene, true);
    const std::vector<uint32_t> draw = terrain_grid_indices(c);
    CHECK_EQ(draw.size() / 3, idx.triangle_count(kHitTerrain));
    CHECK_EQ(draw.size() / 3, size_t(16));
    const int n = c.samples;
    for (int j = 0; j < 3; ++j)
        for (int i = 0; i < 3; ++i) {
            const uint32_t a = uint32_t(j * n + i);
            bool drawn = false;
            for (size_t k = 0; k + 2 < draw.size(); k += 3)
                drawn = drawn || (draw[k] == a && draw[k + 1] == a + uint32_t(n) && draw[k + 2] == a + 1);
            const float o[3] = {50.0f + 100.0f * float(i), 250.0f - 100.0f * float(j), -100};
            const auto hit = idx.raycast(o, kDown, 1000, kHitTerrain);
            CHECK_EQ(drawn, hit.has_value());
            CHECK_EQ(drawn, !terrain_tile_is_hole(c, i, j));
            if (hit) CHECK_NEAR(hit->point[2], 5.0f, 1e-3f);
        }

    {   // control: west tile to north-west tile, solid all the way
        Walk k(idx);
        CHECK(k.stand(50, 150, -200));
        k.go(ahead(0, 1), 0.4f);
        k.go({}, 0.3f);
        CHECK(k.last.grounded);
        CHECK(k.at[1] > 230.0f);
        CHECK_NEAR(k.at[2], 5.0f - kGap, 0.02f);
    }
    {   // west tile into the hole: no ground under the walker there
        Walk k(idx);
        CHECK(k.stand(50, 150, -200));
        k.go(ahead(1, 0), 0.5f);
        CHECK(!k.last.grounded);
        CHECK(k.at[2] > 5.0f + 1.0f);
        CHECK(!k.stand(150, 150, -200));
    }
}

// The client leaves out whole chunks (chunkFlags & 6: not drawn, no terrain collider). build_terrain
// cuts the flagged chunk and nothing of its neighbour: the kept chunk's tiles are drawn and solid right up to
// the shared edge, the cut chunk's first tile past it is neither, and props (not terrain) are the floor there.
CM_TEST(walk, cut_chunk_stops_at_its_edge) {
    castlemist::model::Extractor::MapTerrain t;
    t.present = true;
    t.dimX = 8;
    t.dimY = 4;
    t.vertsPerChunkSide = 4;
    t.heights.assign(2 * 7 * 7, 5.0f);
    t.rect[0] = 0; t.rect[1] = 0; t.rect[2] = 800; t.rect[3] = 400;   // two chunks of 4 x 4 tiles of 100 units
    t.hasRect = true;
    t.tileFlags.assign(2, 0xAAAAAAAAu);   // every tile code 2: surfaces, they cut nothing
    t.chunkFlags = {1, 7};                // west chunk kept, east chunk left out
    WorldScene scene;
    std::vector<std::string> warnings;
    scene.terrain = build_terrain(t, warnings);
    CHECK(warnings.empty());
    CHECK_EQ(scene.terrain.chunks.size(), size_t(2));
    const auto idx = CollisionIndex::build(scene, true);
    CHECK_EQ(terrain_grid_indices(scene.terrain.chunks[0]).size() / 3, size_t(32));
    CHECK_EQ(terrain_grid_indices(scene.terrain.chunks[1]).size() / 3, size_t(0));
    CHECK_EQ(idx.triangle_count(kHitTerrain), size_t(32));
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 8; ++i) {
            const float o[3] = {50.0f + 100.0f * float(i), 350.0f - 100.0f * float(j), -100};
            const auto hit = idx.raycast(o, kDown, 1000, kHitTerrain);
            CHECK_EQ(hit.has_value(), i < 4);
            CHECK_EQ(terrain_tile_is_hole(scene.terrain.chunks[size_t(i / 4)], i % 4, j), i >= 4);
        }
    // Just inside the kept chunk's east edge there is ground; just past it there is none.
    const float inside[3] = {399.0f, 150.0f, -100}, outside[3] = {401.0f, 150.0f, -100};
    CHECK(idx.raycast(inside, kDown, 1000, kHitTerrain).has_value());
    CHECK(!idx.raycast(outside, kDown, 1000, kHitTerrain).has_value());
    Walk k(idx);
    CHECK(k.stand(350, 150, -200));
    CHECK(!k.stand(450, 150, -200));
}
