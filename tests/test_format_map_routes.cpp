/// @file
/// @brief Tests for the ways of the guide arrows (format/map_routes.h) on made-up packs: fields, the tie
///        to a map by its folder, the kinds, one ground of several maps, and the check after a patch.

#include "test_framework.h"

#include "castlemist/format/map_routes.h"

#include <cstring>
#include <string>
#include <vector>

namespace fmt = castlemist::format;
namespace cntc = castlemist::cntc;
using fmt::RouteKind;
using fmt::RoutePointKind;

namespace {

fmt::RoutePack::Point point(uint32_t begin, uint32_t folder, float x, float y, uint32_t kind = 0, uint32_t floor = 1) {
    fmt::RoutePack::Point p;
    p.begin = begin;
    p.folder = folder;
    p.kind = kind;
    p.at.kind = static_cast<RoutePointKind>(kind);
    p.at.floor = floor;
    p.at.pos[0] = x, p.at.pos[1] = y, p.at.pos[2] = -100;
    return p;
}

/// Folders: 0 the root, 1 map 18's ("City"), 2 below it with the net, 3 map 226's with its own net, 4 nobody's.
std::vector<fmt::RoutePack> packs() {
    fmt::RoutePack root, other;
    root.file_id = 10;
    root.file_refs = {500, 501};
    root.folders = {{"World", ~0u}, {"City", 0}, {"Ways", 1}, {"Home", 0}, {"Loose", 0}};
    root.maps = {{18, 5, 0, "City"}, {226, 4, 0, "Home"}, {99, 5, 1, "Nowhere"}};
    other.file_id = 11;
    other.points = {point(100, 2, 0, 0), point(200, 2, 1000, 0, 1), point(300, 2, 2000, 0, 1), point(400, 2, 2000, 3000, 2, 2),
                    point(500, 2, 0, 3000, 2), point(600, 3, 10, 10), point(700, 3, -4000, 0), point(800, 4, 0, 0)};
    using P = std::vector<std::array<float, 3>>;
    other.links = {{2, 100, 200, 0, P{{100, 0, -100}, {900, 0, -100}}},     // side: one end is plain
                   {2, 200, 300, 0, P{{1900, 0, -100}, {1100, 0, -100}}},   // main, its line stored the other way round
                   {2, 400, 500, 0, {}},                                    // gate to gate
                   {2, 300, 100, 2, {}},                                    // 100 to 300 only
                   {2, 300, 300, 0, {}},                                    // from a point to itself: left out
                   {3, 600, 700, 0, {}},
                   {4, 800, 800, 0, {}}};
    return {other, root};
}

} // namespace

CM_TEST(map_routes, a_net_is_a_maps_by_its_folder) {
    const fmt::MapRoutes r = fmt::link_routes(packs());
    CHECK_EQ(r.error, std::string());
    CHECK_EQ(r.nets.size(), size_t(2));
    const fmt::RouteNet* city = r.of_map(18);
    CHECK(city && r.of_map(226) && !r.of_map(99));
    CHECK_EQ(city->maps[0].map_file, 500u);
    CHECK_EQ(city->points.size(), size_t(5));
    CHECK_EQ(city->links.size(), size_t(4));
    CHECK(city->links[0].kind == RouteKind::Side && city->links[1].kind == RouteKind::Main && city->links[2].kind == RouteKind::Carried);
    CHECK_EQ(city->links[1].line.front()[0], 1100.0f);   // turned to run from its first point
    CHECK_EQ(city->length(city->links[1]), 1000.0f);
    const fmt::RouteLink& drop = city->links[3];
    CHECK(drop.kind == RouteKind::OneWay && city->points[drop.from].pos[0] == 0 && city->points[drop.to].pos[0] == 2000);
}

CM_TEST(map_routes, maps_on_one_ground) {
    const fmt::RouteNet all = fmt::link_routes(packs()).of_file(500);
    CHECK_EQ(all.maps.size(), size_t(2));
    // Of the other map: only the point that is somewhere else, tied to the one they share.
    CHECK_EQ(all.points.size(), size_t(6));
    CHECK_EQ(all.links.size(), size_t(5));
    CHECK(all.links.back().from == 0 && all.links.back().to == 5);
    CHECK(fmt::link_routes(packs()).of_file(501).links.empty());
}

CM_TEST(map_routes, nothing_when_the_fields_moved) {
    auto moved = packs();
    for (auto& l : moved[0].links) l.way = 0x12345;
    CHECK(fmt::link_routes(moved).nets.empty() && !fmt::link_routes(moved).error.empty());
    auto unnamed = packs();
    unnamed[1].maps.clear();
    CHECK(!fmt::link_routes(unnamed).error.empty());
    CHECK(!fmt::link_routes({}).error.empty());
}

CM_TEST(map_routes, the_fields_of_a_pack) {
    cntc::Pack pack;
    pack.file_id = 11;
    pack.content.resize(1000);
    const auto put = [&](size_t at, auto v) { std::memcpy(pack.content.data() + at, &v, sizeof v); };
    cntc::Object p, l, m;
    p.type = 307, p.begin = 100, p.end = 196, p.namespace_index = 7;
    put(140, 2u), put(144, 1.5f), put(148, -2.0f), put(152, 3.0f), put(156, 1u);
    // The link: its line's head at +72 leads to two places at +88.
    l.type = 306, l.begin = 200, l.end = 344, l.namespace_index = 7;
    l.refs = {{40, 0, 100, false}, {48, 0, 500, false}, {56, 0, 272, false}, {72, 0, 288, false}};
    put(264, 1u), put(280, 2u);
    for (int i = 0; i < 6; ++i) put(288 + 4 * i, static_cast<float>(i));
    m.type = 45, m.begin = 400, m.end = 900;
    m.files = {{104, 3}};
    m.strings = {{176, "ValleyArch"}, {216, "Ltw+c"}};
    put(440, 50u), put(444, 5u);
    pack.objects = {p, l, m};
    const fmt::RoutePack r = fmt::route_part(pack, {});
    CHECK(r.points.size() == 1 && r.links.size() == 1 && r.maps.size() == 1);
    CHECK(r.points[0].at.floor == 2 && r.points[0].at.pos[1] == -2 && r.points[0].at.kind == RoutePointKind::Main && r.points[0].folder == 7);
    CHECK(r.links[0].a == 100 && r.links[0].b == 500 && r.links[0].way == 1 && r.links[0].line.size() == 2 && r.links[0].line[1][0] == 3);
    CHECK(r.maps[0].map_id == 50 && r.maps[0].folder == "Ltw+c" && r.maps[0].file_slot == 3);
    // A count that runs past the object: no line, and no reading outside.
    put(280, 5000u);
    CHECK(fmt::route_part(pack, {}).links[0].line.empty());
}
