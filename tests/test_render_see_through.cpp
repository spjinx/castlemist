/// @file
/// @brief See-through surfaces (extract/see_through.h) baked with D3DCompile snippets.
///
/// In the render test target only because that one links d3dcompiler. No test opens Gw2.dat.

#include "test_framework.h"

#include "castlemist/extract/see_through.h"
#include "castlemist/extract/shader_recipe.h"

#include <d3dcompiler.h>

#include <chrono>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace castlemist;

namespace {

constexpr uint64_t kAlpha = 0x6565000, kPremultiplied = 0x6262000, kAdd = 0x2222000;   // bgfx blend bits

std::vector<uint8_t> compile(const std::string& src, const char* target) {
    ID3DBlob *b = nullptr, *err = nullptr;
    std::vector<uint8_t> out;
    if (SUCCEEDED(D3DCompile(src.data(), src.size(), "snippet", nullptr, nullptr, "main", target, 0, 0, &b, &err))) {
        const auto* p = static_cast<const uint8_t*>(b->GetBufferPointer());
        out.assign(p, p + b->GetBufferSize());
    } else if (err) {
        std::fprintf(stderr, "D3DCompile: %s\n", static_cast<const char*>(err->GetBufferPointer()));
    }
    if (b) b->Release();
    if (err) err->Release();
    return out;
}

const char* kVs = R"(
cbuffer C : register(b0) { float4x4 WorldViewProjection; };
struct VO { float2 uv : TEXCOORD0; float4 pos : SV_POSITION; };
VO main(float3 p : POSITION, float2 uv : TEXCOORD0) { VO o; o.uv = uv; o.pos = mul(WorldViewProjection, float4(p, 1)); return o; }
)";

// One square whose picture is 64 x 64 (left half alpha 64, right half 192, all orange), drawn by @p body:
// `t` is the texel, `s` the scene behind it, K a constant of the material.
ModelPreview square(const std::string& body, uint64_t state, bool scene = false) {
    ModelPreview m;
    ModelTextureCPU t;
    t.width = t.height = 64;
    t.fileId = 7;
    for (int i = 0; i < 64 * 64; ++i) t.rgba.insert(t.rgba.end(), {200, 100, 50, uint8_t(i % 64 < 32 ? 64 : 192)});
    m.textures.push_back(t);
    GameMaterial g;
    g.ok = true;
    g.renderState = state;
    g.vsDXBC = compile(kVs, "vs_5_0");
    g.psDXBC = compile(std::string("cbuffer C : register(b0) { float4 K; };\n"
                                   "Texture2D T : register(t0); Texture2D S : register(t1); SamplerState P : register(s0); SamplerState Q : register(s1);\n"
                                   "float4 main(float2 uv : TEXCOORD0) : SV_TARGET { float4 t = T.Sample(P, uv); ") +
                           (scene ? "float4 s = S.Sample(Q, uv); " : "") + body + " }",
                       "ps_5_0");
    CHECK(!g.vsDXBC.empty());
    CHECK(!g.psDXBC.empty());
    g.vsUniforms.push_back({"WorldViewProjection", 2, 0, 0, 4});
    g.psUniforms.push_back({"K", 2, 1, 0, 1});
    g.psConsts.push_back({0, {0.5f, 3.0f, 0.0f, 1.0f}});
    auto r = std::make_shared<extract::ShaderRecipe>();
    r->decoded = true;
    GameSamplerCPU s;
    s.gameTex = 0;
    s.fileId = 7;
    s.role = "diffuse";
    g.samplers.push_back(s);
    r->samplers.resize(scene ? 2 : 1);
    r->samplers[0].slot = 0;
    r->samplers[0].textureIndex = 0;
    r->samplers[0].uvSets = {0};
    if (scene) {
        GameSamplerCPU e;
        e.slot = 1;
        e.global = 1;
        e.engineRole = 36;
        g.samplers.push_back(e);
        r->samplers[1].slot = 1;
        r->samplers[1].textureIndex = 36;
        r->samplers[1].global = "global36";
        r->samplers[1].uvSets = {0};
        for (auto& c : r->samplers[1].channels) c.uses.push_back("emission");
    }
    g.recipe = r;
    ModelMaterialCPU mat;
    mat.diffuseTex = 0;
    mat.hasRenderState = true;
    mat.renderState = state;
    if (extract::is_see_through(g)) mat.seeThrough = std::make_shared<const GameMaterial>(g);
    m.materials.push_back(mat);
    ModelMeshCPU q;
    for (int k = 0; k < 4; ++k) {
        GVertex v{};
        v.px = v.u = float(k & 1);
        v.py = v.v = float(k >> 1);
        v.nz = v.tx = v.by = 1;
        q.vertices.push_back(v);
    }
    q.indices = {0, 1, 2, 1, 3, 2};
    m.meshes.push_back(q);
    return m;
}

struct Px { int r, g, b, a; };
Px at(const ModelPreview& m, int x) {
    const ModelTextureCPU& t = m.textures.at(size_t(m.materials[0].surfaceTex));
    const uint8_t* p = &t.rgba[(size_t(t.height / 2) * size_t(t.width) + size_t(x)) * 4];
    return {p[0], p[1], p[2], p[3]};
}
bool is(const Px& p, int r, int g, int b, int a) {
    const auto near_ = [](int x, int y) { return x - y <= 2 && y - x <= 2; };
    if (near_(p.r, r) && near_(p.g, g) && near_(p.b, b) && near_(p.a, a)) return true;
    std::printf("  got %d %d %d %d, want %d %d %d %d\n", p.r, p.g, p.b, p.a, r, g, b, a);
    return false;
}

}  // namespace

CM_TEST(see_through, a_blended_material_takes_its_opacity_from_its_own_shader) {
    ModelPreview m = square("return float4(t.rgb, t.a * K.x);", kAlpha);
    extract::bake_surfaces(m);
    CHECK_EQ(m.materials[0].surfaceTex, 1);
    CHECK(is(at(m, 10), 200, 100, 50, 32));
    CHECK(is(at(m, 50), 200, 100, 50, 96));
    // Again: the picture is replaced, not added to.
    extract::bake_surfaces(m);
    CHECK_EQ(m.textures.size(), size_t(2));
}

CM_TEST(see_through, a_glow_covers_as_much_as_it_is_bright) {
    ModelPreview m = square("return float4(t.rgb * K.x, 1);", kAdd);
    extract::bake_surfaces(m);
    CHECK(m.materials[0].surfaceTex >= 0);
    CHECK(is(at(m, 10), 255, 128, 64, 100));
}

// Some holograms fade out near the middle of the world, where an export has its model.
CM_TEST(see_through, a_glow_that_is_nothing_near_the_middle_is_drawn_where_the_game_shows_it) {
    const char* vs = R"(
cbuffer C : register(b0) { row_major float4x4 World; row_major float4x4 ViewProjection; };
struct VO { float2 uv : TEXCOORD0; float far_ : TEXCOORD1; float4 pos : SV_POSITION; };
VO main(float3 p : POSITION, float2 uv : TEXCOORD0) {
    VO o; float4 w = mul(World, float4(p, 1)); o.uv = uv; o.far_ = saturate((abs(w.z) - 24) / 24); o.pos = mul(ViewProjection, w); return o; }
)";
    ModelPreview m = square("return float4(t.rgb * K.x, 1);", kAdd);
    GameMaterial g = *m.materials[0].seeThrough;
    g.vsDXBC = compile(vs, "vs_5_0");
    g.vsUniforms = {{"World", 2, 0, 0, 4}, {"ViewProjection", 2, 0, 64, 4}};
    g.psDXBC = compile("Texture2D T : register(t0); SamplerState P : register(s0);\n"
                       "float4 main(float2 uv : TEXCOORD0, float f : TEXCOORD1) : SV_TARGET { return float4(T.Sample(P, uv).rgb * 0.5 * f, 1); }", "ps_5_0");
    g.psUniforms.clear();
    g.psConsts.clear();
    CHECK(!g.vsDXBC.empty());
    CHECK(!g.psDXBC.empty());
    m.materials[0].seeThrough = std::make_shared<const GameMaterial>(g);
    extract::bake_surfaces(m);
    CHECK(m.materials[0].surfaceTex >= 0);
    CHECK(is(at(m, 10), 255, 128, 64, 100));
}

CM_TEST(see_through, premultiplied_colour_comes_out_straight) {
    ModelPreview m = square("return float4(t.rgb * t.a, t.a);", kPremultiplied);
    extract::bake_surfaces(m);
    CHECK(m.materials[0].surfaceTex >= 0);
    CHECK(is(at(m, 50), 200, 100, 50, 192));
}

CM_TEST(see_through, glass_that_draws_the_scene_itself_lets_it_through) {
    // Half of what is behind it, and a little blue.
    ModelPreview m = square("return float4(s.rgb * K.x + float3(0, 0, 0.2), 1);", 0, true);
    CHECK(m.materials[0].seeThrough != nullptr);
    extract::bake_surfaces(m);
    CHECK(m.materials[0].surfaceTex >= 0);
    CHECK(is(at(m, 10), 0, 0, 102, 128));
}

CM_TEST(see_through, solid_and_cut_out_materials_stay_as_they_are) {
    // No blend, no scene: the alpha is a mask of some kind, and is not asked about.
    ModelPreview solid = square("return t;", 0);
    CHECK(solid.materials[0].seeThrough == nullptr);
    // Blended, but solid with holes: hair.
    ModelPreview hair = square("clip(t.a - 0.5); return float4(t.rgb, 1);", kAlpha);
    ModelPreview full = square("return float4(t.rgb, 1);", kAlpha);
    for (ModelPreview* m : {&solid, &hair, &full}) {
        extract::bake_surfaces(*m);
        CHECK_EQ(m->materials[0].surfaceTex, -1);
        CHECK_EQ(m->textures.size(), size_t(1));
    }
}

// The same square, by a shader that reads where in the world it is: `h` is the height, 0 at the sea.
ModelPreview by_height(const std::string& body) {
    ModelPreview m = square("return t;", kPremultiplied);
    auto g = std::make_shared<GameMaterial>(*m.materials[0].seeThrough);
    g->vsDXBC = compile(R"(
cbuffer C : register(b0) { row_major float4x4 World; row_major float4x4 ViewProjection; };
struct VO { float2 uv : TEXCOORD0; float h : TEXCOORD1; float4 pos : SV_POSITION; };
VO main(float3 p : POSITION, float2 uv : TEXCOORD0) {
    VO o; float4 w = float4(mul(World, float4(p, 1)).xyz, 1); o.uv = uv; o.h = w.z; o.pos = mul(ViewProjection, w); return o;
}
)", "vs_5_0");
    g->vsUniforms = {{"World", 4, 0, 0, 4}, {"ViewProjection", 4, 0, 64, 4}};
    g->psDXBC = compile("Texture2D T : register(t0); SamplerState P : register(s0);\n"
                        "float4 main(float2 uv : TEXCOORD0, float h : TEXCOORD1) : SV_TARGET { float4 t = T.Sample(P, uv); " + body + " }",
                        "ps_5_0");
    CHECK(!g->vsDXBC.empty());
    CHECK(!g->psDXBC.empty());
    m.materials[0].seeThrough = std::move(g);
    return m;
}

CM_TEST(see_through, what_fades_at_the_sea_is_drawn_high_above_it) {
    // As the game's holograms: nothing within 1 of the sea, all of it 24 away.
    ModelPreview m = by_height("float a = t.a * smoothstep(1, 24, abs(h)); return float4(t.rgb * a, a);");
    extract::bake_surfaces(m);
    CHECK(m.materials[0].surfaceTex >= 0);
    CHECK(is(at(m, 10), 200, 100, 50, 64));
    CHECK(is(at(m, 50), 200, 100, 50, 192));
}

CM_TEST(see_through, a_pattern_by_height_stays_where_it_was) {
    ModelPreview m = by_height("float a = 0.5 + 0.5 * cos(h * 0.5); return float4(t.rgb * a, a);");
    extract::bake_surfaces(m);
    CHECK(m.materials[0].surfaceTex < 0);   // at the sea it is solid all over
    m = by_height("float a = 0.5 + 0.25 * cos(h * 0.5); return float4(t.rgb * a, a);");
    extract::bake_surfaces(m);
    CHECK(m.materials[0].surfaceTex >= 0);
    CHECK(is(at(m, 10), 200, 100, 50, 191));
}

CM_TEST(see_through, what_shows_only_from_far_off_or_in_the_sun_is_not_empty) {
    // As the game's far rocks: nothing nearer than 1000 units.
    ModelPreview far_off = square("return t;", kAlpha);
    auto g = std::make_shared<GameMaterial>(*far_off.materials[0].seeThrough);
    g->vsDXBC = compile(R"(
cbuffer C : register(b0) { float4 CameraPosition; };
struct VO { float2 uv : TEXCOORD0; float d : TEXCOORD1; float4 pos : SV_POSITION; };
VO main(float3 p : POSITION, float2 uv : TEXCOORD0) { VO o; o.uv = uv; o.d = length(p - CameraPosition.xyz); o.pos = float4(p, 1); return o; }
)", "vs_5_0");
    g->vsUniforms = {{"CameraPosition", 2, 0, 0, 1}};
    g->psDXBC = compile("Texture2D T : register(t0); SamplerState P : register(s0);\n"
                        "float4 main(float2 uv : TEXCOORD0, float d : TEXCOORD1) : SV_TARGET { float4 t = T.Sample(P, uv); t.a *= smoothstep(1000, 3000, d); return t; }",
                        "ps_5_0");
    CHECK(!g->vsDXBC.empty());
    CHECK(!g->psDXBC.empty());
    far_off.materials[0].seeThrough = g;
    extract::bake_surfaces(far_off);
    CHECK(far_off.materials[0].surfaceTex >= 0);
    CHECK(is(at(far_off, 50), 200, 100, 50, 192));

    // As the light on a sea bed: the picture times the colour of the sun.
    ModelPreview lit = square("return float4(t.rgb * K.rgb, 1);", kAdd);
    g = std::make_shared<GameMaterial>(*lit.materials[0].seeThrough);
    g->psUniforms[0].name = "shSunColor";
    g->psConsts.clear();
    lit.materials[0].seeThrough = g;
    extract::bake_surfaces(lit);
    CHECK(lit.materials[0].surfaceTex >= 0);
    CHECK(is(at(lit, 10), 255, 128, 64, 200));

    // What no light and no place shows stays empty.
    ModelPreview none = square("return float4(t.rgb * K.z, 1);", kAdd);
    extract::bake_surfaces(none);
    CHECK(none.materials[0].surfaceTex >= 0);
    CHECK(is(at(none, 10), 0, 0, 0, 0));
}

CM_TEST(see_through, a_moving_opacity_is_not_baked) {
    ModelPreview m = square("return float4(t.rgb, t.a * K.x);", kAlpha);
    m.animClipConsts.resize(1);
    m.animClipConsts[0].resize(1);
    m.animClipConsts[0][0].materialId = m.materials[0].materialId;
    extract::bake_surfaces(m);
    CHECK_EQ(m.materials[0].surfaceTex, -1);
}

CM_TEST(see_through, the_shader_runs_whole_numbers_loops_and_branches) {
    // 0.25 + 0.25 (K.y = 3: i = 1, 2) , and `-(test)` turned into a number, as the game's shaders do.
    ModelPreview m = square("float a = 0; for (int i = 1; i < int(K.y); ++i) a += (i * 3 + 1) / 44.0;"
                            "if (t.a > 0.5) a += 0.25; else a = max(a, 0.1);"
                            "uint bits = (uint(K.y) << 4) | 5; a += (bits == 53) ? 0 : 1;"
                            "return float4(t.rgb, a);", kAlpha);
    extract::bake_surfaces(m);
    CHECK(m.materials[0].surfaceTex >= 0);
    CHECK(is(at(m, 10), 200, 100, 50, 64));
    CHECK(is(at(m, 50), 200, 100, 50, 128));
}

CM_TEST(see_through, a_shader_that_never_ends_gives_up_at_once) {
    // K.z is 0: an endless loop, in each of the 2048 x 2048 texels. One texel's steps are all it gets.
    ModelPreview m = square("float a = 0; [loop] while (a < K.y) a += K.z; return float4(t.rgb, a);", kAlpha);
    ModelTextureCPU& t = m.textures[0];
    t.width = t.height = 2048;
    t.rgba.assign(size_t(2048) * 2048 * 4, 128);
    const auto t0 = std::chrono::steady_clock::now();
    extract::bake_surfaces(m);
    CHECK_EQ(m.materials[0].surfaceTex, -1);
    CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(5));
}

CM_TEST(see_through, a_bake_can_be_stopped_and_an_error_in_a_worker_ends_it_only) {
    ModelPreview m = square("return float4(t.rgb, t.a * K.x);", kAlpha);
    extract::bake_surface(m, 0, nullptr, nullptr, [] { return true; });
    CHECK_EQ(m.materials[0].surfaceTex, -1);
    extract::bake_surface(m, 0, nullptr, nullptr, []() -> bool { throw std::runtime_error("no memory"); });
    CHECK_EQ(m.materials[0].surfaceTex, -1);
    CHECK_EQ(m.textures.size(), size_t(1));
    CHECK(extract::make_surfaces(m, m.materials, {0}, nullptr, nullptr, [] { return true; }).empty());
    // Made apart, then put in: as made in place.
    ModelPreview direct = m;
    extract::bake_surfaces(direct);
    CHECK(extract::surfaces_to_bake(m) == std::vector<uint32_t>{0});
    for (extract::Surface& s : extract::make_surfaces(m, m.materials, {0}, nullptr, nullptr)) extract::put_surface(m, std::move(s));
    CHECK_EQ(m.materials[0].surfaceTex, direct.materials[0].surfaceTex);
    CHECK(m.textures.back().rgba == direct.textures.back().rgba);
}

CM_TEST(see_through, a_kept_surface_serves_until_what_it_read_changes) {
    ModelPreview m = square("return float4(t.rgb, t.a);", kAlpha);
    auto g = std::make_shared<GameMaterial>(*m.materials[0].seeThrough);
    g->samplers[0].fileId = 0;
    g->samplers[0].gameTex = -1;
    g->samplers[0].atlas = 1;
    m.materials[0].seeThrough = g;
    for (GVertex& v : m.meshes[0].vertices) v.u = v.u * 0.4f + 0.05f, v.v = v.v * 0.4f + 0.05f;   // one corner of the atlas
    ModelTextureCPU atlas = m.textures[0];
    extract::SurfaceCache cache;
    const auto bake = [&] {
        cache.next_build();
        ModelPreview copy = m;
        CHECK(extract::bake_surface(copy, 0, &atlas, nullptr, {}, &cache));
        cache.drop_unused();
        ModelPreview fresh = m;
        CHECK(extract::bake_surface(fresh, 0, &atlas));
        CHECK(copy.textures.back().rgba == fresh.textures.back().rgba);
        CHECK_EQ(copy.materials[0].surfaceUv, fresh.materials[0].surfaceUv);
        return cache.hits();
    };
    CHECK_EQ(bake(), size_t(0));
    CHECK_EQ(bake(), size_t(1));
    atlas.rgba[(size_t(50) * 64 + 50) * 4] = 9;   // another piece's part of the atlas
    CHECK_EQ(bake(), size_t(2));
    atlas.rgba[(size_t(10) * 64 + 10) * 4] = 9;   // its own
    CHECK_EQ(bake(), size_t(2));
    m.meshes[0].vertices[0].px = 0.5f;
    CHECK_EQ(bake(), size_t(2));
}
