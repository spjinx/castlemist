/// @file
/// @brief Tests for which cutscene belongs to which vista (format/vista_flights.h), on made-up packs and ways.

#include "test_framework.h"

#include "castlemist/format/vista_flights.h"

#include <cstring>
#include <string>
#include <vector>

namespace fmt = castlemist::format;
namespace cntc = castlemist::cntc;
using fmt::FlightSure;
using fmt::MapKin;

namespace {

void put(cntc::Pack& p, size_t at, uint32_t v) { std::memcpy(p.content.data() + at, &v, 4); }

/// One vista for each place, on map @p id.
void add_map(fmt::MapMarkers& m, uint32_t id, uint32_t file, std::vector<std::array<float, 3>> places, uint32_t first) {
    fmt::MarkerMap map;
    map.map_id = id;
    map.map_file = file;
    for (const auto& at : places) {
        fmt::MapMarker v;
        v.kind = fmt::MarkerKind::Vista;
        v.id = first++;
        std::copy_n(at.data(), 3, v.pos);
        map.markers.push_back(static_cast<uint32_t>(m.all.size()));
        m.all.push_back(v);
    }
    m.maps.push_back(map);
}

fmt::FlightPath path(uint32_t file, const char* map, const char* folder, float x) { return {file, map, folder, {{x, 0, 0}, {x, 9000, 0}}}; }

} // namespace

CM_TEST(format, vista_flights_from_packs) {
    cntc::Pack root, other;
    root.file_id = 10;
    root.file_refs = {500, 77, 78, 79};
    root.content.resize(400);
    cntc::Object map;
    map.type = 45;
    map.begin = 0;
    map.end = 300;
    put(root, 40, 15);
    map.files = {{104, 0}};
    map.strings = {{176, "ValleyHill"}, {272, "Valley"}};
    root.objects = {map};
    other.file_id = 11;
    other.content.resize(256);
    const uint32_t flags[] = {17, 1, 48, 16};   // a flight, a plain cutscene, one with a higher flag, a flight
    for (uint32_t i = 0; i < 4; ++i) {
        cntc::Object o;
        o.type = 7;
        o.begin = 64 * i;
        o.end = o.begin + 64;
        o.files = {{48, i == 3 ? 1 : 1 + i}};   // the last names the first one's file again
        put(other, o.begin + 56, flags[i]);
        other.objects.push_back(o);
    }
    const fmt::FlightFiles f = fmt::link_flights({fmt::flight_part(other), fmt::flight_part(root)});
    CHECK_EQ(f.files.size(), size_t{1});
    CHECK_EQ(f.files[0], 77u);
    CHECK_EQ(f.maps.size(), size_t{1});
    CHECK_EQ(f.maps[0].map_id, 15u);
    CHECK_EQ(f.maps[0].map_file, 500u);
    CHECK_EQ(f.maps[0].name, std::string("ValleyHill"));
    CHECK_EQ(f.maps[0].folder, std::string("Valley"));
    CHECK(fmt::link_flights({}).files.empty());
}

CM_TEST(format, vista_flights_map_names) {
    CHECK(fmt::map_kin("ValleyHill", "valleyhill") == MapKin::Same);
    CHECK(fmt::map_kin("WvWCenter", "WvWCenterWallChange10_19") == MapKin::Kin);
    CHECK(fmt::map_kin("Dream2", "Dream3") == MapKin::Kin);
    CHECK(fmt::map_kin("ValleyHill", "ValleyWilderness") == MapKin::None);
    CHECK(fmt::map_kin("", "ValleyHill") == MapKin::None);
    CHECK(fmt::map_kin("12", "ValleyHill") == MapKin::None);
}

CM_TEST(format, vista_flights_nearest_first) {
    fmt::MapMarkers m;
    add_map(m, 15, 500, {{0, 0, 0}, {10000, 0, 0}, {20000, 0, 0}}, 1);
    add_map(m, 16, 500, {{100, 0, 0}}, 9);   // an instance on the same ground, the same vista
    add_map(m, 30, 600, {{0, 0, 0}}, 1);
    const std::vector<fmt::FlightFiles::Map> maps = {{15, 500, "ValleyHill", "Valley"}, {16, 500, "ValleyHill", "Valley"}, {30, 600, "IceCave", "Ice"}};
    // 101 at the first. 102 and 103 both near the second: a guess, the nearer one. The third takes what is
    // left, too far to be sure. 104 is of another map of the ice folder, and 105 of no map there is.
    const fmt::VistaFlights f = fmt::pair_flights(m, maps, {path(103, "ValleyHill", "Valley", 10600), path(102, "ValleyHill", "Valley", 10500),
                                                            path(101, "ValleyHill2", "Valley", 200), path(104, "SnowPeak", "Ice", 50),
                                                            path(105, "Elsewhere", "Other", 0)});
    CHECK_EQ(f.all.size(), size_t{5});
    const auto check = [&](uint32_t map_file, uint32_t vista, uint32_t file, FlightSure sure) {
        const fmt::VistaFlight* v = f.of(map_file, vista);
        CHECK(v != nullptr);
        CHECK_EQ(v->file, file);
        CHECK(v->sure == sure);
    };
    check(500, 1, 101, FlightSure::Sure);
    check(500, 9, 101, FlightSure::Sure);
    check(500, 2, 102, FlightSure::Guess);
    check(500, 3, 103, FlightSure::Guess);
    check(600, 1, 104, FlightSure::Guess);
    CHECK(f.of(500, 77) == nullptr);
    CHECK(f.of(501, 1) == nullptr);
}

CM_TEST(format, vista_flights_none_left) {
    fmt::MapMarkers m;
    add_map(m, 15, 500, {{0, 0, 0}, {10000, 0, 0}}, 1);
    const fmt::VistaFlights f = fmt::pair_flights(m, {{15, 500, "ValleyHill", "Valley"}}, {path(101, "ValleyHill", "Valley", 200)});
    CHECK_EQ(f.of(500, 1)->file, 101u);
    CHECK_EQ(f.of(500, 2)->file, 0u);
    CHECK(f.of(500, 2)->sure == FlightSure::None);
}
