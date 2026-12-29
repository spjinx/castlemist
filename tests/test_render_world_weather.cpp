/// @file
/// @brief A map's rain and snow (src/render/world_weather.h): which fields count, their tile, and that Effects draws them.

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

} // namespace

CM_TEST(world_weather, takes_what_is_named_rain_or_snow) {
    for (const char* n : {"Rain", "RainSheet", "OrrSideRain", "Snow puffs", "DAYSnowFlakes", "blizzard", "Drain rain"}) CHECK(is_weather_name(n));
    for (const char* n : {"", "bubbles", "Rainbow", "Drain", "train", "Brain", "Lightrays 2", "grain"}) CHECK_FALSE(is_weather_name(n));
    CHECK(weather_field_ok(snow()));
    const auto bad = [](auto change) { MapField f = snow(); change(f); return !weather_field_ok(f); };
    CHECK(bad([](MapField& f) { f.extent = 0; }));
    CHECK(bad([](MapField& f) { f.texFile = 0; }));
    CHECK(bad([](MapField& f) { f.particleCount = 0; }));
    CHECK(bad([](MapField& f) { f.type = 3; }));
    CHECK(bad([](MapField& f) { f.flags |= 0x10; }));
    CHECK(bad([](MapField& f) { f.flags = 0x86; }));
    CHECK(bad([](MapField& f) { f.speed[1] = std::numeric_limits<float>::infinity(); }));
    CHECK_EQ(field_visibility(0x46, false, -500), 1.0f);
    CHECK_EQ(field_visibility(0x44, false, -500), 0.0f);
    CHECK_EQ(field_visibility(0x44, true, -500), 1.0f);
    CHECK_EQ(field_visibility(0x42, true, -500), 0.0f);
    CHECK_EQ(field_visibility(0x48, true, -500), 0.0f);   // only under water
    CHECK_EQ(field_visibility(0x46, false, 5), 0.25f);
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

// Each of the three shaders draws over an empty map, only with Effects on, and only by its time of day.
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
    for (uint32_t type : {0u, 1u, 2u}) {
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
    // Inside a cutout nothing falls.
    s.environment.sky.particleFieldCutouts.resize(1);
    auto& box = s.environment.sky.particleFieldCutouts[0];
    box.x[0] = box.y[1] = box.z[2] = 1e-5f;   // everything near is inside, far from the walls
    v.set_world(s);
    v.set_effects(false);
    v.render(cam);
    const int bare = lit();
    v.set_effects(true);
    v.render(cam);
    CHECK_EQ(lit(), bare);
}
