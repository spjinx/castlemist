/// @file
/// @brief The boxes of light (src/render/world_volume_lights.h) and the panes in doorways (world_portal_lights.h) of a
///        map, against numbers worked out by hand. All pictures are made up here.

#include "detail/mesh_bake.h"
#include "light_fixture.h"
#include "world_portal_lights.h"
#include "world_volume_lights.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <thread>
#include <vector>

using namespace castlemist::render;
using namespace light_fixture;

namespace {

std::vector<uint8_t> dds(uint32_t w, uint32_t h, uint32_t bits, const std::vector<uint8_t>& points) {
    std::vector<uint8_t> f(128);
    const auto put = [&](size_t at, uint32_t v) { std::memcpy(&f[at], &v, 4); };
    std::memcpy(f.data(), "DDS ", 4);
    put(4, 124); put(12, h); put(16, w); put(76, 32); put(80, bits == 32 ? 0x41 : 0x20000); put(88, bits);
    if (bits == 32) { put(92, 0xff0000); put(96, 0xff00); put(100, 0xff); put(104, 0xff000000u); }
    else put(92, 0xff);
    f.insert(f.end(), points.begin(), points.end());
    return f;
}

/// A cube of 112 around (100, 0, 0): cells of 8, 16 along each side with the rim, two layers beside each other.
struct Box {
    static constexpr int kSide = 152, kBricks = 8, kThereW = 5, kThereH = 19;
    std::vector<uint8_t> color = std::vector<uint8_t>(kSide * kSide * 4), way = color, bricks = std::vector<uint8_t>(kBricks * kBricks * 4), there = std::vector<uint8_t>(kThereW * kThereH, 255);
    MapVolumeLight v;
    Box() {
        v.position[0] = 100;
        for (float& e : v.extents) e = 56;
        v.intensities[0] = 1; v.intensities[1] = 0.5f;
        v.pack[0] = 32; v.pack[1] = 128; v.pack[2] = 16; v.pack[3] = 7;
        v.images.resize(4);
        for (uint32_t k = 0; k < 4; ++k) v.images[k].file = 10 + k;
        // From -x: (2 x 64 / 255 - 1) = -0.498, and 0.251 from everywhere.
        for (size_t i = 0; i < way.size(); i += 4) way[i] = way[i + 1] = 128, way[i + 2] = 64, way[i + 3] = 64;
    }
    void paint(int bx, int by, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
        for (int y = 8 * by; y < 8 * by + 8; ++y)
            for (int x = 8 * bx; x < 8 * bx + 8; ++x) {
                const uint8_t c[4] = {b, g, r, a};
                std::copy_n(c, 4, &color[static_cast<size_t>(y * kSide + x) * 4]);
            }
    }
    WorldVolumeLights::Read read() const {
        return [this](uint32_t file) {
            return file == 10 ? dds(kSide, kSide, 32, color) : file == 11 ? dds(kSide, kSide, 32, way)
                 : file == 12 ? dds(kBricks, kBricks, 32, bricks) : file == 13 ? dds(kThereW, kThereH, 8, there) : std::vector<uint8_t>{};
        };
    }
};

WorldVolumeLights::Frame frame_of(const Wall& wall, const WorldCamera& cam) {
    WorldVolumeLights::Frame f;
    f.dev = wall.d.dev.Get(); f.ctx = wall.d.ctx.Get(); f.cam = &cam; f.planes = wall.planes; f.w = kW; f.h = kH;
    f.target = wall.target.Get(); f.normals = wall.normals.Get(); f.depth = wall.depth.Get();
    return f;
}

constexpr float kFirst[4] = {0.25f, 0, 0, 0.5f};

} // namespace

CM_TEST(world_lights, a_box_of_light_and_its_cells) {
    VolumeGrid g;
    CHECK(volume_grid(Box{}.v, g));
    CHECK_EQ(g.cell, 8.0f);
    CHECK_EQ(g.start[0], 36.0f);
    CHECK_EQ(g.cells[2], 16.0f);
    CHECK_EQ(g.columns, 2.0f);
    MapVolumeLight hall;                       // 7,168 long, 1,536 high, 226 cells along the longest side
    hall.extents[0] = 3584; hall.extents[1] = 2560; hall.extents[2] = 768;
    hall.pack[0] = 2260; hall.pack[1] = 5200; hall.pack[2] = 226;
    CHECK(volume_grid(hall, g));
    CHECK_EQ(g.cell, 32.0f);
    CHECK_EQ(g.columns, 10.0f);
    CHECK_NEAR(g.cells[2], 226.0 * 1600 / 7232, 1e-3);
    hall.extents[0] = 9000;                    // the game stops at 9,216 a side
    CHECK(volume_grid(hall, g));
    CHECK_EQ(g.hi[0], 4608.0f);
    hall.extents[1] = NAN;
    CHECK_FALSE(volume_grid(hall, g));
    hall.extents[1] = 10; hall.pack[2] = 1;
    CHECK_FALSE(volume_grid(hall, g));
}

CM_TEST(world_lights, a_box_of_light_shines_on_what_is_in_it) {
    const Device d = warp();
    Box box;
    // Next to the middle the cell is (8, 7.9, 8.1). Three quarters of a layer lower: layers 7 and 8. Those are at column
    // 1, row 3 and at column 0, row 4, so in brick (3, 8), which the brick picture sends one to the right, and (1, 10).
    box.bricks[3 * 4 + 2] = 1;
    box.paint(4, 8, 200, 100, 0, 128);
    box.paint(1, 10, 0, 100, 200, 128);
    WorldVolumeLights lights;
    lights.read_with(box.read());
    lights.set({box.v});
    CHECK_EQ(lights.known(), 1);
    const float here[2] = {0, 0};
    lights.settle(here);
    const WorldCamera cam;
    const Wall wall(d, cam, 100, 0, kFirst);
    WorldVolumeLights::Frame f = frame_of(wall, cam);
    CHECK_EQ(lights.draw(f), 1);
    CHECK_FALSE(lights.busy());
    const std::vector<float> px = wall.pixels();
    const float* mid = pixel(px, kW / 2, kH / 2);
    float p[3];
    wall_at(cam, 100, kW / 2, kH / 2, p);
    const double upper = (p[2] + 64) / 8 - 0.75 - 7;            // how much of layer 8
    CHECK(upper > 0.05 && upper < 0.95);
    const double k = (1 - 2 * 64 / 255.0) + 64 / 255.0, light = 4 * 128 / 255.0 * k;
    CHECK_NEAR(mid[0], 0.25 + light * (1 - upper) * 200 / 255, 0.01);
    CHECK_NEAR(mid[1], light * 100 / 255, 0.01);
    CHECK_NEAR(mid[2], light * upper * 200 / 255, 0.01);
    CHECK_EQ(mid[3], 0.5f);                                     // it has no shine
    // By night half of it.
    const Wall night(d, cam, 100, 0, kFirst);
    f = frame_of(night, cam);
    f.day = 0;
    lights.draw(f);
    CHECK_NEAR(pixel(night.pixels(), kW / 2, kH / 2)[1], mid[1] / 2, 1e-3);
    // Outside the box nothing, and nothing where the last picture says so.
    const Wall behind(d, cam, 170, 0, kFirst);
    f = frame_of(behind, cam);
    lights.draw(f);
    for (int y = 0; y < kH; ++y) CHECK_EQ(pixel(behind.pixels(), kW / 2, y)[1], 0.0f);
    box.there[8 * Box::kThereW + 3] = 0;
    lights.set({box.v});
    lights.settle(here);
    const Wall hole(d, cam, 100, 0, kFirst);
    f = frame_of(hole, cam);
    CHECK_EQ(lights.draw(f), 1);
    CHECK_EQ(pixel(hole.pixels(), kW / 2, kH / 2)[1], 0.0f);
    // Far away it is off.
    f.at[0] = 40000;
    f.still = true;
    CHECK_EQ(lights.draw(f), 0);
}

CM_TEST(world_lights, a_box_of_light_is_read_on_its_own_and_comes_in_a_second) {
    const Device d = warp();
    Box box, broken;
    for (int y = 0; y < 19; ++y)
        for (int x = 0; x < 19; ++x) box.paint(x, y, 255, 255, 255, 64);
    for (auto& i : broken.v.images) i.file += 100;
    WorldVolumeLights lights;
    lights.read_with(box.read());
    lights.set({broken.v, box.v});
    CHECK_EQ(lights.known(), 2);
    const WorldCamera cam;
    double now = 5;
    const auto frame = [&](double seconds) {
        const Wall wall(d, cam, 100, 0, kFirst);
        WorldVolumeLights::Frame f = frame_of(wall, cam);
        f.now = now += seconds;
        lights.draw(f);
        return pixel(wall.pixels(), kW / 2, kH / 2)[1];
    };
    CHECK_EQ(frame(0), 0.0f);
    CHECK(lights.busy());
    float first = 0;
    for (int i = 0; i < 2000 && first == 0; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        first = frame(0.1);
    }
    CHECK(first > 0);
    for (int i = 0; i < 12; ++i) frame(0.1);
    const float full = frame(0);
    CHECK_NEAR(first / full, 0.1, 1e-3);
    CHECK_FALSE(lights.busy());
    CHECK_EQ(lights.shown(), 1);
}

CM_TEST(world_lights, a_pane_in_a_doorway_is_brighter_from_one_side) {
    MapPortalLight pane;
    pane.points = {50, -200, -200, 50, 200, -200, 50, 200, 200, 50, -200, 200};
    pane.data = {{25, 100, 1, 0.25f}, {25, 100, 3, -2}};
    const std::vector<PortalVtx> v = portal_panes({pane}, 1);
    CHECK_EQ(v.size(), size_t(6));
    // The corners turn from +y to +z; the normal is the other way round, to -x: the camera is in front.
    CHECK_NEAR(v[0].nrm[0], -1, 1e-6);
    const float eye[3] = {0, 0, 0}, ahead[3] = {1, 0, 0};
    PortalVtx mid = v[0];
    mid.pos[1] = mid.pos[2] = 0;
    // 50 behind the pane, half of 100: eased 0.5. Half way from 0.5 to 1 is 0.75, so 1.5 times as bright.
    CHECK_NEAR(portal_light_at(mid, eye, ahead, 100), 1.5, 1e-6);
    CHECK_NEAR(portal_light_at(mid, eye, ahead, 40), 1, 1e-6);      // something is in front of it
    mid.nrm[0] = 1;
    CHECK_NEAR(portal_light_at(mid, eye, ahead, 1000), 0.5, 1e-6);  // from behind: 2 x 0.25
    CHECK_NEAR(portal_panes({pane}, 0.5f)[0].side[0], 2, 1e-6);
    CHECK_NEAR(portal_panes({pane}, 0)[0].side[1], 0.025, 1e-6);    // as dark as it gets
    MapPortalLight broken = pane;
    broken.points[4] = NAN;
    CHECK(portal_panes({broken, MapPortalLight{}}, 1).empty());

    const Device d = warp();
    const WorldCamera cam;
    const float grey[4] = {0.25f, 0.25f, 0.25f, 1};
    const auto draw = [&](const MapPortalLight& p, float fog) {
        const Wall wall(d, cam, 100, 0, grey);
        WorldPortalLights panes;
        panes.set({p});
        WorldPortalLights::Frame f;
        f.dev = d.dev.Get(); f.ctx = d.ctx.Get(); f.cam = &cam; f.w = kW; f.h = kH;
        f.fogStart = fog; f.fogEnd = fog + 10;
        f.target = wall.target.Get(); f.depth = wall.depth.Get();
        CHECK_EQ(panes.draw(f), 1);
        const std::vector<float> px = wall.pixels();
        CHECK_EQ(pixel(px, kW / 2, kH / 2)[3], 1.0f);
        return pixel(px, kW / 2, kH / 2)[0];
    };
    CHECK_NEAR(draw(pane, 1000), 0.375, 2e-3);
    CHECK_NEAR(draw(pane, 10), 0.25, 1e-4);                         // gone in the fog
    std::swap(pane.points[4], pane.points[10]);
    std::swap(pane.points[5], pane.points[11]);                     // the corners the other way round
    CHECK_NEAR(draw(pane, 1000), 0.25 * 2 * (0.5 + 0.5 * -0.25), 2e-3);
}
