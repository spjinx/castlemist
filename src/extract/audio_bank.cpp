/// @file
/// @brief AMSP sound scripts resolved into playable clips.

#include "internal.h"

#include <cstring>
#include <string>
#include <unordered_map>

#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2_audio.hpp"
#include "castlemist/native/gw2model.hpp"

#include <set>
#include "castlemist/native/cmp_decompress_method0.hpp"

namespace castlemist::extract {

// ---- AMSP (sound bank) ----------------------------------------------------
// An AMSP packfile is a sound SCRIPT/bank: its metaSound array references the actual
// audio in EXTERNAL ASND entries by fileId. We collect those fileIds, load each ASND,
// and present them as a playable multi-sound bank.
//
// Chunk AMSP v33 with 64-bit pointers (PF flag 4) -- 21,193 of the 21,201 AMSP files
// in the 2026-12-16 archive -- is read by hand, without the struct template:
// metaSound array_ptr @chunk+60 {u32 count, i64 selfRelPtr}; MetaSoundDataV31 stride
// 326, fileName array_ptr @elem+60; FileNameDataV31 stride 36, fileName field @fe+24 =
// a 64-bit self-relative ptr to a {u16 lo, u16 hi} fileref (fileId = 0xFF00*hi + lo -
// 0xFF00FF, same decode as PIMG/model filenames). The other eight (one v28, six v29,
// one v30; seven of them with 32-bit pointers) have other strides and offsets: the
// hand reader finds none of their sounds, so they go to the struct template's
// version-aware reader (Extractor::parseSoundScript), which finds all of them (on a
// sample of 429 v33 files it returns exactly the hand reader's fileIds).

namespace {

constexpr size_t kMaxSounds = 512;

/// The hand reader above; the chunk at @p pos is AMSP v33 in a 64-bit packfile.
std::vector<uint32_t> read_amsp_v33(const std::vector<uint8_t>& d, size_t pos) {
    std::vector<uint32_t> ids;
    auto rd16 = [&](size_t p) -> uint32_t { return (p + 2 <= d.size()) ? (uint32_t)(d[p] | (d[p + 1] << 8)) : 0; };
    auto rd32 = [&](size_t p) -> uint32_t {
        return (p + 4 <= d.size()) ? (d[p] | (d[p + 1] << 8) | (d[p + 2] << 16) | ((uint32_t)d[p + 3] << 24)) : 0;
    };
    auto rd64 = [&](size_t p) -> int64_t {
        if (p + 8 > d.size()) return 0;
        int64_t v = 0; std::memcpy(&v, d.data() + p, 8); return v;
    };
    if (pos + 72 > d.size()) return ids;
    uint32_t msCount = rd32(pos + 60);
    int64_t  msRel   = rd64(pos + 64);
    if (msRel == 0 || msCount == 0 || msCount > 500000) return ids;
    size_t ms0 = (pos + 64) + (size_t)msRel;

    const size_t MS_STRIDE = 326, FN_STRIDE = 36;
    std::set<uint32_t> seen;
    for (uint32_t i = 0; i < msCount && ids.size() < kMaxSounds; ++i) {
        size_t elem = ms0 + (size_t)i * MS_STRIDE;
        if (elem + 72 > d.size()) break;
        uint32_t fnCount = rd32(elem + 60);
        int64_t  fnRel   = rd64(elem + 64);
        if (fnRel == 0 || fnCount == 0 || fnCount > 4096) continue;
        size_t fn0 = (elem + 64) + (size_t)fnRel;
        for (uint32_t j = 0; j < fnCount && ids.size() < kMaxSounds; ++j) {
            size_t fe = fn0 + (size_t)j * FN_STRIDE;
            if (fe + 32 > d.size()) break;
            int64_t rel = rd64(fe + 24);
            if (rel == 0) continue;
            size_t rec = (fe + 24) + (size_t)rel;
            uint32_t lo = rd16(rec), hi = rd16(rec + 2);
            if (lo < 0x100 || hi < 0x100) continue;
            uint32_t fid = (uint32_t)(0xFF00L * hi + lo - 0xFF00FF);
            if (fid && seen.insert(fid).second) ids.push_back(fid);
        }
    }
    return ids;
}

} // namespace

std::vector<uint32_t> parse_amsp_sound_ids(const std::vector<uint8_t>& d, const nlohmann::json* tpl,
                                           std::string* why) {
    std::vector<uint32_t> ids;
    if (why) why->clear();
    if (d.size() < 12 || d[0] != 'P' || d[1] != 'F' || std::memcmp(d.data() + 8, "AMSP", 4) != 0) return ids;
    auto rd16 = [&](size_t p) -> uint32_t { return (p + 2 <= d.size()) ? (uint32_t)(d[p] | (d[p + 1] << 8)) : 0; };
    auto rd32 = [&](size_t p) -> uint32_t {
        return (p + 4 <= d.size()) ? (d[p] | (d[p + 1] << 8) | (d[p + 2] << 16) | ((uint32_t)d[p + 3] << 24)) : 0;
    };
    size_t pos = rd16(6);
    while (pos + 16 <= d.size() && std::memcmp(d.data() + pos, "AMSP", 4) != 0) {
        uint32_t csz = rd32(pos + 4); size_t next = pos + 8 + csz; if (next <= pos) return ids; pos = next;
    }
    if (pos + 16 > d.size() || std::memcmp(d.data() + pos, "AMSP", 4) != 0) return ids;
    const uint32_t version = rd16(pos + 8);
    const bool wide = (rd16(2) & 4) != 0;  // PF flag 4: 64-bit pointers
    if (version == 33 && wide) return read_amsp_v33(d, pos);

    const std::string what = "AMSP v" + std::to_string(version) + (wide ? "" : " (32-bit pointers)");
    if (!tpl) {
        if (why) *why = what + " sound script: reading its sounds needs the struct template (gw2_packfile.json); "
                               "only v33 with 64-bit pointers is read without one.";
        return ids;
    }
    castlemist::model::SoundScript script;
    try {
        script = castlemist::model::Extractor(d, *tpl).parseSoundScript();
    } catch (const std::exception& e) {
        if (why) *why = what + " sound script: the struct template could not read it (" + e.what() + ").";
        return ids;
    }
    if (!script.present) {
        if (why) *why = what + " sound script: the struct template has no layout for this version.";
        return ids;
    }
    std::set<uint32_t> seen;
    for (const auto& m : script.sounds)
        for (const auto& f : m.files)
            if (ids.size() < kMaxSounds && f.fileId && seen.insert(f.fileId).second) ids.push_back(f.fileId);
    return ids;
}

// Load the AMSP's referenced ASND sounds into result.audio_clips. Returns true if any
// playable sound was found. Builds a fileId->baseId map once (O(1) lookups).
bool build_amsp_audio(const std::vector<uint8_t>& amsp, const std::string& dat_path, ExtractedEntry& result,
                      std::string* why) {
    const auto tpl = castlemist::tpl::get_or_auto_load();
    std::vector<uint32_t> ids = parse_amsp_sound_ids(amsp, tpl.get(), why);
    if (ids.empty() || dat_path.empty()) return false;
    Gw2Dat dat;
    try { load_dat_file(dat, dat_path); } catch (const std::exception&) { return false; }
    std::unordered_map<uint32_t, uint32_t> fid2base;
    fid2base.reserve(dat.mft_file_id_data_list.size() * 2);
    for (const auto& e : dat.mft_file_id_data_list) fid2base[e.file_id] = e.base_id;

    for (uint32_t fid : ids) {
        auto it = fid2base.find(fid);
        if (it == fid2base.end()) continue;
        uint32_t base = it->second;
        if (base == 0 || base - 1 >= dat.mft_data_list.size()) continue;
        std::vector<uint8_t> bytes;
        try {
            const MftData& e = dat.mft_data_list[base - 1];
            std::vector<uint8_t> raw = read_entry_bytes(dat.file_info.file_path, e);
            bytes = castlemist::cmp::decode_entry(raw, e.compression_flag != 0);
        } catch (const std::exception&) { continue; }
        if (bytes.empty()) continue;
        for (auto& c : castlemist::audio::extract(bytes.data(), bytes.size())) {
            AudioClipCPU cc; cc.codec = castlemist::audio::codecName(c.codec); cc.data = std::move(c.data);
            result.audio_clips.push_back(std::move(cc));
        }
    }
    return !result.audio_clips.empty();
}

} // namespace castlemist::extract
