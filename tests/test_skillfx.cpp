/// @file
/// @brief Tests for the skillfx layer: skill effects in content, skill sets, arcdps logs, pairing, export.

#include "test_framework.h"

#include "castlemist/format/cntc_pack.h"
#include "castlemist/skillfx/effects.h"
#include "castlemist/skillfx/evtc.h"
#include "castlemist/skillfx/export.h"
#include "castlemist/core/write_atomic.h"
#include "castlemist/skillfx/pairing.h"

#include <cmath>
#include <nlohmann/json.hpp>

// A private copy of stb's zlib compressor, to build deflated .zevtc test files.
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include <algorithm>
#include <bit>
#include "castlemist/skillfx/skill_set.h"

#include <atomic>
#include <chrono>
#include <limits>
#include <set>
#include <thread>

#include <cstdint>
#include <cstdlib>
#include <exception>
#include <cstring>
#include <filesystem>
#include <functional>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace castlemist;
using namespace castlemist::skillfx;

namespace {

// Synthetic cntc packs (same layout as tests/test_npc.cpp's PackBuilder): PF header,
// "cntc" tag @8, "Main" chunk @12, flags @28, 11 array descriptors
// {u32 count, i64 self-relative pointer} from @32.
constexpr size_t kChunkPos = 12;
constexpr size_t kBase = kChunkPos + 16;
constexpr size_t kArrDescBase = kBase + 4;

struct PackBuilder {
    std::vector<uint8_t> d;

    void ensure(size_t sz) {
        if (d.size() < sz) d.resize(sz, 0);
    }
    void put_u16(size_t pos, uint16_t v) {
        ensure(pos + 2);
        d[pos] = static_cast<uint8_t>(v);
        d[pos + 1] = static_cast<uint8_t>(v >> 8);
    }
    void put_u32(size_t pos, uint32_t v) {
        ensure(pos + 4);
        for (int i = 0; i < 4; ++i) d[pos + i] = static_cast<uint8_t>(v >> (8 * i));
    }
    void put_i64(size_t pos, int64_t v) {
        ensure(pos + 8);
        uint64_t u = static_cast<uint64_t>(v);
        for (int i = 0; i < 8; ++i) d[pos + i] = static_cast<uint8_t>(u >> (8 * i));
    }
    void put_bytes(size_t pos, std::initializer_list<uint8_t> bytes) {
        ensure(pos + bytes.size());
        size_t i = 0;
        for (uint8_t b : bytes) d[pos + (i++)] = b;
    }
    void set_dynarray(int i, uint32_t count, size_t target) {
        size_t p = kArrDescBase + static_cast<size_t>(i) * 12;
        put_u32(p, count);
        if (count != 0) put_i64(p + 4, static_cast<int64_t>(target) - static_cast<int64_t>(p + 4));
    }
    void put_selfrel(size_t pos, size_t target) {
        put_i64(pos, static_cast<int64_t>(target) - static_cast<int64_t>(pos));
    }
    size_t put_utf16(size_t pos, const std::string& s) {
        ensure(pos + (s.size() + 1) * 2);
        for (size_t i = 0; i < s.size(); ++i) {
            d[pos + i * 2] = static_cast<uint8_t>(s[i]);
            d[pos + i * 2 + 1] = 0;
        }
        return pos + (s.size() + 1) * 2;
    }
    PackBuilder() {
        put_bytes(0, {'P', 'F'});
        put_u32(6, kChunkPos);
        put_bytes(8, {'c', 'n', 't', 'c'});
        put_bytes(kChunkPos, {'M', 'a', 'i', 'n'});
        put_u32(kChunkPos + 4, 1000);
        put_u32(kBase, 0);
        for (int i = 0; i <= 10; ++i) set_dynarray(i, 0, 0);
    }
};

/// One synthetic content object. Objects sit 512 bytes apart; refs name another object by index.
struct TObj {
    uint32_t type = 0, data_id = 0;
    std::vector<std::pair<uint32_t, std::string>> strings;  // {field, text}
    std::vector<std::pair<uint32_t, uint32_t>> files;        // {field, fileId}
    std::vector<std::pair<uint32_t, size_t>> refs;           // {field, target object index}
    // External refs: {field, target pack's file index (from the fileRefs pack, in fileId order), object index}.
    std::vector<std::tuple<uint32_t, uint32_t, size_t>> xrefs = {};
    std::vector<std::pair<uint32_t, uint32_t>> numbers = {};  // {field, value}
};
constexpr uint32_t kObjSize = 512;

/// The GUID the builder writes at an object's +0: 16 bytes of (index * 16 + k).
Guid test_guid(size_t index) {
    Guid g{};
    for (size_t k = 0; k < 16; ++k) g[k] = static_cast<uint8_t>(index * 16 + k);
    return g;
}

/// Encodes a fileId the way cntc fileRefs store it (two u16 halves biased by 0x100).
void put_fileref_pair(PackBuilder& b, size_t pos, uint32_t file_id) {
    const uint32_t v = file_id - 1;
    b.put_u16(pos, static_cast<uint16_t>(v % 0xff00 + 0x100));
    b.put_u16(pos + 2, static_cast<uint16_t>(v / 0xff00 + 0x100));
}

/// One decompressed cntc pack holding `objs` (it also carries the shared fileRefs table).
std::vector<uint8_t> pack_bytes(const std::vector<TObj>& objs) {
    PackBuilder b;
    std::vector<uint32_t> file_ids, lo, fi, si;
    std::vector<std::pair<uint32_t, uint32_t>> eo;  // {reloc, target file index}
    std::vector<std::string> strs;
    const size_t content_size = objs.size() * kObjSize;
    std::vector<std::pair<uint32_t, uint32_t>> u32s;  // content-relative {pos, value}
    for (size_t i = 0; i < objs.size(); ++i) {
        const uint32_t at = static_cast<uint32_t>(i * kObjSize);
        u32s.push_back({at + 16, objs[i].type});
        u32s.push_back({at + 40, objs[i].data_id});
        for (auto& [field, v] : objs[i].numbers) u32s.push_back({at + field, v});
        for (auto& [field, target] : objs[i].refs) {
            lo.push_back(at + field);
            u32s.push_back({at + field, static_cast<uint32_t>(target * kObjSize)});
        }
        for (auto& [field, tfi, target] : objs[i].xrefs) {
            eo.push_back({at + field, tfi});
            u32s.push_back({at + field, static_cast<uint32_t>(target * kObjSize)});
        }
        for (auto& [field, fid] : objs[i].files) {
            fi.push_back(at + field);
            u32s.push_back({at + field, static_cast<uint32_t>(file_ids.size())});
            file_ids.push_back(fid);
        }
        bool named = false;
        for (auto& [field, text] : objs[i].strings) {
            // An object's first code name is its own: its name field (+24) points at the slot.
            if (!named && text.size() == 11 && text[5] == '.') {
                named = true;
                lo.push_back(at + 24);
                u32s.push_back({at + 24, at + field});
            }
            si.push_back(at + field);
            u32s.push_back({at + field, static_cast<uint32_t>(strs.size())});
            strs.push_back(text);
        }
    }
    size_t pos = 400;
    const size_t ie = pos;
    pos += objs.size() * 16;
    const size_t lop = pos;
    pos += lo.size() * 4;
    const size_t eop = pos;
    pos += eo.size() * 8;
    const size_t fip = pos;
    pos += fi.size() * 4;
    const size_t sip = pos;
    pos += si.size() * 4;
    const size_t frp = pos;
    pos += file_ids.size() * 8;
    const size_t pairs = pos;
    pos += file_ids.size() * 4;
    const size_t stp = pos;
    pos += strs.size() * 8;
    size_t text = pos;
    for (auto& s : strs) text += (s.size() + 1) * 2;
    const size_t content = (text + 15) / 16 * 16;

    b.set_dynarray(3, static_cast<uint32_t>(objs.size()), ie);
    for (size_t i = 0; i < objs.size(); ++i) {
        b.put_u32(ie + i * 16, objs[i].type);
        b.put_u32(ie + i * 16 + 4, static_cast<uint32_t>(i * kObjSize));
    }
    b.set_dynarray(4, static_cast<uint32_t>(lo.size()), lop);
    for (size_t i = 0; i < lo.size(); ++i) b.put_u32(lop + i * 4, lo[i]);
    b.set_dynarray(5, static_cast<uint32_t>(eo.size()), eop);
    for (size_t i = 0; i < eo.size(); ++i) {
        b.put_u32(eop + i * 8, eo[i].first);
        b.put_u32(eop + i * 8 + 4, eo[i].second);
    }
    b.set_dynarray(6, static_cast<uint32_t>(fi.size()), fip);
    for (size_t i = 0; i < fi.size(); ++i) b.put_u32(fip + i * 4, fi[i]);
    b.set_dynarray(7, static_cast<uint32_t>(si.size()), sip);
    for (size_t i = 0; i < si.size(); ++i) b.put_u32(sip + i * 4, si[i]);
    b.set_dynarray(2, static_cast<uint32_t>(file_ids.size()), frp);
    for (size_t i = 0; i < file_ids.size(); ++i) {
        b.put_selfrel(frp + i * 8, pairs + i * 4);
        put_fileref_pair(b, pairs + i * 4, file_ids[i]);
    }
    b.set_dynarray(9, static_cast<uint32_t>(strs.size()), stp);
    size_t t = stp + strs.size() * 8;
    for (size_t i = 0; i < strs.size(); ++i) {
        b.put_selfrel(stp + i * 8, t);
        t = b.put_utf16(t, strs[i]);
    }
    b.set_dynarray(10, static_cast<uint32_t>(content_size), content);
    b.ensure(content + content_size);
    for (size_t i = 0; i < objs.size(); ++i) {
        const Guid g = test_guid(i);
        for (size_t k = 0; k < 16; ++k) b.d[content + i * kObjSize + k] = g[k];
    }
    for (auto& [p, v] : u32s) b.put_u32(content + p, v);
    return b.d;
}

/// A one-pack PackSet holding `objs`.
cntc::PackSet make_set(const std::vector<TObj>& objs) {
    cntc::PackSet set;
    set.packs.push_back(*cntc::parse_pack(pack_bytes(objs), 1, 900));
    set.finish();
    return set;
}

/// Index DB stand-in: fileIds >= 1000000 are models, 9xxxxx are sound scripts.
std::string test_container(uint32_t fid) {
    if (fid >= 1000000) return "MODL";
    if (fid >= 900000) return "AMSP";
    return "";
}

const cntc::Object& obj(const cntc::PackSet& s, size_t index) {
    return *s.packs[0].object_at(static_cast<uint32_t>(index * kObjSize));
}

// ---- synthetic arcdps logs (EVTC revision 1)

struct LogBuilder {
    std::vector<uint8_t> d;
    void u8(uint8_t v) { d.push_back(v); }
    void u16(uint16_t v) { for (int i = 0; i < 2; ++i) d.push_back(static_cast<uint8_t>(v >> (8 * i))); }
    void u32(uint32_t v) { for (int i = 0; i < 4; ++i) d.push_back(static_cast<uint8_t>(v >> (8 * i))); }
    void u64(uint64_t v) { for (int i = 0; i < 8; ++i) d.push_back(static_cast<uint8_t>(v >> (8 * i))); }
    void fixed(const std::string& s, size_t n) {
        for (size_t i = 0; i < n; ++i) d.push_back(i < s.size() ? static_cast<uint8_t>(s[i]) : 0);
    }
    struct Ev {
        uint64_t time, src, dst;
        uint32_t skill;
        uint8_t statechange;
        uint32_t overstack = 0;
        int32_t value = 0;
        uint16_t src_instid = 0, src_master = 0;
        int16_t shields = 0;  ///< is_shields + is_offcycle (a ground effect's scale x 1000)
    };
    /// Header, agents {addr, elite, name}, skills {id, name}, then events.
    LogBuilder(const std::vector<std::tuple<uint64_t, uint32_t, std::string>>& agents,
               const std::vector<std::pair<int32_t, std::string>>& skills, const std::vector<Ev>& events) {
        fixed("EVTC", 4);
        fixed("20261021", 8);
        u8(1);
        u16(16199);
        u8(0);
        u32(static_cast<uint32_t>(agents.size()));
        for (auto& [addr, elite, name] : agents) {
            u64(addr);
            u32(1);
            u32(elite);
            fixed("", 12);
            fixed(name, 64);
            fixed("", 4);
        }
        u32(static_cast<uint32_t>(skills.size()));
        for (auto& [id, name] : skills) {
            u32(static_cast<uint32_t>(id));
            fixed(name, 64);
        }
        for (const Ev& e : events) {
            u64(e.time);
            u64(e.src);
            u64(e.dst);
            u32(static_cast<uint32_t>(e.value));
            u32(0);  // buff_dmg
            u32(e.overstack);  // IDTOGUID: the content type (0 = effect)
            u32(e.skill);
            u16(e.src_instid);
            u16(0);
            u16(e.src_master);
            u16(0);
            fixed("", 8);                       // iff .. is_moving
            u8(e.statechange);
            u8(0);                              // is_flanking
            u16(static_cast<uint16_t>(e.shields));
            fixed("", 4);                       // pad
        }
    }
};

constexpr uint64_t kPlayer = 0x7d0;

/// The Task 4 log: IDTOGUID 9001, a Searing Spell cast at 1000, its effect at 1400.
std::vector<uint8_t> searing_spell_log() {
    LogBuilder b({{kPlayer, 62, "Musa"}}, {{41258, "Chapter 1: Searing Spell"}},
                 {{0, 0x0011223344556677ull, 0x8899aabbccddeeffull, 9001, evtc::kIdToGuid},
                  {1000, kPlayer, 0, 41258, evtc::kAnimationStart},
                  {1400, kPlayer, 0, 9001, evtc::kEffectAgent}});
    for (int i = 0; i < 10; ++i) b.u8(0xAB);  // a cut-off trailing event
    return b.d;
}

/// Wraps `data` as the first entry of a zip, stored (method 0).
std::vector<uint8_t> stored_zip(const std::vector<uint8_t>& data) {
    LogBuilder z({}, {}, {});
    z.d.clear();
    z.u32(0x04034b50);
    z.u16(20);
    z.u16(0);
    z.u16(0);  // method: stored
    z.u16(0);
    z.u16(0);
    z.u32(0);  // crc (not checked)
    z.u32(static_cast<uint32_t>(data.size()));
    z.u32(static_cast<uint32_t>(data.size()));
    z.u16(1);
    z.u16(0);
    z.u8('x');
    z.d.insert(z.d.end(), data.begin(), data.end());
    return z.d;
}

}  // namespace

CM_TEST(skillfx, codename_skips_fact_labels) {
    cntc::PackSet s = make_set({{kSkillType, 44364, {{100, "Base Cooldown"}, {108, "Trait Cooldown"}, {116, "Bp5rI.Bw99b"}}, {}, {}}});
    CHECK_EQ(codename(obj(s, 0)), std::string("Bp5rI.Bw99b"));
}

CM_TEST(skillfx, effect_reads_model_and_sound) {
    cntc::PackSet s = make_set({{kEffectType, 6, {{100, "Bmt2N.a7wVK"}}, {{48, 1764329}, {56, 901764}}, {}}});
    Effect e = read_effect(s, 0, obj(s, 0), test_container);
    CHECK_EQ(e.kind, 6u);
    CHECK_EQ(e.model, 1764329u);
    CHECK_EQ(e.sound, 901764u);
    CHECK_EQ(e.codename, std::string("Bmt2N.a7wVK"));
    CHECK(e.guid == test_guid(0));
}

CM_TEST(skillfx, find_effects_direct_group_boon_related) {
    // 0 skill 44364: +184 -> A, +200 -> group G, +300 -> boon 737, +400 -> skill 68647
    // 1 A (kind 6), 2 G (kind 1) -> B and -> G itself, 3 B (kind 6), 4 boon 737, 5 skill 68647
    cntc::PackSet s = make_set({
        {kSkillType, 44364, {{500, "Bp5rI.Bw99b"}}, {}, {{184, 1}, {200, 2}, {300, 4}, {400, 5}}},
        {kEffectType, 6, {{100, "Bmt2N.aaaaa"}}, {{48, 1000001}}, {}},
        {kEffectType, 1, {{100, "Bmt2N.ggggg"}}, {}, {{112, 3}, {120, 2}}},
        {kEffectType, 6, {{100, "Bmt2N.bbbbb"}}, {{48, 1000002}}, {}},
        {kSkillType, 737, {}, {}, {}},
        {kSkillType, 68647, {}, {}, {}},
    });
    SkillLinks l = find_effects(s, 0, obj(s, 0), test_container);
    CHECK_EQ(l.effects.size(), size_t{2});
    if (l.effects.size() == 2) {
        CHECK_EQ(l.effects[0].codename, std::string("Bmt2N.aaaaa"));
        CHECK_EQ(l.effects[0].field, 184u);
        CHECK_EQ(l.effects[1].codename, std::string("Bmt2N.bbbbb"));
        CHECK_EQ(l.effects[1].field, 200u);
        CHECK_EQ(l.effects[1].model, 1000002u);
    }
    CHECK(l.applies == std::vector<uint32_t>{737});
    CHECK(l.related_skills == std::vector<uint32_t>{68647});
}

// The client's factory (EfCliContext, 0x141345920, 2026-09 build) builds one class per kind.
CM_TEST(skillfx, effect_class_of_kind_matches_factory) {
    CHECK(effect_class_of_kind(0) == EffectClass::Audio);
    CHECK(effect_class_of_kind(1) == EffectClass::Compound);
    CHECK(effect_class_of_kind(11) == EffectClass::Compound);
    CHECK(effect_class_of_kind(2) == EffectClass::Decal);
    CHECK(effect_class_of_kind(3) == EffectClass::Material);
    CHECK(effect_class_of_kind(5) == EffectClass::Material);
    CHECK(effect_class_of_kind(4) == EffectClass::Model);
    CHECK(effect_class_of_kind(6) == EffectClass::Model);
    CHECK(effect_class_of_kind(10) == EffectClass::Model);
    CHECK(effect_class_of_kind(7) == EffectClass::PostProc);
    CHECK(effect_class_of_kind(8) == EffectClass::ShakeSpring);
    CHECK(effect_class_of_kind(9) == EffectClass::ShakeSpring);
    CHECK(effect_class_of_kind(12) == EffectClass::Unknown);     // the factory asserts past 11
    CHECK_EQ(std::string(effect_class_name(EffectClass::Decal)), std::string("decal"));
}

CM_TEST(skillfx, effect_records_its_class) {
    cntc::PackSet s = make_set({{kEffectType, 2, {{100, "Bmt2N.ddddd"}}, {}, {}}});
    CHECK(read_effect(s, 0, obj(s, 0), test_container).cls == EffectClass::Decal);
}

// Kind 11 is a Compound too (its context walk follows two child lists): expanded like kind 1.
CM_TEST(skillfx, find_effects_expands_kind_11_groups) {
    cntc::PackSet s = make_set({
        {kSkillType, 44364, {{500, "Bp5rI.Bw99b"}}, {}, {{184, 1}}},
        {kEffectType, 11, {{100, "Bmt2N.kkkkk"}}, {}, {{112, 2}, {128, 3}}},
        {kEffectType, 6, {{100, "Bmt2N.aaaaa"}}, {{48, 1000001}}, {}},
        {kEffectType, 2, {{100, "Bmt2N.ddddd"}}, {}, {}},
    });
    SkillLinks l = find_effects(s, 0, obj(s, 0), test_container);
    CHECK_EQ(l.effects.size(), size_t{2});
    if (l.effects.size() == 2) {
        CHECK_EQ(l.effects[0].codename, std::string("Bmt2N.aaaaa"));
        CHECK_EQ(l.effects[1].codename, std::string("Bmt2N.ddddd"));
        CHECK(l.effects[1].cls == EffectClass::Decal);
    }
}

CM_TEST(skillfx, set_from_namespace_with_bundle) {
    // 0 seed skill AAAAA.aaaaa -> effect 6; 1 skill AAAAA.bbbbb; 2 skill CCCCC.ccccc (other namespace);
    // 3 item AAAAA.item0 +264 -> bar 4; bar +192 -> 1, +304 -> 0; 5 effect EEEEE.22222 (unlinked);
    // 6 effect EEEEE.11111
    cntc::PackSet s = make_set({
        {kSkillType, 5001, {{500, "AAAAA.aaaaa"}}, {}, {{184, 6}}},
        {kSkillType, 5002, {{500, "AAAAA.bbbbb"}}, {}, {}},
        {kSkillType, 5003, {{500, "CCCCC.ccccc"}}, {}, {}},
        {kItemType, 83470, {{500, "AAAAA.item0"}}, {}, {{264, 4}}},
        {kBarType, 5887, {}, {}, {{192, 1}, {304, 0}}},
        {kEffectType, 6, {{100, "EEEEE.22222"}}, {{48, 1000022}}, {}},
        {kEffectType, 6, {{100, "EEEEE.11111"}}, {{48, 1000011}}, {}},
    });
    SkillSet set = build_skill_set(s, {5001}, test_container);
    CHECK_EQ(set.skill_namespace, std::string("AAAAA."));
    CHECK_EQ(set.effect_namespace, std::string("EEEEE."));
    CHECK_EQ(set.skills.size(), size_t{2});
    if (set.skills.size() == 2) {
        CHECK_EQ(set.skills[0].id, 5001u);
        CHECK_EQ(set.skills[0].bundle_item, 83470u);
        CHECK_EQ(set.skills[0].bundle_slot, 1);
        CHECK_EQ(set.skills[0].links.effects.size(), size_t{1});
        CHECK_EQ(set.skills[1].id, 5002u);
        CHECK_EQ(set.skills[1].bundle_slot, 0);
    }
    CHECK_EQ(set.unlinked.size(), size_t{1});
    if (!set.unlinked.empty()) {
        CHECK_EQ(set.unlinked[0].codename, std::string("EEEEE.22222"));
        CHECK_EQ(set.unlinked[0].model, 1000022u);
    }
}

CM_TEST(skillfx, effect_index_by_guid) {
    cntc::PackSet s = make_set({
        {kSkillType, 5001, {}, {}, {}},
        {kEffectType, 6, {}, {}, {}},
        {kEffectType, 6, {}, {}, {}},
    });
    auto idx = effect_index(s);
    CHECK_EQ(idx.size(), size_t{2});
    auto a = idx.find(test_guid(1));
    auto b = idx.find(test_guid(2));
    CHECK(a != idx.end() && a->second.second == &obj(s, 1));
    CHECK(b != idx.end() && b->second.second == &obj(s, 2));
}

namespace {
void check_searing_spell_log(const std::optional<EvtcLog>& log) {
    CHECK(log.has_value());
    if (!log) return;
    CHECK_EQ(log->build, std::string("20261021"));
    CHECK_EQ(log->revision, uint8_t{1});
    CHECK_EQ(log->events.size(), size_t{3});
    CHECK_EQ(log->agents.size(), size_t{1});
    if (!log->agents.empty()) {
        CHECK_EQ(log->agents[0].elite, 62u);
        CHECK_EQ(log->agents[0].name, std::string("Musa"));
    }
    CHECK_EQ(log->skills.at(41258), std::string("Chapter 1: Searing Spell"));
    const Guid want{0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11, 0x00, 0xff, 0xee, 0xdd, 0xcc, 0xbb, 0xaa, 0x99, 0x88};
    auto g = effect_guids(*log);
    CHECK(g.count(9001) && g.at(9001) == want);
}
}  // namespace

CM_TEST(skillfx, evtc_reads_plain_log) {
    check_searing_spell_log(read_evtc(searing_spell_log()));
}

CM_TEST(skillfx, evtc_reads_stored_zip) {
    check_searing_spell_log(read_evtc(stored_zip(searing_spell_log())));
}

// Review I1: IDTOGUID ids are per content type; a marker with the same local id must not
// replace the effect's GUID.
CM_TEST(skillfx, idtoguid_keeps_effects_only) {
    LogBuilder b({{kPlayer, 62, "Musa"}}, {},
                 {{0, 0x0011223344556677ull, 0x8899aabbccddeeffull, 9001, evtc::kIdToGuid, 0},
                  {0, 0x1111111111111111ull, 0x2222222222222222ull, 9001, evtc::kIdToGuid, 1}});
    auto g = effect_guids(*read_evtc(b.d));
    const Guid want{0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11, 0x00, 0xff, 0xee, 0xdd, 0xcc, 0xbb, 0xaa, 0x99, 0x88};
    CHECK(g.count(9001) && g.at(9001) == want);
}

// Review I4: header-only and cut-short files must not crash (a cut-off event is covered by
// searing_spell_log's trailing bytes).
CM_TEST(skillfx, evtc_short_files_do_not_crash) {
    std::vector<uint8_t> full = searing_spell_log();
    for (size_t n : {size_t{0}, size_t{4}, size_t{16}, size_t{18}, size_t{60}, size_t{150}}) {
        std::vector<uint8_t> cut(full.begin(), full.begin() + static_cast<std::ptrdiff_t>(std::min(n, full.size())));
        std::optional<EvtcLog> log = read_evtc(cut);
        if (log) CHECK(log->events.size() <= 3);
    }
}

namespace {
/// Wraps `data` as a zip entry named `name`: deflated or stored, with the sizes in the local
/// header or (data descriptor, flag bit 3) only after the data and in the central directory.
std::vector<uint8_t> zip_entry(const std::vector<uint8_t>& data, bool deflate, bool descriptor, const std::string& name);
}  // namespace

namespace {
std::vector<uint8_t> zip_entry(const std::vector<uint8_t>& data, bool deflate, bool descriptor, const std::string& name) {
    std::vector<uint8_t> body = data;
    if (deflate) {  // stb's zlib stream minus its 2-byte header and 4-byte adler32 = raw deflate
        int n = 0;
        unsigned char* z = stbi_zlib_compress(const_cast<unsigned char*>(data.data()), static_cast<int>(data.size()), &n, 8);
        body.assign(z + 2, z + n - 4);
        STBIW_FREE(z);
    }
    const uint16_t method = deflate ? 8 : 0, flags = descriptor ? 8 : 0;
    const uint32_t csize = static_cast<uint32_t>(body.size()), usize = static_cast<uint32_t>(data.size());
    LogBuilder z({}, {}, {});
    z.d.clear();
    z.u32(0x04034b50);
    z.u16(20);
    z.u16(flags);
    z.u16(method);
    z.u16(0);
    z.u16(0);
    z.u32(0);
    z.u32(descriptor ? 0 : csize);
    z.u32(descriptor ? 0 : usize);
    z.u16(static_cast<uint16_t>(name.size()));
    z.u16(0);
    z.fixed(name, name.size());
    z.d.insert(z.d.end(), body.begin(), body.end());
    if (descriptor) {
        z.u32(0x08074b50);
        z.u32(0);
        z.u32(csize);
        z.u32(usize);
    }
    const uint32_t cd = static_cast<uint32_t>(z.d.size());
    z.u32(0x02014b50);
    z.u16(20);
    z.u16(20);
    z.u16(flags);
    z.u16(method);
    z.u16(0);
    z.u16(0);
    z.u32(0);
    z.u32(csize);
    z.u32(usize);
    z.u16(static_cast<uint16_t>(name.size()));
    z.u16(0);
    z.u16(0);
    z.u16(0);
    z.u16(0);
    z.u32(0);
    z.u32(0);  // local header at 0
    z.fixed(name, name.size());
    const uint32_t cd_size = static_cast<uint32_t>(z.d.size()) - cd;
    z.u32(0x06054b50);
    z.u16(0);
    z.u16(0);
    z.u16(1);
    z.u16(1);
    z.u32(cd_size);
    z.u32(cd);
    z.u16(0);
    return z.d;
}
}  // namespace

CM_TEST(skillfx, evtc_reads_deflated_zip_with_data_descriptor) {
    check_searing_spell_log(read_evtc(zip_entry(searing_spell_log(), true, true, "20261022-065900")));
}

CM_TEST(skillfx, evtc_reads_stored_zip_with_data_descriptor) {
    check_searing_spell_log(read_evtc(zip_entry(searing_spell_log(), false, true, "other-name.evtc")));
}

// Review I3: markers and effects are matched per player. Firebrand B's cast must not claim
// Firebrand A's effect.
CM_TEST(skillfx, markers_are_per_player) {
    constexpr uint64_t kOther = 0x7d1;
    std::vector<LogBuilder::Ev> ev;
    for (uint32_t id = 1; id <= 4; ++id) ev.push_back({0, id, 0x1000u + id, id, evtc::kIdToGuid});
    for (uint64_t t : {1000ull, 9000ull}) {
        ev.push_back({t, kOther, 0, 41258, evtc::kAnimationStart});
        ev.push_back({t + 400, kPlayer, 0, 1, evtc::kEffectAgent});
    }
    auto log = read_evtc(LogBuilder({{kPlayer, 62, "Musa"}, {kOther, 62, "Other"}}, {}, ev).d);
    CHECK(pair_effects({*log}, 62, {}).empty());
}

// A real (deflated) arcdps golem log: GW2_TEST_ARCDPS_LOG names the .zevtc. The expected
// values below are those of the owner's Standard Kitty Golem log of 2026-10-22 (build
// 20261021, a Firebrand, 38 effect GUIDs); the gate runner records the file's hash.
CM_TEST(skillfx, evtc_reads_real_zevtc) {
    const char* env = std::getenv("GW2_TEST_ARCDPS_LOG");
    if (::castlemist::test::gate_data_free() || !env || !*env)
        SKIP_NO_DATA("no arcdps log (set GW2_TEST_ARCDPS_LOG to a .zevtc)");
    const std::filesystem::path p = std::filesystem::path(std::u8string(env, env + std::strlen(env)));
    if (!std::filesystem::is_regular_file(p))
        ::castlemist::test::fail(__FILE__, __LINE__, std::string("GW2_TEST_ARCDPS_LOG is not a file: ") + env);
    std::ifstream f(p, std::ios::binary);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    std::optional<EvtcLog> log = read_evtc(bytes);
    CHECK(log.has_value());
    if (!log) return;
    CHECK_EQ(log->build, std::string("20261021"));
    bool firebrand = false;
    for (const EvtcAgent& a : log->agents) firebrand = firebrand || a.elite == 62;
    CHECK(firebrand);
    CHECK(effect_guids(*log).size() >= 30);  // 38 effect GUIDs (of 229 IDTOGUID entries; the rest are other content types)
}

namespace {
/// The GUID an IDTOGUID event with these src/dst words carries.
Guid guid_from(uint64_t src, uint64_t dst) {
    Guid g{};
    std::memcpy(g.data(), &src, 8);
    std::memcpy(g.data() + 8, &dst, 8);
    return g;
}
/// A Firebrand log: IDTOGUID for content ids 1..4 (src = id, dst = 0x1000 + id), then `events`.
EvtcLog firebrand_log(std::vector<LogBuilder::Ev> events) {
    std::vector<LogBuilder::Ev> all;
    for (uint32_t id = 1; id <= 4; ++id) all.push_back({0, id, 0x1000u + id, id, evtc::kIdToGuid});
    all.insert(all.end(), events.begin(), events.end());
    return *read_evtc(LogBuilder({{kPlayer, 62, "Musa"}}, {{41258, "Chapter 1: Searing Spell"}}, all).d);
}
LogBuilder::Ev cast(uint64_t t, uint32_t skill) { return {t, kPlayer, 0, skill, evtc::kAnimationStart}; }
LogBuilder::Ev buff(uint64_t t, uint32_t skill) { return {t, kPlayer, 0, skill, evtc::kBuffApply}; }
LogBuilder::Ev fx(uint64_t t, uint32_t id) { return {t, kPlayer, 0, id, evtc::kEffectAgent}; }
Guid G(uint32_t id) { return guid_from(id, 0x1000u + id); }
}  // namespace

CM_TEST(skillfx, pairs_cast_then_effect) {
    auto p = pair_effects({firebrand_log({cast(1000, 41258), fx(1400, 1), cast(9000, 41258), fx(9500, 1)})}, 62, {});
    CHECK_EQ(p.size(), size_t{1});
    if (p.size() == 1) {
        CHECK_EQ(p[0].skill_id, 41258u);
        CHECK(p[0].effect == G(1));
        CHECK_EQ(p[0].count, 2u);
        CHECK_EQ(p[0].skill_name, std::string("Chapter 1: Searing Spell"));
    }
}

// 2026-11-05: a spirit weapon's ground effect (src = the minion, whose events name the player's
// instid as master) pairs with the player's summon cast, with the logged scale and the origin in
// the caster's frame (facing +y: 500 inches ahead).
CM_TEST(skillfx, minion_ground_effect_pairs_with_scale_and_offset) {
    constexpr uint64_t kMinion = 0x13f8;
    std::vector<LogBuilder::Ev> ev;
    for (uint32_t id = 1; id <= 4; ++id) ev.push_back({0, id, 0x1000u + id, id, evtc::kIdToGuid});
    const uint32_t facing_y = 0x3f800000u;   // float 1.0
    ev.push_back({10, kPlayer, uint64_t(facing_y) << 32, 0, evtc::kFacing});
    ev.push_back({10, kPlayer, 0, 0, evtc::kPosition});
    for (uint64_t t : {1000ull, 9000ull}) {
        LogBuilder::Ev c{t, kPlayer, 0, 9182, evtc::kAnimationStart};
        c.src_instid = 23;
        ev.push_back(c);
        LogBuilder::Ev g{t + 900, kMinion, uint64_t(50) << 16, 2, evtc::kEffectGround};
        g.src_master = 23;
        g.shields = 2500;
        ev.push_back(g);
    }
    auto log = read_evtc(LogBuilder({{kPlayer, 62, "Musa"}}, {}, ev).d);
    auto p = pair_effects({*log}, 62, {});
    CHECK_EQ(p.size(), size_t{1});
    if (p.size() != 1) return;
    CHECK_EQ(p[0].skill_id, 9182u);
    CHECK(p[0].effect == G(2));
    CHECK_EQ(p[0].ground, 2u);
    CHECK(std::abs(p[0].scale - 2.5f) < 1e-4f);
    CHECK(std::abs(p[0].offset_forward - 500.f) < 1e-3f);
    CHECK(std::abs(p[0].offset_right) < 1e-3f);
}

// 2026-11-06: an agent effect logged with no source (src 0) on the player (dst) is the player's: Epilogue: Eternal
// Oasis's orb (golem log 2026-11-05 123816).
CM_TEST(skillfx, sourceless_agent_effect_on_player_pairs) {
    LogBuilder::Ev a{1400, 0, kPlayer, 1, evtc::kEffectAgent}, b{9500, 0, kPlayer, 1, evtc::kEffectAgent};
    auto p = pair_effects({firebrand_log({cast(1000, 42925), a, cast(9000, 42925), b})}, 62, {});
    CHECK_EQ(p.size(), size_t{1});
    if (p.size() == 1) {
        CHECK_EQ(p[0].skill_id, 42925u);
        CHECK(p[0].effect == G(1));
        CHECK_EQ(p[0].count, 2u);
    }
}

CM_TEST(skillfx, instant_skill_via_buff_marker) {
    // A mantra charge (buff 45447) during the axe auto chain, whose casts differ each time: the
    // buff accompanies the effect every time, each axe skill only once. The effect event is written
    // before the buff at the same millisecond: time decides, not file order.
    auto p = pair_effects({firebrand_log({cast(4000, 44602), fx(4470, 2), buff(4470, 45447), cast(8000, 45047),
                                          buff(8470, 45447), fx(8470, 2)})},
                          62, {45447});
    CHECK_EQ(p.size(), size_t{1});
    if (p.size() == 1) {
        CHECK_EQ(p[0].skill_id, 45447u);
        CHECK(p[0].effect == G(2));
        CHECK_EQ(p[0].count, 2u);
    }
}

// Igniting Burst (40635): its effect lands at the same millisecond as a buff it applies (43354),
// in every cast. Cast and buff tie, and the cast wins.
CM_TEST(skillfx, cast_beats_coinciding_buff) {
    auto p = pair_effects({firebrand_log({cast(15600, 40635), fx(16240, 1), buff(16240, 43354), cast(26300, 40635),
                                          fx(26750, 1), buff(26750, 43354)})},
                          62, {43354});
    CHECK_EQ(p.size(), size_t{1});
    if (p.size() == 1) {
        CHECK_EQ(p[0].skill_id, 40635u);
        CHECK_EQ(p[0].count, 2u);
    }
}

// Mantra of Flame: one buff marker, then two charges ~1.9 s apart, each playing the cone: two
// occurrences (only repeats closer than 500 ms collapse).
CM_TEST(skillfx, separate_uses_after_one_marker_count) {
    auto p = pair_effects({firebrand_log({buff(11730, 42348), fx(11740, 3), fx(13600, 3)})}, 62, {42348});
    CHECK_EQ(p.size(), size_t{1});
    if (p.size() == 1) {
        CHECK_EQ(p[0].skill_id, 42348u);
        CHECK_EQ(p[0].count, 2u);
    }
}

CM_TEST(skillfx, single_sighting_dropped_and_shared_kept) {
    auto p = pair_effects({firebrand_log({cast(1000, 42898), fx(1200, 4), cast(5000, 42925), fx(5200, 4),
                                          cast(9000, 42898), fx(9200, 4), cast(13000, 42925), fx(13200, 4),
                                          cast(17000, 41258), fx(17100, 3), fx(17150, 3),
                                          fx(30000, 3)})},   // effect 3 also plays with no cast: recurring, dropped
                          62, {});
    CHECK_EQ(p.size(), size_t{2});
    if (p.size() == 2) {
        CHECK_EQ(p[0].skill_id, 42898u);
        CHECK(p[0].effect == G(4));
        CHECK_EQ(p[1].skill_id, 42925u);
        CHECK(p[1].effect == G(4));
    }
}

// 2026-11-05: a utility cast once, whose effect plays only then: kept with count 1.
CM_TEST(skillfx, lone_cast_keeps_its_only_effect) {
    auto p = pair_effects({firebrand_log({cast(1000, 9253), fx(1300, 2), cast(9000, 41258), fx(9200, 1),
                                          cast(15000, 41258), fx(15200, 1)})},
                          62, {});
    CHECK_EQ(p.size(), size_t{2});
    bool lone = false;
    for (const Pairing& x : p) lone = lone || (x.skill_id == 9253u && x.effect == G(2) && x.count == 1u);
    CHECK(lone);
}

CM_TEST(skillfx, ei_guids_parse) {
    std::istringstream cs(
        "    public static readonly Guid FirebrandTomeOfJusticeOpen = new(\"D573910FDB59434ABF6E7433061995BD\");\n"
        "    // not a guid line\n");
    auto ei = read_ei_guids(cs);
    const Guid want{0xd5, 0x73, 0x91, 0x0f, 0xdb, 0x59, 0x43, 0x4a, 0xbf, 0x6e, 0x74, 0x33, 0x06, 0x19, 0x95, 0xbd};
    CHECK_EQ(ei.size(), size_t{1});
    CHECK(ei.count(want) && ei.at(want) == "FirebrandTomeOfJusticeOpen");
}

namespace {
Effect model_effect(uint32_t model, uint8_t tag) {
    Effect e;
    e.model = model;
    e.kind = 6;
    e.guid.fill(tag);
    return e;
}
nlohmann::json read_json(const std::filesystem::path& p) {
    std::ifstream f(p);
    return nlohmann::json::parse(f);
}
}  // namespace

CM_TEST(skillfx, export_layout_shared_and_failure) {
    SkillSet set;
    set.skill_namespace = "AAAAA.";
    SkillEntry a;
    a.id = 1;
    a.label = "Tome of Justice";
    a.links.effects = {model_effect(100, 1)};
    SkillEntry b;
    b.id = 2;
    b.label = "Chapter 1: Searing Spell";
    b.links.effects = {model_effect(100, 1), model_effect(200, 2)};
    set.skills = {a, b};
    set.unlinked = {model_effect(300, 3)};

    const std::filesystem::path out = std::filesystem::temp_directory_path() / "cm_test_skillfx_export";
    std::filesystem::remove_all(out);
    std::map<uint32_t, int> calls;
    // The exporter writes a world-model folder: <folder>/<model>.glb (+ materials.json, sidecar).
    ExportReport rep = export_skill_set(set, out, [&](uint32_t model, const std::filesystem::path& folder) {
        ++calls[model];
        if (model == 200) return std::string("bad model");
        std::filesystem::create_directories(folder);
        std::ofstream(folder / (std::to_string(model) + ".glb")) << "glb";
        return std::string();
    });
    CHECK_EQ(calls[100], 1);
    CHECK(std::filesystem::exists(out / "models" / "100" / "100.glb"));
    CHECK(std::filesystem::exists(out / "models" / "300" / "300.glb"));
    CHECK(std::filesystem::exists(out / "skill_set.json"));
    CHECK_EQ(rep.failed, size_t{1});
    CHECK_EQ(rep.skills, size_t{2});
    nlohmann::json sb = read_json(out / "skills" / "2-chapter-1-searing-spell" / "skill.json");
    CHECK_EQ(sb["effects"].size(), size_t{2});
    CHECK_EQ(sb["effects"][0]["folder"].get<std::string>(), std::string("models/100"));
    CHECK_EQ(sb["effects"][0]["glb"].get<std::string>(), std::string("models/100/100.glb"));
    CHECK_EQ(sb["effects"][1]["error"].get<std::string>(), std::string("bad model"));
    CHECK_EQ(sb["effects"][1]["folder"].get<std::string>(), std::string(""));
    CHECK(sb["effects"][0].contains("class"));   // the client class of the effect's kind
    nlohmann::json ul = read_json(out / "unlinked" / "unlinked.json");
    CHECK_EQ(ul["effects"][0]["folder"].get<std::string>(), std::string("models/300"));
    std::filesystem::remove_all(out);
}

CM_TEST(skillfx, labels_api_then_log_then_slot) {
    SkillSet set;
    SkillEntry tome, page, slot, bare;
    tome.id = 44364;
    page.id = 41258;
    slot.id = 41169;
    slot.bundle_item = 83470;
    slot.bundle_slot = 3;
    bare.id = 46331;
    bare.codename = "Bp5rI.yh6N3";
    set.skills = {tome, page, slot, bare};
    Pairing p;
    p.skill_id = 41258;
    p.skill_name = "Chapter 1: Searing Spell";
    p.count = 2;
    cntc::PackSet none;
    apply_pairings(set, {p}, {}, none, test_container, {{44364, "Tome of Justice"}}, {});
    CHECK_EQ(set.skills[0].label, std::string("Tome of Justice"));
    CHECK_EQ(set.skills[1].label, std::string("Chapter 1: Searing Spell"));
    CHECK_EQ(set.skills[2].label, std::string("83470 slot 4"));
    CHECK_EQ(set.skills[3].label, std::string("Bp5rI.yh6N3"));
}

CM_TEST(skillfx, pairing_moves_effect_out_of_unlinked) {
    cntc::PackSet s = make_set({
        {kSkillType, 41258, {{500, "Bp5rI.FkCbn"}}, {}, {}},
        {kEffectType, 6, {{100, "Bmt2N.6V01V"}}, {{48, 1764455}}, {}},
    });
    SkillSet set;
    SkillEntry e;
    e.id = 41258;
    set.skills = {e};
    set.unlinked = {read_effect(s, 0, obj(s, 1), test_container)};
    Pairing p;
    p.skill_id = 41258;
    p.effect = test_guid(1);
    p.count = 2;
    apply_pairings(set, {p}, effect_index(s), s, test_container, {}, {{test_guid(1), "SomeEIName"}});
    CHECK(set.unlinked.empty());
    CHECK_EQ(set.skills[0].links.effects.size(), size_t{1});
    if (!set.skills[0].links.effects.empty()) {
        const Effect& f = set.skills[0].links.effects[0];
        CHECK_EQ(f.model, 1764455u);
        CHECK_EQ(f.source, std::string("arcdps"));
        CHECK_EQ(f.count, 2u);
        CHECK_EQ(f.ei_name, std::string("SomeEIName"));
    }
}

// The Particle Browser's Effects tab: every type-183 object as a row.
CM_TEST(skillfx, effect_rows_read_kind_model_children) {
    cntc::PackSet s = make_set({
        {kSkillType, 44364, {{500, "Bp5rI.Bw99b"}}, {}, {}},
        {kEffectType, 1, {{100, "Bmt2N.ggggg"}}, {}, {{112, 2}, {120, 3}}},
        {kEffectType, 6, {{100, "Bmt2N.aaaaa"}}, {{48, 1000001}, {56, 900001}}, {}},
        {kEffectType, 2, {{100, "Bmt2N.ddddd"}}, {}, {}},
    });
    const std::vector<EffectRow> rows = effect_rows(s, test_container);
    CHECK_EQ(rows.size(), size_t{3});                 // the skill is not an effect
    if (rows.size() != 3) return;
    CHECK_EQ(rows[0].kind, 1u);
    CHECK_EQ(rows[0].children, 2u);
    CHECK_EQ(rows[0].codename, std::string("Bmt2N.ggggg"));
    CHECK_EQ(rows[1].model, 1000001u);
    CHECK_EQ(rows[1].sound, 900001u);
    CHECK_EQ(rows[1].children, 0u);
    CHECK(effect_class_of_kind(rows[2].kind) == EffectClass::Decal);
}

// ---- class FX (2026-11-04): assets, buff effects, profession sets, profession pairing and export

// A skill reaches a type-199 asset carrier (MODL + AMSP) whose effect comes along; a type-133 hop
// leads to a second carrier; facts (377) are not assets; a buff (77) brings its effect.
CM_TEST(skillfx, find_effects_lists_assets_and_buff_effects) {
    // 0 skill -> +100 asset 1, +200 hop 2, +300 fact 5, +400 buff 6
    // 1 type 199 (MODL 1000199, AMSP 900199) -> effect 3; 2 type 133 -> 4; 4 type 160 (MODL 1000160)
    // 5 fact with a MODL (ignored); 6 buff -> effect 7
    cntc::PackSet s = make_set({
        {kSkillType, 30377, {{500, "Lyg/J.aaaaa"}}, {}, {{100, 1}, {200, 2}, {300, 5}, {400, 6}}},
        {199, 5468080, {{500, "Lyg/J.GCMsn"}}, {{48, 1000199}, {56, 900199}}, {{112, 3}}},
        {133, 93, {}, {}, {{112, 4}}},
        {kEffectType, 6, {{100, "7qs8v.aaaaa"}}, {{48, 1000003}}, {}},
        {160, 532, {}, {{48, 1000160}}, {}},
        {kFactType, 1, {}, {{48, 1000377}}, {}},
        {kBuffType, 740, {}, {}, {{112, 7}}},
        {kEffectType, 6, {{100, "7qs8v.bbbbb"}}, {{48, 1000007}}, {}},
    });
    SkillLinks l = find_effects(s, 0, obj(s, 0), test_container);
    CHECK_EQ(l.assets.size(), size_t{2});
    if (l.assets.size() == 2) {
        CHECK_EQ(l.assets[0].type, 199u);
        CHECK_EQ(l.assets[0].model, 1000199u);
        CHECK_EQ(l.assets[0].sound, 900199u);
        CHECK_EQ(l.assets[0].codename, std::string("Lyg/J.GCMsn"));
        CHECK_EQ(l.assets[1].type, 160u);
        CHECK_EQ(l.assets[1].field, 200u);
    }
    CHECK_EQ(l.effects.size(), size_t{2});
    if (l.effects.size() == 2) {
        CHECK_EQ(l.effects[0].source, std::string("asset"));
        CHECK_EQ(l.effects[0].via, 5468080u);
        CHECK_EQ(l.effects[1].source, std::string("buff"));
        CHECK_EQ(l.effects[1].via, 740u);
        CHECK_EQ(l.effects[1].model, 1000007u);
    }
}

CM_TEST(skillfx, expand_effect_names_the_outer_group) {
    cntc::PackSet s = make_set({
        {kEffectType, 1, {{100, "AAAAA.outer"}}, {}, {{112, 1}, {120, 2}}},
        {kEffectType, 11, {{100, "AAAAA.inner"}}, {}, {{112, 2}}},
        {kEffectType, 6, {{100, "AAAAA.leaf1"}}, {{48, 1000001}}, {}},
    });
    std::vector<Effect> v = expand_effect(s, 0, obj(s, 0), test_container);
    CHECK_EQ(v.size(), size_t{1});
    if (v.size() == 1) {
        CHECK_EQ(v[0].codename, std::string("AAAAA.leaf1"));
        CHECK_EQ(v[0].group, std::string("AAAAA.outer"));
        CHECK(v[0].group_guid == test_guid(0));
    }
    CHECK_EQ(expand_effect(s, 0, obj(s, 2), test_container)[0].group, std::string(""));
}

CM_TEST(skillfx, owned_namespaces_by_share) {
    NamespaceLinks links;
    links["7qs8v."]["haniV."] = 30;
    links["7qs8v."]["Lyg/J."] = 3;
    links["shared"]["haniV."] = 1;
    links["shared"]["XXXXX."] = 9;
    links["other."]["XXXXX."] = 5;
    CHECK(owned_namespaces(links, {"haniV.", "Lyg/J."}) == std::vector<std::string>{"7qs8v."});
    CHECK(owned_namespaces(links, {"haniV."}, 0.05).size() == size_t{2});
}

// Two specs; the bin keeps owned-namespace roots no skill reached, expanded to leaves, and
// leaves out a compound's children when the compound is linked.
CM_TEST(skillfx, profession_set_and_bin) {
    // 0 core skill AAAAA.s0001 -> 4 (compound -> 5); 1 elite skill BBBBB.s0001 -> 6
    // 2 other profession's skill ZZZZZ.s0001 -> 8 (namespace YYYYY.)
    // 3 unlinked compound EEEEE.c0002 -> 7; 4 EEEEE.c0001; 5 leaf EEEEE.l0001; 6 EEEEE.l0002;
    // 7 leaf EEEEE.l0003; 8 YYYYY.l0004 (not owned); 9 EEEEE.l0005 (a lone root)
    cntc::PackSet s = make_set({
        {kSkillType, 9001, {{500, "AAAAA.s0001"}}, {}, {{184, 4}}},
        {kSkillType, 9101, {{500, "BBBBB.s0001"}}, {}, {{184, 6}}},
        {kSkillType, 9901, {{500, "ZZZZZ.s0001"}}, {}, {{184, 8}}},
        {kEffectType, 1, {{100, "EEEEE.c0002"}}, {}, {{112, 7}}},
        {kEffectType, 1, {{100, "EEEEE.c0001"}}, {}, {{112, 5}}},
        {kEffectType, 6, {{100, "EEEEE.l0001"}}, {{48, 1000005}}, {}},
        {kEffectType, 6, {{100, "EEEEE.l0002"}}, {{48, 1000006}}, {}},
        {kEffectType, 6, {{100, "EEEEE.l0003"}}, {{48, 1000007}}, {}},
        {kEffectType, 6, {{100, "YYYYY.l0004"}}, {{48, 1000008}}, {}},
        {kEffectType, 6, {{100, "EEEEE.l0005"}}, {{48, 1000009}}, {}},
    });
    ProfessionSet p = build_profession_set(s, "Guardian", {{0, "Core", false, {9001}}, {27, "Dragonhunter", true, {9101}}},
                                           test_container);
    CHECK_EQ(p.sets.size(), size_t{2});
    if (p.sets.size() == 2) {
        CHECK_EQ(p.sets[0].skill_namespace, std::string("AAAAA."));
        CHECK_EQ(p.sets[1].skill_namespace, std::string("BBBBB."));
        CHECK(p.sets[0].unlinked.empty());
    }
    CHECK(p.effect_namespaces == std::vector<std::string>{"EEEEE."});
    std::vector<std::string> bin;
    for (const Effect& f : p.unlinked) bin.push_back(f.codename + "/" + f.group);
    std::sort(bin.begin(), bin.end());
    CHECK(bin == (std::vector<std::string>{"EEEEE.l0003/EEEEE.c0002", "EEEEE.l0005/"}));
}

// Any player of the profession records; NPCs (elite 0xFFFFFFFF) don't.
CM_TEST(skillfx, profession_pairing_any_spec_players_only) {
    constexpr uint64_t kCore = 0x7d2, kNpc = 0x7d3;
    std::vector<LogBuilder::Ev> ev;
    for (uint32_t id = 1; id <= 3; ++id) ev.push_back({0, id, 0x1000u + id, id, evtc::kIdToGuid});
    std::vector<LogBuilder::Ev> timed;
    for (uint64_t t : {1000ull, 9000ull}) {
        timed.push_back({t, kPlayer, 0, 30229, evtc::kAnimationStart});
        timed.push_back({t + 100, kCore, 0, 9093, evtc::kAnimationStart});
        timed.push_back({t + 200, kNpc, 0, 777, evtc::kAnimationStart});
        timed.push_back({t + 300, kPlayer, 0, 1, evtc::kEffectAgent});
        timed.push_back({t + 500, kCore, 0, 2, evtc::kEffectAgent});
        timed.push_back({t + 600, kNpc, 0, 3, evtc::kEffectAgent});
    }
    ev.insert(ev.end(), timed.begin(), timed.end());
    auto log = read_evtc(LogBuilder({{kPlayer, 27, "Musa"}, {kCore, 0, "Core"}, {kNpc, 0xFFFFFFFFu, "Golem"}}, {}, ev).d);
    auto p = pair_effects_for_profession({*log}, 1, {});
    std::vector<uint32_t> skills;
    for (const Pairing& x : p) skills.push_back(x.skill_id);
    CHECK(skills == (std::vector<uint32_t>{9093, 30229}));
}

CM_TEST(skillfx, export_profession_layout) {
    ProfessionSet p;
    p.name = "Guardian";
    p.effect_namespaces = {"7qs8v."};
    p.specs = {{0, "Core", false, {}}, {27, "Dragonhunter", true, {}}};
    SkillSet core, dh;
    core.skill_namespace = "haniV.";
    dh.skill_namespace = "Lyg/J.";
    SkillEntry a;
    a.id = 9093;
    a.label = "Bane Signet";
    Effect f = model_effect(100, 1);
    f.sound = 900001;
    a.links.effects = {f};
    SkillEntry b;
    b.id = 30377;
    b.label = "Fragments of Faith";
    b.links.assets = {Asset{928, 199, 5468080, "Lyg/J.GCMsn", 200, 900001}};
    core.skills = {a};
    dh.skills = {b};
    p.sets = {core, dh};
    p.unlinked = {model_effect(300, 3)};

    const std::filesystem::path out = std::filesystem::temp_directory_path() / "cm_test_skillfx_profession";
    std::filesystem::remove_all(out);
    std::map<uint32_t, int> sound_calls;
    auto models = [](uint32_t m, const std::filesystem::path& folder) {
        std::filesystem::create_directories(folder);
        std::ofstream(folder / (std::to_string(m) + ".glb")) << "glb";
        return std::string();
    };
    auto sounds = [&](uint32_t id, const std::filesystem::path& folder) {
        ++sound_calls[id];
        std::filesystem::create_directories(folder);
        return std::string();
    };
    std::map<uint32_t, nlohmann::json> api{{30377, {{"slot", "Utility"}, {"type", "Utility"}}}};
    ExportReport rep = export_profession(p, out, models, sounds, api);
    CHECK_EQ(rep.skills, size_t{2});
    CHECK_EQ(rep.models, size_t{3});
    CHECK_EQ(rep.sounds, size_t{1});
    CHECK_EQ(sound_calls[900001], 1);
    nlohmann::json pj = read_json(out / "profession.json");
    CHECK_EQ(pj["specs"].size(), size_t{2});
    CHECK_EQ(pj["specs"][1]["skills"][0]["folder"].get<std::string>(),
             std::string("dragonhunter/skills/30377-fragments-of-faith"));
    nlohmann::json sb = read_json(out / "dragonhunter" / "skills" / "30377-fragments-of-faith" / "skill.json");
    CHECK_EQ(sb["assets"][0]["glb"].get<std::string>(), std::string("models/200/200.glb"));
    CHECK_EQ(sb["assets"][0]["sound_folder"].get<std::string>(), std::string("sounds/900001"));
    CHECK_EQ(sb["api"]["slot"].get<std::string>(), std::string("Utility"));
    nlohmann::json sa = read_json(out / "core" / "skills" / "9093-bane-signet" / "skill.json");
    CHECK_EQ(sa["effects"][0]["sound_folder"].get<std::string>(), std::string("sounds/900001"));
    CHECK(!sa.contains("api"));
    CHECK(std::filesystem::exists(out / "unlinked" / "unlinked.json"));
    std::filesystem::remove_all(out);
}

// A logged compound id pairs its leaves, and they leave the profession's bin.
CM_TEST(skillfx, profession_pairing_expands_compound_and_empties_bin) {
    cntc::PackSet s = make_set({
        {kSkillType, 9001, {{500, "AAAAA.s0001"}}, {}, {}},
        {kEffectType, 1, {{100, "EEEEE.c0001"}}, {}, {{112, 2}}},
        {kEffectType, 6, {{100, "EEEEE.l0001"}}, {{48, 1000002}}, {}},
    });
    ProfessionSet p;
    p.specs = {{0, "Core", false, {9001}}};
    p.sets.push_back(build_skill_set(s, {9001}, test_container));
    p.sets[0].unlinked.clear();
    p.unlinked = expand_effect(s, 0, obj(s, 1), test_container);
    CHECK_EQ(p.unlinked.size(), size_t{1});
    Pairing pr;
    pr.skill_id = 9001;
    pr.effect = test_guid(1);
    pr.count = 3;
    apply_pairings(p, {pr}, effect_index(s), s, test_container, {}, {});
    CHECK(p.unlinked.empty());
    CHECK_EQ(p.sets[0].skills[0].links.effects.size(), size_t{1});
    if (!p.sets[0].skills[0].links.effects.empty()) {
        CHECK_EQ(p.sets[0].skills[0].links.effects[0].codename, std::string("EEEEE.l0001"));
        CHECK_EQ(p.sets[0].skills[0].links.effects[0].source, std::string("arcdps"));
        CHECK_EQ(p.sets[0].skills[0].links.effects[0].group, std::string("EEEEE.c0001"));
    }
}

// ---- G1-T1 (2026-12-04): native-first export, pairings off / validate / apply ----
namespace {
/// Skill 41258 links effect 2 natively, skill 40635 effect 3; effect 4 is in the dat, linked by no skill.
std::vector<TObj> native_objs() {
    return {
        {kSkillType, 41258, {{500, "AAAAA.s0001"}}, {}, {{112, 2}}},
        {kSkillType, 40635, {{500, "AAAAA.s0002"}}, {}, {{112, 3}}},
        {kEffectType, 6, {{100, "EEEEE.e0002"}}, {{48, 1000002}}, {}},
        {kEffectType, 6, {{100, "EEEEE.e0003"}}, {{48, 1000003}}, {}},
        {kEffectType, 6, {{100, "EEEEE.e0004"}}, {{48, 1000004}}, {}},
    };
}
cntc::PackSet native_pack() { return make_set(native_objs()); }
Pairing pairing(uint32_t skill, const Guid& g, uint32_t count = 2) {
    Pairing p;
    p.skill_id = skill;
    p.effect = g;
    p.count = count;
    return p;
}
Guid absent_guid() {
    Guid g{};
    g.fill(0xEE);
    return g;
}
/// validate_pairings' row for the one pairing `p` against native_pack()'s set.
nlohmann::json classify_one(const Pairing& p) {
    const cntc::PackSet s = native_pack();
    const SkillSet set = build_skill_set(s, {41258, 40635}, test_container);
    PairingsInput in;
    in.pairs = {p};
    const nlohmann::json r = validate_pairings({&set}, in, effect_index(s), s, test_container, {});
    return r["pairings"].size() == 1 ? r["pairings"][0] : nlohmann::json();
}
/// An export of `set` (models as stub .glb files) into a fresh `out`.
void export_stub(const SkillSet& set, const std::filesystem::path& out) {
    std::filesystem::remove_all(out);
    export_skill_set(set, out, [](uint32_t model, const std::filesystem::path& folder) {
        std::filesystem::create_directories(folder);
        std::ofstream(folder / (std::to_string(model) + ".glb")) << "glb";
        return std::string();
    });
}
/// Every file under `dir` (relative path, forward slashes) -> its bytes.
std::map<std::string, std::string> tree(const std::filesystem::path& dir) {
    std::map<std::string, std::string> t;
    for (const auto& f : std::filesystem::recursive_directory_iterator(dir))
        if (f.is_regular_file()) {
            std::ifstream in(f.path(), std::ios::binary);
            t[std::filesystem::relative(f.path(), dir).generic_string()] =
                std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        }
    return t;
}
/// An IDTOGUID event mapping `content_id` to native_pack()'s object `index`.
LogBuilder::Ev guid_event(uint32_t content_id, size_t index) {
    const Guid g = test_guid(index);
    uint64_t lo = 0, hi = 0;
    std::memcpy(&lo, g.data(), 8);
    std::memcpy(&hi, g.data() + 8, 8);
    return {0, lo, hi, content_id, evtc::kIdToGuid};
}
}  // namespace

CM_TEST(skillfx, pairings_validate_agrees) {
    const nlohmann::json r = classify_one(pairing(41258, test_guid(2)));
    CHECK_EQ(r.value("class", std::string()), std::string("agrees"));
    CHECK(r.value("in_dat", false));
    CHECK(r["native_skills"].empty());
}

CM_TEST(skillfx, pairings_validate_conflicts) {
    const nlohmann::json r = classify_one(pairing(41258, test_guid(3)));
    CHECK_EQ(r.value("class", std::string()), std::string("conflicts"));
    CHECK_EQ(r["native_skills"].size(), size_t{1});
    if (r["native_skills"].size() == 1) CHECK_EQ(r["native_skills"][0].get<uint32_t>(), 40635u);
}

CM_TEST(skillfx, pairings_validate_log_only) {
    const nlohmann::json in_dat = classify_one(pairing(41258, test_guid(4)));
    CHECK_EQ(in_dat.value("class", std::string()), std::string("log-only"));
    CHECK(in_dat.value("in_dat", false));
    CHECK_EQ(in_dat.value("codename", std::string()), std::string("EEEEE.e0004"));
    const nlohmann::json absent = classify_one(pairing(41258, absent_guid()));
    CHECK_EQ(absent.value("class", std::string()), std::string("log-only"));
    CHECK(!absent.value("in_dat", true));
}

CM_TEST(skillfx, pairings_validate_summary_and_missing) {
    const cntc::PackSet s = native_pack();
    const SkillSet set = build_skill_set(s, {41258, 40635}, test_container);
    PairingsInput in;
    in.pairs = {pairing(41258, test_guid(2)), pairing(41258, test_guid(3)), pairing(41258, test_guid(4)),
                pairing(41258, absent_guid())};
    Guid seen_only{};
    seen_only.fill(0xDD);  // a GUID the logs saw that nothing paired, also absent from the dat
    in.log_effects = {test_guid(2), seen_only};
    const nlohmann::json r = validate_pairings({&set}, in, effect_index(s), s, test_container, {});
    const nlohmann::json& sm = r["summary"];
    CHECK_EQ(sm["agrees"].get<size_t>(), size_t{1});
    CHECK_EQ(sm["conflicts"].get<size_t>(), size_t{1});
    CHECK_EQ(sm["log_only"].get<size_t>(), size_t{2});
    CHECK_EQ(sm["native_links"].get<size_t>(), size_t{2});           // 41258-e2, 40635-e3
    CHECK_EQ(sm["native_links_confirmed"].get<size_t>(), size_t{1});  // 41258-e2
    CHECK(std::abs(sm["confirmed_share"].get<double>() - 0.5) < 1e-9);
    CHECK_EQ(sm["native_links_of_logged_skills"].get<size_t>(), size_t{1});
    CHECK(std::abs(sm["confirmed_share_of_logged_skills"].get<double>() - 1.0) < 1e-9);
    CHECK_EQ(sm["missing_from_dat"].get<size_t>(), size_t{2});
    CHECK_EQ(r["missing_from_dat"][0]["guid"].get<std::string>(), guid_hex(seen_only));  // sorted by GUID
    CHECK_EQ(r["missing_from_dat"][1]["guid"].get<std::string>(), guid_hex(absent_guid()));
    CHECK_EQ(r["missing_from_dat"][1]["paired_skills"][0].get<uint32_t>(), 41258u);
    // No native links at all: shares are 0, not NaN.
    const SkillSet empty;
    const nlohmann::json z = validate_pairings({&empty}, in, effect_index(s), s, test_container, {});
    CHECK_EQ(z["summary"]["confirmed_share"].get<double>(), 0.0);
}

// Off (and validate) with pairings and log names in hand export exactly what a run without logs does.
CM_TEST(skillfx, pairings_off_and_validate_export_equals_no_log_export) {
    const cntc::PackSet s = native_pack();
    const auto index = effect_index(s);
    PairingsInput logs;
    logs.pairs = {pairing(41258, test_guid(4)), pairing(41258, test_guid(2), 7)};
    logs.pairs[1].ground = 7;  // would set count and ground on the native effect if applied
    logs.pairs[1].scale = 2.f;
    logs.log_names = {{41258, "Chapter 1: Searing Spell"}, {40635, "Chapter 3: Heated Rebuke"}};
    logs.log_effects = {test_guid(2), test_guid(4)};
    const std::filesystem::path base = std::filesystem::temp_directory_path() / "cm_test_skillfx_pairings_off";
    auto run = [&](PairingsMode mode, const PairingsInput& in, const std::string& name) {
        SkillSet set = build_skill_set(s, {41258, 40635}, test_container);
        const nlohmann::json rep = resolve_pairings(set, mode, in, index, s, test_container, {}, {});
        CHECK_EQ(rep.is_null(), mode != PairingsMode::Validate);
        export_stub(set, base / name);
        return tree(base / name);
    };
    const auto none = run(PairingsMode::Off, {}, "none");
    const auto off = run(PairingsMode::Off, logs, "off");
    const auto validate = run(PairingsMode::Validate, logs, "validate");
    const auto apply = run(PairingsMode::Apply, logs, "apply");
    CHECK(!none.empty());
    CHECK(off == none);
    CHECK(validate == none);
    CHECK(apply != none);  // the same input does change an applied export
    const nlohmann::json sk = read_json(base / "none" / "skills" / "41258-aaaaa-s0001" / "skill.json");
    CHECK_EQ(sk["effects"].size(), size_t{1});
    if (sk["effects"].size() == 1) {
        CHECK_EQ(sk["effects"][0]["source"].get<std::string>(), std::string("content"));
        CHECK(sk["effects"][0]["provenance"] == nlohmann::json::array({"native"}));
    }
    std::filesystem::remove_all(base);
}

// A stored evtc-pairs table applies exactly as the logs it came from (provenance aside).
CM_TEST(skillfx, pairings_file_apply_equals_logs_apply) {
    const cntc::PackSet s = native_pack();
    const auto index = effect_index(s);
    // Content id 1 -> e2 (native to 41258), 2 -> e4 (in no skill): both follow each 41258 cast.
    const EvtcLog log = *read_evtc(LogBuilder({{kPlayer, 62, "Musa"}}, {{41258, "Chapter 1: Searing Spell"}},
                                              {guid_event(1, 2), guid_event(2, 4), cast(1000, 41258), fx(1300, 1),
                                               fx(1400, 2), cast(9000, 41258), fx(9300, 1), fx(9500, 2)})
                                       .d);
    PairingsInput from_logs;
    from_logs.pairs = pair_effects({log}, 62, {41258, 40635});
    CHECK_EQ(from_logs.pairs.size(), size_t{2});
    from_logs.log_names = {{41258, "Chapter 1: Searing Spell"}};

    // The table as evtc-pairs prints it, through text.
    nlohmann::json table{{"ok", true}, {"pairs", nlohmann::json::array()}, {"log_names", {{"41258", "Chapter 1: Searing Spell"}}}};
    for (const Pairing& p : from_logs.pairs) table["pairs"].push_back(pairing_to_json(p));
    const PairingsInput from_file = pairings_from_json(nlohmann::json::parse(table.dump(2)));
    CHECK_EQ(from_file.origin, std::string(kProvenancePairingsFile));
    CHECK_EQ(from_file.pairs.size(), from_logs.pairs.size());

    const std::filesystem::path base = std::filesystem::temp_directory_path() / "cm_test_skillfx_pairings_file";
    auto run = [&](const PairingsInput& in, const std::string& name) {
        SkillSet set = build_skill_set(s, {41258, 40635}, test_container);
        resolve_pairings(set, PairingsMode::Apply, in, index, s, test_container, {}, {});
        export_stub(set, base / name);
        auto t = tree(base / name);
        for (auto& [path, bytes] : t)  // the provenance tag is the one intended difference
            for (size_t at; (at = bytes.find("\"pairings-file\"")) != std::string::npos;) bytes.replace(at, 15, "\"arcdps\"");
        return t;
    };
    CHECK(run(from_logs, "logs") == run(from_file, "file"));
    const nlohmann::json sk = read_json(base / "file" / "skills" / "41258-chapter-1-searing-spell" / "skill.json");
    CHECK_EQ(sk["effects"].size(), size_t{2});
    if (sk["effects"].size() == 2) {
        CHECK(sk["effects"][0]["provenance"] == nlohmann::json::array({"native", "pairings-file"}));
        CHECK_EQ(sk["effects"][0]["count"].get<uint32_t>(), 2u);
        CHECK_EQ(sk["effects"][1]["source"].get<std::string>(), std::string("arcdps"));
        CHECK(sk["effects"][1]["provenance"] == nlohmann::json::array({"pairings-file"}));
    }
    CHECK(read_json(base / "file" / "unlinked" / "unlinked.json")["effects"].empty());
    std::filesystem::remove_all(base);
}

CM_TEST(skillfx, pairings_file_round_trip_and_errors) {
    Pairing p = pairing(41258, test_guid(2), 7);  // R3: on_other + ground uses fit in count
    p.skill_name = "Chapter 1: Searing Spell";
    p.on_other = 3;
    p.ground = 4;
    p.scale = 0.3f;
    p.duration_ms = 4000;
    p.offset_right = 1.1f, p.offset_forward = 500.25f, p.offset_up = -0.7f;
    const PairingsInput in = pairings_from_json(nlohmann::json::parse(nlohmann::json::array({pairing_to_json(p)}).dump()));
    CHECK_EQ(in.pairs.size(), size_t{1});
    if (in.pairs.size() == 1) {
        const Pairing& q = in.pairs[0];
        CHECK(q.effect == p.effect);
        CHECK_EQ(q.skill_name, p.skill_name);
        CHECK_EQ(q.count, 7u);
        CHECK_EQ(q.on_other, 3u);
        CHECK_EQ(q.ground, 4u);
        CHECK(q.scale == p.scale && q.offset_forward == p.offset_forward && q.offset_up == p.offset_up);
        CHECK_EQ(q.duration_ms, 4000u);
    }
    bool threw = false;
    try {  // an evtc-pairs table from before G1-T1 has no guid
        pairings_from_json(nlohmann::json::parse(R"({"ok":true,"pairs":[{"skill":41258,"name":"x","count":2}]})"));
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw);
    CHECK(!parse_guid_hex("xyz").has_value());
    CHECK(parse_guid_hex(guid_hex(test_guid(3))) == std::optional<Guid>(test_guid(3)));
    threw = false;
    try {
        parse_pairings_mode("true");  // a bare --pairings
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    CHECK(threw);
    CHECK(parse_pairings_mode("validate") == PairingsMode::Validate);
}

// T07-F11: the report replaces a stale one whole, and leaves no temp file behind.
CM_TEST(skillfx, pairings_report_written_atomically) {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "cm_test_skillfx_report";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::filesystem::path p = dir / "pairings_report.json";
    std::ofstream(p) << "{\"stale\": true, \"padding\": \"" << std::string(4096, 'x') << "\"}";
    write_json_atomic(p, nlohmann::json{{"schema", 1}});
    CHECK(read_json(p) == (nlohmann::json{{"schema", 1}}));
    write_json_atomic(p, nlohmann::json{{"schema", 2}});  // and again over its own output
    CHECK(read_json(p) == (nlohmann::json{{"schema", 2}}));
    size_t files = 0;
    for (const auto& f : std::filesystem::directory_iterator(dir)) {
        (void)f;
        ++files;
    }
    CHECK_EQ(files, size_t{1});
    CHECK(!std::filesystem::exists(dir / "pairings_report.json.tmp"));
    std::filesystem::remove_all(dir);
}

// ---- R1 review (2026-12-04): compound overlap, scope, concurrent reports, strict tables, observed GUIDs ----
namespace {
/// Skill 41258 links compound X = {I = {L, M}} (I nested in X), skill 40635 links compound Y = {L, N}:
/// the two compounds share leaf L.
cntc::PackSet shared_leaf_pack() {
    return make_set({
        {kSkillType, 41258, {{500, "AAAAA.s0001"}}, {}, {{112, 2}}},        // 0
        {kSkillType, 40635, {{500, "AAAAA.s0002"}}, {}, {{112, 3}}},        // 1
        {kEffectType, 1, {{100, "EEEEE.x0001"}}, {}, {{112, 4}}},           // 2 X = {I}
        {kEffectType, 1, {{100, "EEEEE.y0001"}}, {}, {{112, 5}, {120, 7}}}, // 3 Y = {L, N}
        {kEffectType, 11, {{100, "EEEEE.i0001"}}, {}, {{112, 5}, {120, 6}}},// 4 I = {L, M}
        {kEffectType, 6, {{100, "EEEEE.l0001"}}, {{48, 1000005}}, {}},     // 5 L
        {kEffectType, 6, {{100, "EEEEE.m0001"}}, {{48, 1000006}}, {}},     // 6 M
        {kEffectType, 6, {{100, "EEEEE.n0001"}}, {{48, 1000007}}, {}},     // 7 N
    });
}
nlohmann::json validate_shared_leaf(const std::vector<Pairing>& pairs) {
    const cntc::PackSet s = shared_leaf_pack();
    const SkillSet set = build_skill_set(s, {41258, 40635}, test_container);
    PairingsInput in;
    in.pairs = pairs;
    return validate_pairings({&set}, in, effect_index(s), s, test_container, {}, nullptr);
}
}  // namespace

// R1: a compound that shares a leaf with another skill's compound is that skill's, not a false agreement.
CM_TEST(skillfx, pairings_validate_compounds_sharing_a_leaf) {
    // The log pairs Y with 41258; natively Y is 40635's. The old leaf rule said "agrees" and confirmed L.
    const nlohmann::json y = validate_shared_leaf({pairing(41258, test_guid(3))});
    CHECK_EQ(y["pairings"][0]["class"].get<std::string>(), std::string("conflicts"));
    CHECK(y["pairings"][0]["native_skills"] == nlohmann::json::array({40635}));
    CHECK_EQ(y["summary"]["native_links_confirmed"].get<size_t>(), size_t{0});
    CHECK_EQ(y["summary"]["native_links"].get<size_t>(), size_t{4});  // 41258: L, M; 40635: L, N
    // X itself agrees, and confirms both its leaves.
    const nlohmann::json x = validate_shared_leaf({pairing(41258, test_guid(2))});
    CHECK_EQ(x["pairings"][0]["class"].get<std::string>(), std::string("agrees"));
    CHECK_EQ(x["summary"]["native_links_confirmed"].get<size_t>(), size_t{2});
    // The nested compound I = {L, M}: 41258 links every leaf of it (through X), 40635 only L.
    const nlohmann::json i = validate_shared_leaf({pairing(41258, test_guid(4)), pairing(40635, test_guid(4))});
    CHECK_EQ(i["pairings"][0]["class"].get<std::string>(), std::string("agrees"));
    CHECK_EQ(i["pairings"][1]["class"].get<std::string>(), std::string("conflicts"));
    CHECK(i["pairings"][1]["native_skills"] == nlohmann::json::array({41258}));
    CHECK_EQ(i["summary"]["native_links_confirmed"].get<size_t>(), size_t{2});  // 41258-L, 41258-M
    // The shared leaf itself is both skills'.
    const nlohmann::json l = validate_shared_leaf({pairing(40635, test_guid(5))});
    CHECK_EQ(l["pairings"][0]["class"].get<std::string>(), std::string("agrees"));
    CHECK_EQ(l["summary"]["native_links_confirmed"].get<size_t>(), size_t{1});  // 40635-L
}

// R1: a compound whose leaves are a subset of another skill's compound stays its direct owner's.
CM_TEST(skillfx, pairings_validate_subset_compound_keeps_its_owner) {
    // 41258 links X = {L, M, N}; 40635 links Y = {L, M}. The log pairs Y with 41258.
    const cntc::PackSet s = make_set({
        {kSkillType, 41258, {{500, "AAAAA.s0001"}}, {}, {{112, 2}}},
        {kSkillType, 40635, {{500, "AAAAA.s0002"}}, {}, {{112, 3}}},
        {kEffectType, 1, {{100, "EEEEE.x0001"}}, {}, {{112, 4}, {120, 5}, {128, 6}}},  // X = {L, M, N}
        {kEffectType, 1, {{100, "EEEEE.y0001"}}, {}, {{112, 4}, {120, 5}}},            // Y = {L, M}
        {kEffectType, 6, {{100, "EEEEE.l0001"}}, {{48, 1000004}}, {}},
        {kEffectType, 6, {{100, "EEEEE.m0001"}}, {{48, 1000005}}, {}},
        {kEffectType, 6, {{100, "EEEEE.n0001"}}, {{48, 1000006}}, {}},
    });
    const SkillSet set = build_skill_set(s, {41258, 40635}, test_container);
    PairingsInput in;
    in.pairs = {pairing(41258, test_guid(3))};
    const nlohmann::json r = validate_pairings({&set}, in, effect_index(s), s, test_container, {});
    CHECK_EQ(r["pairings"][0]["class"].get<std::string>(), std::string("conflicts"));
    CHECK(r["pairings"][0]["native_skills"] == nlohmann::json::array({40635}));
    CHECK_EQ(r["summary"]["native_links_confirmed"].get<size_t>(), size_t{0});
    CHECK_EQ(r["summary"]["native_links"].get<size_t>(), size_t{5});  // 41258: L, M, N; 40635: L, M
}

// R1: a native owner outside the requested seed is out-of-scope, not log-only; coverage stays the export's.
CM_TEST(skillfx, pairings_validate_owner_outside_the_seed) {
    const cntc::PackSet s = make_set({
        {kSkillType, 41258, {{500, "AAAAA.s0001"}}, {}, {{112, 3}}},
        {kSkillType, 40635, {{500, "AAAAA.s0002"}}, {}, {}},
        {kSkillType, 50000, {{500, "BBBBB.s0001"}}, {}, {{112, 4}}},  // another namespace: not in the export
        {kEffectType, 6, {{100, "EEEEE.e0003"}}, {{48, 1000003}}, {}},
        {kEffectType, 6, {{100, "EEEEE.e0004"}}, {{48, 1000004}}, {}},
        {kEffectType, 6, {{100, "EEEEE.e0005"}}, {{48, 1000005}}, {}},  // linked by no skill
    });
    const SkillSet set = build_skill_set(s, {41258}, test_container);
    CHECK_EQ(set.skills.size(), size_t{2});  // 41258 and 40635 only
    const NativeOwners owners = native_owners(s, test_container);
    CHECK(owners.at(test_guid(4)) == std::set<uint32_t>{50000});
    PairingsInput in;
    in.pairs = {pairing(41258, test_guid(4)), pairing(41258, test_guid(5)), pairing(50000, test_guid(4))};
    const nlohmann::json r = validate_pairings({&set}, in, effect_index(s), s, test_container, {}, &owners);
    CHECK_EQ(r["schema"].get<int>(), 2);
    CHECK_EQ(r["pairings"][0]["class"].get<std::string>(), std::string("out-of-scope"));
    CHECK(r["pairings"][0]["native_skills"] == nlohmann::json::array({50000}));
    CHECK(r["pairings"][0]["out_of_scope_skills"] == nlohmann::json::array({50000}));
    CHECK_EQ(r["pairings"][1]["class"].get<std::string>(), std::string("log-only"));
    CHECK_EQ(r["pairings"][2]["class"].get<std::string>(), std::string("agrees"));  // its own skill, outside the set
    CHECK(!r["pairings"][2]["in_set"].get<bool>());
    const nlohmann::json& sm = r["summary"];
    CHECK_EQ(sm["out_of_scope"].get<size_t>(), size_t{1});
    CHECK_EQ(sm["log_only"].get<size_t>(), size_t{1});
    CHECK_EQ(sm["agrees"].get<size_t>(), size_t{1});
    CHECK_EQ(sm["native_links"].get<size_t>(), size_t{1});  // the export's own: 41258-e3
    CHECK_EQ(sm["native_links_confirmed"].get<size_t>(), size_t{0});
    CHECK_EQ(sm["scope"]["owners"].get<std::string>(), std::string("dat"));
    CHECK_EQ(sm["scope"]["export_skills"].get<size_t>(), size_t{2});
    CHECK(r["warnings"].empty());
    // Without the dat's owners the report says its scope is the export.
    const nlohmann::json e = validate_pairings({&set}, in, effect_index(s), s, test_container, {});
    CHECK_EQ(e["summary"]["scope"]["owners"].get<std::string>(), std::string("export"));
    CHECK_EQ(e["warnings"].size(), size_t{1});
}

// ---- R3 review (2026-12-04): ownership from each skill's effect-graph walk, never from leaf sets ----
namespace {
/// validate_pairings over `pairs` for seeds {41258, 40635}, with the export's owners only (dat = false)
/// or with the whole dat's native_owners (dat = true).
nlohmann::json validate_owned(const cntc::PackSet& s, const std::vector<Pairing>& pairs, bool dat) {
    const SkillSet set = build_skill_set(s, {41258, 40635}, test_container);
    const NativeOwners owners = native_owners(s, test_container);
    PairingsInput in;
    in.pairs = pairs;
    return validate_pairings({&set}, in, effect_index(s), s, test_container, {}, dat ? &owners : nullptr);
}
std::string class_of(const nlohmann::json& r, size_t i) {
    return i < r["pairings"].size() ? r["pairings"][i].value("class", std::string()) : std::string();
}
}  // namespace

// A compound I = {L, M} that no skill references, while 41258 links L and M on their own: I is log-only.
CM_TEST(skillfx, ownership_unreferenced_compound_is_log_only) {
    const cntc::PackSet s = make_set({
        {kSkillType, 41258, {{500, "AAAAA.s0001"}}, {}, {{112, 3}, {120, 4}}},  // 0 A: L, M
        {kSkillType, 40635, {{500, "AAAAA.s0002"}}, {}, {}},                    // 1 B
        {kEffectType, 1, {{100, "EEEEE.i0001"}}, {}, {{112, 3}, {120, 4}}},     // 2 I = {L, M}, unreferenced
        {kEffectType, 6, {{100, "EEEEE.l0001"}}, {{48, 1000003}}, {}},         // 3 L
        {kEffectType, 6, {{100, "EEEEE.m0001"}}, {{48, 1000004}}, {}},         // 4 M
    });
    const NativeOwners owners = native_owners(s, test_container);
    CHECK(owners.count(test_guid(2)) == 0);
    CHECK(owners.at(test_guid(3)) == std::set<uint32_t>{41258});
    for (bool dat : {false, true}) {
        const nlohmann::json r = validate_owned(s, {pairing(41258, test_guid(2)), pairing(41258, test_guid(3))}, dat);
        CHECK_EQ(class_of(r, 0), std::string("log-only"));
        CHECK(r["pairings"][0]["native_skills"].empty());
        CHECK_EQ(class_of(r, 1), std::string("agrees"));
        CHECK_EQ(r["summary"]["native_links_confirmed"].get<size_t>(), size_t{1});  // 41258-L only, not M
    }
}

// A compound I nested in X, reached only by 40635; 41258 owns I's leaves through its own direct links.
CM_TEST(skillfx, ownership_nested_compound_is_its_reachers) {
    const cntc::PackSet s = make_set({
        {kSkillType, 41258, {{500, "AAAAA.s0001"}}, {}, {{112, 4}, {120, 5}}},  // 0 A: L, M
        {kSkillType, 40635, {{500, "AAAAA.s0002"}}, {}, {{112, 2}}},            // 1 B: X
        {kEffectType, 1, {{100, "EEEEE.x0001"}}, {}, {{112, 3}}},               // 2 X = {I}
        {kEffectType, 11, {{100, "EEEEE.i0001"}}, {}, {{112, 4}, {120, 5}}},    // 3 I = {L, M}
        {kEffectType, 6, {{100, "EEEEE.l0001"}}, {{48, 1000004}}, {}},         // 4 L
        {kEffectType, 6, {{100, "EEEEE.m0001"}}, {{48, 1000005}}, {}},         // 5 M
    });
    const NativeOwners owners = native_owners(s, test_container);
    CHECK(owners.at(test_guid(2)) == std::set<uint32_t>{40635});
    CHECK(owners.at(test_guid(3)) == std::set<uint32_t>{40635});
    CHECK(owners.at(test_guid(4)) == (std::set<uint32_t>{40635, 41258}));
    for (bool dat : {false, true}) {
        const nlohmann::json a = validate_owned(s, {pairing(41258, test_guid(3))}, dat);
        CHECK_EQ(class_of(a, 0), std::string("conflicts"));
        CHECK(a["pairings"][0]["native_skills"] == nlohmann::json::array({40635}));
        CHECK_EQ(a["summary"]["native_links_confirmed"].get<size_t>(), size_t{0});
        const nlohmann::json b = validate_owned(s, {pairing(40635, test_guid(3))}, dat);
        CHECK_EQ(class_of(b, 0), std::string("agrees"));
        CHECK_EQ(b["summary"]["native_links_confirmed"].get<size_t>(), size_t{2});  // 40635-L, 40635-M
    }
}

// 40635 links X = {I} and I itself, in either field order; 41258 links I's leaf L. The X expansion marking
// I seen must not hide 40635's direct I, nor the direct I hide X.
CM_TEST(skillfx, ownership_survives_the_seen_set) {
    for (bool x_first : {true, false}) {
        const std::vector<std::pair<uint32_t, size_t>> b_refs =
            x_first ? std::vector<std::pair<uint32_t, size_t>>{{112, 2}, {120, 3}}
                    : std::vector<std::pair<uint32_t, size_t>>{{112, 3}, {120, 2}};
        const cntc::PackSet s = make_set({
            {kSkillType, 41258, {{500, "AAAAA.s0001"}}, {}, {{112, 4}}},  // 0 A: L
            {kSkillType, 40635, {{500, "AAAAA.s0002"}}, {}, b_refs},      // 1 B: X and I
            {kEffectType, 1, {{100, "EEEEE.x0001"}}, {}, {{112, 3}}},     // 2 X = {I}
            {kEffectType, 1, {{100, "EEEEE.i0001"}}, {}, {{112, 4}}},     // 3 I = {L}
            {kEffectType, 6, {{100, "EEEEE.l0001"}}, {{48, 1000004}}, {}},  // 4 L
        });
        const NativeOwners owners = native_owners(s, test_container);
        CHECK(owners.at(test_guid(2)) == std::set<uint32_t>{40635});
        CHECK(owners.at(test_guid(3)) == std::set<uint32_t>{40635});
        for (bool dat : {false, true}) {
            const nlohmann::json r = validate_owned(
                s, {pairing(41258, test_guid(3)), pairing(41258, test_guid(2)), pairing(40635, test_guid(3))}, dat);
            CHECK_EQ(class_of(r, 0), std::string("conflicts"));  // A/I: B links I, A only its leaf
            CHECK(r["pairings"][0]["native_skills"] == nlohmann::json::array({40635}));
            CHECK_EQ(class_of(r, 1), std::string("conflicts"));  // A/X
            CHECK_EQ(class_of(r, 2), std::string("agrees"));     // B/I
        }
    }
}

// R1: concurrent writers of one report each publish a whole payload through their own temp file; a
// reader never sees a partial file; others' temp files are left alone.
CM_TEST(skillfx, pairings_report_concurrent_writers) {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "cm_test_skillfx_report_concurrent";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::filesystem::path p = dir / "pairings_report.json";
    // Planted temp-like files of someone else: a writer must neither reuse nor remove them.
    const std::vector<std::filesystem::path> foreign = {dir / "pairings_report.json.tmp",
                                                        dir / "pairings_report.json.1-0-0000000000000000.tmp"};
    for (const auto& f : foreign) std::ofstream(f) << "foreign";
    constexpr int kWriters = 4, kWrites = 25;
    constexpr size_t kPad = 64 * 1024;
    auto payload = [&](int w, int i) {
        return nlohmann::json{{"schema", 2}, {"writer", w}, {"seq", i}, {"pad", std::string(kPad + static_cast<size_t>(w), static_cast<char>('a' + w))}};
    };
    std::atomic<int> failures{0}, partial{0}, reads{0}, open_failures{0};
    std::atomic<bool> done{false};
    std::thread reader([&] {
        while (!done.load()) {
            std::ifstream in(p, std::ios::binary);
            if (!in) {
                ++open_failures;
                continue;
            }
            const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            in.close();
            ++reads;
            try {
                const nlohmann::json j = nlohmann::json::parse(text);
                const int w = j.at("writer").get<int>();
                if (j.at("pad").get<std::string>().size() != kPad + static_cast<size_t>(w)) ++partial;
            } catch (...) {
                ++partial;
            }
        }
    });
    std::vector<std::thread> writers;
    for (int w = 0; w < kWriters; ++w)
        writers.emplace_back([&, w] {
            for (int i = 0; i < kWrites; ++i) {
                try {
                    write_json_atomic(p, payload(w, i));
                } catch (const std::exception&) {
                    ++failures;
                }
            }
        });
    for (std::thread& t : writers) t.join();
    done = true;
    reader.join();
    std::printf("    concurrent report: %d reads, %d transient open failures, %d partial\n", reads.load(),
                open_failures.load(), partial.load());
    CHECK_EQ(failures.load(), 0);
    CHECK_EQ(partial.load(), 0);
    CHECK(reads.load() > 0);
    const nlohmann::json last = read_json(p);  // whole, and one writer's last payload
    CHECK_EQ(last["seq"].get<int>(), kWrites - 1);
    std::set<std::string> left;
    for (const auto& f : std::filesystem::directory_iterator(dir)) left.insert(f.path().filename().string());
    CHECK(left == (std::set<std::string>{"pairings_report.json", "pairings_report.json.tmp",
                                          "pairings_report.json.1-0-0000000000000000.tmp"}));
    for (const auto& f : foreign) {
        std::ifstream in(f);
        std::string t;
        in >> t;
        CHECK_EQ(t, std::string("foreign"));
    }
    std::filesystem::remove_all(dir);
}

// R1: every stored value is checked before conversion; a bad one is an error, never narrowed.
// ---- R3 review (2026-12-04): temp cleanup when a handle without delete sharing locks a file. std::ifstream's
// CRT open shares read and write but not delete, so on Windows it blocks a rename as a reader would. ----
#ifdef _WIN32
namespace {
std::filesystem::path fresh_dir(const char* name) {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / name;
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    return dir;
}
// Any staging file: the shared writer's `<name>.tmp-<pid>-<seq>-<n>` or its short `.<hex>.tmp` (C2 item 3).
std::vector<std::filesystem::path> temps_in(const std::filesystem::path& dir) {
    std::vector<std::filesystem::path> v;
    for (const auto& f : std::filesystem::directory_iterator(dir))
        if (f.path().filename().string().find(".tmp") != std::string::npos) v.push_back(f.path());
    return v;
}
// Fails the shared writer's steps in @p steps (and Cleanup when @p cleanup) while it lives.
struct FailSteps {
    FailSteps(std::initializer_list<castlemist::core::AtomicStep> steps) {
        std::vector<castlemist::core::AtomicStep> v(steps);
        castlemist::core::set_write_atomic_fault_hook([v](castlemist::core::AtomicStep s, const std::string&) -> unsigned long {
            return std::find(v.begin(), v.end(), s) != v.end() ? 29ul /* ERROR_WRITE_FAULT */ : 0;
        });
    }
    ~FailSteps() { castlemist::core::set_write_atomic_fault_hook(nullptr); }
};
double ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}
std::string error_of_write(const std::filesystem::path& p, const nlohmann::json& j, const detail::AtomicWriteOptions& o) {
    try {
        detail::write_json_atomic(p, j, o);
    } catch (const std::runtime_error& ex) {
        return ex.what();
    }
    return "";
}
}  // namespace

CM_TEST(skillfx, atomic_write_locked_target) {
    using namespace std::chrono_literals;
    const std::filesystem::path dir = fresh_dir("cm_test_skillfx_locked_target");
    const std::filesystem::path p = dir / "pairings_report.json";
    write_json_atomic(p, nlohmann::json{{"v", 1}});
    {  // a reader that lets go within the budget: the replace waits for it
        auto reader = std::make_unique<std::ifstream>(p, std::ios::binary);
        CHECK(reader->is_open());
        std::thread release([&] {
            std::this_thread::sleep_for(300ms);
            reader.reset();
        });
        const auto t0 = std::chrono::steady_clock::now();
        write_json_atomic(p, nlohmann::json{{"v", 2}});
        const double waited = ms_since(t0);
        release.join();
        CHECK(waited >= 200.0);
        CHECK(read_json(p) == (nlohmann::json{{"v", 2}}));
    }
    {  // a reader that holds on past the budget: the replace fails, our temp file goes, the target stays
        std::ifstream reader(p, std::ios::binary);
        detail::AtomicWriteOptions o;
        o.replace_budget = 150ms;
        o.cleanup_budget = 150ms;
        const std::string msg = error_of_write(p, nlohmann::json{{"v", 3}}, o);
        CHECK(msg.find("cannot replace") != std::string::npos);
        CHECK(msg.find("left behind") == std::string::npos);
    }
    CHECK(read_json(p) == (nlohmann::json{{"v", 2}}));
    CHECK(temps_in(dir).empty());
    // A read-only target is a permanent access denied: refused at once, not after the 5 s contention budget.
    std::filesystem::permissions(p, std::filesystem::perms::owner_write | std::filesystem::perms::group_write |
                                        std::filesystem::perms::others_write,
                                 std::filesystem::perm_options::remove);
    const auto t0 = std::chrono::steady_clock::now();
    const std::string msg = error_of_write(p, nlohmann::json{{"v", 4}}, {});
    const double took = ms_since(t0);
    if (took >= 1000.0) std::fprintf(stderr, "  read-only target took %.0f ms\n", took);
    CHECK(took < 1000.0);
    CHECK(msg.find("read-only") != std::string::npos);
    CHECK(temps_in(dir).empty());
    std::filesystem::permissions(p, std::filesystem::perms::owner_write, std::filesystem::perm_options::add);
    CHECK(read_json(p) == (nlohmann::json{{"v", 2}}));
    std::filesystem::remove_all(dir);
}

// R6 SFX1: cntc-dump's writer. Every pack is published atomically and checked, the manifest last; a
// pack that cannot be published fails the dump and leaves no manifest (the previous one is gone too), so
// --packs-dir refuses the folder instead of pairing a manifest with stale pack bytes.
CM_TEST(skillfx, cntc_dump_checks_every_pack_and_publishes_manifest_last) {
    using namespace std::chrono_literals;
    const std::filesystem::path dir = fresh_dir("cm_test_skillfx_cntc_dump");
    auto bytes_of = [](const std::string& s) { return std::vector<uint8_t>(s.begin(), s.end()); };
    auto read_bytes = [](const std::filesystem::path& p) {
        std::ifstream in(p, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };
    auto source = [&](std::vector<CntcDumpPack> packs) {
        auto at = std::make_shared<size_t>(0);
        return [packs, at](CntcDumpPack& p) {
            if (*at >= packs.size()) return false;
            p = packs[(*at)++];
            return true;
        };
    };
    const std::filesystem::path mpath = dir / "cntc_manifest.json";
    // A clean dump: each pack, then the manifest that lists them (an empty slot included).
    const nlohmann::json first = write_cntc_dump(
        dir, source({{1, 100, bytes_of("AAAA")}, {2, 102, bytes_of("BBBB")}, {3, 0, {}}}));
    CHECK(read_bytes(dir / "cntc_1.bin") == "AAAA");
    CHECK(read_bytes(dir / "cntc_2.bin") == "BBBB");
    CHECK(std::filesystem::is_regular_file(dir / "cntc_3.bin"));
    CHECK_EQ(std::filesystem::file_size(dir / "cntc_3.bin"), uintmax_t{0});
    CHECK(read_json(mpath) == first);
    CHECK_EQ(first["packs"].size(), size_t{3});
    CHECK_EQ(first["packs"][1]["fileId"].get<uint32_t>(), 102u);
    CHECK_EQ(first["packs"][1]["bytes"].get<size_t>(), size_t{4});
    CHECK(temps_in(dir).empty());

    detail::AtomicWriteOptions o;
    o.replace_budget = 150ms;
    o.cleanup_budget = 150ms;
    auto error_of_dump = [&](std::vector<CntcDumpPack> packs) {
        try {
            detail::write_cntc_dump(dir, source(std::move(packs)), o);
        } catch (const std::runtime_error& ex) {
            return std::string(ex.what());
        }
        return std::string();
    };
    // A reader holds cntc_2.bin (no delete sharing) while a same-length changed pack is dumped: the dump
    // fails naming it, the old bytes stay, and no manifest describes the mix.
    {
        std::ifstream reader(dir / "cntc_2.bin", std::ios::binary);
        CHECK(reader.is_open());
        const std::string msg = error_of_dump({{1, 100, bytes_of("aaaa")}, {2, 102, bytes_of("CCCC")}});
        CHECK(msg.find("cntc_2.bin") != std::string::npos);
    }
    CHECK(read_bytes(dir / "cntc_2.bin") == "BBBB");
    CHECK_FALSE(std::filesystem::exists(mpath));
    CHECK(temps_in(dir).empty());
    // A pack destination that is a directory: refused at once, still no manifest.
    std::filesystem::remove(dir / "cntc_3.bin");
    std::filesystem::create_directories(dir / "cntc_3.bin");
    CHECK(error_of_dump({{3, 0, {}}}).find("cntc_3.bin") != std::string::npos);
    CHECK_FALSE(std::filesystem::exists(mpath));
    // A manifest path that is not a regular file is not removed or replaced.
    std::filesystem::remove(dir / "cntc_3.bin");
    std::filesystem::create_directories(mpath);
    CHECK(error_of_dump({{1, 100, bytes_of("AAAA")}}).find("cntc_manifest.json") != std::string::npos);
    CHECK(std::filesystem::is_directory(mpath));
    std::filesystem::remove(mpath);
    // Once the cause is gone, the next dump publishes a complete generation.
    const nlohmann::json again = write_cntc_dump(dir, source({{1, 100, bytes_of("AAAA")}, {2, 102, bytes_of("CCCC")}}));
    CHECK(read_bytes(dir / "cntc_2.bin") == "CCCC");
    CHECK(read_json(mpath) == again);
    CHECK(temps_in(dir).empty());
    std::filesystem::remove_all(dir);
}

// C2 item 3: the staging file is held exclusively from creation to rename, so no other handle can lock it
// (the R3 case this test used to stage). A replace and a cleanup that both fail still name the file left.
CM_TEST(skillfx, atomic_write_locked_staging_file) {
    using castlemist::core::AtomicStep;
    const std::filesystem::path dir = fresh_dir("cm_test_skillfx_locked_staging");
    const std::filesystem::path p = dir / "pairings_report.json";
    std::filesystem::path staged;
    {  // nothing else opens the staged file
        detail::AtomicWriteOptions o;
        bool opened = true;
        o.staged = [&](const std::filesystem::path& t) {
            staged = t;
            std::ifstream other(t, std::ios::binary);
            opened = other.is_open();
        };
        CHECK(error_of_write(p, nlohmann::json{{"v", 1}}, o).empty());
        CHECK_FALSE(opened);
        CHECK(!std::filesystem::exists(staged));
        CHECK(read_json(p) == (nlohmann::json{{"v", 1}}));
    }
    {  // the replace and the cleanup both fail: the error names the file left behind, the target stays
        detail::AtomicWriteOptions o;
        o.staged = [&](const std::filesystem::path& t) { staged = t; };
        std::string msg;
        {
            FailSteps f{AtomicStep::Replace, AtomicStep::Cleanup};
            msg = error_of_write(p, nlohmann::json{{"v", 2}}, o);
        }
        CHECK(msg.find("cannot replace") != std::string::npos);
        CHECK(msg.find("left behind") != std::string::npos);
        CHECK(msg.find(staged.filename().string()) != std::string::npos);
        CHECK(std::filesystem::exists(staged));
        std::filesystem::remove(staged);
    }
    {  // the replace fails alone: the staged file goes, nothing is left to name
        std::string msg;
        {
            FailSteps f{AtomicStep::Replace};
            msg = error_of_write(p, nlohmann::json{{"v", 3}}, {});
        }
        CHECK(msg.find("cannot replace") != std::string::npos);
        CHECK(msg.find("left behind") == std::string::npos);
    }
    CHECK(read_json(p) == (nlohmann::json{{"v", 1}}));
    CHECK(temps_in(dir).empty());
    std::filesystem::remove_all(dir);
}

// R5: a target whose permissions forbid replacing it (Everyone denied DELETE on the file and FILE_DELETE_CHILD
// on its directory) is refused at once, naming the permissions, not after the 5 s contention budget.
CM_TEST(skillfx, atomic_write_acl_denied_target) {
    const std::filesystem::path dir = fresh_dir("cm_test_skillfx_acl_target");
    const std::filesystem::path p = dir / "pairings_report.json";
    write_json_atomic(p, nlohmann::json{{"v", 1}});
    auto icacls = [](const std::filesystem::path& f, const char* args) {
        const std::string cmd = "icacls \"" + f.string() + "\" " + args + " >nul 2>&1";
        return std::system(cmd.c_str());
    };
    // The deny entries come off however the test leaves (a failed CHECK throws), so the folder stays removable.
    struct Undeny {
        std::function<int(const std::filesystem::path&, const char*)> run;
        std::filesystem::path dir, file;
        bool active = true;
        ~Undeny() {
            if (!active) return;
            run(file, "/remove:d *S-1-1-0");
            run(dir, "/remove:d *S-1-1-0");
        }
    } undeny{icacls, dir, p};
    CHECK_EQ(icacls(dir, "/deny *S-1-1-0:(DC)"), 0);
    CHECK_EQ(icacls(p, "/deny *S-1-1-0:(DE)"), 0);
    const auto t0 = std::chrono::steady_clock::now();
    const std::string msg = error_of_write(p, nlohmann::json{{"v", 2}}, {});
    const double took = ms_since(t0);
    undeny.active = false;
    CHECK_EQ(icacls(p, "/remove:d *S-1-1-0"), 0);
    CHECK_EQ(icacls(dir, "/remove:d *S-1-1-0"), 0);
    if (took >= 1000.0) std::fprintf(stderr, "  ACL-denied target took %.0f ms: %s\n", took, msg.c_str());
    CHECK(took < 1000.0);
    CHECK(msg.find("cannot replace") != std::string::npos);
    CHECK(msg.find("permissions") != std::string::npos);
    CHECK(temps_in(dir).empty());
    CHECK(read_json(p) == (nlohmann::json{{"v", 1}}));
    std::filesystem::remove_all(dir);
}

// R5: a non-standard exception from the staging step still reports a temp file it cannot remove (the original
// nested inside), and propagates unchanged once the temp file is gone.
CM_TEST(skillfx, atomic_write_nonstandard_exception_reports_temp) {
    using castlemist::core::AtomicStep;
    const std::filesystem::path dir = fresh_dir("cm_test_skillfx_nonstandard");
    const std::filesystem::path p = dir / "pairings_report.json";
    std::filesystem::path staged;
    detail::AtomicWriteOptions o;
    o.staged = [&](const std::filesystem::path& t) {
        staged = t;
        throw 42;
    };
    std::string msg;
    int nested = 0;
    {
        FailSteps f{AtomicStep::Cleanup};  // the temp file cannot be removed: it is reported
        try {
            detail::write_json_atomic(p, nlohmann::json{{"v", 1}}, o);
        } catch (const std::runtime_error& ex) {
            msg = ex.what();
            try {
                std::rethrow_if_nested(ex);
            } catch (int v) {
                nested = v;
            }
        }
    }
    CHECK(msg.find("non-standard") != std::string::npos);
    CHECK(msg.find("left behind") != std::string::npos);
    CHECK(msg.find(staged.filename().string()) != std::string::npos);
    CHECK_EQ(nested, 42);
    std::filesystem::remove(staged);
    o.staged = [&](const std::filesystem::path& t) {
        staged = t;
        throw 7;
    };
    int got = 0;
    try {
        detail::write_json_atomic(p, nlohmann::json{{"v", 2}}, o);
    } catch (int v) {
        got = v;
    }
    CHECK_EQ(got, 7);
    CHECK(!std::filesystem::exists(staged));
    CHECK(!std::filesystem::exists(p));
    CHECK(temps_in(dir).empty());
    std::filesystem::remove_all(dir);
}
#endif

CM_TEST(skillfx, pairings_file_rejects_malformed_values) {
    const std::string g = guid_hex(test_guid(2));
    auto table = [&](const std::string& pair) {
        return R"({"ok":true,"pairs":[)" + pair + R"(]})";
    };
    auto row = [&](const std::string& extra) { return R"({"skill":41258,"guid":")" + g + R"(","count":2)" + extra + "}"; };
    auto error_of = [](const nlohmann::json& j) -> std::string {
        try {
            pairings_from_json(j);
        } catch (const std::runtime_error& ex) {
            return ex.what();
        }
        return "";
    };
    auto error_text = [&](const std::string& text) { return error_of(nlohmann::json::parse(text)); };
    auto has = [](const std::string& msg, const char* part) { return msg.find(part) != std::string::npos; };
    const std::string ground_ok = R"("uses":1,"scale":1.0,"duration_ms":0)";
    const std::vector<std::pair<std::string, const char*>> bad = {
        {table(R"({"skill":4294967297,"guid":")" + g + R"(","count":2})"), "out of range"},  // not skill 1
        {table(R"({"skill":-1,"guid":")" + g + R"(","count":2})"), "must not be negative"},
        {table(R"({"skill":1.5,"guid":")" + g + R"(","count":2})"), "must be an integer"},
        {table(R"({"skill":"41258","guid":")" + g + R"(","count":2})"), "must be an integer"},
        {table(R"({"skill":41258,"guid":")" + g + R"(","count":-3})"), "must not be negative"},
        {table(R"({"skill":41258,"guid":")" + g + R"(","count":0})"), "at least 1"},
        {table(R"({"skill":41258,"guid":")" + g + R"("})"), "has no \"count\""},
        {table(row(R"(,"on_other":-1)")), "must not be negative"},
        {table(row(R"(,"on_other":3)")), "exceeds"},
        {table(row(R"(,"on_other":18446744073709551615)")), "out of range"},
        {table(row(R"(,"name":7)")), "\"name\" must be a string"},
        {table(R"({"skill":41258,"guid":"xyz","count":2})"), "bad guid"},
        {table(row(R"(,"ground":"yes")")), "must be an object"},
        {table(row(R"(,"ground":{)" + ground_ok + R"(})")), "has no \"offset\""},
        {table(row(R"(,"ground":{)" + ground_ok + R"(,"offset":[1,2]})")), "\"offset\" must be"},
        {table(row(R"(,"ground":{)" + ground_ok + R"(,"offset":{"x":1}})")), "\"offset\" must be"},
        {table(row(R"(,"ground":{)" + ground_ok + R"(,"offset":["a",0,0]})")), "must be a number"},
        {table(row(R"(,"ground":{)" + ground_ok + R"(,"offset":[0,1e39,0]})")), "finite"},  // inf as a float
        {table(row(R"(,"ground":{"uses":0,"scale":1,"duration_ms":0,"offset":[0,0,0]})")), "must be 1..count"},
        {table(row(R"(,"ground":{"uses":3,"scale":1,"duration_ms":0,"offset":[0,0,0]})")), "must be 1..count"},
        {table(row(R"(,"ground":{"uses":1,"scale":1,"duration_ms":-5,"offset":[0,0,0]})")), "must not be negative"},
        // R3: one use is on another agent or on the ground, not both (count 3 cannot hold 3 + 3).
        {table(R"({"skill":41258,"guid":")" + g + R"(","count":3,"on_other":3,"ground":{"uses":3,"scale":1,"duration_ms":0,"offset":[0,0,0]}})"),
         "exceed \"count\""},
        {table(row(R"(,"on_other":1,"ground":{"uses":2,"scale":1,"duration_ms":0,"offset":[0,0,0]})")), "exceed \"count\""},
        // 2^31 + 2^31 wraps to 0 in 32 bits.
        {table(R"({"skill":41258,"guid":")" + g + R"(","count":4294967295,"on_other":2147483648,"ground":{"uses":2147483648,"scale":1,"duration_ms":0,"offset":[0,0,0]}})"),
         "exceed \"count\""},
        // R3: a complete observed set must hold every paired GUID.
        {R"({"pairs":[)" + row("") + R"(],"observed_effects":[]})", "is not in \"observed_effects\""},
        {R"({"pairs":[)" + row("") + R"(],"observed_effects":[")" + guid_hex(test_guid(3)) + R"("]})", "is not in \"observed_effects\""},
        {R"({"pairs":[],"log_names":{"12abc":"x"}})", "not a decimal skill id"},
        {R"({"pairs":[],"log_names":{"-1":"x"}})", "not a decimal skill id"},
        {R"({"pairs":[],"log_names":{" 12":"x"}})", "not a decimal skill id"},
        {R"({"pairs":[],"log_names":{"4294967296":"x"}})", "out of range"},
        {R"({"pairs":[],"log_names":{"12":5}})", "must be a string"},
        {R"({"pairs":[],"log_names":[]})", "must be an object"},
        {R"({"pairs":[],"observed_effects":["zz"]})", "bad guid"},
        {R"({"pairs":[],"observed_effects":{}})", "must be an array"},
        {R"([7])", "must be an object"},
    };
    for (const auto& [text, part] : bad) {
        const std::string msg = error_text(text);
        if (!has(msg, part)) std::fprintf(stderr, "  table %s\n    error '%s', expected '%s'\n", text.c_str(), msg.c_str(), part);
        CHECK(has(msg, part));
        CHECK(has(msg, "pairings file"));
    }
    // Non-finite values only exist in memory (JSON text has no NaN; dump() writes null).
    for (double v : {std::nan(""), std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()}) {
        nlohmann::json j = nlohmann::json::parse(table(row(R"(,"ground":{)" + ground_ok + R"(,"offset":[0,0,0]})")));
        nlohmann::json k = j;
        j["pairs"][0]["ground"]["offset"][1] = v;
        k["pairs"][0]["ground"]["scale"] = v;
        CHECK(has(error_of(j), "finite"));
        CHECK(has(error_of(k), "finite"));
    }
    // The edges of the valid range are kept exactly: on_other alone, ground uses alone, and the two summing
    // to count (R3: each row is consistent; the old fixture's on_other = uses = count was a contradiction).
    const PairingsInput ok = pairings_from_json(nlohmann::json::parse(
        R"({"pairs":[{"skill":4294967295,"guid":")" + g + R"(","count":4294967295,"on_other":4294967295},)"
        R"({"skill":4294967295,"guid":")" + g +
        R"(","count":4294967295,"on_other":0,"ground":{"uses":4294967295,"scale":0.5,"duration_ms":4294967295,"offset":[-1.5,0,3.4e38]}},)"
        R"({"skill":1,"guid":")" + g +
        R"(","count":4294967295,"on_other":2147483648,"ground":{"uses":2147483647,"scale":1,"duration_ms":0,"offset":[0,0,0]}}],)"
        R"("log_names":{"4294967295":"max","007":"padded"}})"));
    CHECK_EQ(ok.pairs.size(), size_t{3});
    if (ok.pairs.size() == 3) {
        CHECK_EQ(ok.pairs[0].skill_id, 4294967295u);
        CHECK_EQ(ok.pairs[0].on_other, 4294967295u);
        CHECK_EQ(ok.pairs[0].ground, 0u);
        CHECK_EQ(ok.pairs[1].on_other, 0u);
        CHECK_EQ(ok.pairs[1].ground, 4294967295u);
        CHECK(ok.pairs[1].offset_right == -1.5f);
        CHECK_EQ(ok.pairs[2].on_other, 2147483648u);
        CHECK_EQ(ok.pairs[2].ground, 2147483647u);
    }
    CHECK_EQ(ok.log_names.at(4294967295u), std::string("max"));
    CHECK_EQ(ok.log_names.at(7u), std::string("padded"));
    CHECK(!ok.log_effects_complete);  // no observed_effects
    // A complete observed set that holds the paired GUID (and more) is accepted.
    const PairingsInput complete = pairings_from_json(nlohmann::json::parse(
        R"({"pairs":[)" + row("") + R"(],"observed_effects":[")" + g + R"(",")" + guid_hex(test_guid(3)) + R"("]})"));
    CHECK(complete.log_effects_complete);
    CHECK_EQ(complete.log_effects.size(), size_t{2});
}

// R1: majority tests in 64 bits (2 * uses no longer wraps for counts near 2^32).
CM_TEST(skillfx, apply_majorities_do_not_overflow) {
    const cntc::PackSet s = native_pack();
    SkillSet set = build_skill_set(s, {41258, 40635}, test_container);
    Pairing p = pairing(41258, test_guid(4), 0xFFFFFFFFu);
    p.on_other = 0x80000000u;  // 2 * on_other wrapped to 0 in 32 bits: "not on the target"
    p.ground = 0x80000001u;    // 2 * ground wrapped to 2: "not mostly ground"
    p.scale = 2.f;
    apply_pairings(set, {p}, effect_index(s), s, test_container, {}, {});
    const auto& fx = set.skills[1].links.effects;  // 41258 (ordered by id: 40635, 41258)
    CHECK_EQ(set.skills[1].id, 41258u);
    CHECK_EQ(fx.size(), size_t{2});
    if (fx.size() == 2) {
        CHECK(fx[1].on_target);
        CHECK_EQ(fx[1].ground, 0x80000001u);
        CHECK(fx[1].scale == 2.f);
    }
}

// R1: a stored table keeps the logs' observed GUID set, so validate from the table reports what validate
// from the raw logs does; a pairs-only table says its coverage is incomplete. The table this writes is
// also what the skillfx_cli_* tests feed gw2dat_cli (tests/CMakeLists.txt).
CM_TEST(skillfx, pairings_table_round_trips_observed_effects) {
    const cntc::PackSet s = native_pack();
    const auto index = effect_index(s);
    const SkillSet set = build_skill_set(s, {41258, 40635}, test_container);
    Guid absent{};
    absent.fill(0xEE);
    uint64_t lo = 0, hi = 0;
    std::memcpy(&lo, absent.data(), 8);
    std::memcpy(&hi, absent.data() + 8, 8);
    // Content 1 -> e2 and 2 -> e4 follow each 41258 cast; 3 -> e3 and 9 -> a GUID the dat lacks are seen, never paired.
    const EvtcLog log = *read_evtc(LogBuilder({{kPlayer, 62, "Musa"}}, {{41258, "Chapter 1: Searing Spell"}},
                                              {guid_event(1, 2), guid_event(2, 4), guid_event(3, 3), {0, lo, hi, 9, evtc::kIdToGuid},
                                               cast(1000, 41258), fx(1300, 1), fx(1400, 2), cast(9000, 41258),
                                               fx(9300, 1), fx(9500, 2)})
                                       .d);
    PairingsInput from_logs;
    from_logs.pairs = pair_effects({log}, 62, {41258, 40635});
    for (const auto& [id, gd] : effect_guids(log)) from_logs.log_effects.insert(gd);
    from_logs.log_names = {{41258, "Chapter 1: Searing Spell"}, {99999, "not in the set"}};
    CHECK_EQ(from_logs.pairs.size(), size_t{2});
    CHECK_EQ(from_logs.log_effects.size(), size_t{4});

    const nlohmann::json table = pairings_table(from_logs, {&set}, index, s, test_container, {});
    CHECK_EQ(table["observed_effects"].size(), size_t{4});
    CHECK(table["log_names"] == (nlohmann::json{{"41258", "Chapter 1: Searing Spell"}}));  // the set's skills only
    CHECK_EQ(table["pairs"][0]["codename"].get<std::string>(), std::string("EEEEE.e0002"));
#ifdef CM_SKILLFX_CLI_TABLE
    const std::filesystem::path file = std::filesystem::path(CM_SKILLFX_CLI_TABLE);
#else
    const std::filesystem::path file = std::filesystem::temp_directory_path() / "cm_skillfx_cli" / "table.json";
#endif
    write_json_atomic(file, table);
    const PairingsInput from_file = read_pairings_file(file);
    CHECK(from_file.log_effects_complete);
    CHECK(from_file.log_effects == from_logs.log_effects);
    CHECK_EQ(from_file.origin, std::string(kProvenancePairingsFile));

    const nlohmann::json r_logs = validate_pairings({&set}, from_logs, index, s, test_container, {});
    const nlohmann::json r_file = validate_pairings({&set}, from_file, index, s, test_container, {});
    CHECK(r_logs["missing_from_dat"] == r_file["missing_from_dat"]);
    CHECK(r_logs["unpaired_log_effects"] == r_file["unpaired_log_effects"]);
    CHECK(r_logs["pairings"] == r_file["pairings"]);
    CHECK(r_logs["summary"] == r_file["summary"]);
    CHECK_EQ(r_file["unpaired_log_effects"].size(), size_t{2});  // e3 and the absent GUID
    CHECK_EQ(r_file["missing_from_dat"].size(), size_t{1});
    if (r_file["missing_from_dat"].size() == 1) {
        CHECK_EQ(r_file["missing_from_dat"][0]["guid"].get<std::string>(), guid_hex(absent));
        CHECK(r_file["missing_from_dat"][0]["paired_skills"].empty());
    }
    CHECK(r_file["summary"]["log_effects_complete"].get<bool>());

    // An older, pairs-only table: the unpaired GUID is not knowable, and the report says so.
    nlohmann::json old = table;
    old.erase("observed_effects");
    const PairingsInput legacy = pairings_from_json(old);
    CHECK(!legacy.log_effects_complete);
    const nlohmann::json r_old = validate_pairings({&set}, legacy, index, s, test_container, {});
    CHECK(!r_old["summary"]["log_effects_complete"].get<bool>());
    CHECK(r_old["missing_from_dat"].empty());
    bool warned = false;
    for (const auto& w : r_old["warnings"]) warned = warned || w.get<std::string>().find("incomplete coverage") != std::string::npos;
    CHECK(warned);
    CHECK(!pairings_from_json(nlohmann::json::array()).log_effects_complete);  // a bare array of pairs

    // UTF-16 (a PowerShell > redirect) is refused with the hint.
    const std::filesystem::path u16 = file.parent_path() / "table_utf16.json";
    std::ofstream(u16, std::ios::binary) << "\xFF\xFE{\0}\0";
    bool hinted = false;
    try {
        read_pairings_file(u16);
    } catch (const std::runtime_error& ex) {
        hinted = std::string(ex.what()).find("UTF-16") != std::string::npos;
    }
    CHECK(hinted);
    std::filesystem::remove(u16);
}

// R3: the inputs of skillfx_cli_round_trip (tests/skillfx_cli_round_trip.cmake), which runs gw2dat_cli
// evtc-pairs --out and skillfx-export on them with no dat: native_pack()'s bytes as cntc-dump writes a
// pack (packs/cntc_1.bin), and an arcdps log (logs/round_trip.evtc) in which e2 (native to 41258) and e4
// (native to no skill) follow both 41258 casts, while e3 and a GUID the pack lacks are seen, never paired.
CM_TEST(skillfx, cli_round_trip_fixture) {
#ifdef CM_SKILLFX_CLI_DIR
    const std::filesystem::path dir = std::filesystem::path(CM_SKILLFX_CLI_DIR);
#else
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "cm_skillfx_cli";
#endif
    Guid absent{};
    absent.fill(0xEE);
    uint64_t lo = 0, hi = 0;
    std::memcpy(&lo, absent.data(), 8);
    std::memcpy(&hi, absent.data() + 8, 8);
    const std::vector<uint8_t> log =
        LogBuilder({{kPlayer, 62, "Musa"}}, {{41258, "Chapter 1: Searing Spell"}},
                   {guid_event(1, 2), guid_event(2, 4), guid_event(3, 3), {0, lo, hi, 9, evtc::kIdToGuid}, cast(1000, 41258),
                    fx(1300, 1), fx(1400, 2), cast(9000, 41258), fx(9300, 1), fx(9500, 2)})
            .d;
    CHECK(read_evtc(log).has_value());
    const std::vector<uint8_t> pack = pack_bytes(native_objs());
    // R5: cntc-dump's manifest (its printed JSON) beside the pack; the same pack without one is refused.
    const std::string one = R"({"ok":true,"packs":[{"baseId":1,"bytes":)" + std::to_string(pack.size()) +
                            R"(,"fileId":900}]})";
    const std::string bad_size = R"({"ok":true,"packs":[{"baseId":1,"bytes":7,"fileId":900}]})";
    const std::vector<uint8_t> manifest(one.begin(), one.end()), bad(bad_size.begin(), bad_size.end());
    for (const auto& [rel, bytes] : {std::make_pair(std::string("packs/cntc_1.bin"), &pack),
                                     std::make_pair(std::string("packs/cntc_manifest.json"), &manifest),
                                     std::make_pair(std::string("packs_no_manifest/cntc_1.bin"), &pack),
                                     std::make_pair(std::string("packs_bad_size/cntc_1.bin"), &pack),
                                     std::make_pair(std::string("packs_bad_size/cntc_manifest.json"), &bad),
                                     // R6 SFX2: an unlisted ten-digit u32 name, and a non-canonical
                                     // spelling of a listed one, are both stray.
                                     std::make_pair(std::string("packs_stray10/cntc_1.bin"), &pack),
                                     std::make_pair(std::string("packs_stray10/cntc_manifest.json"), &manifest),
                                     std::make_pair(std::string("packs_stray10/cntc_1000000000.bin"), &pack),
                                     std::make_pair(std::string("packs_stray_zero/cntc_1.bin"), &pack),
                                     std::make_pair(std::string("packs_stray_zero/cntc_manifest.json"), &manifest),
                                     std::make_pair(std::string("packs_stray_zero/cntc_01.bin"), &pack),
                                     std::make_pair(std::string("logs/round_trip.evtc"), &log)}) {
        const std::filesystem::path f = dir / rel;
        std::filesystem::create_directories(f.parent_path());
        std::ofstream(f, std::ios::binary).write(reinterpret_cast<const char*>(bytes->data()),
                                                 static_cast<std::streamsize>(bytes->size()));
        CHECK_EQ(std::filesystem::file_size(f), static_cast<uintmax_t>(bytes->size()));
    }
}

// R5: four packs whose base ids do not follow their fileIds, one an empty slot (it did not decompress), as
// cntc-dump writes them. In fileId order: X 100 (the fileRefs pack, base 1), empty 101 (base 3), Q 102
// (base 4), P 103 (base 2). X's skills link effects by external ref: 41258 -> file index 2 (Q), 40635 -> 3
// (P). Ordered by base id instead (X, P, empty, Q) they would reach the empty slot and Q.
// skillfx_cli_multi_pack (tests/skillfx_cli_multi_pack.cmake) exports them through gw2dat_cli --packs-dir.
CM_TEST(skillfx, cli_multi_pack_fixture) {
#ifdef CM_SKILLFX_CLI_DIR
    const std::filesystem::path dir = std::filesystem::path(CM_SKILLFX_CLI_DIR) / "packs_multi";
#else
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "cm_skillfx_cli" / "packs_multi";
#endif
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::vector<uint8_t> x = pack_bytes({
        {kSkillType, 41258, {{500, "AAAAA.s0001"}}, {}, {}, {{112, 2, 0}}},
        {kSkillType, 40635, {{500, "AAAAA.s0002"}}, {}, {}, {{112, 3, 0}}},
        {kEffectType, 6, {{100, "EEEEE.x0001"}}, {{48, 1000001}}, {}},
    });
    const std::vector<uint8_t> q = pack_bytes({{kEffectType, 6, {{100, "EEEEE.q0001"}}, {}, {}}});
    const std::vector<uint8_t> pp = pack_bytes({{kEffectType, 6, {{100, "EEEEE.p0001"}}, {}, {}}});
    const std::vector<uint8_t> empty;
    // As parsed and ordered here, the layout reaches Q and P (the CLI must agree).
    {
        cntc::PackSet set;
        set.packs.push_back(*cntc::parse_pack(x, 1, 100));
        cntc::Pack slot;
        slot.base_id = 3;
        slot.file_id = 101;
        set.packs.push_back(slot);
        set.packs.push_back(*cntc::parse_pack(q, 4, 102));
        set.packs.push_back(*cntc::parse_pack(pp, 2, 103));
        set.finish();
        const size_t xi = 0;
        CHECK_EQ(set.packs[xi].file_id, 100u);
        const cntc::Object& s1 = *set.packs[xi].object_at(0);
        const cntc::Object& s2 = *set.packs[xi].object_at(kObjSize);
        // Two pointers each: the name field (+24, in-pack) and the effect (+112, external).
        CHECK_EQ(s1.refs.size(), size_t{2});
        CHECK_EQ(s2.refs.size(), size_t{2});
        if (s1.refs.size() != 2 || s2.refs.size() != 2) return;
        CHECK(!s1.refs[0].external && s1.refs[0].field == 24);
        CHECK(s1.refs[1].external && s2.refs[1].external);
        CHECK_EQ(set.resolve(xi, s1.refs[1]).first->base_id, 4u);
        CHECK_EQ(set.resolve(xi, s2.refs[1]).first->base_id, 2u);
    }
    nlohmann::json packs = nlohmann::json::array();
    for (const auto& [base, fid, bytes] : {std::make_tuple(1u, 100u, &x), std::make_tuple(3u, 101u, &empty),
                                           std::make_tuple(4u, 102u, &q), std::make_tuple(2u, 103u, &pp)}) {
        std::ofstream(dir / ("cntc_" + std::to_string(base) + ".bin"), std::ios::binary)
            .write(reinterpret_cast<const char*>(bytes->data()), static_cast<std::streamsize>(bytes->size()));
        packs.push_back({{"baseId", base}, {"fileId", fid}, {"bytes", bytes->size()}});
    }
    std::ofstream(dir / "cntc_manifest.json", std::ios::binary) << nlohmann::json{{"ok", true}, {"packs", packs}}.dump(1);
    CHECK(std::filesystem::exists(dir / "cntc_manifest.json"));
}

CM_TEST(skillfx, plan_pairings_routes_flags) {
    auto mode = [](std::optional<std::string> m, bool logs, bool file) { return plan_pairings(m, logs, file); };
    CHECK(mode(std::nullopt, false, false).mode == PairingsMode::Off);
    const PairingsPlan legacy = mode(std::nullopt, true, false);  // --logs alone: apply, as before G1-T1
    CHECK(legacy.mode == PairingsMode::Apply && legacy.read_logs && !legacy.read_file);
    const PairingsPlan table = mode(std::nullopt, false, true);
    CHECK(table.mode == PairingsMode::Apply && table.read_file && !table.read_logs);
    const PairingsPlan off = mode(std::string("off"), true, false);
    CHECK(off.mode == PairingsMode::Off && off.ignored && !off.read_logs);
    CHECK(mode(std::string("validate"), false, true).mode == PairingsMode::Validate);
    auto throws = [&](std::optional<std::string> m, bool logs, bool file) {
        try {
            plan_pairings(m, logs, file);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    CHECK(throws(std::nullopt, true, true));
    CHECK(throws(std::string("validate"), false, false));
    CHECK(throws(std::string("apply"), false, false));
    CHECK(throws(std::string("true"), true, false));
}

// The writer before G1-T1 (135d054), run on native_pack(): its bytes, line endings aside (it wrote through
// a text-mode ofstream; the export now writes LF through write_atomic, R10). Generated by building
// 135d054's skillfx layer, not hand-written.
namespace {
const std::map<std::string, std::string>& pre_change_export() {
    static const std::map<std::string, std::string> golden = {
    {"models/1000002/1000002.glb",
     R"GOLDEN(glb)GOLDEN"},
    {"models/1000003/1000003.glb",
     R"GOLDEN(glb)GOLDEN"},
    {"models/1000004/1000004.glb",
     R"GOLDEN(glb)GOLDEN"},
    {"skills/40635-aaaaa-s0002/skill.json",
     R"GOLDEN({
  "applies": [],
  "assets": [],
  "bundle_item": 0,
  "bundle_slot": -1,
  "codename": "AAAAA.s0002",
  "effects": [
    {
      "attach": "",
      "attach_token": "0000000300000000",
      "class": "model",
      "clip": "",
      "clip_token": "0000000000000000",
      "codename": "EEEEE.e0003",
      "count": 0,
      "ei_name": "",
      "field": 112,
      "folder": "models/1000003",
      "glb": "models/1000003/1000003.glb",
      "group": "",
      "guid": "303132333435363738393a3b3c3d3e3f",
      "kind": 6,
      "model": 1000003,
      "on_target": false,
      "sound": 0,
      "source": "content",
      "via": 0
    }
  ],
  "id": 40635,
  "label": "AAAAA.s0002",
  "related_skills": []
})GOLDEN"},
    {"skills/41258-aaaaa-s0001/skill.json",
     R"GOLDEN({
  "applies": [],
  "assets": [],
  "bundle_item": 0,
  "bundle_slot": -1,
  "codename": "AAAAA.s0001",
  "effects": [
    {
      "attach": "",
      "attach_token": "0000000200000000",
      "class": "model",
      "clip": "",
      "clip_token": "0000000000000000",
      "codename": "EEEEE.e0002",
      "count": 0,
      "ei_name": "",
      "field": 112,
      "folder": "models/1000002",
      "glb": "models/1000002/1000002.glb",
      "group": "",
      "guid": "202122232425262728292a2b2c2d2e2f",
      "kind": 6,
      "model": 1000002,
      "on_target": false,
      "sound": 0,
      "source": "content",
      "via": 0
    }
  ],
  "id": 41258,
  "label": "AAAAA.s0001",
  "related_skills": []
})GOLDEN"},
    {"skill_set.json",
     R"GOLDEN({
  "effect_namespace": "EEEEE.",
  "skill_namespace": "AAAAA.",
  "skills": [
    {
      "folder": "skills/40635-aaaaa-s0002",
      "id": 40635,
      "label": "AAAAA.s0002"
    },
    {
      "folder": "skills/41258-aaaaa-s0001",
      "id": 41258,
      "label": "AAAAA.s0001"
    }
  ]
})GOLDEN"},
    {"unlinked/unlinked.json",
     R"GOLDEN({
  "effects": [
    {
      "attach": "",
      "attach_token": "0000000400000000",
      "class": "model",
      "clip": "",
      "clip_token": "0000000000000000",
      "codename": "EEEEE.e0004",
      "count": 0,
      "ei_name": "",
      "field": 0,
      "folder": "models/1000004",
      "glb": "models/1000004/1000004.glb",
      "group": "",
      "guid": "404142434445464748494a4b4c4d4e4f",
      "kind": 6,
      "model": 1000004,
      "on_target": false,
      "sound": 0,
      "source": "content",
      "via": 0
    }
  ]
})GOLDEN"},
    };
    return golden;
}
std::string strip_cr(std::string s) {
    s.erase(std::remove(s.begin(), s.end(), '\r'), s.end());
    return s;
}
void erase_provenance(nlohmann::json& j) {
    if (j.is_object()) {
        for (const char* added : {"provenance", "size", "speed", "delay_ms", "decal"}) j.erase(added);
        for (auto& [k, v] : j.items()) erase_provenance(v);
    } else if (j.is_array()) {
        for (auto& v : j) erase_provenance(v);
    }
}
}  // namespace

// R1: --pairings off (and validate) with logs in hand equal the pre-change writer's output except for the
// added provenance fields; the same-build comparison with a no-log run stays byte for byte.
CM_TEST(skillfx, pairings_off_equals_pre_change_writer_but_provenance) {
    const cntc::PackSet s = native_pack();
    const auto index = effect_index(s);
    PairingsInput logs;
    logs.pairs = {pairing(41258, test_guid(4)), pairing(41258, test_guid(2), 7)};
    logs.log_names = {{41258, "Chapter 1: Searing Spell"}};
    logs.log_effects = {test_guid(2), test_guid(4)};
    const std::filesystem::path base = std::filesystem::temp_directory_path() / "cm_test_skillfx_pre_change";
    for (PairingsMode mode : {PairingsMode::Off, PairingsMode::Validate}) {
        SkillSet set = build_skill_set(s, {41258, 40635}, test_container);
        resolve_pairings(set, mode, logs, index, s, test_container, {}, {});
        export_stub(set, base);
        const auto now = tree(base);
        const auto& old = pre_change_export();
        CHECK_EQ(now.size(), old.size());
        size_t rows = 0;
        for (const auto& [path, bytes] : old) {
            auto it = now.find(path);
            CHECK(it != now.end());
            if (it == now.end()) continue;
            if (path.size() < 5 || path.substr(path.size() - 5) != ".json") {
                CHECK(it->second == bytes);
                continue;
            }
            nlohmann::json j = nlohmann::json::parse(it->second);
            CHECK_EQ(strip_cr(it->second), j.dump(2));  // the re-dump is faithful to the file
            for (const auto& key : {"effects"})
                if (j.contains(key))
                    for (const auto& f : j[key]) rows += f.contains("provenance") ? 1 : 0;
            erase_provenance(j);
            CHECK_EQ(j.dump(2), strip_cr(bytes));
        }
        CHECK_EQ(rows, size_t{3});  // effect rows exist: the comparison is not vacuous
    }
    std::filesystem::remove_all(base);
}

// The export says how large, how fast and how late an effect is drawn, as the Skill preview draws it.
CM_TEST(skillfx, the_export_says_how_large_an_effect_is) {
    std::vector<TObj> objs = native_objs();
    const auto real = [](float v) { return std::bit_cast<uint32_t>(v); };
    objs[2].numbers = {{128, real(2.f)}, {152, real(0.5f)}, {156, real(1.f)}, {160, 0x2}, {164, real(1.25f)}, {168, 300}};
    const cntc::PackSet s = make_set(objs);
    const std::filesystem::path base = std::filesystem::temp_directory_path() / "cm_test_skillfx_sizes";
    export_stub(build_skill_set(s, {41258, 40635}, test_container), base);
    std::map<double, nlohmann::json> rows;   // by size
    for (const auto& [path, bytes] : tree(base)) {
        if (!path.ends_with("skill.json")) continue;
        const nlohmann::json j = nlohmann::json::parse(bytes);
        for (const auto& f : j.at("effects")) rows[f.at("size").at("usual").get<double>()] = f;
    }
    std::filesystem::remove_all(base);
    CHECK_EQ(rows.size(), size_t{2});
    CHECK(rows.contains(1.5) && rows.contains(1.0));
    const nlohmann::json& f = rows[1.5];
    CHECK(f["size"]["least"] == 1.0 && f["size"]["most"] == 2.0);
    CHECK(f["size"]["grows_with_body"] == true && f["size"]["grows_with_distance"] == true);
    CHECK(f["speed"] == 1.25 && f["delay_ms"] == 300);
    CHECK(rows[1.0]["speed"] == 1.0 && !rows[1.0].contains("delay_ms") && rows[1.0]["size"]["grows_with_distance"] == false);
}
