/// @file
/// @brief WorldView's Shader shading: the device-free game-uniform helpers
///        it shares with the main renderer, and (device tests) the game-shader
///        prop pass and its fallbacks.

#include "gw2_fixture.h"
#include "test_framework.h"
#include "render_view_device.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/render/world_foliage_grid.h"
#include "castlemist/render/world_prep.h"
#include "castlemist/render/world_sky.h"
#include "castlemist/render/world_view.h"
#include "castlemist/world/load_world.h"
#include "castlemist/world/terrain.h"

#include "detail/game_uniforms.h"
#include "detail/light_calib.h"
#include "world_game.h"
#include "world_ingame.h"

#include <d3dcompiler.h>
#include <wrl/client.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <memory>
#include <string>
#include <vector>

using namespace castlemist::render;

CM_TEST(world_game, map_env_uniforms_follow_the_rig) {
    MapEnvRig r;
    r.present = true;
    const float toward[3] = {0, 0, -2};   // straight up (map up is -Z), not unit
    GameVals v;
    game_map_env_uniforms(v, r, toward, 1.0f);
    // shSun is the unit toward-the-sun vector, SunDirection its travel direction.
    CHECK_NEAR(v["shSun"][2], -1.0f, 1e-6f);
    CHECK_NEAR(v["shSunData"][2], -1.0f, 1e-6f);
    CHECK_NEAR(v["SunDirection"][2], 1.0f, 1e-6f);
    float sun[3], amb[3];
    calibrated_light(r.sunColor, r.sunIntensity, r.fillColor, r.fillIntensity, 1.0f, sun, amb);
    for (int k = 0; k < 3; ++k) CHECK_NEAR(v["shSunColor"][k], sun[k], 1e-6f);
    CHECK_NEAR(v["shRed"][3], amb[0], 1e-6f);
    CHECK_NEAR(v["shBlue"][3], amb[2], 1e-6f);
    CHECK_NEAR(v["BacklightColor"][0], 0.0f, 0.0f);
}

CM_TEST(world_game, base_uniforms_hold_the_measured_constants) {
    GameVals v;
    game_base_uniforms(v, 1.0f);
    CHECK_NEAR(v["LightBuffer"][3], 128.0f, 0.0f);   // specular power scale, not the decode
    CHECK_NEAR(v["AlphaRef"][0], 0.25f, 0.0f);
    CHECK_NEAR(v["fxclr"][0], 1.0f, 0.0f);
    CHECK_NEAR(v["LightCount"][0], 0.0f, 0.0f);
}

CM_TEST(world_game, cbuffer_fill_writes_uniforms_then_constants) {
    std::vector<GameShaderUniform> u = {{"World", 4, 0, 0, 4}, {"glofade", 2, 0, 64, 1}, {"tex", 0, 1, 80, 1}};
    CHECK_EQ(game_cb_size(u, 0), 80u);
    GameVals v;
    v["World"] = std::vector<float>(16, 2.0f);
    v["glofade"] = {9, 9, 9, 9};
    std::vector<GameConstOverride> c(1);
    c[0].byteOff = 64;
    c[0].value[0] = 0.5f;
    std::vector<uint8_t> buf(80, 0xff);
    game_fill_cb(buf, u, v, c);
    float f[20];
    std::memcpy(f, buf.data(), sizeof f);
    CHECK_NEAR(f[0], 2.0f, 0.0f);
    CHECK_NEAR(f[15], 2.0f, 0.0f);
    CHECK_NEAR(f[16], 0.5f, 0.0f);   // the material constant wins
    CHECK_NEAR(f[17], 0.0f, 0.0f);
}

// AMAT 3845942 (the 2026-12 weapons' fire, model 822400) reads TexTransform0..4. Only 0
// and 1 used to be filled: 2..4 came out zero and those UV sets sampled one texel.
CM_TEST(world_game, base_uniforms_fill_every_tex_transform_with_identity) {
    GameVals v;
    game_base_uniforms(v, 1.0f);
    for (int n = 0; n < kGameTexTransforms; ++n) {
        const std::string k = "TexTransform" + std::to_string(n);
        CHECK(v.count(k + "A") == 1 && v.count(k + "B") == 1);
        CHECK_NEAR(v[k + "A"][0], 1.0f, 0.0f);
        CHECK_NEAR(v[k + "A"][2], 0.0f, 0.0f);
        CHECK_NEAR(v[k + "B"][1], 1.0f, 0.0f);
        CHECK_NEAR(v[k + "B"][2], 0.0f, 0.0f);
    }
}

namespace {
ModelTexTransformCPU scroll_entry(uint8_t uvIndex, float su, float sv) {
    ModelTexTransformCPU t;
    t.uvIndex = uvIndex;
    t.columns = t.rows = 1;
    t.count = 1;
    t.scroll[0] = su;
    t.scroll[1] = sv;
    return t;
}
}  // namespace

// Model 822400 material 5: texTransforms {uvIndex 1, scroll (0, -0.15)} and
// {uvIndex 3, scroll 0}. The translation goes in .z: the VS computes
// u' = dot((u, v, 1, 1), A), v' = dot((u, v, 1, 1), B).
CM_TEST(world_game, tex_transform_consts_scroll_the_entrys_uv_set) {
    std::vector<GameShaderUniform> u = {{"TexTransform1A", 2, 0, 32, 1}, {"TexTransform1B", 2, 0, 48, 1},
                                        {"TexTransform3A", 2, 0, 64, 1}, {"TexTransform3B", 2, 0, 80, 1}};
    std::vector<ModelTexTransformCPU> tts = {scroll_entry(1, 0, -0.15f), scroll_entry(3, 0, 0),
                                             scroll_entry(1, 0.5f, 0.5f)};
    std::vector<GameConstOverride> out;
    game_tex_transform_consts(u, tts, 2.0, out);
    CHECK_EQ(out.size(), size_t{2});   // uvIndex 3 does not move; the second uvIndex 1 entry loses
    CHECK_EQ(out[0].byteOff, 32);
    CHECK_NEAR(out[0].value[0], 1.0f, 0.0f);
    CHECK_NEAR(out[0].value[2], 0.0f, 1e-6f);
    CHECK_EQ(out[1].byteOff, 48);
    CHECK_NEAR(out[1].value[1], 1.0f, 0.0f);
    CHECK_NEAR(out[1].value[2], 0.7f, 1e-5f);   // frac(-0.15 * 2 s)

    // A UV set whose pair the shader does not declare writes nothing.
    out.clear();
    game_tex_transform_consts(u, {scroll_entry(2, 0.3f, 0)}, 1.0, out);
    CHECK(out.empty());

    // The constants land in the cbuffer over the identity from the base uniforms.
    GameVals v;
    game_base_uniforms(v, 1.0f);
    game_tex_transform_consts(u, tts, 2.0, out);
    std::vector<uint8_t> buf(96, 0);
    game_fill_cb(buf, u, v, out);
    float f[24];
    std::memcpy(f, buf.data(), sizeof f);
    CHECK_NEAR(f[12 + 2], 0.7f, 1e-5f);   // TexTransform1B.z
    CHECK_NEAR(f[16], 1.0f, 0.0f);        // TexTransform3A: identity, not zero
    CHECK_NEAR(f[20 + 1], 1.0f, 0.0f);    // TexTransform3B
}

// AMAT 3845942's VS reads TexTransform4 (TEXCOORD4): the identity must reach it.
CM_TEST(world_game, base_uniforms_reach_tex_transform4) {
    static_assert(kGameTexTransforms >= 5, "AMAT 3845942 reads TexTransform0..4");
    GameVals v;
    game_base_uniforms(v, 1.0f);
    std::vector<GameShaderUniform> u = {{"TexTransform4A", 2, 0, 0, 1}, {"TexTransform4B", 2, 0, 16, 1}};
    std::vector<uint8_t> buf(32, 0);
    game_fill_cb(buf, u, v, {});
    float f[8];
    std::memcpy(f, buf.data(), sizeof f);
    CHECK_NEAR(f[0], 1.0f, 0.0f);   // A.x
    CHECK_NEAR(f[5], 1.0f, 0.0f);   // B.y
}

// WorldView keeps a scroll plan per register and writes only .z each frame.
CM_TEST(world_game, uv_scrolls_plan_the_registers_by_axis) {
    std::vector<GameShaderUniform> u = {{"TexTransform1A", 2, 0, 32, 1}, {"TexTransform1B", 2, 0, 48, 1}};
    std::vector<GameUvScroll> s;
    game_uv_scrolls(u, {scroll_entry(1, 0.25f, -0.15f)}, s);
    CHECK_EQ(s.size(), size_t{2});
    CHECK_EQ(s[0].byteOff, 32);
    CHECK_EQ(s[0].axis, 0);
    CHECK_NEAR(s[0].rate, 0.25f, 0.0f);
    CHECK_EQ(s[1].byteOff, 48);
    CHECK_EQ(s[1].axis, 1);
    CHECK_NEAR(s[1].rate, -0.15f, 0.0f);
}

// The offset comes from the double clock: after six days a float clock steps by
// 62.5 ms, so two 60 Hz frames would get the same offset.
CM_TEST(world_game, uv_scroll_offset_keeps_frame_steps_after_days) {
    const double t = 6.0 * 86400.0;
    const float a = game_uv_scroll_offset(0.2f, t, 1.0f);
    const float b = game_uv_scroll_offset(0.2f, t + 1.0 / 60.0, 1.0f);
    CHECK(a >= 0.0f && a < 1.0f);
    CHECK_NEAR(b - a, 0.2f / 60.0f, 1e-4f);
}

CM_TEST(world_game, blend_desc_reads_the_bgfx_word) {
    D3D11_BLEND_DESC d{};
    CHECK_FALSE(game_blend_desc(0, 0, d));
    // SRC_ALPHA (5) / INV_SRC_ALPHA (6) on RGB, at BGFX_STATE_BLEND_SHIFT 12.
    const uint64_t st = (uint64_t(5) | (uint64_t(6) << 4) | (uint64_t(5) << 8) | (uint64_t(6) << 12)) << 12;
    CHECK(game_blend_desc(st, 0x4000u, d));
    CHECK(d.RenderTarget[0].BlendEnable == TRUE);
    CHECK(d.RenderTarget[0].SrcBlend == D3D11_BLEND_SRC_ALPHA);
    CHECK(d.RenderTarget[0].DestBlend == D3D11_BLEND_INV_SRC_ALPHA);
    CHECK_EQ(int(d.RenderTarget[0].RenderTargetWriteMask), 7);   // 0x4000: no alpha write
    const D3D11_BLEND_DESC o = game_opaque_blend_desc(0x0004u);
    CHECK(o.RenderTarget[0].BlendEnable == FALSE);
    CHECK_EQ(int(o.RenderTarget[0].RenderTargetWriteMask), 0);   // depth-only pass
}

CM_TEST(world_game, dynamic_uniform_names) {
    CHECK(game_dyn_of("World") == GameDyn::World);
    CHECK(game_dyn_of("WorldViewProjection") == GameDyn::WorldViewProjection);
    CHECK(game_dyn_of("ScreenDims") == GameDyn::ScreenDims);
    CHECK(game_dyn_of("shSun") == GameDyn::Count);   // static: the env rig
    CHECK(game_dyn_of("FogParam0") == GameDyn::FogParam0);   // per frame: In-game's haze
    CHECK(game_dyn_of("FogColorFar") == GameDyn::FogColorFar);
}

// ---------------------------------------------------------------------------
// Device tests: a synthetic "game" material (DXBC compiled here, with a bgfx-
// style uniform table) drawn by WorldView's Shader shading.
// ---------------------------------------------------------------------------

namespace {

std::vector<uint8_t> compile(const char* src, const char* entry, const char* target) {
    Microsoft::WRL::ComPtr<ID3DBlob> b, err;
    if (FAILED(D3DCompile(src, std::strlen(src), "test", nullptr, nullptr, entry, target, 0, 0, &b, &err))) return {};
    const uint8_t* p = static_cast<const uint8_t*>(b->GetBufferPointer());
    return std::vector<uint8_t>(p, p + b->GetBufferSize());
}

// The bgfx matrix layout (the transposed row-vector matrix) read with HLSL's
// default column_major packing is the row-vector matrix again.
const char* const kGameVS =
    "cbuffer U : register(b0) { float4x4 WorldViewProjection; };\n"
    "float4 VSMain(float3 p : POSITION) : SV_Position { return mul(float4(p, 1.0), WorldViewProjection); }\n";
const char* const kGamePS =
    "cbuffer U : register(b0) { float4 tintc; };\n"
    "Texture2D t0 : register(t0);\n"
    "SamplerState s0 : register(s0);\n"
    "float4 PSMain(float4 pos : SV_Position) : SV_Target { return t0.Sample(s0, float2(0.5, 0.5)) * tintc; }\n";

/// One material: kGameVS / kGamePS, tintc = (0.5, 1, 0.25, 1) as a material
/// constant, texture 0 = fileId 701.
std::shared_ptr<const ModelPreview> game_cube(bool ok = true) {
    auto g = std::make_shared<ModelPreview>();
    g->textures.resize(1);
    g->textures[0].fileId = 701;
    GameMaterial m;
    m.index = 0;
    m.ok = ok;
    m.vsDXBC = compile(kGameVS, "VSMain", "vs_5_0");
    m.psDXBC = compile(kGamePS, "PSMain", "ps_5_0");
    m.vsUniforms = {{"WorldViewProjection", 4, 0, 0, 4}};
    m.psUniforms = {{"tintc", 2, 1, 0, 1}};
    GameConstOverride c;
    c.byteOff = 0;
    c.value[0] = 0.5f; c.value[1] = 1.0f; c.value[2] = 0.25f; c.value[3] = 1.0f;
    m.psConsts = {c};
    GameSamplerCPU s;
    s.slot = 0;
    s.gameTex = 0;
    m.samplers = {s};
    g->gameMaterials.push_back(std::move(m));
    return g;
}

/// A 100-unit cube, one mesh, material 0 (diffuse fileId 701).
std::shared_ptr<const ModelPreview> plain_cube() {
    auto mp = std::make_shared<ModelPreview>();
    ModelMeshCPU m;
    const float h = 50;
    const float n[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (int f = 0; f < 6; ++f) {
        const int a = (f / 2 + 1) % 3, b = (f / 2 + 2) % 3;
        const uint32_t base = static_cast<uint32_t>(m.vertices.size());
        for (int c = 0; c < 4; ++c) {
            GVertex v{};
            float p[3] = {n[f][0] * h, n[f][1] * h, n[f][2] * h};
            p[a] = (c & 1) ? h : -h;
            p[b] = (c & 2) ? h : -h;
            v.px = p[0]; v.py = p[1]; v.pz = p[2];
            v.nx = n[f][0]; v.ny = n[f][1]; v.nz = n[f][2];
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

castlemist::world::WorldScene one_prop(float x) {
    castlemist::world::WorldScene s;
    s.models.push_back({9001});
    castlemist::world::PropInstance p;
    p.model = 0;
    p.world[0] = p.world[5] = p.world[10] = p.world[15] = 1;
    p.world[12] = x;
    s.props.push_back(p);
    return s;
}

std::shared_ptr<const CappedTexture> white_701() {
    auto t = std::make_shared<CappedTexture>();
    t->fileId = 701;
    t->width = t->height = 1;
    t->mips.emplace_back(4, uint8_t(255));
    return t;
}

HWND game_window(int w, int h) {
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "cm_test_world_game";
    RegisterClassA(&wc);
    return CreateWindowExA(0, wc.lpszClassName, "world_game test", WS_POPUP, 0, 0, w, h, nullptr, nullptr,
                           wc.hInstance, nullptr);
}

bool centre_pixel(WorldView& v, int w, int h, int rgb[3]) {
    char tmp[MAX_PATH] = {};
    GetTempPathA(MAX_PATH, tmp);
    const std::string path = std::string(tmp) + "cm_world_game.bmp";
    if (!v.save_screenshot(path.c_str())) return false;
    std::vector<uint8_t> b;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        uint8_t buf[65536];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) b.insert(b.end(), buf, buf + n);
        std::fclose(f);
    }
    const int stride = (w * 3 + 3) & ~3;
    const size_t at = 54 + static_cast<size_t>(h / 2) * stride + static_cast<size_t>(w / 2) * 3;
    if (b.size() < at + 3) return false;
    rgb[0] = b[at + 2];
    rgb[1] = b[at + 1];
    rgb[2] = b[at];
    return true;
}

} // namespace

CM_TEST(world_game, near_prop_draws_with_its_game_shader) {
    const int W = 160, H = 120;
    HWND wnd = game_window(W, H);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    v.set_world(one_prop(400));   // 400 units east of the camera, in range
    v.add_models({{0u, plain_cube()}});
    v.set_shading(WorldShading::Shader);
    WorldCamera cam;   // at the origin, looking east
    cam.farDist = 5000;

    v.render(cam);   // no game data yet: the Materials look, counted pending
    CHECK_EQ(v.stats().shaderInstances, 0);
    CHECK_EQ(v.stats().shaderPending, 1);
    CHECK_EQ(v.stats().visible, 1);

    v.add_game_materials({{0u, game_cube()}});
    v.render(cam);   // built, but texture 701 not in the cache yet: still pending
    CHECK_EQ(v.stats().shaderModels, 1);
    CHECK_EQ(v.stats().shaderPending, 1);
    CHECK_EQ(v.prepare_shader(cam, 0), 1);

    v.add_textures({white_701()});
    CHECK_EQ(v.prepare_shader(cam, 0), 0);
    v.render(cam);
    CHECK_EQ(v.stats().shaderInstances, 1);
    CHECK_EQ(v.stats().shaderDraws, 1);
    CHECK_EQ(v.stats().shaderPending, 0);
    CHECK_EQ(v.stats().visible, 1);
    CHECK_EQ(v.stats().shaderPrograms, 2);
    int px[3];
    CHECK(centre_pixel(v, W, H, px));
    CHECK_NEAR(px[0], 128, 2);   // white * tintc, written as it is (no gamma)
    CHECK_EQ(px[1], 255);
    CHECK_NEAR(px[2], 64, 2);

    // Past the cap: the Materials look again, counted.
    WorldMaterialSettings ms = v.material_settings();
    ms.shaderMaxInstances = 0;
    v.set_material_settings(ms);
    v.render(cam);
    CHECK_EQ(v.stats().shaderInstances, 0);
    CHECK_EQ(v.stats().shaderCapped, 1);
    // Out of range: neither drawn nor counted.
    ms.shaderMaxInstances = 10;
    ms.shaderRange = 100;
    v.set_material_settings(ms);
    v.render(cam);
    CHECK_EQ(v.stats().shaderInstances, 0);
    CHECK_EQ(v.stats().shaderCapped + v.stats().shaderPending + v.stats().shaderNoShader, 0);
    CHECK_EQ(v.stats().visible, 1);
    // Materials shading never uses the game pass.
    ms.shaderRange = 6000;
    v.set_material_settings(ms);
    v.set_shading(WorldShading::Materials);
    v.render(cam);
    CHECK_EQ(v.stats().shaderInstances, 0);
    CHECK_EQ(v.stats().shaderDraws, 0);
}

CM_TEST(world_game, unusable_game_material_falls_back) {
    HWND wnd = game_window(160, 120);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    v.set_world(one_prop(400));
    v.add_models({{0u, plain_cube()}});
    v.add_textures({white_701()});
    v.set_shading(WorldShading::Shader);
    v.add_game_materials({{0u, game_cube(/*ok=*/false)}});
    WorldCamera cam;
    cam.farDist = 5000;
    CHECK_EQ(v.prepare_shader(cam, 0), 0);
    v.render(cam);
    CHECK_EQ(v.stats().shaderInstances, 0);
    CHECK_EQ(v.stats().shaderNoShader, 1);
    CHECK_EQ(v.stats().shaderModelsFailed, 1);
    CHECK_EQ(v.stats().visible, 1);   // drawn in the Materials look
    // A failed trace (null) counts the same.
    WorldView v2;
    RECREATE_VIEW(v2, wnd);
    v2.set_world(one_prop(400));
    v2.add_models({{0u, plain_cube()}});
    v2.set_shading(WorldShading::Shader);
    v2.add_game_materials({{0u, nullptr}});
    v2.render(cam);
    CHECK_EQ(v2.stats().shaderNoShader, 1);
}

// In-game: no range and no instance cap (map-game-look-plan.md §3), only the
// view's far plane; the Shader pass's settings do not apply.
CM_TEST(world_game, ingame_draws_past_the_shader_range_and_cap) {
    const int W = 160, H = 120;
    HWND wnd = game_window(W, H);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    // A 4000-unit cube 10000 units east: past shaderRange (6000).
    castlemist::world::WorldScene s = one_prop(10000);
    s.props[0].world[0] = s.props[0].world[5] = s.props[0].world[10] = 40;
    s.props[0].scale = 40;
    v.set_world(s);
    v.add_models({{0u, plain_cube()}});
    v.add_textures({white_701()});
    v.add_game_materials({{0u, game_cube()}});
    WorldCamera cam;
    cam.farDist = 20000;

    v.set_shading(WorldShading::Shader);
    v.render(cam);
    CHECK_EQ(v.stats().shaderInstances, 0);
    CHECK_EQ(v.stats().shaderPending + v.stats().shaderCapped, 0);   // out of range: not a candidate

    v.set_shading(WorldShading::InGame);
    CHECK_EQ(v.prepare_shader(cam, 0), 0);
    WorldMaterialSettings ms = v.material_settings();
    ms.shaderMaxInstances = 0;   // the Shader cap: ignored by In-game
    ms.shaderRange = 100;
    v.set_material_settings(ms);
    v.render(cam);
    CHECK_EQ(v.stats().shaderInstances, 1);
    CHECK_EQ(v.stats().shaderDraws, 1);
    CHECK_EQ(v.stats().shaderCapped, 0);
    CHECK(v.stats().shaderMB > 0);
    int px[3];
    CHECK(centre_pixel(v, W, H, px));
    CHECK_NEAR(px[0], 128, 2);
    CHECK_EQ(px[1], 255);
    CHECK_NEAR(px[2], 64, 2);

    // Beyond the far plane: neither drawn nor counted.
    cam.farDist = 5000;
    v.render(cam);
    CHECK_EQ(v.stats().shaderInstances, 0);
    CHECK_EQ(v.stats().shaderPending + v.stats().shaderNoShader, 0);
}

// In-game draws a far instance at a coarser LOD: here a second mesh whose LOD1
// index set is empty, so the far instance costs one draw instead of two.
CM_TEST(world_game, ingame_far_instance_uses_its_lod) {
    HWND wnd = game_window(160, 120);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    auto two = std::make_shared<ModelPreview>(*plain_cube());
    ModelMeshCPU second = two->meshes[0];
    second.lodIndices = {std::vector<uint32_t>{}};
    two->meshes[0].lodIndices = {two->meshes[0].indices};
    two->meshes.push_back(second);
    for (float x : {300.0f, 4000.0f}) {
        WorldView v;
        if (x == 300.0f) {
            CREATE_VIEW_OR_SKIP(v, wnd);
        } else {
            RECREATE_VIEW(v, wnd);
        }
        v.set_world(one_prop(x));
        v.add_models({{0u, two}});
        v.add_textures({white_701()});
        v.add_game_materials({{0u, game_cube()}});
        v.set_shading(WorldShading::InGame);
        WorldCamera cam;
        cam.farDist = 20000;
        CHECK_EQ(v.prepare_shader(cam, 0), 0);
        v.render(cam);
        CHECK_EQ(v.stats().shaderInstances, 1);
        // radius 86.6: 0.29 of the distance at 300 (LOD 0), 0.02 at 4000 (LOD 1 of 2).
        CHECK_EQ(v.stats().shaderDraws, x == 300.0f ? 2 : 1);
    }
}

// ---- In-game terrain: a chunk on its AMAT's game shaders --------------------------

namespace {

/// A positional terrain trace (trace_terrain_game_material's shape): kGameVS /
/// kGamePS, the PS's t0 sampling position 0.
std::shared_ptr<const GameMaterial> terrain_amat(bool ok = true) {
    auto m = std::make_shared<GameMaterial>();
    m->ok = ok;
    m->vsDXBC = compile(kGameVS, "VSMain", "vs_5_0");
    m->psDXBC = compile(kGamePS, "PSMain", "ps_5_0");
    m->vsUniforms = {{"WorldViewProjection", 4, 0, 0, 4}};
    m->psUniforms = {{"tintc", 2, 1, 0, 1}};
    GameConstOverride c;
    c.byteOff = 0;
    c.value[0] = 0.5f; c.value[1] = 1.0f; c.value[2] = 0.25f; c.value[3] = 1.0f;
    m->psConsts = {c};
    GameSamplerCPU smp;
    smp.slot = 0;
    smp.gameTex = 0;
    m->samplers = {smp};
    return m;
}

/// One flat 17x17 chunk over (0,0)-(1600,1600) on AMAT 187795: position 0 is
/// the colour texture 701, position 1 the blend page (a solid colour here).
castlemist::world::WorldScene terrain_scene() {
    castlemist::world::WorldScene s;
    s.terrain.present = true;
    s.terrain.chunksX = s.terrain.chunksY = 1;
    castlemist::world::TerrainChunk c;
    c.rect[0] = 0; c.rect[1] = 0; c.rect[2] = 1600; c.rect[3] = 1600;
    c.samples = 17;
    c.heights.assign(17 * 17, 0.0f);
    c.material.resolved = true;
    c.material.materialFileId = 187795;
    c.material.textureFileIds = {701, 0, 0, 0};
    c.material.normalFileIds = {0, 0, 0, 0};
    c.material.pickerScale = 0.25f;
    c.material.texIndexFileIds = {701, 0};
    c.material.texIndexRoles = {castlemist::world::TerrainTexRole::Color, castlemist::world::TerrainTexRole::Blend};
    s.terrain.chunks.push_back(std::move(c));
    return s;
}

} // namespace

CM_TEST(world_game, ingame_terrain_draws_with_its_amat) {
    const int W = 160, H = 120;
    HWND wnd = game_window(W, H);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    v.set_world(terrain_scene());
    v.add_textures({white_701()});
    v.set_shading(WorldShading::InGame);
    const WorldCamera cam = v.frame_all(nullptr);

    v.render(cam);   // no trace yet: the Materials terrain, counted
    CHECK_EQ(v.stats().terrainGame, 0);
    CHECK_EQ(v.stats().terrainGameFallback, 1);
    CHECK_EQ(v.stats().visible, 1);
    CHECK_EQ(v.prepare_shader(cam, 0), 1);   // waiting for its AMAT

    v.add_terrain_game_materials({{187795u, terrain_amat()}});
    CHECK_EQ(v.prepare_shader(cam, 0), 0);
    CHECK_EQ(v.stats().terrainAmats, 1);
    CHECK_EQ(v.stats().terrainChunksBuilt, 1);
    v.render(cam);
    CHECK_EQ(v.stats().terrainGame, 1);
    CHECK_EQ(v.stats().terrainGameFallback, 0);
    CHECK_EQ(v.stats().shaderDraws, 1);
    CHECK_EQ(v.stats().visible, 1);
    CHECK(v.stats().shaderMB > 0);
    int px[3];
    CHECK(centre_pixel(v, W, H, px));
    CHECK_NEAR(px[0], 128, 2);   // texture 701 (position 0) * tintc
    CHECK_EQ(px[1], 255);
    CHECK_NEAR(px[2], 64, 2);
    bool named = false;
    for (const std::string& w : v.warnings()) named = named || w.find("lo-res AMAT") != std::string::npos;
    CHECK(named);

    // Materials and Shader shading keep the Materials terrain.
    v.set_shading(WorldShading::Shader);
    v.render(cam);
    CHECK_EQ(v.stats().terrainGame + v.stats().terrainGameFallback, 0);
    CHECK_EQ(v.stats().shaderDraws, 0);
    v.set_shading(WorldShading::Materials);
    v.render(cam);
    CHECK_EQ(v.stats().terrainGame, 0);
}

namespace {

// A water material shaped like AMAT 187551's (map-game-look-plan.md §7): the VS
// reads POSITION, NORMAL and COLOR; the PS reads the scene colour copy (t14,
// role 36), the resolved scene depth (t12, role 35) and the reflection (t10,
// role 46) at the screen position, and writes them out one per channel:
// r = the copy's red, g = depth * ScreenDims.w * kscale.x (view depth / far
// times far: view depth, scaled by the test), b = the reflection's blue.
const char* const kWaterVS =
    "cbuffer U : register(b0) { float4x4 WorldViewProjection; };\n"
    "struct I { float3 p : POSITION; float3 n : NORMAL; float4 c : COLOR; };\n"
    "float4 VSMain(I i) : SV_Position {\n"
    "    return mul(float4(i.p + i.n * 0.0 + i.c.w * 0.0, 1.0), WorldViewProjection); }\n";
const char* const kWaterPS =
    "cbuffer U : register(b0) { float4 ScreenDims; float4 kscale; };\n"
    "Texture2D t10 : register(t10); Texture2D t12 : register(t12); Texture2D t14 : register(t14);\n"
    "SamplerState s10 : register(s10); SamplerState s12 : register(s12); SamplerState s14 : register(s14);\n"
    "float4 PSMain(float4 pos : SV_Position) : SV_Target {\n"
    "    float2 uv = pos.xy * ScreenDims.xy;\n"
    "    return float4(t14.Sample(s14, uv).r, t12.Sample(s12, uv).r * ScreenDims.w * kscale.x,\n"
    "                  t10.Sample(s10, uv).b, 1.0); }\n";

std::shared_ptr<const GameMaterial> water_amat(float kscale, bool ok = true) {
    auto m = std::make_shared<GameMaterial>();
    m->ok = ok;
    m->vsDXBC = compile(kWaterVS, "VSMain", "vs_5_0");
    m->psDXBC = compile(kWaterPS, "PSMain", "ps_5_0");
    m->vsUniforms = {{"WorldViewProjection", 4, 0, 0, 4}};
    m->psUniforms = {{"ScreenDims", 2, 1, 0, 1}, {"kscale", 2, 1, 16, 1}};
    GameConstOverride c;
    c.byteOff = 16;
    c.value[0] = kscale;
    m->psConsts = {c};
    for (const auto& [slot, role] : {std::pair<int, int>{10, 46}, {12, 35}, {14, 36}}) {
        GameSamplerCPU smp;
        smp.slot = slot;
        smp.global = role == 35 ? 4 : 1;   // the extraction's stand-ins
        smp.engineRole = role;
        m->samplers.push_back(smp);
    }
    return m;
}

} // namespace

// In-game water: until its game material arrives the Materials preset water
// draws (counted); a material that fails to build is reported and changes
// nothing. A working one draws after the opaque terrain, sampling the scene
// colour copy (the game terrain's colour under it), the scene depth resolved
// to view depth / far with ScreenDims.w = far, and the reflection target
// (the clear colour: nothing lies above this water).
CM_TEST(world_game, ingame_water_binds_scene_copy_depth_and_reflection) {
    const int W = 160, H = 120;
    HWND wnd = game_window(W, H);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    castlemist::world::WorldScene s = terrain_scene();
    for (float& z : s.terrain.chunks[0].heights) z = 100;   // 100 under the water (up is -Z)
    s.water.hasPlane = true;
    s.water.planeZ = 0;
    castlemist::model::Extractor::MapEnvWater preset;
    preset.materialFileId = 187551;
    preset.depthAttenuation = 12;
    s.environment.light.presetIndex = 0;
    s.environment.water = {preset};
    CHECK(world_water_preset(s) != nullptr);
    CHECK(world_water_game_texture_ids(s).empty());

    auto view = [&](WorldView& v) {
        v.set_world(s);
        v.add_textures({white_701()});
        v.set_shading(WorldShading::InGame);
        v.add_terrain_game_materials({{187795u, terrain_amat()}});
    };
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    view(v);
    const WorldCamera cam = v.frame_all(nullptr);
    v.prepare_shader(cam, 0);
    v.render(cam);
    CHECK_EQ(v.stats().terrainGame, 1);
    CHECK_EQ(v.stats().waterGame, 0);       // no material yet: the Materials preset water
    CHECK_EQ(v.stats().waterGameState, 0);

    // The view depth of the terrain under the centre pixel (the ray along fwd).
    const float fz = cam.fwd[2];
    CHECK(fz > 0.1f);   // looking down (+Z)
    const float t = (100.0f - cam.pos[2]) / fz;
    v.add_water_game_material({187551u, water_amat(0.5f / t)});
    v.render(cam);
    CHECK_EQ(v.stats().waterGameState, 2);
    CHECK_EQ(v.stats().waterGame, 1);
    CHECK(v.stats().waterMB > 0);
    int px[3];
    CHECK(centre_pixel(v, W, H, px));
    CHECK_NEAR(px[0], 128, 3);   // the game terrain's red (texture 701 * tintc) through the copy
    CHECK_NEAR(px[1], 128, 4);   // depth * far * 0.5 / t = 0.5
    CHECK_NEAR(px[2], 33, 3);    // the reflection target's clear colour (0.13)
    bool named = false;
    for (const std::string& w : v.warnings()) named = named || w.find("water reflection") != std::string::npos;
    CHECK(named);

    // Water layer off: no water; Materials shading: the Materials water.
    v.set_layer(WorldLayer::Water, false);
    v.render(cam);
    CHECK_EQ(v.stats().waterGame, 0);
    v.set_layer(WorldLayer::Water, true);
    v.set_shading(WorldShading::Materials);
    v.render(cam);
    CHECK_EQ(v.stats().waterGame, 0);
    CHECK_EQ(v.stats().waterReflDraws, 0);

    // A material that does not build: failed, the Materials water stays.
    WorldView f;
    CREATE_VIEW_OR_SKIP(f, wnd);
    view(f);
    f.add_water_game_material({187551u, water_amat(1.0f, false)});
    f.prepare_shader(cam, 0);
    f.render(cam);
    CHECK_EQ(f.stats().waterGameState, 3);
    CHECK_EQ(f.stats().waterGame, 0);
    bool failed = false;
    for (const std::string& w : f.warnings()) failed = failed || w.find("failed to trace or build") != std::string::npos;
    CHECK(failed);
}

CM_TEST(world_game, ingame_terrain_failed_trace_keeps_materials_terrain) {
    HWND wnd = game_window(160, 120);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    for (int k = 0; k < 2; ++k) {   // a failed trace (null), then an unusable one
        WorldView v;
        if (k == 0) {
            CREATE_VIEW_OR_SKIP(v, wnd);
        } else {
            RECREATE_VIEW(v, wnd);
        }
        v.set_world(terrain_scene());
        v.add_textures({white_701()});
        v.set_shading(WorldShading::InGame);
        v.add_terrain_game_materials({{187795u, k == 0 ? nullptr : terrain_amat(/*ok=*/false)}});
        const WorldCamera cam = v.frame_all(nullptr);
        CHECK_EQ(v.prepare_shader(cam, 0), 0);
        v.render(cam);
        CHECK_EQ(v.stats().terrainGame, 0);
        CHECK_EQ(v.stats().terrainGameFallback, 1);
        CHECK_EQ(v.stats().visible, 1);
        CHECK_EQ(v.stats().terrainAmatsFailed, k == 0 ? 1 : 0);
        CHECK_EQ(v.stats().terrainChunksFailed, k == 0 ? 0 : 1);
    }
}

// In-game draws a fully faded-in zone instance (foliage) with its model's
// game shader, in the same pass as the props; Shader leaves foliage alone.
CM_TEST(world_game, ingame_foliage_draws_with_its_game_shader) {
    const int W = 160, H = 120;
    HWND wnd = game_window(W, H);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    castlemist::world::WorldScene s;
    s.hasBounds = true;
    s.bounds[0] = -1000; s.bounds[1] = -1000; s.bounds[2] = 5144; s.bounds[3] = 5144;
    s.models.push_back({9001});
    castlemist::world::ZoneLayer L;
    L.type = 3;
    L.fadeRange[0] = 50000; L.fadeRange[1] = 60000;   // fully in at 400 units
    s.zones.present = true;
    s.zones.layers.push_back(L);
    castlemist::world::ZoneInstance zi;
    zi.model = 0;
    zi.layer = 0;
    zi.source = castlemist::world::ZoneSource::Collider;
    zi.world[0] = zi.world[5] = zi.world[10] = zi.world[15] = 1;
    zi.world[12] = 400;
    s.zones.instances.push_back(zi);
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    v.set_world(s, std::make_unique<FoliageGrid>(build_foliage_grid(s)));
    v.add_models({{0u, plain_cube()}});
    v.add_textures({white_701()});
    v.add_game_materials({{0u, game_cube()}});
    v.set_shading(WorldShading::InGame);
    WorldCamera cam;   // at the origin, looking east
    cam.farDist = 5000;

    v.render(cam);   // the model is not built yet: the Materials look
    CHECK_EQ(v.stats().foliageVisible, 1);
    CHECK_EQ(v.stats().shaderFoliageGame, 0);
    CHECK_EQ(v.stats().shaderFoliage, 1);
    CHECK_EQ(v.prepare_shader(cam, 0), 0);   // built from last frame's foliage
    v.render(cam);
    CHECK_EQ(v.stats().foliageVisible, 1);
    CHECK_EQ(v.stats().shaderFoliageGame, 1);
    CHECK_EQ(v.stats().shaderFoliage, 0);
    CHECK_EQ(v.stats().shaderInstances, 0);   // no props
    CHECK_EQ(v.stats().shaderDraws, 1);
    int px[3];
    CHECK(centre_pixel(v, W, H, px));
    CHECK_NEAR(px[0], 128, 2);
    CHECK_EQ(px[1], 255);
    CHECK_NEAR(px[2], 64, 2);

    v.set_shading(WorldShading::Shader);
    v.render(cam);
    CHECK_EQ(v.stats().shaderFoliageGame, 0);
    CHECK_EQ(v.stats().shaderFoliage, 1);
    CHECK_EQ(v.stats().shaderDraws, 0);
}

// In-game fogs the game shaders from the map's haze (per frame, GameDyn);
// Shader leaves the fog uniforms zero, as before.
CM_TEST(world_game, ingame_fog_uniforms_reach_the_game_shader) {
    const int W = 160, H = 120;
    HWND wnd = game_window(W, H);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    // The PS shows FogColorFar + FogParam0.x * 1000 in red (so both reach it).
    const char* const vs =
        "cbuffer U : register(b0) { float4x4 WorldViewProjection; };\n"
        "float4 VSMain(float3 p : POSITION) : SV_Position { return mul(float4(p, 1.0), WorldViewProjection); }\n";
    const char* const ps =
        "cbuffer U : register(b0) { float4 FogColorFar; float4 FogParam0; };\n"
        "float4 PSMain(float4 pos : SV_Position) : SV_Target {\n"
        "  return float4(FogColorFar.r + FogParam0.x * 1000.0, FogColorFar.gb, 1); }\n";
    auto g = std::make_shared<ModelPreview>();
    GameMaterial m;
    m.index = 0;
    m.ok = true;
    m.vsDXBC = compile(vs, "VSMain", "vs_5_0");
    m.psDXBC = compile(ps, "PSMain", "ps_5_0");
    m.vsUniforms = {{"WorldViewProjection", 4, 0, 0, 4}};
    m.psUniforms = {{"FogColorFar", 2, 1, 0, 1}, {"FogParam0", 2, 1, 16, 1}};
    g->gameMaterials.push_back(std::move(m));

    castlemist::world::WorldScene s = one_prop(400);
    s.environment.sky.present = true;
    s.environment.sky.haze.resize(2);
    auto& day = s.environment.sky.haze[0];
    day.farColor[0] = 0.25f; day.farColor[1] = 0.5f; day.farColor[2] = 0.75f; day.farColor[3] = 1;
    day.distRange[0] = 0; day.distRange[1] = 4000;   // FogParam0.x = 1/4000: +0.25 red
    auto& night = s.environment.sky.haze[1];
    night.farColor[1] = 1; night.farColor[3] = 1;
    night.distRange[0] = 0; night.distRange[1] = 1e9f;
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    v.set_world(s);
    v.add_models({{0u, plain_cube()}});
    v.add_game_materials({{0u, g}});
    WorldCamera cam;
    cam.farDist = 5000;
    int px[3];

    v.set_shading(WorldShading::Shader);
    CHECK_EQ(v.prepare_shader(cam, 0), 0);
    v.render(cam);
    CHECK_EQ(v.stats().shaderDraws, 1);
    CHECK_EQ(v.stats().gameFog, -1);
    CHECK(centre_pixel(v, W, H, px));
    CHECK_EQ(px[0] + px[1] + px[2], 0);   // no fog uniforms under Shader

    v.set_shading(WorldShading::InGame);
    v.render(cam);
    CHECK_EQ(v.stats().gameFog, 0);
    CHECK(centre_pixel(v, W, H, px));
    CHECK_NEAR(px[0], 128, 2);   // 0.25 + 0.25
    CHECK_NEAR(px[1], 128, 2);
    CHECK_NEAR(px[2], 191, 2);
    bool named = false;
    for (const std::string& w : v.warnings()) named = named || w.find("dataGlobal haze[0]") != std::string::npos;
    CHECK(named);

    v.set_sky_time(WorldSkyTime::Night);   // the night slot
    v.render(cam);
    CHECK_EQ(v.stats().gameFog, 1);
    CHECK(centre_pixel(v, W, H, px));
    CHECK_NEAR(px[0], 0, 1);
    CHECK_EQ(px[1], 255);

    // The Fog toggle off: the fog uniforms are all zero (no slot), so the
    // game shaders' fog weighs nothing; on again, the slot comes back.
    WorldMaterialSettings ms = v.material_settings();
    ms.fog = false;
    v.set_material_settings(ms);
    v.render(cam);
    CHECK(!v.stats().fog);
    CHECK_EQ(v.stats().gameFog, -1);
    CHECK(centre_pixel(v, W, H, px));
    CHECK_EQ(px[0] + px[1] + px[2], 0);
    bool said = false;
    for (const std::string& w : v.warnings()) said = said || w.find("Fog off") != std::string::npos;
    CHECK(said);
    ms.fog = true;
    v.set_material_settings(ms);
    v.render(cam);
    CHECK(v.stats().fog);
    CHECK_EQ(v.stats().gameFog, 1);
}

// ---- Clip-driven UV offsets and constants (clip_material_anim.h) ---------------------

namespace {
// The token32 a lowercase name packs to: the inverse of model::decodeToken23 (first
// letter is the least significant base-23 digit).
uint32_t token23(const std::string& name) {
    static const std::string kAlpha = "abcdefghiklmnopvrstuwxy";
    uint32_t v = 0;
    for (size_t i = name.size(); i-- > 0;) v = v * 23u + static_cast<uint32_t>(kAlpha.find(name[i]));
    return v + 0x30000000u;
}
}  // namespace

// Without a clip the result is game_tex_transform_consts', byte for byte.
CM_TEST(world_game, uv_transform_consts_without_a_clip_match_the_static_scroll) {
    std::vector<GameShaderUniform> u = {{"TexTransform1A", 2, 0, 32, 1}, {"TexTransform1B", 2, 0, 48, 1},
                                        {"TexTransform3A", 2, 0, 64, 1}, {"TexTransform3B", 2, 0, 80, 1}};
    std::vector<ModelTexTransformCPU> tts = {scroll_entry(1, 0, -0.15f), scroll_entry(3, 0, 0)};
    std::vector<GameConstOverride> a, b;
    game_tex_transform_consts(u, tts, 2.0, a);
    game_uv_transform_consts(u, tts, 2.0, nullptr, b);
    CHECK_EQ(a.size(), b.size());
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) {
        CHECK_EQ(a[i].byteOff, b[i].byteOff);
        for (int q = 0; q < 4; ++q) CHECK_NEAR(a[i].value[q], b[i].value[q], 0.0f);
    }
    // An empty frame changes nothing either.
    castlemist::extract::ClipMaterialFrame none;
    b.clear();
    game_uv_transform_consts(u, tts, 2.0, &none, b);
    CHECK_EQ(a.size(), b.size());
}

// MODL 2155705's SandL drives UV2's U (type 3); a set that also scrolls adds the two;
// the clip's offset is not wrapped.
CM_TEST(world_game, uv_transform_consts_add_the_clip_offset_per_uv_set) {
    std::vector<GameShaderUniform> u = {{"TexTransform1A", 2, 0, 0, 1}, {"TexTransform1B", 2, 0, 16, 1},
                                        {"TexTransform2A", 2, 0, 32, 1}, {"TexTransform2B", 2, 0, 48, 1}};
    castlemist::extract::ClipMaterialFrame f;
    f.uvDriven = (1 << 2) | (1 << 1) | (1 << 5);   // set 5: the shader has no pair, nothing written
    f.uvOffset[2][0] = 1.0f;
    f.uvOffset[1][1] = -0.5f;
    std::vector<GameConstOverride> out;
    game_uv_transform_consts(u, {scroll_entry(1, 0, 0.25f)}, 1.0, &f, out);
    CHECK_EQ(out.size(), size_t{4});
    for (const auto& o : out) {
        if (o.byteOff == 0) { CHECK_NEAR(o.value[0], 1.0f, 0.0f); CHECK_NEAR(o.value[2], 0.0f, 0.0f); }
        if (o.byteOff == 16) { CHECK_NEAR(o.value[1], 1.0f, 0.0f); CHECK_NEAR(o.value[2], -0.25f, 1e-6f); }
        if (o.byteOff == 32) CHECK_NEAR(o.value[2], 1.0f, 0.0f);   // 1.0, not frac(1.0) = 0
        if (o.byteOff == 48) CHECK_NEAR(o.value[2], 0.0f, 0.0f);
    }
}

// MODL 2155705's cloud (materialId 21) animates glow / opacity / modcol ...: each binds
// to the material uniform its token decodes to, in either stage; engine uniforms never.
CM_TEST(world_game, clip_const_slots_bind_by_decoded_name_and_win_over_the_material) {
    CHECK_EQ(castlemist::model::decodeToken23(token23("glow")), std::string("glow"));
    std::vector<GameShaderUniform> vs = {{"World", 4, 0, 0, 4}, {"glow", 2, 0, 64, 1}};
    std::vector<GameShaderUniform> ps = {{"s_mask", 0, 2, 0, 1}, {"glow", 2, 1, 0, 1},
                                         {"opacity", 2, 1, 16, 1}, {"stafreq", 2, 1, 32, 1}};
    const uint32_t glow = token23("glow"), opacity = token23("opacity"), stafrev = token23("stafrev"),
                   world = token23("world"), missing = token23("nothere");
    std::vector<GameClipConstSlot> slots;
    game_clip_const_slots(vs, ps, {glow, opacity, stafrev, world, missing}, slots);
    CHECK_EQ(slots.size(), size_t{4});   // glow x2, opacity, stafreq; not World, not nothere
    int glowVs = 0, glowPs = 0;
    for (const auto& s : slots) {
        if (s.token == glow && !s.pixel) { ++glowVs; CHECK_EQ(s.byteOff, 64); }
        if (s.token == glow && s.pixel) { ++glowPs; CHECK_EQ(s.byteOff, 0); }
        if (s.token == stafrev) CHECK_EQ(s.byteOff, 32);   // q is read as v
        CHECK(s.token != world);
    }
    CHECK_EQ(glowVs, 1);
    CHECK_EQ(glowPs, 1);

    castlemist::extract::ClipMaterialFrame f;
    f.consts.push_back({opacity, {0.25f, 0, 0, 0}});
    f.consts.push_back({glow, {2.0f, 2.0f, 2.0f, 1.0f}});
    std::vector<GameConstOverride> vsOv, psOv = {{16, {1.0f, 0, 0, 0}}};   // the material's own opacity
    game_clip_const_overrides(slots, f, vsOv, psOv);
    CHECK_EQ(vsOv.size(), size_t{1});
    CHECK_EQ(psOv.size(), size_t{3});

    GameVals v;
    std::vector<uint8_t> buf(48, 0);
    game_fill_cb(buf, ps, v, psOv);
    float x[12];
    std::memcpy(x, buf.data(), sizeof x);
    CHECK_NEAR(x[0], 2.0f, 0.0f);    // glow
    CHECK_NEAR(x[4], 0.25f, 0.0f);   // opacity: the clip's, appended last, wins
}

// ---- Real data: In-game terrain and fog on Queensdale and Lion's Arch ----------------
// Skips without Gw2.dat (GW2_TEST_DAT) or the struct template (GW2_TEST_TEMPLATE).

namespace {

Gw2Dat& ingame_dat_or_skip() {
    static Gw2Dat dat;
    static bool tried = false, ok = false;
    if (!tried && !::castlemist::test::gate_data_free()) {
        tried = true;
        const char* env = std::getenv("GW2_TEST_DAT");
        if (env && *env) {
            if (FILE* f = std::fopen(env, "rb")) {
                std::fclose(f);
                try {
                    load_dat_file(dat, env);
                    ok = !dat.mft_data_list.empty();
                } catch (const std::exception&) {
                    ok = false;
                }
            }
        }
    }
    if (!ok) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!::castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    return dat;
}

} // namespace

// Each map's terrain shares one lo-res AMAT (187795) over 10 texIndexArray
// positions; its positional trace samples only those positions, at least a
// colour layer and the blend page, and its VS reads nothing past the 72-byte
// terrain vertex. Every chunk with tiles then builds for the game shaders on
// a device, and the day haze gives a distance fog term.
CM_TEST(world_game, ingame_real_terrain_amats_build_and_fog) {
    Gw2Dat& dat = ingame_dat_or_skip();
    for (const uint32_t mapId : {192711u, 191000u}) {
        const castlemist::world::WorldScene s = castlemist::world::load_world(dat, mapId, *castlemist::tpl::get());
        const auto amats = world_terrain_amats(s);
        std::printf("    map %u: %zu terrain AMAT(s)", mapId, amats.size());
        for (const auto& [a, n] : amats) std::printf(" %u (%zu positions)", a, n);
        std::printf("\n");
        CHECK_EQ(amats.size(), size_t(1));
        if (amats.empty()) continue;
        CHECK_EQ(amats[0].first, 187795u);
        CHECK_EQ(amats[0].second, size_t(10));
        const auto g = trace_terrain_game_material(dat, amats[0].first, amats[0].second);
        CHECK(g != nullptr);
        if (!g) continue;
        CHECK(g->ok);
        // Positions sampled, and their roles in the first resolved chunk.
        const castlemist::world::TerrainMaterial* tm = nullptr;
        for (const auto& c : s.terrain.chunks)
            if (c.material.resolved && c.material.texIndexRoles.size() == amats[0].second) { tm = &c.material; break; }
        CHECK(tm != nullptr);
        if (!tm) continue;
        std::set<castlemist::world::TerrainTexRole> roles;
        int sampled = 0;
        for (const GameSamplerCPU& smp : g->samplers) {
            if (smp.gameTex < 0) continue;
            CHECK(static_cast<size_t>(smp.gameTex) < amats[0].second);
            if (static_cast<size_t>(smp.gameTex) < tm->texIndexRoles.size()) roles.insert(tm->texIndexRoles[smp.gameTex]);
            ++sampled;
        }
        std::printf("    map %u: %d positional samplers, %zu roles\n", mapId, sampled, roles.size());
        CHECK(roles.count(castlemist::world::TerrainTexRole::Color) == 1);
        CHECK(roles.count(castlemist::world::TerrainTexRole::Blend) == 1);
        std::vector<std::string> names;
        std::vector<D3D11_INPUT_ELEMENT_DESC> el;
        CHECK(game_input_layout(g->vsDXBC, names, el));
        for (const D3D11_INPUT_ELEMENT_DESC& e : el) {
            const UINT size = e.Format == DXGI_FORMAT_R32G32_FLOAT ? 8u : 12u;
            CHECK(e.AlignedByteOffset + size <= sizeof(GameTerrainVtx));
        }

        // Fog: the haze slot the view takes (choose_env_block), day.
        const auto& sky = s.environment.sky;
        CHECK(sky.present);
        const auto block = castlemist::exportgltf::sky::choose_env_block(sky);
        const castlemist::model::Extractor::MapHaze* h =
            block.zone >= 0 && !sky.zones[static_cast<size_t>(block.zone)].haze.empty()
                ? &sky.zones[static_cast<size_t>(block.zone)].haze[0]
                : (sky.haze.empty() ? nullptr : &sky.haze[0]);
        CHECK(h != nullptr);
        if (h) {
            GameHaze gh;
            std::memcpy(gh.farColor, h->farColor, sizeof gh.farColor);
            std::memcpy(gh.nearColor, h->nearColor, sizeof gh.nearColor);
            std::memcpy(gh.distRange, h->distRange, sizeof gh.distRange);
            std::memcpy(gh.heightRange, h->heightRange, sizeof gh.heightRange);
            const GameFog f = game_fog_uniforms(gh);
            std::printf("    map %u: day haze distance %.0f..%.0f, height %.0f..%.0f, far (%.2f %.2f %.2f %.2f)\n",
                        mapId, h->distRange[0], h->distRange[1], h->heightRange[0], h->heightRange[1],
                        h->farColor[0], h->farColor[1], h->farColor[2], h->farColor[3]);
            CHECK(f.param0[0] > 0);
        }

        // Every chunk with tiles builds on a device.
        HWND wnd = game_window(160, 120);
        if (!wnd) SKIP_NO_DEVICE("no window");
        struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
        WorldView v;
        CREATE_VIEW_OR_SKIP(v, wnd);
        v.set_world(s);
        v.set_shading(WorldShading::InGame);
        v.add_terrain_game_materials({{amats[0].first, g}});
        const WorldCamera cam = v.frame_all(nullptr);
        v.prepare_shader(cam, 0);
        size_t withTiles = 0;
        for (const auto& c : s.terrain.chunks) {
            if (!c.material.resolved || c.material.texIndexRoles.size() != c.material.texIndexFileIds.size() ||
                c.material.texIndexFileIds.empty() || c.material.materialFileId == 0)
                continue;
            withTiles += castlemist::world::terrain_grid_indices(c).size() > 0 || c.holes.empty();
        }
        std::printf("    map %u: %d chunks built, %d failed, of %zu with tiles\n", mapId, v.stats().terrainChunksBuilt,
                    v.stats().terrainChunksFailed, withTiles);
        CHECK_EQ(v.stats().terrainChunksFailed, 0);
        CHECK_EQ(static_cast<size_t>(v.stats().terrainChunksBuilt), withTiles);
        CHECK_EQ(v.stats().gameFog, 0);
    }
}

// ---- Real data: In-game water on Queensdale and Lion's Arch ----------------
// Each map's light preset picks a water preset on AMAT 187551 (the env water,
// map-game-look-plan.md §7). Its trace keeps the engine targets' roles (scene
// depth 35, scene colour copy 36, reflection 46), binds the preset's shore and
// specular constants through the shader tokens (SpecularCp's power, ShoreDepth
// and ShoreColor as stored), and its VS reads only POSITION, NORMAL and COLOR.
// On a device the water mesh builds on it (waiting for its textures).
CM_TEST(world_game, ingame_real_water_amat_traces_and_builds) {
    Gw2Dat& dat = ingame_dat_or_skip();
    for (const uint32_t mapId : {192711u, 191000u}) {
        const castlemist::world::WorldScene s = castlemist::world::load_world(dat, mapId, *castlemist::tpl::get());
        const auto* w = world_water_preset(s);
        CHECK(w != nullptr);
        if (!w) continue;
        CHECK_EQ(w->materialFileId, 187551u);
        const auto g = trace_water_game_material(dat, w->materialFileId, w->textureFileIds.size(), w->constantTokens,
                                                 w->constantValues);
        CHECK(g != nullptr);
        if (!g) continue;
        CHECK(g->ok);
        std::set<int> roles;
        int material = 0;
        for (const GameSamplerCPU& smp : g->samplers) {
            if (smp.engineRole) roles.insert(smp.engineRole);
            if (smp.gameTex >= 0) {
                CHECK(static_cast<size_t>(smp.gameTex) < w->textureFileIds.size());
                ++material;
            }
        }
        std::printf("    map %u: water preset %d, %d material samplers, engine roles", mapId,
                    s.environment.light.presetIndex, material);
        for (int r : roles) std::printf(" %d", r);
        std::printf("\n");
        CHECK(roles.count(35) == 1 && roles.count(36) == 1 && roles.count(46) == 1);
        CHECK(material >= 2);
        auto constant = [](const std::vector<GameShaderUniform>& us, const std::vector<GameConstOverride>& cs,
                           const char* name, float out[4]) {
            for (const GameShaderUniform& u : us)
                if (u.name == name)
                    for (const GameConstOverride& c : cs)
                        if (c.byteOff == u.byteOff) {
                            std::memcpy(out, c.value, 4 * sizeof(float));
                            return true;
                        }
            return false;
        };
        float spec[4] = {}, shoreDepth[4] = {}, shoreColor[4] = {};
        CHECK(constant(g->psUniforms, g->psConsts, "SpecularCp", spec));
        CHECK(constant(g->vsUniforms, g->vsConsts, "ShoreDepth", shoreDepth));
        CHECK(constant(g->psUniforms, g->psConsts, "ShoreColor", shoreColor));
        std::printf("    map %u: SpecularCp (%.3f %.3f %.3f %.0f), ShoreDepth %.1f, ShoreColor (%.3f %.3f %.3f)\n", mapId,
                    spec[0], spec[1], spec[2], spec[3], shoreDepth[0], shoreColor[0], shoreColor[1], shoreColor[2]);
        CHECK_NEAR(spec[3], 2048.0f, 0.5f);
        CHECK(shoreDepth[0] > 0);
        std::vector<std::string> names;
        std::vector<D3D11_INPUT_ELEMENT_DESC> el;
        CHECK(game_input_layout(g->vsDXBC, names, el));
        for (const std::string& n : names) CHECK(n == "POSITION" || n == "NORMAL" || n == "COLOR");

        HWND wnd = game_window(160, 120);
        if (!wnd) SKIP_NO_DEVICE("no window");
        struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
        WorldView v;
        CREATE_VIEW_OR_SKIP(v, wnd);
        v.set_world(s);
        v.set_shading(WorldShading::InGame);
        v.add_water_game_material({w->materialFileId, g});
        WorldCamera cam = v.frame_all(nullptr);
        CHECK(v.focus_water(cam));
        v.render(cam);
        std::printf("    map %u: water state %d, %.2f MB, focus (%.0f %.0f %.0f)\n", mapId, v.stats().waterGameState,
                    v.stats().waterMB, cam.pos[0], cam.pos[1], cam.pos[2]);
        CHECK_EQ(v.stats().waterGameState, 1);   // built; its textures were never given
        CHECK(v.stats().waterMB > 0);
        CHECK_EQ(v.stats().waterGame, 0);        // the Materials preset water stands in meanwhile
    }
}

// Animated props (map-game-look-plan.md §8): Queensdale's smooth-skinned gate
// (model 81068, AMAT 75863) and salmon (70828, AMAT 22906) carry their AMAT's
// skinned VS (effect variant 1). Its uniform table has `mat4 grbones[255]`
// (byte 368 on the gate, 304 on the salmon: fewer TexTransforms before it)
// and its BLENDINDICES lay out as uint4 over GVertex::bidx; the torch
// (71947) is rigid only and needs none.
CM_TEST(world_game, ingame_real_animated_props_carry_their_skinned_vs) {
    Gw2Dat& dat = ingame_dat_or_skip();
    for (const uint32_t fid : {81068u, 70828u, 71947u}) {
        const std::shared_ptr<ModelPreview> pv = load_model_by_fileid(dat, fid, true);
        CHECK(pv != nullptr);
        if (!pv) continue;
        int smooth = 0, rigid = 0, fed = 0;
        for (const ModelMeshCPU& mesh : pv->meshes) {
            const GameSkinKind k = game_mesh_skin_kind(mesh.hasSkin, mesh.fvf);
            if (k == GameSkinKind::Rigid) ++rigid;
            if (k != GameSkinKind::Smooth) continue;
            ++smooth;
            const GameMaterial* g = nullptr;
            for (const GameMaterial& x : pv->gameMaterials)
                if (x.index == mesh.materialIndex) g = &x;
            CHECK(g != nullptr);
            if (!g || !g->ok) continue;
            CHECK(!g->vsSkinDXBC.empty());
            if (g->vsSkinDXBC.empty()) continue;
            ++fed;
            bool bones = false;
            for (const GameShaderUniform& u : g->vsSkinUniforms)
                if (u.name == "grbones") {
                    bones = true;
                    CHECK_EQ(u.type, 4);
                    CHECK_EQ(u.byteOff, fid == 81068u ? 368 : 304);   // after the TexTransforms each VS has
                    CHECK_EQ(u.vec4s, 1020);
                }
            CHECK(bones);
            std::vector<std::string> names;
            std::vector<D3D11_INPUT_ELEMENT_DESC> el;
            CHECK(game_input_layout(g->vsSkinDXBC, names, el));
            bool idx = false;
            for (const D3D11_INPUT_ELEMENT_DESC& e : el)
                if (std::string(e.SemanticName) == "BLENDINDICES") {
                    idx = true;
                    CHECK(e.Format == DXGI_FORMAT_R32G32B32A32_UINT);
                }
            CHECK(idx);
        }
        std::printf("    model %u: %zu meshes, %d smooth (%d with a skinned VS), %d rigid\n", fid, pv->meshes.size(),
                    smooth, fed, rigid);
        if (fid == 71947u) {
            CHECK_EQ(smooth, 0);
            CHECK(rigid > 0);
        } else {
            CHECK(smooth > 0);
            CHECK_EQ(fed, smooth);
        }
    }
}
