/// @file
/// @brief Extractor readers for world materials and motion: MODL material
///        `texTransforms`, prop `color`/`animSequence`, the env lighting
///        preset index, env `dataGlobal` water presets and terrain chunk
///        `uvData` (docs/research/gw2-world-materials.md §3-§6).
///
/// Every fixture is a hand-built 32-bit-pointer packfile (pfVersion 1) with a
/// minimal template, so these tests need no Gw2.dat and never skip. The real-map
/// checks of the same readers live with the world tests.

#include "test_framework.h"

#include "castlemist/native/gw2model.hpp"

#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <utility>
#include <vector>

using castlemist::model::Extractor;
using castlemist::model::json;

namespace {

// --- packfile building (the pattern of test_core_packfile.cpp) ---

void put16(std::vector<uint8_t>& v, uint16_t x) {
    v.push_back(uint8_t(x)); v.push_back(uint8_t(x >> 8));
}
void put32(std::vector<uint8_t>& v, uint32_t x) {
    for (int i = 0; i < 4; ++i) v.push_back(uint8_t(x >> (8 * i)));
}
void put4cc(std::vector<uint8_t>& v, const char* s) {
    for (int i = 0; i < 4; ++i) v.push_back(uint8_t(s[i]));
}

/// @brief A 32-bit-pointer packfile holding one chunk of the given version.
std::vector<uint8_t> make_packfile(const char* container, const char* chunk, uint16_t version,
                                   const std::vector<uint8_t>& payload) {
    std::vector<uint8_t> f;
    f.push_back('P'); f.push_back('F');
    put16(f, 0x0001);                   // pfVersion 1: 4-byte self-relative pointers
    put16(f, 0);                        // reserved
    put16(f, 12);                       // headerSize -> first chunk
    put4cc(f, container);
    put4cc(f, chunk);
    put32(f, uint32_t(8 + payload.size()));
    put16(f, version);                  // chunk struct version
    put16(f, 16);                       // chunk headerSize
    put32(f, 0);                        // descriptorOffset
    f.insert(f.end(), payload.begin(), payload.end());
    return f;
}

/// @brief A chunk payload laid out by hand. Offsets are payload-relative;
///        pointers are self-relative, so they survive the move into the file.
struct Payload {
    std::vector<uint8_t> b;
    size_t alloc(size_t n) { size_t at = b.size(); b.resize(at + n, 0); return at; }
    void u8(size_t at, uint8_t v) { b[at] = v; }
    void u16(size_t at, uint16_t v) { b[at] = uint8_t(v); b[at + 1] = uint8_t(v >> 8); }
    void u32(size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (8 * i)); }
    void u64(size_t at, uint64_t v) { u32(at, uint32_t(v)); u32(at + 4, uint32_t(v >> 32)); }
    void f32(size_t at, float v) { uint32_t u; std::memcpy(&u, &v, 4); u32(at, u); }
    void ptr(size_t at, size_t target) { u32(at, uint32_t(target - at)); }
    /// array_ptr / ptr_array_ptr header: count, then a pointer at +4.
    void arr(size_t at, uint32_t count, size_t target) { u32(at, count); ptr(at + 4, target); }
    /// A filename target for fileId 1 (0xFF00 * 0x100 + 0x100 - 0xFF00FF), 0-terminated.
    size_t fileOne() { size_t at = alloc(8); u16(at, 0x100); u16(at + 2, 0x100); return at; }
};

json field(const char* name, const char* kind) { return json{{"name", name}, {"kind", kind}}; }
json arrayOf(const char* name, const char* kind, const char* elemStruct) {
    return json{{"name", name}, {"kind", kind}, {"element", json{{"struct", elemStruct}}}};
}
json ptrTo(const char* name, const char* target) {
    return json{{"name", name}, {"kind", "ptr"}, {"target", json{{"struct", target}}}};
}

// The field list of ModelMaterialTexTransformV66, copied from gw2_packfile.json.
json texTransformV66() {
    return json::array({field("flags", "dword"), field("uvIndex", "byte"), field("columns", "byte"),
                        field("rows", "byte"), field("count", "word"), field("fps", "float"),
                        field("scroll", "float2"), field("scrollFreq", "float2"), field("scale", "float2"),
                        field("scaleFreq", "float2"), field("rotate", "float"), field("rotate", "float")});
}
// The field list of ModelMaterialTexTransformV45, copied from gw2_packfile.json.
json texTransformV45() {
    return json::array({field("random", "byte"), field("uvIndex", "byte"), field("columns", "byte"),
                        field("rows", "byte"), field("count", "word"), field("fps", "float"),
                        field("scroll", "float2")});
}

/// @brief MODL template: TRoot{permutations} -> TPerm{materials} -> TMat{texTransforms?}.
json modlTemplate(const json& ttFields, bool withTexTransforms) {
    json t;
    t["chunks"]["MODL"]["66"] = "TRoot";
    t["types"]["TRoot"]["fields"] = json::array({arrayOf("permutations", "array_ptr", "TPerm")});
    t["types"]["TPerm"]["fields"] = json::array({arrayOf("materials", "ptr_array_ptr", "TMat")});
    t["types"]["TMat"]["fields"] = withTexTransforms
        ? json::array({field("sortOrder", "dword"), arrayOf("texTransforms", "array_ptr", "TT")})
        : json::array({field("sortOrder", "dword")});
    t["types"]["TT"]["fields"] = ttFields;
    return t;
}

/// @brief One permutation with one material. `writeTT` fills the material's
///        tail (after sortOrder) and returns nothing; the material is at `mat`.
template <class F>
std::vector<uint8_t> modlFile(size_t matSize, F&& writeTT) {
    Payload p;
    const size_t root = p.alloc(8);          // permutations: array_ptr
    const size_t perm = p.alloc(8);          // materials: ptr_array_ptr
    const size_t matPtrs = p.alloc(4);       // one material pointer
    const size_t mat = p.alloc(matSize);
    p.arr(root, 1, perm);
    p.arr(perm, 1, matPtrs);
    p.ptr(matPtrs, mat);
    p.u32(mat, 7);                           // sortOrder
    writeTT(p, mat);
    return make_packfile("MODL", "MODL", 66, p.b);
}

} // namespace

// Model 1126949's material 0 (§4): two V66 entries, uvIndex 1 and 0, both
// scroll (0, 0.2). The first also sets the two `rotate` fields apart so the
// by-position read of the duplicate name is pinned.
CM_TEST(native_materials, tex_transforms_read_by_name) {
    constexpr size_t kTT = 53;  // V66: 4 + 1 + 1 + 1 + 2 + 4 + 4 * 8 + 4 + 4
    const auto bytes = modlFile(4 + 8, [&](Payload& p, size_t mat) {
        const size_t tt = p.alloc(2 * kTT);
        p.arr(mat + 4, 2, tt);
        // entry 0
        p.u8(tt + 4, 1); p.u8(tt + 5, 1); p.u8(tt + 6, 1); p.u16(tt + 7, 1);
        p.f32(tt + 13, 0.f); p.f32(tt + 17, 0.2f);
        p.f32(tt + 45, 0.25f); p.f32(tt + 49, 0.5f);
        // entry 1
        const size_t e1 = tt + kTT;
        p.u8(e1 + 4, 0); p.f32(e1 + 13, 0.f); p.f32(e1 + 17, 0.2f);
    });
    const auto m = Extractor(bytes, modlTemplate(texTransformV66(), true)).extract();
    CHECK_EQ(m.materials.size(), size_t{1});
    const auto& tt = m.materials[0].texTransforms;
    CHECK_EQ(tt.size(), size_t{2});
    CHECK_EQ(int(tt[0].uvIndex), 1);
    CHECK_EQ(int(tt[0].columns), 1);
    CHECK_EQ(int(tt[0].rows), 1);
    CHECK_EQ(int(tt[0].count), 1);
    CHECK_NEAR(tt[0].scroll[0], 0.0, 1e-6);
    CHECK_NEAR(tt[0].scroll[1], 0.2, 1e-6);
    CHECK_NEAR(tt[0].rotate, 0.25, 1e-6);
    CHECK_NEAR(tt[0].rotate2, 0.5, 1e-6);
    CHECK_EQ(int(tt[1].uvIndex), 0);
    CHECK_NEAR(tt[1].scroll[1], 0.2, 1e-6);
    CHECK_NEAR(tt[1].rotate2, 0.0, 1e-6);
}

// V45 stores `random` where V66 has `flags`, and has no scale/rotate fields:
// those stay 0 rather than being read from the neighbouring bytes.
CM_TEST(native_materials, tex_transforms_v45_without_flags) {
    constexpr size_t kTT = 18;  // V45: 1 + 1 + 1 + 1 + 2 + 4 + 8
    const auto bytes = modlFile(4 + 8, [&](Payload& p, size_t mat) {
        const size_t tt = p.alloc(kTT + 16);  // trailing bytes: what a mis-sized read would see
        p.arr(mat + 4, 1, tt);
        p.u8(tt + 0, 0xAB);                   // random
        p.u8(tt + 1, 2);                      // uvIndex
        p.u8(tt + 2, 1); p.u8(tt + 3, 1); p.u16(tt + 4, 1);
        p.f32(tt + 6, 3.f);                   // fps
        p.f32(tt + 10, 0.5f); p.f32(tt + 14, 0.f);
        p.f32(tt + 18, 9.f); p.f32(tt + 22, 9.f);
    });
    const auto m = Extractor(bytes, modlTemplate(texTransformV45(), true)).extract();
    CHECK_EQ(m.materials.size(), size_t{1});
    const auto& tt = m.materials[0].texTransforms;
    CHECK_EQ(tt.size(), size_t{1});
    CHECK_EQ(tt[0].flags, uint32_t{0});
    CHECK_EQ(int(tt[0].uvIndex), 2);
    CHECK_NEAR(tt[0].fps, 3.0, 1e-6);
    CHECK_NEAR(tt[0].scroll[0], 0.5, 1e-6);
    CHECK_NEAR(tt[0].scale[0], 0.0, 1e-6);
    CHECK_NEAR(tt[0].scale[1], 0.0, 1e-6);
    CHECK_NEAR(tt[0].rotate, 0.0, 1e-6);
}

CM_TEST(native_materials, no_tex_transforms_field_is_empty) {
    const auto bytes = modlFile(4, [](Payload&, size_t) {});
    const auto m = Extractor(bytes, modlTemplate(texTransformV66(), false)).extract();
    CHECK_EQ(m.materials.size(), size_t{1});
    CHECK_EQ(m.materials[0].sortOrder, uint32_t{7});
    CHECK(m.materials[0].texTransforms.empty());
}

// A count that would run past the file is garbage: no entries, no throw.
CM_TEST(native_materials, tex_transforms_past_the_file_are_dropped) {
    const auto bytes = modlFile(4 + 8, [&](Payload& p, size_t mat) {
        const size_t tt = p.alloc(53);
        p.arr(mat + 4, 1000000, tt);
    });
    const auto m = Extractor(bytes, modlTemplate(texTransformV66(), true)).extract();
    CHECK_EQ(m.materials.size(), size_t{1});
    CHECK(m.materials[0].texTransforms.empty());
}

// A file cut in the middle of a texture is refused. Its byte fields used to be read
// from the memory after the file.
CM_TEST(native_materials, a_texture_cut_in_half_is_refused) {
    json t = modlTemplate(texTransformV66(), false);
    t["types"]["TMat"]["fields"].push_back(arrayOf("textures", "array_ptr", "TTex"));
    t["types"]["TTex"]["fields"] = json::array({field("textureFlags", "dword"), field("uvPSInputIndex", "byte"),
                                               field("uvAnimId", "byte")});
    const auto bytes = modlFile(4 + 8, [&](Payload& p, size_t mat) {
        const size_t tex = p.alloc(6 + 4);   // one whole texture and the first field of the next
        p.arr(mat + 4, 2, tex);
    });
    bool refused = false;
    try { Extractor(bytes, t).extract(); } catch (const std::exception&) { refused = true; }
    CHECK(refused);
}

// propAnimArray keeps `color` and `animSequence` (§5: 463 = "on");
// propArray has no animSequence and keeps 0.
CM_TEST(native_materials, prop_color_and_anim_sequence) {
    json t;
    t["chunks"]["prp2"]["21"] = "TProps";
    t["types"]["TProps"]["fields"] = json::array({arrayOf("propArray", "array_ptr", "TObj"),
                                                  arrayOf("propAnimArray", "array_ptr", "TAnim")});
    t["types"]["TObj"]["fields"] = json::array({field("filename", "filename"), field("position", "float3"),
                                                field("color", "byte4"), field("scale", "float")});
    t["types"]["TAnim"]["fields"] = json::array({field("filename", "filename"), field("position", "float3"),
                                                 field("color", "byte4"), field("scale", "float"),
                                                 field("animSequence", "qword")});
    Payload p;
    const size_t root = p.alloc(16);
    const size_t obj = p.alloc(4 + 12 + 4 + 4);
    const size_t anim = p.alloc(4 + 12 + 4 + 4 + 8);
    p.arr(root, 1, obj);
    p.arr(root + 8, 1, anim);
    p.ptr(obj, p.fileOne());
    p.u8(obj + 16, 0x4A); p.u8(obj + 17, 0x81); p.u8(obj + 18, 0x64); p.u8(obj + 19, 0x80);
    p.f32(obj + 20, 1.f);
    p.ptr(anim, p.fileOne());
    p.u8(anim + 16, 0x80); p.u8(anim + 17, 0x80); p.u8(anim + 18, 0x80); p.u8(anim + 19, 0x80);
    p.f32(anim + 20, 1.f);
    p.u64(anim + 24, 463);
    const auto bytes = make_packfile("mapc", "prp2", 21, p.b);

    const auto props = Extractor(bytes, t).parseMapProps();
    CHECK_EQ(props.size(), size_t{2});
    CHECK_EQ(props[0].group, std::string("propArray"));
    CHECK_EQ(int(props[0].color[0]), 0x4A);
    CHECK_EQ(int(props[0].color[3]), 0x80);
    CHECK_EQ(props[0].animSequence, uint64_t{0});
    CHECK_EQ(props[1].group, std::string("propAnimArray"));
    CHECK_EQ(int(props[1].color[1]), 0x80);
    CHECK_EQ(props[1].animSequence, uint64_t{463});
    CHECK_EQ(castlemist::model::detokenizeName64(props[1].animSequence), std::string("on"));
}

namespace {

/// @brief env template: TEnv{dataGlobal: ptr} -> PackMapEnvDataGlobalV76{lighting, water}.
///        parseMapEnv resolves the global struct by name, so it carries the real name.
json envTemplate(const char* waterKind) {
    json t;
    t["chunks"]["env"]["76"] = "TEnv";
    t["types"]["TEnv"]["fields"] = json::array({ptrTo("dataGlobal", "PackMapEnvDataGlobalV76")});
    t["types"]["PackMapEnvDataGlobalV76"]["fields"] =
        json::array({arrayOf("lighting", "array_ptr", "TLighting"), arrayOf("water", waterKind, "TWater")});
    t["types"]["TLighting"]["fields"] = json::array({arrayOf("lights", "ptr_array_ptr", "TLight")});
    t["types"]["TLight"]["fields"] = json::array({field("color", "byte3"), field("intensity", "float"),
                                                  field("direction", "float3")});
    // A subset of PackMapEnvDataWaterV76 plus V29's own bumpTexture.
    t["types"]["TWater"]["fields"] = json::array({
        field("waterFlags", "dword"), field("bumpTile0", "float"), field("bumpTile1", "float"),
        field("surfaceDeepColor", "byte4"), field("materialFilename", "filename"),
        json{{"name", "textureFilenames"}, {"kind", "array_ptr"}, {"element", "filename"}},
        json{{"name", "constantTokens"}, {"kind", "array_ptr"}, {"element", "dword"}},
        json{{"name", "constantValues"}, {"kind", "array_ptr"}, {"element", "float4"}},
        field("foamSpawn", "float"), field("bumpTexture", "filename")});
    return t;
}
constexpr size_t kWater = 4 + 4 + 4 + 4 + 4 + 8 + 8 + 8 + 4 + 4;

/// @brief Fill one TWater at `w`: preset k gets bumpTile0 = 5 + k.
void writeWater(Payload& p, size_t w, int k) {
    p.u32(w, 0x10u + k);
    p.f32(w + 4, 5.f + k); p.f32(w + 8, 13.66f);
    p.u8(w + 12, 0x36); p.u8(w + 13, 0x4F); p.u8(w + 14, 0x21);
    p.ptr(w + 16, p.fileOne());
    const size_t tex = p.alloc(8);             // (null), fileId 1
    p.ptr(tex + 4, p.fileOne());
    p.arr(w + 20, 2, tex);
    const size_t tok = p.alloc(4); p.u32(tok, 0xC0FFEEu);
    p.arr(w + 28, 1, tok);
    const size_t val = p.alloc(16); p.f32(val, 1.f); p.f32(val + 12, 4.f);
    p.arr(w + 36, 1, val);
    p.f32(w + 44, 0.75f);
    p.ptr(w + 48, p.fileOne());
}

/// @brief One env chunk: two lighting presets (preset 1 brighter) and two
///        water presets, inline (`array_ptr`) or by pointer (`ptr_array_ptr`).
///        Each light's colour bytes are b0, b1, b2 in file order.
std::vector<uint8_t> envFile(bool waterByPointer, uint8_t b0 = 255, uint8_t b1 = 255, uint8_t b2 = 255) {
    Payload p;
    const size_t root = p.alloc(4);
    const size_t g = p.alloc(16);
    p.ptr(root, g);
    // lighting[2], each with one light
    const size_t lighting = p.alloc(16);
    p.arr(g, 2, lighting);
    for (int k = 0; k < 2; ++k) {
        const size_t lp = p.alloc(4), l = p.alloc(3 + 4 + 12);
        p.arr(lighting + 8 * k, 1, lp);
        p.ptr(lp, l);
        p.u8(l, b0); p.u8(l + 1, b1); p.u8(l + 2, b2);
        p.f32(l + 3, k == 0 ? 0.25f : 2.0f);
        p.f32(l + 7, 0.f); p.f32(l + 11, 0.f); p.f32(l + 15, 1.f);
    }
    if (waterByPointer) {
        const size_t ptrs = p.alloc(8);
        p.arr(g + 8, 2, ptrs);
        for (int k = 0; k < 2; ++k) {
            const size_t w = p.alloc(kWater);
            p.ptr(ptrs + 4 * k, w);
            writeWater(p, w, k);
        }
    } else {
        const size_t ws = p.alloc(2 * kWater);
        p.arr(g + 8, 2, ws);
        for (int k = 0; k < 2; ++k) writeWater(p, ws + k * kWater, k);
    }
    return make_packfile("mapc", "env", 76, p.b);
}

void checkWater(const std::vector<Extractor::MapEnvWater>& water) {
    CHECK_EQ(water.size(), size_t{2});
    for (int k = 0; k < 2; ++k) {
        const auto& w = water[size_t(k)];
        CHECK_EQ(w.waterFlags, uint32_t(0x10 + k));
        CHECK_NEAR(w.bumpTile[0], 5.0 + k, 1e-6);
        CHECK_NEAR(w.bumpTile[1], 13.66, 1e-5);
        CHECK_EQ(int(w.surfaceDeepColor[0]), 0x36);
        CHECK_EQ(int(w.surfaceDeepColor[2]), 0x21);
        CHECK_EQ(w.materialFileId, uint32_t{1});
        CHECK_EQ(w.textureFileIds.size(), size_t{2});
        CHECK_EQ(w.textureFileIds[0], uint32_t{0});   // a null entry is kept
        CHECK_EQ(w.textureFileIds[1], uint32_t{1});
        CHECK_EQ(w.constantTokens.size(), size_t{1});
        CHECK_EQ(w.constantTokens[0], uint32_t{0xC0FFEE});
        CHECK_EQ(w.constantValues.size(), size_t{1});
        CHECK_NEAR(w.constantValues[0][0], 1.0, 1e-6);
        CHECK_NEAR(w.constantValues[0][3], 4.0, 1e-6);
        CHECK_NEAR(w.foamSpawn, 0.75, 1e-6);
        CHECK_EQ(w.bumpTextureFileId, uint32_t{1});
        CHECK_EQ(w.patternTextureFileId, uint32_t{0});  // absent from this struct
        CHECK_NEAR(w.patternTile, 0.0, 1e-6);
    }
}

} // namespace

CM_TEST(native_materials, env_water_presets_by_pointer) {
    const auto bytes = envFile(true);
    checkWater(Extractor(bytes, envTemplate("ptr_array_ptr")).parseMapEnvWater());
}

CM_TEST(native_materials, env_water_presets_inline) {
    const auto bytes = envFile(false);
    checkWater(Extractor(bytes, envTemplate("array_ptr")).parseMapEnvWater());
}

namespace {

/// @brief env chunk whose `water` is a ptr_array_ptr of `n` presets (no
///        lighting). Preset `nullAt` gets a null pointer; `storedCount`
///        overrides the stored count when non-zero.
std::vector<uint8_t> envWaterFile(int n, int nullAt, uint32_t storedCount = 0) {
    Payload p;
    const size_t root = p.alloc(4);
    const size_t g = p.alloc(16);
    p.ptr(root, g);
    const size_t ptrs = p.alloc(4 * size_t(n));
    p.arr(g + 8, storedCount ? storedCount : uint32_t(n), ptrs);
    for (int k = 0; k < n; ++k) {
        if (k == nullAt) continue;
        const size_t w = p.alloc(kWater);
        p.ptr(ptrs + 4 * k, w);
        writeWater(p, w, k);
    }
    return make_packfile("mapc", "env", 76, p.b);
}

} // namespace

// Indices are kept: Task 13 pairs water[presetIndex] with the lighting, so a
// preset that cannot be read is a default entry, not a gap.
CM_TEST(native_materials, env_water_null_preset_keeps_indices) {
    const auto bytes = envWaterFile(3, 1);
    const auto water = Extractor(bytes, envTemplate("ptr_array_ptr")).parseMapEnvWater();
    CHECK_EQ(water.size(), size_t{3});
    CHECK_EQ(water[0].waterFlags, uint32_t{0x10});
    CHECK_NEAR(water[0].bumpTile[0], 5.0, 1e-6);
    CHECK_EQ(water[1].waterFlags, uint32_t{0});
    CHECK_NEAR(water[1].bumpTile[0], 0.0, 1e-6);
    CHECK_EQ(water[1].materialFileId, uint32_t{0});
    CHECK(water[1].textureFileIds.empty());
    CHECK_EQ(water[2].waterFlags, uint32_t{0x12});
    CHECK_NEAR(water[2].bumpTile[0], 7.0, 1e-6);
    CHECK_EQ(water[2].textureFileIds.size(), size_t{2});
}

// A stored count far past the file is bounded (no presets) and does not throw.
CM_TEST(native_materials, env_water_oversized_count_is_bounded) {
    const auto bytes = envWaterFile(2, -1, 1000000);
    const auto water = Extractor(bytes, envTemplate("ptr_array_ptr")).parseMapEnvWater();
    CHECK(water.empty());
}

// One textureFilenames entry pointing past the file reads as 0; the rest of
// the preset is kept.
CM_TEST(native_materials, env_water_bad_texture_entry_keeps_preset) {
    auto bytes = envWaterFile(1, -1);
    const auto good = Extractor(bytes, envTemplate("ptr_array_ptr")).parseMapEnvWater();
    CHECK_EQ(good.size(), size_t{1});
    CHECK_EQ(good[0].textureFileIds.size(), size_t{2});
    // Payload layout of envWaterFile(1, -1): root 4, global 16, ptrs 4, then the
    // preset (kWater), its materialFilename target (8), then the texture array:
    // entry 0 null, entry 1 -> fileId 1. Point entry 1 far past the file.
    const size_t payloadAt = 12 + 16;                       // file header + chunk header
    const size_t texArray = payloadAt + 4 + 16 + 4 + kWater + 8;
    const uint32_t far = 0x7FFFFFF0u;
    for (int i = 0; i < 4; ++i) bytes[texArray + 4 + i] = uint8_t(far >> (8 * i));
    const auto water = Extractor(bytes, envTemplate("ptr_array_ptr")).parseMapEnvWater();
    CHECK_EQ(water.size(), size_t{1});
    CHECK_EQ(water[0].textureFileIds.size(), size_t{2});
    CHECK_EQ(water[0].textureFileIds[1], uint32_t{0});
    CHECK_EQ(water[0].waterFlags, uint32_t{0x10});
    CHECK_EQ(water[0].materialFileId, uint32_t{1});
    CHECK_EQ(water[0].constantTokens.size(), size_t{1});
    CHECK_NEAR(water[0].foamSpawn, 0.75, 1e-6);
    CHECK_EQ(water[0].bumpTextureFileId, uint32_t{1});
}

CM_TEST(native_materials, env_water_absent_is_empty) {
    const auto bytes = make_packfile("mapc", "parm", 1, std::vector<uint8_t>(16, 0));
    json t; t["types"] = json::object();
    CHECK(Extractor(bytes, t).parseMapEnvWater().empty());
}

// presetIndex is the lighting[] entry parseMapEnv used: on auto slot 0 (the
// client's daytime slot) when it has a lit light, else the brightest; the
// requested one when valid; -1 when nothing was read.
CM_TEST(native_materials, env_light_preset_index) {
    const auto bytes = envFile(true);
    const json t = envTemplate("ptr_array_ptr");
    const auto autoPick = Extractor(bytes, t).parseMapEnv();
    CHECK(autoPick.present);
    CHECK_EQ(autoPick.presetIndex, 0);                 // slot 0 is lit (0.25), though slot 1 is brighter
    CHECK_NEAR(autoPick.sunIntensity, 0.25, 1e-6);
    CHECK_EQ(Extractor(bytes, t).parseMapEnv(1).presetIndex, 1);
    CHECK_NEAR(Extractor(bytes, t).parseMapEnv(1).sunIntensity, 2.0, 1e-6);
    CHECK_EQ(Extractor(bytes, t).parseMapEnv(7).presetIndex, 0);   // out of range -> auto

    const auto none = make_packfile("mapc", "parm", 1, std::vector<uint8_t>(16, 0));
    json empty; empty["types"] = json::object();
    const auto absent = Extractor(none, empty).parseMapEnv();
    CHECK_FALSE(absent.present);
    CHECK_EQ(absent.presetIndex, -1);
}

// The sun is the preset's first light even when a later one is stronger, and also when its own strength
// is 0: the client takes index 0 and never looks at the strength (docs/research/gw2-day-night.md).
CM_TEST(native_materials, env_sun_is_the_first_light) {
    for (const float first : {0.25f, 0.0f}) {
        Payload p;
        const size_t root = p.alloc(4), g = p.alloc(16);
        p.ptr(root, g);
        const size_t lighting = p.alloc(8), lp = p.alloc(8);
        p.arr(g, 1, lighting);
        p.arr(lighting, 2, lp);
        for (int i = 0; i < 2; ++i) {
            const size_t l = p.alloc(3 + 4 + 12);
            p.ptr(lp + 4 * i, l);
            p.u8(l + 2, i ? 0 : 255);   // red, then blue
            p.u8(l, i ? 255 : 0);
            p.f32(l + 3, i ? 2.0f : first);
            p.f32(l + (i ? 15 : 7), 1.f);
        }
        p.arr(g + 8, 0, 0);
        const json t = envTemplate("ptr_array_ptr");
        const auto bytes = make_packfile("mapc", "env", 76, p.b);
        const auto l = Extractor(bytes, t).parseMapEnv();
        CHECK(l.present);
        CHECK_NEAR(l.sunIntensity, first, 1e-6);
        CHECK_NEAR(l.sunColor[0], 1.0, 1e-6);
        CHECK_NEAR(l.sunDir[0], 1.0, 1e-6);
        CHECK_NEAR(l.fillIntensity, 2.0, 1e-6);
        CHECK_NEAR(l.fillColor[2], 1.0, 1e-6);
    }
}

// Light colours are stored B, G, R: the client's lighting import puts byte 2
// in x (red) and byte 0 in z (blue) (Gw2-64.exe 2026-10-14, 0x140c8f60e..0x140c8f64f;
// world-foliage final review I1). Byte 0 = 0x40, byte 2 = 0xFF reads as red.
CM_TEST(native_materials, env_light_colour_is_bgr) {
    const auto bytes = envFile(true, 0x40, 0x80, 0xFF);
    const json t = envTemplate("ptr_array_ptr");
    const auto l = Extractor(bytes, t).parseMapEnv();
    CHECK(l.present);
    CHECK_NEAR(l.sunColor[0], 1.0, 1e-6);
    CHECK_NEAR(l.sunColor[1], 0x80 / 255.0, 1e-6);
    CHECK_NEAR(l.sunColor[2], 0x40 / 255.0, 1e-6);
}

// trn.materials.materials[]: chunk 0 has uvData, chunk 1 a null pointer.
CM_TEST(native_materials, terrain_chunk_uv_data) {
    json t;
    t["chunks"]["trn"]["14"] = "TTrn";
    t["types"]["TTrn"]["fields"] = json::array({ptrTo("materials", "TMats")});
    t["types"]["TMats"]["fields"] = json::array({arrayOf("materials", "array_ptr", "TChunk")});
    t["types"]["TChunk"]["fields"] = json::array({ptrTo("uvData", "TUV")});
    // The field list of PackMapTerrainChunkUVDataV14, copied from gw2_packfile.json.
    t["types"]["TUV"]["fields"] = json::array({field("translation", "float2"), field("xScaleRange", "float2"),
                                               field("yScaleRange", "float2"), field("scaleSpeed", "float2"),
                                               field("rotation", "float")});
    Payload p;
    const size_t root = p.alloc(4), mats = p.alloc(8), chunks = p.alloc(8), uv = p.alloc(36);
    p.ptr(root, mats);
    p.arr(mats, 2, chunks);
    p.ptr(chunks, uv);
    for (int k = 0; k < 8; ++k) p.f32(uv + 4 * k, 0.5f + k);
    p.f32(uv + 32, 1.25f);
    const auto bytes = make_packfile("mapc", "trn", 14, p.b);

    const auto tm = Extractor(bytes, t).parseTerrainMaterials();
    CHECK(tm.present);
    CHECK_EQ(tm.chunks.size(), size_t{2});
    const auto& c0 = tm.chunks[0];
    CHECK(c0.hasUvData);
    CHECK_NEAR(c0.uv.translation[0], 0.5, 1e-6);
    CHECK_NEAR(c0.uv.translation[1], 1.5, 1e-6);
    CHECK_NEAR(c0.uv.xScaleRange[0], 2.5, 1e-6);
    CHECK_NEAR(c0.uv.yScaleRange[1], 5.5, 1e-6);
    CHECK_NEAR(c0.uv.scaleSpeed[1], 7.5, 1e-6);
    CHECK_NEAR(c0.uv.rotation, 1.25, 1e-6);
    CHECK_FALSE(tm.chunks[1].hasUvData);
    CHECK_NEAR(tm.chunks[1].uv.rotation, 0.0, 1e-6);
}

// A glow mask that no file fills is no glow (black). Every other empty slot keeps its stand-in.
CM_TEST(native_materials, only_an_empty_glow_mask_is_black) {
    using namespace castlemist::model;
    MatTexture t;
    t.blitId = tokenizeBoneName("glowmask");
    CHECK(is_empty_glow_mask(t));
    t.fileId = 594038;
    CHECK_FALSE(is_empty_glow_mask(t));
    t.fileId = 0;
    t.blitId = tokenizeBoneName("diffuse");
    CHECK_FALSE(is_empty_glow_mask(t));
    t.blitId = 0;
    CHECK_FALSE(is_empty_glow_mask(t));
}

// ---- ANIM uvAnimData (R13-5) ----

namespace {

/// @brief ANIM template: ARoot{animations: ptr_array_ptr AClip}, AClip{token, uvAnimData: array_ptr AUv},
///        AUv{uvAnimId, uvTransformData: array_ptr TT}, TT = ModelTrackTypeData's fields.
json animTemplate() {
    json t;
    t["chunks"]["ANIM"]["1"] = "ARoot";
    t["types"]["ARoot"]["fields"] = json::array({arrayOf("animations", "ptr_array_ptr", "AClip")});
    t["types"]["AClip"]["fields"] = json::array({field("token", "qword"), arrayOf("uvAnimData", "array_ptr", "AUv")});
    t["types"]["AUv"]["fields"] = json::array({field("uvAnimId", "dword"), arrayOf("uvTransformData", "array_ptr", "TT")});
    t["types"]["TT"]["fields"] = json::array({field("type", "byte"), field("trackGroupIndex", "dword"),
                                              field("vectorTrackIndex", "dword"), field("initialValue", "float4")});
    return t;
}

constexpr size_t kTT = 1 + 4 + 4 + 16;   // TT's packed size

/// One TT record at @p at: type, track group, vector track, initial (v, v + 1, v + 2, v + 3).
void writeTT(Payload& p, size_t at, uint8_t type, uint32_t group, uint32_t vec, float v) {
    p.u8(at, type);
    p.u32(at + 1, group);
    p.u32(at + 5, vec);
    for (int k = 0; k < 4; ++k) p.f32(at + 9 + 4 * k, v + float(k));
}

} // namespace

// R13-5: two clips with uvAnimData. Clip 0 (token 100) says 3 transforms but the file ends after its second,
// so its third read throws after two were appended: that clip's partial uvAnims are dropped, the clip kept.
// Clip 1 (token 200), read before it in file order but listed after it, keeps both its transforms and their
// values. A regressed containment (no catch, a catch that keeps the partial vector, or one that clears the
// neighbour) fails here.
CM_TEST(native_materials, anim_uv_read_failure_stays_in_its_clip) {
    Payload p;
    const size_t root = p.alloc(8);         // animations: ptr_array_ptr
    const size_t ptrs = p.alloc(8);         // two clip pointers
    const size_t clip1 = p.alloc(16), uv1 = p.alloc(12), tt1 = p.alloc(2 * kTT);
    const size_t clip0 = p.alloc(16), uv0 = p.alloc(12), tt0 = p.alloc(2 * kTT);   // the payload ends here
    p.arr(root, 2, ptrs);
    p.ptr(ptrs, clip0);
    p.ptr(ptrs + 4, clip1);
    p.u64(clip1, 200);
    p.arr(clip1 + 8, 1, uv1);
    p.u32(uv1, 9);
    p.arr(uv1 + 4, 2, tt1);
    writeTT(p, tt1, 4, 2, 3, 1.0f);
    writeTT(p, tt1 + kTT, 5, 6, 7, 10.0f);
    p.u64(clip0, 100);
    p.arr(clip0 + 8, 1, uv0);
    p.u32(uv0, 7);
    p.arr(uv0 + 4, 3, tt0);                 // a third record past the end of the file
    writeTT(p, tt0, 1, 1, 1, 0.0f);
    writeTT(p, tt0 + kTT, 2, 2, 2, 0.0f);
    const auto bytes = make_packfile("MODL", "ANIM", 1, p.b);

    const auto m = Extractor(bytes, animTemplate()).extract();
    CHECK(m.anim.present);
    CHECK_EQ(m.anim.clips.size(), size_t(2));
    if (m.anim.clips.size() != 2) return;
    const auto& c0 = m.anim.clips[0];
    const auto& c1 = m.anim.clips[1];
    CHECK_EQ(c0.token, uint64_t(100));
    CHECK(c0.uvAnims.empty());              // the two records read before the failure are dropped too
    CHECK_EQ(c1.token, uint64_t(200));
    CHECK_EQ(c1.uvAnims.size(), size_t(2));
    if (c1.uvAnims.size() != 2) return;
    CHECK_EQ(c1.uvAnims[0].uvAnimId, 9u);
    CHECK_EQ(int(c1.uvAnims[0].type), 4);
    CHECK_EQ(c1.uvAnims[0].trackGroup, 2u);
    CHECK_EQ(c1.uvAnims[0].vectorTrack, 3u);
    CHECK_EQ(c1.uvAnims[0].initial[0], 1.0f);
    CHECK_EQ(c1.uvAnims[0].initial[3], 4.0f);
    CHECK_EQ(int(c1.uvAnims[1].type), 5);
    CHECK_EQ(c1.uvAnims[1].trackGroup, 6u);
    CHECK_EQ(c1.uvAnims[1].initial[1], 11.0f);

    // The same file with clip 0 whole (2 records): both clips keep theirs.
    Payload q = p;
    q.arr(uv0 + 4, 2, tt0);
    const auto ok = Extractor(make_packfile("MODL", "ANIM", 1, q.b), animTemplate()).extract();
    CHECK_EQ(ok.anim.clips.size(), size_t(2));
    if (ok.anim.clips.size() == 2) {
        CHECK_EQ(ok.anim.clips[0].uvAnims.size(), size_t(2));
        CHECK_EQ(ok.anim.clips[1].uvAnims.size(), size_t(2));
    }
}

namespace {

// Minimal GEOM -> mesh pointer -> geometry pointer -> PackVertexType.
const json& mesh_template() {
    static const json tpl = {
        {"chunks", {{"GEOM", {{"1", "Root"}}}}},
        {"types", {
            {"Root", {{"fields", {arrayOf("meshes", "ptr_array_ptr", "Mesh")}}}},
            {"Mesh", {{"fields", {ptrTo("geometry", "Geo")}}}},
            {"Geo", {{"fields", {{{"name", "verts"}, {"kind", "struct"}, {"type", "Verts"}},
                                  {{"name", "indices"}, {"kind", "struct"}, {"type", "Indices"}}}}}},
            {"Indices", {{"fields", {{{"name", "indices"}, {"kind", "array_ptr"},
                                       {"element", "word"}}}}}},
            {"Verts", {{"fields", {field("vertexCount", "dword"),
                {{"name", "mesh"}, {"kind", "struct"}, {"type", "PackVertexType"}}}}}},
            {"PackVertexType", {{"fields", {field("fvf", "dword"),
                {{"name", "vertices"}, {"kind", "array_ptr"}, {"element", "byte"}}}}}}
        }}
    };
    return tpl;
}

// One GEOM mesh whose PackVertexType holds @p fvf and @p vertices, in a MODL packfile.
std::vector<uint8_t> mesh_packfile(uint32_t fvf, const std::vector<uint8_t>& vertices,
                                   uint32_t vertexCount, uint32_t declaredBytes,
                                   bool badPointer = false,
                                   const std::vector<uint16_t>& indices = {}) {
    Payload p;
    const size_t root = p.alloc(8), table = p.alloc(4), mesh = p.alloc(4), geo = p.alloc(24);
    p.arr(root, 1, table);
    p.ptr(table, mesh);
    p.ptr(mesh, geo);
    p.u32(geo, vertexCount);
    p.u32(geo + 4, fvf);
    p.arr(geo + 8, declaredBytes, p.b.size());
    if (badPointer) p.u32(geo + 12, 0x80000000u); // before the start of the file
    p.b.insert(p.b.end(), vertices.begin(), vertices.end());
    if (!indices.empty()) {
        const auto start = p.alloc(2 * indices.size());
        p.arr(geo + 16, uint32_t(indices.size()), start);
        for (size_t i = 0; i < indices.size(); ++i) p.u16(start + 2 * i, indices[i]);
    }

    return make_packfile("MODL", "GEOM", 1, p.b);
}

castlemist::model::Mesh decode_mesh(uint32_t fvf, const std::vector<uint8_t>& vertices,
                                   uint32_t vertexCount, uint32_t declaredBytes,
                                   bool badPointer = false,
                                   const std::vector<uint16_t>& indices = {}) {
    const auto bytes = mesh_packfile(fvf, vertices, vertexCount, declaredBytes, badPointer, indices);
    auto model = Extractor(bytes, mesh_template()).extract();
    CHECK_EQ(model.meshes.size(), size_t{1});
    return std::move(model.meshes[0]);
}

// Position, optional packed N/T/B or float N with optional float T and B,
// then UV0. Distinct signs/components expose channel and byte order errors.
Payload vertex_payload(uint32_t fvf, float px) {
    Payload p;
    auto floats = [&](std::initializer_list<float> values) {
        for (float value : values) p.f32(p.alloc(4), value);
    };
    floats({px, 2.0f, 3.0f});
    if (fvf & 0x80) {
        p.b.insert(p.b.end(), {255, 128, 128, 0, 128, 128, 255, 0, 128, 0, 128, 0});
    } else {
        floats({0.0f, 0.0f, 1.0f});
        if (fvf & 0x20) floats({0.6f, 0.8f, 0.0f});
        if (fvf & 0x40) floats({0.8f, -0.6f, 0.0f});
    }
    floats({0.25f, 0.75f});
    return p;
}

constexpr uint32_t kVertexFormats[] = {0x109, 0x129, 0x149, 0x169, 0x181};

} // namespace

CM_TEST(native_vertex, separate_float_fields_and_packed_frame) {
    for (uint32_t fvf : kVertexFormats) {
        auto p = vertex_payload(fvf, 1.0f);
        const auto second = vertex_payload(fvf, -4.0f);
        p.b.insert(p.b.end(), second.b.begin(), second.b.end());
        const auto mesh = decode_mesh(fvf, p.b, 2, uint32_t(p.b.size()));
        CHECK_EQ(mesh.vertices.size(), size_t{2});
        CHECK_EQ(mesh.hasTangents, fvf == 0x169 || fvf == 0x181);
        CHECK_EQ(mesh.vertices[1].px, -4.0f);
        for (const auto& v : mesh.vertices) {
            CHECK_EQ(v.u, 0.25f);
            CHECK_EQ(v.v, 0.75f);
            CHECK_EQ(v.nz, 1.0f);
            if (fvf & 0x80) {
                CHECK_EQ(v.tx, 1.0f);
                CHECK_EQ(v.by, -1.0f);
                CHECK_NEAR(v.ty, 1.0f / 255.0f, 1e-6f);
            } else {
                CHECK_EQ(v.tx, (fvf & 0x20) ? 0.6f : 0.0f);
                CHECK_EQ(v.ty, (fvf & 0x20) ? 0.8f : 0.0f);
                CHECK_EQ(v.bx, (fvf & 0x40) ? 0.8f : 0.0f);
                CHECK_EQ(v.by, (fvf & 0x40) ? -0.6f : 0.0f);
            }
        }
    }
}

CM_TEST(native_vertex, invalid_float_directions_rebuild_a_mirrored_frame) {
    constexpr uint32_t fvf = 0x169;
    for (float bad : {0.0f, 1e-7f, std::numeric_limits<float>::infinity(),
                      std::numeric_limits<float>::quiet_NaN()}) {
        for (size_t offset : {size_t{24}, size_t{36}}) {
            auto a = vertex_payload(fvf, 0.0f);
            auto b = vertex_payload(fvf, 1.0f);
            auto c = vertex_payload(fvf, 0.0f);
            // +u points along +X and +v along -Y. The bad corner should be
            // Gram-Schmidt repaired in this chart's left-handed frame.
            b.f32(48, 1.25f);
            c.f32(4, 3.0f);
            c.f32(52, -0.25f);
            a.f32(offset, bad);
            a.f32(offset + 4, 0.0f);
            a.b.insert(a.b.end(), b.b.begin(), b.b.end());
            a.b.insert(a.b.end(), c.b.begin(), c.b.end());
            const auto mesh = decode_mesh(fvf, a.b, 3, uint32_t(a.b.size()), false, {0, 1, 2});
            CHECK_EQ(mesh.vertices.size(), size_t{3});
            CHECK(mesh.hasTangents);
            CHECK_EQ(mesh.vertices[0].tx, 1.0f);
            CHECK_EQ(mesh.vertices[0].by, -1.0f);
            CHECK_EQ(mesh.vertices[0].ty, 0.0f);
            CHECK_EQ(mesh.vertices[0].bx, 0.0f);
            CHECK_EQ(mesh.vertices[1].tx, 0.6f);
            CHECK_EQ(mesh.vertices[1].bx, 0.8f);
        }
    }
}

CM_TEST(native_vertex, small_triangles_rebuild_the_same_frame_as_large_ones) {
    // The same mirrored triangle (+u along +X, +v along -Y) at two scales, with
    // every corner's frame zero. Only the UV derivatives can orient it, and a
    // small triangle's small numerators must not read as a degenerate chart.
    constexpr uint32_t fvf = 0x169;
    for (float scale : {1.0f, 0.0005f}) {
        std::vector<uint8_t> bytes;
        const float corners[3][2] = {{0, 0}, {1, 0}, {0, 1}};
        for (const auto& corner : corners) {
            auto p = vertex_payload(fvf, corner[0] * scale);
            p.f32(4, corner[1] * scale);
            p.f32(8, 0.0f);
            for (size_t offset = 24; offset < 48; offset += 4) p.f32(offset, 0.0f);
            p.f32(48, 0.25f + 2.0f * scale * corner[0]);
            p.f32(52, 0.75f - 2.0f * scale * corner[1]);
            bytes.insert(bytes.end(), p.b.begin(), p.b.end());
        }
        const auto mesh = decode_mesh(fvf, bytes, 3, uint32_t(bytes.size()), false, {0, 1, 2});
        CHECK_EQ(mesh.vertices.size(), size_t{3});
        CHECK(mesh.hasTangents);
        for (const auto& v : mesh.vertices) {
            CHECK_NEAR(v.tx, 1.0f, 1e-5f);
            CHECK_NEAR(v.ty, 0.0f, 1e-5f);
            CHECK_NEAR(v.bx, 0.0f, 1e-5f);
            CHECK_NEAR(v.by, -1.0f, 1e-5f);
        }
    }
}

CM_TEST(native_vertex, collinear_uvs_fall_back_to_a_valid_corner) {
    // UV edges along one line to float precision carry no frame: the last v
    // is two ulps off the line, so the determinant is nonzero but noise. The
    // one valid corner's chart orients the other two.
    constexpr uint32_t fvf = 0x169;
    std::vector<uint8_t> bytes;
    const float corners[3][2] = {{0, 0}, {1, 0}, {0, 1}};
    for (int i = 0; i < 3; ++i) {
        auto p = vertex_payload(fvf, corners[i][0]);
        p.f32(4, corners[i][1]);
        if (i != 2) for (size_t offset = 24; offset < 48; offset += 4) p.f32(offset, 0.0f);
        p.f32(48, 0.25f + 0.5f * float(i));
        p.f32(52, i == 2 ? std::nextafter(std::nextafter(1.75f, 2.0f), 2.0f) : 0.75f + 0.5f * float(i));
        bytes.insert(bytes.end(), p.b.begin(), p.b.end());
    }
    const auto mesh = decode_mesh(fvf, bytes, 3, uint32_t(bytes.size()), false, {0, 1, 2});
    CHECK_EQ(mesh.vertices.size(), size_t{3});
    for (const auto& v : mesh.vertices) {
        // The valid corner's stored T (0.6, 0.8) and B (0.8, -0.6).
        CHECK_NEAR(v.tx, 0.6f, 1e-5f);
        CHECK_NEAR(v.ty, 0.8f, 1e-5f);
        CHECK_NEAR(v.bx, 0.8f, 1e-5f);
        CHECK_NEAR(v.by, -0.6f, 1e-5f);
    }
}

namespace {

// One 0x169 vertex: position, normal, T, B and UV0, each written explicitly.
std::vector<uint8_t> frame_vertex(std::array<float, 3> pos, std::array<float, 3> n, std::array<float, 3> t,
                                  std::array<float, 3> b, std::array<float, 2> uv) {
    Payload p;
    for (const auto& field : {pos, n, t, b})
        for (float value : field) p.f32(p.alloc(4), value);
    for (float value : uv) p.f32(p.alloc(4), value);
    return p.b;
}

} // namespace

CM_TEST(native_vertex, the_larger_incident_face_orients_a_bad_corner) {
    // Corner 0 joins an upright chart (+u along +X, +v along +Y, area 1) and a
    // larger mirrored one (+u along -X, +v along +Y, area 16). The larger face
    // wins whichever comes first, so the opposing charts cannot cancel out.
    constexpr uint32_t fvf = 0x169;
    const std::array<float, 3> z{0, 0, 1}, okT{0.6f, 0.8f, 0}, okB{0.8f, -0.6f, 0}, zero{0, 0, 0};
    std::vector<uint8_t> bytes;
    for (const auto& v : {frame_vertex({0, 0, 0}, z, zero, zero, {0, 0}),
                          frame_vertex({1, 0, 0}, z, okT, okB, {1, 0}),
                          frame_vertex({0, 1, 0}, z, okT, okB, {0, 1}),
                          frame_vertex({-2, 0, 0}, z, okT, okB, {2, 0}),
                          frame_vertex({0, 2, 0}, z, okT, okB, {0, 2})})
        bytes.insert(bytes.end(), v.begin(), v.end());
    for (const auto& indices : {std::vector<uint16_t>{0, 1, 2, 0, 4, 3}, std::vector<uint16_t>{0, 4, 3, 0, 1, 2}}) {
        const auto mesh = decode_mesh(fvf, bytes, 5, uint32_t(bytes.size()), false, indices);
        CHECK_EQ(mesh.vertices.size(), size_t{5});
        CHECK(mesh.hasTangents);
        CHECK_NEAR(mesh.vertices[0].tx, -1.0f, 1e-5f);
        CHECK_NEAR(mesh.vertices[0].ty, 0.0f, 1e-5f);
        CHECK_NEAR(mesh.vertices[0].bx, 0.0f, 1e-5f);
        CHECK_NEAR(mesh.vertices[0].by, 1.0f, 1e-5f);
        // Valid corners are untouched.
        CHECK_EQ(mesh.vertices[3].tx, 0.6f);
        CHECK_EQ(mesh.vertices[3].by, -0.6f);
    }
}

CM_TEST(native_vertex, an_isolated_bad_corner_gets_a_frame_about_its_tilted_normal) {
    // Vertex 3 is in no triangle, so no UV face can orient it. With only B
    // left, T comes from B x N and B keeps its stored side; with neither, a
    // stable perpendicular. Either way the frame is orthonormal about the
    // (non-axis-aligned) normal.
    constexpr uint32_t fvf = 0x169;
    const std::array<float, 3> z{0, 0, 1}, okT{0.6f, 0.8f, 0}, okB{0.8f, -0.6f, 0}, zero{0, 0, 0};
    const std::array<float, 3> n{0.48f, 0.64f, 0.6f};
    for (const bool keepB : {true, false}) {
        std::vector<uint8_t> bytes;
        for (const auto& v : {frame_vertex({0, 0, 0}, z, okT, okB, {0, 0}),
                              frame_vertex({1, 0, 0}, z, okT, okB, {1, 0}),
                              frame_vertex({0, 1, 0}, z, okT, okB, {0, 1}),
                              frame_vertex({5, 5, 5}, n, zero, keepB ? okB : zero, {0.5f, 0.5f})})
            bytes.insert(bytes.end(), v.begin(), v.end());
        const auto mesh = decode_mesh(fvf, bytes, 4, uint32_t(bytes.size()), false, {0, 1, 2});
        CHECK_EQ(mesh.vertices.size(), size_t{4});
        CHECK(mesh.hasTangents);
        const auto& v = mesh.vertices[3];
        const float tn = v.tx * n[0] + v.ty * n[1] + v.tz * n[2];
        const float bn = v.bx * n[0] + v.by * n[1] + v.bz * n[2];
        const float tb = v.tx * v.bx + v.ty * v.by + v.tz * v.bz;
        CHECK_NEAR(v.tx * v.tx + v.ty * v.ty + v.tz * v.tz, 1.0f, 1e-5f);
        CHECK_NEAR(v.bx * v.bx + v.by * v.by + v.bz * v.bz, 1.0f, 1e-5f);
        CHECK_NEAR(tn, 0.0f, 1e-5f);
        CHECK_NEAR(bn, 0.0f, 1e-5f);
        CHECK_NEAR(tb, 0.0f, 1e-5f);
        if (keepB) {
            // The stored B (0.8, -0.6, 0) is already perpendicular to this
            // normal, so the repair keeps it.
            CHECK_NEAR(v.bx, 0.8f, 1e-5f);
            CHECK_NEAR(v.by, -0.6f, 1e-5f);
            CHECK_NEAR(v.bz, 0.0f, 1e-5f);
        }
    }
}

CM_TEST(native_vertex, cloth_without_tangents_gets_the_frame_of_its_uvs) {
    // A cloth format that has normals but no tangent (FVF 0x109: position, normal, UV0). Left at zero, the preview's
    // normal-mapped shader drew hanging hair black. Here +u runs along +X and +v along -Y.
    static const json tpl = {
        {"chunks", {{"MODL", {{"1", "Root"}}}}},
        {"types", {
            {"Root", {{"fields", {arrayOf("clothData", "array_ptr", "Cloth")}}}},
            {"Cloth", {{"fields", {{{"name", "indices"}, {"kind", "array_ptr"}, {"element", "word"}},
                                   {{"name", "mesh"}, {"kind", "struct"}, {"type", "PackVertexType"}}}}}},
            {"PackVertexType", {{"fields", {field("fvf", "dword"),
                {{"name", "vertices"}, {"kind", "array_ptr"}, {"element", "byte"}}}}}}
        }}
    };
    constexpr uint32_t fvf = 0x109;
    std::vector<uint8_t> vertices;
    const float corners[3][2] = {{0, 0}, {1, 0}, {0, 1}};
    for (const auto& c : corners) {
        auto v = vertex_payload(fvf, c[0]);
        v.f32(4, c[1]);
        v.f32(8, 0.0f);
        v.f32(24, c[0]);
        v.f32(28, -c[1]);
        vertices.insert(vertices.end(), v.b.begin(), v.b.end());
    }
    Payload p;
    const size_t root = p.alloc(8), cloth = p.alloc(20), indices = p.alloc(6);
    p.arr(root, 1, cloth);
    p.arr(cloth, 3, indices);
    for (uint16_t i = 0; i < 3; ++i) p.u16(indices + 2u * i, i);
    p.u32(cloth + 8, fvf);
    p.arr(cloth + 12, uint32_t(vertices.size()), p.b.size());
    p.b.insert(p.b.end(), vertices.begin(), vertices.end());

    const auto model = Extractor(make_packfile("MODL", "MODL", 1, p.b), tpl).extract();
    CHECK_EQ(model.clothPieces.size(), size_t{1});
    if (model.clothPieces.empty()) return;
    CHECK_EQ(model.clothPieces[0].verts.size(), size_t{3});
    for (const auto& v : model.clothPieces[0].verts) {
        CHECK_NEAR(v.nz, 1.0f, 1e-5f);
        CHECK_NEAR(v.tx, 1.0f, 1e-5f);
        CHECK_NEAR(v.ty, 0.0f, 1e-5f);
        CHECK_NEAR(v.bx, 0.0f, 1e-5f);
        CHECK_NEAR(v.by, -1.0f, 1e-5f);
    }
}

// The archive's cloth (FVF 0x101: position and UV) has no normals: they come from the faces, but for the pinned
// vertices the file has them (two sides of a roof here, and a back side that shares a place).
CM_TEST(native_cloth, normals_come_from_the_faces_and_the_pinned_ones_from_the_file) {
    const json words = {{"name", "indices"}, {"kind", "array_ptr"}, {"element", "word"}};
    const auto dwords = [](const char* name) { return json{{"name", name}, {"kind", "array_ptr"}, {"element", "dword"}}; };
    const json tpl = {
        {"chunks", {{"MODL", {{"1", "Root"}}}}},
        {"types", {
            {"Root", {{"fields", {arrayOf("clothData", "array_ptr", "Cloth")}}}},
            {"Cloth", {{"fields", {words, {{"name", "mesh"}, {"kind", "struct"}, {"type", "PackVertexType"}},
                                   dwords("lockedNormals"), dwords("lockedTanegents"), dwords("lockedBitangents")}}}},
            {"PackVertexType", {{"fields", {field("fvf", "dword"),
                {{"name", "vertices"}, {"kind", "array_ptr"}, {"element", "byte"}}}}}}
        }}
    };
    // 0 1 2 lie flat and face +z; 3 4 5 stand on their edge 1 2 (the same places, other UVs) and face +x; 6 7 8 face
    // back, from the place of 0.
    const float at[9][5] = {{0, 0, 0, 0, 0}, {1, 0, 0, 1, 0}, {1, 1, 0, 1, 1}, {1, 0, 0, 0, 0}, {1, 1, 0, 1, 0},
                            {1, 0, -1, 0, 1}, {0, 0, 0, 0, 0}, {0, 1, 0, 0, 1}, {0.5f, 1, 0, 1, 1}};
    Payload p;
    const size_t root = p.alloc(8), cloth = p.alloc(44), indices = p.alloc(20);
    p.arr(root, 1, cloth);
    p.arr(cloth, 9, indices);
    const uint16_t order[9] = {0, 1, 2, 3, 5, 4, 6, 7, 8};
    for (size_t i = 0; i < 9; ++i) p.u16(indices + 2 * i, order[i]);
    p.u32(cloth + 8, 0x101);
    const size_t verts = p.alloc(9 * 20);
    p.arr(cloth + 12, 9 * 20, verts);
    for (size_t i = 0; i < 9; ++i)
        for (size_t k = 0; k < 5; ++k) p.f32(verts + 20 * i + 4 * k, at[i][k]);
    const uint32_t frame[3] = {0x00FF8080, 0x0080FF80, 0x008080FF};   // +x, +y, +z as the file packs them
    for (size_t k = 0; k < 3; ++k) {
        const size_t one = p.alloc(4);
        p.u32(one, frame[k]);
        p.arr(cloth + 20 + 8 * k, 1, one);
    }
    const auto model = Extractor(make_packfile("MODL", "MODL", 1, p.b), tpl).extract();
    CHECK_EQ(model.clothPieces.size(), size_t{1});
    CHECK_EQ(model.clothPieces[0].verts.size(), size_t{9});
    const auto& v = model.clothPieces[0].verts;
    CHECK_NEAR(v[0].nx, 1.0f, 0.01f);   // pinned: the file's own frame
    CHECK_NEAR(v[0].ty, 1.0f, 0.01f);
    CHECK_NEAR(v[0].bz, 1.0f, 0.01f);
    const float half = std::sqrt(0.5f);
    for (size_t i : {1, 2, 3, 4}) {   // the ridge: both slopes, on either side of the UV seam
        CHECK_NEAR(v[i].nx, half, 0.01f);
        CHECK_NEAR(v[i].nz, half, 0.01f);
    }
    CHECK_NEAR(v[1].tx * v[1].nx + v[1].ty * v[1].ny + v[1].tz * v[1].nz, 0.0f, 0.01f);
    CHECK_NEAR(v[6].nz, -1.0f, 0.01f);   // the back faces back
}

CM_TEST(native_cloth, a_piece_names_the_bone_that_shows_it) {
    const auto read = [](const char* kind) {
        const json tpl = {
            {"chunks", {{"MODL", {{"1", "Root"}}}}},
            {"types", {
                {"Root", {{"fields", {arrayOf("clothData", "array_ptr", "Cloth")}}}},
                {"Cloth", {{"fields", {{{"name", "indices"}, {"kind", "array_ptr"}, {"element", "word"}},
                                       {{"name", "mesh"}, {"kind", "struct"}, {"type", "PackVertexType"}},
                                       field("visBone", kind)}}}},
                {"PackVertexType", {{"fields", {field("fvf", "dword"),
                    {{"name", "vertices"}, {"kind", "array_ptr"}, {"element", "byte"}}}}}}
            }}
        };
        const auto v = vertex_payload(0x109, 0.0f);
        Payload p;
        const size_t root = p.alloc(8), cloth = p.alloc(28), indices = p.alloc(6);
        p.arr(root, 1, cloth);
        p.arr(cloth, 3, indices);
        p.u32(cloth + 8, 0x109);
        p.arr(cloth + 12, uint32_t(v.b.size()), p.b.size());
        p.b.insert(p.b.end(), v.b.begin(), v.b.end());
        p.u64(cloth + 20, 0x1234567890ull);
        return Extractor(make_packfile("MODL", "MODL", 1, p.b), tpl).extract();
    };
    const auto model = read("token64");
    CHECK_EQ(model.clothPieces.size(), size_t{1});
    if (model.clothPieces.empty()) return;
    CHECK_EQ(model.clothPieces[0].visBone, uint64_t{0x1234567890});
    CHECK_EQ(model.clothPieces[0].fvf, 0x109u);
}

// ---- cloth bone weights (ModelClothData.groups; docs/research/gw2-cloth-weights.md) ----

namespace {

struct ClothInfluence { uint64_t token; uint8_t weight; };

const json& clothWeightTemplate() {
    static const json tpl = {
        {"chunks", {{"MODL", {{"1", "Root"}}}}},
        {"types", {
            {"Root", {{"fields", {arrayOf("clothData", "array_ptr", "Cloth")}}}},
            {"Cloth", {{"fields", {{{"name", "indices"}, {"kind", "array_ptr"}, {"element", "word"}},
                                   {{"name", "mesh"}, {"kind", "struct"}, {"type", "PackVertexType"}},
                                   arrayOf("groups", "array_ptr", "Group")}}}},
            {"Group", {{"fields", {arrayOf("weights", "array_ptr", "Weight")}}}},
            {"Weight", {{"fields", {field("token", "token64"), field("weight", "byte")}}}},
            {"PackVertexType", {{"fields", {field("fvf", "dword"),
                {{"name", "vertices"}, {"kind", "array_ptr"}, {"element", "byte"}}}}}}
        }}
    };
    return tpl;
}

// One cloth piece: a triangle fan of `xs.size()` vertices along x, and one weight group per entry of `groups`.
// `payloadAt` (optional) receives where the payload starts in the packfile.
std::vector<uint8_t> clothWeightFile(const std::vector<float>& xs, const std::vector<std::vector<ClothInfluence>>& groups,
                                     size_t* payloadAt = nullptr, size_t* payloadSize = nullptr) {
    constexpr uint32_t fvf = 0x109;
    std::vector<uint8_t> vertices;
    for (float x : xs) {
        const auto v = vertex_payload(fvf, x);
        vertices.insert(vertices.end(), v.b.begin(), v.b.end());
    }
    Payload p;
    const size_t root = p.alloc(8), cloth = p.alloc(28), indices = p.alloc(6);
    p.arr(root, 1, cloth);
    p.arr(cloth, 3, indices);
    for (uint16_t i = 0; i < 3; ++i) p.u16(indices + 2u * i, i);
    p.u32(cloth + 8, fvf);
    const size_t vb = p.alloc(vertices.size());
    std::copy(vertices.begin(), vertices.end(), p.b.begin() + static_cast<std::ptrdiff_t>(vb));
    p.arr(cloth + 12, uint32_t(vertices.size()), vb);
    const size_t table = p.alloc(8 * groups.size());
    p.arr(cloth + 20, uint32_t(groups.size()), table);
    for (size_t g = 0; g < groups.size(); ++g) {
        const size_t w = p.alloc(9 * groups[g].size());
        p.arr(table + 8 * g, uint32_t(groups[g].size()), w);
        for (size_t k = 0; k < groups[g].size(); ++k) {
            p.u64(w + 9 * k, groups[g][k].token);
            p.u8(w + 9 * k + 8, groups[g][k].weight);
        }
    }
    auto bytes = make_packfile("MODL", "MODL", 1, p.b);
    if (payloadAt) *payloadAt = bytes.size() - p.b.size();
    if (payloadSize) *payloadSize = p.b.size();
    return bytes;
}

// What every reader of a cloth piece relies on, weights or none.
void checkClothWeightsSane(const castlemist::model::ClothPiece& cp) {
    for (const auto& v : cp.verts) {
        float sum = 0;
        for (int k = 0; k < 4; ++k) {
            CHECK(v.boneWt[k] >= 0.0f && v.boneWt[k] <= 1.0f);
            if (cp.hasWeights && v.boneWt[k] > 0) CHECK(v.boneIdx[k] < cp.boneBindings.size());
            sum += v.boneWt[k];
        }
        CHECK_NEAR(sum, 1.0f, 1e-5f);
    }
    if (!cp.hasWeights) CHECK(cp.boneBindings.empty());
}

} // namespace

CM_TEST(native_cloth_weights, each_vertex_gets_its_groups_four_heaviest_bones) {
    const uint64_t A = 0x11, B = 0x22, C = 0x33, D = 0x44, E = 0x55;
    const auto model = Extractor(clothWeightFile({0, 1, 2}, {{{A, 255}},
                                                             {{A, 128}, {B, 127}},
                                                             {{A, 10}, {B, 20}, {C, 30}, {D, 40}, {E, 155}}}),
                                 clothWeightTemplate()).extract();
    CHECK_EQ(model.clothPieces.size(), size_t{1});
    if (model.clothPieces.empty()) return;
    const auto& cp = model.clothPieces[0];
    CHECK(cp.hasWeights);
    CHECK_EQ(cp.groupCount, 3u);
    CHECK_EQ(cp.weightedVerts, 3u);
    CHECK_EQ(cp.maxInfluences, 5u);
    CHECK_EQ(cp.offSumVerts, 0u);
    checkClothWeightsSane(cp);
    auto weightOf = [&](size_t vertex, uint64_t token) {
        float w = 0;
        for (int k = 0; k < 4; ++k)
            if (cp.verts[vertex].boneWt[k] > 0 && cp.boneBindings[cp.verts[vertex].boneIdx[k]] == token) w += cp.verts[vertex].boneWt[k];
        return w;
    };
    CHECK_NEAR(weightOf(0, A), 1.0f, 1e-6f);
    CHECK_NEAR(weightOf(1, A), 128.0f / 255.0f, 1e-6f);
    CHECK_NEAR(weightOf(1, B), 127.0f / 255.0f, 1e-6f);
    // Five bones: the lightest (A) is dropped and the other four share the whole weight.
    CHECK_EQ(weightOf(2, A), 0.0f);
    CHECK_NEAR(weightOf(2, E), 155.0f / 245.0f, 1e-6f);
    CHECK_NEAR(weightOf(2, B), 20.0f / 245.0f, 1e-6f);
    CHECK_EQ(cp.boneBindings.size(), size_t{5});
}

CM_TEST(native_cloth_weights, a_group_listing_more_than_64_bones_gives_no_weights) {
    // No real vertex names more than 4. A damaged count must not cost a search per entry.
    for (uint64_t bones : {uint64_t{64}, uint64_t{65}}) {
        std::vector<ClothInfluence> many;
        for (uint64_t i = 0; i < bones; ++i) many.push_back({0x100 + i, static_cast<uint8_t>(i < 4 ? 60 : 0)});
        many.back().weight = 15;
        const auto model =
            Extractor(clothWeightFile({0, 1, 2}, {{{0x11, 255}}, many, {{0x11, 255}}}), clothWeightTemplate()).extract();
        CHECK_EQ(model.clothPieces.size(), size_t{1});
        if (model.clothPieces.empty()) return;
        CHECK_EQ(model.clothPieces[0].hasWeights, bones == 64);
        checkClothWeightsSane(model.clothPieces[0]);
    }
}

CM_TEST(native_cloth_weights, a_vertex_past_the_last_group_copies_its_nearest_grouped_one) {
    // Group g is vertex g. Vertex 2 (x = 0.9) has no group: it is nearest vertex 1 (x = 1).
    const uint64_t A = 0x11, B = 0x22;
    const auto model = Extractor(clothWeightFile({0, 1, 0.9f}, {{{A, 255}}, {{B, 255}}}), clothWeightTemplate()).extract();
    CHECK_EQ(model.clothPieces.size(), size_t{1});
    if (model.clothPieces.empty()) return;
    const auto& cp = model.clothPieces[0];
    CHECK(cp.hasWeights);
    CHECK_EQ(cp.weightedVerts, 2u);
    checkClothWeightsSane(cp);
    CHECK_EQ(cp.boneBindings[cp.verts[2].boneIdx[0]], B);
    CHECK_EQ(cp.verts[2].boneWt[0], 1.0f);
}

CM_TEST(native_cloth_weights, no_groups_too_many_groups_or_empty_groups_give_no_weights) {
    const uint64_t A = 0x11;
    for (const auto& groups : {std::vector<std::vector<ClothInfluence>>{},
                               std::vector<std::vector<ClothInfluence>>{{{A, 255}}, {{A, 255}}, {{A, 255}}, {{A, 255}}},
                               std::vector<std::vector<ClothInfluence>>{{}, {{A, 0}}, {{0, 255}}}}) {
        const auto model = Extractor(clothWeightFile({0, 1, 2}, groups), clothWeightTemplate()).extract();
        CHECK_EQ(model.clothPieces.size(), size_t{1});
        if (model.clothPieces.empty()) continue;
        CHECK(!model.clothPieces[0].hasWeights);
        CHECK_EQ(model.clothPieces[0].verts.size(), size_t{3});
        checkClothWeightsSane(model.clothPieces[0]);
    }
}

CM_TEST(native_cloth_weights, a_vertex_whose_group_is_empty_rides_the_first_bone) {
    const uint64_t A = 0x11, B = 0x22;
    const auto model = Extractor(clothWeightFile({0, 1, 2}, {{{B, 255}}, {}, {{A, 255}}}), clothWeightTemplate()).extract();
    CHECK_EQ(model.clothPieces.size(), size_t{1});
    if (model.clothPieces.empty()) return;
    const auto& cp = model.clothPieces[0];
    CHECK(cp.hasWeights);
    CHECK_EQ(cp.unweightedVerts, 1u);
    checkClothWeightsSane(cp);
    CHECK_EQ(cp.boneBindings[cp.verts[1].boneIdx[0]], B);
}

CM_TEST(native_cloth_weights, damaged_counts_and_pointers_never_crash_or_overread) {
    // Every 4-byte word of the payload set to a huge count / a pointer out of the file, and every
    // truncation of the file: the reader throws, drops the piece, or drops its weights. It never
    // reads past the buffer (ASan/UBSan builds) and never hands back a weight that does not sum to 1.
    const uint64_t A = 0x11, B = 0x22;
    size_t at = 0, size = 0;
    const auto good = clothWeightFile({0, 1, 2}, {{{A, 255}}, {{A, 128}, {B, 127}}, {{B, 255}}}, &at, &size);
    size_t parsed = 0;
    auto run = [&](const std::vector<uint8_t>& bytes) {
        try {
            const auto model = Extractor(bytes, clothWeightTemplate()).extract();
            for (const auto& cp : model.clothPieces) {
                CHECK(cp.verts.size() <= 96);  // 96 vertex bytes; a damaged FVF can shorten the stride
                checkClothWeightsSane(cp);
                ++parsed;
            }
        } catch (const std::exception&) {
        }
    };
    for (const uint32_t bad : {0xFFFFFFFFu, 0x7FFFFFFFu, 0x80000000u, 0x00FFFFFFu, 0x10000u}) {
        for (size_t o = 0; o + 4 <= size; ++o) {
            auto bytes = good;
            for (int k = 0; k < 4; ++k) bytes[at + o + static_cast<size_t>(k)] = uint8_t(bad >> (8 * k));
            run(bytes);
        }
    }
    for (size_t cut = 0; cut < good.size(); ++cut) run(std::vector<uint8_t>(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(cut)));
    CHECK(parsed > 0);
}

CM_TEST(native_vertex, incomplete_vertex_buffers_are_rejected) {
    for (uint32_t fvf : kVertexFormats) {
        auto p = vertex_payload(fvf, 1.0f);
        const uint32_t size = uint32_t(p.b.size());
        const auto shortArray = decode_mesh(fvf, p.b, 1, size - 1);
        const auto shortCount = decode_mesh(fvf, p.b, 2, size);
        const auto badPointer = decode_mesh(fvf, p.b, 1, size, true);
        p.b.pop_back();
        const auto shortFile = decode_mesh(fvf, p.b, 1, size);
        for (const auto* mesh : {&shortArray, &shortCount, &badPointer, &shortFile}) {
            CHECK(mesh->vertices.empty());
            CHECK_FALSE(mesh->hasTangents);
        }
    }
}

CM_TEST(native_vertex, compressed_position_and_normal_need_separate_decoders) {
    // A float3 read from either short slot would cross the vertex boundary.
    const auto position = decode_mesh(0x10000001, std::vector<uint8_t>(6), 1, 6);
    const auto normal = decode_mesh(0x04000009, std::vector<uint8_t>(16), 1, 16);
    CHECK(position.vertices.empty());
    CHECK(normal.vertices.empty());
}

// docs/research/vertex-fvf.md §8: bits 24, 25 and 29-31 have no decoder, and their bytes have no known place in
// the vertex. A buffer that sets one is declined, not read at the short stride (0x109 is 32 bytes a vertex, so
// 96 bytes would pass as three vertices), and vertexBuffers still lists it for the census.
CM_TEST(native_vertex, fvf_bits_without_decoder_are_declined) {
    const std::vector<uint8_t> three(96);
    CHECK_EQ(decode_mesh(0x109, three, 1, 96).vertices.size(), size_t{1});
    for (uint32_t bit : {0x01000000u, 0x02000000u, 0x20000000u, 0x40000000u, 0x80000000u}) {
        CHECK((castlemist::model::kFvfBitsWithoutDecoder & bit) != 0);
        CHECK(decode_mesh(0x109 | bit, three, 1, 96).vertices.empty());
        const auto bytes = mesh_packfile(0x109 | bit, three, 1, 96);
        const auto buffers = Extractor(bytes, mesh_template()).vertexBuffers();
        CHECK_EQ(buffers.size(), size_t{1});
        if (buffers.empty()) continue;
        CHECK_FALSE(buffers[0].cloth);
        CHECK_EQ(buffers[0].fvf, 0x109u | bit);
        CHECK_EQ(buffers[0].vertexCount, 1u);
        CHECK_EQ(buffers[0].bytes, 96u);
    }
    // Exactly bits 24, 25 and 29-31: bit 27 (float4 position) has a decoder; 26 and 28 are declined by their own rule.
    CHECK_EQ(castlemist::model::kFvfBitsWithoutDecoder, 0xE3000000u);
    CHECK_EQ(castlemist::model::kFvfBitsWithoutDecoder & 0x1C000000u, 0u);
}
