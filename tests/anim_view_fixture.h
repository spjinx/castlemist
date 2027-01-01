/// @file
/// @brief Hand-built animation files for the animation viewer's tests: a clip file, a
///        bank, a model file with triggers, properties and an import, and the anic
///        chunks, all 32-bit-pointer packfiles over a minimal template and a synthetic
///        Granny blob (granny_blob_builder.h). Nothing is copied from game data.
///
/// Shared by test_extract_anim_view.cpp and test_ui_shell_anim.cpp.

#pragma once

#include "castlemist/extract/anim_view.h"
#include "castlemist/native/gw2model.hpp"

#include "granny_blob_builder.h"

#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace anim_fixture {

namespace cm = castlemist::model;
namespace ex = castlemist::extract;
using cm::json;

inline void put16(std::vector<uint8_t>& v, uint16_t x) {
    v.push_back(uint8_t(x)); v.push_back(uint8_t(x >> 8));
}
inline void put32(std::vector<uint8_t>& v, uint32_t x) {
    for (int i = 0; i < 4; ++i) v.push_back(uint8_t(x >> (8 * i)));
}
inline void put4cc(std::vector<uint8_t>& v, const char* s) {
    for (int i = 0; i < 4; ++i) v.push_back(uint8_t(s[i]));
}

struct Chunk {
    const char* fourcc;
    uint16_t version;
    std::vector<uint8_t> payload;
};

/// A 32-bit-pointer packfile holding the given chunks, one after another.
inline std::vector<uint8_t> make_packfile(const char* container, const std::vector<Chunk>& chunks) {
    std::vector<uint8_t> f;
    f.push_back('P'); f.push_back('F');
    put16(f, 0x0001);                   // pfVersion 1: 4-byte self-relative pointers
    put16(f, 0);
    put16(f, 12);                       // headerSize -> first chunk
    put4cc(f, container);
    for (const Chunk& c : chunks) {
        put4cc(f, c.fourcc);
        put32(f, uint32_t(8 + c.payload.size()));
        put16(f, c.version);
        put16(f, 16);                   // chunk headerSize
        put32(f, 0);                    // descriptorOffset
        f.insert(f.end(), c.payload.begin(), c.payload.end());
    }
    return f;
}

/// A chunk payload laid out by hand; pointers are self-relative.
struct Payload {
    std::vector<uint8_t> b;
    size_t alloc(size_t n) { size_t at = b.size(); b.resize(at + n, 0); return at; }
    void u8(size_t at, uint8_t v) { b[at] = v; }
    void u16(size_t at, uint16_t v) { b[at] = uint8_t(v); b[at + 1] = uint8_t(v >> 8); }
    void u32(size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (8 * i)); }
    void u64(size_t at, uint64_t v) { u32(at, uint32_t(v)); u32(at + 4, uint32_t(v >> 32)); }
    void f32(size_t at, float v) { uint32_t u; std::memcpy(&u, &v, 4); u32(at, u); }
    void ptr(size_t at, size_t target) { u32(at, uint32_t(target - at)); }
    void arr(size_t at, uint32_t count, size_t target) { u32(at, count); ptr(at + 4, target); }
    /// A filename field at @p at naming @p fileId (below 0xFE00): two words, 0-terminated.
    void file(size_t at, uint32_t fileId) {
        const size_t t = alloc(8);
        u16(t, uint16_t(0x100 + fileId - 1));
        u16(t + 2, 0x100);
        ptr(at, t);
    }
    size_t bytes(const std::vector<uint8_t>& v) { size_t at = alloc(v.size()); std::memcpy(&b[at], v.data(), v.size()); return at; }
};

inline json field(const char* name, const char* kind) { return json{{"name", name}, {"kind", kind}}; }
inline json arrayOf(const char* name, const char* kind, const char* elemStruct) {
    return json{{"name", name}, {"kind", kind}, {"element", json{{"struct", elemStruct}}}};
}
inline json scalars(const char* name, const char* elem) { return json{{"name", name}, {"kind", "array_ptr"}, {"element", elem}}; }
inline json ptrTo(const char* name, const char* target) {
    return json{{"name", name}, {"kind", "ptr"}, {"target", json{{"struct", target}}}};
}
inline json embed(const char* name, const char* type) { return json{{"name", name}, {"kind", "struct"}, {"type", type}}; }

// The template: the real field names of ModelFileAnimationV25 and its bank, cut
// down to what the readers under test follow, and the anic chunks whole.
inline json animTemplate() {
    json t;
    t["chunks"]["ANIM"]["1"] = "ARoot";
    t["chunks"]["seqn"]["0"] = "SRoot";
    t["chunks"]["fall"]["0"] = "FRoot";
    t["chunks"]["cnfg"]["0"] = "CRoot";
    t["chunks"]["mach"]["1"] = "PackAnimMachinesV1";
    auto& T = t["types"];
    T["ARoot"]["fields"] = json::array({ptrTo("bank", "ABank"), embed("anim", "AGr")});                      // 4 + 16
    T["AGr"]["fields"] = json::array({scalars("animation", "byte"), scalars("pointers", "dword")});         // 16
    T["ABank"]["fields"] = json::array({arrayOf("animations", "ptr_array_ptr", "AClip"),
                                        arrayOf("compoundAnimations", "array_ptr", "AComp"),
                                        scalars("fallbacks", "token64"), arrayOf("imports", "array_ptr", "AImp")});  // 32
    T["AClip"]["fields"] = json::array({field("token", "token64"), embed("data", "AGr"), ptrTo("animLod", "ALod"),
                                        field("moveSpeed", "float"), arrayOf("visTrackData", "array_ptr", "AVis"),
                                        scalars("triggerTimes", "float"), scalars("triggerTokens", "qword"),
                                        field("isAdditive", "token32"), field("variantCount", "dword"),
                                        arrayOf("properties", "array_ptr", "AProp")});                        // 72
    T["ALod"]["fields"] = json::array({embed("data", "AGr"), field("fileFull", "filename")});                 // 20
    T["AProp"]["fields"] = json::array({field("id", "token64"), field("type", "dword"), field("time", "float"),
                                        field("val", "qword"), field("strVal", "filename")});                 // 28
    T["AVis"]["fields"] = json::array({field("boneToken", "qword"), scalars("keys", "float")});              // 16
    T["AComp"]["fields"] = json::array({field("token", "token64"), field("start", "token64"),
                                        field("loop", "token64"), field("end", "token64")});                  // 32
    T["AImp"]["fields"] = json::array({field("filename", "filename"), arrayOf("sequences", "array_ptr", "ASeq")}); // 12
    T["ASeq"]["fields"] = json::array({field("name", "qword"), field("duration", "float")});                 // 12

    T["SRoot"]["fields"] = json::array({arrayOf("sequences", "array_ptr", "SSeq")});
    T["SSeq"]["fields"] = json::array({field("sequence", "qword"), arrayOf("animationData", "array_ptr", "SData")});  // 16
    T["SData"]["fields"] = json::array({field("token", "token64"), field("flags", "dword"), field("blendInTime", "float"),
                                        field("blendOutTime", "float"), arrayOf("chargeStages", "array_ptr", "SCharge"),
                                        arrayOf("steps", "array_ptr", "SStep"), arrayOf("triggers", "array_ptr", "STrig")}); // 44
    T["SCharge"]["fields"] = json::array({field("duration", "word"), field("endingChargeLevel", "byte")});   // 3
    T["SStep"]["fields"] = json::array({field("type", "byte"), field("animationSpeed", "float"), field("flags", "dword"),
                                        ptrTo("action", "SAction"), ptrTo("move", "SMove")});                 // 17
    T["SAction"]["fields"] = json::array({field("duration", "dword")});
    T["SMove"]["fields"] = json::array({field("duration", "dword"), field("moveRotation", "float4"),
                                        field("facingRotation", "float4"), field("velocity", "float2")});     // 44
    T["STrig"]["fields"] = json::array({field("trigger", "byte"), field("time", "dword"), field("flags", "dword")}); // 9
    T["FRoot"]["fields"] = json::array({arrayOf("fallbacks", "array_ptr", "FBack")});
    T["FBack"]["fields"] = json::array({field("sourceAnim", "qword"), scalars("targetAnims", "qword")});     // 16
    T["CRoot"]["fields"] = json::array({arrayOf("aimIKConfigs", "array_ptr", "CAim"), arrayOf("chainGroups", "array_ptr", "CChain")});
    T["CAim"]["fields"] = json::array({field("name", "qword"), field("frustumHAngle", "float")});            // 12
    T["CChain"]["fields"] = json::array({field("name", "qword")});
    T["PackAnimMachinesV1"]["fields"] = json::array({arrayOf("machines", "array_ptr", "Mach"), arrayOf("models", "array_ptr", "MModel")});
    T["Mach"]["fields"] = json::array({arrayOf("states", "array_ptr", "MState")});
    T["MState"]["fields"] = json::array({field("name", "wchar_ptr")});
    T["MModel"]["fields"] = json::array({field("modelFileId", "filename"), field("machineIndex", "dword")});
    return t;
}

inline uint64_t tok(const char* name) { return cm::tokenizeBoneName(name); }

inline constexpr uint32_t kClipFile = 21, kBankFile = 30, kModelFile = 7;

inline std::vector<uint8_t> blob() { return granny_test::build(4, granny_test::fullSpec()); }

/// An animation-only file: no bank, the Granny blob inline.
inline std::vector<uint8_t> clip_file() {
    Payload p;
    const size_t root = p.alloc(20);
    const size_t g = p.bytes(blob());
    p.arr(root + 4, uint32_t(blob().size()), g);
    return make_packfile("MODL", {{"ANIM", 1, p.b}});
}

/// A bank whose one clip, "jump", streams from kClipFile.
inline std::vector<uint8_t> bank_file() {
    Payload p;
    const size_t root = p.alloc(20), bank = p.alloc(32), ptrs = p.alloc(4), clip = p.alloc(72), lod = p.alloc(20);
    p.ptr(root, bank);
    p.arr(bank, 1, ptrs);
    p.ptr(ptrs, clip);
    p.u64(clip, tok("jump"));
    p.ptr(clip + 24, lod);
    p.file(lod + 16, kClipFile);
    return make_packfile("MODL", {{"ANIM", 1, p.b}});
}

/// The names of a clip in parts carry the part in their top bits.
inline uint64_t part_of(const char* name, uint64_t copy) { return tok(name) | (copy << 60); }

/// A model of its own with "spin": a start, a loop and an end clip, each the blob's.
inline std::vector<uint8_t> parts_file() {
    Payload p;
    const size_t root = p.alloc(20), bank = p.alloc(32), ptrs = p.alloc(12), comp = p.alloc(32);
    p.ptr(root, bank);
    p.arr(bank, 3, ptrs);
    for (int i = 0; i < 3; ++i) {
        const size_t clip = p.alloc(72);
        p.ptr(ptrs + size_t(i) * 4, clip);
        p.u64(clip, part_of("spin", uint64_t(i + 1) * 4));
        const size_t g = p.bytes(blob());
        p.arr(clip + 8, uint32_t(blob().size()), g);
        p.u64(comp + 8 + size_t(i) * 8, part_of("spin", uint64_t(i + 1) * 4));
    }
    p.arr(bank + 8, 1, comp);
    p.u64(comp, tok("spin"));
    return make_packfile("MODL", {{"ANIM", 1, p.b}});
}

/// The entry: a bank with "idle" (inline blob, triggers, properties, a visibility key,
/// additive, 2 variants) and "walk" (streamed from kClipFile), one compound, two
/// fallbacks, and an import of kBankFile that declares "jump" and a shadowed "idle".
inline std::vector<uint8_t> model_file() {
    Payload p;
    const size_t root = p.alloc(20), bank = p.alloc(32), ptrs = p.alloc(8);
    const size_t idle = p.alloc(72), walk = p.alloc(72), lod = p.alloc(20);
    const size_t times = p.alloc(8), tokens = p.alloc(16), props = p.alloc(3 * 28), vis = p.alloc(16), keys = p.alloc(4);
    const size_t comp = p.alloc(32), falls = p.alloc(16), imp = p.alloc(12), seqs = p.alloc(24);
    p.ptr(root, bank);
    p.arr(bank, 2, ptrs);
    p.ptr(ptrs, idle);
    p.ptr(ptrs + 4, walk);

    p.u64(idle, tok("idle"));
    const size_t g = p.bytes(blob());
    p.arr(idle + 8, uint32_t(blob().size()), g);
    p.f32(idle + 28, 1.25f);
    p.arr(idle + 32, 1, vis);
    p.u64(vis, tok("cloak"));
    p.arr(vis + 8, 1, keys);
    p.f32(keys, 0.75f);
    p.arr(idle + 40, 2, times);
    p.f32(times, 1.5f);                 // stored out of time order
    p.f32(times + 4, 0.25f);
    p.arr(idle + 48, 2, tokens);
    p.u64(tokens, tok("rfootdown"));
    p.u64(tokens + 8, tok("lfootdown"));
    p.u32(idle + 56, 1);                // isAdditive
    p.u32(idle + 60, 2);                // variantCount
    p.arr(idle + 64, 3, props);
    p.u64(props, tok("torient"));       // type 0: an integer
    p.u32(props + 8, 0);
    p.u64(props + 16, 1);
    p.u64(props + 28, tok("torientfw"));  // type 1: a float in the low dword (80.0)
    p.u32(props + 28 + 8, 1);
    p.u64(props + 28 + 16, 0x42a00000ull);
    p.u64(props + 56, tok("aimikpreset"));  // type 2: a token, with a file
    p.u32(props + 56 + 8, 2);
    p.f32(props + 56 + 12, 1.0f);
    p.u64(props + 56 + 16, tok("melee"));
    p.file(props + 56 + 24, 99);

    p.u64(walk, tok("walk"));
    p.ptr(walk + 24, lod);
    p.file(lod + 16, kClipFile);

    p.arr(bank + 8, 1, comp);
    p.u64(comp, tok("emote"));
    p.u64(comp + 8, tok("emotein"));
    p.u64(comp + 16, tok("emoteloop"));
    p.u64(comp + 24, tok("emoteout"));
    p.arr(bank + 16, 2, falls);
    p.u64(falls, tok("idle"));
    p.u64(falls + 8, tok("walk"));
    p.arr(bank + 24, 1, imp);
    p.file(imp, kBankFile);
    p.arr(imp + 4, 2, seqs);
    p.u64(seqs, tok("jump"));
    p.f32(seqs + 8, 1.5f);
    p.u64(seqs + 12, tok("idle"));      // the model's own "idle" shadows this one
    p.f32(seqs + 20, 9.0f);
    return make_packfile("MODL", {{"ANIM", 1, p.b}});
}

/// Reads the fixture files by id and counts each read.
struct Files {
    std::map<uint32_t, std::vector<uint8_t>> files{{kClipFile, clip_file()}, {kBankFile, bank_file()}, {kModelFile, model_file()}};
    std::map<uint32_t, int> reads;
    ex::AnimReadFile reader() {
        return [this](uint32_t id) {
            ++reads[id];
            const auto it = files.find(id);
            return it == files.end() ? std::vector<uint8_t>() : it->second;
        };
    }
};


/// seqn: one sequence (named "bow" unless told otherwise) with two variants. The first: an action step of 500 ms, a
/// move step of 1500 ms, two triggers and one charge stage. The second: nothing.
inline std::vector<uint8_t> seqn_payload(const char* name = "bow") {
    Payload p;
    const size_t root = p.alloc(8), seq = p.alloc(16), data = p.alloc(2 * 44);
    const size_t charge = p.alloc(3), steps = p.alloc(2 * 17), action = p.alloc(4), move = p.alloc(44), trig = p.alloc(2 * 9);
    p.arr(root, 1, seq);
    p.u64(seq, tok(name));
    p.arr(seq + 8, 2, data);
    p.u64(data, tok("norn"));
    p.u32(data + 8, 4);
    p.f32(data + 12, 0.25f);
    p.f32(data + 16, 0.5f);
    p.arr(data + 20, 1, charge);
    p.u16(charge, 800);
    p.u8(charge + 2, 3);
    p.arr(data + 28, 2, steps);
    p.u8(steps, 0);
    p.f32(steps + 1, 1.0f);
    p.u32(steps + 5, 48);
    p.ptr(steps + 9, action);
    p.u32(action, 500);
    p.u8(steps + 17, 1);
    p.f32(steps + 17 + 1, 2.0f);
    p.ptr(steps + 17 + 13, move);
    p.u32(move, 1500);
    p.f32(move + 36, 3.0f);
    p.f32(move + 40, -1.0f);
    p.arr(data + 36, 2, trig);
    p.u8(trig, 3);
    p.u32(trig + 1, 2000);
    p.u32(trig + 5, 2);
    p.u8(trig + 9, 7);
    p.u32(trig + 9 + 1, 250);
    return p.b;
}

inline std::vector<uint8_t> fall_payload() {
    Payload p;
    const size_t root = p.alloc(8), fb = p.alloc(16), targets = p.alloc(16);
    p.arr(root, 1, fb);
    p.u64(fb, tok("sgdburn"));
    p.arr(fb + 8, 2, targets);
    p.u64(targets, tok("ugdburn"));
    p.u64(targets + 8, tok("ugddeath"));
    return p.b;
}

inline std::vector<uint8_t> cnfg_payload() {
    Payload p;
    const size_t root = p.alloc(16), aim = p.alloc(2 * 12), chain = p.alloc(8);
    p.arr(root, 2, aim);
    p.u64(aim, tok("idle"));
    p.u64(aim + 12, tok("melee"));
    p.arr(root + 8, 1, chain);
    p.u64(chain, tok("hydra"));
    return p.b;
}

/// mach: one machine with no states, and one model bound to it.
inline std::vector<uint8_t> mach_payload() {
    Payload p;
    const size_t root = p.alloc(16), mach = p.alloc(8), model = p.alloc(8);
    p.arr(root, 1, mach);
    p.arr(root + 8, 1, model);
    p.file(model, kModelFile);
    p.u32(model + 4, 0);
    return p.b;
}


/// The whole anic file: one machine bound to kModelFile, and the three other chunks.
inline std::vector<uint8_t> anic_file() {
    return make_packfile("anic", {{"mach", 1, mach_payload()},
                                  {"seqn", 0, seqn_payload()},
                                  {"fall", 0, fall_payload()},
                                  {"cnfg", 0, cnfg_payload()}});
}

} // namespace anim_fixture
