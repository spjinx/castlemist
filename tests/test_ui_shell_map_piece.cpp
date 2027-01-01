// Map Window > Export a piece (castlemist/ui/shell_map_piece.h): the rectangle under the mouse, the drawing of the
// map, the texts, and the tool on a real map when there is an archive.

#include "test_framework.h"

#include "castlemist/format/struct_template.h"
#include "castlemist/ui/shell_map_piece.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace sh = castlemist::ui::shell;
namespace cw = castlemist::world;
using Grip = sh::PieceChooser::Grip;

namespace {

bool near_to(double a, double b, double by = 1e-6) { return std::fabs(a - b) <= by; }

/// A map of 10,000 by 8,000 units in a pane of 500 by 400: 20.8 units a pixel.
sh::PieceChooser chooser() {
    sh::PieceChooser c;
    const float map[4] = {-5000, -3000, 5000, 5000};
    c.set_map(map);
    c.resize(500, 400);
    return c;
}

void drag(sh::PieceChooser& c, double x0, double y0, double x1, double y1) {
    c.press(c.px_x(x0), c.px_y(y0));
    c.move(c.px_x((x0 + x1) / 2), c.px_y((y0 + y1) / 2));
    c.move(c.px_x(x1), c.px_y(y1));
    c.release();
}

} // namespace

CM_TEST(ui_shell_map_piece, the_view) {
    sh::PieceChooser c = chooser();
    CHECK(c.ready());
    CHECK(near_to(c.scale(), 20.8));
    CHECK(near_to(c.map_x(250), 0, 1e-3));      // the middle of the map in the middle of the pane
    CHECK(near_to(c.map_y(200), 1000, 1e-3));
    CHECK(c.map_y(0) > c.map_y(400));           // north is up
    const double x = c.map_x(100), y = c.map_y(50);
    c.zoom(5, 100, 50);
    CHECK(c.scale() < 8);
    CHECK(near_to(c.map_x(100), x, 1e-3));
    CHECK(near_to(c.map_y(50), y, 1e-3));
    c.pan(100000, 0);                            // never off the map
    CHECK(c.map_x(500) > -5000);
    c.zoom(-100, 250, 200);
    CHECK(near_to(c.scale(), 20.8));
    c.zoom(1000, 250, 200);
    CHECK(c.scale() >= 0.5);
}

CM_TEST(ui_shell_map_piece, drawn_with_the_mouse) {
    sh::PieceChooser c = chooser();
    CHECK(c.grip(250, 200) == Grip::Outside);
    c.press(250, 200);                           // a click alone draws nothing
    c.release();
    CHECK_FALSE(c.rect().has_value());
    drag(c, 1000, 2000, -1000, 400);             // from the north-east corner to the south-west one
    CHECK(c.rect().has_value());
    CHECK(*c.rect() == (cw::PieceRect{-1000, 400, 1000, 2000}));
    CHECK(c.grip(c.px_x(0), c.px_y(1000)) == Grip::Inside);
    CHECK(c.grip(c.px_x(-1000), c.px_y(1000)) == Grip::W);
    CHECK(c.grip(c.px_x(1000), c.px_y(2000)) == Grip::NE);
    CHECK(c.grip(c.px_x(0), c.px_y(400)) == Grip::S);
    drag(c, 0, 1000, 500, 1100);                 // moved
    CHECK(*c.rect() == (cw::PieceRect{-500, 500, 1500, 2100}));
    drag(c, 1500, 1000, 2000, 1000);             // the east edge pulled
    CHECK(*c.rect() == (cw::PieceRect{-500, 500, 2000, 2100}));
    drag(c, -500, 1000, 2500, 1000);             // the west edge pulled over the east one
    CHECK(*c.rect() == (cw::PieceRect{2000, 500, 2500, 2100}));
    drag(c, 2250, 1000, 9000, 9000);             // stays on the map, and keeps its size
    CHECK(*c.rect() == (cw::PieceRect{4500, 3400, 5000, 5000}));
    c.press(c.px_x(-4000), c.px_y(-2000));       // a click beside it keeps it
    c.release();
    CHECK(c.rect().has_value());
}

CM_TEST(ui_shell_map_piece, typed_and_around) {
    sh::PieceChooser c = chooser();
    c.around(0.4, 1000, 400);
    CHECK(*c.rect() == (cw::PieceRect{-200, 800, 200, 1200}));
    c.around(4990, 1000, 400);                   // pushed back into the map
    CHECK(*c.rect() == (cw::PieceRect{4600, 800, 5000, 1200}));
    c.around(0, 0, 1e9);                         // all of it at most
    CHECK(*c.rect() == (cw::PieceRect{-5000, -3000, 5000, 5000}));
    CHECK_FALSE(c.set_rect({9000, 9000, 9500, 9500}));
    CHECK(c.set_rect({10, 10, 10.5f, 10.5f}));   // never nothing
    CHECK((*c.rect())[2] - (*c.rect())[0] >= 4);
    c.show_rect();
    CHECK(near_to((c.map_x(0) + c.map_x(500)) / 2, 12, 2));
}

CM_TEST(ui_shell_map_piece, the_drawing) {
    cw::WorldScene s;
    s.terrain.present = true;
    s.terrain.chunksX = 2;
    s.terrain.chunksY = 1;
    for (int cx = 0; cx < 2; ++cx) {
        cw::TerrainChunk t;
        t.cx = cx;
        t.samples = 5;
        t.rect[0] = cx * 400.f; t.rect[2] = t.rect[0] + 400; t.rect[1] = 0; t.rect[3] = 400;
        t.heights.assign(25, cx ? 300.f : -300.f);   // the east half is under water
        t.holes.assign(16, 0);
        if (!cx) t.holes[0] = 1;                     // the north-west tile
        s.terrain.chunks.push_back(t);
    }
    s.water.hasPlane = true;
    cw::PropInstance p;
    p.world[12] = 250; p.world[13] = 50;
    s.props.push_back(p);
    const std::vector<uint8_t> px = sh::draw_map_from_above(s, {0, 0, 800, 400}, 80, 40);
    CHECK_EQ(px.size(), size_t(80 * 40 * 4));
    const auto at = [&](int x, int y) { return &px[size_t(y * 80 + x) * 4]; };
    CHECK(at(60, 20)[2] > at(60, 20)[0]);            // blue
    CHECK(at(20, 20)[1] > at(20, 20)[2]);            // green
    CHECK_EQ(int(at(3, 3)[0]), 34);                  // a hole
    CHECK(at(25, 34)[0] > at(20, 20)[0] + 20);       // a dot
    CHECK_EQ(int(at(0, 39)[3]), 255);
}

CM_TEST(ui_shell_map_piece, the_words) {
    CHECK(sh::piece_size_text({0, 0, 3937, 1968.5f}) == "100 x 50 m");
    CHECK(sh::piece_size_text({0, 0, 98.425f, 196.85f}) == "2.5 x 5.0 m");
    cw::PieceCounts few, many;
    few.props = 10; few.models = 5; few.tiles = 100;
    many.props = 10000; many.models = 2000; many.tiles = 400000; many.plants = 100000;
    CHECK(sh::piece_disk_bytes(few, true) > sh::piece_disk_bytes(few, false));
    CHECK(sh::piece_disk_bytes(many, true) > 10 * sh::piece_disk_bytes(few, true));
}

CM_TEST(ui_shell_map_piece, on_a_real_map) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat");
    const char* path = std::getenv("GW2_TEST_DAT");
    if (!path || !std::filesystem::exists(path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    std::string err;
    if (const char* t = std::getenv("GW2_TEST_TEMPLATE")) castlemist::tpl::load_from_file(t, err);
    if (!castlemist::tpl::get_or_auto_load()) SKIP_NO_DATA("needs the struct template (GW2_TEST_TEMPLATE)");

    sh::MapPieceTool::Host host;
    std::string words;
    int exports = 0;
    host.dat_path = [path] { return std::string(path); };
    host.words = [&](uint32_t) { return words; };
    host.camera = [](uint32_t, float pos[3]) { pos[0] = 0, pos[1] = 0, pos[2] = 0; return true; };
    host.start_export = [&](uint32_t file, const cw::PieceRect&, bool middle, bool unity) { exports += file == 1151420 && middle && !unity; };
    sh::MapPieceTool tool(1151420, host);
    unsigned changes = 0;
    tool.on_change = [&](unsigned c) { changes |= c; };
    tool.chooser.resize(400, 400);
    const auto wait = [&](const std::function<bool()>& done) {
        for (int i = 0; i < 6000 && !done(); ++i) {
            Sleep(10);
            tool.tick();
        }
        CHECK(done());
    };
    tool.start();
    CHECK(tool.reading());
    wait([&] { return !tool.reading() && tool.picture() != nullptr; });
    CHECK(tool.ready());
    CHECK_FALSE(tool.can_export());                      // no rectangle yet
    CHECK(tool.status() == "Draw a rectangle on the map.");
    CHECK(tool.around_camera(120));
    CHECK(tool.holds_text() == "Counting...");
    wait([&] { return !tool.counting(); });
    std::printf("    %s; %s; %s\n", tool.title().c_str(), tool.holds_text().c_str(), tool.disk_text().c_str());
    CHECK(tool.can_export());
    CHECK_EQ(tool.counts()->props > 0, true);
    tool.export_piece(true, false);
    CHECK_EQ(exports, 1);
    const size_t normal = tool.counts()->props;
    words = "all";                                       // another choice in the Map Window: counted again
    tool.tick();
    CHECK(tool.reading());
    wait([&] { return !tool.reading() && !tool.counting() && tool.counts(); });
    CHECK(tool.counts()->props >= normal);
    CHECK(changes == 7u);
}
