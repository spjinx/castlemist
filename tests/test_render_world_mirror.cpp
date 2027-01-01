/// @file
/// @brief What shiny things on a map mirror: reading the pictures, which point counts, the mix of day and night and the
///        slow change over (src/render/world_mirror.h). No device; test_render_world_game.cpp draws one.

#include "mirror_fixture.h"
#include "test_framework.h"

#include "world_mirror.h"

#include <string>
#include <vector>

using namespace castlemist::render;
using castlemist::test::mirror_file;
using Extractor = castlemist::model::Extractor;
using Sample = Extractor::MapCubeMaps::Sample;

namespace {

Sample point(float x, float y, float z = 0, uint64_t zone = 0) {
    Sample s;
    s.position[0] = x, s.position[1] = y, s.position[2] = z;
    s.dayDefault = 1, s.nightDefault = 2;
    s.envId = zone;
    return s;
}

/// A ball of 1,000 units around (x, 0, 0) that fades out over 1,000 more.
Extractor::MapEnvZone zone(uint64_t guid, float x) {
    Extractor::MapEnvZone z;
    z.guid = guid;
    Extractor::MapEnvZone::ShapeInfo s;
    s.center[0] = x;
    s.fadeInner = 1000, s.fadeOuter = 2000;
    z.shapeInfo = {s};
    z.shapes.resize(1);
    return z;
}

/// The red of side @p f, size @p level of @p p.
int red(const MirrorPicture& p, size_t f, int level) { return p.at(f * (kMirrorBytes / 6) + mirror_level_offset(level) + 2); }

} // namespace

CM_TEST(world_mirror, reads_the_sides_and_sizes) {
    std::string why;
    const MirrorPicture p = read_mirror_picture(mirror_file({{{100, 0, 0}, {110, 0, 0}, {120, 0, 0}, {130, 0, 0}, {140, 0, 0}, {150, 0, 0}}}, 64, 4, 1), why);
    CHECK_EQ(p.size(), size_t(130560));
    for (size_t f = 0; f < 6; ++f)
        for (int l = 0; l < kMirrorLevels; ++l) CHECK_EQ(red(p, f, l), 100 + 10 * static_cast<int>(f) - l);
}

CM_TEST(world_mirror, makes_the_small_sizes_a_file_lacks) {
    std::string why;
    std::vector<uint8_t> file = mirror_file({{{100, 0, 0}, {110, 0, 0}, {120, 0, 0}, {130, 0, 0}, {140, 0, 0}, {150, 0, 0}}}, 64, 1);
    file[128 + 2] = 200;   // one brighter point: a quarter of it in the next size
    const MirrorPicture p = read_mirror_picture(file, why);
    CHECK_EQ(p.size(), size_t(130560));
    CHECK_EQ(red(p, 0, 0), 200);
    CHECK_EQ(red(p, 0, 1), 125);
    CHECK_EQ(red(p, 5, 3), 150);
}

CM_TEST(world_mirror, refuses_other_files) {
    std::string why;
    const std::vector<uint8_t> good = mirror_file(1, 2, 3);
    CHECK(read_mirror_picture({}, why).empty());
    CHECK(read_mirror_picture(std::vector<uint8_t>(200, 7), why).empty());
    std::vector<uint8_t> bad = good;
    bad.resize(bad.size() - 1);
    CHECK(read_mirror_picture(bad, why).empty());
    CHECK_EQ(why, std::string("cut short"));
    bad = good, bad[113] = 0;
    CHECK(read_mirror_picture(bad, why).empty());
    bad = good, bad[88] = 24;
    CHECK(read_mirror_picture(bad, why).empty());
    bad = mirror_file(std::array<std::array<uint8_t, 3>, 6>{}, 32, 4);
    CHECK(read_mirror_picture(bad, why).empty());
    CHECK_EQ(why, std::string("another size"));
}

CM_TEST(world_mirror, the_nearest_point_counts) {
    const std::vector<Sample> p = {point(0, 0), point(1000, 0), point(1000, 0, -3000)};
    const float a[3] = {400, 0, 0}, b[3] = {600, 0, 0}, up[3] = {600, 0, -2900};
    CHECK_EQ(mirror_point(p, a, 0), 0);
    CHECK_EQ(mirror_point(p, b, 0), 1);
    CHECK_EQ(mirror_point(p, up, 0), 2);   // the height counts too
}

CM_TEST(world_mirror, a_point_needs_a_day_and_a_night_picture) {
    std::vector<Sample> p = {point(0, 0), point(500, 0)};
    p[0].nightDefault = 0;
    const float at[3] = {0, 0, 0};
    CHECK_EQ(mirror_point(p, at, 0), 1);
    p[1].dayDefault = 0;
    CHECK_EQ(mirror_point(p, at, 0), -1);
    CHECK_EQ(mirror_point({}, at, 0), -1);
}

CM_TEST(world_mirror, far_from_every_point_all_count) {
    const std::vector<Sample> p = {point(90000, 0), point(70000, 0)};
    const float at[3] = {0, 0, 0};
    CHECK_EQ(mirror_point(p, at, 0), 1);
    // One in the squares around the camera: those farther away do not count, even when it cannot be used.
    std::vector<Sample> q = {point(70000, 0), point(15000, 0)};
    CHECK_EQ(mirror_point(q, at, 0), 1);
    q[1].dayDefault = 0;
    CHECK_EQ(mirror_point(q, at, 0), -1);
}

CM_TEST(world_mirror, a_zones_own_points_come_first_there_and_count_nowhere_else) {
    const std::vector<Sample> p = {point(0, 0), point(3000, 0, 0, 7), point(5000, 0, 0, 7), point(10, 0, 0, 8)};
    const float at[3] = {0, 0, 0}, other[3] = {4500, 0, 0};
    CHECK_EQ(mirror_point(p, at, 0), 0);
    CHECK_EQ(mirror_point(p, at, 7), 1);
    CHECK_EQ(mirror_point(p, other, 7), 2);
    CHECK_EQ(mirror_point(p, other, 0), 0);
}

CM_TEST(world_mirror, the_zone_that_counts_most_and_at_least_half) {
    Extractor::MapSky sky;
    sky.present = true;
    sky.zones = {zone(7, 0), zone(8, 1200)};
    const float in7[3] = {-500, 0, 0}, in8[3] = {1900, 0, 0}, edge[3] = {-1700, 0, 0};
    CHECK_EQ(mirror_zone(sky, in7), uint64_t(7));
    CHECK_EQ(mirror_zone(sky, in8), uint64_t(8));
    CHECK_EQ(mirror_zone(sky, edge), uint64_t(0));   // 0.3 of zone 7
}

CM_TEST(world_mirror, mixes_day_and_night_and_two_points) {
    std::string why;
    MirrorPair a{read_mirror_picture(mirror_file(200, 0, 0), why), read_mirror_picture(mirror_file(100, 0, 0), why)};
    MirrorPair b{read_mirror_picture(mirror_file(40, 0, 0), why), read_mirror_picture(mirror_file(0, 0, 0), why)};
    MirrorPicture m;
    mix_mirror(a, a, 0, 1, m);
    CHECK(m == a.day);
    mix_mirror(a, a, 0, 0, m);
    CHECK(m == a.night);
    mix_mirror(a, a, 0, 0.5f, m);
    CHECK_EQ(red(m, 0, 0), 150);
    CHECK_EQ(red(m, 5, 3), 150);
    CHECK_EQ(int(m[3]), 255);   // what all parts share stays
    mix_mirror(a, b, 1, 1, m);
    CHECK(m == a.day);
    mix_mirror(a, b, 0, 1, m);
    CHECK(m == b.day);
    mix_mirror(a, b, 0.25f, 0.5f, m);   // a quarter of 150, three quarters of 20
    CHECK_NEAR(red(m, 2, 1), 52, 1);

    // Every byte is the sum by hand, also where all four differ.
    for (size_t i = 0; i < kMirrorBytes; ++i) {
        a.day[i] = static_cast<uint8_t>(i * 7), a.night[i] = static_cast<uint8_t>(i * 13 + 5);
        b.day[i] = static_cast<uint8_t>(i * 31 + 9), b.night[i] = static_cast<uint8_t>(255 - i * 3);
    }
    mix_mirror(a, b, 0.3f, 0.8f, m);
    int off = 0;
    for (size_t i = 0; i < kMirrorBytes; ++i)
        off += std::abs(m[i] - (0.7f * (0.8f * b.day[i] + 0.2f * b.night[i]) + 0.3f * (0.8f * a.day[i] + 0.2f * a.night[i]))) > 1.01f;
    CHECK_EQ(off, 0);
    mix_mirror(a, b, 1e-6f, 1, m);   // too little to count
    CHECK(m == b.day);
}

CM_TEST(world_mirror, a_change_takes_ten_seconds_and_ends_before_the_next) {
    MirrorChange c;
    c.step(4, 0.1f);
    CHECK_EQ(c.from, 4);
    CHECK_EQ(c.to, -1);   // the first shows at once
    c.step(5, 0.1f);
    CHECK_EQ(c.to, 5);
    CHECK_NEAR(c.share(), 1.0f, 1e-6f);
    c.step(6, 4.0f);      // another point is nearer now
    CHECK_EQ(c.to, 5);
    CHECK_NEAR(c.share(), 0.6f, 1e-5f);
    c.step(6, 6.5f);
    CHECK_EQ(c.from, 5);
    CHECK_EQ(c.to, 6);
    c.step(6, 11.0f);
    CHECK_EQ(c.from, 6);
    CHECK_EQ(c.to, -1);
    CHECK_NEAR(c.share(), 0.0f, 0.0f);
}
