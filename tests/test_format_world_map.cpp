/// @file
/// @brief Tests for the world map (format/world_map.h): its zoom steps, the strength of names, the way
///        between a map's own space and the world map, and what a made-up content database says.

#include "test_framework.h"

#include "castlemist/format/world_map.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace fmt = castlemist::format;

namespace {

bool near(double a, double b, double by = 1e-6) { return std::abs(a - b) <= by; }

using Object = fmt::MarkerPack::Object;

struct Make {
    Object o;
    Make(uint32_t type, uint32_t begin, size_t size) {
        o.type = type;
        o.begin = begin;
        o.bytes.resize(size);
    }
    template <class T>
    Make& put(size_t at, T v) {
        std::memcpy(o.bytes.data() + at, &v, sizeof v);
        return *this;
    }
    Make& rect(size_t at, float a, float b, float c, float d) { return put(at, a).put(at + 4, b).put(at + 8, c).put(at + 12, d); }
    Make& link(uint32_t field, uint32_t target) {
        o.refs.push_back({field, 0, target, false});
        std::sort(o.refs.begin(), o.refs.end(), [](const auto& a, const auto& b) { return a.field < b.field; });
        return *this;
    }
    Make& array(uint32_t field, uint32_t at, uint32_t count) { return link(field, o.begin + at).put(field + 8, count); }
    /// A name's record at @p at, for @p field; the strengths as the file has them: far first.
    Make& label(uint32_t field, uint32_t at, int32_t x, int32_t y, float s3, float s2, float s1, float s0) {
        return link(field, o.begin + at).put(at, x).put(at + 4, y).rect(at + 8, s3, s2, s1, s0);
    }
    Make& file(uint32_t field, uint32_t index) {
        o.files.push_back({field, index});
        return *this;
    }
    operator Object() const { return o; }
};

/// Floor 1 with one region of two maps: map 7 (drawn) and map 8, a story's copy of it. Map 7 has a
/// landmark, a waypoint on floor 2 and one inside. @p ratio: units of the map for one of the world.
std::vector<fmt::MarkerPack> database(float ratio = 24) {
    fmt::MarkerPack root;
    root.file_id = 10;
    root.file_refs = {500, 501, 502, 503, 504};
    const auto page = [&](uint32_t at, uint32_t on) {
        return Make(283, at, 400).link(40, on).rect(176, 1000, 2000, 1100, 2200).rect(192, -1200, -2400, -1200 + 100 * ratio, -2400 + 200 * ratio);
    };
    root.objects = {
        Make(275, 0, 260).put(56, 1).put(60, 81920u).put(64, 114688u).put(68, 900u).put(80, 0).put(84, 9000).put(88, 81920).put(92, 111000)
            .array(40, 200, 1).link(200, 1000).label(72, 220, 40000, 60000, 1, 0, 0, 0).file(184, 1).file(104, 2).file(152, 3),
        Make(276, 1000, 200).put(64, 901u).array(40, 96, 2).link(96, 2000).link(104, 3000).label(72, 120, 5, 6, .5f, 1, 0, 0),
        Make(277, 2000, 200).link(72, 5000).put(80, 902u).label(88, 120, 1050, 2100, 1, 1, 1, 0),
        Make(277, 3000, 200).link(72, 5500).put(80, 902u).label(88, 120, 1050, 2100, 1, 1, 1, 0),
        page(4000, 2000).array(112, 300, 2).link(300, 6000).link(308, 6200).array(80, 320, 1).link(320, 7000),
        page(4500, 3000),
        Make(45, 5000, 440).put(40, 7u).put(44, 5u).put(168, 1u).put(172, 15u).put(360, 902u).put(392, 1).array(400, 420, 3).put(420, 0).put(424, 1).put(428, 2).file(104, 0),
        Make(45, 5500, 440).put(40, 8u).put(44, 4u).put(360, 902u).file(104, 0),
        Make(288, 6000, 100).link(40, 6500).link(48, 6700).put(76, -1200.f).put(80, 2400.f).put(84, 0.f),
        Make(288, 6200, 100).link(48, 6900).put(76, 0.f).put(80, 0.f).put(84, 0.f),
        Make(278, 6500, 120).label(56, 64, 9, -3, 0, 0, .25f, 1),
        Make(52, 6700, 120).put(40, 70u).put(48, 1).put(68, 0u),
        Make(52, 6900, 120).put(40, 71u).put(48, 2).put(68, 1u),
        Make(286, 7000, 100).put(48, 1).put(64, 2.f).rect(68, -1200, 0, 0, 2400).file(40, 4),
    };
    return {root};
}

} // namespace

CM_TEST(world_map, the_games_zoom_steps) {
    CHECK(near(fmt::world_scale(0), 1) && near(fmt::world_scale(1), 3) && near(fmt::world_scale(2), 12) && near(fmt::world_scale(3), 20));
    CHECK(near(fmt::world_scale(1.5), 7.5));
    for (double z = -2; z < 5; z += 0.37) {
        CHECK(near(fmt::world_zoom(fmt::world_scale(z)), z));
        CHECK(fmt::world_scale(z + 0.1) > fmt::world_scale(z));
    }
}

CM_TEST(world_map, a_name_blends_between_two_steps) {
    const float seen[4] = {0, 1, 1, .5f};
    CHECK(near(fmt::world_strength(seen, -1), 0) && near(fmt::world_strength(seen, 0), 0));
    CHECK(near(fmt::world_strength(seen, 0.5), 0.5) && near(fmt::world_strength(seen, 1), 1) && near(fmt::world_strength(seen, 2.5), 0.75));
    CHECK(near(fmt::world_strength(seen, 3), 0.5) && near(fmt::world_strength(seen, 9), 0.5));
    CHECK(near(fmt::world_name_size(3, fmt::kKeepsMapName), 1) && near(fmt::world_name_size(8, fmt::kKeepsMapName), 0.5));
    CHECK(near(fmt::world_marker_size(1.2), 1) && near(fmt::world_marker_size(0), 0.65) && near(fmt::world_marker_size(0.5), 0.825));
}

CM_TEST(world_map, from_a_map_to_the_world_and_back) {
    fmt::WorldPlace p;   // Queensdale, as the web API has it
    p.world = {42624, 28032, 46208, 30464};
    p.ground = {-43008, -27648, 43008, 30720};
    const auto w = p.to_world(13042, -24583);   // Swamplost Haven Waypoint
    CHECK(near(w[0], 44959.4, 0.05) && near(w[1], 30336.3, 0.05));
    const auto g = p.to_ground(w[0], w[1]);
    CHECK(near(g[0], 13042) && near(g[1], -24583));
    const auto corner = p.to_world(p.ground.x0, p.ground.y1);   // north west: up and left
    CHECK(near(corner[0], p.world.x0) && near(corner[1], p.world.y0));
}

CM_TEST(world_map, follows_the_links_of_a_floor) {
    const fmt::WorldMap m = fmt::link_world_map(database(), {});
    CHECK_EQ(m.error, std::string());
    CHECK_EQ(m.floors.size(), size_t{1});
    const fmt::WorldFloor& f = m.floors[0];
    CHECK_EQ(f.number, 1);
    CHECK(near(f.width, 81920) && near(f.height, 114688) && near(f.view.y0, 9000) && near(f.view.y1, 111000));
    CHECK_EQ(f.explored.zoom[0], 501u);
    CHECK_EQ(f.explored.backdrop, 502u);
    CHECK_EQ(f.painted.zoom[0], 503u);
    CHECK_EQ(f.painted.zoom[1], 503u);   // one picture for both
    CHECK_EQ(f.places.size(), size_t{2});
    CHECK_EQ(f.shown(), 1);
    const fmt::WorldPlace& p = f.places[0];
    CHECK(p.shown && !f.places[1].shown);
    CHECK_EQ(p.map_id, 7u);
    CHECK_EQ(p.map_file, 500u);
    CHECK_EQ(p.level_max, 15u);
    CHECK(p.floors == std::vector<int32_t>({0, 1, 2}));
    CHECK_EQ(p.markers.size(), size_t{2});
    const fmt::MapMarker& mark = m.markers.all[p.markers[0]];
    CHECK_EQ(mark.floor, 1);
    CHECK(near(mark.shift[0], 9) && near(mark.shift[1], -3));
    CHECK(near(mark.seen[0], 1) && near(mark.seen[1], 0.25) && near(mark.seen[3], 0));
    CHECK_EQ(m.markers.all[p.markers[1]].floor, 2);
    CHECK(near(m.markers.all[p.markers[1]].seen[3], 1));   // a waypoint shows at every zoom
    CHECK_EQ(p.insides.size(), size_t{1});
    CHECK(near(p.insides[0].at.x0, 1000) && near(p.insides[0].at.y0, 2000) && near(p.insides[0].at.x1, 1050) && near(p.insides[0].at.y1, 2100));

    // The world's, the region's and the drawn map's name, each with its place and strengths near first.
    CHECK_EQ(f.labels.size(), size_t{3});
    CHECK(near(f.labels[0].x, 40000) && near(f.labels[0].seen[3], 1) && near(f.labels[0].seen[0], 0));
    const auto map = std::find_if(f.labels.begin(), f.labels.end(), [](const auto& l) { return l.kind == fmt::WorldLabel::Kind::Map; });
    CHECK(map != f.labels.end() && map->place == 0 && near(map->seen[0], 0) && near(map->seen[1], 1));

    CHECK_EQ(fmt::world_place_at(m, f, 1050, 2100), 0);
    CHECK_EQ(fmt::world_place_at(m, f, 1150, 2100), -1);
    CHECK_EQ(fmt::world_place_of(m, 7).place, 0);
    CHECK_EQ(fmt::world_place_of_file(m, 500).place, 0);   // the drawn one, not the story's
    CHECK_EQ(fmt::world_place_of(m, 99).floor, -1);
}

CM_TEST(world_map, says_so_when_the_game_moved_a_field) {
    const fmt::WorldMap m = fmt::link_world_map(database(31), {});
    CHECK(m.floors.empty() && !m.error.empty());
}

CM_TEST(world_map, a_choice_of_worlds_and_floors) {
    fmt::WorldMap m;
    const auto floor = [&](int32_t number, double w, const char* name, int maps, const char* map) {
        fmt::WorldFloor f;
        f.number = number;
        f.width = f.height = w;
        f.name = name;
        for (int i = 0; i < maps; ++i) {
            fmt::WorldPlace p;
            p.map_file = 5;
            p.shown = true;
            p.name = map;
            p.world = {0, 0, 10, 10};
            f.places.push_back(p);
        }
        m.floors.push_back(f);
    };
    floor(3, 16384, "Battle for the Mists", 7, "Eternal Battlegrounds");
    floor(1, 16384, "Mists", 7, "Heart of the Mists");
    floor(55, 81920, "Tyria (Surface)", 2, "Rata Sum");
    floor(0, 81920, "Tyria (Underground)", 90, "Queensdale");
    floor(1, 81920, "Tyria (Surface)", 97, "Queensdale");
    floor(2, 81920, "Tyria (Upper Level)", 90, "Queensdale");
    floor(3, 81920, "Tyria (Depths)", 90, "Queensdale");
    floor(-32, 81920, "Underworld", 1, "Bastion");
    floor(20, 49152, "", 1, "Super Adventure Box");
    floor(21, 49152, "", 0, "");
    floor(75, 49152, "Tyria (Surface)", 1, "Old Lion's Court");
    m.floors[8].places[0].type = 5;
    const std::vector<fmt::WorldChoice> w = fmt::world_choices(m);
    CHECK_EQ(w.size(), size_t{3});
    CHECK_EQ(w[0].name, std::string("Tyria"));
    CHECK_EQ(w[1].name, std::string("Super Adventure Box"));
    CHECK_EQ(w[2].name, std::string("Mists"));
    std::string names;
    for (const auto& f : w[0].floors) names += f.name + "|";
    CHECK_EQ(names, std::string("-2|-1|Ground|+1|Rata Sum (floor 55)|Underworld (floor -32)|"));
    CHECK_EQ(w[1].floors.size(), size_t{2});
    CHECK_EQ(w[2].floors[0].name, std::string("Battle for the Mists (floor 3)"));
}
