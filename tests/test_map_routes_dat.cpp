/// @file
/// @brief Real-data checks for the ways of the guide arrows (format/map_routes.h): Gw2.dat and the
///        struct template. The counts are checked only against the archive they were measured on.

#include "test_framework.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/world/load_world.h"
#include "castlemist/world/map_markers.h"
#include "castlemist/world/collision.h"
#include "castlemist/world/terrain.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fmt = castlemist::format;
namespace cw = castlemist::world;
using fmt::RouteKind;

namespace {

constexpr const char* kMeasuredRevision = "cmrev1:823656:1129292:38e3a3ad91429d8f813903aff156363bf9be686a9c3ed30a38adb61f44b54ef0";

/// How far each of @p at is from the nearest ground or solid thing straight above or below it.
std::vector<float> off_ground(const cw::WorldScene& s, const std::vector<std::array<float, 3>>& at) {
    std::vector<float> off(at.size(), 1e9f), t;
    for (size_t p = 0; p < at.size(); ++p)
        if (const float z = cw::terrain_height_at(s.terrain, at[p][0], at[p][1]); std::isfinite(z)) off[p] = std::abs(z - at[p][2]);
    for (size_t i = 0; i < s.collision.instances.size(); ++i) {
        t.clear();
        cw::collision_instance_triangles(s, i, t);
        float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
        for (size_t k = 0; k < t.size(); k += 3)
            for (size_t a = 0; a < 2; ++a) lo[a] = std::min(lo[a], t[k + a]), hi[a] = std::max(hi[a], t[k + a]);
        for (size_t p = 0; p < at.size(); ++p) {
            const float x = at[p][0], y = at[p][1];
            if (x < lo[0] || x > hi[0] || y < lo[1] || y > hi[1]) continue;
            for (size_t k = 0; k + 9 <= t.size(); k += 9) {
                const float* a = &t[k];
                const double d = (a[4] - a[7]) * double(a[0] - a[6]) + (a[6] - a[3]) * double(a[1] - a[7]);
                if (std::abs(d) < 1e-6) continue;
                const double u = ((a[4] - a[7]) * double(x - a[6]) + (a[6] - a[3]) * double(y - a[7])) / d;
                const double v = ((a[7] - a[1]) * double(x - a[6]) + (a[0] - a[6]) * double(y - a[7])) / d;
                if (u < 0 || v < 0 || u + v > 1) continue;
                off[p] = std::min(off[p], std::abs(static_cast<float>(u * a[2] + v * a[5] + (1 - u - v) * a[8]) - at[p][2]));
            }
        }
    }
    return off;
}

} // namespace

CM_TEST(map_routes_dat, the_cities_ways) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat");
    const char* path = std::getenv("GW2_TEST_DAT");
    if (!path || !std::filesystem::exists(path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    Gw2Dat dat;
    load_dat_file(dat, path);
    fmt::MapRoutes r;
    cw::read_map_markers(dat, 6, {}, &r);
    CHECK_EQ(r.error, std::string());
    for (const uint32_t city : {18u, 50u, 91u, 139u, 218u, 326u}) CHECK(r.of_map(city) && r.of_map(city)->links.size() > 200);
    CHECK(!r.of_map(15));   // Queensdale has none

    // Every one-way link goes down: a drop nobody climbs back up.
    int drops = 0, down = 0;
    for (const fmt::RouteNet& n : r.nets)
        for (const fmt::RouteLink& l : n.links)
            if (l.kind == RouteKind::OneWay) ++drops, down += n.points[l.to].pos[2] > n.points[l.from].pos[2];
    CHECK(drops > 0);
    CHECK_EQ(down, drops);

    // The points of the Grove stand on its ground.
    const char* tpl_path = std::getenv("GW2_TEST_TEMPLATE");
    if (tpl_path && std::filesystem::exists(tpl_path)) {
        nlohmann::json tpl;
        std::ifstream(tpl_path) >> tpl;
        const cw::WorldScene scene = cw::load_world(dat, 198076, tpl);
        std::vector<std::array<float, 3>> at;
        for (const fmt::RoutePoint& p : r.of_map(91)->points) at.push_back({p.pos[0], p.pos[1], p.pos[2]});
        const std::vector<float> off = off_ground(scene, at);
        CHECK(std::count_if(off.begin(), off.end(), [](float v) { return v < 10; }) * 100 >= static_cast<std::ptrdiff_t>(off.size()) * 95);
    }

    if (castlemist::db::archive_identity_of(dat).to_string() != kMeasuredRevision) return;
    size_t maps = 0, points = 0;
    std::array<size_t, fmt::kRouteKinds> links{};
    for (const fmt::RouteNet& n : r.nets) {
        maps += n.maps.size();
        points += n.points.size();
        for (const fmt::RouteLink& l : n.links) ++links[static_cast<size_t>(l.kind)];
    }
    CHECK_EQ(std::to_string(r.nets.size()) + " " + std::to_string(maps) + " " + std::to_string(points), std::string("74 76 11046"));
    std::string kinds;
    for (const size_t n : links) kinds += std::to_string(n) + " ";
    CHECK_EQ(kinds, std::string("12810 3045 42 54 "));
    CHECK_EQ(r.of_file(191265).points.size(), size_t(411));   // Divinity's Reach with a story's and the home instance's
}
