/// @file
/// @brief Hand-built animation documents for the animation card tests: an emote file
///        (emoc, 32-bit pointers, over a minimal template) and bone scale files (bone,
///        64-bit pointers, laid out as the game's are, with their own type name).
///        Nothing is copied from game data.
///
/// Shared by test_extract_anim_docs.cpp and test_ui_shell_anim_docs.cpp. The anic
/// sequences come from anim_view_fixture.h.

#pragma once

#include "anim_view_fixture.h"

#include <cstring>
#include <string>
#include <vector>

namespace anim_docs_fixture {

using namespace anim_fixture;

// ---------------------------------------------------------------- emotes --

inline json emoteTemplate() {
    json t;
    t["chunks"]["anim"]["3"] = "ERoot";
    auto& T = t["types"];
    T["ERoot"]["fields"] = json::array({arrayOf("Animation", "array_ptr", "EAnim")});
    T["EAnim"]["fields"] = json::array({field("Token", "qword"), arrayOf("Timing", "array_ptr", "ETiming")});  // 16
    T["ETiming"]["fields"] = json::array({field("ModelFile", "filename"), field("BlendIn", "float"), field("BlendOut", "float"),
                                          field("IntroDuration", "dword"), field("LoopDuration", "dword"),
                                          field("OutroDuration", "dword"), field("StartOffset", "dword")});  // 28
    return t;
}

inline constexpr uint32_t kHumanRig = 29193, kCharrRig = 28835;

/// Two emotes: "shake" timed for two rigs (the second a one-shot), and "wave" with none.
inline std::vector<uint8_t> emote_file() {
    Payload p;
    const size_t root = p.alloc(8), anims = p.alloc(2 * 16), timings = p.alloc(2 * 28);
    p.arr(root, 2, anims);
    p.u64(anims, tok("shake"));
    p.arr(anims + 8, 2, timings);
    p.file(timings, kHumanRig);
    p.f32(timings + 4, 0.25f);
    p.f32(timings + 8, 0.5f);
    p.u32(timings + 12, 1000);
    p.u32(timings + 16, 3000);
    p.u32(timings + 20, 2000);
    p.u32(timings + 24, 7);
    p.file(timings + 28, kCharrRig);
    p.f32(timings + 28 + 4, 0.1f);
    p.f32(timings + 28 + 8, 0.1f);
    p.u32(timings + 28 + 12, 500);
    p.u32(timings + 28 + 16, 0);
    p.u32(timings + 28 + 20, 500);
    p.u64(anims + 16, tok("wave"));
    return make_packfile("emoc", {{"anim", 3, p.b}});
}

// ----------------------------------------------------------- bone scales --

/// A payload with 8-byte self-relative pointers, as the game's 64-bit packfiles have.
struct Payload64 {
    std::vector<uint8_t> b;
    size_t alloc(size_t n) { size_t at = b.size(); b.resize(at + n, 0); return at; }
    void u8(size_t at, uint8_t v) { b[at] = v; }
    void u32(size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (8 * i)); }
    void u64(size_t at, uint64_t v) { u32(at, uint32_t(v)); u32(at + 4, uint32_t(v >> 32)); }
    void f32(size_t at, float v) { uint32_t u; std::memcpy(&u, &v, 4); u32(at, u); }
    void arr(size_t at, uint32_t count, size_t target) {
        u32(at, count);
        u64(at + 4, uint64_t(int64_t(target) - int64_t(at + 4)));
    }
};

/// A 64-bit packfile ("bone", one "scal" chunk) holding @p payload and then, in the
/// chunk's descriptor area (its header's descriptorOffset points there), the type name
/// the game's files carry, "PackCompositeBoneScaleV<version>". With @p nameAfterChunk
/// the name follows the chunk instead, outside it, and the descriptor area is empty.
inline std::vector<uint8_t> bone_packfile(const std::vector<uint8_t>& payload, int version,
                                          bool nameAfterChunk = false) {
    std::vector<uint8_t> body = payload;
    const std::string name = "PackCompositeBoneScaleV" + std::to_string(version);
    std::vector<uint8_t> named(name.begin(), name.end());
    named.push_back(0);
    if (!nameAfterChunk) body.insert(body.end(), named.begin(), named.end());
    std::vector<uint8_t> f;
    f.push_back('P'); f.push_back('F');
    put16(f, 0x0004);   // 64-bit pointers
    put16(f, 0);
    put16(f, 12);
    put4cc(f, "bone");
    put4cc(f, "scal");
    put32(f, uint32_t(8 + body.size()));
    put16(f, 0);
    put16(f, 16);
    put32(f, uint32_t(payload.size()));  // descriptorOffset: from the struct root to the names
    f.insert(f.end(), body.begin(), body.end());
    if (nameAfterChunk) f.insert(f.end(), named.begin(), named.end());
    return f;
}

/// One region per name in @p regionNames, each with @p bonesPer bones; @p morphs morph
/// weights. The layout of @p version: 11 has no region names and no morph weights; 12
/// and 13 store a morph weight as {value, name}; 14 on as {name, value}.
inline std::vector<uint8_t> bone_file(int version, int regions = 2, int bonesPer = 2, int morphs = 1,
                                      bool nameAfterChunk = false) {
    Payload64 p;
    const bool names = version >= 12;
    const size_t regionSize = (names ? 8 : 0) + 4 + 12;
    const size_t root = p.alloc(version >= 12 ? 24 : 12);
    const size_t rbase = p.alloc(regionSize * size_t(regions));
    p.arr(root, uint32_t(regions), rbase);
    for (int i = 0; i < regions; ++i) {
        const size_t r = rbase + regionSize * size_t(i);
        size_t at = r;
        if (names) p.u64(at, tok(i == 0 ? "torso" : "legs")), at += 8;
        p.f32(at, 1.0f + float(i));
        const size_t bones = p.alloc(53 * size_t(bonesPer));
        p.arr(at + 4, uint32_t(bonesPer), bones);
        for (int k = 0; k < bonesPer; ++k) {
            const size_t b = bones + 53 * size_t(k);
            p.u64(b, tok(k == 0 ? "spine" : "hip"));
            p.u8(b + 8, uint8_t(k));
            p.f32(b + 9, 1.0f);
            p.f32(b + 13, -1.0f);
            p.f32(b + 17, 0.5f);        // rotate.x
            p.f32(b + 29 + 4, 1.25f);   // scale.y
            p.f32(b + 41, -0.45f);      // translate.x
        }
    }
    if (version >= 12 && morphs > 0) {
        const size_t m = p.alloc(12 * size_t(morphs));
        p.arr(root + 12, uint32_t(morphs), m);
        for (int i = 0; i < morphs; ++i) {
            const size_t e = m + 12 * size_t(i);
            if (version >= 14) {
                p.u64(e, tok("belly"));
                p.f32(e + 8, 0.75f);
            } else {
                p.f32(e, 0.75f);
                p.u64(e + 4, tok("belly"));
            }
        }
    }
    return bone_packfile(p.b, version, nameAfterChunk);
}

} // namespace anim_docs_fixture
