/// @file
/// @brief Tests for the Map window's markers without a window: what is shown for a map
///        (ui/detail/map_window_markers.h) and the marker list (ui/shell_map_markers.h).

#include "test_framework.h"

#include "castlemist/ui/shell_map_markers.h"
#include "detail/map_window_markers.h"
#include "detail/map_window_routes.h"

#include <cmath>
#include <limits>
#include <string>
#include <vector>

namespace cu = castlemist::ui;
namespace shell = castlemist::ui::shell;
namespace fmt = castlemist::format;
using fmt::MarkerKind;

namespace {

fmt::MapMarker marker(MarkerKind k, uint32_t id, const char* name, float x, float y, float z) {
    fmt::MapMarker m;
    m.kind = k;
    m.id = id;
    m.name = name;
    m.name_text = *name ? 1 : 0;
    m.pos[0] = x, m.pos[1] = y, m.pos[2] = z;
    return m;
}

/// One map: a waypoint, a vista, one heart that the game has twice, and an area around the first two.
fmt::MapMarkers sample() {
    fmt::MapMarkers m;
    m.all = {marker(MarkerKind::Waypoint, 239, "Shaemoor Waypoint", 100, 100, -500), marker(MarkerKind::Vista, 1385, "", 300, 300, -3000),
             marker(MarkerKind::Heart, 5, "Help the farmers", 5000, 0, -100), marker(MarkerKind::Heart, 5, "Help the farmers", 5010, 0, -100),
             marker(MarkerKind::Area, 61, "Shaemoor Fields", 500, 500, 0)};
    m.all[2].level = 2;
    m.all[2].outline = {{4900, -100}, {5100, -100}, {5000, 100}};
    m.all[3].outline = {{6000, 0}, {6100, 0}, {6000, 100}};
    m.all[4].level = 3;
    m.all[4].outline = {{0, 0}, {1000, 0}, {1000, 1000}, {0, 1000}};
    m.maps = {{15, 192711, 5, 0, {0, 1, 2, 3, 4}}};
    return m;
}

cu::MapWinMarkerSet built(const fmt::MapMarkers& m, float ground = -50) {
    return cu::build_marker_set(m, 192711, [=](float, float) { return ground; },
                                [](uint32_t) { return castlemist::render::WorldMarkerIcon{1, 1, {1, 2, 3, 4}}; });
}

} // namespace

CM_TEST(map_markers_view, a_map_and_its_markers) {
    const cu::MapWinMarkerSet s = built(sample());
    CHECK_EQ(s.rows.size(), size_t(4));   // the heart is one line of the list
    CHECK_EQ(s.draw->markers.size(), s.rows.size());
    CHECK_EQ(s.draw->lines.size(), size_t(3));   // and has both pieces of its ground
    CHECK_EQ(s.counts[static_cast<size_t>(MarkerKind::Heart)], 1);
    CHECK_EQ(s.rows[0].note, std::string("Shaemoor Fields"));
    CHECK_EQ(s.rows[0].link, std::string("[&BO8AAAA=]"));
    CHECK_EQ(s.rows[1].name, std::string("Vista"));
    CHECK_EQ(s.rows[1].pos[2], -3000.0f);   // it stands as high as it is
    CHECK_EQ(s.rows[2].note, std::string("level 2"));
    CHECK_EQ(s.rows[2].link, std::string());
    CHECK_EQ(s.rows[3].pos[2], -50.0f);   // an area lies on the ground
    CHECK(s.rows[3].reach > 700);
    CHECK_EQ(s.draw->markers[3].icon, -1);
    for (const auto& l : s.draw->lines) {
        CHECK(l.points.front() == l.points.back());   // closed
        for (const auto& p : l.points) CHECK_EQ(p[2], -70.0f);   // a little over the ground
    }
    // A map without terrain: the area is as high as the markers are in the middle.
    const cu::MapWinMarkerSet bare = built(sample(), std::numeric_limits<float>::quiet_NaN());
    CHECK(std::isfinite(bare.rows[3].pos[2]) && bare.rows[3].pos[2] < -100);
    CHECK(built({}).rows.empty());
}

CM_TEST(map_markers_view, routes_beside_the_markers) {
    fmt::RouteNet net;
    net.maps = {{15, 192711, 5}};
    net.points = {{{0, 0, -100}, 1, fmt::RoutePointKind::Main}, {{3937, 0, -100}, 1, fmt::RoutePointKind::Main}, {{3937, 3937, 400}, 2, {}}, {{9, 9, 9}, 1, {}}};
    net.links = {{0, 1, fmt::RouteKind::Main, {{1000, 0, -100}, {3000, 0, -100}}}, {1, 2, fmt::RouteKind::OneWay, {}}};
    cu::MapWinMarkerSet s = built(sample());
    const size_t rows = s.rows.size(), lines = s.draw->lines.size();
    cu::add_routes(s, net);
    // A row for each way and each point something leads to; the row's place is its marker's.
    CHECK_EQ(s.rows.size(), rows + 5);
    CHECK_EQ(s.draw->markers.size(), s.rows.size());
    CHECK_EQ(s.counts[static_cast<size_t>(MarkerKind::Route)], 2);
    CHECK_EQ(s.rows[rows].name + ", " + s.rows[rows].note, std::string("Main way, 100 m"));
    CHECK_EQ(s.rows[rows + 1].note.substr(s.rows[rows + 1].note.find(',')), std::string(", from floor 1 to 2"));
    CHECK_EQ(s.rows[rows + 3].note, std::string("floor 1, 2 ways"));
    // In the view: a line for the pointer for each row, and one line for each kind and for the points.
    size_t quiet = 0, seen = 0;
    for (size_t i = lines; i < s.draw->lines.size(); ++i) {
        const auto& l = s.draw->lines[i];
        CHECK(l.apart && l.points.size() % 2 == 0 && l.quiet == (l.marker >= 0));
        ++(l.quiet ? quiet : seen);
    }
    CHECK_EQ(quiet, size_t(5));
    CHECK_EQ(seen, size_t(3));
    CHECK_EQ(s.draw->lines[lines].points.size(), size_t(6));        // point, line, point
    CHECK_EQ(s.draw->lines[lines + 1].points.size(), size_t(6));    // with an arrow head
    for (size_t i = rows; i < s.draw->markers.size(); ++i) CHECK(s.draw->markers[i].quiet);
    // A ground without routes stays as it was.
    cu::MapWinMarkerSet bare = built(sample());
    cu::add_routes(bare, {});
    CHECK_EQ(bare.rows.size(), rows);
}

CM_TEST(map_markers_view, the_spectator_views) {
    std::vector<fmt::MapView> views;
    for (int i = 0; i < 11; ++i) views.push_back({549, {100.0f * static_cast<float>(i), 0, -900}, {100.0f * static_cast<float>(i), 800, -100}});
    cu::MapWinMarkerSet s = built(sample());
    const size_t rows = s.rows.size();
    cu::add_views(s, views);
    CHECK_EQ(s.rows.size(), rows + 11);
    CHECK_EQ(s.draw->markers.size(), s.rows.size());
    CHECK_EQ(s.counts[static_cast<size_t>(MarkerKind::Spectator)], 11);
    CHECK_EQ(s.rows[rows + 1].name, std::string("View 2"));
    CHECK(s.rows[rows + 1].look_at && (*s.rows[rows + 1].look_at)[1] == 800.0f && s.rows[rows + 1].pos[2] == -900.0f);
    CHECK(!s.rows[0].look_at);
    // The list keeps their order: View 2 comes before View 10.
    shell::MapMarkerTree t;
    t.set({{9, shell::MapMarkerKind::Spectator, -1, "View 10", ""}, {1, shell::MapMarkerKind::Spectator, -1, "View 2", ""}});
    CHECK_EQ(t.row_of(1), 1);
    CHECK_EQ(t.row_of(9), 2);
}

CM_TEST(map_markers_view, a_locked_name_says_so) {
    fmt::MapMarkers m = sample();
    m.all[0].name.clear();
    m.all[0].locked = true;
    m.all[0].name_text = 1822;
    CHECK_EQ(built(m).rows[0].name, std::string("Locked (text 1822)"));
}

CM_TEST(map_markers_view, the_area_you_are_in) {
    const cu::MapWinMarkerSet s = built(sample());
    const float in[3] = {500, 500, -300}, beside[3] = {2000, 500, -300}, above[3] = {500, 500, -30000};
    CHECK_EQ(cu::marker_area_of(s, in), 3);
    CHECK_EQ(cu::marker_area_of(s, beside), -1);
    CHECK_EQ(cu::marker_area_of(s, above), -1);   // over the whole map you are in none
}

CM_TEST(map_markers_view, the_saved_button) {
    CHECK(cu::mapwin_markers_from_pref(std::nullopt) && !cu::mapwin_markers_from_pref(0ul) && cu::mapwin_markers_from_pref(1ul));
    const uint32_t routes = 1u << static_cast<int>(MarkerKind::Route) | 1u << static_cast<int>(MarkerKind::Spectator);
    CHECK_EQ(cu::mapwin_marker_kinds_from_pref(std::nullopt), ~routes);   // the routes and the views are off at first
    CHECK_EQ(cu::mapwin_marker_kinds_from_pref(4ul), ~(4u | routes));
    for (const uint32_t kinds : {~0u, ~routes, routes, ~(4u | routes)}) CHECK_EQ(cu::mapwin_marker_kinds_from_pref(cu::mapwin_marker_kinds_to_pref(kinds)), kinds);
}

CM_TEST(map_markers_view, the_list) {
    using K = shell::MapMarkerKind;
    shell::MapMarkerTree t;
    t.set({{0, K::Vista, 0, "Vista", "Shaemoor Fields"}, {1, K::Waypoint, 1, "shaemoor Waypoint", "Shaemoor Fields"},
           {2, K::Waypoint, 1, "Heartwood Waypoint", "Heartwood"}});
    // Two headings with their markers by name.
    CHECK_EQ(t.rows().size(), size_t(5));
    CHECK(t.rows()[0].head && t.rows()[0].kind == K::Waypoint && t.rows()[0].count == 2);
    CHECK_EQ(t.row_of(2), 1);
    CHECK_EQ(t.row_of(1), 2);
    CHECK_EQ(t.row_of(0), 4);
    t.toggle(K::Waypoint);
    CHECK_EQ(t.rows().size(), size_t(3));
    CHECK_EQ(t.rows()[0].count, 2);
    CHECK_EQ(t.row_of(1), -1);
    CHECK_EQ(t.reveal(1), 2);
    // Words of the name, the area and the kind, in any case.
    t.toggle(K::Waypoint);
    t.set_filter("SHAEMOOR way");
    CHECK_EQ(t.matches(), size_t(1));
    CHECK_EQ(t.rows().size(), size_t(2));   // the filter opens the kinds
    t.set_filter("vistas");
    CHECK_EQ(t.matches(), size_t(1));
    t.set_filter("nothing like it");
    CHECK(t.rows().empty());
}
