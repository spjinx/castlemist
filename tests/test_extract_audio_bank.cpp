/// @file
/// @brief The browser's bank list against voice-export's lookup, and the txtv reader.
///
/// Review R46 M3: the browser (build_bank_audio) and gw2dat_cli voice-export used to
/// recover from a damaged slot differently. Both now read castlemist::audio::walkBank;
/// voice-export through castlemist::audio::findVoice and bankEntryStatus. This builds one
/// bank with every kind of slot and checks that, voice by voice, the two give the same
/// answer: the same bytes when it plays, the same reason when it does not.
/// Review R46 M7 / R46b M7: castlemist::txtv::read (the one txtv reader: the browser, the
/// preview and gw2dat_cli) checks the pair array against its chunk before any arithmetic or
/// allocation.

#include "test_framework.h"

#include "internal.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_db.h"
#include "castlemist/format/text_voices.h"
#include "castlemist/native/cmp_compress_method0.hpp"
#include "castlemist/native/gw2_audio.hpp"
#include "castlemist/native/gw2dat.h"

#include "sqlite3.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

using namespace castlemist::extract;
namespace au = castlemist::audio;
namespace tv = castlemist::txtv;
namespace fs = std::filesystem;

namespace {

/// @brief A one-chunk packfile with 64-bit pointers, built front to back.
struct Pf {
    std::vector<uint8_t> b;
    size_t chunk = 0;
    Pf(const char* container, const char* chunkName, uint16_t version) {
        b = {'P', 'F', 5, 0, 0, 0, 12, 0};
        b.insert(b.end(), container, container + 4);
        chunk = b.size();
        b.insert(b.end(), chunkName, chunkName + 4);
        u32(0); u16(version); u16(16); u32(0);
    }
    void u16(uint16_t v) { b.push_back(uint8_t(v)); b.push_back(uint8_t(v >> 8)); }
    void u32(uint32_t v) { for (int k = 0; k < 4; ++k) b.push_back(uint8_t(v >> (8 * k))); }
    void zeros(size_t n) { b.insert(b.end(), n, 0); }
    size_t array_ptr(uint32_t count) { size_t at = b.size(); u32(count); zeros(8); return at; }
    void point(size_t field, size_t target) { set_rel(field, int64_t(target) - int64_t(field + 4)); }
    void set_rel(size_t field, int64_t rel) { for (int k = 0; k < 8; ++k) b[field + 4 + size_t(k)] = uint8_t(uint64_t(rel) >> (8 * k)); }
    void place(size_t field, const std::vector<uint8_t>& d) { point(field, b.size()); b.insert(b.end(), d.begin(), d.end()); }
    std::vector<uint8_t> finish() {
        const uint32_t size = uint32_t(b.size() - chunk - 8);
        for (int k = 0; k < 4; ++k) b[chunk + 4 + size_t(k)] = uint8_t(size >> (8 * k));
        return b;
    }
};

std::vector<uint8_t> mp3(size_t frames) {
    std::vector<uint8_t> out;
    for (size_t i = 0; i < frames; ++i) {
        const uint8_t hdr[4] = {0xFF, 0xFB, 0x90, 0x00};
        out.insert(out.end(), hdr, hdr + 4);
        out.insert(out.end(), 413, uint8_t(i + 1));
    }
    return out;
}

std::vector<uint8_t> cipher(size_t n, uint32_t seed) {
    std::mt19937 rng(seed);
    std::vector<uint8_t> out(n);
    for (uint8_t& v : out) v = uint8_t(rng());
    out[0] = 0x8F;
    return out;
}

/// @brief A PF ASND v2 (WaveformDataV2) holding @p audio.
std::vector<uint8_t> asnd(const std::vector<uint8_t>& audio) {
    Pf p("ASND", "ASND", 2);
    p.zeros(8 + 8 + 28);                    // length, offset, reservedData*, 2 reserved .. flags
    p.b.push_back(1); p.zeros(3); p.b.push_back(1); p.zeros(3);
    const size_t a = p.array_ptr(uint32_t(audio.size()));
    p.array_ptr(0);
    p.place(a, audio);
    return p.finish();
}

constexpr size_t kTable = 12 + 16 + 16 + 12 + 8;   // first slot of a V2 64-bit bank
constexpr size_t kStride = 36 + 12;
size_t slot_field(size_t i) { return kTable + kStride * i + 36; }

/// @brief A V2 64-bit ABNK bank, slot i holding @p data[i] (empty = an empty slot) as voice @p ids[i].
std::vector<uint8_t> bank(const std::vector<uint32_t>& ids, const std::vector<std::vector<uint8_t>>& data) {
    Pf p("ABNK", "BKCK", 2);
    p.zeros(16);
    const size_t arr = p.array_ptr(uint32_t(ids.size()));
    p.zeros(8);
    p.point(arr, p.b.size());
    std::vector<size_t> fields;
    for (size_t i = 0; i < ids.size(); ++i) {
        p.u32(ids[i]); p.u32(0); p.zeros(16 + 8 + 4);
        fields.push_back(p.array_ptr(uint32_t(data[i].size())));
    }
    for (size_t i = 0; i < ids.size(); ++i)
        if (data[i].empty()) p.point(fields[i], fields[i]);
        else p.place(fields[i], data[i]);
    return p.finish();
}

void put_u32(std::vector<uint8_t>& b, size_t at, uint32_t v) { for (int k = 0; k < 4; ++k) b[at + size_t(k)] = uint8_t(v >> (8 * k)); }
void put_i64(std::vector<uint8_t>& b, size_t at, int64_t v) { for (int k = 0; k < 8; ++k) b[at + size_t(k)] = uint8_t(uint64_t(v) >> (8 * k)); }

/// @brief A txtv packfile: TextPackVoices {array_ptr voices -> {u32 textId, u32 voiceId}}.
std::vector<uint8_t> txtv(const std::vector<std::pair<uint32_t, uint32_t>>& textVoice) {
    Pf p("txtv", "txtv", 0);
    const size_t arr = p.array_ptr(uint32_t(textVoice.size()));
    p.point(arr, p.b.size());
    for (const auto& [t, v] : textVoice) { p.u32(t); p.u32(v); }
    return p.finish();
}
constexpr size_t kTxtvRoot = 12 + 16;

// ---- a synthetic archive and its index, for the voice map (review R46b M4)

template <typename T> void put(std::string& out, T v) {
    for (size_t i = 0; i < sizeof(T); ++i) out.push_back(static_cast<char>(static_cast<uint64_t>(v) >> (8 * i)));
}

/// @brief A Gw2.dat whose row r holds baseId r + 1; row 1 is the (empty) file-id table. Rows in
/// @p flagged are marked compressed though they are not, so reading them throws.
void write_archive(const fs::path& path, const std::vector<std::vector<uint8_t>>& rows,
                   const std::vector<size_t>& flagged = {}) {
    const uint32_t header_size = 40;
    std::string blobs;
    std::vector<std::pair<uint64_t, uint32_t>> at;
    for (size_t r = 0; r < rows.size(); ++r) {
        std::string raw;
        if (r != 1) {   // ordinary entries carry their CRC32C framing; the file-id table is raw
            const auto framed = castlemist::cmp::add_crc32_framing({rows[r].data(), rows[r].size()});
            raw.assign(framed.begin(), framed.end());
        }
        at.emplace_back(header_size + blobs.size(), uint32_t(raw.size()));
        blobs += raw;
    }
    std::string mft = "Mft\x1a";
    put<uint64_t>(mft, 0);
    put<uint32_t>(mft, uint32_t(rows.size() + 1));
    put<uint32_t>(mft, 0);
    put<uint32_t>(mft, 0);
    for (size_t r = 0; r < rows.size(); ++r) {
        put<uint64_t>(mft, at[r].first);
        put<uint32_t>(mft, at[r].second);
        put<uint16_t>(mft, std::find(flagged.begin(), flagged.end(), r) != flagged.end() ? 8 : 0);   // compression flag
        put<uint16_t>(mft, 0);   // entry flag
        put<uint32_t>(mft, 0);   // counter
        put<uint32_t>(mft, 0);   // crc
    }
    std::string header;
    put<uint8_t>(header, 151);
    header += "AN\x1a";
    put<uint32_t>(header, header_size);
    put<uint32_t>(header, 0);
    put<uint32_t>(header, 0x10000);
    put<uint32_t>(header, 0);
    put<uint32_t>(header, 0);
    put<uint64_t>(header, header_size + blobs.size());
    put<uint32_t>(header, uint32_t(mft.size()));
    put<uint32_t>(header, 0);
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f << header << blobs << mft;
}

/// @brief A complete index generation @p generation of @p revision at @p path, listing
/// @p txtv as the archive's txtv entries (replacing whatever file was there).
void write_index(const fs::path& path, const std::string& revision, const std::string& generation,
                 const std::vector<uint32_t>& txtv) {
    std::error_code ec;
    fs::remove(path, ec);
    sqlite3* db = nullptr;
    if (sqlite3_open(path.string().c_str(), &db) != SQLITE_OK) {
        sqlite3_close(db);
        ::castlemist::test::fail(__FILE__, __LINE__, "could not create " + path.string());
    }
    std::string sql =
        "CREATE TABLE meta (key TEXT PRIMARY KEY, value TEXT);"
        "CREATE TABLE entries (base_id INTEGER PRIMARY KEY, type TEXT, container TEXT, error TEXT, magic TEXT,"
        " size INTEGER, size_stripped INTEGER, size_final INTEGER, uncompressed_size INTEGER, comp_flag INTEGER,"
        " actually_compressed INTEGER);"
        "CREATE TABLE file_ids (file_id INTEGER, base_id INTEGER);"
        "CREATE TABLE chunks (base_id INTEGER, seq INTEGER, fourcc TEXT, version INTEGER, struct_variant TEXT);";
    sql += std::string("INSERT INTO meta VALUES ('") + castlemist::db::kMetaSchemaVersion + "','" +
           castlemist::db::kIndexSchemaVersion + "'),('" + castlemist::db::kMetaGenerationState + "','complete'),('" +
           castlemist::db::kMetaArchiveRevision + "','" + revision + "'),('" + castlemist::db::kMetaGenerationId +
           "','" + generation + "');";
    for (uint32_t b : txtv)
        sql += "INSERT INTO entries VALUES (" + std::to_string(b) + ",'packfile','txtv','','PF',0,0,0,0,0,0);";
    char* err = nullptr;
    const int rc = sqlite3_exec(db, sql.c_str(), nullptr, nullptr, &err);
    const std::string message = err ? err : "";
    sqlite3_free(err);
    sqlite3_close(db);
    if (rc != SQLITE_OK) ::castlemist::test::fail(__FILE__, __LINE__, "sqlite: " + message);
}

/// @brief Run @p sql on @p path through a connection of its own (another writer, as a builder
/// reusing its working file in place would be).
void exec_elsewhere(const fs::path& path, const std::string& sql) {
    sqlite3* db = nullptr;
    if (sqlite3_open(path.string().c_str(), &db) != SQLITE_OK) {
        sqlite3_close(db);
        ::castlemist::test::fail(__FILE__, __LINE__, "could not open " + path.string());
    }
    char* err = nullptr;
    const int rc = sqlite3_exec(db, sql.c_str(), nullptr, nullptr, &err);
    const std::string message = err ? err : "";
    sqlite3_free(err);
    sqlite3_close(db);
    if (rc != SQLITE_OK) ::castlemist::test::fail(__FILE__, __LINE__, "sqlite: " + message);
}

/// @brief The entries row the index lists for txtv @p base.
std::string txtv_row(uint64_t base) {
    return "INSERT INTO entries VALUES (" + std::to_string(base) + ",'packfile','txtv','','PF',0,0,0,0,0,0);";
}

} // namespace

CM_TEST(audio_bank_extract, the_browser_and_voice_export_agree_on_every_slot) {
    std::vector<uint8_t> padded(16, 0);
    const std::vector<uint8_t> clip = mp3(5);
    padded.insert(padded.end(), clip.begin(), clip.end());
    // A whole PCM WAV (export only): fmt (mono, 8 kHz, 16-bit), then 100 bytes of data.
    std::vector<uint8_t> wav = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0,
                                1, 0, 1, 0, 0x40, 0x1F, 0, 0, 0x80, 0x3E, 0, 0, 2, 0, 16, 0, 'd', 'a', 't', 'a', 100, 0, 0, 0};
    wav.resize(wav.size() + 100, 0x10);
    put_u32(wav, 4, uint32_t(wav.size() - 8));
    const std::vector<uint32_t> ids = {100, 101, 102, 103, 104, 105, 106, 0, 108, 109};
    std::vector<uint8_t> bk = bank(ids, {asnd(mp3(4)),                      // plays
                                         asnd(cipher(3000, 1)),             // likely encrypted
                                         asnd({}),                          // unsupported: no audio data
                                         mp3(5),                            // raw audio, not an ASND: plays
                                         std::vector<uint8_t>(64, 0x33),    // unreadable: not a packfile
                                         asnd(mp3(3)),                      // pointer patched below: unreadable
                                         asnd(mp3(3)),                      // aliased below: unreadable
                                         {},                                // empty
                                         asnd(padded),                      // plays, without its padding
                                         asnd(wav)});                       // export only
    put_i64(bk, slot_field(5) + 4, int64_t(1) << 40);
    {
        const au::BankWalk w = au::walkBank(bk.data(), bk.size());
        CHECK(w.ok && w.entries.size() == ids.size());
        if (w.entries.size() != ids.size()) return;
        put_u32(bk, slot_field(6), uint32_t(w.entries[0].dataLen));
        put_i64(bk, slot_field(6) + 4, int64_t(w.entries[0].dataOff) - int64_t(slot_field(6) + 4));
    }

    ExtractedEntry browser;
    CHECK(build_bank_audio(bk, "", browser));
    CHECK_EQ(browser.audio_clips.size(), size_t{9});                // every filled slot is listed
    size_t playable = 0;
    for (uint32_t id : ids) {
        if (!id) continue;
        const au::VoiceLookup cli = au::findVoice(bk.data(), bk.size(), id);
        CHECK(cli.result == au::VoiceLookup::Found);
        const AudioClipCPU* row = nullptr;
        for (const AudioClipCPU& c : browser.audio_clips) if (c.voice_id == id) row = &c;
        CHECK(row != nullptr);
        if (!row || cli.result != au::VoiceLookup::Found) continue;
        const au::BankEntry& e = cli.entry;
        CHECK_EQ(row->exportable(), e.state == au::BankEntry::Audio);
        CHECK_EQ(row->playable(), e.state == au::BankEntry::Audio && au::playableCodec(e.codec));
        CHECK_EQ(row->status, au::bankEntryStatus(e));
        if (e.state == au::BankEntry::Audio) {
            playable += au::playableCodec(e.codec);
            const std::vector<uint8_t> exported(bk.begin() + std::ptrdiff_t(e.audioOff),
                                                bk.begin() + std::ptrdiff_t(e.audioOff + e.audioLen));
            CHECK(row->data == exported);
            CHECK_EQ(row->codec, std::string(au::codecName(e.codec)));
        }
    }
    CHECK_EQ(playable, size_t{3});
    // The reasons, as both show them.
    auto status = [&](uint32_t id) {
        for (const AudioClipCPU& c : browser.audio_clips) if (c.voice_id == id) return c.status;
        return std::string("(missing)");
    };
    CHECK_EQ(status(101), std::string("likely encrypted"));
    CHECK_EQ(status(102), std::string("unsupported: no audio data"));
    CHECK_EQ(status(104), std::string("unreadable: not a packfile"));
    CHECK_EQ(status(105), std::string("unreadable: audioData outside the BKCK chunk"));
    CHECK_EQ(status(106), std::string("unreadable: audioData overlaps slot 0's"));
    for (const AudioClipCPU& c : browser.audio_clips) if (c.voice_id == 108) CHECK(c.data == clip);
    CHECK_EQ(status(109), std::string("export only: WAV (the player decodes MP1, MP2, MP3 and Ogg Vorbis)"));
    for (const AudioClipCPU& c : browser.audio_clips) if (c.voice_id == 109) CHECK(c.data == wav && c.codec == "WAV");
}

CM_TEST(audio_bank_extract, txtv_pairs_are_read_only_from_inside_their_chunk) {
    const std::vector<std::pair<uint32_t, uint32_t>> want = {{9000, 3400}, {9001, 3401}, {9002, 3402}};
    std::vector<tv::TextVoice> out = {{1, 2}};
    CHECK(tv::read(txtv(want), out));
    CHECK_EQ(out.size(), size_t{4});                                // appended after what was there
    if (out.size() == 4) {
        CHECK(out[0].text_id == 1u && out[0].voice_id == 2u);
        CHECK(out[1].text_id == 9000u && out[1].voice_id == 3400u);  // in file order, as stored
        CHECK(out[3].text_id == 9002u && out[3].voice_id == 3402u);
    }
    const std::vector<uint8_t> good = txtv(want);
    const size_t field = kTxtvRoot + 4;
    auto rejected = [&](std::vector<uint8_t> f) {
        std::vector<tv::TextVoice> o = {{7, 7}};
        const bool ok = tv::read(f, o);
        return !ok && o.size() == 1;                                // and nothing was appended
    };
    // A pointer before the buffer: 18d9f05 turned it into a huge offset whose end check wrapped.
    std::vector<uint8_t> f = good;
    put_i64(f, field, -int64_t(field) - 64);
    CHECK(rejected(f));
    put_i64(f, field, INT64_MIN);
    CHECK(rejected(f));
    put_i64(f, field, INT64_MAX);
    CHECK(rejected(f));
    // Into the packfile header, before the chunk's root.
    put_i64(f, field, -int64_t(field) + 4);
    CHECK(rejected(f));
    // A count the chunk cannot hold (nothing is reserved for it).
    f = good;
    put_u32(f, kTxtvRoot, 0x7FFFFFFFu);
    CHECK(rejected(f));
    put_u32(f, kTxtvRoot, uint32_t(want.size() + 1));
    CHECK(rejected(f));
    // A chunk that runs past the file, and a file cut inside the pairs.
    f = good;
    put_u32(f, 12 + 4, uint32_t(f.size()));
    CHECK(rejected(f));
    f = good;
    f.resize(f.size() - 3);
    CHECK(rejected(f));
    // Not a txtv at all.
    CHECK(rejected(asnd(mp3(3))));
    // Empty is fine.
    std::vector<tv::TextVoice> none;
    CHECK(tv::read(txtv({}), none));
    CHECK(none.empty());
}

// Review R46b M4: the voice map is keyed on the index connection, not on its path and revision.
// At a956e3e a map built from one generation kept answering for another put at the same path
// (same archive revision) and reopened, and a build whose txtv did not parse was cached.
CM_TEST(audio_bank_extract, the_voice_map_follows_the_index_generation_at_one_path) {
    const fs::path dir = fs::temp_directory_path() / "cm_voice_map_generation";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    struct Cleanup {
        fs::path dir;
        ~Cleanup() {
            castlemist::db::close();
            castlemist::db::bind_archive({});
            std::error_code e;
            fs::remove_all(dir, e);
        }
    } cleanup{dir};
    const fs::path datPath = dir / "Gw2.dat";
    const fs::path index = dir / "index.db";
    // baseId 3: a txtv that does not read (it declares three rows and stores one);
    // 4: voice 1 says text 101; 5: voice 1 says text 900.
    std::vector<uint8_t> broken = txtv({{77, 1}});
    put_u32(broken, kTxtvRoot, 3);
    write_archive(datPath, {std::vector<uint8_t>(32, 'x'), {}, broken, txtv({{101, 1}}), txtv({{900, 1}})});
    const std::string dat = datPath.string();
    Gw2Dat loaded;
    load_dat_file(loaded, dat);
    const std::string revision = castlemist::db::archive_identity_of(loaded).to_string();
    castlemist::db::bind_archive(revision);
    std::string err;
    auto reopen = [&](const char* generation, const std::vector<uint32_t>& txtvBases) {
        castlemist::db::close();
        write_index(index, revision, generation, txtvBases);
        CHECK(castlemist::db::open(index.wstring(), err));
        CHECK(castlemist::db::usable_for_archive());
    };

    // Generation A names the broken txtv: nothing to link, and nothing published.
    reopen("gen-a", {3});
    CHECK_EQ(voice_text_id(dat, 1), 0u);
    CHECK_FALSE(voice_text_map_published(dat));
    // Repaired at the same path, same revision: read again.
    reopen("gen-b", {4});
    CHECK_EQ(voice_text_id(dat, 1), 101u);
    CHECK(voice_text_map_published(dat));
    // Another complete generation at the same path selecting another txtv.
    reopen("gen-c", {5});
    CHECK_EQ(voice_text_id(dat, 1), 900u);
    // A baseId outside the archive: what reads is used, but not published.
    reopen("gen-d", {4, 99});
    CHECK_EQ(voice_text_id(dat, 1), 101u);
    CHECK_FALSE(voice_text_map_published(dat));

    // The query is pinned to the connection the caller sampled: after a reopen of the same
    // file, the old connection answers nothing and says so.
    const castlemist::db::ConnectionState before = castlemist::db::connection_state();
    CHECK(before.connection != 0 && before.usable);
    CHECK_EQ(before.generation_id, std::string("gen-d"));
    bool stale = false;
    CHECK_EQ(castlemist::db::query_base_ids_on(before.connection, "", "txtv", 4, &stale).size(), size_t{2});
    CHECK_FALSE(stale);
    castlemist::db::close();
    CHECK(castlemist::db::open(index.wstring(), err));
    const castlemist::db::ConnectionState after = castlemist::db::connection_state();
    CHECK(after.connection != before.connection);
    CHECK(castlemist::db::query_base_ids_on(before.connection, "", "txtv", 4, &stale).empty());
    CHECK(stale);
    CHECK_EQ(castlemist::db::query_base_ids_on(after.connection, "", "txtv", 4, &stale).size(), size_t{2});
    CHECK_FALSE(stale);
}

// Review R46b M6: a line is resolved from one snapshot of the string-key tables. At a956e3e
// resolve_textid_string took the file, its base and the decoded text from separate snapshots, so
// while reloads swapped bases 1024 and 2048 between files 77 and 78 (text 1024 is record 0 of
// whichever file has base 1024, "A" in both) about one call in two hundred returned nothing.
CM_TEST(audio_bank_extract, a_line_is_resolved_from_one_snapshot_during_reloads) {
    namespace sk = castlemist::skeys;
    const fs::path dir = fs::temp_directory_path() / "cm_voice_line_snapshot";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    struct Cleanup {
        fs::path dir;
        ~Cleanup() { std::error_code e; fs::remove_all(dir, e); }
    } cleanup{dir};
    const fs::path a = dir / "a.csv", b = dir / "b.csv";
    { std::ofstream o(a, std::ios::binary); o << "fileId,baseTextId\n77,1024\n78,2048\n"; }
    { std::ofstream o(b, std::ios::binary); o << "fileId,baseTextId\n77,2048\n78,1024\n"; }
    CHECK_EQ(sk::load_textbase(a.wstring()), 2L);
    // Record 0 of each file is the raw UTF-16 string "A" (the strs bytes are preloaded: no archive read).
    const std::vector<uint8_t> strs = {'s', 't', 'r', 's', 10, 0, 0, 0, 16, 0, 'A', 0, 0, 0};
    std::unordered_map<uint32_t, std::vector<uint8_t>> preload = {{77, strs}, {78, strs}};
    Gw2Dat none;
    CHECK(resolve_textid_string(none, 1024, preload) == L"A");

    std::atomic<bool> stop{false};
    std::atomic<size_t> calls{0}, wrong{0};
    auto reader = [&] {
        std::unordered_map<uint32_t, std::vector<uint8_t>> cache = preload;
        Gw2Dat dat;
        while (!stop.load()) {
            if (resolve_textid_string(dat, 1024, cache) != L"A") ++wrong;
            ++calls;
        }
    };
    std::thread r1(reader), r2(reader);
    for (int i = 0; i < 4000; ++i) sk::load_textbase((i % 2 ? a : b).wstring());
    stop = true;
    r1.join();
    r2.join();
    CHECK(calls.load() > 0);
    CHECK_EQ(wrong.load(), size_t{0});

    // The CSV pair is published in one step: no snapshot holds the new keys with the old textbase.
    const fs::path keys = dir / "keys.csv";
    { std::ofstream o(keys, std::ios::binary); o << "textId,key\n1024,1122334455667788\n"; }
    const sk::PairLoad loaded = sk::load_keys_and_textbase(keys.wstring(), b.wstring());
    CHECK(loaded.keys >= 1 && loaded.textbase == 2);
    const sk::Snapshot t = sk::snapshot();
    const sk::TextLocation loc = sk::locate_textid(t, 1024);
    CHECK_EQ(loc.file_id, 78u);
    CHECK_EQ(loc.base, 1024LL);
    CHECK(sk::load_keys_and_textbase((dir / "missing.csv").wstring(), a.wstring()).keys == -1);
    CHECK_EQ(sk::locate_textid(sk::snapshot(), 1024).file_id, 77u);   // the textbase that opened still loads
}

// Review R46c M5a (fallback): a damaged ASND or ABNK the struct read refuses is not shown as an
// anonymous playable sound. At 01044f9 the browser listed the signature scan's cut 7,718-byte MP3
// (voice 3572 less its last ten bytes) as playable and exportable.
CM_TEST(audio_bank_extract, the_browser_does_not_offer_a_cut_stream_from_a_damaged_entry) {
    const std::vector<uint8_t> m = mp3(6);
    std::vector<uint8_t> cutAsnd = asnd(m);
    cutAsnd.resize(cutAsnd.size() - 10);
    std::vector<uint8_t> cutBank = bank({3572}, {asnd(m)});
    cutBank.resize(cutBank.size() - 10);
    for (const std::vector<uint8_t>* d : {&cutAsnd, &cutBank}) {
        const ExtractedEntry e = extract_loose_file(*d, "cut");
        for (const AudioClipCPU& c : e.audio_clips) {
            CHECK_FALSE(c.exportable());
            CHECK_FALSE(c.playable());
        }
        // It says why instead: the struct read's reason.
        CHECK(e.kind == PreviewKind::Audio);
        CHECK_EQ(e.audio_clips.size(), size_t{1});
        if (!e.audio_clips.empty()) CHECK_EQ(e.audio_clips[0].status.rfind("unreadable: ", 0), size_t{0});
    }
    // The whole entries still play.
    const ExtractedEntry whole = extract_loose_file(asnd(m), "whole");
    CHECK(whole.kind == PreviewKind::Audio && whole.audio_clips.size() == 1 && whole.audio_clips[0].playable());
}

// Review R46c M4: a warm voice map is checked against the file as it is now, not only against the
// connection. At 01044f9 another connection committed generation B (selecting another txtv) into
// the open file in place; the guarded query then correctly answered nothing, yet the published map
// still said voice 1 -> 101 until the file was reopened. A change committed while a map is built
// keeps it from being published.
CM_TEST(audio_bank_extract, a_warm_voice_map_follows_an_in_place_change) {
    const fs::path dir = fs::temp_directory_path() / "cm_voice_map_in_place";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    struct Cleanup {
        fs::path dir;
        ~Cleanup() {
            castlemist::db::close();
            castlemist::db::bind_archive({});
            std::error_code e;
            fs::remove_all(dir, e);
        }
    } cleanup{dir};
    const fs::path datPath = dir / "Gw2.dat";
    const fs::path index = dir / "index.db";
    // baseId 3: voice 1 says text 101; 4: voice 1 says text 900.
    write_archive(datPath, {std::vector<uint8_t>(32, 'x'), {}, txtv({{101, 1}}), txtv({{900, 1}})});
    const std::string dat = datPath.string();
    Gw2Dat loaded;
    load_dat_file(loaded, dat);
    const std::string revision = castlemist::db::archive_identity_of(loaded).to_string();
    castlemist::db::bind_archive(revision);
    std::string err;
    auto reopen = [&](const char* generation, const std::vector<uint32_t>& txtvBases) {
        castlemist::db::close();
        write_index(index, revision, generation, txtvBases);
        CHECK(castlemist::db::open(index.wstring(), err));
    };
    const std::string genKey = castlemist::db::kMetaGenerationId;

    // Generation A, warm.
    reopen("gen-a", {3});
    CHECK_EQ(voice_text_id(dat, 1), 101u);
    CHECK(voice_text_map_published(dat));
    // Another connection commits generation B in place, selecting txtv 4.
    exec_elsewhere(index, "UPDATE meta SET value='gen-b' WHERE key='" + genKey + "'; DELETE FROM entries;" + txtv_row(4));
    CHECK_FALSE(voice_text_map_published(dat));
    CHECK_EQ(voice_text_id(dat, 1), 0u);        // the open generation is gone: the index answers nothing
    CHECK_FALSE(voice_text_map_published(dat));
    reopen("gen-b", {4});
    CHECK_EQ(voice_text_id(dat, 1), 900u);

    // Rows rewritten in place under the same stamp: the map is read again from the new rows.
    reopen("gen-c", {3});
    CHECK_EQ(voice_text_id(dat, 1), 101u);
    CHECK(voice_text_map_published(dat));
    exec_elsewhere(index, "DELETE FROM entries;" + txtv_row(4));
    CHECK_FALSE(voice_text_map_published(dat));
    CHECK_EQ(voice_text_id(dat, 1), 900u);
    CHECK(voice_text_map_published(dat));

    // A commit while the map is being built (here: as the archive is loaded, after the txtv list
    // was read): the map is used for that call, and not published.
    reopen("gen-d", {3});
    Gw2Dat archive;
    load_dat_file(archive, dat);
    bool committed = false;
    const auto get_dat = [&]() -> Gw2Dat* {
        if (!committed) {
            committed = true;
            exec_elsewhere(index, "UPDATE meta SET value='gen-e' WHERE key='" + genKey + "';");
        }
        return &archive;
    };
    CHECK_EQ(voice_text_id(dat, 1, get_dat), 101u);
    CHECK(committed);
    CHECK_FALSE(voice_text_map_published(dat));
}

// Review R46c M4: the voice map is published only from a query that ran to its end, over baseIds
// that fit, under the cap, and every lookup searches a sorted map. At 01044f9 each of these
// published a map or answered wrongly: an `entries` view whose second row raises an SQLite error
// (the first row was kept and published), a baseId of 2^32 + 7 (narrowed to 7, a txtv the index
// never named), five txtv entries (the build asked for four and published without the fifth), and
// a txtv in voice order 2, 1 followed by an unreadable one (unsorted, so both lookups missed).
CM_TEST(audio_bank_extract, a_partial_or_invalid_txtv_query_is_not_published) {
    const fs::path dir = fs::temp_directory_path() / "cm_voice_map_partial";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    struct Cleanup {
        fs::path dir;
        ~Cleanup() {
            castlemist::db::close();
            castlemist::db::bind_archive({});
            std::error_code e;
            fs::remove_all(dir, e);
        }
    } cleanup{dir};
    const fs::path datPath = dir / "Gw2.dat";
    const fs::path index = dir / "index.db";
    // baseIds 3..7: voice v says text 100 * v (v = 1..5); 8: voices 2, 1 in that order;
    // 9: flagged compressed, so reading it throws; 10..22: voices 6..18.
    std::vector<std::vector<uint8_t>> rows = {std::vector<uint8_t>(32, 'x'), {}};
    for (uint32_t v = 1; v <= 5; ++v) rows.push_back(txtv({{100 * v, v}}));
    rows.push_back(txtv({{102, 2}, {101, 1}}));
    rows.push_back(std::vector<uint8_t>(4, 'x'));
    for (uint32_t v = 6; v <= 18; ++v) rows.push_back(txtv({{100 * v, v}}));
    write_archive(datPath, rows, {8});
    const std::string dat = datPath.string();
    Gw2Dat loaded;
    load_dat_file(loaded, dat);
    const std::string revision = castlemist::db::archive_identity_of(loaded).to_string();
    castlemist::db::bind_archive(revision);
    std::string err;
    auto reopen = [&](const char* generation, const std::vector<uint32_t>& txtvBases) {
        castlemist::db::close();
        write_index(index, revision, generation, txtvBases);
        CHECK(castlemist::db::open(index.wstring(), err));
    };
    auto rows_of = [&](uint64_t connection, bool& complete) {
        bool stale = false;
        return castlemist::db::query_base_ids_on(connection, "", "txtv", 64, &stale, &complete);
    };

    // A query that stops on an error after its first row: incomplete, and not published.
    castlemist::db::close();
    write_index(index, revision, "gen-err", {});
    exec_elsewhere(index, "ALTER TABLE entries RENAME TO entries_t;"
                          "INSERT INTO entries_t VALUES (3,'packfile','txtv','','PF',0,0,0,0,0,0);"
                          "INSERT INTO entries_t VALUES (4,'packfile','txtv','','PF',0,0,0,0,0,0);"
                          "CREATE VIEW entries AS SELECT base_id, type, CASE WHEN base_id = 4 THEN"
                          " abs(-9223372036854775807 - 1) ELSE container END AS container, error, magic, size,"
                          " size_stripped, size_final, uncompressed_size, comp_flag, actually_compressed FROM entries_t;");
    CHECK(castlemist::db::open(index.wstring(), err));
    bool complete = true;
    const std::vector<uint32_t> first = rows_of(castlemist::db::connection_state().connection, complete);
    CHECK_FALSE(complete);
    CHECK(first.size() <= 1);
    CHECK_EQ(voice_text_id(dat, 1), first.empty() ? 0u : 100u);
    CHECK_FALSE(voice_text_map_published(dat));

    // 2^32 + 7: not narrowed to 7.
    reopen("gen-wide", {});
    castlemist::db::close();
    exec_elsewhere(index, "INSERT INTO entries VALUES (4294967303,'packfile','txtv','','PF',0,0,0,0,0,0);");
    CHECK(castlemist::db::open(index.wstring(), err));
    complete = true;
    CHECK(rows_of(castlemist::db::connection_state().connection, complete).empty());
    CHECK_FALSE(complete);
    CHECK_EQ(voice_text_id(dat, 5), 0u);
    CHECK_FALSE(voice_text_map_published(dat));

    // Five txtv entries: all read, published.
    reopen("gen-five", {3, 4, 5, 6, 7});
    CHECK_EQ(voice_text_id(dat, 5), 500u);
    CHECK_EQ(voice_text_id(dat, 1), 100u);
    CHECK(voice_text_map_published(dat));
    // More than the build reads (kVoiceMapMaxTxtv): what it read answers, but it is not published.
    std::vector<uint32_t> many = {3, 4, 5, 6, 7};
    for (uint32_t b = 10; b <= 22; ++b) many.push_back(b);
    CHECK(many.size() > size_t(kVoiceMapMaxTxtv));
    reopen("gen-many", many);
    CHECK_EQ(voice_text_id(dat, 1), 100u);
    CHECK_FALSE(voice_text_map_published(dat));

    // Voices 2, 1, then an entry that throws when read: what was read is sorted before any lookup.
    reopen("gen-throw", {8, 9});
    CHECK_EQ(voice_text_id(dat, 1), 101u);
    CHECK_EQ(voice_text_id(dat, 2), 102u);
    CHECK_FALSE(voice_text_map_published(dat));
}

namespace {

/// @brief ABIX / BIDX: one language whose bank list names @p banks (0 = none). @p bidxSize, when
/// nonzero, overrides the BIDX chunk's size (20: the chunk ends right after its root).
std::vector<uint8_t> bank_index(const std::vector<uint32_t>& banks, uint32_t bidxSize = 0) {
    Pf p("ABIX", "BIDX", 0);
    const size_t langs = p.array_ptr(1);
    p.point(langs, p.b.size());
    const size_t names = p.array_ptr(uint32_t(banks.size()));
    p.point(names, p.b.size());
    std::vector<size_t> ptrs;
    for (size_t i = 0; i < banks.size(); ++i) { ptrs.push_back(p.b.size()); p.zeros(8); }
    for (size_t i = 0; i < banks.size(); ++i) {
        if (!banks[i]) continue;
        const int64_t rel = int64_t(p.b.size()) - int64_t(ptrs[i]);
        for (int k = 0; k < 8; ++k) p.b[ptrs[i] + size_t(k)] = uint8_t(uint64_t(rel) >> (8 * k));
        p.u16(uint16_t(0x100 + (banks[i] - 1) % 0xFF00));
        p.u16(uint16_t(0x100 + (banks[i] - 1) / 0xFF00));
    }
    std::vector<uint8_t> out = p.finish();
    if (bidxSize) put_u32(out, 12 + 4, bidxSize);
    return out;
}

} // namespace

// Review R46c (low): the browser's BIDX summary reads each level inside the BIDX chunk, through the
// same reader as voice-export. At 01044f9, given a BIDX chunk cut to its 20-byte root, the summary
// still printed a language, two bank positions and fileId 6100 from outside the chunk, where
// voice-export refused the language array.
CM_TEST(audio_bank_extract, the_bank_index_summary_reads_only_inside_its_chunk) {
    const std::vector<uint8_t> good = bank_index({0, 6100});
    const std::wstring s = parse_abix_summary(good);
    CHECK(s.find(L"fileId 6100") != std::wstring::npos);
    CHECK(s.find(L"2 bank file(s)") != std::wstring::npos);
    // The shared reader, level by level.
    au::BankIndex ix;
    std::string why;
    CHECK(au::openBankIndex(good.data(), good.size(), ix, why));
    CHECK_EQ(ix.languages, 1u);
    uint32_t banks = 0, fid = 1;
    size_t names = 0;
    CHECK(au::bankIndexList(ix, 0, banks, names, why));
    CHECK_EQ(banks, 2u);
    CHECK(au::bankIndexFileId(ix, names, 0, fid));
    CHECK_EQ(fid, 0u);
    CHECK(au::bankIndexFileId(ix, names, 1, fid));
    CHECK_EQ(fid, 6100u);
    CHECK_FALSE(au::bankIndexList(ix, 1, banks, names, why));
    CHECK_EQ(why, std::string("no such language in the bank index"));

    const std::vector<uint8_t> cut = bank_index({0, 6100}, 20);
    CHECK_FALSE(au::openBankIndex(cut.data(), cut.size(), ix, why));
    CHECK_EQ(why, std::string("the bank index's language array is outside its BIDX chunk"));
    const std::wstring t = parse_abix_summary(cut);
    CHECK(t.find(L"fileId") == std::wstring::npos);
    CHECK(t.find(L"outside its BIDX chunk") != std::wstring::npos);
}
