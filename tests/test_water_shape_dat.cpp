/// @file
/// @brief Every river and every extra water surface of the game (castlemist/world/water_shape.h): each gives a shape or
///        names why not. Needs Gw2.dat (GW2_TEST_DAT) and the struct template.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/native/gw2model.hpp"
#include "castlemist/world/load_world.h"
#include "castlemist/world/water_body.h"
#include "castlemist/world/water_shape.h"
#include "castlemist/world/world_scene.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>

namespace {

/// Every map with a river or an extra surface: file id, rivers, surfaces (all 289 maps read on 2026-12-30).
struct Wet { uint32_t map; size_t rivers, surfaces; };
constexpr Wet kWet[] = {
    {187611, 1, 0}, {188591, 1, 0}, {194288, 3, 0}, {195149, 1, 0}, {197249, 7, 0}, {197545, 1, 0},
    {275474, 5, 0}, {276252, 2, 0}, {278717, 12, 0}, {280025, 3, 0}, {281313, 12, 0},
    {284829, 2, 0}, {376916, 1, 0}, {622681, 1, 0}, {672138, 3, 0}, {736241, 1, 0}, {861815, 3, 0},
    {870987, 1, 0}, {969663, 12, 0}, {1018612, 12, 0}, {1151420, 7, 0}, {1256064, 2, 0},
    {1262310, 25, 0}, {1262460, 1, 0}, {1263739, 5, 0}, {1264291, 1, 0}, {1454070, 20, 0},
    {1472635, 2, 0}, {1473061, 1, 0}, {1498016, 1, 0}, {1498578, 6, 0}, {1605211, 13, 0},
    {1605344, 1, 0}, {1646520, 6, 0}, {1647236, 8, 0}, {1682493, 3, 0}, {1682763, 1, 0},
    {1735346, 8, 0}, {1794574, 8, 0}, {1833034, 18, 0}, {1833726, 2, 0}, {1839188, 8, 0},
    {1840103, 11, 0}, {1842533, 16, 0}, {1843274, 4, 0}, {1902235, 34, 0}, {1954984, 2, 0},
    {1956140, 2, 0}, {1957526, 2, 0}, {2004704, 6, 0}, {2005713, 2, 0}, {2044320, 11, 0},
    {2045250, 3, 0}, {2112733, 9, 0}, {2113077, 4, 0}, {2128880, 1, 0}, {2129692, 7, 0},
    {2146125, 4, 0}, {2146510, 1, 0}, {2175965, 4, 0}, {2187125, 1, 0}, {2203371, 1, 0},
    {2204239, 1, 0}, {2251232, 3, 0}, {2272807, 7, 0}, {2298865, 6, 0}, {2318029, 6, 0},
    {2333932, 1, 0}, {2366368, 12, 0}, {2368400, 3, 0}, {2369398, 1, 0}, {2414140, 1, 0},
    {2640407, 18, 0}, {2641850, 37, 0}, {2642769, 37, 0}, {2644196, 15, 0}, {2645519, 5, 0},
    {2646104, 5, 0}, {2647516, 13, 0}, {2648082, 3, 0}, {2649061, 1, 0}, {2689589, 18, 0},
    {2702043, 11, 0}, {2737234, 3, 0}, {3012212, 2, 0}, {3043972, 2, 0}, {3100195, 4, 0},
    {3100947, 0, 3}, {3134712, 0, 7}, {3135285, 0, 6}, {3135660, 0, 1}, {3194054, 3, 1},
    {3264516, 3, 5}, {3316196, 3, 6}, {3399578, 0, 1}, {3414888, 7, 8}, {3415804, 7, 2},
    {3559095, 1, 0}, {3598092, 4, 4}, {3635285, 1, 0}, {3638621, 1, 0}, {3718508, 0, 2},
    {3719751, 10, 18}, {3721199, 0, 12}, {3748908, 10, 18}, {3776288, 0, 4}, {3812396, 0, 43},
    {3813077, 0, 1}, {3839724, 0, 8}
};

}  // namespace

CM_TEST(water_shape_dat, every_river_and_surface) {
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !*path) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    Gw2Dat dat;
    load_dat_file(dat, path);
    size_t rivers = 0, surfaces = 0, riverMaps = 0, surfaceMaps = 0, vertices = 0, pictures = 0, falls = 0, guessed = 0, swim = 0, swimRivers = 0;
    std::map<std::string, size_t> why;
    std::map<uint32_t, size_t> kinds;
    for (const Wet& w : kWet) {
        const auto bytes = castlemist::test::gw2::row_bytes(dat, FIXTURE_ROW(dat, w.map, "mapc"));   // the extractor points into them
        castlemist::model::Extractor ex(bytes, *castlemist::tpl::get());
        castlemist::world::WorldScene s;
        castlemist::world::attach_water(ex, s);
        castlemist::world::build_water_shapes(s);
        CHECK_EQ(s.water.riverShapes.size(), w.rivers);
        CHECK_EQ(s.water.surfaceShapes.size(), w.surfaces);
        riverMaps += !s.water.riverShapes.empty();
        surfaceMaps += !s.water.surfaceShapes.empty();
        rivers += s.water.riverShapes.size();
        surfaces += s.water.surfaceShapes.size();
        // The water to swim in comes from another chunk (water_body.h). Does it lie where this is drawn?
        castlemist::world::WaterBody body;
        body.set(s.water);
        auto swims = [&](float x, float y, float z) {
            const float p[3] = {x, y, z + 8};
            return std::fabs(body.surface(p) - z) < 32;
        };
        for (const auto& r : s.water.riverShapes)
            if (r.ok()) {
                const float* p = r.reaches[r.reaches.size() / 2].vertices[4].pos;   // the middle of the stream
                swimRivers += swims(p[0], p[1], p[2]);
            }
        for (const auto& f : s.water.surfaceShapes)
            if (f.ok()) {
                float x = 0, y = 0;
                for (size_t k = 0; k < 3; ++k) x += f.points[2 * f.indices[k]] / 3, y += f.points[2 * f.indices[k] + 1] / 3;
                swim += swims(x, y, f.z);
            }
        for (const auto& r : s.water.riverShapes) {
            CHECK(r.ok() || !r.problem.empty());
            ++kinds[r.look.kind];
            guessed += r.look.listGuessed;
            if (!r.ok()) ++why["river: " + r.problem];
            for (const auto& k : r.reaches) {
                vertices += k.vertices.size();
                pictures += k.depthPicture != 0;
                falls += k.roll == 90;
            }
        }
        for (const auto& f : s.water.surfaceShapes) {
            CHECK(f.ok() || !f.problem.empty());
            if (!f.ok()) ++why["surface: " + f.problem];
            vertices += f.points.size() / 2;
        }
    }
    CHECK_EQ(rivers, size_t(621));
    CHECK_EQ(riverMaps, size_t(98));
    CHECK_EQ(surfaces, size_t(150));
    CHECK_EQ(surfaceMaps, size_t(19));
    CHECK((kinds == std::map<uint32_t, size_t>{{0, 161}, {1, 30}, {2, 253}, {3, 177}}));
    CHECK_EQ(pictures, size_t(1451));
    CHECK_EQ(swim, size_t(146));      // all but 4 are water to swim in too
    CHECK_EQ(swimRivers, size_t(5));   // hardly any river is
    CHECK_EQ(why["river: fewer than 3 points"], size_t(14));
    std::printf("    %zu vertices, %zu reaches with a picture, %zu that fall, %zu lists taken by guess\n", vertices, pictures, falls, guessed);
    std::printf("    to swim in: %zu surfaces, %zu rivers\n", swim, swimRivers);
    for (const auto& [reason, n] : why) std::printf("    %zu x %s\n", n, reason.c_str());
}
