/// @file
/// @brief Real-data checks for the world map (world/world_map.h, world/world_paint.h): known places
///        are on the right spot of the right map, and its land is drawn there. Needs Gw2.dat only.

#include "test_framework.h"

#include "castlemist/world/world_paint.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace fmt = castlemist::format;
namespace w = castlemist::world;

CM_TEST(world_map_dat, known_places_are_on_the_right_spot) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat");
    const char* path = std::getenv("GW2_TEST_DAT");
    if (!path || !std::filesystem::exists(path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    auto dat = std::make_shared<Gw2Dat>();
    load_dat_file(*dat, path);
    const auto map = std::make_shared<const fmt::WorldMap>(w::read_world_map(*dat, 6));
    CHECK_EQ(map->error, std::string());

    const std::vector<fmt::WorldChoice> worlds = fmt::world_choices(*map);
    CHECK(worlds.size() >= 2);
    CHECK_EQ(worlds[0].name, std::string("Tyria"));
    CHECK_EQ(worlds.back().name, std::string("Mists"));
    const auto ground = std::find_if(worlds[0].floors.begin(), worlds[0].floors.end(), [](const auto& f) { return f.main && f.order == 0; });
    CHECK(ground != worlds[0].floors.end() && ground != worlds[0].floors.begin());
    const fmt::WorldFloor& floor = map->floors[ground->index];
    CHECK_EQ(floor.name, std::string("Tyria (Surface)"));

    // Where the public web API has them (v2/continents, read 2026-12-30).
    struct Known { uint32_t map, id; double x, y; int32_t floor; };
    const Known known[] = {{15, 239, 43728.4, 28589.9, 1}, {15, 240, 43356.9, 28720.8, 1}, {15, 247, 44959.4, 30336.3, 1}, {15, 250, 45967.6, 28419.5, 1},
                           {18, 803, 43995.6, 27954, 1},   {18, 809, 44036, 27193.3, 2},   {18, 1278, 44048, 27570.5, 2},  {50, 1069, 48229.9, 31688.5, 1},
                           {1210, 2747, 58615.4, 43742.9, 1}};
    const w::WorldPainter painter(dat, map);
    for (const Known& k : known) {
        const fmt::WorldSpot at = fmt::world_place_of(*map, k.map, static_cast<int>(ground->index));
        CHECK_EQ(at.floor, static_cast<int>(ground->index));
        const fmt::WorldPlace& p = floor.places[static_cast<size_t>(at.place)];
        CHECK(p.shown);
        std::vector<uint32_t> all = p.markers;
        all.insert(all.end(), p.elsewhere.begin(), p.elsewhere.end());
        const auto it = std::find_if(all.begin(), all.end(), [&](uint32_t i) { return map->markers.all[i].kind == fmt::MarkerKind::Waypoint && map->markers.all[i].id == k.id; });
        if (it == all.end()) castlemist::test::fail(__FILE__, __LINE__, "no waypoint " + std::to_string(k.id));
        const fmt::MapMarker& m = map->markers.all[*it];
        CHECK_EQ(m.floor, k.floor);
        const auto spot = p.to_world(m.pos[0], m.pos[1]);
        CHECK(std::abs(spot[0] - k.x) < 0.2 && std::abs(spot[1] - k.y) < 0.2);
        CHECK_EQ(fmt::world_place_at(*map, floor, spot[0], spot[1]), at.place);
        // The land is drawn there: its pixel is not the painted map's, and not black.
        std::vector<uint8_t> px;
        int width = 0, height = 0, missing = 0;
        CHECK(painter.paint_piece(ground->index, {spot[0] - 8, spot[1] - 8, spot[0] + 8, spot[1] + 8}, 0, 0, {}, 1, px, width, height, &missing));
        CHECK_EQ(missing, 0);
        int light = 0;
        for (size_t i = 0; i < px.size(); i += 4) light += px[i] + px[i + 1] + px[i + 2];
        CHECK(light / (width * height) > 60);
    }
    const fmt::WorldSpot queensdale = fmt::world_place_of(*map, 15, static_cast<int>(ground->index));
    const fmt::WorldPlace& q = floor.places[static_cast<size_t>(queensdale.place)];
    CHECK_EQ(q.name, std::string("Queensdale"));
    CHECK(q.level_min == 1 && q.level_max == 15);
    const fmt::WorldPlace& city = floor.places[static_cast<size_t>(fmt::world_place_of(*map, 18, static_cast<int>(ground->index)).place)];
    CHECK(city.insides.size() > 40);

    size_t insides = 0, places = 0, elsewhere = 0;
    for (const auto& f : map->floors)
        for (const auto& p : f.places) ++places, insides += p.insides.size(), elsewhere += p.elsewhere.size();
    std::printf("    %zu floors, %zu maps on them, %zu insides, %zu points from other floors\n", map->floors.size(), places, insides, elsewhere);
}
