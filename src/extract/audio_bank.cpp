/// @file
/// @brief AMSP sound scripts resolved into playable clips; ABNK voice banks walked by struct.

#include "internal.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

#include "castlemist/db/index_db.h"
#include "castlemist/format/strs_keys.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/format/text_voices.h"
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
// playable sound was found.
bool build_amsp_audio(const std::vector<uint8_t>& amsp, const std::string& dat_path, ExtractedEntry& result,
                      std::string* why) {
    const auto tpl = castlemist::tpl::get_or_auto_load();
    std::vector<uint32_t> ids = parse_amsp_sound_ids(amsp, tpl.get(), why);
    if (ids.empty() || dat_path.empty()) return false;
    Gw2Dat dat;
    try { load_dat_file(dat, dat_path); } catch (const std::exception&) { return false; }
    std::unordered_map<uint32_t, uint32_t> fid2base;
    for (uint32_t fid : ids) fid2base.emplace(fid, 0);   // 0: not in the archive
    for (const auto& e : dat.mft_file_id_data_list)
        if (const auto it = fid2base.find(e.file_id); it != fid2base.end()) it->second = e.base_id;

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
            cc.status = castlemist::audio::exportOnlyStatus(c.codec);   // "" for MP3 / Ogg Vorbis
            result.audio_clips.push_back(std::move(cc));
        }
    }
    return !result.audio_clips.empty();
}

// ---- ABNK (voice bank) -------------------------------------------------------
// castlemist::audio::walkBank reads BankFileData -> AsndFileData by struct; here each
// filled slot becomes one clip, playable or not, so the bank lists every voice it holds.

namespace {

// What a voice map was built from. A map answers only while all of it still holds: the
// same dat file (path, size and write time), the same index connection and the same file
// contents behind it. The connection (db::connection_state, sampled under one lock) carries
// the bound archive revision, the index's revision and generation id, and a token that is
// new at every open(), so a repaired generation put at the same path and reopened is not
// taken for the old one (review R46b M4). The change token (db::change_token) says whether
// the open file still holds that generation and counts commits other connections made to it,
// so a working file rewritten in place while open is not taken for the old one either
// (review R46c M4).
struct VoiceTextKey {
    std::string dat_path;
    uintmax_t dat_size = 0;
    long long dat_time = 0;
    castlemist::db::ConnectionState index;
    castlemist::db::ChangeToken change;
    bool operator==(const VoiceTextKey&) const = default;
    bool linked() const { return index.connection != 0 && index.usable; }
};

VoiceTextKey voice_text_key(const std::string& dat_path) {
    VoiceTextKey k;
    k.dat_path = dat_path;
    if (!dat_path.empty()) {
        std::error_code ec;
        const std::filesystem::path p(dat_path);
        k.dat_size = std::filesystem::file_size(p, ec);
        if (ec) k.dat_size = 0;
        const auto t = std::filesystem::last_write_time(p, ec);
        k.dat_time = ec ? 0 : static_cast<long long>(t.time_since_epoch().count());
    }
    k.index = castlemist::db::connection_state();
    k.change = castlemist::db::change_token(k.index.connection);
    return k;
}

// voiceId -> textId for one dat state, built from its txtv (TextPackVoices {textId, voiceId}[]).
struct VoiceTextMap {
    VoiceTextKey key;
    std::vector<std::pair<uint32_t, uint32_t>> by_voice;   // sorted by voiceId
};

std::mutex g_voice_text_mutex;          // guards g_voice_text, the published map
std::shared_ptr<const VoiceTextMap> g_voice_text;
std::mutex g_voice_text_build_mutex;    // one build at a time; lookups never wait on it

// Read the txtv pairs the index connection in `key` names (and only that connection:
// db::query_base_ids_on answers nothing once another one is open). False when the map is
// not the whole answer for `key`: the connection went away or left its generation, the
// index named no txtv, its txtv list did not read to the end or named a baseId that does not
// fit, it named more than kVoiceMapMaxTxtv, the archive could not be opened, an entry could
// not be read, a baseId is outside the archive or a txtv does not parse. The caller then uses
// what was read once and does not publish it, so the next lookup tries again (review R46b M4,
// R46c M4). What was read is sorted on every path: lookups search it.
bool build_voice_text_map(const std::string& dat_path, const VoiceTextKey& key,
                          const std::function<Gw2Dat*()>& get_dat, VoiceTextMap& m) {
    if (dat_path.empty() || !key.linked()) return true;   // nothing to link without an index
    if (!key.change.current) return false;                 // the open file left its generation; it may come back
    bool stale = false, whole = false;
    std::vector<uint32_t> bases =
        castlemist::db::query_base_ids_on(key.index.connection, "", "txtv", kVoiceMapMaxTxtv + 1, &stale, &whole);
    if (stale) return false;                               // the index may answer again later
    bool complete = whole;
    if (!whole) std::fprintf(stderr, "[audio] the index's txtv list did not read whole; voices are linked from what did\n");
    if (bases.size() > size_t(kVoiceMapMaxTxtv)) {
        std::fprintf(stderr, "[audio] the index names more than %d txtv entries; voices are linked from the first %d\n",
                     kVoiceMapMaxTxtv, kVoiceMapMaxTxtv);
        bases.resize(size_t(kVoiceMapMaxTxtv));
        complete = false;
    }
    if (bases.empty()) return false;
    Gw2Dat* dat = get_dat();
    if (!dat) return false;
    for (uint32_t base : bases) {
        if (base == 0 || base - 1 >= dat->mft_data_list.size()) {
            std::fprintf(stderr, "[audio] the index names txtv baseId %u, which this dat does not have\n", base);
            complete = false;
            continue;
        }
        std::vector<uint8_t> d;
        try {
            const MftData& e = dat->mft_data_list[base - 1];
            d = castlemist::cmp::decode_entry(read_entry_bytes(dat->file_info.file_path, e), e.compression_flag != 0);
        } catch (const std::exception&) {
            std::fprintf(stderr, "[audio] txtv baseId %u could not be read; its voices are not linked to text\n", base);
            complete = false;
            continue;
        }
        std::vector<castlemist::txtv::TextVoice> rows;
        if (!castlemist::txtv::read(d, rows)) {
            std::fprintf(stderr, "[audio] txtv baseId %u does not read; its voices are not linked to text\n", base);
            complete = false;
            continue;
        }
        for (const castlemist::txtv::TextVoice& r : rows) m.by_voice.emplace_back(r.voice_id, r.text_id);
    }
    std::sort(m.by_voice.begin(), m.by_voice.end());
    return complete;
}

std::shared_ptr<const VoiceTextMap> published_for(const VoiceTextKey& key) {
    std::lock_guard<std::mutex> lock(g_voice_text_mutex);
    return g_voice_text && g_voice_text->key == key ? g_voice_text : nullptr;
}

// The voice map for dat_path as it is now: the published one when it was built from the
// same state, else a new one. The state is sampled again once the build lock is held (it
// may have moved while this caller waited), the build reads only through that sample's
// connection, and the result is published only when it is complete and the state is
// still the same afterwards. `get_dat` loads dat_path on demand, so a caller that needs
// the archive anyway loads it once.
std::shared_ptr<const VoiceTextMap> voice_text_map(const std::string& dat_path, const std::function<Gw2Dat*()>& get_dat) {
    if (auto m = published_for(voice_text_key(dat_path))) return m;
    std::lock_guard<std::mutex> build(g_voice_text_build_mutex);
    const VoiceTextKey key = voice_text_key(dat_path);
    if (auto m = published_for(key)) return m;            // built meanwhile by another caller
    auto m = std::make_shared<VoiceTextMap>();
    m->key = key;
    const bool complete = build_voice_text_map(dat_path, key, get_dat, *m);
    if (complete && voice_text_key(dat_path) == key) {
        std::lock_guard<std::mutex> lock(g_voice_text_mutex);
        g_voice_text = m;
    }
    return m;
}

uint32_t lookup_text_id(const VoiceTextMap& m, uint32_t voiceId) {
    const auto& v = m.by_voice;
    auto it = std::lower_bound(v.begin(), v.end(), std::make_pair(voiceId, uint32_t{0}));
    return (it != v.end() && it->first == voiceId) ? it->second : 0;
}

} // namespace

uint32_t voice_text_id(const std::string& dat_path, uint32_t voiceId) {
    if (voiceId == 0) return 0;
    Gw2Dat dat;
    bool tried = false, ready = false;
    const auto get_dat = [&]() -> Gw2Dat* {
        if (!tried) {
            tried = true;
            try { load_dat_file(dat, dat_path); ready = true; } catch (const std::exception&) {}
        }
        return ready ? &dat : nullptr;
    };
    return voice_text_id(dat_path, voiceId, get_dat);
}

uint32_t voice_text_id(const std::string& dat_path, uint32_t voiceId, const std::function<Gw2Dat*()>& get_dat) {
    if (voiceId == 0) return 0;
    return lookup_text_id(*voice_text_map(dat_path, get_dat), voiceId);
}

bool voice_text_map_published(const std::string& dat_path) {
    return published_for(voice_text_key(dat_path)) != nullptr;
}

bool build_bank_audio(const std::vector<uint8_t>& abnk, const std::string& dat_path, ExtractedEntry& result) {
    namespace au = castlemist::audio;
    const au::BankWalk w = au::walkBank(abnk.data(), abnk.size());
    if (!w.ok) return false;
    for (const au::BankEntry& e : w.entries) {
        if (e.state == au::BankEntry::Empty) continue;
        AudioClipCPU c;
        c.voice_id = e.voiceId;
        // "" when it plays; a whole WAV / FLAC keeps its bytes as "export only: ...".
        c.status = au::bankEntryStatus(e);
        if (e.state == au::BankEntry::Audio) {
            c.codec = au::codecName(e.codec);
            // Slots own disjoint ranges (walkBank), so these copies total at most the bank.
            c.data.assign(abnk.begin() + static_cast<std::ptrdiff_t>(e.audioOff),
                          abnk.begin() + static_cast<std::ptrdiff_t>(e.audioOff + e.audioLen));
        }
        result.audio_clips.push_back(std::move(c));
    }
    if (result.audio_clips.empty()) return false;

    // The spoken line of each voice: txtv gives its textId; the string needs the textbase
    // (and, for packed records, a captured RC4 key), as in the strs and txtv previews.
    // The archive is loaded at most once, for whichever of the two needs it first.
    Gw2Dat dat;
    bool tried = false, ready = false;
    const auto get_dat = [&]() -> Gw2Dat* {
        if (!tried) {
            tried = true;
            try { load_dat_file(dat, dat_path); ready = true; } catch (const std::exception&) {}
        }
        return ready ? &dat : nullptr;
    };
    const std::shared_ptr<const VoiceTextMap> map = voice_text_map(dat_path, get_dat);
    // One snapshot of the string-key tables for every line of the bank (review R46b M6): a
    // reload meanwhile cannot give one line the file of one load and the base of another.
    const castlemist::skeys::Snapshot tables = castlemist::skeys::snapshot();
    std::unordered_map<uint32_t, std::vector<uint8_t>> strsCache;
    for (AudioClipCPU& c : result.audio_clips) {
        c.text_id = c.voice_id ? lookup_text_id(*map, c.voice_id) : 0;
        if (!c.text_id || !castlemist::skeys::textbase_ready(tables)) continue;
        Gw2Dat* d = get_dat();
        if (!d) break;
        c.text = resolve_textid_string(tables, *d, c.text_id, strsCache);
    }
    return true;
}

} // namespace castlemist::extract
