/// @file
/// @brief Tests for the world map's tiles (world/world_paint.h) that need no archive: which ones a
///        view needs, in which order, and the filling of an outline.

#include "test_framework.h"

#include "castlemist/world/world_paint.h"

#include <cmath>
#include <set>
#include <vector>

namespace w = castlemist::world;
using castlemist::format::WorldRect;

CM_TEST(world_paint, the_pictures_and_the_size_for_a_zoom) {
    CHECK_EQ(w::world_picture_set(-1), 0);
    CHECK_EQ(w::world_picture_set(0.49), 0);
    CHECK_EQ(w::world_picture_set(0.5), 1);
    CHECK_EQ(w::world_picture_set(2.4), 2);
    CHECK_EQ(w::world_picture_set(7), 3);
    CHECK_EQ(w::world_tile_level(0.2), 0);
    CHECK_EQ(w::world_tile_level(1), 0);
    CHECK_EQ(w::world_tile_level(3), 1);
    CHECK_EQ(w::world_tile_level(20), 4);
    CHECK_EQ(w::world_tile_level(1e9), w::kWorldTopLevel);
    for (double s = 1; s < 200; s *= 1.07) {   // a tile's pixel is never much larger than the screen's, nor much smaller
        const double ratio = std::ldexp(1.0, w::world_tile_level(s)) / s;
        CHECK(ratio > 0.6 && ratio < 1.24);
    }
}

CM_TEST(world_paint, near_tiles_first_and_none_outside) {
    const WorldRect world{0, 0, 81920, 114688};
    const auto t = w::world_tiles_in(world, {1000, 1000, 2600, 1900}, 0, 0);
    CHECK_EQ(t.size(), size_t{5 * 3});   // 1..5 by 1..3
    CHECK(t[0].x == 3 && t[0].y == 2);
    std::set<w::WorldTile> each(t.begin(), t.end());
    CHECK_EQ(each.size(), t.size());
    WorldRect all = w::world_tile_rect(t[0]);
    for (const auto& x : t) {
        const WorldRect r = w::world_tile_rect(x);
        all = {std::min(all.x0, r.x0), std::min(all.y0, r.y0), std::max(all.x1, r.x1), std::max(all.y1, r.y1)};
    }
    CHECK(all.x0 <= 1000 && all.y0 <= 1000 && all.x1 >= 2600 && all.y1 >= 1900);
    CHECK(w::world_tiles_in(world, {-5000, 0, -10, 500}, 0, 0).empty());
    CHECK_EQ(w::world_tiles_in(world, {-5000, -5000, 200000, 200000}, 3, w::kWorldTopLevel).size(), size_t{1});
}

CM_TEST(world_paint, neighbours_of_an_outline_share_no_pixel) {
    std::vector<uint32_t> a(100, 0), b(100, 0);
    w::fill_outline({{1.2, 1}, {5.5, 1}, {5.5, 9}, {1.2, 9}}, 1, a.data(), 10, 10);
    w::fill_outline({{5.5, 1}, {20, 1}, {20, 9}, {5.5, 9}}, 1, b.data(), 10, 10);
    int in_a = 0, in_b = 0, both = 0;
    for (size_t i = 0; i < 100; ++i) in_a += a[i], in_b += b[i], both += a[i] && b[i];
    CHECK_EQ(both, 0);
    CHECK_EQ(in_a, 4 * 8);
    CHECK_EQ(in_a + in_b, 9 * 8);
}
