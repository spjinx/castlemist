/// @file
/// @brief The Map window's view with the last picture steps: only In-game has them and only when chosen, a kept picture does
///        not hang on time, and they stand any size, a new device and a map without their numbers.

#include "test_framework.h"
#include "removable_device.h"
#include "render_view_device.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/render/world_prep.h"
#include "castlemist/render/world_sky.h"
#include "castlemist/render/world_sky_live.h"
#include "castlemist/render/world_view.h"
#include "castlemist/world/world_scene.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <vector>

using namespace castlemist::render;

namespace {

using Extractor = castlemist::model::Extractor;

constexpr int W = 160, H = 120;
/// Without the live shadows: "Shadows" is off here.
constexpr uint32_t kAll = kStepCorners | kStepLift | kStepShine | kStepRays | kStepEdges | kStepEye;

struct Window {
    HWND h = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, W, H, nullptr, nullptr, nullptr, nullptr);
    ~Window() { if (h) DestroyWindow(h); }
};
std::vector<uint8_t> dxbc(const std::string& src, const char* entry, const char* target) {
    Microsoft::WRL::ComPtr<ID3DBlob> b, err;
    if (FAILED(D3DCompile(src.data(), src.size(), "test", nullptr, nullptr, entry, target, 0, 0, &b, &err))) return {};
    const auto* p = static_cast<const uint8_t*>(b->GetBufferPointer());
    return {p, p + b->GetBufferSize()};
}

/// A material that shows the light buffer's shine (red) and light (green). @p gloss: what its own normal pass writes for a
/// surface that faces the camera; below 0 it has none.
std::shared_ptr<const ModelPreview> lit_material(int gloss) {
    auto g = std::make_shared<ModelPreview>();
    GameMaterial m;
    m.index = 0;
    m.ok = true;
    m.vsDXBC = dxbc("cbuffer U : register(b0) { float4x4 WorldViewProjection; };\n"
                    "float4 VSMain(float3 p : POSITION) : SV_Position { return mul(float4(p, 1.0), WorldViewProjection); }\n",
                    "VSMain", "vs_5_0");
    m.vsUniforms = {{"WorldViewProjection", 4, 0, 0, 4}};
    GameMaterial own = m;
    m.psDXBC = dxbc("Texture2D t0 : register(t0);\n"
                    "float4 PSMain(float4 p : SV_Position) : SV_Target { float4 l = t0.Load(int3(p.xy, 0)); return float4(l.a, l.g, 0, 1); }\n",
                    "PSMain", "ps_5_0");
    GameSamplerCPU s;
    s.global = 1;
    s.engineRole = 34;
    m.samplers = {s};
    if (gloss >= 0) {
        own.psDXBC = dxbc("float4 PSMain(float4 p : SV_Position) : SV_Target { return float4(0, 0.5, 0.5, " + std::to_string(gloss) + " / 128.0); }\n",
                          "PSMain", "ps_5_0");
        m.normalPass = std::make_shared<GameMaterial>(own);
    }
    g->gameMaterials.push_back(std::move(m));
    return g;
}
/// A wall of 200 units that looks to the west.
std::shared_ptr<const ModelPreview> wall() {
    auto mp = std::make_shared<ModelPreview>();
    ModelMeshCPU m;
    for (int c = 0; c < 4; ++c) {
        GVertex v{};
        v.py = c & 1 ? 100.0f : -100.0f;
        v.pz = c & 2 ? 100.0f : -100.0f;
        v.nx = -1;
        m.vertices.push_back(v);
    }
    m.indices = {0, 1, 2, 1, 3, 2, 0, 2, 1, 1, 2, 3};
    m.vertexCount = 4;
    mp->meshes.push_back(std::move(m));
    mp->materials.resize(1);
    mp->radius = 142;
    return mp;
}
/// That wall @p x units before the camera, with the shader materials.
void show_wall(WorldView& v, const WorldCamera& cam, float x, int gloss) {
    castlemist::world::WorldScene s;
    s.models.push_back({9001});
    castlemist::world::PropInstance p;
    p.model = 0;
    p.world[0] = p.world[5] = p.world[10] = p.world[15] = 1;
    p.world[12] = x;
    s.props.push_back(p);
    v.set_world(s);
    v.add_models({{0u, wall()}});
    v.set_shading(WorldShading::InGame);
    v.add_game_materials({{0u, lit_material(gloss)}});
    v.prepare_shader(cam, 0);
}
void choose(WorldView& v, PictureLook look, uint32_t off = 0) {
    WorldMaterialSettings m = v.material_settings();
    m.picture = look;
    m.stepsOff = off;
    v.set_material_settings(m);
}
std::vector<uint8_t> shot(WorldView& v, const WorldCamera& cam) {
    std::vector<uint8_t> px;
    v.render(cam);
    CHECK(v.read_pixels(px));
    return px;
}
float middle(const std::vector<uint8_t>& px, size_t k, int w = W, int h = H) {
    const size_t at = (static_cast<size_t>(h / 2) * static_cast<size_t>(w) + static_cast<size_t>(w / 2)) * 4 + k;
    return at < px.size() ? px[at] : -1.0f;
}
WorldCamera eye() {
    WorldCamera c;
    c.farDist = 5000;
    return c;
}

} // namespace

CM_TEST(world_picture, the_view_has_the_steps_only_in_game_and_only_when_chosen) {
    Window wnd;
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd.h);
    const WorldCamera cam = eye();
    for (const int gloss : {1, 100, -1}) {
        show_wall(v, cam, 300, gloss);
        choose(v, PictureLook::Low);
        const std::vector<uint8_t> low = shot(v, cam);
        CHECK_EQ(v.stats().shaderInstances, 1);
        CHECK_EQ(v.stats().pictureSteps, 0u);
        CHECK_EQ(v.stats().ownNormalDraws + v.stats().standInNormalDraws, 0);
        choose(v, PictureLook::High, kAll);   // a test can switch off every one
        CHECK(shot(v, cam) == low);
        CHECK_EQ(v.stats().pictureSteps, 0u);

        choose(v, PictureLook::Medium, kStepEdges | kStepLift);
        const std::vector<uint8_t> shine = shot(v, cam);
        CHECK_EQ(v.stats().pictureSteps, kStepCorners | kStepShine);
        CHECK_EQ(v.stats().ownNormalDraws, gloss >= 0 ? 1 : 0);
        CHECK_EQ(v.stats().standInNormalDraws, gloss >= 0 ? 0 : 1);
        if (gloss == 1) CHECK(middle(shine, 0) > 60);
        if (gloss == 100) CHECK(middle(shine, 0) < 20);
        CHECK_NEAR(middle(shine, 1), middle(low, 1), 2.0f);   // an open wall: the light stays

        choose(v, PictureLook::High);
        shot(v, cam);
        CHECK_EQ(v.stats().pictureSteps, kAll & ~kStepRays);   // no sun card here
        choose(v, PictureLook::Low);
        CHECK(shot(v, cam) == low);
        for (const WorldShading look : {WorldShading::Geometry, WorldShading::Materials, WorldShading::Shader}) {
            v.set_shading(look);
            choose(v, PictureLook::Low);
            const std::vector<uint8_t> plain = shot(v, cam);
            choose(v, PictureLook::High);
            CHECK(shot(v, cam) == plain);
            CHECK_EQ(v.stats().pictureSteps, 0u);
            CHECK_FALSE(v.fading());
        }
    }
}

CM_TEST(world_picture, a_view_of_any_size_keeps_its_steps) {
    Window wnd;
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd.h);
    const WorldCamera cam = eye();
    show_wall(v, cam, 300, 1);
    choose(v, PictureLook::High);
    const std::vector<uint8_t> first = shot(v, cam);
    const std::array<int, 2> sizes[] = {{1, 1}, {7, 300}, {400, 31}, {W, H}};
    for (const auto& [w, h] : sizes) {
        v.resize(w, h);
        const std::vector<uint8_t> px = shot(v, cam);
        CHECK_EQ(px.size(), static_cast<size_t>(w * h * 4));
        CHECK_EQ(v.stats().pictureSteps, kAll & ~kStepRays);
        CHECK(middle(px, 1, w, h) > 0);
        if (h > 40) CHECK(middle(px, 0, w, h) > 0);   // in a lower window the wall is a small thing: no shine of its own
    }
    CHECK(shot(v, cam) == first);
}

CM_TEST(world_picture, a_thing_of_a_few_pixels_gets_plain_normals) {
    Window wnd;
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd.h);
    const WorldCamera cam = eye();
    for (const bool away : {false, true}) {
        show_wall(v, cam, away ? 4500.0f : 300.0f, 1);
        choose(v, PictureLook::High);
        shot(v, cam);
        CHECK_EQ(v.stats().ownNormalDraws, away ? 0 : 1);
        CHECK_EQ(v.stats().standInNormalDraws, away ? 1 : 0);
    }
}

// What the window showed before it leaves no trace in a kept picture.
CM_TEST(world_picture, a_kept_picture_does_not_hang_on_time) {
    Window wnd;
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd.h);
    const WorldCamera cam = eye();
    WorldCamera away = cam;
    away.fwd[0] = -1;
    show_wall(v, cam, 150, 1);
    choose(v, PictureLook::High);
    v.set_time(0);
    const std::vector<uint8_t> a = shot(v, cam);
    for (int k = 0; k < 5; ++k) {
        v.set_time(0.1 * k);
        v.render(away);
    }
    v.set_time(1);
    CHECK(!a.empty() && shot(v, cam) == a);
}

CM_TEST(world_picture, the_steps_come_back_with_a_new_device) {
    castlemist::test::RemovableDevices devices;
    Window wnd;
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd.h);
    const WorldCamera cam = eye();
    show_wall(v, cam, 300, 1);
    choose(v, PictureLook::High);
    const std::vector<uint8_t> before = shot(v, cam);
    CHECK_EQ(v.stats().pictureSteps, kAll & ~kStepRays);
    devices.remove_all();
    v.render(cam);
    CHECK_FALSE(v.fading());   // asks nothing of the lost one
    RECREATE_VIEW(v, wnd.h);
    show_wall(v, cam, 300, 1);
    choose(v, PictureLook::High);
    CHECK(shot(v, cam) == before);
    CHECK_EQ(v.stats().pictureSteps, kAll & ~kStepRays);
}

// The sun's card with flag 2: rays start where it is bright, and none come when something stands before it.
CM_TEST(world_picture, the_sun_card_sends_rays) {
    namespace sky = castlemist::exportgltf::sky;
    constexpr uint32_t kFlat = 1, kSun = 2;
    const auto image = [](uint8_t r, uint8_t g, uint8_t b) {
        sky::Image i;
        i.width = i.height = 8;
        for (int k = 0; k < 64; ++k) i.rgba.insert(i.rgba.end(), {r, g, b, 255});
        return i;
    };
    sky::SkyInputs in;
    in.sky.present = true;
    Extractor::MapSkyMode m;
    m.ne = m.sw = m.top = kFlat;
    in.sky.modes = {m, m};
    in.sky.params.dayBrightness = in.sky.params.nightBrightness = 1;
    in.sky.params.dayHazeFalloff = in.sky.params.nightHazeFalloff = 0.5f;
    in.hasCameraZ = true;
    in.textures[kFlat] = image(20, 30, 60);
    in.textures[kSun] = image(255, 240, 220);
    Extractor::MapSkyCard card;
    for (Extractor::MapSkyCardAttr* a : {&card.day, &card.night}) {
        a->texture = kSun;
        a->azimuth = 0;
        a->latitude = 0.1f;
        a->density = a->brightness = 1;
        a->scale[0] = a->scale[1] = 2;
        a->textureUV[0] = a->textureUV[3] = 0;
        a->textureUV[1] = a->textureUV[2] = 1;
    }
    Window wnd;
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd.h);
    const WorldCamera cam = eye();
    std::vector<std::string> notes;
    for (const uint32_t flags : {0u, 2u}) {
        card.flags = flags;
        in.sky.cards = {card};
        const auto live = make_world_sky_live(in, notes);
        CHECK_EQ(live->has_rays(0), flags == 2);
        for (const bool hidden : {false, true}) {
            if (hidden) show_wall(v, cam, 50, -1);
            else v.set_world(castlemist::world::WorldScene{});
            v.set_shading(WorldShading::InGame);
            v.set_sky(bake_world_sky_live(in, 256, notes, live.get()), live);
            v.set_sky_time(WorldSkyTime::Day);
            choose(v, PictureLook::High, kAll & ~kStepRays);
            const std::vector<uint8_t> rays = shot(v, cam);
            CHECK_EQ(v.stats().pictureSteps, flags == 2 ? kStepRays : 0u);
            choose(v, PictureLook::Low);
            const std::vector<uint8_t> plain = shot(v, cam);
            CHECK_EQ(rays.size(), plain.size());
            int brighter = 0, darker = 0;
            for (size_t i = 0; i < std::min(rays.size(), plain.size()); ++i) {
                brighter += rays[i] > plain[i] + 2;
                darker += rays[i] < plain[i];
            }
            CHECK_EQ(darker, 0);
            if (flags == 2 && !hidden) CHECK(brighter > 500);
            else CHECK_EQ(brighter, 0);
        }
    }
}

// The time the steps take is counted while they are on, and from nothing again with other steps.
CM_TEST(world_picture, the_steps_are_timed) {
    Window wnd;
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd.h);
    const WorldCamera cam = eye();
    show_wall(v, cam, 300, 1);
    const auto frames = [&](int n) {
        for (int k = 0; k < n; ++k) {
            v.render(cam);
            std::vector<uint8_t> wait;
            v.read_pixels(wait);   // the card is done with it
        }
        return v.stats().stepsGpuFrames;
    };
    CHECK_EQ(frames(5), 0);
    choose(v, PictureLook::High);
    const int counted = frames(40);
    CHECK(counted > 20 && counted <= 40);
    CHECK(v.stats().stepsGpuMs > 0 && v.stats().stepsGpuMs < 1000);
    choose(v, PictureLook::Medium);
    CHECK(frames(8) <= 8);
    choose(v, PictureLook::Low);
    CHECK_EQ(frames(5), 0);
    CHECK_EQ(v.stats().stepsGpuMs, 0.0f);
}
