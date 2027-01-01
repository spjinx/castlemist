/// @file
/// @brief WorldView's rivers and extra water surfaces: they are there in every look, go with the Water layer, are clear
///        where the depth picture says so, and draw with the game's own shaders in-game.

#include "gw2_fixture.h"
#include "render_view_device.h"
#include "test_framework.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/render/world_prep.h"
#include "castlemist/render/world_view.h"
#include "castlemist/world/world_scene.h"

#include "world_ingame.h"
#include "world_materials.h"
#include "world_rivers.h"

#include <d3dcompiler.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace castlemist::render;
namespace cw = castlemist::world;

namespace {

constexpr int W = 160, H = 120;

struct Window {
    HWND h = nullptr;
    Window() {
        WNDCLASSA wc{};
        wc.lpfnWndProc = DefWindowProcA;
        wc.hInstance = GetModuleHandleA(nullptr);
        wc.lpszClassName = "cm_test_world_rivers";
        RegisterClassA(&wc);
        h = CreateWindowExA(0, wc.lpszClassName, "rivers", WS_POPUP, 0, 0, W, H, nullptr, nullptr, wc.hInstance, nullptr);
    }
    ~Window() { if (h) DestroyWindow(h); }
};

struct Rgb { int r = -1, g = -1, b = -1; };
Rgb centre(WorldView& v) {
    char tmp[MAX_PATH] = {};
    GetTempPathA(MAX_PATH, tmp);
    const std::string path = std::string(tmp) + "cm_world_rivers_" + std::to_string(GetCurrentProcessId()) + ".bmp";
    if (!v.save_screenshot(path.c_str())) return {};
    std::vector<uint8_t> b;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        uint8_t buf[65536];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) b.insert(b.end(), buf, buf + n);
        std::fclose(f);
    }
    std::remove(path.c_str());
    const size_t at = 54 + static_cast<size_t>(H / 2) * ((W * 3 + 3) & ~3) + static_cast<size_t>(W / 2) * 3;
    if (b.size() < at + 3) return {};
    return {b[at + 2], b[at + 1], b[at]};
}
int apart(const Rgb& a, const Rgb& b) { return std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b); }

/// Flat ground at height 0, 1600 units wide.
cw::WorldScene ground() {
    cw::WorldScene s;
    s.terrain.present = true;
    s.terrain.chunksX = s.terrain.chunksY = 1;
    cw::TerrainChunk c;
    c.rect[2] = c.rect[3] = 1600;
    c.samples = 17;
    c.heights.assign(17 * 17, 0.0f);
    s.terrain.chunks.push_back(std::move(c));
    return s;
}

/// A river over the middle of ground(), 200 above it.
cw::WorldScene with_river(uint32_t picture = 0) {
    cw::WorldScene s = ground();
    cw::River r;
    for (int i = 0; i < 4; ++i) r.points.insert(r.points.end(), {800, 100.0f + 460.0f * static_cast<float>(i), -200});
    castlemist::model::Extractor::MapRivers::Property width;
    width.type = 3491751234;
    const float w = 600;
    uint32_t bits;
    std::memcpy(&bits, &w, sizeof bits);
    width.val = bits;
    r.reaches.assign(3, {width});
    if (picture)
        for (auto& bag : r.reaches) bag.push_back({1961373807, 0, picture});
    s.water.rivers = {r};
    cw::build_water_shapes(s);
    return s;
}

WorldCamera from_above() {
    WorldCamera cam;
    cam.pos[0] = 800; cam.pos[1] = 780; cam.pos[2] = -1200;
    cam.fwd[0] = 0; cam.fwd[1] = 0.02f; cam.fwd[2] = 1;
    cam.up[0] = 0; cam.up[1] = -1; cam.up[2] = 0;
    cam.farDist = 5000;
    return cam;
}

std::shared_ptr<const CappedTexture> plain(uint32_t id, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    auto p = std::make_shared<CappedTexture>();
    CappedTexture& t = *p;
    t.fileId = id;
    t.width = t.height = 1;
    t.mips = {{r, g, b, a}};
    return p;
}

std::vector<uint8_t> compile(const char* src, const char* entry, const char* target) {
    Microsoft::WRL::ComPtr<ID3DBlob> b, err;
    if (FAILED(D3DCompile(src, std::strlen(src), "test", nullptr, nullptr, entry, target, 0, 0, &b, &err))) return {};
    const uint8_t* p = static_cast<const uint8_t*>(b->GetBufferPointer());
    return {p, p + b->GetBufferSize()};
}

/// A stand-in for a river's own shader: the tint in red, the picture's box in green, the edge depth in blue.
std::shared_ptr<const GameMaterial> river_shader() {
    auto m = std::make_shared<GameMaterial>();
    m->ok = true;
    m->vsDXBC = compile("cbuffer U : register(b0) { float4x4 WorldViewProjection; };\n"
                        "struct I { float3 p : POSITION; float4 c : COLOR; };\n"
                        "struct O { float4 c : COLOR0; float4 p : SV_Position; };\n"
                        "O VSMain(I i) { O o; o.c = i.c; o.p = mul(float4(i.p, 1.0), WorldViewProjection); return o; }\n",
                        "VSMain", "vs_5_0");
    m->psDXBC = compile("cbuffer U : register(b0) { float4 rvrtint; float4 rvrbmin; float4 rvrbmax; };\n"
                        "Texture2D t3 : register(t3); SamplerState s3 : register(s3);\n"
                        "float4 PSMain(float4 c : COLOR0, float4 p : SV_Position) : SV_Target {\n"
                        "    return float4(rvrtint.x * t3.Sample(s3, 0.5).r, (rvrbmax.x - rvrbmin.x) / 1200.0, c.z, 1.0); }\n",
                        "PSMain", "ps_5_0");
    m->vsUniforms = {{"WorldViewProjection", 4, 0, 0, 4}};
    m->psUniforms = {{"rvrtint", 2, 1, 0, 1}, {"rvrbmin", 2, 1, 16, 1}, {"rvrbmax", 2, 1, 32, 1}};
    GameSamplerCPU s;
    s.slot = 3;
    s.gameTex = 3;   // the reach's picture
    m->samplers.push_back(s);
    return m;
}

}  // namespace

CM_TEST(world_rivers, a_river_shows_in_every_look_and_goes_with_the_water_layer) {
    Window wnd;
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd.h);
    const WorldCamera cam = from_above();
    v.set_world(with_river());
    v.add_textures({plain(187580, 170, 190, 200, 255), plain(194237, 128, 128, 255, 255), plain(980467, 170, 170, 170, 0)});
    CHECK_EQ(v.stats().rivers, 1);
    for (const WorldShading look : {WorldShading::Geometry, WorldShading::Materials, WorldShading::Shader, WorldShading::InGame}) {
        v.set_shading(look);
        v.set_layer(WorldLayer::Water, false);
        v.render(cam);
        CHECK_EQ(v.stats().riversShown, 0);
        const Rgb dry = centre(v);
        v.set_layer(WorldLayer::Water, true);
        v.render(cam);
        CHECK_EQ(v.stats().riversShown, 1);
        CHECK(apart(dry, centre(v)) > 12);
    }
    CHECK(v.animating());   // it flows
    v.set_world(ground());
    CHECK_EQ(v.stats().rivers, 0);
    v.render(cam);
    CHECK_EQ(v.stats().riversShown, 0);
}

// Black in the picture is no water, white is as deep as it gets.
CM_TEST(world_rivers, the_depth_picture_makes_it_clear) {
    Window wnd;
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd.h);
    const WorldCamera cam = from_above();
    auto shot = [&](uint8_t depth) {
        v.set_world(with_river(55));
        v.add_textures({plain(187580, 170, 190, 200, 255), plain(55, depth, depth, depth, 255)});
        v.set_shading(WorldShading::Materials);
        v.render(cam);
        return centre(v);
    };
    const Rgb none = shot(0), full = shot(255);
    v.set_layer(WorldLayer::Water, false);
    v.render(cam);
    CHECK(apart(none, centre(v)) <= 2);
    CHECK(apart(full, none) > 12);
}

CM_TEST(world_rivers, ingame_draws_with_the_games_own_shader) {
    Window wnd;
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd.h);
    const WorldCamera cam = from_above();
    v.set_world(with_river(55));
    v.add_textures({plain(187580, 170, 190, 200, 255), plain(194237, 128, 128, 255, 255), plain(980467, 170, 170, 170, 0), plain(55, 128, 0, 0, 255)});
    v.set_shading(WorldShading::InGame);
    v.render(cam);
    CHECK_EQ(v.stats().riversShown, 1);
    CHECK_EQ(v.stats().riversGame, 0);   // nothing traced yet: the Materials look
    WorldWaterGameLoad l;
    l.river = 0;
    l.amatFileId = 980466;
    l.game = river_shader();
    v.add_water_game_material(l);
    CHECK_EQ(v.prepare_shader(cam, 0), 0);
    v.render(cam);
    CHECK_EQ(v.stats().riversGame, 1);
    const Rgb c = centre(v);
    CHECK_NEAR(c.r, 128, 2);   // white tint times the picture
    CHECK_NEAR(c.g, 128, 2);   // the box is 600 wide
    CHECK_NEAR(c.b, 16, 1);    // the edge depth travels in the vertex
    // One that did not trace keeps the Materials look and is named.
    v.set_world(with_river(55));
    l.game.reset();
    v.add_water_game_material(l);
    v.prepare_shader(cam, 0);
    v.render(cam);
    CHECK_EQ(v.stats().riversShown, 1);
    CHECK_EQ(v.stats().riversGame, 0);
    bool named = false;
    for (const std::string& w : v.warnings()) named = named || w.find("rivers did not get their game shader") != std::string::npos;
    CHECK(named);
}

// Lava and quicksand read the frame's light, not the flat grey (110) that stands in where there is none.
CM_TEST(world_rivers, ingame_rivers_get_the_light_of_the_map) {
    Window wnd;
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd.h);
    const WorldCamera cam = from_above();
    v.set_world(with_river(55));
    v.add_textures({plain(55, 128, 0, 0, 255)});
    v.set_shading(WorldShading::InGame);
    auto m = std::make_shared<GameMaterial>(*river_shader());
    m->psDXBC = compile("Texture2D t14 : register(t14);\n"
                        "float4 PSMain(float4 c : COLOR0, float4 p : SV_Position) : SV_Target { return float4(t14.Load(int3(p.xy, 0)).rgb, 1.0); }\n",
                        "PSMain", "ps_5_0");
    m->psUniforms.clear();
    m->samplers[0].slot = 14;
    m->samplers[0].gameTex = -1;
    m->samplers[0].global = 1;
    m->samplers[0].engineRole = 34;
    v.add_water_game_material({980466, m, 0});
    v.prepare_shader(cam, 0);
    v.render(cam);
    CHECK_EQ(v.stats().riversGame, 1);
    const Rgb lit = centre(v);
    CHECK(lit.r > 0 && std::abs(lit.r - 110) > 2);
}

// A surface has its own height, with a plane beside it or without one.
CM_TEST(world_rivers, extra_surfaces_lie_at_their_own_height) {
    Window wnd;
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd.h);
    const WorldCamera cam = from_above();
    cw::WorldScene s = ground();
    castlemist::model::Extractor::MapWaterSurface f;
    f.z = -300;
    f.flags = 3;
    f.points = {400, 400, 1200, 400, 1200, 1200, 400, 1200};
    s.water.surfaces = {f};
    cw::build_water_shapes(s);
    castlemist::model::Extractor::MapEnvWater preset;
    preset.materialFileId = 187551;
    preset.depthAttenuation = 100;
    preset.surfaceDeepColor[0] = 200;   // blue
    s.environment.light.presetIndex = 0;
    s.environment.water = {preset};
    CHECK(world_water_preset(s) != nullptr);
    v.set_world(s);
    for (const WorldShading look : {WorldShading::Geometry, WorldShading::Materials}) {
        v.set_shading(look);
        v.set_layer(WorldLayer::Water, false);
        v.render(cam);
        const Rgb dry = centre(v);
        v.set_layer(WorldLayer::Water, true);
        v.render(cam);
        CHECK(apart(dry, centre(v)) > 12);
    }
    // Ground above the water: the soft edge has faded out.
    for (float& z : s.terrain.chunks[0].heights) z = -299;
    v.set_world(s);
    v.render(cam);
    const Rgb shore = centre(v);
    v.set_layer(WorldLayer::Water, false);
    v.render(cam);
    CHECK(apart(shore, centre(v)) <= 6);

    GameWaterMesh m;
    add_game_water_surfaces(m, s.water, s.terrain, 100);
    CHECK(!m.verts.empty() && m.indices.size() == s.water.surfaceShapes[0].indices.size());
    for (const GameWaterVtx& p : m.verts) {
        CHECK_EQ(p.pz, -300.0f);
        CHECK(p.rgba[3] <= 3);   // one unit over the ground of a hundred
    }
}

CM_TEST(world_rivers, normal_maps_are_told_from_colours) {
    CHECK(holds_directions({128, 128, 255, 255, 140, 120, 250, 0}));
    CHECK(!holds_directions({170, 190, 200, 255}));
    CHECK(!holds_directions({255, 255, 255, 255}));
    CHECK(!holds_directions({}));
}

// Every material a river of the game uses gives its shaders, with the pictures by their place.
CM_TEST(world_rivers, every_river_material_traces) {
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !*path) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    Gw2Dat dat;
    load_dat_file(dat, path);
    for (const auto& [amat, places] : {std::pair<uint32_t, size_t>{980466, 4}, {3686244, 4}, {996093, 3}, {1261910, 3}, {1842422, 3},
                                       {228144, 3}, {1261907, 4}, {1498505, 4}, {1794482, 4}, {3194051, 4}}) {
        const auto g = trace_water_game_material(dat, amat, places, {}, {});
        CHECK(g != nullptr);
        if (!g) continue;
        size_t bound = 0;
        for (const GameSamplerCPU& s : g->samplers) bound += s.global == 0 && s.gameTex >= 0 ? 1 : 0;
        std::printf("    %u: %zu of %zu pictures bound, blended %d\n", amat, bound, places, int(g->renderState != 0));
        CHECK_EQ(bound, places);
    }
}
