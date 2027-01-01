/// @file
/// @brief The Map window's Tools: the search for a place, the measuring tape and the ground in words
///        (castlemist/ui/shell_map_tools.h, src/ui/detail/map_window_tools.h).

#include "test_framework.h"

#include "castlemist/ui/shell_map_tools.h"
#include "detail/map_window_tools.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace castlemist::ui;
namespace cw = castlemist::world;
namespace shell = castlemist::ui::shell;

namespace {

std::string row(const std::vector<std::pair<std::string, std::string>>& rows, const std::string& name) {
    const auto it = std::find_if(rows.begin(), rows.end(), [&](const auto& r) { return r.first == name; });
    return it == rows.end() ? "(none)" : it->second;
}

std::vector<shell::MapPlace> places() {
    using K = castlemist::format::MarkerKind;
    return {{0, K::Waypoint, "Old Mill Waypoint", "Waypoint, North Fields"},
            {1, K::Waypoint, "Harbor Waypoint", "Waypoint, Mill Bay"},
            {2, K::Landmark, "Millstone", "Landmark, North Fields"},
            {3, K::Vista, "Vista 1", "Vista, North Fields"}};
}

} // namespace

CM_TEST(map_tools, a_search_puts_the_best_names_first) {
    const auto all = places();
    CHECK(shell::map_place_search(all, "") == (std::vector<uint32_t>{0, 1, 2, 3}));
    // Starts so; has a word that starts so; only its area does.
    CHECK(shell::map_place_search(all, "mill") == (std::vector<uint32_t>{2, 0, 1}));
    CHECK(shell::map_place_search(all, "  WAY  old ") == (std::vector<uint32_t>{0}));
    CHECK(shell::map_place_search(all, "vista") == (std::vector<uint32_t>{3}));
    CHECK(shell::map_place_search(all, "north way") == (std::vector<uint32_t>{0}));
    CHECK(shell::map_place_search(all, "castle").empty());
}

CM_TEST(map_tools, three_numbers_are_a_point) {
    const auto is = [](const char* text, float x, float y, float z) {
        const auto p = shell::map_point_of(text);
        return p && (*p)[0] == x && (*p)[1] == y && (*p)[2] == z;
    };
    CHECK(is("100, -200, 30", 100, -200, 30));
    CHECK(is("100 -200.5 +30", 100, -200.5f, 30));
    CHECK(is("pos (1;2;3)", 1, 2, 3));
    for (const char* no : {"", "1, 2", "1 2 3 4", "1 2 x", "1 2 3x", "nan 1 2", "inf 1 2", "old mill waypoint", "1e99 2 3"}) CHECK(!shell::map_point_of(no));
}

CM_TEST(map_tools, a_measured_way_has_the_right_numbers) {
    // 300 east, 400 north, and 1,200 higher (up is -Z): 500 flat, 1,300 straight.
    const std::vector<MapPoint> two{{0, 0, 0}, {300, 400, -1200}};
    MapMeasure m = measure_way(two);
    CHECK(std::fabs(m.way - 1300) < 0.01 && std::fabs(m.direct - 1300) < 0.01 && std::fabs(m.flat - 500) < 0.01);
    CHECK(std::fabs(m.up - 1200) < 0.01 && std::fabs(m.slope - 67.38) < 0.01);
    auto rows = measure_rows(two);
    CHECK_EQ(row(rows, "Straight"), std::string("1,300 (33.0 m)"));
    CHECK_EQ(row(rows, "Flat"), std::string("500 (12.7 m)"));
    CHECK_EQ(row(rows, "Height"), std::string("1,200 (30.5 m) up"));
    CHECK_EQ(row(rows, "Slope"), std::string("67.4\u00b0 up"));
    CHECK_EQ(row(rows, "Skills"), std::string("Too far for 1,200"));
    CHECK_EQ(row(rows, "Jump"), std::string("Too high: you jump 56"));

    // Down, and near enough for two of the ranges.
    rows = measure_rows({{0, 0, -10}, {700, 0, 0}});
    CHECK_EQ(row(rows, "Height"), std::string("10 (0.25 m) down"));
    CHECK_EQ(row(rows, "Skills"), std::string("In reach of 900 and 1,200; too far for 600"));
    CHECK_EQ(row(rows, "Jump"), std::string("(none)"));

    // A path: there and half the way back.
    const std::vector<MapPoint> path{{0, 0, 0}, {1000, 0, -100}, {500, 0, 0}};
    m = measure_way(path);
    CHECK(std::fabs(m.way - (std::hypot(1000.0, 100.0) + std::hypot(500.0, 100.0))) < 0.01);
    CHECK(std::fabs(m.flat - 1500) < 0.01 && std::fabs(m.direct - 500) < 0.01 && std::fabs(m.up) < 0.01);
    CHECK(std::fabs(m.steepest + 11.31) < 0.01);   // down the second leg
    rows = measure_rows(path);
    CHECK_EQ(row(rows, "Height"), std::string("The same"));
    CHECK_EQ(row(rows, "Start to end"), std::string("500 (12.7 m)"));

    CHECK(measure_rows({}).empty() && measure_rows({{1, 2, 3}}).empty());
    CHECK_EQ(row(measure_rows({{1, 2, 3}, {1, 2, 3}}), "Slope"), std::string("Level"));
    const std::string text = measure_text(two);
    CHECK(text.find("Straight: 1,300 (33.0 m)\r\n") != std::string::npos);
    CHECK(text.find("Point 2: 300, 400, -1200\r\n") != std::string::npos);
}

CM_TEST(map_tools, the_way_is_drawn_with_the_length_of_each_leg) {
    CHECK(measure_signs({}, nullptr, L"").lines.empty());
    const std::vector<MapPoint> path{{0, 0, 0}, {1000, 0, 0}, {1000, 500, 0}};
    auto s = measure_signs(path, nullptr, L"");
    CHECK_EQ(s.markers.size(), size_t(3));   // the first has no name: the lines are its own
    CHECK(s.markers[0].label.empty() && s.markers[1].label == L"1,000 (25.4 m)" && s.markers[1].pos[0] == 500);
    CHECK_EQ(s.lines.size(), size_t(4));   // the way, the dots, and a dark rim under each
    CHECK(s.lines[0].points.size() == 3 && s.lines[1].points[2] == (MapPoint{1000, 500, -5}) && s.lines[0].width > s.lines[1].width && s.lines[3].points.size() == 6);
    // One point: only its dot. A place with a name beside it.
    s = measure_signs({{5, 6, 7}}, nullptr, L"");
    CHECK(s.lines.size() == 2 && s.lines[0].points.size() == 2);
    const MapPoint goal{1, 2, 3};
    s = measure_signs({}, &goal, L"Old Mill");
    CHECK(s.markers.size() == 2 && s.markers[1].label == L"Old Mill" && s.markers[1].near_too && s.lines.size() == 2);
}

CM_TEST(map_tools, the_ground_under_the_pointer_in_words) {
    cw::WorldScene s;
    s.extras.surfaces.attributes.resize(1);
    for (int i = 0; const char c : std::string("stone")) s.extras.surfaces.attributes[0].id |= static_cast<uint64_t>(c - 'a' + 1) << (5 * i++);
    s.collision.instances.resize(2);
    s.collision.instances[1].group = "obs";
    const cw::GroundTable t = cw::ground_table(s);
    cw::RayHit hit;
    hit.source = cw::HitSource::Collision;
    hit.thing = 0;
    hit.surface = 0;
    hit.normal[0] = hit.normal[1] = 0, hit.normal[2] = -1;   // up
    CHECK_EQ(ground_words(t, s, hit), std::string("Stone, 0\u00b0 steep"));
    hit.normal[0] = std::sin(1.0f), hit.normal[2] = -std::cos(1.0f);
    CHECK_EQ(ground_words(t, s, hit), std::string("Stone, 57\u00b0 steep: too steep to stand on"));
    hit.surface = cw::kNoSurface;
    CHECK(ground_words(t, s, hit).rfind(t.kinds[t.none].name, 0) == 0);
    hit.thing = 1;
    CHECK_EQ(ground_words(t, s, hit), std::string("A wall you can not see"));
}

CM_TEST(map_tools, nothing_is_open_without_a_map) {
    CHECK_EQ(shell::map_tools_stamp(), uint64_t(0));
    CHECK(!shell::map_tools_view().ready && shell::map_places().empty());
    CHECK(!shell::map_place_go(0) && !shell::map_point_go({1, 2, 3}).empty() && !shell::map_measure_copy());
}
