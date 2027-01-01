/// @file
/// @brief The Map window at night and at dusk: the mix of the env chunk's day
///        and night slots, the light the view takes from it, and (device
///        tests) that the day's picture does not change.

#include "test_framework.h"
#include "render_view_device.h"
#include "anim_view_fixture.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/render/world_prep.h"
#include "castlemist/render/world_sky.h"
#include "castlemist/render/world_view.h"
#include "castlemist/world/world_scene.h"

#include "detail/light_calib.h"
#include "world_night.h"

#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace castlemist::render;

namespace {

using Extractor = castlemist::model::Extractor;
using Rig = Extractor::MapEnvLight;
using nlohmann::json;

/// A rig of one sun and one fill light, read as parseMapEnv reads them.
Rig rig(const float (&sun)[3], float sunStrength, const float (&toward)[3], const float (&fill)[3], float fillStrength) {
    Rig r;
    r.present = true;
    r.presetIndex = 0;
    Rig::Light a, b;
    for (int k = 0; k < 3; ++k) {
        a.color[k] = r.sunColor[k] = sun[k];
        a.direction[k] = r.sunDir[k] = 0.0f - toward[k];   // +0, not -0: the angles read its sign
        b.color[k] = r.fillColor[k] = fill[k];
    }
    a.intensity = r.sunIntensity = sunStrength;
    b.intensity = r.fillIntensity = fillStrength;
    b.direction[2] = -1;
    r.lights = {a, b};
    r.lightCount = 2;
    return r;
}
const float kUp[3] = {0, 0, -1}, kWarm[3] = {1, 0.8f, 0.6f}, kCold[3] = {0.4f, 0.6f, 1}, kGrey[3] = {0.5f, 0.5f, 0.5f};

} // namespace

// A made-up env chunk with other values in its day and its night slot, from its bytes to the light of the hour.
CM_TEST(world_night, an_env_chunk_gives_day_night_and_dusk) {
    const auto field = [](const char* n, const char* k) { return json{{"name", n}, {"kind", k}}; };
    const auto many = [](const char* n, const char* k, const char* s) {
        return json{{"name", n}, {"kind", k}, {"element", {{"kind", "struct"}, {"struct", s}}}};
    };
    json t;
    t["chunks"]["env"]["76"] = "TEnv";
    t["types"]["TEnv"]["fields"] = json::array(
        {json{{"name", "dataGlobal"}, {"kind", "ptr"}, {"target", {{"kind", "struct"}, {"struct", "PackMapEnvDataGlobalV76"}}}}});
    t["types"]["PackMapEnvDataGlobalV76"]["fields"] =
        json::array({many("lighting", "array_ptr", "TLighting"), many("haze", "ptr_array_ptr", "THaze")});
    t["types"]["TLighting"]["fields"] = json::array({many("lights", "ptr_array_ptr", "TLight")});
    t["types"]["TLight"]["fields"] =
        json::array({field("color", "byte3"), field("intensity", "float"), field("direction", "float3")});
    t["types"]["THaze"]["fields"] = json::array({field("farColor", "byte4"), field("distRange", "float2")});

    anim_fixture::Payload p;
    const size_t root = p.alloc(4), g = p.alloc(16);
    p.ptr(root, g);
    const size_t lighting = p.alloc(3 * 8), haze = p.alloc(3 * 4);
    p.arr(g, 3, lighting);
    p.arr(g + 8, 3, haze);
    for (int slot = 0; slot < 3; ++slot) {
        const size_t ptrs = p.alloc(8);
        p.arr(lighting + 8 * slot, 2, ptrs);
        for (int i = 0; i < 2; ++i) {
            const size_t l = p.alloc(3 + 4 + 12);
            p.ptr(ptrs + 4 * i, l);
            p.u8(l, slot == 1 ? 255 : 51);   // blue, green, red
            p.u8(l + 1, 102);
            p.u8(l + 2, slot == 1 ? 51 : 255);
            p.f32(l + 3, slot == 0 ? 1.0f : slot == 1 ? 0.5f : 9.0f);
            p.f32(l + 7 + (slot == 1 ? 4 : 0), 1.0f);   // travels east by day, along +y at night
        }
        const size_t h = p.alloc(12);
        p.ptr(haze + 4 * slot, h);
        p.u8(h, slot == 1 ? 0 : 200);
        p.f32(h + 8, slot == 1 ? 1000.0f : 5000.0f);
    }
    const auto bytes = anim_fixture::make_packfile("mapc", {{"env", 76, p.b}});
    Extractor ex(bytes, t);
    const Extractor::MapSky sky = ex.parseMapSky();
    const Rig day = ex.parseMapEnv();
    CHECK_EQ(day.presetIndex, 0);
    CHECK_EQ(sky.lighting.size(), size_t{3});
    CHECK_EQ(sky.haze.size(), size_t{3});
    if (sky.lighting.size() < 2 || sky.haze.size() < 2) return;

    const Rig night = mix_env_light(day, sky.lighting[1], world_day_weight(WorldSkyTime::Night));
    CHECK_NEAR(night.sunColor[2], 1.0f, 1e-6f);
    CHECK_NEAR(night.sunIntensity, 0.5f, 1e-6f);
    const Rig dusk = mix_env_light(day, sky.lighting[1], world_day_weight(WorldSkyTime::Dusk));
    CHECK_NEAR(dusk.sunColor[0], 0.6f, 1e-5f);
    CHECK_NEAR(dusk.sunColor[1], 0.4f, 1e-5f);
    CHECK_NEAR(dusk.sunColor[2], 0.6f, 1e-5f);
    CHECK_NEAR(dusk.sunIntensity, 0.75f, 1e-6f);
    CHECK_NEAR(dusk.sunDir[0], std::sqrt(0.5f), 1e-5f);   // half-way from 0 to 90 degrees
    CHECK_NEAR(dusk.sunDir[1], std::sqrt(0.5f), 1e-5f);
    const Extractor::MapHaze h = mix_haze(sky.haze[0], sky.haze[1], 0.5f);
    CHECK_NEAR(h.farColor[2], 100 / 255.0f, 1e-5f);
    CHECK_NEAR(h.distRange[1], 3000.0f, 1e-2f);
}

CM_TEST(world_night, directions_mix_by_their_angles) {
    const float low[3] = {1, 0, 0};
    const Rig day = rig(kWarm, 1, low, kGrey, 1), night = rig(kCold, 1, kUp, kGrey, 1);
    // West and level against straight down: 180 degrees and 0, against 0 and 90. No wrap, no vector mix.
    const Rig dusk = mix_env_light(day, night, 0.5f);
    CHECK_NEAR(dusk.sunDir[0], 0.0f, 1e-5f);
    CHECK_NEAR(std::fabs(dusk.sunDir[1]), std::sqrt(0.5f), 1e-5f);
    CHECK_NEAR(dusk.sunDir[2], std::sqrt(0.5f), 1e-5f);
    // Full day and full night are the slots as they are.
    CHECK_EQ(mix_env_light(day, night, 1).lights[0].direction[0], day.lights[0].direction[0]);
    CHECK_EQ(mix_env_light(day, night, 0).sunColor[2], night.sunColor[2]);
    // A night slot that is not there leaves the day.
    CHECK_EQ(mix_env_light(day, Rig{}, 0).sunColor[0], day.sunColor[0]);
}

// The first light stays the sun through dusk and night, also when it is out by day; nothing switches half-way.
CM_TEST(world_night, a_first_light_that_is_out_by_day_fades_in) {
    Rig day = rig(kWarm, 0, kUp, kGrey, 1);
    const Rig night = rig(kWarm, 0.4f, kUp, kGrey, 0.2f);
    float before = -1;
    for (const float w : {0.99f, 0.51f, 0.5f, 0.49f, 0.01f}) {
        const Rig now = mix_env_light(day, night, w);
        CHECK_NEAR(now.sunIntensity, 0.4f * (1 - w), 1e-5f);
        CHECK_NEAR(now.sunColor[2], kWarm[2], 1e-5f);
        CHECK_NEAR(now.fillIntensity, w + 0.2f * (1 - w), 1e-5f);
        CHECK(now.sunIntensity > before);
        before = now.sunIntensity;
    }
}

CM_TEST(world_night, the_same_slots_light_as_by_day) {
    for (float fill : {0.1f, 0.3f, 2.0f}) {   // below, inside and above the calibration's limits
        const Rig day = rig(kWarm, 1.2f, kUp, kCold, fill);
        const WorldTimeLight l = world_time_light(day, day, 0);
        CHECK(l.have);
        float sun[3], ambient[3];
        calibrated_light(day.sunColor, day.sunIntensity, day.fillColor, day.fillIntensity, 1, sun, ambient);
        for (int k = 0; k < 3; ++k) {
            CHECK_NEAR(l.sun[k], sun[k], 1e-6f);
            CHECK_NEAR(l.ambient[k], ambient[k], 1e-6f);
        }
        CHECK_NEAR(l.sunDir[2], -1.0f, 1e-6f);
        GameVals vals;
        MapEnvRig r;
        r.present = true;
        std::copy_n(day.sunColor, 3, r.sunColor);
        std::copy_n(day.fillColor, 3, r.fillColor);
        r.sunIntensity = day.sunIntensity;
        r.fillIntensity = day.fillIntensity;
        game_map_env_uniforms(vals, r, kUp, 1);
        for (const char* n : {"shSun", "shSunColor", "shRed", "shGreen", "shBlue", "SunDirection"})
            for (size_t k = 0; k < 4; ++k) CHECK_NEAR(l.vals.at(n)[k], vals.at(n)[k], 1e-6f);
    }
    CHECK_FALSE(world_time_light(rig(kWarm, 1, kUp, kCold, 1), Rig{}, 0).have);
}

CM_TEST(world_night, weaker_night_fill_lights_darken_the_shade) {
    // Both strengths are past the calibration's limit, which would make them the same.
    const Rig day = rig(kWarm, 1, kUp, kGrey, 2.0f), night = rig(kWarm, 0.5f, kUp, kGrey, 0.5f);
    const WorldTimeLight l = world_time_light(day, night, 0), d = world_time_light(day, day, 0);
    CHECK_NEAR(l.ambient[0], d.ambient[0] * 0.25f, 1e-6f);
    CHECK_NEAR(l.sun[0], d.sun[0] * 0.5f, 1e-6f);
    CHECK_NEAR(l.vals.at("shRed")[3], l.ambient[0], 1e-6f);
    CHECK_NEAR(l.vals.at("shRed")[1], l.ambient[0] * 0.3f, 1e-6f);
    CHECK_NEAR(l.vals.at("TimeOfDay")[0], 0.0f, 1e-6f);
    CHECK_NEAR(world_time_light(day, night, 0.5f).vals.at("TimeOfDay")[0], 0.5f, 1e-6f);
}

CM_TEST(world_night, water_numbers_follow_the_hour_but_not_its_material) {
    Extractor::MapEnvWater day, night;
    day.materialFileId = 7;
    night.materialFileId = 8;
    day.textureFileIds = {1, 2};
    night.textureFileIds = {3};
    day.surfaceDeepColor[0] = 200;
    night.surfaceDeepColor[0] = 100;
    day.surfaceFresnel = 4;
    night.surfaceFresnel = 2;
    day.bumpSpeed[1] = 1;
    night.bumpSpeed[1] = 3;
    const Extractor::MapEnvWater dusk = mix_env_water(day, night, 0.5f), late = mix_env_water(day, night, 0);
    CHECK_EQ(int(dusk.surfaceDeepColor[0]), 150);
    CHECK_NEAR(dusk.surfaceFresnel, 3.0f, 1e-6f);
    CHECK_NEAR(dusk.bumpSpeed[1], 2.0f, 1e-6f);
    CHECK_EQ(int(late.surfaceDeepColor[0]), 100);
    CHECK_EQ(late.materialFileId, 7u);
    CHECK_EQ(late.textureFileIds.size(), size_t{2});
    CHECK_EQ(int(mix_env_water(day, night, 1).surfaceDeepColor[0]), 200);
}

CM_TEST(world_night, the_dusk_sky_is_half_of_day_and_night) {
    const auto flat = [](int mode, uint8_t v) {
        WorldSkyImage m;
        m.mode = mode;
        m.width = 2;
        m.height = 1;
        m.rgba.assign(8, v);
        m.hasHorizon = true;
        for (float& h : m.horizon) h = v / 255.0f;
        return m;
    };
    std::vector<WorldSkyImage> modes = {flat(0, 200), flat(1, 50)};
    add_dusk_sky(modes);
    CHECK_EQ(modes.size(), size_t{3});
    if (modes.size() < 3) return;
    CHECK_EQ(modes[2].mode, kWorldSkyDusk);
    CHECK_EQ(int(modes[2].rgba[0]), 125);
    CHECK_NEAR(modes[2].horizon[1], 125 / 255.0f, 1e-6f);
    add_dusk_sky(modes);
    CHECK_EQ(modes.size(), size_t{3});   // once
    CHECK_EQ(world_sky_mode({0, 1, kWorldSkyDusk}, WorldSkyTime::Dusk), kWorldSkyDusk);
    CHECK_EQ(world_sky_mode({0, 1, kWorldSkyDusk}, WorldSkyTime::Day), 0);
    CHECK_EQ(world_sky_mode({0, 1}, WorldSkyTime::Dusk), 0);
    CHECK_EQ(world_sky_mode({1}, WorldSkyTime::Dusk), 1);
    modes = {flat(0, 90), flat(1, 90)};
    add_dusk_sky(modes);
    CHECK_EQ(modes.size(), size_t{2});   // the same sky twice: nothing to mix
}

namespace {

/// A white 100-unit cube at (400, 0, 0) with texture 701, and its game material that shows shSunColor and TimeOfDay.
castlemist::world::WorldScene one_cube() {
    castlemist::world::WorldScene s;
    s.models.push_back({9001});
    castlemist::world::PropInstance p;
    p.world[0] = p.world[5] = p.world[10] = p.world[15] = 1;
    p.world[12] = 400;
    s.props.push_back(p);
    return s;
}
std::shared_ptr<const ModelPreview> cube() {
    auto mp = std::make_shared<ModelPreview>();
    ModelMeshCPU m;
    const float h = 50;
    for (int f = 0; f < 6; ++f) {
        const int axis = f / 2, a = (axis + 1) % 3, b = (axis + 2) % 3;
        const float side = f % 2 ? 1.0f : -1.0f;
        const uint32_t base = static_cast<uint32_t>(m.vertices.size());
        for (int c = 0; c < 4; ++c) {
            float pos[3] = {0, 0, 0}, n[3] = {0, 0, 0};
            pos[axis] = side * h;
            n[axis] = side;
            pos[a] = (c & 1) ? h : -h;
            pos[b] = (c & 2) ? h : -h;
            GVertex v{};
            v.px = pos[0]; v.py = pos[1]; v.pz = pos[2];
            v.nx = n[0]; v.ny = n[1]; v.nz = n[2];
            m.vertices.push_back(v);
        }
        m.indices.insert(m.indices.end(), {base, base + 1, base + 2, base + 1, base + 3, base + 2});
    }
    m.vertexCount = static_cast<uint32_t>(m.vertices.size());
    mp->meshes.push_back(std::move(m));
    mp->textures.resize(1);
    mp->textures[0].fileId = 701;
    mp->materials.resize(1);
    mp->materials[0].diffuseTex = 0;
    mp->radius = h * std::sqrt(3.0f);
    return mp;
}
std::shared_ptr<const CappedTexture> white() {
    auto t = std::make_shared<CappedTexture>();
    t->fileId = 701;
    t->width = t->height = 1;
    t->mips.emplace_back(4, uint8_t(255));
    return t;
}
std::vector<uint8_t> compiled(const char* src, const char* entry, const char* target) {
    Microsoft::WRL::ComPtr<ID3DBlob> b, err;
    if (FAILED(D3DCompile(src, std::strlen(src), "test", nullptr, nullptr, entry, target, 0, 0, &b, &err))) return {};
    const uint8_t* p = static_cast<const uint8_t*>(b->GetBufferPointer());
    return std::vector<uint8_t>(p, p + b->GetBufferSize());
}
std::shared_ptr<const ModelPreview> light_reader() {
    auto g = std::make_shared<ModelPreview>();
    GameMaterial m;
    m.index = 0;
    m.ok = true;
    m.vsDXBC = compiled("cbuffer U : register(b0) { float4x4 WorldViewProjection; };\n"
                        "float4 VSMain(float3 p : POSITION) : SV_Position { return mul(float4(p, 1.0), WorldViewProjection); }\n",
                        "VSMain", "vs_5_0");
    m.psDXBC = compiled("cbuffer U : register(b0) { float4 shSunColor; float4 TimeOfDay; };\n"
                        "float4 PSMain(float4 pos : SV_Position) : SV_Target {\n"
                        "  return float4(shSunColor.r * 0.5, shSunColor.b * 0.5, TimeOfDay.x, 1); }\n", "PSMain", "ps_5_0");
    m.vsUniforms = {{"WorldViewProjection", 4, 0, 0, 4}};
    m.psUniforms = {{"shSunColor", 2, 1, 0, 1}, {"TimeOfDay", 2, 1, 16, 1}};
    g->gameMaterials.push_back(std::move(m));
    return g;
}

HWND night_window(int w, int h) {
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "cm_test_world_night";
    RegisterClassA(&wc);
    return CreateWindowExA(0, wc.lpszClassName, "world_night test", WS_POPUP, 0, 0, w, h, nullptr, nullptr, wc.hInstance, nullptr);
}

/// The whole picture as saved, and its middle pixel (red, green, blue).
struct Shot {
    std::vector<uint8_t> bytes;
    int mid[3] = {-1, -1, -1};
};
Shot shot(WorldView& v, const WorldCamera& cam, int w, int h) {
    Shot s;
    v.render(cam);
    char tmp[MAX_PATH] = {};
    GetTempPathA(MAX_PATH, tmp);
    const std::string path = std::string(tmp) + "cm_world_night_" + std::to_string(GetCurrentProcessId()) + ".bmp";
    if (!v.save_screenshot(path.c_str())) return s;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        uint8_t buf[65536];
        for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) s.bytes.insert(s.bytes.end(), buf, buf + n);
        std::fclose(f);
    }
    DeleteFileA(path.c_str());
    const size_t at = 54 + static_cast<size_t>(h / 2) * ((w * 3 + 3) & ~3) + static_cast<size_t>(w / 2) * 3;
    if (s.bytes.size() >= at + 3)
        for (int k = 0; k < 3; ++k) s.mid[k] = s.bytes[at + 2 - static_cast<size_t>(k)];
    return s;
}

} // namespace

// The night slot lights the Materials look and the game's shaders at night, half of it at dusk; by day the
// picture is byte for byte the one of a map without a night slot.
CM_TEST(world_night, the_view_lights_by_the_hour_and_the_day_stays) {
    const int W = 160, H = 120;
    HWND wnd = night_window(W, H);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    const float west[3] = {-1, 0, 0}, red[3] = {1, 0, 0}, blue[3] = {0, 0, 1};
    castlemist::world::WorldScene plain = one_cube(), hours;
    plain.environment.light = rig(red, 1, west, kGrey, 1);   // the camera at the origin sees the lit west face
    hours = plain;
    hours.environment.sky.present = true;
    hours.environment.sky.lighting = {plain.environment.light, rig(blue, 1, west, kGrey, 0.5f), Rig{}};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    WorldCamera cam;   // at the origin, looking east
    cam.farDist = 5000;
    const auto load = [&](const castlemist::world::WorldScene& s) {
        v.set_world(s);
        v.add_models({{0u, cube()}});
        v.add_textures({white()});
        v.add_game_materials({{0u, light_reader()}});
        v.prepare_shader(cam, 0);
    };
    for (WorldShading look : {WorldShading::Materials, WorldShading::Shader, WorldShading::InGame}) {
        v.set_shading(look);
        v.set_sky_time(WorldSkyTime::Day);
        load(plain);
        const Shot without = shot(v, cam, W, H);
        load(hours);
        const Shot day = shot(v, cam, W, H);
        v.set_sky_time(WorldSkyTime::Night);
        const Shot night = shot(v, cam, W, H);
        v.set_sky_time(WorldSkyTime::Dusk);
        const Shot dusk = shot(v, cam, W, H);
        v.set_sky_time(WorldSkyTime::Day);
        const Shot again = shot(v, cam, W, H);
        CHECK(day.bytes.size() > 54);
        CHECK(day.bytes == without.bytes);
        CHECK(again.bytes == day.bytes);
        const int other = look == WorldShading::Materials ? 2 : 1;   // the test shader shows blue in green
        CHECK(day.mid[0] > 80);
        CHECK(day.mid[0] > day.mid[other] + 40);
        CHECK(night.mid[other] > night.mid[0] + 40);
        CHECK(dusk.mid[0] < day.mid[0]);
        CHECK(dusk.mid[0] > night.mid[0]);
        CHECK(dusk.mid[other] > day.mid[other]);
        CHECK(dusk.mid[other] < night.mid[other]);
        if (look != WorldShading::Materials) {
            CHECK_EQ(day.mid[2], 255);   // TimeOfDay 1: windows and lamps are out
            CHECK_EQ(night.mid[2], 0);
            CHECK_NEAR(dusk.mid[2], 128, 1);
        }
    }
    // In the sea the third slot counts, only in In-game and only below the surface; its far haze stands for the sky.
    castlemist::world::WorldScene sea = hours;
    sea.environment.sky.lighting[2] = rig(blue, 1, west, kGrey, 1);
    sea.environment.sky.haze.resize(3);
    for (int k = 0; k < 3; ++k) sea.environment.sky.haze[2].farColor[k] = 0.2f * static_cast<float>(k + 1);
    sea.environment.sky.haze[2].distRange[1] = 1e9f;
    sea.water.hasHavkSurfaceZ = true;
    sea.water.havkFlags = 1;
    sea.water.havkSurfaceZ = 1;   // the camera is just over it
    v.set_shading(WorldShading::InGame);
    v.set_sky_time(WorldSkyTime::Day);
    load(sea);
    const Shot over = shot(v, cam, W, H);
    CHECK(!v.stats().underWater);
    CHECK(over.mid[0] > over.mid[1] + 40);
    cam.pos[2] = 2;
    const Shot under = shot(v, cam, W, H);
    CHECK(v.stats().underWater);
    CHECK(under.mid[1] > under.mid[0] + 40);   // the shader shows blue in green
    CHECK_EQ(under.mid[2], 255);               // and it is still day
    for (size_t k = 0; k < 3; ++k) CHECK_NEAR(int(under.bytes[54 + k]), 51 * (3 - int(k)), 2);   // a corner, B G R
    v.set_sky_time(WorldSkyTime::Night);
    CHECK_EQ(shot(v, cam, W, H).mid[2], 0);
    v.set_sky_time(WorldSkyTime::Day);
    v.set_layer(WorldLayer::Water, false);
    v.render(cam);
    CHECK(!v.stats().underWater);
    v.set_layer(WorldLayer::Water, true);
    v.set_shading(WorldShading::Materials);
    v.render(cam);
    CHECK(!v.stats().underWater);
    cam.pos[2] = 0;
    v.set_shading(WorldShading::InGame);
    CHECK(shot(v, cam, W, H).bytes == over.bytes);   // back up: the same picture as before
    // Without a night slot night keeps the day's light, and says so.
    v.set_shading(WorldShading::Materials);
    load(plain);
    const Shot day = shot(v, cam, W, H);
    v.set_sky_time(WorldSkyTime::Night);
    CHECK(shot(v, cam, W, H).bytes == day.bytes);
    bool said = false;
    for (const std::string& w : v.warnings()) said = said || w.find("no night light") != std::string::npos;
    CHECK(said);
}
