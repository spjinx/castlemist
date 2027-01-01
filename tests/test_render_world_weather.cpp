/// @file
/// @brief A map's own particles (src/render/world_weather.h): which fields count, where and at what hour, their tile, and
///        that Effects draws them.

#include "render_view_device.h"
#include "test_framework.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/render/world_prep.h"
#include "castlemist/render/world_view.h"
#include "castlemist/world/world_scene.h"
#include "world_weather.h"

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <string>
#include <vector>

using namespace castlemist::render;

namespace {

/// Snow as map 187611 has it, larger: seen from anywhere.
MapField snow() {
    MapField f;
    f.name = "Snow_0";
    f.particleCount = 3000;
    f.extent = 800;
    f.texFile = 42;
    f.flags = 0x46;
    f.type = 1;
    f.fieldDirection[2] = 2;
    f.opacity[0] = f.opacity[1] = 1;
    f.scaleX[0] = f.scaleX[1] = f.scaleY[0] = f.scaleY[1] = 8;
    f.speed[0] = f.speed[1] = f.deviationSpeed[0] = f.deviationSpeed[1] = 0.5f;
    f.deviation = 30;
    return f;
}

using Sky = castlemist::model::Extractor::MapSky;
using Zone = castlemist::model::Extractor::MapEnvZone;

/// A square drum of 200 around @p x, with @p fields fields of its own.
Zone zone_at(float x, size_t fields) {
    Zone z;
    Zone::ShapeInfo s;
    s.type = 2;
    s.height = 1000;
    s.center[0] = x;
    z.shapeInfo.push_back(s);
    z.shapes.push_back({{x - 100, -100}, {x + 100, -100}, {x + 100, 100}, {x - 100, 100}});
    z.particleFields.assign(fields, snow());
    return z;
}

} // namespace

CM_TEST(world_weather, takes_the_fields_of_day_night_and_water) {
    CHECK(weather_field_ok(snow()));
    const auto bad = [](auto change) { MapField f = snow(); change(f); return !weather_field_ok(f); };
    CHECK(bad([](MapField& f) { f.extent = 0; }));
    CHECK(bad([](MapField& f) { f.texFile = 0; }));
    CHECK(bad([](MapField& f) { f.particleCount = 0; }));
    CHECK(bad([](MapField& f) { f.type = 4; }));
    CHECK(bad([](MapField& f) { f.flags |= 0x10; }));   // a layer without a thickness
    CHECK(bad([](MapField& f) { f.flags = 0x40; }));    // at no time
    CHECK_FALSE(bad([](MapField& f) { f.flags = 0x48; }));   // only under water
    CHECK(bad([](MapField& f) { f.flags = 0x06; }));    // no blend
    CHECK_FALSE(bad([](MapField& f) { f.type = 3; }));
    CHECK_FALSE(bad([](MapField& f) { f.flags |= 0x10; f.depth = 18; }));
    CHECK_FALSE(bad([](MapField& f) { f.flags = 0x86; }));
    CHECK(bad([](MapField& f) { f.speed[1] = std::numeric_limits<float>::infinity(); }));
    CHECK_EQ(field_visibility(0x46, 1, -500, false), 1.0f);
    CHECK_EQ(field_visibility(0x46, 0.5f, -500, false), 1.0f);
    CHECK_EQ(field_visibility(0x44, 1, -500, false), 0.0f);
    CHECK_EQ(field_visibility(0x44, 0.25f, -500, false), 0.75f);   // dusk: both, by the hour
    CHECK_EQ(field_visibility(0x44, 0, -500, false), 1.0f);
    CHECK_EQ(field_visibility(0x42, 0, -500, false), 0.0f);
    CHECK_EQ(field_visibility(0x42, 0.25f, -500, false), 0.25f);
    CHECK_EQ(field_visibility(0x48, 0, -500, false), 0.0f);        // only under water
    CHECK_EQ(field_visibility(0x46, 1, 5, false), 0.25f);          // near height 0
    CHECK_EQ(field_visibility(0x56, 1, 5, false), 1.0f);           // but not a layer
    // With the camera under water: its own ones at any hour, and no other.
    for (const float day : {0.0f, 1.0f}) {
        CHECK_EQ(field_visibility(0x48, day, 500, true), 1.0f);
        CHECK_EQ(field_visibility(0x46, day, 500, true), 0.0f);
        CHECK_EQ(field_visibility(0x4E, day, 500, true), 1.0f);
    }
    CHECK_EQ(field_visibility(0x48, 1, 5, true), 0.25f);
}

CM_TEST(world_weather, a_zone_brings_its_own_fields) {
    Sky sky;
    sky.zones = {zone_at(0, 2), zone_at(1000, 0)};
    const float in[3] = {0, 0, 0}, plain[3] = {1000, 0, 0}, out[3] = {5000, 0, 0};
    auto s = field_shares(sky, env_parts(sky, in), 1);
    CHECK_EQ(s.size(), size_t(1));
    if (!s.empty()) { CHECK_EQ(s[0].zone, 0); CHECK_NEAR(s[0].share, 1, 1e-4f); }
    for (const float* p : {plain, out}) {   // a zone without a list keeps the map's
        s = field_shares(sky, env_parts(sky, p), 1);
        CHECK_EQ(s.size(), size_t(1));
        if (!s.empty()) { CHECK_EQ(s[0].zone, -1); CHECK_NEAR(s[0].share, 1, 1e-4f); }
    }
    // The textures of all lists are asked for, each once.
    castlemist::world::WorldScene w;
    w.environment.sky = sky;
    w.environment.sky.zones[0].particleFields[1].texFile = 43;
    CHECK_EQ(world_weather_texture_ids(w).size(), size_t(2));
}

// A second block over a zone: known to come with the night in one place, left out everywhere else.
CM_TEST(world_weather, the_cemetery_mist_comes_at_night) {
    Sky sky;
    sky.zones = {zone_at(0, 0), Zone{}};
    sky.zones[0].guid = 1264262924709528586ull;
    sky.zones[0].bindTarget = sky.zones[1].guid = 77;
    sky.zones[1].type = 3;
    sky.zones[1].particleFields = {snow()};
    CHECK_EQ(laid_over(sky, sky.zones[0], 0), 1);
    CHECK_EQ(laid_over(sky, sky.zones[0], 0.5f), -1);
    CHECK_EQ(laid_over(sky, sky.zones[0], 1), -1);
    const float in[3] = {0, 0, 0};
    auto s = field_shares(sky, env_parts(sky, in), 0);
    CHECK_EQ(s.size(), size_t(1));
    if (!s.empty()) CHECK_EQ(s[0].zone, 1);
    s = field_shares(sky, env_parts(sky, in), 1);
    CHECK_EQ(s.size(), size_t(1));
    if (!s.empty()) CHECK_EQ(s[0].zone, -1);
    sky.zones[0].bindTarget = 78;   // a block the map has not
    CHECK_EQ(laid_over(sky, sky.zones[0], 0), -1);
    sky.zones[0].bindTarget = 77;
    sky.zones[0].guid = 5;          // any other zone: an event's
    CHECK_EQ(laid_over(sky, sky.zones[0], 0), -1);
}

CM_TEST(world_weather, a_tile_keeps_its_particles_inside) {
    MapField f = snow();
    f.particleCount = 500;
    f.clusterCount = 1;
    f.scaleY[1] = 20;
    f.texColRow[0] = 2; f.texColRow[1] = 3;
    const auto loose = field_tile(f);
    CHECK_EQ(loose.size(), size_t(500));
    f.clustering[0] = f.clustering[1] = 1;   // all the way to the one centre
    const auto tight = field_tile(f);
    f.flags |= 1;
    const auto square = field_tile(f);
    bool frames = false;
    for (size_t i = 0; i < loose.size(); ++i) {
        for (float v : loose[i].pos) CHECK(v >= 0 && v <= 1);
        for (int k = 0; k < 3; ++k) CHECK_NEAR(tight[i].pos[k], tight[0].pos[k], 1e-4f);
        CHECK(loose[i].frame >= 0 && loose[i].frame < 6 && loose[i].seed >= 0 && loose[i].seed <= 1);
        CHECK_EQ(square[i].sizeX, square[i].sizeY);
        frames = frames || loose[i].frame == 5;
    }
    CHECK(frames);
    f.particleCount = 0xffffffffu;
    f.clusterCount = 0xffffffffu;
    f.texColRow[0] = f.texColRow[1] = 0xffffffffu;
    CHECK(field_tile(f).size() <= size_t(20000));
}

// Each of the four kinds draws over an empty map, only with Effects on, and only by its time of day.
CM_TEST(world_weather, falls_while_effects_are_on) {
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "cm_test_world_weather";
    RegisterClassA(&wc);
    HWND wnd = CreateWindowExA(0, wc.lpszClassName, "world_weather test", WS_POPUP, 0, 0, 320, 240, nullptr, nullptr, wc.hInstance, nullptr);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    castlemist::world::WorldScene s;
    s.hasBounds = true;
    s.bounds[0] = s.bounds[1] = -500;
    s.bounds[2] = s.bounds[3] = 500;
    MapField night = snow();
    night.flags = 0x44;
    s.environment.sky.particleFields = {snow(), night, MapField{}};
    CHECK_EQ(world_weather_texture_ids(s).size(), size_t(1));
    auto white = std::make_shared<CappedTexture>();
    white->fileId = 42;
    white->width = white->height = 4;
    white->mips.emplace_back(4 * 4 * 4, uint8_t{255});
    WorldCamera cam;
    cam.pos[2] = -5000;
    const auto lit = [&] {
        const std::string path = (std::filesystem::temp_directory_path() / ("cm_weather_" + std::to_string(GetCurrentProcessId()) + ".bmp")).string();
        if (!v.save_screenshot(path.c_str())) return -1;
        std::ifstream in(path, std::ios::binary);
        const std::vector<char> b((std::istreambuf_iterator<char>(in)), {});
        in.close();
        std::filesystem::remove(path);
        int n = 0;   // 320 x 240, 24 bits: no padding
        for (size_t i = 54; i + 2 < b.size(); i += 3) n += static_cast<uint8_t>(b[i]) > 100 && static_cast<uint8_t>(b[i + 1]) > 100;
        return n;
    };
    for (uint32_t type : {0u, 1u, 2u, 3u}) {
        for (int k = 0; k < 2; ++k) s.environment.sky.particleFields[static_cast<size_t>(k)].type = type;
        v.set_world(s);
        v.add_textures({white});
        v.set_time(3);
        v.set_effects(false);
        v.render(cam);
        CHECK_EQ(v.stats().weather, 2);
        CHECK_EQ(v.stats().weatherShown, 0);
        const int before = lit();
        v.set_effects(true);
        v.render(cam);
        CHECK_EQ(v.stats().weatherShown, 1);   // not the night's
        CHECK(v.animating());
        const int after = lit();
        CHECK(after > before + 200);
    }
    // A layer lies at its height: before a camera that looks along it, not before one far above it.
    MapField& layer = s.environment.sky.particleFields[0];
    layer.type = 1;
    layer.flags |= 0x10;
    layer.altitude = 5000;
    layer.depth = 40;
    const auto drawn = [&] {
        v.set_world(s);
        v.add_textures({white});
        v.set_effects(false);
        v.render(cam);
        const int before = lit();
        v.set_effects(true);
        v.render(cam);
        CHECK_EQ(v.stats().weatherShown, 1);
        return lit() - before;
    };
    CHECK(drawn() > 200);
    layer.altitude = 9000;
    CHECK_EQ(drawn(), 0);
    layer = snow();
    // Inside a cutout nothing falls.
    s.environment.sky.particleFieldCutouts.resize(1);
    auto& box = s.environment.sky.particleFieldCutouts[0];
    box.x[0] = box.y[1] = box.z[2] = 1e-5f;   // everything near is inside, far from the walls
    CHECK_EQ(drawn(), 0);
}
