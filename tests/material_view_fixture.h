/// @file
/// @brief A hand-built AMAT for the material viewer's tests: a GRMT header, a TOOL
///        chunk and a BGFX chunk with two vertex shaders and one pixel shader, each a
///        bgfx blob around a minimal DXBC container, over a template with the real
///        field names (AmatGrV6, AmatMaterialV3, AmatToolParamsV3). Nothing is copied
///        from game data.
///
/// Shared by test_extract_material_view.cpp and test_ui_shell_material.cpp.

#pragma once

#include "anim_view_fixture.h"

#include "castlemist/extract/material_view.h"
#include "castlemist/native/gw2model.hpp"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace material_fixture {

namespace cm = castlemist::model;
namespace ex = castlemist::extract;
using anim_fixture::arrayOf;
using anim_fixture::embed;
using anim_fixture::field;
using anim_fixture::make_packfile;
using anim_fixture::Payload;
using anim_fixture::put16;
using anim_fixture::put32;
using anim_fixture::put4cc;
using anim_fixture::scalars;
using cm::json;

inline uint64_t tok(const char* name) { return cm::tokenizeBoneName(name); }

constexpr uint32_t kHigh = 805394902u;    ///< token32 "high"
constexpr uint32_t kLow = 805317257u;     ///< token32 "low"
/// blend src-alpha, inv-src-alpha on both channels, alpha ref 128.
constexpr uint64_t kBlendState = 0x0000800006565000ull;

// ------------------------------------------------------------------ DXBC --

struct SigIn { const char* name; uint32_t index, reg; uint8_t mask; uint32_t type = 3; };

inline std::vector<uint8_t> signature_chunk(const std::vector<SigIn>& els) {
    std::vector<uint8_t> c;
    put32(c, uint32_t(els.size()));
    put32(c, 8);
    const size_t strings = 8 + 24 * els.size();
    std::string names;
    std::vector<uint32_t> offs;
    for (const SigIn& e : els) { offs.push_back(uint32_t(strings + names.size())); names += e.name; names.push_back('\0'); }
    for (size_t i = 0; i < els.size(); ++i) {
        put32(c, offs[i]);
        put32(c, els[i].index);
        put32(c, 0);
        put32(c, els[i].type);
        put32(c, els[i].reg);
        put32(c, els[i].mask | (uint32_t(els[i].mask) << 8));
    }
    c.insert(c.end(), names.begin(), names.end());
    while (c.size() % 4) c.push_back(0);
    return c;
}

/// A DXBC container: ISGN, OSGN, SHEX (dcl_temps 1; ret) and, when @p stat >= 0, a
/// STAT chunk whose instruction count is @p stat. The hash is left zero.
inline std::vector<uint8_t> dxbc(bool pixel, int stat, const std::vector<SigIn>& in, const std::vector<SigIn>& out) {
    std::vector<std::pair<const char*, std::vector<uint8_t>>> chunks;
    chunks.push_back({"ISGN", signature_chunk(in)});
    chunks.push_back({"OSGN", signature_chunk(out)});
    std::vector<uint8_t> shex;
    put32(shex, (pixel ? 0u : 1u) << 16 | 5u << 4 | 0u);
    put32(shex, 5);
    put32(shex, 104u | (2u << 24));   // dcl_temps 1
    put32(shex, 1);
    put32(shex, 62u | (1u << 24));    // ret
    chunks.push_back({"SHEX", shex});
    if (stat >= 0) {
        std::vector<uint8_t> st;
        put32(st, uint32_t(stat));
        for (int k = 0; k < 36; ++k) put32(st, 0);
        chunks.push_back({"STAT", st});
    }
    std::vector<uint8_t> d;
    put4cc(d, "DXBC");
    d.insert(d.end(), 16, 0);
    put32(d, 1);
    const size_t total_at = d.size();
    put32(d, 0);
    put32(d, uint32_t(chunks.size()));
    const size_t offs_at = d.size();
    for (size_t i = 0; i < chunks.size(); ++i) put32(d, 0);
    for (size_t i = 0; i < chunks.size(); ++i) {
        const uint32_t off = uint32_t(d.size());
        for (int k = 0; k < 4; ++k) d[offs_at + 4 * i + size_t(k)] = uint8_t(off >> (8 * k));
        put4cc(d, chunks[i].first);
        put32(d, uint32_t(chunks[i].second.size()));
        d.insert(d.end(), chunks[i].second.begin(), chunks[i].second.end());
    }
    const uint32_t total = uint32_t(d.size());
    for (int k = 0; k < 4; ++k) d[total_at + size_t(k)] = uint8_t(total >> (8 * k));
    return d;
}

// ------------------------------------------------------------- bgfx blob --

struct Uni { const char* name; uint8_t type; uint8_t num; uint16_t reg, count; };

/// A bgfx v11 blob: magic, two hashes, the uniforms, the code, one zero byte, the
/// attribute ids and the constant buffer size.
inline std::vector<uint8_t> bgfx_blob(bool pixel, const std::vector<Uni>& unis, const std::vector<uint8_t>& code,
                                      const std::vector<uint16_t>& attrs, uint16_t cbsize) {
    std::vector<uint8_t> b = {uint8_t(pixel ? 'F' : 'V'), 'S', 'H', 11};
    put32(b, 0x11111111u);
    put32(b, 0x22222222u);
    put16(b, uint16_t(unis.size()));
    for (const Uni& u : unis) {
        b.push_back(uint8_t(std::strlen(u.name)));
        b.insert(b.end(), u.name, u.name + std::strlen(u.name));
        b.push_back(u.type);
        b.push_back(u.num);
        put16(b, u.reg);
        put16(b, u.count);
        put16(b, 0);   // texInfo (v8+)
        put16(b, 0);   // texFormat (v10+)
    }
    put32(b, uint32_t(code.size()));
    b.insert(b.end(), code.begin(), code.end());
    b.push_back(0);
    b.push_back(uint8_t(attrs.size()));
    for (uint16_t a : attrs) put16(b, a);
    put16(b, cbsize);
    return b;
}

/// The vertex shader the tests read most: five uniforms, five inputs, two outputs.
inline std::vector<uint8_t> vertex_blob() {
    const std::vector<uint8_t> code =
        dxbc(false, 75, {{"POSITION", 0, 0, 7}, {"NORMAL", 0, 1, 7}, {"TANGENT", 0, 2, 7}, {"BITANGENT", 0, 3, 7}, {"TEXCOORD", 0, 4, 3}},
             {{"TEXCOORD", 0, 0, 3}, {"SV_POSITION", 0, 1, 15}});
    return bgfx_blob(false,
                     {{"CameraPosition", 2, 1, 0, 1}, {"ViewProjection", 4, 1, 16, 4}, {"World", 4, 1, 80, 4},
                      {"TexTransform0A", 2, 1, 144, 1}, {"TexTransform0B", 2, 1, 160, 1}},
                     code, {0x0001, 0x0002, 0x0003, 0x0004, 0x0010}, 176);
}

inline std::vector<uint8_t> pixel_blob() {
    const std::vector<uint8_t> code = dxbc(true, -1, {{"TEXCOORD", 0, 0, 3}}, {{"SV_TARGET", 0, 0, 15}});
    return bgfx_blob(true, {{"Diffuse", 0x30, 1, 0, 1}, {"Tint", 0x12, 1, 0, 1}}, code, {}, 16);
}

// -------------------------------------------------------------- template --

inline json material_template() {
    json t;
    t["chunks"]["GRMT"]["6"] = "AmatGrV6";
    t["chunks"]["BGFX"]["3"] = "AmatMaterialV3";
    t["chunks"]["TOOL"]["3"] = "AmatToolParamsV3";
    auto& T = t["types"];
    T["AmatGrV6"]["fields"] = json::array({field("texArrayRange", "byte"), field("texCount", "byte"), field("sortOrder", "byte"),
                                           field("sortTri", "byte"), field("procAnim", "byte"), field("debugFlags", "dword"),
                                           field("flags", "dword"), scalars("texTokens", "token64")});   // 21
    T["AmatMaterialV3"]["fields"] = json::array({arrayOf("shaders", "array_ptr", "AmatShaderV3"),
                                                 arrayOf("samplers", "array_ptr", "AmatSamplerStateV2"),
                                                 arrayOf("techniques", "array_ptr", "AmatTechniqueV2")});   // 24
    T["AmatSamplerStateV2"]["fields"] = json::array({field("state", "dword")});
    T["AmatShaderV3"]["fields"] = json::array({field("isPixelShader", "dword"), embed("dx11Shader", "AmatShaderBinaryV3"),
                                               embed("pbrShader", "AmatShaderBinaryV3")});   // 68
    T["AmatShaderBinaryV3"]["fields"] = json::array({scalars("data", "byte"), arrayOf("constants", "array_ptr", "AmatShaderConstantV2"),
                                                     arrayOf("samplers", "array_ptr", "AmatSamplerConstantV2"),
                                                     arrayOf("bindings", "array_ptr", "AmatShaderBindingV3")});   // 32
    T["AmatShaderConstantV2"]["fields"] = json::array({field("token", "token32")});
    T["AmatSamplerConstantV2"]["fields"] = json::array({field("token", "qword"), field("stateIndex", "dword"),
                                                        field("textureIndex", "dword"), field("textureSlot", "dword")});   // 20
    T["AmatShaderBindingV3"]["fields"] = json::array({field("token", "token64"), field("type", "byte"), field("access", "byte"),
                                                      field("byte", "byte")});
    T["AmatTechniqueV2"]["fields"] = json::array({field("quality", "dword"), arrayOf("passes", "array_ptr", "AmatPassV2")});   // 12
    T["AmatPassV2"]["fields"] = json::array({arrayOf("effects", "array_ptr", "AmatEffectV2")});   // 8
    T["AmatEffectV2"]["fields"] = json::array({field("token", "token64"), field("renderState", "qword"), field("shaderPassFlags", "dword"),
                                               field("pixelShaderIndex", "dword"),
                                               arrayOf("vertexShaderVariants", "array_ptr", "AmatVertexShaderVariantV2")});   // 32
    T["AmatVertexShaderVariantV2"]["fields"] = json::array({field("variant", "dword"), field("vertexShaderIndex", "dword")});   // 8
    T["AmatToolParamsV3"]["fields"] = json::array({field("description", "wchar_ptr"), field("flags", "dword"),
                                                   field("texCoordCount", "byte"), field("texTransformCount", "byte"),
                                                   field("decompressedTextCount", "dword"), scalars("compressedText", "byte"),
                                                   arrayOf("constants", "array_ptr", "AmatToolConstantV3"),
                                                   arrayOf("textures", "array_ptr", "AmatToolTextureV3")});   // 38
    T["AmatToolTextureV3"]["fields"] = json::array({field("texName", "wchar_ptr"), field("texDefaultFile", "wchar_ptr"),
                                                    field("flags", "dword"), scalars("texGen", "dword")});   // 20
    T["AmatToolConstantV3"]["fields"] = json::array({field("token", "token32"), field("displayName", "wchar_ptr"),
                                                     field("defaultValue", "float4"), field("flags", "dword"),
                                                     field("minValue", "float4"), field("maxValue", "float4")});   // 60
    return t;
}

// ----------------------------------------------------------------- chunks --

inline size_t wstr(Payload& p, const char* s) {
    const size_t n = std::strlen(s);
    const size_t at = p.alloc(2 * (n + 1));
    for (size_t i = 0; i < n; ++i) p.u16(at + 2 * i, uint16_t(s[i]));
    return at;
}

inline std::vector<uint8_t> grmt() {
    Payload p;
    const size_t r = p.alloc(21);
    p.u8(r + 0, 1);      // texArrayRange
    p.u8(r + 1, 2);      // texCount
    p.u8(r + 2, 1);      // sortOrder
    p.u8(r + 3, 0);
    p.u8(r + 4, 0);
    p.u32(r + 5, 0);
    p.u32(r + 9, 0x4C);  // flags
    const size_t toks = p.alloc(16);
    p.u64(toks, tok("diffuse"));
    p.u64(toks + 8, tok("normal"));
    p.arr(r + 13, 2, toks);
    return p.b;
}

inline std::vector<uint8_t> tool() {
    Payload p;
    const size_t r = p.alloc(38);
    p.ptr(r, wstr(p, "Hand-built test material"));
    p.u8(r + 8, 2);
    p.u8(r + 9, 1);
    const size_t tex = p.alloc(40);
    p.ptr(tex, wstr(p, "Diffuse map"));
    p.ptr(tex + 20, wstr(p, "Normal map"));
    p.arr(r + 30, 2, tex);
    const size_t k = p.alloc(60);
    p.u32(k, 0x30000001u);
    p.ptr(k + 4, wstr(p, "Tint colour"));
    p.f32(k + 8, 1.0f); p.f32(k + 12, 0.5f); p.f32(k + 16, 0.25f); p.f32(k + 20, 1.0f);
    p.arr(r + 22, 1, k);
    return p.b;
}

inline std::vector<uint8_t> bgfx() {
    Payload p;
    const size_t root = p.alloc(24);
    // Three shaders: 0 and 1 vertex, 2 pixel.
    const size_t sh = p.alloc(68 * 3);
    p.arr(root, 3, sh);
    const std::vector<std::vector<uint8_t>> blobs = {vertex_blob(), vertex_blob(), pixel_blob()};
    for (size_t i = 0; i < 3; ++i) {
        const size_t s = sh + 68 * i;
        p.u32(s, i == 2 ? 0x10 : 1);
        const size_t data = p.bytes(blobs[i]);
        p.arr(s + 4, uint32_t(blobs[i].size()), data);
        if (i == 2) {
            const size_t c = p.alloc(4);
            p.u32(c, kHigh);
            p.arr(s + 12, 1, c);
            const size_t smp = p.alloc(20);
            p.u64(smp, tok("diffuse"));
            p.u32(smp + 8, 1);   // the second sampler state
            p.u32(smp + 12, 0);
            p.u32(smp + 16, 0);
            p.arr(s + 20, 1, smp);
            const size_t second = p.bytes({1, 2, 3, 4, 5});
            p.arr(s + 36, 5, second);
        }
    }
    const size_t states = p.alloc(8);
    p.u32(states, 0x00000000u);
    p.u32(states + 4, 0x00000004u);
    p.arr(root + 8, 2, states);
    // Two techniques: high with two effects, low with one.
    const size_t te = p.alloc(24);
    p.arr(root + 16, 2, te);
    p.u32(te, kHigh);
    p.u32(te + 12, kLow);
    for (int t = 0; t < 2; ++t) {
        const size_t pass = p.alloc(8);
        p.arr(te + 12 * size_t(t) + 4, 1, pass);
        const uint32_t ne = t == 0 ? 2 : 1;
        const size_t ef = p.alloc(32 * ne);
        p.arr(pass, ne, ef);
        // base: ps 2, vs 0 for variant 0, vs 1 for variant 1.
        p.u64(ef, tok("base"));
        p.u64(ef + 8, 0);
        p.u32(ef + 16, 0);
        p.u32(ef + 20, 2);
        const size_t v = p.alloc(16);
        p.u32(v, 0); p.u32(v + 4, 0); p.u32(v + 8, 1); p.u32(v + 12, 1);
        p.arr(ef + 24, 2, v);
        if (ne == 2) {
            p.u64(ef + 32, tok("blend"));
            p.u64(ef + 40, kBlendState);
            p.u32(ef + 48, 0x0040);
            p.u32(ef + 52, 2);
            const size_t v2 = p.alloc(8);
            p.u32(v2, 0); p.u32(v2 + 4, 1);
            p.arr(ef + 56, 1, v2);
        }
    }
    return p.b;
}

/// The whole AMAT.
inline std::vector<uint8_t> amat() {
    return make_packfile("AMAT", {{"GRMT", 6, grmt()}, {"BGFX", 3, bgfx()}, {"TOOL", 3, tool()}});
}

} // namespace material_fixture
