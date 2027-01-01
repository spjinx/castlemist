/// @file
/// @brief Tests for the kinds of ground (world/ground_kinds.h) and what the terrain is made of.

#include "test_framework.h"

#include "castlemist/world/collision.h"
#include "castlemist/world/ground_kinds.h"
#include "castlemist/world/terrain.h"
#include "castlemist/world/walk.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

using namespace castlemist::world;

namespace {

uint64_t token(const std::string& name) {
    uint64_t t = 0;
    for (size_t i = 0; i < name.size(); ++i) t |= static_cast<uint64_t>(name[i] - 'a' + 1) << (5 * i);
    return t;
}

/// Two hulls: a square of stone and ice, and one all of sliding ice. The first is placed twice as a prop and
/// once as a wall you can not see, the second once.
WorldScene scene() {
    WorldScene s;
    for (const char* n : {"stone", "ice", "icesliding", "newkind"}) {
        castlemist::model::Extractor::MapSurfaces::Attribute a;
        a.id = token(n);
        s.extras.surfaces.attributes.push_back(a);
    }
    CollisionMesh m;
    m.verts = {-100, -100, 0, 100, -100, 0, -100, 100, 0, 100, 100, 0};
    m.indices = {0, 1, 2, 1, 3, 2};
    m.surfaces = {0, 1};
    s.collision.meshes.push_back(m);
    m.surfaces = {2};
    s.collision.meshes.push_back(m);
    const auto put = [&](uint32_t mesh, const char* group, float z) {
        CollisionInstance i;
        i.mesh = mesh;
        i.group = group;
        i.world[0] = i.world[5] = i.world[10] = i.world[15] = 1;
        i.world[14] = z;
        s.collision.instances.push_back(i);
    };
    put(0, "prop", 0);
    put(0, "zone", 50);
    put(0, "obs", -50);
    put(1, "prop", 100);
    return s;
}

} // namespace

CM_TEST(ground_kinds, a_map_lists_its_own_kinds_and_counts_them) {
    const WorldScene s = scene();
    const GroundTable t = ground_table(s);
    CHECK_EQ(t.kinds.size(), size_t(5));   // the four, and "none"
    CHECK_EQ(t.kinds[0].code, std::string("icesliding"));   // what stands out comes first
    CHECK(t.kinds[0].stands_out && !t.kinds[1].stands_out);
    CHECK_EQ(t.kinds[t.of(0)].name, std::string("Stone"));
    CHECK_EQ(t.kinds[t.of(3)].name, std::string("Newkind"));   // not known: its own name
    CHECK_EQ(t.kinds[t.of(kNoSurface)].code, std::string("none"));
    CHECK_EQ(t.of(77), t.none);

    std::vector<uint64_t> n = count_ground(s, t);
    CHECK_EQ(n[t.of(0)], uint64_t(2));   // the wall does not count
    CHECK_EQ(n[t.of(1)], uint64_t(2));
    CHECK_EQ(n[t.of(2)], uint64_t(2));
    CHECK_EQ(n[t.none], uint64_t(0));
    const std::vector<uint8_t> away = {1, 0, 0, 0};
    n = count_ground(s, t, &away);
    CHECK_EQ(n[t.of(0)], uint64_t(1));

    CHECK_EQ(count_unseen_walls(s).walls, 1u);
    CHECK_EQ(count_unseen_walls(s).triangles, uint64_t(2));
    CHECK_EQ(count_unseen_walls(WorldScene{}).walls, 0u);
    CHECK_EQ(ground_table(WorldScene{}).kinds.size(), size_t(1));
}

CM_TEST(ground_kinds, a_ray_goes_through_what_it_is_told_to) {
    const WorldScene s = scene();
    const CollisionIndex idx = CollisionIndex::build(s, false);
    const float from[3] = {-50, -50, -500}, down[3] = {0, 0, 1};
    auto hit = idx.raycast(from, down, 5000);
    CHECK(hit && hit->thing == 2 && is_unseen_wall(s.collision.instances[hit->thing]));
    const std::vector<uint8_t> walls = {0, 0, 1, 0};
    hit = idx.raycast(from, down, 5000, kHitAll, &walls);
    CHECK(hit && hit->thing == 0 && hit->surface == 0);
}

// Every two kinds stay apart, for eyes that see all colours and for those that miss red or green.
CM_TEST(ground_kinds, colours_stay_apart_for_colour_blind_eyes_too) {
    using V = std::array<double, 3>;
    const auto lin = [](uint32_t c) {
        V v;
        for (int k = 0; k < 3; ++k) {
            const double x = ((c >> (16 - 8 * k)) & 255) / 255.0;
            v[static_cast<size_t>(k)] = x <= 0.04045 ? x / 12.92 : std::pow((x + 0.055) / 1.055, 2.4);
        }
        return v;
    };
    const auto times = [](const double m[9], const V& v) {
        V o;
        for (size_t r = 0; r < 3; ++r) o[r] = std::clamp(m[r * 3] * v[0] + m[r * 3 + 1] * v[1] + m[r * 3 + 2] * v[2], 0.0, 1.0);
        return o;
    };
    const auto lab = [](const V& c) {   // OKLab
        const double l = std::cbrt(0.4122214708 * c[0] + 0.5363325363 * c[1] + 0.0514459929 * c[2]);
        const double m = std::cbrt(0.2119034982 * c[0] + 0.6806995451 * c[1] + 0.1073969566 * c[2]);
        const double s = std::cbrt(0.0883024619 * c[0] + 0.2817188376 * c[1] + 0.6299787005 * c[2]);
        return V{0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s, 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
                 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s};
    };
    // Machado and others 2009: full protanopia and deuteranopia, and eyes that see all colours.
    const double eyes[3][9] = {{1, 0, 0, 0, 1, 0, 0, 0, 1},
                               {0.152286, 1.052583, -0.204868, 0.114503, 0.786281, 0.099216, -0.003882, -0.048116, 1.051998},
                               {0.367322, 0.860646, -0.227968, 0.280085, 0.672501, 0.047413, -0.011820, 0.042940, 0.968881}};
    const auto& all = known_ground_kinds();
    double least = 1;
    for (const auto& eye : eyes)
        for (size_t a = 0; a < all.size(); ++a)
            for (size_t b = a + 1; b < all.size(); ++b) {
                const V x = lab(times(eye, lin(all[a].color))), y = lab(times(eye, lin(all[b].color)));
                least = std::min(least, std::sqrt((x[0] - y[0]) * (x[0] - y[0]) + (x[1] - y[1]) * (x[1] - y[1]) + (x[2] - y[2]) * (x[2] - y[2])));
            }
    CHECK(least > 0.045);   // about twice what an eye can just tell apart
    for (const GroundKind& k : all) CHECK(!k.name.empty() && (!k.stands_out || !k.note.empty()));
}

CM_TEST(ground_kinds, the_terrain_says_what_it_is_made_of) {
    castlemist::model::Extractor::MapTerrain t;
    t.present = true;
    t.dimX = t.dimY = 8;   // 2 x 2 chunks of 4 x 4 tiles
    t.vertsPerChunkSide = 4;
    t.heights.assign(4 * 7 * 7, 0.f);
    t.rect[2] = t.rect[3] = 8;
    t.hasRect = true;
    t.tileFlags.assign(4, 0);
    t.tileFlags[0] = 3u;          // the north-west tile
    t.tileFlags[3] = 1u << 30;    // the south-east tile
    t.chunkSurfaces = {{10, 11, 12, 13}, {20, 21, 22, 23}, {30, 31, 32, 33}, {40, 41, 0xFFFF, 43}};
    std::vector<std::string> warnings;
    const Terrain made = build_terrain(t, warnings);
    CHECK_EQ(terrain_surface_at(made, 0.5f, 7.5f), uint16_t(13));
    CHECK_EQ(terrain_surface_at(made, 1.5f, 7.5f), uint16_t(10));
    CHECK_EQ(terrain_surface_at(made, 5.5f, 7.5f), uint16_t(20));
    CHECK_EQ(terrain_surface_at(made, 1.5f, 1.5f), uint16_t(30));
    CHECK_EQ(terrain_surface_at(made, 7.5f, 0.5f), uint16_t(41));
    CHECK_EQ(terrain_surface_at(made, 50, 50), kNoSurface);
    t.chunkSurfaces.clear();   // a map that does not say
    CHECK_EQ(terrain_surface_at(build_terrain(t, warnings), 0.5f, 7.5f), kNoSurface);
}
