// The model of Tools > World map (castlemist/ui/shell_world_map.h): the view's arithmetic, which
// names and signs show at a zoom, the search, and a pick. A made-up world, no archive.

#include "test_framework.h"

#include "castlemist/ui/shell_world_map.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace fmt = castlemist::format;
namespace sh = castlemist::ui::shell;
using fmt::MarkerKind;
using fmt::WorldRect;

namespace {

bool close_to(double a, double b, double by = 1e-6) { return std::abs(a - b) <= by; }

constexpr WorldRect kWorld{0, 9000, 81920, 111000};

fmt::MapMarker marker(MarkerKind kind, const char* name, float x, float y, int32_t floor, std::vector<float> seen) {
    fmt::MapMarker m;
    m.kind = kind;
    m.id = 7;
    m.name = name;
    m.pos[0] = x;
    m.pos[1] = y;
    m.pos[2] = -50;
    m.floor = floor;
    std::copy(seen.begin(), seen.end(), m.seen);
    return m;
}

/// One floor, one map of 1,000 by 1,000 units with its corner at (10000, 20000).
fmt::WorldMap world() {
    fmt::WorldMap w;
    w.markers.all = {marker(MarkerKind::Waypoint, "Old Gate Waypoint", 2400, -2400, 1, {1, 1, 1, 1}),
                     marker(MarkerKind::Landmark, "Old Gate", 4800, -2400, 1, {1, 0, 0, 0}),
                     marker(MarkerKind::Waypoint, "Attic Waypoint", 7200, -2400, 2, {1, 1, 1, 1}),
                     marker(MarkerKind::Vista, "", 9600, -2400, 1, {1, 0, 0, 0}),
                     marker(MarkerKind::Area, "Gate Fields", 0, 0, fmt::MapMarker::kAnyFloor, {1, 0, 0, 0})};
    w.markers.all[4].outline = {{0, 0}, {12000, 0}, {12000, -12000}, {0, -12000}};
    w.markers.all[4].shift[0] = 100;
    fmt::WorldFloor f;
    f.number = 1;
    f.width = 81920;
    f.height = 114688;
    f.name = "Tyria (Surface)";
    f.view = kWorld;
    fmt::WorldPlace p;
    p.map_id = 15;
    p.map_file = 500;
    p.type = 5;
    p.name = "Gate Valley";
    p.level_min = 1;
    p.level_max = 15;
    p.world = {10000, 20000, 11000, 21000};
    p.ground = {0, -24000, 24000, 0};
    p.shown = true;
    p.markers = {0, 1, 3, 4};
    p.elsewhere = {2};
    f.places = {p};
    fmt::WorldLabel l;
    l.kind = fmt::WorldLabel::Kind::Map;
    l.name = "Gate Valley";
    l.x = 10500;
    l.y = 20500;
    l.seen[1] = l.seen[2] = l.seen[3] = 1;
    l.place = 0;
    f.labels = {l};
    w.floors = {f};
    return w;
}

} // namespace

CM_TEST(world_map_view, the_spot_under_the_mouse_stays) {
    sh::WorldView v{43000, 28000, 3, 1300, 700};
    for (const double notches : {1.0, 1.0, -2.0, 3.0, -1.0, 0.5}) {
        const double x = v.x + 900 * v.scale, y = v.y + 200 * v.scale;
        const sh::WorldView to = sh::zoomed(v, notches, 900, 200, kWorld);
        CHECK(close_to(to.x + 900 * to.scale, x) && close_to(to.y + 200 * to.scale, y));
        CHECK((to.scale < v.scale) == (notches > 0));
        CHECK(close_to(to.zoom(), v.zoom() - notches * fmt::kWorldNotch));
        v = to;
    }
}

CM_TEST(world_map_view, it_stops_at_the_ends_and_at_the_edge) {
    sh::WorldView v{43000, 28000, 3, 1300, 700};
    const sh::WorldView near_end = sh::zoomed(v, 100, 10, 10, kWorld), far_end = sh::zoomed(v, -100, 10, 10, kWorld);
    CHECK(close_to(near_end.scale, sh::kNearestScale));
    CHECK(close_to(far_end.scale, sh::farthest_scale(kWorld, 1300, 700)));
    CHECK(far_end.rect().y0 <= kWorld.y0 && far_end.rect().y1 >= kWorld.y1);   // all of it shows, in the middle
    CHECK(close_to(far_end.rect().y0 - kWorld.y0, kWorld.y1 - far_end.rect().y1));
    v.x = -5000;
    v.y = 200000;
    v = sh::inside_bounds(v, kWorld);
    CHECK(close_to(v.x, 0) && close_to(v.rect().y1, kWorld.y1));
    // A small world still goes out as far as the game does.
    CHECK(close_to(sh::farthest_scale({0, 0, 16384, 16384}, 1300, 900), 20));
    const sh::WorldView all = sh::showing(v, {10000, 20000, 11000, 21000}, kWorld);
    CHECK(all.rect().x0 < 10000 && all.rect().x1 > 11000 && all.rect().y0 < 20000 && all.rect().y1 > 21000);
}

CM_TEST(world_map_signs, each_zoom_shows_what_the_game_shows) {
    const fmt::WorldMap w = world();
    std::vector<sh::WorldText> texts;
    std::vector<sh::WorldIcon> icons;
    const WorldRect all{9000, 19000, 12000, 22000};
    const auto text = [&](const std::string& name) -> const sh::WorldText* {
        const auto it = std::find_if(texts.begin(), texts.end(), [&](const auto& t) { return t.text == name; });
        return it == texts.end() ? nullptr : &*it;
    };
    sh::world_signs(w, 0, all, 1, {}, texts, icons);   // zoom 0
    CHECK(!text("Gate Valley") && text("Gate Fields") && text("Old Gate"));
    CHECK(close_to(text("Gate Fields")->x, 10250 + 100) && close_to(text("Gate Fields")->y, 20250));   // the mean of the corners, and the shift
    CHECK_EQ(icons.size(), size_t{4});
    CHECK(close_to(icons.back().side, 64 * 0.65, 1e-3));   // a waypoint lies on top
    for (const sh::WorldIcon& i : icons) CHECK(close_to(i.strength, i.marker == 2 ? 0.4 : 1, 1e-6));   // the attic is on another floor

    sh::world_signs(w, 0, all, 3, {}, texts, icons);   // zoom 1
    CHECK(text("Gate Valley") && !text("Gate Fields") && !text("Old Gate"));
    CHECK_EQ(text("Gate Valley")->sub, std::string("1\xe2\x80\x93" "15"));
    CHECK_EQ(icons.size(), size_t{2});   // the two waypoints
    CHECK(close_to(icons[0].side, 64, 1e-3));

    sh::world_signs(w, 0, all, 180, {}, texts, icons);   // the whole world: farther than the game goes
    CHECK(icons.empty());
    for (const sh::WorldText& t : texts) CHECK(t.size >= 8);

    sh::WorldShow show;
    show.names = false;
    show.kinds[static_cast<size_t>(MarkerKind::Waypoint)] = false;
    sh::world_signs(w, 0, all, 1, show, texts, icons);
    CHECK(texts.empty());
    CHECK_EQ(icons.size(), size_t{2});
    sh::world_signs(w, 0, {0, 0, 5000, 5000}, 1, {}, texts, icons);
    CHECK(texts.empty() && icons.empty());
}

CM_TEST(world_map_signs, are_painted_into_one_picture) {
    std::map<uint32_t, sh::WorldMapTool::Picture> pictures;
    const auto plain = [](uint8_t r, uint8_t g, int w, int h) {
        sh::WorldMapTool::Picture p;
        p.w = w;
        p.h = h;
        for (int i = 0; i < w * h; ++i) p.px.insert(p.px.end(), {r, g, 0, 255});
        return p;
    };
    pictures[1] = plain(200, 0, 64, 64);
    pictures[2] = plain(0, 100, 16, 16);
    // Two units a pixel; the second lies over the first's corner, half as strong.
    const std::vector<sh::WorldIcon> icons = {{0, 0, 1, 1000, 1000, 32, 1}, {1, 0, 2, 1032, 1000, 16, 0.5f}, {2, 0, 9, 5000, 5000, 32, 1}};
    const sh::WorldSignSheet s = sh::paint_signs(icons, pictures, 2, 1);
    CHECK(s.w == 40 && s.h == 32);   // the third has no picture
    CHECK(close_to(s.at.x0, 968) && close_to(s.at.y0, 968) && close_to(s.at.x1, 1048) && close_to(s.at.y1, 1032));
    const auto at = [&](int x, int y) { return std::vector<int>(s.px.begin() + (y * s.w + x) * 4, s.px.begin() + (y * s.w + x) * 4 + 4); };
    CHECK(at(8, 16) == std::vector<int>({200, 0, 0, 255}));
    CHECK(at(28, 16) == std::vector<int>({100, 50, 0, 255}));
    CHECK(at(36, 16) == std::vector<int>({0, 100, 0, 128}));
    CHECK_EQ(at(36, 2)[3], 0);
    CHECK_EQ(sh::paint_signs(icons, pictures, 1, 2).w, 64 / 2 + 32 + 16);   // on a sharper screen
    CHECK_EQ(sh::paint_signs({}, pictures, 1, 1).w, 0);
}

CM_TEST(world_map_search, finds_maps_places_and_waypoints) {
    const sh::WorldSearch s(world());
    const auto found = s.find("  gate ");
    CHECK_EQ(found.size(), size_t{4});
    CHECK_EQ(found[0].name, std::string("Gate Valley"));   // a map first
    CHECK_EQ(found[0].line, std::string("Map, levels 1\xe2\x80\x93" "15"));
    CHECK_EQ(found[1].name, std::string("Gate Fields"));
    CHECK_EQ(s.find("way old").size(), size_t{1});
    CHECK_EQ(s.find("way old")[0].line, std::string("Waypoint, Gate Valley"));
    CHECK(s.find("").empty() && s.find("nowhere").empty());
    CHECK_EQ(s.find("gate", 2).size(), size_t{2});
    fmt::WorldMap one = world();
    one.floors[0].places[0].level_min = one.floors[0].places[0].level_max = 80;
    CHECK_EQ(sh::WorldSearch(one).find("gate valley")[0].line, std::string("Map, level 80"));
}

CM_TEST(world_map_tool, says_what_it_needs_without_an_archive) {
    sh::WorldMapTool::Host host;
    host.dat_path = [] { return std::string(); };
    sh::WorldMapTool tool(host);
    unsigned changed = 0;
    tool.on_change = [&](unsigned c) { changed |= c; };
    tool.resize(800, 600, 1);
    tool.start();
    CHECK(changed & sh::WorldMapTool::Status);
    CHECK_EQ(tool.status(), std::string("Open Gw2.dat first: the world map comes from it."));
    tool.zoom(1, 10, 10);
    tool.drag(5, 5);
    tool.click(10, 10);
    tool.open_3d();
    tool.fly_vista();
    tool.search("x");
    CHECK(!tool.tick() && tool.tiles().empty() && !tool.picked().any && tool.found().empty());
}

// The places of a prop, as dots; needs the archive for the world itself.
CM_TEST(world_map_tool, marks_the_places_of_a_prop) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat");
    const char* path = std::getenv("GW2_TEST_DAT");
    if (!path || !std::filesystem::exists(path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    sh::WorldMapTool::Host host;
    host.dat_path = [path] { return std::string(path); };
    host.picture = [](Gw2Dat&, uint32_t, int) { return sh::WorldMapTool::Picture(); };
    host.tile = [](std::vector<uint8_t>&&) -> std::shared_ptr<void> { return std::make_shared<int>(0); };
    sh::WorldMapTool tool(host);
    const auto wait = [&] {
        for (int i = 0; i < 6000 && tool.reading(); ++i) tool.tick(), Sleep(10);
        CHECK(!tool.reading() && tool.map());
    };
    std::vector<size_t> opened;
    sh::WorldMapTool::Spots s;
    s.name = "Barrel";
    s.map = "Queensdale";
    s.map_file = 192711;
    s.at = {{0, 0, 0}, {5000, 2000, 0}, {5001, 2000, 0}, {-9000, 8000, 0}};
    s.current = 1;
    s.open = [&](size_t i) { opened.push_back(i); };
    tool.show_spots(s);   // before anything is read
    tool.start();
    tool.resize(800, 600, 1);
    wait();
    const auto dots = [&] { return std::ranges::count_if(tool.icons(), [](const sh::WorldIcon& i) { return i.spot >= 0; }); };
    CHECK_EQ(dots(), ptrdiff_t{3});   // two lie on each other
    CHECK_EQ(tool.spots_line(), std::string("4 places of Barrel in Queensdale"));
    CHECK(tool.picked().spot == 1 && tool.picked().title == "Barrel" && tool.picked().line == "Place 2 of 4, Queensdale");
    CHECK(tool.sign_sheet().w > 0);
    for (const sh::WorldIcon& i : tool.icons()) {
        if (i.spot != 3) continue;
        const double x = (i.x - tool.view().x) / tool.view().scale, y = (i.y - tool.view().y) / tool.view().scale;
        CHECK(x > 0 && x < 800 && y > 0 && y < 600);   // all of them are in view
        tool.point(x, y, true);
        CHECK_EQ(tool.pointed(), std::string("Barrel"));
        tool.click(x, y);
        break;
    }
    CHECK_EQ(tool.picked().spot, 3);
    tool.open_3d();
    CHECK(opened == std::vector<size_t>{3});
    tool.clear_spots();
    CHECK(dots() == 0 && tool.spots_line().empty() && !tool.picked().any);

    s.map_file = 1;   // no map of the world
    s.map = "Somewhere";
    tool.show_spots(s);
    CHECK_EQ(tool.spots_line(), std::string("The world map has no place for Somewhere."));
    CHECK(dots() == 0 && !tool.picked().any);
}
