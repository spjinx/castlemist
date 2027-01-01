/// @file
/// @brief ShaderRecipe (extract/shader_recipe.h) on synthetic D3DCompile snippets and on
///        the real-AMAT fixtures under tests/data/amat.
///
/// Lives in the render test target only because that target already links d3dcompiler;
/// the recipe itself (extract) and the decoder (native) never do. No test opens Gw2.dat.

#include "test_framework.h"
#include "amat_fixtures.h"

#include "castlemist/extract/color_layers.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/extract/shader_recipe.h"
#include "castlemist/native/dxbc_ir.hpp"
#include "castlemist/native/gw2model_types.hpp"
#include "detail/game_uniforms.h"
#include "detail/time_use.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

using castlemist::extract::build_shader_recipe;
using castlemist::extract::ShaderRecipe;
using castlemist::model::AmatSamplerBind;
using castlemist::model::AmatSet;
using castlemist::model::AmatShader;

namespace {

std::vector<uint8_t> compile(const char* src, const char* target, UINT flags = 0) {
    ID3DBlob* b = nullptr;
    ID3DBlob* err = nullptr;
    std::vector<uint8_t> out;
    if (SUCCEEDED(D3DCompile(src, std::strlen(src), "snippet", nullptr, nullptr, "main", target, flags, 0, &b, &err))) {
        const auto* p = static_cast<const uint8_t*>(b->GetBufferPointer());
        out.assign(p, p + b->GetBufferSize());
    } else if (err) {
        std::fprintf(stderr, "D3DCompile: %s\n", static_cast<const char*>(err->GetBufferPointer()));
    }
    if (b) b->Release();
    if (err) err->Release();
    return out;
}

struct Uni { std::string name; int reg; int count; };

// A bgfx v11 blob around `dxbc` with the given uniform table (game_shader.cpp::parse_bgfx layout).
std::vector<uint8_t> bgfx(char kind, const std::vector<Uni>& unis, const std::vector<uint8_t>& dxbc) {
    std::vector<uint8_t> d = {uint8_t(kind), 'S', 'H', 11, 0, 0, 0, 0, 0, 0, 0, 0};
    d.push_back(uint8_t(unis.size()));
    d.push_back(0);
    for (const Uni& u : unis) {
        d.push_back(uint8_t(u.name.size()));
        d.insert(d.end(), u.name.begin(), u.name.end());
        d.push_back(kind == 'F' ? 0x12 : 0x02);  // vec4 (low nibble 2), fragment stage bit
        d.push_back(0);
        d.push_back(uint8_t(u.reg & 0xff)); d.push_back(uint8_t(u.reg >> 8));
        d.push_back(uint8_t(u.count & 0xff)); d.push_back(uint8_t(u.count >> 8));
        d.insert(d.end(), {0, 0, 0, 0});  // ver >= 8, ver >= 10 fields
    }
    const uint32_t n = uint32_t(dxbc.size());
    d.insert(d.end(), reinterpret_cast<const uint8_t*>(&n), reinterpret_cast<const uint8_t*>(&n) + 4);
    d.insert(d.end(), dxbc.begin(), dxbc.end());
    d.insert(d.end(), {0, 0, 0});
    return d;
}

AmatShader shader(std::vector<uint8_t> blob, bool pixel, std::vector<std::pair<uint32_t, uint32_t>> binds = {}) {
    AmatShader s;
    s.isPixel = pixel;
    s.dxbc = std::move(blob);
    for (auto [slot, ti] : binds) {
        AmatSamplerBind b;
        b.textureSlot = slot;
        b.textureIndex = ti;
        s.samplers.push_back(b);
    }
    castlemist::model::classifyShader(s);
    return s;
}

const char* kVs = R"(
cbuffer C : register(b0) { float4x4 ViewProjection; float4 TexTransform1A; float4 TexTransform1B; };
struct VI { float3 pos : POSITION; float4 col : COLOR; float2 uv0 : TEXCOORD0; float2 uv1 : TEXCOORD1; };
struct VO { float4 uv : TEXCOORD0; float4 col : TEXCOORD1; float4 pos : SV_POSITION; };
VO main(VI i) {
    VO o;
    o.pos = mul(float4(i.pos, 1), ViewProjection);
    o.uv.xy = i.uv0;
    o.uv.zw = float2(dot(float3(i.uv1, 1), TexTransform1A.xyz), dot(float3(i.uv1, 1), TexTransform1B.xyz));
    o.col = i.col;
    return o;
})";
const std::vector<Uni> kVsUnis = {{"ViewProjection", 0, 4}, {"TexTransform1A", 64, 1}, {"TexTransform1B", 80, 1}};

const char* kPsHead = R"(
Texture2D t0 : register(t0); SamplerState s0 : register(s0);
Texture2D t2 : register(t2); SamplerState s2 : register(s2);
Texture2D t3 : register(t3); SamplerState s3 : register(s3);
Texture2D t12 : register(t12); SamplerState s12 : register(s12);
Texture2D t14 : register(t14); SamplerState s14 : register(s14);
struct PI { float4 uv : TEXCOORD0; float4 col : TEXCOORD1; float4 pos : SV_POSITION; };
)";

// Builds an AmatSet {vs, ps} from HLSL, with the usual bindings: t0..t11 material texture i,
// t12 scene depth (35), t14 light buffer (34).
AmatSet make_set(const std::string& psBody, const std::vector<Uni>& psUnis, bool withVs = true, UINT flags = 0) {
    AmatSet set;
    const std::string ps = std::string(kPsHead) + psBody;
    const auto psd = compile(ps.c_str(), "ps_5_0", flags);
    CHECK(!psd.empty());
    const auto vsd = compile(kVs, "vs_5_0");
    CHECK(!vsd.empty());
    set.shaders.push_back(shader(bgfx('V', kVsUnis, vsd), false));
    set.shaders.push_back(shader(bgfx('F', psUnis, psd), true, {{0, 0}, {2, 2}, {3, 3}, {12, 35}, {14, 34}}));
    set.vsIndex = withVs ? 0 : -1;
    set.psIndex = 1;
    return set;
}

std::shared_ptr<const ShaderRecipe> recipe(const AmatSet& set, std::vector<std::string> roles = {"diffuse", "normal", "glow", "detail"}) {
    return build_shader_recipe(set, set.vsIndex, set.psIndex, roles, {"glowcol"}, 0, 0, false);
}

const castlemist::extract::RecipeSampler* sampler(const ShaderRecipe& r, int slot) {
    for (const auto& s : r.samplers) if (s.slot == slot) return &s;
    return nullptr;
}
const castlemist::extract::RecipeUniform* uniform(const ShaderRecipe& r, const std::string& n) {
    for (const auto& u : r.uniforms) if (u.name == n) return &u;
    return nullptr;
}
bool has(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }

}  // namespace

// clip(saturate(2a) - 0.5) plus a saturate(2a - 1) shine: a texture discard on the diffuse
// alpha below 0.25, and the diffuse alpha reads as holes-and-shine.
CM_TEST(shader_recipe, clip_and_shine_on_the_diffuse_alpha) {
    const AmatSet set = make_set(R"(
cbuffer C : register(b0) { float4 StencilId; float4 ScreenDims; };
float4 main(PI i) : SV_TARGET {
    float4 d = t0.Sample(s0, i.uv.xy);
    clip(saturate(d.a + d.a) - 0.5);
    float3 light = t14.Sample(s14, i.pos.xy * ScreenDims.zw).rgb;
    float shine = saturate(2 * d.a - 1);
    return float4(d.rgb * light + shine * light, StencilId.x);
})", {{"StencilId", 0, 1}, {"ScreenDims", 16, 1}});
    const auto r = recipe(set);
    CHECK(r->decoded);
    CHECK_EQ(r->discard.size(), size_t(1));
    const auto& d = r->discard[0];
    CHECK_EQ(d.kind, std::string("texture"));
    CHECK_EQ(d.slot, 0);
    CHECK_EQ(d.channel, 3);
    CHECK_EQ(d.role, std::string("diffuse"));
    CHECK_EQ(d.curve, std::string("sat(2a)-0.5"));
    CHECK(d.hasThreshold && std::fabs(d.threshold - 0.25) < 1e-6);
    CHECK_EQ(r->alpha.diffuseAlpha, std::string("holesAndShine"));
    CHECK_EQ(r->alpha.output, std::string("constant"));
    CHECK_EQ(r->alpha.constantUniform, std::string("StencilId"));
    CHECK(r->lighting.lit);
    CHECK(r->lighting.lightBuffer);
    CHECK(r->legacyTextureDiscard);
}

CM_TEST(dxbc_texture_discard, compiled_texture_reads_feed_clip) {
    namespace dxbc = castlemist::dxbc;
    const std::pair<const char*, uint32_t> reads[] = {
        {"t0.Sample(s0, i.uv.xy).a", dxbc::kSample},
        {"t0.Load(int3(int2(i.pos.xy), 0)).a", dxbc::kLd},
        {"t0.GatherAlpha(s0, i.uv.xy).x", dxbc::kGather4},
    };
    for (const auto& [expression, opcode] : reads) {
        const std::string src = std::string(kPsHead) +
            "float4 main(PI i) : SV_TARGET { clip(" + expression + " - 0.25); return i.col; }";
        const auto code = compile(src.c_str(), "ps_5_0");
        CHECK(!code.empty());
        const auto p = dxbc::decode(code);
        CHECK(p.complete);
        CHECK(std::any_of(p.code.begin(), p.code.end(), [&](const auto& ins) {
            return ins.opcode == opcode;
        }));
        CHECK(castlemist::model::dxbcHasDiscard(code.data(), code.size()));
        CHECK(castlemist::model::dxbcHasTextureDiscard(code.data(), code.size()));
        CHECK(dxbc::legacyHasTextureDiscard(p));
    }
}

CM_TEST(dxbc_texture_discard, stipple_only) {
    namespace dxbc = castlemist::dxbc;
    const std::string src = std::string(kPsHead) + R"(
float4 main(PI i) : SV_TARGET {
    clip(i.col.a - t12.Sample(s12, i.pos.xy).r);
    return i.col;
})";
    const auto code = compile(src.c_str(), "ps_5_0");
    CHECK(!code.empty());
    CHECK(castlemist::model::dxbcHasDiscard(code.data(), code.size()));
    CHECK(!castlemist::model::dxbcHasTextureDiscard(code.data(), code.size()));
    CHECK(dxbc::textureDiscard(dxbc::decode(code)) == dxbc::TextureDiscard::None);
}

// Compile unoptimised so the colour sample stays before the engine's stipple
// discard, as in GW2's colour shaders.
CM_TEST(shader_recipe, stipple_after_sample_is_not_a_texture_discard) {
    const AmatSet set = make_set(R"(
cbuffer C : register(b0) { float4 ScreenDims; float4 fxclr; float4 StippleDensity; };
float4 main(PI i) : SV_TARGET {
    float4 d = t0.Sample(s0, i.uv.xy);
    float n = t12.Sample(s12, i.pos.xy * ScreenDims.zw * StippleDensity.x).r;
    clip(abs(fxclr.x - fxclr.w) - n);
    return d;
})", {{"ScreenDims", 0, 1}, {"fxclr", 16, 1}, {"StippleDensity", 32, 1}}, true, D3DCOMPILE_SKIP_OPTIMIZATION);
    const auto r = recipe(set);
    CHECK_EQ(r->discard.size(), size_t(1));
    CHECK_EQ(r->discard[0].kind, std::string("stipple"));
    CHECK(!has(r->discard[0].parts, "texture"));
    // the program samples t0 before the discard, which is what fooled the old scanner
    bool sampledFirst = false;
    {
        const auto& ps = set.shaders[1].dxbc;
        const auto p = castlemist::dxbc::decodeBgfx(ps.data(), ps.size());
        for (const auto& ins : p.code) {
            if (ins.opcode == castlemist::dxbc::kDiscard) break;
            if (ins.opcode == castlemist::dxbc::kSample && ins.ops[2].reg() == 0) sampledFirst = true;
        }
    }
    CHECK(sampledFirst);
    CHECK(!set.shaders[1].hasTextureDiscard);
    CHECK(!r->legacyTextureDiscard);
    const auto* t0 = sampler(*r, 0);
    CHECK(t0 && !has(t0->channels[3].uses, "discard"));
}

// Vertex COLOR through the VS: reaches a lit addend and the output alpha. TEXCOORD1 with
// TexTransform1 feeds t3; TEXCOORD0 untransformed feeds t0.
CM_TEST(shader_recipe, vertex_colour_and_uv_sets) {
    const AmatSet set = make_set(R"(
cbuffer C : register(b0) { float4 ScreenDims; };
float4 main(PI i) : SV_TARGET {
    float4 d = t0.Sample(s0, i.uv.xy);
    float4 m = t3.Sample(s3, i.uv.zw);
    float3 light = t14.Sample(s14, i.pos.xy * ScreenDims.zw).rgb;
    return float4(d.rgb * i.col.rgb * m.rgb * light, d.a * i.col.a);
})", {{"ScreenDims", 0, 1}});
    const auto r = recipe(set);
    CHECK(r->inputs.vertexColor);
    CHECK_EQ(r->inputs.vertexColorChannels, std::string("xyzw"));
    CHECK(has(r->inputs.vertexColorFeeds, "lit"));
    CHECK(has(r->inputs.vertexColorFeeds, "opacity"));
    const auto* t3 = sampler(*r, 3);
    CHECK(t3 != nullptr);
    CHECK_EQ(t3->uvSets.size(), size_t(1));
    CHECK_EQ(t3->uvSets[0], 1);
    CHECK_EQ(t3->uvTransforms.size(), size_t(1));
    CHECK_EQ(t3->uvTransforms[0], std::string("TexTransform1"));
    const auto* t0 = sampler(*r, 0);
    CHECK(t0 && t0->uvSets.size() == 1 && t0->uvSets[0] == 0 && t0->uvTransforms.empty());
    CHECK_EQ(r->confidence.uv, std::string("proven"));
    CHECK_EQ(r->alpha.output, std::string("opacity"));
    CHECK_EQ(r->alpha.diffuseAlpha, std::string("opacity"));
}

// The game's soft edge (DepthFade in the client's shader library, AMAT texture role 35 on slot
// 12): found with its width, whether a constant of the material, one of the shader or a
// reciprocal. A stipple on the same slot is no soft edge, and does not count as a depth reader.
CM_TEST(shader_recipe, a_soft_edge_and_how_wide_it_is) {
    using castlemist::extract::reads_scene_depth;
    using castlemist::extract::shader_depth_fade;
    const std::vector<Uni> unis = {{"ScreenDims", 0, 1}, {"depfade", 16, 1}};
    const auto fade = [&](const std::string& body, const std::vector<GameConstOverride>& consts) {
        const AmatSet set = make_set("cbuffer C : register(b0) { float4 ScreenDims; float4 depfade; };\n"
                                     "float4 main(PI i) : SV_TARGET { float d = t12.Sample(s12, i.pos.xy * ScreenDims.xy).x;\n" + body,
                                     unis);
        return shader_depth_fade(set.shaders[1].dxbc, consts);
    };
    const std::string cut = "float cut = saturate((d * ScreenDims.w - ScreenDims.z - i.uv.z) / ";
    const std::string end = "); return i.col * smoothstep(0, 1, cut); }";
    CHECK_EQ(fade(cut + "depfade.x" + end, {{16, {12, 0, 0, 0}}}), 12.0f);
    CHECK_EQ(fade(cut + "depfade.y" + end, {{16, {12, 7, 0, 0}}}), 7.0f);
    CHECK_EQ(fade(cut + "depfade.x" + end, {}), 0.0f);   // the material does not set it
    CHECK(std::fabs(fade(cut + "17.0" + end, {}) - 17.0f) < 1e-3f);
    CHECK_EQ(fade("return i.col * d; }", {{16, {12, 0, 0, 0}}}), 0.0f);
    CHECK_EQ(fade("return i.col * saturate(d / depfade.x); }", {{16, {12, 0, 0, 0}}}), 0.0f);   // no distance
    CHECK_EQ(shader_depth_fade({}, {}), 0.0f);

    CHECK(reads_scene_depth(unis));
    CHECK_FALSE(reads_scene_depth(std::vector<Uni>{{"ScreenDims", 0, 1}, {"StippleDensity", 16, 1}, {"fxclr", 32, 1}}));
    CHECK_FALSE(reads_scene_depth(std::vector<Uni>{{"fxclr", 0, 1}}));
}

// The game's particle shaders: some leave the alpha of the texture to the picture's own black (AMAT 20760),
// others multiply it into the colour. Only the first are told, with how many times they add it up.
CM_TEST(shader_recipe, a_colour_without_its_textures_alpha) {
    const std::vector<Uni> unis = {{"ScreenDims", 0, 1}};
    const auto whole = [&](const std::string& body, bool blended) {
        const AmatSet set = make_set("cbuffer C : register(b0) { float4 ScreenDims; };\nfloat4 main(PI i) : SV_TARGET { float4 t = t0.Sample(s0, i.uv.xy);\n" + body, unis);
        return castlemist::extract::build_shader_recipe(set, 0, 1, {"diffuse"}, {}, blended ? 0x4242000 : 0, 0, false)->alpha.wholeColour;
    };
    const auto red = [&](const std::string& body) {
        const AmatSet set = make_set("cbuffer C : register(b0) { float4 ScreenDims; };\nfloat4 main(PI i) : SV_TARGET { float4 t = t0.Sample(s0, i.uv.xy);\n" + body, unis);
        return castlemist::extract::build_shader_recipe(set, 0, 1, {"diffuse"}, {}, 0x4242000, 0, false)->alpha.redIsOpacity;
    };
    CHECK(red("return float4(t.rgb, saturate(t.a + i.col.a - 1) * i.col.r); }"));
    CHECK(red("float o = saturate(t.a + i.col.a - 1) * i.col.r; return float4(t.rgb * o, o); }"));
    CHECK_FALSE(red("return float4(t.rgb * i.col.rgb, t.a * i.col.a); }"));
    CHECK_FALSE(red("float o = t.a * i.col.a * i.col.r; return float4(t.r * o, t.gb, o); }"));
    CHECK_FALSE(red("return float4(t.rgb * i.col.rgb, t.a * i.col.a * i.col.r); }"));
    const std::string twice = "float3 c = t.rgb * i.col.a * i.col.rgb; return float4(c + c, t.a * i.col.a); }";
    CHECK_EQ(whole(twice, true), 2.0f);
    CHECK_EQ(whole(twice, false), 0.0f);
    // As the game has it: with a soft edge before the scene and with fog.
    CHECK_EQ(whole("float e = saturate((t12.Sample(s12, i.pos.xy * ScreenDims.xy).x * ScreenDims.w - ScreenDims.z - i.uv.z) / 17); e = e * e * (3 - 2 * e);\n"
                   "float3 c = t.rgb * i.col.a * i.col.rgb; return float4(c + c, t.a * i.col.a) * e * (1 - i.uv.w); }", true), 2.0f);
    CHECK_EQ(whole("return float4(t.rgb * i.col.rgb * i.col.a, t.a * i.col.a); }", true), 1.0f);
    CHECK_EQ(whole("return float4(t.rgb * i.col.rgb * i.col.a * t.a, t.a * i.col.a); }", true), 0.0f);
    CHECK_EQ(whole("return float4(t.rgb * i.col.rgb, t.a * i.col.a); }", true), 0.0f);   // the blend takes the opacity
    CHECK_EQ(whole("return float4(t.rgb * i.col.rgb * i.col.a * saturate(t.a * 2), t.a); }", true), 0.0f);
    CHECK_EQ(whole("return float4(t.rgb * i.col.rgb * i.col.a + ScreenDims.rgb, t.a); }", true), 0.0f);
}

// An unlit addend: glow.rgb * saturate(2 diffuse.a - 1) * glowcol is emission, the rest lit.
CM_TEST(shader_recipe, unlit_glow_addend_is_emission) {
    const AmatSet set = make_set(R"(
cbuffer C : register(b0) { float4 glowcol; float4 ScreenDims; };
float4 main(PI i) : SV_TARGET {
    float4 d = t0.Sample(s0, i.uv.xy);
    float3 light = t14.Sample(s14, i.pos.xy * ScreenDims.zw).rgb;
    float3 g = t2.Sample(s2, i.uv.xy).rgb * saturate(2 * d.a - 1) * glowcol.rgb;
    return float4(d.rgb * light + g, 1);
})", {{"glowcol", 0, 1}, {"ScreenDims", 16, 1}});
    const auto r = recipe(set);
    CHECK(r->lighting.litAddends > 0);
    CHECK(r->lighting.unlitAddends > 0);
    CHECK_EQ(r->lighting.unclassifiedAddends, 0);
    CHECK(!r->emission.empty());
    bool glowSlot = false, alphaSlot = false;
    for (const auto& e : r->emission) {
        for (const auto& s : e.sources) {
            if (s.slot == 2 && s.role == "glow") glowSlot = true;
            if (s.slot == 0 && s.channels == "a") alphaSlot = true;
        }
        CHECK(has(e.gates, "glowcol"));
    }
    CHECK(glowSlot);
    CHECK(alphaSlot);
    CHECK_EQ(r->alpha.diffuseAlpha, std::string("glow"));
    const auto* g = uniform(*r, "glowcol");
    CHECK(g && g->bound && g->kind == "material");
}

// The soft-edge shape of the game's effect shaders (AMAT 20760): the compiler ends with
// `mul r0.xyzw, r0.xxxx, r1.xyzw`, whose alpha takes the old r0.x and not the red just written.
CM_TEST(shader_recipe, fade_written_over_itself_keeps_the_channels_apart) {
    namespace dxbc = castlemist::dxbc;
    const AmatSet set = make_set(R"(
float4 main(PI i) : SV_TARGET {
    float f = saturate(i.uv.z);
    f = f * f * (3 - 2 * f);
    float4 c = t0.Sample(s0, i.uv.xy) * i.col.a;
    c.rgb *= i.col.rgb;
    c.rgb = c.rgb + c.rgb;
    return c * f * (1 - i.uv.w);
})", {});
    const auto p = dxbc::decodeBgfx(set.shaders[1].dxbc.data(), set.shaders[1].dxbc.size());
    CHECK(std::any_of(p.code.begin(), p.code.end(), [](const auto& i) {
        return i.opcode == dxbc::kMul && i.ops[0].type == dxbc::kOpTemp && i.ops[0].mask == 15 &&
               std::any_of(i.ops.begin() + 1, i.ops.end(), [&](const auto& o) {
                   return o.type == dxbc::kOpTemp && o.reg() == i.ops[0].reg() && o.swz[3] != 3;
               });
    }));
    const auto r = recipe(set);
    const auto* t0 = sampler(*r, 0);
    CHECK(t0 != nullptr);
    for (size_t c = 0; c < 3; ++c) CHECK(!has(t0->channels[c].uses, "opacity"));
    CHECK(has(t0->channels[3].uses, "opacity"));
}

// The env tint read as a scalar: only envcr.x.
CM_TEST(shader_recipe, envcr_components_read) {
    const AmatSet set = make_set(R"(
cbuffer C : register(b0) { float4 envcr; float4 ScreenDims; };
float4 main(PI i) : SV_TARGET {
    float4 d = t0.Sample(s0, i.uv.xy);
    float3 light = t14.Sample(s14, i.pos.xy * ScreenDims.zw).rgb;
    return float4(d.rgb * light * (1 + envcr.x), 1);
})", {{"envcr", 0, 1}, {"ScreenDims", 16, 1}});
    const auto r = recipe(set);
    const auto* u = uniform(*r, "envcr");
    CHECK(u != nullptr);
    CHECK_EQ(u->components, std::string("x"));
    const auto* sd = uniform(*r, "ScreenDims");
    CHECK(sd && sd->components == "zw");
}

// o0.rgb = albedo * a, o0.a = a: premultiplied.
CM_TEST(shader_recipe, premultiplied_output) {
    const AmatSet set = make_set(R"(
cbuffer C : register(b0) { float4 diffade; };
float4 main(PI i) : SV_TARGET {
    float4 d = t0.Sample(s0, i.uv.xy);
    float a = d.a * diffade.x;
    return float4(d.rgb * a, a);
})", {{"diffade", 0, 1}});
    const auto r = recipe(set);
    CHECK_EQ(r->alpha.output, std::string("premultiplied"));
    CHECK(!r->lighting.lit);
}

// Twins: the same body with other texture slots (same AMAT texture indices) and another
// cbuffer order hash alike; the raw blobs do not.
CM_TEST(shader_recipe, twin_hash_ignores_slots_and_cbuffer_layout) {
    const char* a = R"(
Texture2D tA : register(t0); SamplerState sA : register(s0);
cbuffer C : register(b0) { float4 tint; float4 boost; };
float4 main(float4 uv : TEXCOORD0) : SV_TARGET { return tA.Sample(sA, uv.xy) * tint + boost.x; })";
    const char* b = R"(
Texture2D tA : register(t5); SamplerState sA : register(s5);
cbuffer C : register(b0) { float4 boost; float4 tint; };
float4 main(float4 uv : TEXCOORD0) : SV_TARGET { return tA.Sample(sA, uv.xy) * tint + boost.x; })";
    AmatSet sa, sb;
    sa.shaders.push_back(shader(bgfx('F', {{"tint", 0, 1}, {"boost", 16, 1}}, compile(a, "ps_5_0")), true, {{0, 0}}));
    sb.shaders.push_back(shader(bgfx('F', {{"boost", 0, 1}, {"tint", 16, 1}}, compile(b, "ps_5_0")), true, {{5, 0}}));
    sa.psIndex = sb.psIndex = 0;
    const auto ra = build_shader_recipe(sa, -1, 0, {}, {}, 0, 0, false);
    const auto rb = build_shader_recipe(sb, -1, 0, {}, {}, 0, 0, false);
    CHECK(ra->psHash != rb->psHash);
    CHECK_EQ(ra->psNormHash, rb->psNormHash);
}

// No colour pixel shader (1465535 writes no colour, 3413450 has no shaders: psIndex -1): nothing derivable.
CM_TEST(shader_recipe, no_pixel_shader_is_not_derivable) {
    AmatSet set;
    const auto r = build_shader_recipe(set, -1, -1, {}, {}, 0, 0, false);
    CHECK(!r->decoded);
    CHECK(!r->unhandled.empty());
    CHECK_EQ(r->confidence.alpha, std::string("unknown"));
}

// Same inputs, same shared recipe.
CM_TEST(shader_recipe, recipes_are_cached) {
    const AmatSet set = make_set(R"(
cbuffer C : register(b0) { float4 diffade; };
float4 main(PI i) : SV_TARGET { return t0.Sample(s0, i.uv.xy) * diffade.x; })", {{"diffade", 0, 1}});
    const auto a = recipe(set);
    const auto b = recipe(set);
    CHECK(a.get() == b.get());
    const auto c = recipe(set, {"normal"});  // other roles: another recipe
    CHECK(a.get() != c.get());
}

// ---- real AMAT fixtures (tests/data/amat/<AMAT>/ or GW2_TEST_AMAT_DIR, amat_fixtures.h) ------

namespace {

std::vector<uint8_t> read_file(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

AmatShader load_shader(const std::string& base, bool pixel) {
    AmatShader s;
    s.isPixel = pixel;
    s.dxbc = read_file(castlemist::test_amat::amat_file(base + ".bgfxsh"));
    std::ifstream b(castlemist::test_amat::amat_file(base + ".binds"));
    uint32_t slot, ti;
    while (b >> slot >> ti) {
        AmatSamplerBind x;
        x.textureSlot = slot;
        x.textureIndex = ti;
        s.samplers.push_back(x);
    }
    castlemist::model::classifyShader(s);
    return s;
}

std::shared_ptr<const ShaderRecipe> fixture(uint32_t amat) {
    const std::string dir = std::to_string(amat) + "/";  // relative to the fixture folder
    std::ifstream info(castlemist::test_amat::amat_file(dir + "info.txt"));
    AmatSet set;
    std::string k;
    long long v;
    int prepass = -1;
    uint64_t rs = 0;
    uint32_t pf = 0;
    while (info >> k >> v) {
        if (k == "psIndex") set.psIndex = int(v);
        else if (k == "vsIndex") set.vsIndex = int(v);
        else if (k == "renderState") rs = uint64_t(v);
        else if (k == "passFlags") pf = uint32_t(v);
        else if (k == "prepass") prepass = int(v);
    }
    set.shaders.resize(size_t(std::max({set.psIndex, set.vsIndex, prepass}) + 1));
    set.shaders[size_t(set.psIndex)] = load_shader(dir + "ps_" + std::to_string(set.psIndex), true);
    set.shaders[size_t(set.vsIndex)] = load_shader(dir + "vs_" + std::to_string(set.vsIndex), false);
    if (prepass >= 0) set.shaders[size_t(prepass)] = load_shader(dir + "prepass_" + std::to_string(prepass), true);
    return build_shader_recipe(set, set.vsIndex, set.psIndex, {}, {}, rs, pf, false);
}

}  // namespace

// vrchat_maps.cpp hardcodes envScalar for these three AMATs; the shader reads envcr.x only.
CM_TEST(shader_recipe_fixtures, envcr_scalar_amats_read_x) {
    for (uint32_t id : {3576632u, 3576633u, 3121869u}) {
        const auto r = fixture(id);
        CHECK(r->decoded);
        const auto* u = uniform(*r, "envcr");
        CHECK(u != nullptr);
        CHECK_EQ(u->components, std::string("x"));
    }
    const auto* u = uniform(*fixture(561567), "envcr");  // an RGB env tint, for contrast
    CHECK(u && u->components == "xyzw");
}

// The real prepass shaders that read AMAT texture role 35 for a stipple: they declare
// StippleDensity beside ScreenDims, and get no depth.
CM_TEST(shader_recipe_fixtures, stipples_are_no_depth_readers) {
    for (const char* file : {"13822/prepass_88", "19910/prepass_48", "2449347/prepass_73", "3576632/prepass_64", "53858/prepass_48"}) {
        std::ifstream f(castlemist::test_amat::amat_file(std::string(file) + ".bgfxsh"), std::ios::binary);
        const std::vector<uint8_t> blob((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        const castlemist::dxbc::BgfxBlob b = castlemist::dxbc::parseBgfx(blob.data(), blob.size());
        CHECK(b.ok);
        CHECK(std::any_of(b.uniforms.begin(), b.uniforms.end(), [](const auto& u) { return u.name == "ScreenDims"; }));
        CHECK_FALSE(castlemist::extract::reads_scene_depth(b.uniforms));
    }
}

// The dead firs' branch cards: colour discard on t0.a below 0.25, prepass the same plus a
// stipple scaled by it.
CM_TEST(shader_recipe_fixtures, dead_fir_cards_discard_on_t0_alpha) {
    const auto r = fixture(3374291);
    int colour = 0, prepassTex = 0, mixed = 0;
    for (const auto& d : r->discard) {
        if (d.pass == "colour") {
            ++colour;
            CHECK_EQ(d.kind, std::string("texture"));
            CHECK_EQ(d.slot, 0);
            CHECK_EQ(d.textureIndex, 0);
            CHECK_EQ(d.channel, 3);
            CHECK_EQ(d.curve, std::string("sat(2a)-0.5"));
            CHECK(d.hasThreshold && std::fabs(d.threshold - 0.25) < 1e-6);
        } else if (d.kind == "texture") {
            ++prepassTex;
        } else if (d.kind == "mixed") {
            ++mixed;
        }
    }
    CHECK_EQ(colour, 1);
    CHECK_EQ(prepassTex, 1);
    CHECK_EQ(mixed, 1);
    CHECK(r->legacyTextureDiscard);
}

// Shine with no texture discard (13822), clip + shine (561567), premultiplied glass (57224),
// a cutout layer (53858), a decal lerped by saturate(2 decal.a) (69623).
CM_TEST(shader_recipe_fixtures, research_note_spot_checks) {
    {
        const auto r = fixture(13822);
        for (const auto& d : r->discard) CHECK(d.kind != "texture");
        const auto* t0 = sampler(*r, 0);
        CHECK(t0 && has(t0->channels[3].uses, "lit"));
        bool shine = false;
        for (const auto& c : t0->channels[3].curves) shine = shine || c.find("sat(2a-1)") != std::string::npos;
        CHECK(shine);
    }
    {
        const auto r = fixture(561567);
        bool clip = false;
        for (const auto& d : r->discard) clip = clip || (d.pass == "colour" && d.kind == "texture" && d.curve == "sat(2a)-0.5");
        CHECK(clip);
        const auto* t0 = sampler(*r, 0);
        CHECK(t0 && has(t0->channels[3].curves, "sat(2a-1)"));
        bool glow = false;
        for (const auto& e : r->emission) glow = glow || has(e.gates, "glofade");
        CHECK(glow);
    }
    CHECK_EQ(fixture(57224)->alpha.output, std::string("premultiplied"));
    {
        const auto r = fixture(53858);
        bool cut = false;
        for (const auto& d : r->discard) cut = cut || (d.pass == "colour" && d.kind == "texture" && d.slot == 1 && d.channel == 0);
        CHECK(cut);
    }
    {
        const auto* t1 = sampler(*fixture(69623), 1);
        CHECK(t1 && has(t1->channels[3].curves, "lerp by sat(2a)"));
    }
    for (uint32_t id : {19910u, 69623u, 53858u, 13822u, 2449347u, 54122u, 1261260u}) {
        const auto r = fixture(id);
        CHECK(r->decoded);
        CHECK(r->psHash != 0 && r->psNormHash != 0 && r->vsHash != 0);
    }
}

// Does the clock move the picture (render/detail/time_use.h)? One scrolling glow, asked with
// different constants and textures.
CM_TEST(time_use, follows_time_to_the_picture) {
    const char* vs = R"(
cbuffer C : register(b0) { float4 Time; float4 speed; float4 wind; };
struct VO { float4 uv : TEXCOORD0; float4 pos : SV_POSITION; };
VO main(float3 pos : POSITION, float2 uv : TEXCOORD0) {
    VO o;
    o.uv = float4(uv, uv + frac(Time.x * speed.xy));
    o.pos = float4(pos + sin(Time.x) * wind.xyz, 1);
    return o;
}
)";
    const char* ps = R"(
cbuffer C : register(b0) { float4 Time; float4 pulse; float4 edge; };
Texture2D base : register(t0); Texture2D glow : register(t1); SamplerState s : register(s0);
float4 main(float4 uv : TEXCOORD0) : SV_TARGET {
    float4 c = base.Sample(s, uv.xy);
    clip(c.a + Time.x * edge.x - 0.25);
    return float4(c.rgb + glow.Sample(s, uv.zw).rgb * (1 - pulse.x * Time.z), c.a * Time.z);
}
)";
    using castlemist::render::TimeInputs;
    using castlemist::render::TimeUse;
    const auto v = bgfx('V', {{"Time", 0, 1}, {"speed", 16, 1}, {"wind", 32, 1}}, compile(vs, "vs_5_0"));
    const auto p = bgfx('F', {{"Time", 0, 1}, {"pulse", 16, 1}, {"edge", 32, 1}}, compile(ps, "ps_5_0"));
    CHECK(TimeUse::declares_time(v));
    const TimeUse use(v, p);
    const auto moves = [&](std::map<std::string, float> set, std::optional<float> glow, bool colour, bool alpha) {
        TimeInputs in;
        in.uniform = [&](const std::string& name, int) -> std::optional<float> { return set[name]; };
        in.texel = [&](int slot, int) { return slot == 1 ? glow : std::nullopt; };
        in.colour = colour;
        in.alpha = alpha;
        return use.moves(in);
    };
    CHECK(!moves({}, std::nullopt, true, false));                       // declared, all speeds 0
    CHECK(moves({{"speed", 0.1f}}, std::nullopt, true, false));         // the glow scrolls
    CHECK(!moves({{"speed", 0.1f}}, 0.0f, true, false));                // a black glow map
    CHECK(!moves({{"speed", 0.1f}}, 1.0f, true, false));                // or a plain one
    CHECK(!moves({{"speed", 1e-20f}}, std::nullopt, true, false));      // a file's idea of 0
    CHECK(moves({{"pulse", 0.4f}}, 1.0f, true, false));                 // it pulses instead
    CHECK(!moves({{"pulse", 0.4f}}, 0.0f, true, false));
    CHECK(!moves({{"pulse", 0.4f}}, 1.0f, false, false));               // no colour written
    CHECK(moves({{"wind", 0.5f}}, 0.0f, false, false));                 // the shape itself sways
    CHECK(moves({{"edge", 0.5f}}, 0.0f, true, false));                  // or is cut away
    CHECK(moves({}, 0.0f, true, true));                                 // alpha, when it blends
}

// The clock the game's shaders read: seconds to scroll by, and waves to pulse by. The same second is the same clock.
CM_TEST(time_use, the_clock_is_seconds_and_waves) {
    for (const double s : {0.0, 1.5, 66.76, 86401.25}) {
        const std::vector<float> t = castlemist::render::game_time(s);
        CHECK_EQ(t.size(), size_t{4});
        CHECK_NEAR(t[0], float(std::fmod(s, 28800.0)), 1e-3f);
        for (size_t c = 1; c < 4; ++c) CHECK(std::abs(t[c]) <= 1.0f);
        CHECK(t == castlemist::render::game_time(s));
    }
    const std::vector<float> top = castlemist::render::game_time(60.25), slow = castlemist::render::game_time(62.5);
    CHECK_NEAR(top[1], 1.0f, 1e-4f);    // 1, 3 and 10 seconds
    CHECK_NEAR(castlemist::render::game_time(60.75)[2], 1.0f, 1e-4f);
    CHECK_NEAR(slow[3], 1.0f, 1e-4f);
    float dark = 1, bright = 0;   // how a glow of theirs goes over a minute: never out for good
    for (double s = 60; s < 120; s += 0.1) {
        const std::vector<float> t = castlemist::render::game_time(s);
        const float glow = std::clamp(1.0f - 0.4f * (t[2] + 1) * (t[3] + 1) / 2, 0.0f, 1.0f);
        dark = std::min(dark, glow), bright = std::max(bright, glow);
    }
    CHECK(dark < 0.5f && bright > 0.95f);
}

CM_TEST(time_use, blend_factors_that_read_an_alpha) {
    using castlemist::render::blend_reads_source_alpha;
    using castlemist::render::blend_reads_target_alpha;
    CHECK(blend_reads_source_alpha(0x6565) && !blend_reads_target_alpha(0x6565));   // SrcAlpha, InvSrcAlpha
    CHECK(!blend_reads_source_alpha(0x2222) && !blend_reads_target_alpha(0x2222));  // One, One
    CHECK(!blend_reads_source_alpha(0x2828) && blend_reads_target_alpha(0x2828));   // One, InvDstAlpha
    CHECK(blend_reads_source_alpha(0x222b) && blend_reads_target_alpha(0x222b));    // SrcAlphaSat, One
    CHECK(!blend_reads_target_alpha(0x7722));   // the alpha's own factors change no colour
}

// ---- extract/color_layers.h: the layers read off made-up shaders with the game's own sums ----

namespace {
using castlemist::extract::ColorLayerRules;
using castlemist::extract::LayerCurve;

/// `body` works out float3 c from d (t0), e (t2), m (t3), p (t4), g (t5); then the light.
ColorLayerRules layers_of(const std::string& body) {
    const std::string src = std::string(kPsHead) + R"(
Texture2D t4 : register(t4); Texture2D t5 : register(t5);
cbuffer C : register(b0) { float4 modfade; float4 deccol; float4 prjfall; float4 ModelColor; float4 odd; float4 decuvs; };
float4 main(PI i) : SV_Target {
    float4 d = t0.Sample(s0, i.uv.xy), e = t2.Sample(s0, i.uv.zw), m = t3.Sample(s0, i.uv.zw),
           p = t4.Sample(s0, i.uv.xy), g = t5.Sample(s0, i.uv.zw);
    float3 c;
)" + body + "\n    return float4(c * t14.Sample(s14, i.uv.xy).rgb, 1);\n}";
    const auto ps = compile(src.c_str(), "ps_5_0");
    CHECK(!ps.empty());
    AmatSet set;
    set.shaders.push_back(shader(bgfx('F', {{"modfade", 0, 1}, {"deccol", 16, 1}, {"prjfall", 32, 1}, {"ModelColor", 48, 1}, {"odd", 64, 1}, {"decuvs", 80, 1}}, ps),
                                 true, {{0, 0}, {2, 2}, {3, 3}, {4, 4}, {5, 5}, {14, 34}}));
    return castlemist::extract::find_color_layers(set, 0);
}
}  // namespace

CM_TEST(color_layers, a_decal_with_a_mask_and_a_dirt_map) {
    const ColorLayerRules r = layers_of("c = lerp(d.rgb, e.rgb, saturate(2 * e.a) * m.r) * g.rgb * 2;");
    CHECK_EQ(r.why, std::string());
    CHECK_EQ(r.layers.size(), size_t(2));
    if (r.layers.size() != 2) return;
    CHECK_EQ(r.layers[0].texture, 0);
    CHECK_EQ(r.layers[1].texture, 2);
    CHECK_EQ(r.layers[1].weight.size(), size_t(2));
    if (r.layers[1].weight.size() != 2) return;
    CHECK(r.layers[1].weight[0].texture == 2 && r.layers[1].weight[0].channel == 3 && r.layers[1].weight[0].curve == LayerCurve::Twice);
    CHECK(r.layers[1].weight[1].texture == 3 && r.layers[1].weight[1].channel == 0 && r.layers[1].weight[1].curve == LayerCurve::Plain);
    for (const auto& l : r.layers) {
        CHECK_FALSE(l.facing);
        CHECK(l.times.size() == 1 && l.times[0].texture == 5 && l.times[0].fade.empty());
    }
}

CM_TEST(color_layers, snow_on_top_of_a_decal) {
    const ColorLayerRules r = layers_of(R"(
    float3 n = normalize(i.col.xyz);
    float up = (1 - n.z) * 0.5;
    c = lerp(d.rgb, e.rgb, saturate(2 * e.a)) * 2 * g.rgb;
    c = lerp(c, p.rgb, saturate(2 * p.a) * smoothstep(prjfall.x, prjfall.y, up * up));)");
    CHECK_EQ(r.why, std::string());
    CHECK_EQ(r.layers.size(), size_t(3));
    if (r.layers.size() != 3) return;
    CHECK(r.layers[1].texture == 2 && !r.layers[1].facing && r.layers[1].times.size() == 1);
    CHECK(r.layers[2].texture == 4 && r.layers[2].facing && r.layers[2].times.empty());
}

CM_TEST(color_layers, a_faded_dirt_map_and_the_placement_colour) {
    const ColorLayerRules r = layers_of(R"(
    float3 b = d.rgb * ModelColor.rgb * 2;
    b = lerp(b, b * g.rgb * 2, modfade.x);
    c = lerp(b, e.rgb, e.a);)");
    CHECK_EQ(r.why, std::string());
    CHECK_EQ(r.layers.size(), size_t(2));
    if (r.layers.size() != 2) return;
    CHECK(r.layers[0].times.size() == 1 && r.layers[0].times[0].fade == "modfade");
    CHECK(r.layers[0].modelColor);
    CHECK_FALSE(r.layers[1].modelColor);
    CHECK(r.layers[1].times.empty());
    CHECK(r.layers[1].weight.size() == 1 && r.layers[1].weight[0].curve == LayerCurve::Plain);
}

CM_TEST(color_layers, a_sum_it_does_not_know_gives_no_rule) {
    CHECK(layers_of("c = lerp(d.rgb, e.rgb, sin(3 * m.g) * e.a);").layers.empty());
    CHECK(layers_of("c = lerp(d.rgb * pow(odd.x, 3), e.rgb, e.a);").layers.empty());   // a constant it cannot place
    CHECK(layers_of("e = t2.Sample(s0, i.uv.zw + decuvs.x); c = lerp(d.rgb, e.rgb, e.a);").layers.empty());   // moved
    const ColorLayerRules one = layers_of("c = d.rgb;");
    CHECK(one.layers.size() == 1 && one.layers[0].times.empty());
}

CM_TEST(color_layers, a_scaled_texture_and_the_material_s_own_colours) {
    const ColorLayerRules r = layers_of("e = t2.Sample(s0, i.uv.zw * decuvs.x); c = lerp(d.rgb, e.rgb * deccol.rgb * 2, saturate(2 * e.a));");
    CHECK_EQ(r.why, std::string());
    CHECK_EQ(r.layers.size(), size_t(2));
    if (r.layers.size() != 2) return;
    CHECK(r.layers[0].tints.empty());
    CHECK(r.layers[1].tints == std::vector<std::string>{"deccol"});
    CHECK_EQ(r.layers[1].gain, 2.0f);
    CHECK(r.uvScale.size() == 1 && r.uvScale.count(2) && r.uvScale.at(2) == "decuvs");
    const ColorLayerRules one = layers_of("c = d.rgb * deccol.rgb * t14.Sample(s14, i.uv.xy).rgb;");   // alone: read off the whole sum, lit as the game does (the light buffer squared)
    CHECK(one.layers.size() == 1 && one.layers[0].tints.size() == 1 && one.layers[0].gain == 1.0f);
}
