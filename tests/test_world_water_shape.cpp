/// @file
/// @brief The shapes of rivers and extra water surfaces (castlemist/world/water_shape.h) on made-up lines and outlines.

#include "test_framework.h"

#include "castlemist/world/water_shape.h"
#include "castlemist/world/world_scene.h"

#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

using namespace castlemist::world;

#define NEED(x) do { CHECK(x); if (!(x)) return; } while (0)

namespace {

using Property = castlemist::model::Extractor::MapRivers::Property;

Property number(uint32_t key, float v) {
    Property p;
    p.type = key;
    uint32_t bits;
    std::memcpy(&bits, &v, sizeof bits);
    p.val = bits;
    return p;
}
Property whole(uint32_t key, uint64_t v) { return {key, v, 0}; }
Property file(uint32_t key, uint32_t id) { return {key, 0, id}; }

constexpr uint32_t kKind = 3024587102, kMaterial = 1513445702, kList = 3606461710, kConst = 1217373924,
                   kPlace = 3015437252, kStep = 2473653175, kTint = 3549653987, kFlow0Y = 906397571;
constexpr uint32_t kWidth = 3491751234, kSpeed = 3852563619, kEdge = 3561224804, kRoll = 2214885419, kPicture = 1961373807,
                   kDepthMax = 1775279542;

/// A straight river to the north, 1,000 units a reach, 200 wide.
River straight(size_t points = 4) {
    River r;
    for (size_t i = 0; i < points; ++i) {
        r.points.insert(r.points.end(), {0, 1000.0f * static_cast<float>(i), -50});
        if (i) r.reaches.push_back({number(kWidth, 200)});
    }
    return r;
}

/// One chunk of flat ground at height @p z under the river.
Terrain flat_ground(float z) {
    Terrain t;
    t.present = true;
    t.chunksX = t.chunksY = 1;
    TerrainChunk c;
    c.rect[0] = -5000, c.rect[1] = -5000, c.rect[2] = 5000, c.rect[3] = 5000;
    c.samples = 3;
    c.heights.assign(9, z);
    t.chunks.push_back(c);
    return t;
}

double area_of(const std::vector<float>& xy, const std::vector<uint32_t>& ix) {
    double a = 0;
    for (size_t i = 0; i + 2 < ix.size(); i += 3) {
        const float *p = &xy[2 * ix[i]], *q = &xy[2 * ix[i + 1]], *r = &xy[2 * ix[i + 2]];
        a += std::fabs((q[0] - p[0]) * (r[1] - p[1]) - (q[1] - p[1]) * (r[0] - p[0])) * 0.5;
    }
    return a;
}

}  // namespace

// Width, height, course, the way of the flow and the texture along it.
CM_TEST(water_shape, a_straight_river) {
    const RiverShape s = river_shape(straight(), nullptr);
    NEED(s.ok());
    CHECK_EQ(s.reaches.size(), size_t(3));
    const RiverReachShape& r = s.reaches[0];
    CHECK_EQ(r.vertices.size(), size_t(15 * 10));   // 1000 / 64 = 15 steps
    CHECK_EQ(r.indices.size(), size_t(15 * 24));
    CHECK_NEAR(r.lo[0], -100, 0.1);
    CHECK_NEAR(r.hi[0], 100, 0.1);
    CHECK_NEAR(r.hi[1], 1000, 0.5);
    float last = -1;
    for (const RiverVertex& v : r.vertices) {
        CHECK_NEAR(v.pos[2], -50, 0.01);
        CHECK_NEAR(v.normal[2], -1, 0.001);   // up is -Z
        CHECK_NEAR(v.flow[1], 1, 0.001);
        CHECK_NEAR(v.side[0], -1, 0.001);     // left of the way north is west
        CHECK_NEAR(v.uv[0], v.pos[0] / -512, 0.001);
        CHECK_NEAR(v.uv[1], v.pos[1] / 512, 0.01);
        last = std::max(last, v.uv[1]);
    }
    CHECK_NEAR(s.reaches[1].vertices[0].uv[1], last, 0.001);   // the texture runs on into the next reach
    CHECK(s.reaches[2].vertices.back().uv[1] > s.reaches[1].vertices.back().uv[1]);
}

// The course goes through every point, and the banks meet from reach to reach.
CM_TEST(water_shape, a_bend_has_no_gap) {
    River r = straight();
    r.points = {0, 0, 0, 1000, 0, -20, 1000, 1000, -40, 2000, 1500, -300, 2500, 1500, -300};
    r.reaches = {{number(kWidth, 100)}, {number(kWidth, 300)}, {number(kWidth, 50)}, {number(kWidth, 80)}};
    const RiverShape s = river_shape(r, nullptr);
    NEED(s.ok());
    for (size_t k = 0; k < s.reaches.size(); ++k) {
        const auto& v = s.reaches[k].vertices;
        for (int c = 0; c < 3; ++c) CHECK_NEAR(v[4].pos[c], r.points[3 * k + static_cast<size_t>(c)], 0.05);   // the middle
        const float w = std::hypot(v[0].pos[0] - v[8].pos[0], v[0].pos[1] - v[8].pos[1], v[0].pos[2] - v[8].pos[2]);
        CHECK_NEAR(w, r.reaches[k][0].type == kWidth ? s.reaches[k].width : 0, 0.05);
        if (k == 0) continue;
        const auto& e = s.reaches[k - 1].vertices;
        for (int j = 0; j < 5; ++j)
            for (int c = 0; c < 3; ++c) CHECK_NEAR(e[e.size() - 9 + 2 * static_cast<size_t>(j)].pos[c], v[2 * static_cast<size_t>(j)].pos[c], 0.05);
    }
}

// Twice the speed pulls the texture to twice its length, and a speed below 0 turns it round.
CM_TEST(water_shape, speed_stretches_the_texture) {
    River r = straight();
    for (auto& b : r.reaches) b.push_back(number(kSpeed, 2));
    const RiverShape fast = river_shape(r, nullptr);
    for (auto& b : r.reaches) b.back() = number(kSpeed, -1);
    const RiverShape back = river_shape(r, nullptr);
    NEED(fast.ok());
    NEED(back.ok());
    CHECK_NEAR(fast.reaches[2].vertices.back().uv[1], 3000.0 / 512 / 2, 0.02);
    CHECK_NEAR(back.reaches[2].vertices.back().uv[1], -3000.0 / 512, 0.02);
}

// A reach on its side stands up: a waterfall.
CM_TEST(water_shape, a_roll_of_90_stands_up) {
    River r = straight();
    for (auto& b : r.reaches) b.push_back(number(kRoll, 90));
    const RiverShape s = river_shape(r, nullptr);
    NEED(s.ok());
    CHECK_NEAR(s.reaches[0].hi[2] - s.reaches[0].lo[2], 200, 0.1);
    CHECK_NEAR(s.reaches[0].hi[0] - s.reaches[0].lo[0], 0, 0.1);
}

// Without a picture the ground tells the depth; the outer rows are always clear.
CM_TEST(water_shape, the_ground_gives_the_depth) {
    const Terrain deep = flat_ground(0), shallow = flat_ground(-42), dry = flat_ground(-60);   // the water is at -50
    const River r = straight();
    auto middle = [&](const Terrain& t) { return river_shape(r, &t).reaches[0].vertices[4].alpha; };
    CHECK_EQ(int(middle(deep)), 255);
    CHECK_EQ(int(middle(shallow)), 127);   // 8 of 16 units
    CHECK_EQ(int(middle(dry)), 0);
    const RiverShape s = river_shape(r, &deep);
    CHECK_EQ(int(s.reaches[0].vertices[0].alpha), 0);
    CHECK_EQ(int(s.reaches[0].vertices[9].alpha), 0);
    CHECK_EQ(int(river_shape(r, nullptr).reaches[0].vertices[4].alpha), 255);
}

// With a picture the depth comes from there: the ribbon stays full and carries the edge depth.
CM_TEST(water_shape, a_picture_gives_the_depth) {
    River r = straight();
    r.reaches[1] = {number(kWidth, 200), number(kEdge, 40), file(kPicture, 1234), number(kDepthMax, 80)};
    const Terrain dry = flat_ground(-60);
    const RiverShape s = river_shape(r, &dry);
    NEED(s.ok());
    CHECK_EQ(s.reaches[0].depthPicture, 0u);
    CHECK_EQ(s.reaches[1].depthPicture, 1234u);
    CHECK_EQ(s.reaches[1].depthMax, 80.0f);
    CHECK_EQ(int(s.reaches[1].vertices[0].alpha), 255);
    CHECK_EQ(int(s.reaches[1].vertices[0].edge), 40);
    CHECK_EQ(int(s.reaches[1].vertices.back().edge), 16);   // toward the next reach's
}

CM_TEST(water_shape, broken_rivers_give_a_reason) {
    CHECK_EQ(river_shape(River{}, nullptr).problem, std::string("fewer than 3 points"));
    CHECK_EQ(river_shape(straight(2), nullptr).problem, std::string("fewer than 3 points"));
    River r = straight();
    r.points[4] = std::numeric_limits<float>::quiet_NaN();
    CHECK(!river_shape(r, nullptr).ok());
    CHECK(!river_shape(r, nullptr).problem.empty());
    r = straight();
    r.points[4] = 3e38f;
    CHECK(!river_shape(r, nullptr).ok());
    r = straight();
    r.reaches.resize(1);   // fewer bags than reaches: the game's own numbers
    r.properties = {number(kStep, 0), number(kStep, std::numeric_limits<float>::infinity())};
    r.reaches[0] = {number(kSpeed, 0), number(kWidth, std::numeric_limits<float>::quiet_NaN())};
    const RiverShape s = river_shape(r, nullptr);
    CHECK(s.ok());
    CHECK_EQ(s.reaches[1].width, 100.0f);
    r.points = {5, 5, 5, 5, 5, 5, 5, 5, 5};   // all in one place
    const RiverShape p = river_shape(r, nullptr);
    CHECK(p.ok() || !p.problem.empty());
}

// Where the textures come from, by kind.
CM_TEST(water_shape, textures_by_kind) {
    River r;
    RiverLook k = river_look(r);
    CHECK_EQ(k.materialFileId, 980466u);
    CHECK((k.textures == std::vector<uint32_t>{187580, 194237, 980467, 0}));
    CHECK_EQ(k.picturePlace, 3);
    CHECK(k.style == RiverStyle::Colour);
    r.properties = {whole(kKind, 1), whole(kTint, 0xFF804020), number(kFlow0Y, -0.5f)};
    k = river_look(r);
    CHECK((k.textures == std::vector<uint32_t>{187580, 194237, 0}));
    CHECK_EQ(k.picturePlace, 2);
    CHECK_NEAR(k.tint[0], 128.0 / 255, 0.001);
    CHECK_NEAR(k.tint[2], 32.0 / 255, 0.001);
    CHECK_EQ(k.scroll[0][1], -0.5f);

    // Kind 3: the list, a value of five entries, and the place of the picture counted from 1.
    r.properties = {whole(kKind, 3), file(kMaterial, 1261910), file(kList, 11), file(kList, 12), file(kList, 13), whole(kPlace, 3),
                    whole(kConst, 0x8D4336DF), number(0, 0.1f), number(0, 0.2f), number(0, 0.3f), number(0, 0.4f)};
    k = river_look(r);
    CHECK((k.textures == std::vector<uint32_t>{11, 12, 13}));
    CHECK_EQ(k.picturePlace, 2);
    CHECK(!k.listGuessed);
    NEED(k.constant("dpthcol") != nullptr);
    CHECK_EQ(k.constant("dpthcol")[2], 0.3f);
    CHECK(k.style == RiverStyle::Glass);
    r.properties[5] = whole(kPlace, 0xFFFFFFFF);
    CHECK_EQ(river_look(r).picturePlace, -1);
    // Kind 2 with a material that wants a list has one: it is taken, and says it is a guess.
    r.properties[0] = whole(kKind, 2);
    CHECK(river_look(r).listGuessed);
    CHECK_EQ(river_look(r).textures.size(), size_t(3));
    r.properties[1] = file(kMaterial, 980466);
    CHECK(!river_look(r).ownList);
}

CM_TEST(water_shape, outlines_become_triangles) {
    const std::vector<float> square = {0, 0, 10, 0, 10, 10, 0, 10}, turned = {0, 10, 10, 10, 10, 0, 0, 0};
    CHECK_NEAR(area_of(square, outline_triangles(square)), 100, 1e-6);
    CHECK_NEAR(area_of(turned, outline_triangles(turned)), 100, 1e-6);
    const std::vector<float> corner = {0, 0, 20, 0, 20, 10, 10, 10, 10, 20, 0, 20};   // an L: one corner points in
    CHECK_EQ(outline_triangles(corner).size(), size_t(12));
    CHECK_NEAR(area_of(corner, outline_triangles(corner)), 300, 1e-6);
    const std::vector<float> closed = {0, 0, 10, 0, 10, 10, 10, 10, 0, 10, 0, 0};   // doubled points
    CHECK_NEAR(area_of(closed, outline_triangles(closed)), 100, 1e-6);
    CHECK(outline_triangles({}).empty());
    CHECK(outline_triangles({0, 0, 1, 1}).empty());
    CHECK(outline_triangles({0, 0, 1, 1, 2, 2}).empty());
    CHECK(outline_triangles({0, 0, 1, 0, std::numeric_limits<float>::quiet_NaN(), 1}).empty());
}

CM_TEST(water_shape, a_soft_edge_gets_a_fine_mesh) {
    const std::vector<float> xy = {0, 0, 1000, 0, 1000, 500, 0, 500};
    const WaterSurfaceShape hard = water_surface_shape(xy, -30, 1, 100), soft = water_surface_shape(xy, -30, 2, 100);
    NEED(hard.ok());
    NEED(soft.ok());
    CHECK(hard.mayMirror && !hard.softEdge && soft.softEdge && !soft.mayMirror);
    CHECK_EQ(hard.indices.size(), size_t(6));
    CHECK(soft.indices.size() > 100);
    CHECK_NEAR(area_of(soft.points, soft.indices), 500000, 1);
    for (size_t i = 0; i < soft.indices.size(); ++i) {
        const uint32_t a = soft.indices[i], b = soft.indices[i - i % 3 + (i + 1) % 3];
        CHECK(std::hypot(soft.points[2 * a] - soft.points[2 * b], soft.points[2 * a + 1] - soft.points[2 * b + 1]) <= 100.01f);
    }
    CHECK(!water_surface_shape({0, 0, 1, 1}, 0, 0, 100).ok());
    CHECK(!water_surface_shape(xy, std::numeric_limits<float>::infinity(), 0, 100).ok());
}

// The scene gets one shape for each river and surface it stores, and names what has none.
CM_TEST(water_shape, a_scene_names_what_has_no_shape) {
    WorldScene s;
    s.water.rivers = {straight(), straight(2)};
    s.water.surfaces.resize(2);
    s.water.surfaces[0].points = {0, 0, 10, 0, 10, 10};
    build_water_shapes(s);
    NEED(s.water.riverShapes.size() == 2);
    NEED(s.water.surfaceShapes.size() == 2);
    CHECK(s.water.riverShapes[0].ok() && !s.water.riverShapes[1].ok());
    CHECK(s.water.surfaceShapes[0].ok() && !s.water.surfaceShapes[1].ok());
    size_t named = 0;
    for (const std::string& w : s.warnings) named += w.find("fewer than 3 points") != std::string::npos ? 1 : 0;
    CHECK_EQ(named, size_t(2));
}
