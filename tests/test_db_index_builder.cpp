/// @file
/// @brief Data-free tests for index generations (N10) and their durability (N9).
///
/// Every test writes a tiny synthetic Gw2.dat (same layout as tests/tools/
/// test_gw2dat_ids.py builds), indexes it with the real builder, and checks what is
/// published at the output path -- and what is not -- across cancellation, injected
/// SQL failures, archive changes, readers holding the file, and a build stopped at
/// each step of publication and then run again.

#include "test_framework.h"

#include "castlemist/core/text.h"
#include "castlemist/db/archive_identity.h"
#include "castlemist/db/fact_filter.h"
#include "castlemist/db/index_builder.h"
#include "castlemist/db/index_db.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/native/cmp_compress_method0.hpp"
#include "castlemist/native/cmp_decompress_method0.hpp"

#include "sqlite3.h"

#include <nlohmann/json.hpp>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using namespace castlemist::db;

/// CHECK with a message saying which case of a loop failed.
#define CHECK_MSG(expr, msg) \
    do { \
        if (!(expr)) ::castlemist::test::fail(__FILE__, __LINE__, std::string(msg)); \
    } while (0)

namespace {

// ---- a synthetic archive

/// One MFT row. Row r holds baseId r + 1; row 1 is the file-id table.
struct Row {
    std::string payload;  ///< Ignored for row 1.
    uint32_t crc = 0;     ///< The MFT's CRC field: part of every row fingerprint.
    uint16_t compression_flag = 0;
    bool empty_entry = false;  ///< A size-0 MFT row, with no CRC block on disk.
};

struct Archive {
    std::vector<Row> rows;
    std::vector<std::pair<uint32_t, uint32_t>> table;  ///< (fileId, baseId)
    /// Header, MFT, then the payloads (the retail order is payloads first). Truncating
    /// such a file cuts the last payload short and leaves the MFT readable.
    bool mft_first = false;
    int bad_crc_row = -1;  ///< this row's stored CRC32C is wrong
};

std::string bytes(const char* s, size_t n) { return std::string(s, n); }

/// A packfile with container MODL and one GEOM chunk of version 3.
std::string packfile() {
    std::string p = bytes("PF\x01\x00\x00\x00\x0c\x00MODL", 12);
    p += bytes("GEOM\x04\x00\x00\x00\x03\x00\x00\x00", 12);
    return p;
}

/// baseIds 1..6: texture, table, packfile, riff, strs, packfile.
Archive v1() {
    Archive a;
    a.rows = {{"ATEXDXT5" + std::string(24, '\0')}, {""},
              {packfile()},
              {"RIFF" + std::string(28, '\0')},
              {"strs" + std::string(28, '\0')},
              {packfile()}};
    a.table = {{7001, 4}, {7002, 5}, {7003, 6}, {7004, 3}, {9009, 9}};
    return a;
}

template <typename T> void put(std::string& out, T v) {
    for (size_t i = 0; i < sizeof(T); ++i) out.push_back(static_cast<char>(static_cast<uint64_t>(v) >> (8 * i)));
}

/// The payload as the archive stores it, with CRC32C framing.
std::string framed(const std::string& content) {
    const auto raw = castlemist::cmp::add_crc32_framing(
        {reinterpret_cast<const uint8_t*>(content.data()), content.size()});
    return {raw.begin(), raw.end()};
}

void write_archive(const fs::path& path, const Archive& a) {
    std::string table;
    for (const auto& [f, b] : a.table) {
        put<uint32_t>(table, f);
        put<uint32_t>(table, b);
    }
    const uint32_t header_size = 40;
    const uint32_t mft_size = static_cast<uint32_t>(24 + 24 * a.rows.size());
    const uint64_t blobs_at = a.mft_first ? header_size + mft_size : header_size;
    std::string blobs;
    std::vector<std::pair<uint64_t, uint32_t>> at;
    for (size_t r = 0; r < a.rows.size(); ++r) {
        // Ordinary entries carry their CRC32C framing; the file-id table is stored raw.
        std::string raw;
        if (r == 1) raw = table;
        else if (!a.rows[r].empty_entry) raw = framed(a.rows[r].payload);
        if (static_cast<int>(r) == a.bad_crc_row) raw.back() ^= 0x5A;
        at.emplace_back(blobs_at + blobs.size(), static_cast<uint32_t>(raw.size()));
        blobs += raw;
    }
    std::string mft = "Mft\x1a";
    put<uint64_t>(mft, 0);
    put<uint32_t>(mft, static_cast<uint32_t>(a.rows.size() + 1));
    put<uint32_t>(mft, 0);
    put<uint32_t>(mft, 0);
    for (size_t r = 0; r < a.rows.size(); ++r) {
        put<uint64_t>(mft, at[r].first);
        put<uint32_t>(mft, at[r].second);
        put<uint16_t>(mft, a.rows[r].compression_flag);
        put<uint16_t>(mft, 0);  // entry flag
        put<uint32_t>(mft, 0);  // counter
        put<uint32_t>(mft, a.rows[r].crc);
    }
    std::string header;
    put<uint8_t>(header, 151);
    header += "AN\x1a";
    put<uint32_t>(header, header_size);
    put<uint32_t>(header, 0);
    put<uint32_t>(header, 0x10000);
    put<uint32_t>(header, 0);
    put<uint32_t>(header, 0);
    put<uint64_t>(header, a.mft_first ? header_size : header_size + blobs.size());
    put<uint32_t>(header, static_cast<uint32_t>(mft.size()));
    put<uint32_t>(header, 0);
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (a.mft_first) f << header << mft << blobs;
    else f << header << blobs << mft;
}

ArchiveIdentity identity_of(const fs::path& dat) {
    Gw2Dat d;
    load_dat_file(d, dat.string());
    return archive_identity_of(d);
}

// ---- reading what was published

std::string utf8(const fs::path& p) {
    const std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

struct Peek {
    bool ok = false;
    std::map<std::string, std::string> meta;
    long long entries = -1, chunks = -1, file_ids = -1;
    std::map<long long, long long> mapping;  // fileId -> baseId
    std::set<long long> chunk_bases;
    long long max_base = -1;
    std::string fingerprint3;  // baseId 3's row fingerprint
};

/// Reads @p p through a private read-only connection.
Peek peek(const fs::path& p) {
    Peek k;
    if (!fs::exists(p)) return k;
    sqlite3* db = nullptr;
    if (sqlite3_open_v2(utf8(p).c_str(), &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
        sqlite3_close(db);
        return k;
    }
    auto each = [&](const char* sql, auto&& fn) {
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(db, sql, -1, &st, nullptr) == SQLITE_OK)
            while (sqlite3_step(st) == SQLITE_ROW) fn(st);
        sqlite3_finalize(st);
    };
    auto text = [](sqlite3_stmt* st, int i) {
        const unsigned char* t = sqlite3_column_text(st, i);
        return std::string(t ? reinterpret_cast<const char*>(t) : "");
    };
    each("SELECT key, value FROM meta", [&](sqlite3_stmt* st) { k.meta[text(st, 0)] = text(st, 1); });
    each("SELECT COUNT(*), MAX(base_id) FROM entries", [&](sqlite3_stmt* st) {
        k.entries = sqlite3_column_int64(st, 0);
        k.max_base = sqlite3_column_int64(st, 1);
    });
    each("SELECT COUNT(*) FROM chunks", [&](sqlite3_stmt* st) { k.chunks = sqlite3_column_int64(st, 0); });
    each("SELECT DISTINCT base_id FROM chunks", [&](sqlite3_stmt* st) { k.chunk_bases.insert(sqlite3_column_int64(st, 0)); });
    each("SELECT file_id, base_id FROM file_ids", [&](sqlite3_stmt* st) {
        k.mapping[sqlite3_column_int64(st, 0)] = sqlite3_column_int64(st, 1);
    });
    k.file_ids = static_cast<long long>(k.mapping.size());
    each("SELECT fingerprint FROM entries WHERE base_id=3", [&](sqlite3_stmt* st) { k.fingerprint3 = text(st, 0); });
    k.ok = sqlite3_close(db) == SQLITE_OK && k.entries >= 0;
    return k;
}

/// File names in @p dir, sorted.
std::vector<std::string> listing(const fs::path& dir) {
    std::vector<std::string> out;
    for (const auto& e : fs::directory_iterator(dir)) out.push_back(utf8(e.path().filename()));
    std::sort(out.begin(), out.end());
    return out;
}

/// A clean directory with the archive at synth.dat, removed at scope exit.
struct Sandbox {
    fs::path dir, dat, db;
    explicit Sandbox(const std::string& name) {
        dir = fs::current_path() / ("cm_index_gen_" + name);
        castlemist::db::close();
        castlemist::db::bind_archive("");
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir);
        dat = dir / "synth.dat";
        db = dir / "gw2_index.db";
    }
    ~Sandbox() {
        castlemist::db::close();
        castlemist::db::bind_archive("");
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
    fs::path working() const { return fs::path(utf8(db) + ".working"); }
    BuildOptions options(const BuildTestHooks* hooks = nullptr) const {
        BuildOptions o;
        o.dat_path = dat.string();
        o.db_path = utf8(db);
        o.threads = 1;
        o.hooks = hooks;
        return o;
    }
    BuildResult build(const BuildTestHooks* hooks = nullptr, const std::atomic<bool>* cancel = nullptr,
                      bool full = false) const {
        BuildOptions o = options(hooks);
        o.full = full;
        return build_index(o, nullptr, cancel);
    }
};

bool published_is(const Peek& k, const ArchiveIdentity& id) {
    return k.ok && k.meta.count("generation_state") && k.meta.at("generation_state") == "complete" &&
           k.meta.count("archive_revision") && k.meta.at("archive_revision") == id.to_string() &&
           k.entries == static_cast<long long>(id.entries);
}

/// v1 with row 6 removed, the mapping rotated across unchanged entries, and baseId 3
/// changed (another CRC: same bytes, different fingerprint).
Archive v2() {
    Archive a = v1();
    a.rows.pop_back();
    a.rows[2].crc = 0x1234;
    a.table = {{7001, 5}, {7002, 4}, {7003, 3}, {7004, 1}, {9009, 9}};
    return a;
}

/// v2 with baseId 4 changed again.
Archive v3() {
    Archive a = v2();
    a.rows[3].crc = 0x77;
    return a;
}

} // namespace

// ---- identity

CM_TEST(index_generation, sha256_matches_the_standard_vectors) {
    CHECK_EQ(sha256_hex("", 0), std::string("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    CHECK_EQ(sha256_hex("abc", 3), std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    const std::string m(1000000, 'a');
    CHECK_EQ(sha256_hex(m.data(), m.size()),
             std::string("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
}

CM_TEST(index_generation, archive_identity_tracks_rows_and_mapping_only) {
    Sandbox s("identity");
    write_archive(s.dat, v1());
    const ArchiveIdentity a = identity_of(s.dat);
    CHECK(a.valid());
    CHECK_EQ(a.entries, uint64_t{6});
    CHECK_EQ(a.file_ids, uint64_t{5});  // 9009 -> 9 has no MFT row, but stays mapped ("found, not valid")
    CHECK(ArchiveIdentity::parse(a.to_string()) == a);
    CHECK_FALSE(ArchiveIdentity::parse("cmrev1:6:5:xyz").has_value());

    // Same rows, the mapping moved between two unchanged entries: a different revision.
    Archive moved = v1();
    moved.table[0].second = 5;
    moved.table[1].second = 4;
    write_archive(s.dat, moved);
    CHECK_FALSE(identity_of(s.dat) == a);

    // One row's CRC: a different revision.
    Archive crc = v1();
    crc.rows[3].crc = 9;
    write_archive(s.dat, crc);
    CHECK_FALSE(identity_of(s.dat) == a);

    // Payload bytes the MFT does not describe differently: the same revision (the index
    // is a function of the MFT and the mapping, which is what the revision hashes).
    write_archive(s.dat, v1());
    CHECK(identity_of(s.dat) == a);
}

// ---- building and publishing

CM_TEST(index_generation, stored_sizes_match_decoded_bytes_and_index) {
    Sandbox s("stored_sizes");
    struct Sizes { uint32_t framed, payload; };
    constexpr uint32_t block = CHUNK_SIZE;
    constexpr Sizes sizes[] = {
        {0, 0},
        {4, 0},
        {block - 1, block - 5},
        {block, block - 4},
        {block + 5, block - 3},  // First size with a payload byte in the second block.
        {100000, 99992},
        {2 * block, 2 * block - 8},
        {3 * block, 3 * block - 12},
    };
    Archive a;
    a.rows.resize(2);  // Test entries start after the file-id table at row 1.
    for (const auto& size : sizes) {
        a.rows.push_back({std::string(size.payload, 'x'), 0, 0, size.framed == 0});
    }
    write_archive(s.dat, a);

    Gw2Dat dat;
    load_dat_file(dat, s.dat.string());
    CHECK_EQ(dat.mft_data_list.size(), a.rows.size());
    for (size_t i = 0; i < std::size(sizes); ++i) {
        const MftData& e = dat.mft_data_list[i + 2];
        CHECK_EQ(e.size, sizes[i].framed);
        CHECK_EQ(e.uncompressed_size, sizes[i].payload);
        CHECK_EQ(size_t(e.uncompressed_size), castlemist::cmp::unframed_size(e.size));
        const auto raw = read_entry_bytes(dat.file_info.file_path, e);
        const auto decoded = castlemist::cmp::decode_entry(raw, e.compression_flag != 0);
        CHECK_EQ(decoded.size(), size_t(e.uncompressed_size));
    }

    CHECK(s.build().outcome == BuildOutcome::Completed);
    sqlite3* handle = nullptr;
    const int opened = sqlite3_open_v2(utf8(s.db).c_str(), &handle, SQLITE_OPEN_READONLY, nullptr);
    const std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(handle, sqlite3_close);
    CHECK_EQ(opened, SQLITE_OK);
    sqlite3_stmt* stmt = nullptr;
    const int prepared = sqlite3_prepare_v2(db.get(),
        "SELECT mft_usize, uncompressed_size FROM entries WHERE base_id >= 3 ORDER BY base_id",
        -1, &stmt, nullptr);
    const std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> rows(stmt, sqlite3_finalize);
    CHECK_EQ(prepared, SQLITE_OK);
    for (const auto& size : sizes) {
        CHECK_EQ(sqlite3_step(rows.get()), SQLITE_ROW);
        CHECK_EQ(sqlite3_column_int64(rows.get(), 0), sqlite3_int64(size.payload));
        CHECK_EQ(sqlite3_column_int64(rows.get(), 1), sqlite3_int64(size.payload));
    }
    CHECK_EQ(sqlite3_step(rows.get()), SQLITE_DONE);
}

CM_TEST(index_generation, a_build_publishes_one_self_contained_complete_file) {
    Sandbox s("publish");
    write_archive(s.dat, v1());
    const BuildResult r = s.build();
    CHECK(r.outcome == BuildOutcome::Completed);
    CHECK_EQ(r.message, std::string());
    // Nothing but the archive and the index: no working file, no -wal/-shm.
    CHECK(listing(s.dir) == std::vector<std::string>({"gw2_index.db", "synth.dat"}));

    const Peek k = peek(s.db);
    CHECK(published_is(k, identity_of(s.dat)));
    CHECK_EQ(k.meta.at("schema_version"), std::string("2"));
    CHECK_EQ(k.meta.at("mft_entries"), std::string("6"));
    CHECK(k.meta.count("dat_fingerprint") == 1);  // still written for older readers
    CHECK_EQ(k.mapping.size(), size_t{5});        // 9009 -> 9 included: the same mapping as native (R20 #7)
    CHECK_EQ(k.mapping.at(7001), 4LL);
    CHECK(k.chunk_bases == std::set<long long>({3, 6}));

    // Rollback journal: the published file needs no WAL beside it.
    std::ifstream f(s.db, std::ios::binary);
    char h[20] = {};
    f.read(h, sizeof h);
    CHECK_EQ(int(h[18]), 1);
    CHECK_EQ(int(h[19]), 1);

    // Same archive again: nothing to do, still complete.
    CHECK(s.build().outcome == BuildOutcome::Completed);
    CHECK(published_is(peek(s.db), identity_of(s.dat)));
    CHECK(listing(s.dir) == std::vector<std::string>({"gw2_index.db", "synth.dat"}));
}

CM_TEST(index_generation, a_rebuild_removes_rows_and_remaps_unchanged_entries) {
    Sandbox s("reconcile");
    write_archive(s.dat, v1());
    CHECK(s.build().ok());
    const std::string fp3_before = peek(s.db).fingerprint3;

    write_archive(s.dat, v2());
    const BuildResult r = s.build();
    CHECK(r.outcome == BuildOutcome::Completed);
    const Peek k = peek(s.db);
    CHECK(published_is(k, identity_of(s.dat)));
    CHECK_EQ(k.entries, 5LL);
    CHECK_EQ(k.max_base, 5LL);
    CHECK(k.chunk_bases == std::set<long long>({3}));  // baseId 6's chunks went with it
    // The mapping moved across entries whose rows were skipped as unchanged.
    CHECK_EQ(k.mapping.at(7001), 5LL);
    CHECK_EQ(k.mapping.at(7002), 4LL);
    CHECK_EQ(k.mapping.at(7003), 3LL);
    CHECK_EQ(k.mapping.at(7004), 1LL);
    CHECK_EQ(k.mapping.size(), size_t{5});
    CHECK(k.fingerprint3 != fp3_before);  // the changed row was re-read
}

CM_TEST(index_generation, cancelling_leaves_the_published_index_untouched_and_resumes) {
    Sandbox s("cancel");
    write_archive(s.dat, v1());
    CHECK(s.build().ok());
    const ArchiveIdentity id1 = identity_of(s.dat);

    write_archive(s.dat, v2());
    std::atomic<bool> cancel{true};  // requested before the end: never a success
    BuildTestHooks h;
    h.batch_rows = 1;
    const BuildResult r = s.build(&h, &cancel, /*full=*/true);
    CHECK(r.outcome == BuildOutcome::Cancelled);
    CHECK_FALSE(r.message.empty());
    CHECK(published_is(peek(s.db), id1));       // the last complete index, as it was
    CHECK(fs::exists(s.working()));             // the resumable working generation
    CHECK_EQ(peek(s.working()).meta.at("generation_state"), std::string("working"));
    CHECK(peek(s.working()).meta.count("dat_fingerprint") == 0);  // no stamp an old reader could trust

    cancel = false;
    CHECK(s.build(&h, &cancel).outcome == BuildOutcome::Completed);
    CHECK(published_is(peek(s.db), identity_of(s.dat)));
    CHECK_FALSE(fs::exists(s.working()));
}

/// Every index of the database at @p p, by name.
std::set<std::string> index_names(const fs::path& p) {
    std::set<std::string> out;
    sqlite3* db = nullptr;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_open_v2(utf8(p).c_str(), &db, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK &&
        sqlite3_prepare_v2(db, "SELECT name FROM sqlite_master WHERE type='index' AND sql IS NOT NULL", -1, &st,
                           nullptr) == SQLITE_OK)
        while (sqlite3_step(st) == SQLITE_ROW)
            out.insert(reinterpret_cast<const char*>(sqlite3_column_text(st, 0)));
    sqlite3_finalize(st);
    sqlite3_close(db);
    return out;
}

// The indexes only readers use are made at the end: a finished index has all of them however
// it was built, and a build that stopped early has not paid for them.
CM_TEST(index_generation, a_finished_index_has_every_reader_index) {
    const std::set<std::string> all = {
        "ix_chunks_base", "ix_chunks_fourcc", "ix_entries_container", "ix_entries_type", "ix_entry_links_file",
        "ix_fileids_base", "ix_manifest_models_file", "ix_map_models_base", "ix_map_models_model_map",
        "ix_materials_shader", "ix_model_looks_look", "ix_model_materials_file", "ix_model_textures_base_tex", "ix_model_textures_tex_base", "ix_texture_flags",
        "ix_texture_fourcc"};
    Sandbox s("reader_indexes");
    write_archive(s.dat, v1());
    std::atomic<bool> cancel{true};
    CHECK(s.build(nullptr, &cancel).outcome == BuildOutcome::Cancelled);
    CHECK_EQ(index_names(s.working()).count("ix_entries_type"), size_t(0));
    CHECK(s.build().ok());  // resumed
    CHECK(index_names(s.db) == all);
    write_archive(s.dat, v2());
    CHECK(s.build().ok());  // seeded from the published one
    CHECK(index_names(s.db) == all);
    CHECK(s.build(nullptr, nullptr, /*full=*/true).ok());
    CHECK(index_names(s.db) == all);
}

// The one-pass table gives what a lookup of each entry gives.
CM_TEST(index_generation, the_container_table_agrees_with_lookup) {
    Sandbox s("container_table");
    write_archive(s.dat, v1());
    CHECK(s.build().ok());
    std::string err;
    CHECK(castlemist::db::open(s.db.wstring(), err));
    const castlemist::db::ContainerTable t = castlemist::db::load_containers();
    size_t with = 0;
    for (uint32_t b = 0; b < 40; ++b) {
        CHECK_EQ(t[b], castlemist::db::lookup(b).container);
        with += !t[b].empty();
        const auto row = castlemist::db::lookup(b);
        CHECK_EQ(t.find(b).has_value(), row.found);   // no container is not the same as no entry
        if (row.found) CHECK_EQ(*t.find(b), row.container);
    }
    CHECK(with > 0);
    CHECK_EQ(t[0xFFFFFFFFu], std::string());
    CHECK(!t.find(0xFFFFFFFFu).has_value());
    castlemist::db::close();
}

// A stored entry of several 64 KB blocks loses each block's checksum and nothing else: its
// last chunk still says how long the whole file is.
CM_TEST(index_generation, a_stored_entry_of_many_blocks_keeps_its_content) {
    for (const size_t size : {size_t(0xFFF0), size_t(0xFFFC), size_t(0xFFFD), size_t(0x1FFF8), size_t(0x30000)}) {
        Sandbox s("many_blocks");
        std::string p = bytes("PF\x01\x00\x00\x00\x0c\x00MODL", 12);
        for (const size_t body : {size / 2, size - size / 2}) {  // the second chunk's header sits past the first
            p += "GEOM";
            put<uint32_t>(p, static_cast<uint32_t>(body));
            p += bytes("\x03\x00", 2) + std::string(body - 2, 'x');
        }
        Archive a = v1();
        a.rows[2].payload = p;
        write_archive(s.dat, a);
        CHECK(s.build().ok());
        const Peek k = peek(s.db);
        CHECK_EQ(k.chunks, 3LL);  // two here, one of row 6
    }
}

CM_TEST(index_generation, a_cancelled_first_build_publishes_nothing) {
    Sandbox s("cancel_first");
    write_archive(s.dat, v1());
    std::atomic<bool> cancel{true};
    CHECK(s.build(nullptr, &cancel).outcome == BuildOutcome::Cancelled);
    CHECK_FALSE(fs::exists(s.db));
}

CM_TEST(index_generation, a_failed_batch_rolls_back_and_earlier_batches_resume) {
    Sandbox s("batch");
    write_archive(s.dat, v1());
    BuildTestHooks h;
    h.batch_rows = 2;
    int inserts = 0;
    h.fail = [&](const char* site) { return std::strcmp(site, "insert_entry") == 0 && ++inserts == 4; };
    const BuildResult r = s.build(&h);
    CHECK(r.outcome == BuildOutcome::Failed);
    CHECK(r.message.find("insert_entry") != std::string::npos);
    CHECK_FALSE(fs::exists(s.db));
    // Rows 1-2 were one committed batch; row 3 was in the failed batch with row 4.
    CHECK_EQ(peek(s.working()).entries, 2LL);

    CHECK(s.build().ok());
    CHECK(published_is(peek(s.db), identity_of(s.dat)));
}

CM_TEST(index_generation, every_checked_write_failure_keeps_the_last_complete_index) {
    const char* sites[] = {"open_working", "journal_wal",    "synchronous",       "schema",
                           "begin_working", "write_meta",    "commit_working",    "load_fingerprints",
                           "prepare",       "begin_batch",   "bind_entry",        "insert_entry",
                           "delete_chunks", "bind_chunk",    "insert_chunk",      "commit_batch",
                           "begin_complete", "reconcile_rows", "reconcile_file_ids", "insert_file_id",
                           "verify",        "commit_complete", "checkpoint",      "journal_delete",
                           "close",         "open_target",   "target_journal_delete", "rename"};
    for (const char* site : sites) {
        Sandbox s(std::string("fail_") + site);
        write_archive(s.dat, v1());
        CHECK(s.build().ok());
        const ArchiveIdentity id1 = identity_of(s.dat);
        // A WAL-mode target, so the target sites are reached too.
        {
            sqlite3* db = nullptr;
            CHECK(sqlite3_open_v2(utf8(s.db).c_str(), &db, SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK);
            CHECK(sqlite3_exec(db, "PRAGMA journal_mode=WAL", nullptr, nullptr, nullptr) == SQLITE_OK);
            CHECK(sqlite3_close(db) == SQLITE_OK);
        }
        write_archive(s.dat, v2());
        BuildTestHooks h;
        bool fired = false;
        h.fail = [&](const char* at) {
            if (fired || std::strcmp(at, site) != 0) return false;
            fired = true;
            return true;
        };
        const BuildResult r = s.build(&h);
        if (!fired) {
            CHECK_MSG(false, std::string("site never reached: ") + site);
            continue;
        }
        CHECK_MSG(r.outcome != BuildOutcome::Completed, std::string("a failure at ") + site + " was reported as success");
        const Peek k = peek(s.db);
        CHECK_MSG(published_is(k, id1), std::string("the published index changed after a failure at ") + site);
        // Recovery: the same build again, without the failure.
        const BuildResult again = s.build();
        CHECK_MSG(again.outcome == BuildOutcome::Completed, std::string("no recovery after ") + site + ": " + again.message);
        CHECK(published_is(peek(s.db), identity_of(s.dat)));
        CHECK_FALSE(fs::exists(s.working()));
    }
}

CM_TEST(index_generation, an_archive_that_changes_mid_build_is_not_published) {
    Sandbox s("midpatch");
    write_archive(s.dat, v1());
    CHECK(s.build().ok());
    const ArchiveIdentity id1 = identity_of(s.dat);
    write_archive(s.dat, v2());
    BuildTestHooks h;
    h.stop = [&](const char* step) {
        if (std::strcmp(step, "before_complete") == 0) write_archive(s.dat, v3());  // the game patches
        return false;
    };
    const BuildResult r = s.build(&h);
    CHECK(r.outcome == BuildOutcome::Failed);
    CHECK(r.message.find("changed") != std::string::npos);
    CHECK(published_is(peek(s.db), id1));
    CHECK_FALSE(fs::exists(s.working()));  // read under a moving archive: discarded

    CHECK(s.build().ok());
    CHECK(published_is(peek(s.db), identity_of(s.dat)));
}

CM_TEST(index_generation, a_complete_working_index_is_revalidated_before_publication) {
    Sandbox s("revalidate");
    write_archive(s.dat, v1());
    CHECK(s.build().ok());
    const ArchiveIdentity id1 = identity_of(s.dat);
    write_archive(s.dat, v2());
    BuildTestHooks h;
    h.stop = [](const char* step) { return std::strcmp(step, "before_revalidate") == 0; };
    CHECK(s.build(&h).outcome == BuildOutcome::Failed);  // "crashed" with a complete working index
    write_archive(s.dat, v3());                           // and then the game patched

    const BuildResult p = publish_index(utf8(s.db), s.dat.string());
    CHECK(p.outcome == BuildOutcome::Failed);
    CHECK(p.message.find("changed") != std::string::npos);
    CHECK(published_is(peek(s.db), id1));

    // Running the build again resumes the working index against the new revision.
    CHECK(s.build().ok());
    CHECK(published_is(peek(s.db), identity_of(s.dat)));
}

CM_TEST(index_generation, a_build_stopped_at_any_step_of_publication_recovers_on_the_next_run) {
    const char* steps[] = {"before_complete", "before_revalidate", "before_prepare_target", "before_rename",
                           "after_rename"};
    for (const char* step : steps) {
        Sandbox s(std::string("stop_") + step);
        write_archive(s.dat, v1());
        CHECK(s.build().ok());
        const ArchiveIdentity id1 = identity_of(s.dat);
        write_archive(s.dat, v2());
        const ArchiveIdentity id2 = identity_of(s.dat);

        BuildTestHooks h;
        h.stop = [&](const char* at) { return std::strcmp(at, step) == 0; };
        CHECK(s.build(&h).outcome == BuildOutcome::Failed);
        // Whatever moment it stopped at, the published path holds one whole generation.
        const Peek k = peek(s.db);
        const bool renamed = std::strcmp(step, "after_rename") == 0;
        CHECK_MSG(published_is(k, renamed ? id2 : id1), std::string("published index after stopping at ") + step);

        // Reopen: the reader sees a complete index, of the revision it really is.
        std::string err;
        CHECK(castlemist::db::open(s.db.wstring(), err));
        CHECK(castlemist::db::status().generation == IndexGeneration::Complete);
        CHECK_EQ(castlemist::db::status().revision, (renamed ? id2 : id1).to_string());
        castlemist::db::close();

        // The next run finishes the job.
        CHECK_MSG(s.build().outcome == BuildOutcome::Completed, std::string("recovery after ") + step);
        CHECK(published_is(peek(s.db), id2));
        CHECK(listing(s.dir) == std::vector<std::string>({"gw2_index.db", "synth.dat"}));
    }
}

CM_TEST(index_generation, an_open_reader_defers_publication_until_it_closes) {
    Sandbox s("reader");
    write_archive(s.dat, v1());
    CHECK(s.build().ok());
    const ArchiveIdentity id1 = identity_of(s.dat);
    write_archive(s.dat, v2());

    std::string err;
    CHECK(castlemist::db::open(s.db.wstring(), err));  // the app has the index open
    const BuildResult r = s.build();
    CHECK(r.outcome == BuildOutcome::PendingPromotion);
    CHECK(r.message.find("in use") != std::string::npos);
    CHECK(published_is(peek(s.db), id1));
    CHECK_EQ(peek(s.working()).meta.at("generation_state"), std::string("complete"));

    castlemist::db::close();
    // Publishing re-reads no rows: the working index is already complete.
    size_t processed = 99;
    BuildOptions o = s.options();
    const BuildResult again =
        build_index(o, [&](const BuildProgress& p) { if (!p.loading_mft) processed = p.processed; }, nullptr);
    CHECK(again.outcome == BuildOutcome::Completed);
    CHECK_EQ(processed, size_t{0});
    CHECK(published_is(peek(s.db), identity_of(s.dat)));
    CHECK(listing(s.dir) == std::vector<std::string>({"gw2_index.db", "synth.dat"}));
}

CM_TEST(index_generation, a_hot_wal_beside_an_old_index_is_folded_in_before_replacement) {
    Sandbox s("hotwal");
    write_archive(s.dat, v1());
    CHECK(s.build().ok());
    // An older build left the index in WAL mode with committed frames still in its -wal
    // (a crash before checkpoint). Capture such a -wal and put it back after closing.
    const fs::path wal = fs::path(utf8(s.db) + "-wal"), saved = s.dir / "saved-wal";
    {
        sqlite3* db = nullptr;
        CHECK(sqlite3_open_v2(utf8(s.db).c_str(), &db, SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK);
        CHECK(sqlite3_exec(db, "PRAGMA journal_mode=WAL; PRAGMA wal_autocheckpoint=0;"
                               "INSERT INTO meta VALUES('hot','1');", nullptr, nullptr, nullptr) == SQLITE_OK);
        CHECK(fs::exists(wal));
        fs::copy_file(wal, saved);
        CHECK(sqlite3_close(db) == SQLITE_OK);
    }
    fs::copy_file(saved, wal, fs::copy_options::overwrite_existing);
    fs::remove(saved);

    write_archive(s.dat, v2());
    // Just before the rename: the hot WAL was recovered into the OLD file (its frame is
    // there) and is gone from disk, so it cannot be applied to the new one.
    BuildTestHooks h;
    bool looked = false;
    h.stop = [&](const char* step) {
        if (std::strcmp(step, "before_rename") != 0) return false;
        looked = true;
        CHECK(peek(s.db).meta.count("hot") == 1);
        CHECK_FALSE(fs::exists(wal));
        CHECK_FALSE(fs::exists(fs::path(utf8(s.db) + "-shm")));
        return false;
    };
    CHECK(s.build(&h).outcome == BuildOutcome::Completed);
    CHECK(looked);
    const Peek k = peek(s.db);
    CHECK(published_is(k, identity_of(s.dat)));
    CHECK(listing(s.dir) == std::vector<std::string>({"gw2_index.db", "synth.dat"}));
}

// Its sound rows are reused; only those an unknown sniffer may have typed differently
// are read again (review R45 M1): here the RIFF (baseId 4) and the binary file-id table (2).
CM_TEST(index_generation, a_legacy_index_is_upgraded_re_reading_only_what_the_sniffer_may_change) {
    Sandbox s("legacy");
    write_archive(s.dat, v1());
    CHECK(s.build().ok());
    // Make it look like the old builder's output: WAL mode, legacy stamp only.
    {
        sqlite3* db = nullptr;
        CHECK(sqlite3_open_v2(utf8(s.db).c_str(), &db, SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK);
        CHECK(sqlite3_exec(db, "PRAGMA journal_mode=WAL; DELETE FROM meta WHERE key IN "
                               "('schema_version','generation_state','archive_revision');",
                           nullptr, nullptr, nullptr) == SQLITE_OK);
        CHECK(sqlite3_close(db) == SQLITE_OK);
    }
    std::string err;
    CHECK(castlemist::db::open(s.db.wstring(), err));
    CHECK(castlemist::db::status().generation == IndexGeneration::Legacy);
    castlemist::db::close();

    size_t processed = 99;
    BuildOptions o = s.options();
    CHECK(build_index(o, [&](const BuildProgress& p) { if (!p.loading_mft) processed = p.processed; }, nullptr).ok());
    CHECK_EQ(processed, size_t{2});
    CHECK(published_is(peek(s.db), identity_of(s.dat)));
}

CM_TEST(index_generation, a_corrupt_working_index_of_ours_is_discarded) {
    Sandbox s("corrupt");
    write_archive(s.dat, v1());
    std::atomic<bool> cancel{true};
    CHECK(s.build(nullptr, &cancel).outcome == BuildOutcome::Cancelled);  // a working index of ours
    {
        // Keep the header (so it is still recognisably ours), wreck every page after it.
        std::fstream f(s.working(), std::ios::binary | std::ios::in | std::ios::out);
        f.seekp(4096);
        f << std::string(8192, 'x');
    }
    CHECK(s.build().ok());
    CHECK(published_is(peek(s.db), identity_of(s.dat)));
    CHECK_FALSE(fs::exists(s.working()));
}

// Review R20 #3: a file at the working name that castlemist did not write is not its to
// delete. Before, it was discarded as "corrupt".
CM_TEST(index_generation, a_working_file_castlemist_did_not_write_is_left_alone) {
    Sandbox s("unowned");
    write_archive(s.dat, v1());
    const std::string junk(4096, 'x');
    std::ofstream(s.working(), std::ios::binary) << junk;
    const BuildResult r = s.build();
    CHECK(r.outcome == BuildOutcome::Failed);
    CHECK(r.message.find("did not write") != std::string::npos);
    CHECK(fs::exists(s.working()));
    CHECK_EQ(fs::file_size(s.working()), uintmax_t{4096});
    CHECK_FALSE(fs::exists(s.db));
    // A SQLite file of someone else's at that name is not ours either.
    fs::remove(s.working());
    {
        sqlite3* db = nullptr;
        CHECK(sqlite3_open_v2(utf8(s.working()).c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) ==
              SQLITE_OK);
        CHECK(sqlite3_exec(db, "CREATE TABLE mine(x); INSERT INTO mine VALUES(1);", nullptr, nullptr, nullptr) ==
              SQLITE_OK);
        CHECK(sqlite3_close(db) == SQLITE_OK);
    }
    CHECK(s.build().outcome == BuildOutcome::Failed);
    CHECK(fs::exists(s.working()));
    fs::remove(s.working());
    CHECK(s.build().ok());
}

// ---- the reader

CM_TEST(index_generation, lookups_answer_only_for_the_bound_archive_revision) {
    Sandbox s("bind");
    write_archive(s.dat, v1());
    CHECK(s.build().ok());
    const ArchiveIdentity id1 = identity_of(s.dat);
    write_archive(s.dat, v2());
    const ArchiveIdentity id2 = identity_of(s.dat);

    std::string err;
    CHECK(castlemist::db::open(s.db.wstring(), err));
    CHECK(castlemist::db::status().generation == IndexGeneration::Complete);

    // Offline inspection: no archive bound, the index answers.
    CHECK(castlemist::db::usable_for_archive());
    CHECK(castlemist::db::lookup(3).found);

    // Stamped complete, but nothing to match it against (R20 #12).
    CHECK_FALSE(castlemist::db::status().matched);

    // Its own revision: answers.
    castlemist::db::bind_archive(id1.to_string());
    CHECK(castlemist::db::status().matched);
    CHECK(castlemist::db::usable_for_archive());
    CHECK(castlemist::db::lookup(3).found);
    CHECK_EQ(castlemist::db::query_base_ids("", "MODL", 0, false, false, 10).size(), size_t{2});

    // Another revision: nothing, and a reason.
    castlemist::db::bind_archive(id2.to_string());
    std::string why;
    CHECK_FALSE(castlemist::db::usable_for_archive(&why));
    CHECK(why.find("different revision") != std::string::npos);
    CHECK_FALSE(castlemist::db::lookup(3).found);
    CHECK(castlemist::db::query_base_ids("", "MODL", 0, false, false, 10).empty());
    CHECK(castlemist::db::types().empty());
    size_t rows = 0;
    castlemist::db::load_meta_map([&](uint32_t, const char*, const char*) { ++rows; });
    castlemist::db::load_size_map([&](uint32_t, long long) { ++rows; });
    CHECK_EQ(rows, size_t{0});
    CHECK_EQ(castlemist::db::entry_count(), size_t{0});  // gated like every data query (R20 #9)
    CHECK_EQ(castlemist::db::status().rows, size_t{6});   // inspection still sees the file
    CHECK_FALSE(castlemist::db::status().matched);
}

CM_TEST(index_generation, legacy_and_working_indexes_are_unverified_for_an_archive) {
    Sandbox s("unverified");
    write_archive(s.dat, v1());
    std::atomic<bool> cancel{true};
    CHECK(s.build(nullptr, &cancel).outcome == BuildOutcome::Cancelled);  // leaves a working index
    const ArchiveIdentity id1 = identity_of(s.dat);

    std::string err, why;
    CHECK(castlemist::db::open(s.working().wstring(), err));
    CHECK(castlemist::db::status().generation == IndexGeneration::Working);
    castlemist::db::bind_archive(id1.to_string());
    CHECK_FALSE(castlemist::db::usable_for_archive(&why));
    CHECK(why.find("unfinished") != std::string::npos);
    castlemist::db::close();

    CHECK(s.build().ok());
    {
        sqlite3* db = nullptr;
        CHECK(sqlite3_open_v2(utf8(s.db).c_str(), &db, SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK);
        CHECK(sqlite3_exec(db, "DELETE FROM meta WHERE key IN ('schema_version','generation_state',"
                               "'archive_revision')", nullptr, nullptr, nullptr) == SQLITE_OK);
        CHECK(sqlite3_close(db) == SQLITE_OK);
    }
    CHECK(castlemist::db::open(s.db.wstring(), err));
    CHECK(castlemist::db::status().generation == IndexGeneration::Legacy);
    CHECK_FALSE(castlemist::db::usable_for_archive(&why));
    CHECK(why.find("unverified") != std::string::npos);
    CHECK_FALSE(castlemist::db::lookup(3).found);
    castlemist::db::bind_archive("");  // offline inspection of the same legacy index
    CHECK(castlemist::db::usable_for_archive());
    CHECK(castlemist::db::lookup(3).found);
}

// ---- review R20

namespace {

/// Runs @p sql on @p p through its own read-write connection.
bool exec_on(const fs::path& p, const char* sql) {
    sqlite3* db = nullptr;
    bool ok = sqlite3_open_v2(utf8(p).c_str(), &db, SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK &&
              sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK;
    return sqlite3_close(db) == SQLITE_OK && ok;
}

/// What the older builder left: WAL mode, the legacy stamp only.
void make_legacy(const fs::path& db) {
    CHECK(exec_on(db, "PRAGMA journal_mode=WAL; DELETE FROM meta WHERE key IN ('schema_version','generation_state',"
                      "'archive_revision','parser_version','template_digest','generation_id','build_kind');"));
}

std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

/// How many rows a build read (BuildProgress::processed at the end).
size_t processed_by(const Sandbox& s, const BuildTestHooks* hooks = nullptr, bool full = false,
                    const std::string& tpl = {}, BuildResult* out = nullptr) {
    size_t processed = 0;
    BuildOptions o = s.options(hooks);
    o.full = full;
    o.template_path = tpl;
    const BuildResult r = build_index(o, [&](const BuildProgress& p) { if (!p.loading_mft) processed = p.processed; },
                                      nullptr);
    if (out) *out = r;
    CHECK_MSG(r.ok(), "build failed: " + r.message);
    return processed;
}

/// struct_variant of every chunk, in (base_id, seq) order.
std::vector<std::string> variants(const fs::path& p) {
    std::vector<std::string> out;
    sqlite3* db = nullptr;
    if (sqlite3_open_v2(utf8(p).c_str(), &db, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK) {
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT struct_variant FROM chunks ORDER BY base_id, seq", -1, &st, nullptr) ==
            SQLITE_OK)
            while (sqlite3_step(st) == SQLITE_ROW) {
                const unsigned char* t = sqlite3_column_text(st, 0);
                out.emplace_back(t ? reinterpret_cast<const char*>(t) : "");
            }
        sqlite3_finalize(st);
    }
    sqlite3_close(db);
    return out;
}

std::string entry_text(const fs::path& p, int base_id, const char* col) {
    std::string out = "<none>";
    sqlite3* db = nullptr;
    if (sqlite3_open_v2(utf8(p).c_str(), &db, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK) {
        const std::string sql = std::string("SELECT ") + col + " FROM entries WHERE base_id=" + std::to_string(base_id);
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(db, sql.c_str(), -1, &st, nullptr) == SQLITE_OK && sqlite3_step(st) == SQLITE_ROW) {
            const unsigned char* t = sqlite3_column_text(st, 0);
            out = t ? reinterpret_cast<const char*>(t) : "";
        }
        sqlite3_finalize(st);
    }
    sqlite3_close(db);
    return out;
}

/// A child process (cm_index_child) that has reached its signal; killed on demand.
struct Child {
    PROCESS_INFORMATION pi{};
    bool started = false;
    bool start(const std::wstring& args, const fs::path& signal) {
        std::wstring cmd = L"\"" + fs::path(CM_INDEX_CHILD_EXE).wstring() + L"\" " + args;
        STARTUPINFOW si{};
        si.cb = sizeof si;
        if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return false;
        started = true;
        for (int i = 0; i < 600; ++i) {  // 60 s
            if (fs::exists(signal)) return true;
            if (WaitForSingleObject(pi.hProcess, 100) == WAIT_OBJECT_0) return false;  // exited early
        }
        return false;
    }
    void kill() {
        if (!started) return;
        TerminateProcess(pi.hProcess, 99);
        WaitForSingleObject(pi.hProcess, INFINITE);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        started = false;
    }
    ~Child() { kill(); }
};

std::wstring q(const fs::path& p) { return L"\"" + p.wstring() + L"\""; }

} // namespace

CM_TEST(index_generation, stored_sizes_wait_for_obsolete_working_file_cleanup) {
    Sandbox s("stored_sizes_cleanup");
    write_archive(s.dat, v1());
    CHECK(s.build().ok());
    CHECK(fs::copy_file(s.db, s.working()));
    CHECK(exec_on(s.working(), "UPDATE meta SET value='working' WHERE key='generation_state'"));
    CHECK(exec_on(s.db, "UPDATE entries SET mft_usize=17 WHERE base_id=4"));
    const auto before = slurp(s.db);
    {
        // SQLite can inspect the obsolete file, but the builder cannot delete it.
        const std::unique_ptr<void, decltype(&CloseHandle)> held(
            CreateFileW(s.working().c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                        nullptr, OPEN_EXISTING, 0, nullptr), CloseHandle);
        CHECK(held.get() != INVALID_HANDLE_VALUE);
        const auto result = s.build();
        CHECK(result.outcome == BuildOutcome::Failed);
        CHECK_MSG(result.message.find("cannot delete") != std::string::npos, result.message);
        CHECK(slurp(s.db) == before);
    }
    CHECK(s.build().ok());
    CHECK_FALSE(fs::exists(s.working()));
    CHECK_EQ(entry_text(s.db, 4, "mft_usize"), std::string("32"));
}

CM_TEST(index_generation, stored_sizes_on_read_only_indexes) {
    Sandbox s("stored_sizes_read_only");
    write_archive(s.dat, v1());
    CHECK(s.build().ok());
    for (bool stale : {false, true}) {
        if (stale) CHECK(exec_on(s.db, "UPDATE entries SET mft_usize=17 WHERE base_id=4"));
        const auto before = slurp(s.db);
        struct RestoreAttributes {
            const fs::path& path;
            DWORD attributes;
            ~RestoreAttributes() { SetFileAttributesW(path.c_str(), attributes); }
        } restore{s.db, GetFileAttributesW(s.db.c_str())};
        CHECK(restore.attributes != INVALID_FILE_ATTRIBUTES);
        CHECK(SetFileAttributesW(s.db.c_str(), restore.attributes | FILE_ATTRIBUTE_READONLY));
        const auto result = s.build();
        if (stale) {
            CHECK(result.outcome == BuildOutcome::Failed);
            CHECK_MSG(result.message.find("cannot repair") != std::string::npos, result.message);
        } else {
            CHECK_MSG(result.ok(), result.message);
        }
        CHECK(slurp(s.db) == before);
    }
}

CM_TEST(index_generation, stored_sizes_are_repaired_without_rereading_entries) {
    Sandbox s("repair_stored_sizes");
    Archive a = v1();
    a.rows[2].payload = std::string(99992, 'x');
    a.rows[3] = {"", 0, 0, true};
    a.rows[4].compression_flag = 8;
    write_archive(s.dat, a);
    CHECK(s.build().ok());

    const char* stale = "UPDATE entries SET mft_usize=4294967292 WHERE base_id IN (3,4);"
                        "UPDATE entries SET mft_usize=17 WHERE base_id=5;";
    CHECK(exec_on(s.db, stale));
    const auto published = peek(s.db).meta;
    for (int i = 0; i < 2; ++i) {
        CHECK_EQ(processed_by(s), size_t{0});
        CHECK(peek(s.db).meta == published);
        CHECK_EQ(entry_text(s.db, 3, "mft_usize"), std::string("99992"));
        CHECK_EQ(entry_text(s.db, 4, "mft_usize"), std::string("0"));
        CHECK_EQ(entry_text(s.db, 5, "mft_usize"), std::string("17"));
    }

    // A changed archive seeds the working index from the old published rows.
    CHECK(exec_on(s.db, stale));
    ++a.rows[5].crc;
    write_archive(s.dat, a);
    CHECK_EQ(processed_by(s), size_t{1});
    CHECK_EQ(entry_text(s.db, 3, "mft_usize"), std::string("99992"));
    CHECK_EQ(entry_text(s.db, 4, "mft_usize"), std::string("0"));

    BuildTestHooks stop;
    stop.stop = [](const char* at) { return std::strcmp(at, "before_rename") == 0; };
    CHECK(s.build(&stop, nullptr, true).outcome == BuildOutcome::Failed);
    CHECK(exec_on(s.working(), stale));
    const auto pending = peek(s.working()).meta;
    CHECK_EQ(processed_by(s, nullptr, true), size_t{0});
    CHECK(peek(s.db).meta == pending);
    CHECK_EQ(entry_text(s.db, 3, "mft_usize"), std::string("99992"));
    CHECK_EQ(entry_text(s.db, 4, "mft_usize"), std::string("0"));
}

// #1: an archive read failure is a build failure; nothing is stamped complete over it,
// and a later build re-reads the row once the bytes are back.
CM_TEST(index_generation, a_payload_past_the_end_fails_and_a_later_build_reads_it) {
    Sandbox s("short");
    Archive a = v1();
    a.mft_first = true;
    write_archive(s.dat, a);
    const ArchiveIdentity id = identity_of(s.dat);
    // The last payload (baseId 6) loses its tail: the MFT still reads, its row does not.
    fs::resize_file(s.dat, fs::file_size(s.dat) - 5);
    CHECK(identity_of(s.dat) == id);
    BuildTestHooks h;
    h.batch_rows = 1;
    const BuildResult r = s.build(&h);
    CHECK(r.outcome == BuildOutcome::Failed);
    CHECK(r.message.find("baseId 6") != std::string::npos);
    CHECK(r.message.find("past the end") != std::string::npos);
    CHECK_FALSE(fs::exists(s.db));
    CHECK_EQ(entry_text(s.working(), 6, "type"), std::string("<none>"));  // never recorded

    write_archive(s.dat, a);  // the bytes are back; same MFT, same revision
    CHECK(identity_of(s.dat) == id);
    CHECK(s.build().ok());
    CHECK(published_is(peek(s.db), id));
    CHECK_EQ(entry_text(s.db, 6, "type"), std::string("packfile"));
    CHECK_EQ(entry_text(s.db, 6, "error"), std::string(""));
}

// #5: a payload whose bytes do not match the archive's CRC32C framing stops the build.
CM_TEST(index_generation, a_payload_that_fails_its_crc_fails_the_build) {
    Sandbox s("crc");
    Archive a = v1();
    a.bad_crc_row = 3;
    write_archive(s.dat, a);
    const BuildResult r = s.build();
    CHECK(r.outcome == BuildOutcome::Failed);
    CHECK(r.message.find("damaged") != std::string::npos);
    CHECK(r.message.find("baseId 4") != std::string::npos);
    CHECK_FALSE(fs::exists(s.db));
    write_archive(s.dat, v1());
    CHECK(s.build().ok());
}

CM_TEST(index_generation, oversized_compressed_entry_has_its_own_error) {
    Sandbox s("entry_too_large");
    Archive a = v1();
    // Both rows have suspicious payloads. The first hits the size cap before decode,
    // while the second fails Method 0 and is indexed using its unwrapped magic.
    a.rows[0].payload = "ATEX";
    put<uint32_t>(a.rows[0].payload, castlemist::cmp::max_entry_output + 1);
    a.rows[0].compression_flag = 1;
    a.rows[3].payload = bytes("RIFF\x01\x00\x00\x00\x00\x00\x00\xF0", 12);
    a.rows[3].compression_flag = 1;
    write_archive(s.dat, a);
    CHECK(s.build().ok());
    CHECK_EQ(entry_text(s.db, 1, "error"), std::string("entry-too-large"));
    CHECK_EQ(entry_text(s.db, 1, "magic"), std::string(""));
    CHECK_EQ(entry_text(s.db, 4, "error"), std::string("flagged-compressed-but-not"));
    CHECK_EQ(entry_text(s.db, 4, "type"), std::string("riff"));
}

CM_TEST(index_generation, a_normal_rebuild_re_reads_rows_from_parser_version_one) {
    Sandbox s("old_parser");
    write_archive(s.dat, v1());
    CHECK(s.build().ok());
    CHECK(exec_on(s.db, "UPDATE meta SET value='1' WHERE key='parser_version'; "
                        "UPDATE entries SET size_stripped=123 WHERE base_id=3;"));
    std::string why;
    CHECK(castlemist::db::open(s.db.wstring(), why));
    castlemist::db::bind_archive(identity_of(s.dat).to_string());
    CHECK(castlemist::db::usable_for_archive());
    castlemist::db::close();

    CHECK_EQ(processed_by(s), v1().rows.size());
    const Peek rebuilt = peek(s.db);
    CHECK_EQ(rebuilt.meta.at("parser_version"), std::string(kParserVersion));
    CHECK_EQ(entry_text(s.db, 3, "size_stripped"), std::to_string(packfile().size()));
}

// Parser 2 differed only in the sniffer (archive_identity.h, kSniffOnlyParserVersion):
// rebuilding its index re-reads the rows it typed binary, riff, exe or asnd -- here
// both RIFFs and the two binary rows -- and reuses the others as stored.
CM_TEST(index_generation, a_rebuild_from_parser_version_two_re_reads_only_what_the_sniffer_changed) {
    Sandbox s("sniff_parser");
    Archive a = v1();
    a.rows.push_back({std::string("RIFF\x10\0\0\0WEBPVP8 ", 16)});            // baseId 7
    a.rows.push_back({"<!DOCTYPE html>\n<p>hello</p>\n"});                // baseId 8
    write_archive(s.dat, a);
    CHECK(s.build().ok());
    CHECK_EQ(entry_text(s.db, 7, "type"), std::string("webp"));
    CHECK_EQ(entry_text(s.db, 8, "type"), std::string("text"));
    // What parser 2 wrote for these: RIFF for both RIFFs, binary for the page. The
    // texture row is marked so its reuse shows.
    CHECK(exec_on(s.db, "UPDATE meta SET value='2' WHERE key='parser_version'; "
                        "UPDATE entries SET type='riff' WHERE base_id=7; "
                        "UPDATE entries SET type='binary' WHERE base_id=8; "
                        "UPDATE entries SET size_stripped=123 WHERE base_id=1;"));

    // baseIds 4, 7 and 8, and the archive's own file-id table (baseId 2), a binary row --
    // while this build is parser 3. Any later version re-reads every row of a parser 2
    // index (row_reuse()).
    CHECK_EQ(entry_text(s.db, 2, "type"), std::string("binary"));
    const bool selective = row_reuse(kSniffOnlyParserVersion, kParserVersion) == RowReuse::SniffOnly;
    CHECK_EQ(processed_by(s), selective ? size_t{4} : a.rows.size());
    const Peek rebuilt = peek(s.db);
    CHECK(published_is(rebuilt, identity_of(s.dat)));
    CHECK_EQ(rebuilt.meta.at("parser_version"), std::string(kParserVersion));
    CHECK_EQ(entry_text(s.db, 4, "type"), std::string("riff"));
    CHECK_EQ(entry_text(s.db, 7, "type"), std::string("webp"));
    CHECK_EQ(entry_text(s.db, 8, "type"), std::string("text"));
    if (selective) CHECK_EQ(entry_text(s.db, 1, "size_stripped"), std::string("123"));  // reused, not re-read
}

CM_TEST(index_generation, upgrading_parser_four_rechecks_binary_rows_only) {
    Sandbox s("tagged_sound");
    Archive a = v1();
    a.rows.push_back({"<!DOCTYPE html>\n"});
    write_archive(s.dat, a);
    CHECK(s.build().ok());
    CHECK(exec_on(s.db, "UPDATE meta SET value='4' WHERE key='parser_version'; "
                        "UPDATE entries SET type='binary' WHERE base_id=7; "
                        "UPDATE entries SET size_stripped=123 WHERE base_id=4;"));
    CHECK_EQ(processed_by(s), size_t(2));  // file-id table and the row marked binary
    CHECK_EQ(entry_text(s.db, 7, "type"), std::string("text"));
    CHECK_EQ(entry_text(s.db, 4, "size_stripped"), std::string("123"));
    CHECK_EQ(processed_by(s), size_t(0));
}

// Only the known sniff-only transitions keep rows across stamped parser versions.
CM_TEST(index_generation, only_the_known_sniff_upgrades_reuse_rows_across_versions) {
    CHECK(row_reuse("2", "3") == RowReuse::SniffOnly);
    CHECK(row_reuse("2", "4") == RowReuse::None);
    CHECK(row_reuse("3", "4") == RowReuse::SniffOnly);
    CHECK(row_reuse("3", "5") == RowReuse::SniffOnly);
    CHECK(row_reuse("4", "5") == RowReuse::SniffOnly);
    CHECK(row_reuse("5", "6") == RowReuse::None);
    CHECK(row_reuse("4", "3") == RowReuse::None);
    CHECK(row_reuse("1", "3") == RowReuse::None);
    CHECK(row_reuse("3", "2") == RowReuse::None);
    CHECK(row_reuse("3", "3") == RowReuse::Kept);
    CHECK(row_reuse("4", "4") == RowReuse::Kept);
    CHECK(row_reuse("", "3") == RowReuse::Validated);
    CHECK(row_reuse("", "4") == RowReuse::Validated);
}

// An unstamped (legacy) index's sniffer is unknown: its rows typed binary, riff, exe or
// asnd are re-read whatever validation says, so none keeps an old type under the new
// stamp (review R45 M1), and the next build reads nothing.
CM_TEST(index_generation, a_legacy_index_re_reads_what_the_sniffer_may_type_differently) {
    Sandbox s("legacy_sniff");
    Archive a = v1();
    a.rows.push_back({std::string("RIFF\x10\0\0\0WEBPVP8 ", 16)});        // baseId 7
    a.rows.push_back({"<!DOCTYPE html>\n<p>hello</p>\n"});            // baseId 8
    std::string dll(0x40 + 24, '\0');                                    // baseId 9
    dll[0] = 'M'; dll[1] = 'Z'; dll[0x3C] = 0x40; dll[0x40] = 'P'; dll[0x41] = 'E';
    dll[0x40 + 23] = 0x20;                                               // IMAGE_FILE_DLL
    a.rows.push_back({dll});
    a.rows.push_back({std::string("asnd\x24\0\0\0\x02", 9) + std::string(40, '\0')});  // baseId 10: Ogg
    write_archive(s.dat, a);
    CHECK(s.build().ok());
    CHECK_EQ(entry_text(s.db, 7, "type"), std::string("webp"));
    CHECK_EQ(entry_text(s.db, 8, "type"), std::string("text"));
    CHECK_EQ(entry_text(s.db, 9, "type"), std::string("dll"));
    CHECK_EQ(entry_text(s.db, 10, "container"), std::string("ogg"));
    // What an older sniffer wrote; every row is structurally sound, so validation alone
    // would keep them. The texture row is marked so its reuse shows.
    CHECK(exec_on(s.db, "UPDATE entries SET type='riff' WHERE base_id=7; "
                        "UPDATE entries SET type='binary' WHERE base_id=8; "
                        "UPDATE entries SET type='exe' WHERE base_id=9; "
                        "UPDATE entries SET container='' WHERE base_id=10; "
                        "UPDATE entries SET size_stripped=123 WHERE base_id=1;"));
    make_legacy(s.db);

    // baseIds 7 to 10, the RIFF at 4 and the binary file-id table at 2.
    CHECK_EQ(processed_by(s), size_t{6});
    const Peek rebuilt = peek(s.db);
    CHECK(published_is(rebuilt, identity_of(s.dat)));
    CHECK_EQ(rebuilt.meta.at("parser_version"), std::string(kParserVersion));
    CHECK_EQ(entry_text(s.db, 7, "type"), std::string("webp"));
    CHECK_EQ(entry_text(s.db, 8, "type"), std::string("text"));
    CHECK_EQ(entry_text(s.db, 9, "type"), std::string("dll"));
    CHECK_EQ(entry_text(s.db, 10, "container"), std::string("ogg"));
    CHECK_EQ(entry_text(s.db, 1, "size_stripped"), std::string("123"));  // reused, not re-read
    CHECK_EQ(processed_by(s), size_t{0});
}

// #1/#12: a legacy row that recorded a read error is re-read, never certified.
CM_TEST(index_generation, a_legacy_row_with_a_read_error_is_re_read) {
    Sandbox s("legacy_read_error");
    write_archive(s.dat, v1());
    CHECK(s.build().ok());
    CHECK(exec_on(s.db, "UPDATE entries SET error='read: Failed to read full entry', type='', magic='' "
                        "WHERE base_id=4"));
    make_legacy(s.db);
    // baseId 4, and the binary file-id table (baseId 2), which every legacy rebuild re-reads.
    CHECK_EQ(processed_by(s), size_t{2});
    CHECK(published_is(peek(s.db), identity_of(s.dat)));
    CHECK_EQ(entry_text(s.db, 4, "error"), std::string(""));
    CHECK_EQ(entry_text(s.db, 4, "type"), std::string("riff"));
}

// #12: legacy rows whose chunk list is incomplete are re-read; sound ones are reused.
CM_TEST(index_generation, legacy_rows_that_fail_validation_are_re_read) {
    Sandbox s("legacy_validate");
    write_archive(s.dat, v1());
    CHECK(s.build().ok());
    CHECK(exec_on(s.db, "DELETE FROM chunks WHERE base_id=6"));  // a packfile with no chunk rows
    make_legacy(s.db);
    // baseId 6, and the binary (2) and RIFF (4) rows every legacy rebuild re-reads.
    CHECK_EQ(processed_by(s), size_t{3});
    const Peek k = peek(s.db);
    CHECK(published_is(k, identity_of(s.dat)));
    CHECK(k.chunk_bases == std::set<long long>({3, 6}));
    CHECK_EQ(k.meta.at("parser_version"), std::string(kParserVersion));
}

// #2: one builder per destination. A second one, started at any point of the first,
// fails at once and touches nothing; the first publishes its own generation.
CM_TEST(index_generation, a_second_builder_cannot_enter_a_running_build) {
    for (const char* at : {"batch_committed", "before_rename"}) {
        Sandbox s(std::string("race_") + at);
        write_archive(s.dat, v1());
        CHECK(s.build().ok());
        write_archive(s.dat, v2());
        BuildTestHooks h;
        h.batch_rows = 1;
        BuildResult second;
        bool ran = false;
        h.stop = [&](const char* step) {
            if (ran || std::strcmp(step, at) != 0) return false;
            ran = true;
            // Another builder on its own thread (its own handles): --full would delete the
            // working file if it could get in.
            std::thread([&] { second = s.build(nullptr, nullptr, /*full=*/true); }).join();
            return false;
        };
        BuildResult first;
        CHECK_EQ(processed_by(s, &h, false, {}, &first) > 0, true);
        CHECK_MSG(ran, std::string("never reached ") + at);
        CHECK_MSG(second.outcome == BuildOutcome::Failed, std::string("second builder at ") + at);
        CHECK(second.message.find("another build") != std::string::npos);
        const Peek k = peek(s.db);
        CHECK(published_is(k, identity_of(s.dat)));
        CHECK_EQ(k.meta.at("generation_id"), first.generation_id);
        CHECK(listing(s.dir) == std::vector<std::string>({"gw2_index.db", "synth.dat"}));
    }
}

// #2: a deferred publication names the generation it built, and publishes nothing else.
CM_TEST(index_generation, a_deferred_publication_publishes_only_its_own_generation) {
    Sandbox s("deferred");
    write_archive(s.dat, v1());
    CHECK(s.build().ok());
    write_archive(s.dat, v2());
    std::string err;
    CHECK(castlemist::db::open(s.db.wstring(), err));  // a reader blocks the rename
    const BuildResult a = s.build();
    CHECK(a.outcome == BuildOutcome::PendingPromotion);
    CHECK_FALSE(a.generation_id.empty());
    castlemist::db::close();
    // Another build replaced the candidate before the deferred publication ran.
    CHECK(castlemist::db::open(s.db.wstring(), err));
    const BuildResult b = s.build(nullptr, nullptr, /*full=*/true);
    CHECK(b.outcome == BuildOutcome::PendingPromotion);
    CHECK(b.generation_id != a.generation_id);
    castlemist::db::close();
    const BuildResult stale = publish_index(utf8(s.db), s.dat.string(), a.generation_id);
    CHECK(stale.outcome == BuildOutcome::Failed);
    CHECK(stale.message.find("not the one this build made") != std::string::npos);
    const BuildResult mine = publish_index(utf8(s.db), s.dat.string(), b.generation_id);
    CHECK(mine.outcome == BuildOutcome::Completed);
    CHECK_EQ(peek(s.db).meta.at("generation_id"), b.generation_id);
    // Nothing left to publish: Completed only for the generation that is published.
    CHECK(publish_index(utf8(s.db), s.dat.string(), b.generation_id).ok());
    CHECK(publish_index(utf8(s.db), s.dat.string(), a.generation_id).outcome == BuildOutcome::Failed);
}

// #3: the output may not be the archive or the template, however it is spelled.
CM_TEST(index_generation, the_output_may_not_be_the_archive_or_the_template) {
    Sandbox s("alias");
    write_archive(s.dat, v1());
    const std::string before = slurp(s.dat);
    for (const std::string& out : {utf8(s.dat), utf8(s.dir / "SYNTH.DAT"), utf8(s.dir / "." / "synth.dat")}) {
        BuildOptions o = s.options();
        o.db_path = out;
        const BuildResult r = build_index(o, nullptr, nullptr);
        CHECK_MSG(r.outcome == BuildOutcome::Failed, "built over the archive as " + out);
        CHECK(r.message.find("archive itself") != std::string::npos);
    }
    CHECK(slurp(s.dat) == before);
    const fs::path tpl = s.dir / "tpl.json";
    std::ofstream(tpl, std::ios::binary) << "{}";
    BuildOptions o = s.options();
    o.template_path = tpl.string();
    o.db_path = utf8(tpl);
    const BuildResult r = build_index(o, nullptr, nullptr);
    CHECK(r.outcome == BuildOutcome::Failed);
    CHECK(r.message.find("template") != std::string::npos);
    CHECK_EQ(slurp(tpl), std::string("{}"));
}

// #3: only a castlemist index is ever replaced; a damaged one only on request.
CM_TEST(index_generation, a_file_that_is_not_an_index_is_never_replaced) {
    Sandbox s("notindex");
    write_archive(s.dat, v1());
    std::ofstream(s.db, std::ios::binary) << "my notes";
    BuildResult r = s.build();
    CHECK(r.outcome == BuildOutcome::Failed);
    CHECK(r.message.find("not a castlemist index") != std::string::npos);
    CHECK_EQ(slurp(s.db), std::string("my notes"));
    CHECK_FALSE(fs::exists(s.working()));

    fs::remove(s.db);  // someone else's SQLite database
    CHECK(exec_on(s.db, "SELECT 1") == false);  // (no such file: sqlite would create it; build one instead)
    {
        sqlite3* db = nullptr;
        CHECK(sqlite3_open_v2(utf8(s.db).c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) == SQLITE_OK);
        CHECK(sqlite3_exec(db, "CREATE TABLE contacts(name)", nullptr, nullptr, nullptr) == SQLITE_OK);
        CHECK(sqlite3_close(db) == SQLITE_OK);
    }
    const std::string theirs = slurp(s.db);
    CHECK(s.build().outcome == BuildOutcome::Failed);
    CHECK(slurp(s.db) == theirs);

    // A damaged index: SQLite header, garbage after it.
    fs::remove(s.db);
    CHECK(s.build().ok());
    {
        std::fstream f(s.db, std::ios::binary | std::ios::in | std::ios::out);
        f.seekp(100);
        f << std::string(16384, '\xEE');
    }
    r = s.build();
    CHECK(r.outcome == BuildOutcome::Failed);
    CHECK(r.message.find("--replace-damaged") != std::string::npos);
    BuildOptions o = s.options();
    o.replace_damaged = true;
    CHECK(build_index(o, nullptr, nullptr).ok());
    CHECK(published_is(peek(s.db), identity_of(s.dat)));
}

// #4: a hot rollback journal beside the old index is rolled back into the OLD file by
// SQLite before the rename, so it can never be applied to the new one.
CM_TEST(index_generation, a_hot_rollback_journal_is_recovered_before_replacement) {
    Sandbox s("hotjournal");
    write_archive(s.dat, v1());
    CHECK(s.build().ok());
    const fs::path journal = fs::path(utf8(s.db) + "-journal");
    // A writer crashes mid-transaction: the database file holds changed pages, the
    // journal the originals. Captured from a live transaction, put back after closing.
    const fs::path saved_db = s.dir / "saved.db", saved_journal = s.dir / "saved.journal";
    {
        sqlite3* db = nullptr;
        CHECK(sqlite3_open_v2(utf8(s.db).c_str(), &db, SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK);
        CHECK(sqlite3_exec(db, "PRAGMA cache_size=2; PRAGMA cache_spill=ON; BEGIN;"
                               "INSERT INTO meta VALUES('hot', hex(randomblob(30000)));"
                               "UPDATE chunks SET struct_variant = hex(randomblob(3000));",
                           nullptr, nullptr, nullptr) == SQLITE_OK);
        CHECK(fs::exists(journal));
        fs::copy_file(s.db, saved_db);
        fs::copy_file(journal, saved_journal);
        CHECK(sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr) == SQLITE_OK);
        CHECK(sqlite3_close(db) == SQLITE_OK);
    }
    fs::copy_file(saved_db, s.db, fs::copy_options::overwrite_existing);
    fs::copy_file(saved_journal, journal, fs::copy_options::overwrite_existing);
    fs::remove(saved_db);
    fs::remove(saved_journal);

    write_archive(s.dat, v2());
    BuildTestHooks h;
    bool looked = false;
    h.stop = [&](const char* step) {
        if (std::strcmp(step, "before_rename") != 0) return false;
        looked = true;
        CHECK_FALSE(fs::exists(journal));       // recovered, not just left behind
        CHECK(peek(s.db).meta.count("hot") == 0);  // the old file is back to its committed state
        return false;
    };
    CHECK(s.build(&h).ok());
    CHECK(looked);
    CHECK(published_is(peek(s.db), identity_of(s.dat)));
    CHECK(listing(s.dir) == std::vector<std::string>({"gw2_index.db", "synth.dat"}));
}

// #6: a template change re-resolves variants without reading the archive, and gives
// exactly what a full build with that template gives.
CM_TEST(index_generation, a_template_change_re_resolves_variants_without_reading) {
    Sandbox s("template");
    write_archive(s.dat, v1());
    CHECK(s.build().ok());
    CHECK(variants(s.db) == std::vector<std::string>({"", ""}));
    CHECK_EQ(peek(s.db).meta.at("template_digest"), std::string(kNoTemplate));
    const fs::path tpl = s.dir / "tpl.json";
    std::ofstream(tpl, std::ios::binary) << R"({"chunks": {"GEOM": {"3": "GeomV3"}}})";
    CHECK_EQ(processed_by(s, nullptr, false, tpl.string()), size_t{0});  // not "already published"
    CHECK(variants(s.db) == std::vector<std::string>({"GeomV3", "GeomV3"}));
    const std::string digest = peek(s.db).meta.at("template_digest");
    CHECK(digest != kNoTemplate);
    // Same as building from scratch with it.
    CHECK_EQ(processed_by(s, nullptr, /*full=*/true, tpl.string()), size_t{6});
    CHECK(variants(s.db) == std::vector<std::string>({"GeomV3", "GeomV3"}));
    CHECK_EQ(peek(s.db).meta.at("template_digest"), digest);
    // And back: no template, no variants.
    CHECK_EQ(processed_by(s), size_t{0});
    CHECK(variants(s.db) == std::vector<std::string>({"", ""}));
}

// #6: a finished --full build that could not be published is published by the next
// run (with or without --full), not discarded and rebuilt.
CM_TEST(index_generation, a_pending_full_candidate_is_published_not_rebuilt) {
    for (bool again_full : {false, true}) {
        Sandbox s(again_full ? "pending_full_full" : "pending_full_incr");
        write_archive(s.dat, v1());
        CHECK(s.build().ok());
        std::string err;
        CHECK(castlemist::db::open(s.db.wstring(), err));
        const BuildResult a = s.build(nullptr, nullptr, /*full=*/true);
        CHECK(a.outcome == BuildOutcome::PendingPromotion);
        castlemist::db::close();
        BuildResult r;
        CHECK_EQ(processed_by(s, nullptr, again_full, {}, &r), size_t{0});
        CHECK_EQ(r.generation_id, a.generation_id);
        CHECK_EQ(peek(s.db).meta.at("generation_id"), a.generation_id);
        CHECK_EQ(peek(s.db).meta.at("build_kind"), std::string("full"));
    }
}

// #7: one canonical mapping. A repeated fileId maps to its highest baseId with a row,
// natively and in SQL, whatever order the pairs are stored in. A fileId whose only
// baseId is past the last row keeps it ("found, not valid" -- gw2dat_cli's contract).
CM_TEST(index_generation, native_and_sql_agree_on_repeated_file_ids) {
    Sandbox s("dups");
    Archive a = v1();
    a.table = {{7001, 4}, {7001, 6}, {7001, 9}, {7002, 5}, {7002, 3}, {0, 0}, {7003, 99}, {7003, 98}};
    write_archive(s.dat, a);
    Gw2Dat d;
    load_dat_file(d, s.dat.string());
    CHECK_EQ(get_by_base_id(d, 7001), uint32_t{6});  // 9 has no MFT row
    CHECK_EQ(get_by_base_id(d, 7002), uint32_t{5});
    CHECK_EQ(get_by_base_id(d, 7003), uint32_t{99});  // no row for either: the highest
    CHECK_EQ(get_by_base_id(d, 0), uint32_t{0});
    CHECK(get_by_file_id(d, 4).empty());
    const ArchiveIdentity id = archive_identity_of(d);
    CHECK_EQ(id.file_ids, uint64_t{3});
    CHECK(s.build().ok());
    const Peek k = peek(s.db);
    CHECK_EQ(k.mapping.size(), size_t{3});
    CHECK_EQ(k.mapping.at(7001), 6LL);
    CHECK_EQ(k.mapping.at(7002), 5LL);
    CHECK_EQ(k.mapping.at(7003), 99LL);
    // The same pairs in another order: the same mapping and revision.
    std::reverse(a.table.begin(), a.table.end());
    write_archive(s.dat, a);
    Gw2Dat d2;
    load_dat_file(d2, s.dat.string());
    CHECK_EQ(get_by_base_id(d2, 7001), uint32_t{6});
    CHECK(archive_identity_of(d2) == id);
}

// #11: the rename is the cancellation cutoff. A cancel during reconciliation rolls it
// back and resumes; a cancel after completion keeps the candidate for publication.
CM_TEST(index_generation, a_cancel_up_to_the_rename_is_honoured) {
    {
        Sandbox s("late_cancel_reconcile");
        write_archive(s.dat, v1());
        CHECK(s.build().ok());
        const ArchiveIdentity id1 = identity_of(s.dat);
        write_archive(s.dat, v2());
        std::atomic<bool> cancel{false};
        BuildTestHooks h;
        h.fail = [&](const char* site) {
            if (std::strcmp(site, "reconcile_file_ids") == 0) cancel = true;  // the user clicks Cancel now
            return false;
        };
        const BuildResult r = s.build(&h, &cancel);
        CHECK(r.outcome == BuildOutcome::Cancelled);
        CHECK(published_is(peek(s.db), id1));
        CHECK_EQ(peek(s.working()).meta.at("generation_state"), std::string("working"));
        CHECK(s.build().ok());
        CHECK(published_is(peek(s.db), identity_of(s.dat)));
    }
    for (const char* at : {"before_revalidate", "before_prepare_target", "before_rename"}) {
        Sandbox s(std::string("late_cancel_") + at);
        write_archive(s.dat, v1());
        CHECK(s.build().ok());
        const ArchiveIdentity id1 = identity_of(s.dat);
        write_archive(s.dat, v2());
        std::atomic<bool> cancel{false};
        BuildTestHooks h;
        h.stop = [&](const char* step) {
            if (std::strcmp(step, at) == 0) cancel = true;
            return false;
        };
        const BuildResult r = s.build(&h, &cancel);
        CHECK_MSG(r.outcome == BuildOutcome::Cancelled, std::string("cancel at ") + at + ": " + r.message);
        CHECK(published_is(peek(s.db), id1));
        CHECK_EQ(peek(s.working()).meta.at("generation_state"), std::string("complete"));
        CHECK_EQ(processed_by(s), size_t{0});  // published as it was, nothing re-read
        CHECK(published_is(peek(s.db), identity_of(s.dat)));
    }
}

// #10: a replacement that cannot be read back is reported as replaced and unverified,
// not as "failed, untouched"; a transient failure to read back is retried.
CM_TEST(index_generation, replaced_and_verified_are_reported_separately) {
    Sandbox s("verify");
    write_archive(s.dat, v1());
    CHECK(s.build().ok());
    write_archive(s.dat, v2());
    BuildTestHooks h;
    int left = 2;  // a scanner holds the new file twice, then lets go
    h.fail = [&](const char* site) { return std::strcmp(site, "verify_published") == 0 && left-- > 0; };
    CHECK(s.build(&h).outcome == BuildOutcome::Completed);

    write_archive(s.dat, v3());
    h.fail = [](const char* site) { return std::strcmp(site, "verify_published") == 0; };
    const BuildResult r = s.build(&h);
    CHECK(r.outcome == BuildOutcome::ReplacedUnverified);
    CHECK(r.replaced());
    CHECK(r.message.find("replaced") != std::string::npos);
    CHECK(published_is(peek(s.db), identity_of(s.dat)));  // it was replaced
    CHECK(s.build().ok());                                // and the next run re-verifies it
}

// #10: with no working index, publication still checks the published one is complete.
CM_TEST(index_generation, publishing_with_no_working_index_checks_completeness) {
    Sandbox s("publish_nothing");
    write_archive(s.dat, v1());
    CHECK(s.build().ok());
    CHECK(publish_index(utf8(s.db), s.dat.string()).ok());
    CHECK(exec_on(s.db, "DELETE FROM entries WHERE base_id=5"));  // stamped complete, a row short
    const BuildResult r = publish_index(utf8(s.db), s.dat.string());
    CHECK(r.outcome == BuildOutcome::Failed);
    CHECK(r.message.find("entries") != std::string::npos);
    CHECK(s.build().ok());  // and a build repairs it
    CHECK(published_is(peek(s.db), identity_of(s.dat)));
}

// #5: the archive is held for the whole build: it cannot be replaced underneath it.
CM_TEST(index_generation, the_archive_cannot_be_replaced_during_a_build) {
    Sandbox s("pin");
    write_archive(s.dat, v1());
    const fs::path other = s.dir / "other.dat";
    write_archive(other, v2());
    BuildTestHooks h;
    int tried = 0;
    h.stop = [&](const char* step) {
        if (std::strcmp(step, "before_complete") != 0 && std::strcmp(step, "before_rename") != 0) return false;
        ++tried;
        CHECK_FALSE(MoveFileExW(other.c_str(), s.dat.c_str(), MOVEFILE_REPLACE_EXISTING));
        CHECK_FALSE(DeleteFileW(s.dat.c_str()));
        return false;
    };
    CHECK(s.build(&h).ok());
    CHECK_EQ(tried, 2);
    CHECK(published_is(peek(s.db), identity_of(s.dat)));
    // Released afterwards.
    CHECK(MoveFileExW(other.c_str(), s.dat.c_str(), MOVEFILE_REPLACE_EXISTING));
}

// #14 (with #2 and #4): real abrupt exits, by killing a child process.
CM_TEST(index_generation, a_killed_builder_is_recovered_by_the_next_run) {
    for (const char* at : {"batch_committed", "before_rename"}) {
        Sandbox s(std::string("kill_") + at);
        write_archive(s.dat, v1());
        CHECK(s.build().ok());
        const ArchiveIdentity id1 = identity_of(s.dat);
        write_archive(s.dat, v2());
        const fs::path signal = s.dir / "child.ready";
        Child c;
        const std::wstring args = L"build " + q(s.dat) + L" " + q(s.db) + L" " +
                                  fs::path(at).wstring() + L" " + q(signal);
        CHECK_MSG(c.start(args, signal), std::string("child did not reach ") + at);
        // While it holds the destination, another builder is turned away.
        const BuildResult busy = s.build(nullptr, nullptr, /*full=*/true);
        CHECK(busy.outcome == BuildOutcome::Failed);
        CHECK(busy.message.find("another build") != std::string::npos);
        c.kill();
        fs::remove(signal);
        CHECK(published_is(peek(s.db), id1));
        const size_t read = processed_by(s);
        if (std::strcmp(at, "before_rename") == 0) CHECK_EQ(read, size_t{0});  // the complete candidate, published
        else CHECK(read < 5);                                                // the committed batch is resumed
        CHECK(published_is(peek(s.db), identity_of(s.dat)));
        CHECK(listing(s.dir) == std::vector<std::string>({"gw2_index.db", "synth.dat"}));
    }
}

CM_TEST(index_generation, a_writer_killed_mid_transaction_leaves_a_journal_that_is_recovered) {
    Sandbox s("kill_journal");
    write_archive(s.dat, v1());
    CHECK(s.build().ok());
    const fs::path journal = fs::path(utf8(s.db) + "-journal"), signal = s.dir / "child.ready";
    {
        Child c;
        CHECK(c.start(L"hotjournal " + q(s.db) + L" " + q(signal), signal));
        c.kill();
    }
    fs::remove(signal);
    CHECK(fs::exists(journal));  // hot: the writer died holding it
    write_archive(s.dat, v2());
    CHECK(s.build().ok());
    CHECK(published_is(peek(s.db), identity_of(s.dat)));
    CHECK(peek(s.db).meta.count("uncommitted") == 0);
    CHECK(listing(s.dir) == std::vector<std::string>({"gw2_index.db", "synth.dat"}));
}

// ---- real data (a data skip without GW2_TEST_DAT and GW2_TEST_INDEX_DB, and always in the
//      Data-free gate: docs/testing.md)

/// The index the real-data suites use, judged against the real archive. A complete
/// index of this revision must answer once bound; any other (an older castlemist's,
/// or one built before the last patch) must not, which is what tells the user to
/// rebuild it. Read-only: the index is opened read-only and the archive only read.
CM_TEST(index_generation, the_real_index_is_judged_against_the_real_archive) {
    if (::castlemist::test::gate_data_free()) SKIP_NO_DATA("needs GW2_TEST_DAT and GW2_TEST_INDEX_DB");
    const char* dat = std::getenv("GW2_TEST_DAT");
    const char* idx = std::getenv("GW2_TEST_INDEX_DB");
    if (!dat || !idx || !fs::exists(dat) || !fs::exists(idx))
        SKIP_NO_DATA("needs GW2_TEST_DAT and GW2_TEST_INDEX_DB");
    // A failed CHECK must not leave the real archive bound, or the index open, for the
    // cases that run after this one in the same process.
    struct Unbind {
        ~Unbind() {
            castlemist::db::bind_archive("");
            castlemist::db::close();
        }
    } unbind;
    castlemist::db::bind_archive("");
    std::string err;
    const auto id = read_archive_identity(dat, err);
    CHECK(id.has_value());
    CHECK(id->entries > 800000);
    const std::string idx_s(idx);
    CHECK(castlemist::db::open(std::wstring(idx_s.begin(), idx_s.end()), err));
    const IndexStatus st = castlemist::db::status();
    castlemist::db::bind_archive(id->to_string());
    std::string why;
    const bool usable = castlemist::db::usable_for_archive(&why);
    const char* kind = st.generation == IndexGeneration::Complete  ? "complete"
                       : st.generation == IndexGeneration::Working ? "working"
                                                                   : "legacy (unverified)";
    std::printf("    real index: %s, %zu entries, archive %s; usable for it: %s%s%s\n", kind,
                castlemist::db::entry_count(), id->to_string().c_str(), usable ? "yes" : "no",
                usable ? "" : " -- ", why.c_str());
    if (st.generation == IndexGeneration::Complete && st.revision == id->to_string()) {
        CHECK(usable);
        CHECK_EQ(castlemist::db::entry_count(), static_cast<size_t>(id->entries));
        CHECK(castlemist::db::lookup(1).found);
        // Bound and answering: the content packs a content-map build starts from.
        CHECK(castlemist::db::query_base_ids("", "cntc", 0, false, false, 100000).size() >= 10);  // 32 on a retail dat
    } else {
        CHECK_FALSE(usable);
        CHECK_FALSE(castlemist::db::lookup(1).found);
    }
    castlemist::db::bind_archive("");
    castlemist::db::close();
}

// ---- clue tables (model -> texture, map -> model)

namespace {

/// A packfile of @p container whose GEOM chunk version is @p tag (byte 20), which the
/// fake clue reader below keys on.
std::string tagged_packfile(const char* container, uint8_t tag) {
    std::string p = bytes("PF\x01\x00\x00\x00\x0c\x00", 8) + std::string(container, 4);
    p += bytes("GEOM\x04\x00\x00\x00", 8);
    p += std::string(1, static_cast<char>(tag)) + std::string(3, '\0');
    return p;
}

/// baseIds 1..9: texture, table, model (tag 1), texture, texture, model (tag 2), map
/// (tag 1), model (tag 3), cinematic (no clues). Texture entry 1 has two fileIds (7001, 7101).
Archive clue_archive() {
    Archive a;
    const std::string tex = "ATEXDXT5" + std::string(24, '\0');
    a.rows = {{tex}, {""}, {tagged_packfile("MODL", 1)}, {tex}, {tex}, {tagged_packfile("MODL", 2)},
              {tagged_packfile("mapc", 1)}, {tagged_packfile("MODL", 3)}, {tagged_packfile("CINP", 0)}};
    a.table = {{7001, 1}, {7101, 1}, {7004, 4}, {7005, 5}, {8003, 3}, {8006, 6}, {8007, 7}, {8008, 8}};
    return a;
}

/// What the fake reader answers, by (container, tag). Tag 0xEE throws; tag 0xCC lists
/// more textures than an entry may have. Its answers move by `shift` (another reader)
/// plus the template's "shift" (another template): two readers, or two templates, that
/// give different valid answers for the same bytes (review R25 H1).
struct FakeClues {
    std::map<std::pair<std::string, uint8_t>, EntryClues> answers;
    std::shared_ptr<std::atomic<int>> calls = std::make_shared<std::atomic<int>>(0);
    uint32_t shift = 0;
    FakeClues() {
        EntryClues m1, m2, m3, map1;
        m1.status = m2.status = m3.status = map1.status = ClueRead::Ok;
        m1.textures = {7004, 7001};  // the builder sorts
        m2.textures = {7101, 7005};
        m3.textures = {7004, 7005, 9999, 7005};  // 9999 is in no entry; duplicates collapse
        map1.placements = {{8003, 2}, {8006, 1}, {8008, 5}};
        answers[{"MODL", 1}] = m1;
        answers[{"MODL", 2}] = m2;
        answers[{"MODL", 3}] = m3;
        answers[{"mapc", 1}] = map1;
    }
    ClueReader reader() const {
        const auto table = answers;
        const auto n = calls;
        const uint32_t own = shift;
        return [table, n, own](const std::string&, const std::string& container, const std::vector<uint8_t>& b,
                               const nlohmann::json& tpl, EntryClues& out) {
            ++*n;
            const uint8_t tag = b.size() > 20 ? b[20] : 0;
            if (tag == 0xEE) throw std::runtime_error("fake reader failure");
            if (tag == 0xCC) {
                out.status = ClueRead::Ok;
                for (uint32_t i = 0; i < kMaxClueTextures + 1; ++i) out.textures.push_back(i + 1);
                return;
            }
            const auto it = table.find({container, tag});
            if (it == table.end()) {
                out.status = ClueRead::Unsupported;
                return;
            }
            out = it->second;
            const auto t = tpl.find("shift");
            const uint32_t by = own + (t != tpl.end() && t->is_number_unsigned() ? t->get<uint32_t>() : 0u);
            for (uint32_t& x : out.textures) x += by;
            for (auto& [m, k] : out.placements) m += by;
        };
    }
};

struct ClueDump {
    std::map<long long, long long> status;                       // base_id -> status
    std::set<std::pair<long long, long long>> textures;          // (model base, texture fileId)
    std::set<std::tuple<long long, long long, long long>> maps;  // (map base, model fileId, placements)
    bool tables = false;
};

ClueDump clue_dump(const fs::path& p) {
    ClueDump d;
    sqlite3* db = nullptr;
    if (sqlite3_open_v2(utf8(p).c_str(), &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
        sqlite3_close(db);
        return d;
    }
    auto each = [&](const char* sql, auto&& fn) {
        sqlite3_stmt* st = nullptr;
        const bool ok = sqlite3_prepare_v2(db, sql, -1, &st, nullptr) == SQLITE_OK;
        if (ok)
            while (sqlite3_step(st) == SQLITE_ROW) fn(st);
        sqlite3_finalize(st);
        return ok;
    };
    d.tables = each("SELECT base_id, status FROM clue_reads", [&](sqlite3_stmt* st) {
        d.status[sqlite3_column_int64(st, 0)] = sqlite3_column_int64(st, 1);
    });
    each("SELECT base_id, texture_file_id FROM model_textures", [&](sqlite3_stmt* st) {
        d.textures.emplace(sqlite3_column_int64(st, 0), sqlite3_column_int64(st, 1));
    });
    each("SELECT base_id, model_file_id, placements FROM map_models", [&](sqlite3_stmt* st) {
        d.maps.emplace(sqlite3_column_int64(st, 0), sqlite3_column_int64(st, 1), sqlite3_column_int64(st, 2));
    });
    sqlite3_close(db);
    return d;
}

bool stamped_with_clues(const fs::path& p) {
    const Peek k = peek(p);
    return k.meta.count("clue_tables") && k.meta.at("clue_tables") == "1" && k.meta.count("clue_provenance") &&
           !k.meta.at("clue_provenance").empty();
}

/// clue_reads.provenance, by baseId.
std::map<long long, std::string> clue_provenance(const fs::path& p) {
    std::map<long long, std::string> out;
    sqlite3* db = nullptr;
    if (sqlite3_open_v2(utf8(p).c_str(), &db, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK) {
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT base_id, provenance FROM clue_reads", -1, &st, nullptr) == SQLITE_OK)
            while (sqlite3_step(st) == SQLITE_ROW) {
                const unsigned char* t = sqlite3_column_text(st, 1);
                out[sqlite3_column_int64(st, 0)] = t ? reinterpret_cast<const char*>(t) : "(null)";
            }
        sqlite3_finalize(st);
    }
    sqlite3_close(db);
    return out;
}

/// A build with @p reader (none = clues off) of revision @p rev; returns how many rows it read.
size_t clue_build(const Sandbox& s, const ClueReader& reader, const std::string& tpl, bool full = false,
                  const BuildTestHooks* hooks = nullptr, const std::string& rev = "1") {
    size_t processed = 0;
    BuildOptions o = s.options(hooks);
    o.full = full;
    o.template_path = tpl;
    o.clues = reader;
    o.clue_revision = rev;
    const BuildResult r = build_index(o, [&](const BuildProgress& p) { if (!p.loading_mft) processed = p.processed; },
                                      nullptr);
    CHECK_MSG(r.ok(), "build failed: " + r.message);
    return processed;
}

fs::path write_template(const Sandbox& s, const char* name, const char* text) {
    const fs::path tpl = s.dir / name;
    std::ofstream(tpl, std::ios::binary) << text;
    return tpl;
}

const std::set<std::pair<long long, long long>> kFakeTextures = {
    {3, 7001}, {3, 7004}, {6, 7005}, {6, 7101}, {8, 7004}, {8, 7005}, {8, 9999}};
const std::set<std::tuple<long long, long long, long long>> kFakeMaps = {{7, 8003, 2}, {7, 8006, 1}, {7, 8008, 5}};

} // namespace

CM_TEST(index_clues, revision_six_requires_the_material_table) {
    Sandbox s("material_table");
    write_archive(s.dat, clue_archive());
    const auto tpl = write_template(s, "tpl.json", R"({"chunks": {}})").string();
    FakeClues fake;
    clue_build(s, fake.reader(), tpl, false, nullptr, "6");
    CHECK(exec_on(s.db, "DROP TABLE model_materials"));
    const auto damaged = slurp(s.db);
    auto options = s.options();
    options.template_path = tpl;
    options.clues = fake.reader();
    options.clue_revision = "6";
    const auto result = build_index(options, nullptr, nullptr);
    CHECK(result.outcome == BuildOutcome::Failed);
    CHECK_MSG(result.message.find("missing model_materials") != std::string::npos, result.message);
    CHECK_MSG(result.message.find("--replace-damaged") != std::string::npos, result.message);
    CHECK(slurp(s.db) == damaged);
}

CM_TEST(index_clues, revision_eight_requires_the_shape_table) {
    Sandbox s("shape_table");
    write_archive(s.dat, clue_archive());
    const auto tpl = write_template(s, "tpl.json", R"({"chunks": {}})").string();
    FakeClues fake;
    clue_build(s, fake.reader(), tpl, false, nullptr, "8");
    CHECK(exec_on(s.db, "DROP TABLE model_shapes"));
    const auto damaged = slurp(s.db);
    auto options = s.options();
    options.template_path = tpl;
    options.clues = fake.reader();
    options.clue_revision = "8";
    const auto result = build_index(options, nullptr, nullptr);
    CHECK(result.outcome == BuildOutcome::Failed);
    CHECK_MSG(result.message.find("missing model_shapes") != std::string::npos, result.message);
    CHECK(slurp(s.db) == damaged);
}

CM_TEST(index_clues, revision_ten_requires_the_model_facts) {
    Sandbox s("fact_table");
    write_archive(s.dat, clue_archive());
    const auto tpl = write_template(s, "tpl.json", R"({"chunks": {}})").string();
    FakeClues fake;
    clue_build(s, fake.reader(), tpl, false, nullptr, "10");
    CHECK(exec_on(s.db, "DROP TABLE model_facts"));
    auto options = s.options();
    options.template_path = tpl;
    options.clues = fake.reader();
    options.clue_revision = "10";
    const auto result = build_index(options, nullptr, nullptr);
    CHECK(result.outcome == BuildOutcome::Failed);
    CHECK_MSG(result.message.find("missing model_facts") != std::string::npos, result.message);
}

// An index from before the facts answers that it needs an update, and the usual update reads
// only the entries that have clues. A model nothing was read of is there, and says so.
CM_TEST(index_clues, an_update_adds_the_model_facts_to_an_older_index) {
    Sandbox s("fact_update");
    Archive a = clue_archive();
    write_archive(s.dat, a);
    const auto tpl = write_template(s, "tpl.json", R"({"chunks": {}})").string();
    FakeClues fake;
    clue_build(s, fake.reader(), tpl, false, nullptr, "9");
    CHECK(exec_on(s.db, "DROP TABLE model_facts"));
    std::map<uint32_t, ModelFactsClue> rows;
    const auto query = [&] {
        castlemist::db::close();
        std::string err;
        CHECK_MSG(castlemist::db::open(s.db.wstring(), err), err);
        bind_archive(identity_of(s.dat).to_string());
        rows.clear();
        const auto answer = load_model_facts([&](uint32_t base, const ModelFactsClue& f, uint32_t, uint32_t) { rows[base] = f; });
        const auto table = load_fact_table();
        CHECK(table != nullptr);
        if (table) CHECK_EQ(table->has_models, answer == FactsAnswer::Ok);
        castlemist::db::close();
        bind_archive({});
        return answer;
    };
    CHECK(query() == FactsAnswer::OldIndex);
    ModelFactsClue f;
    f.meshes = 2;
    f.triangles = 70000;
    f.vertices = 40000;
    f.size[0] = 1.5f;
    f.size[1] = 0;
    f.size[2] = 300;
    f.glow = 1;
    f.shapes = 0;
    f.materials = 4;
    f.clips = 3;
    f.imports = 0;
    f.particles = 5;
    f.lights = ModelFactsClue::kUnread;
    f.streaks = 6;
    f.lightning = 7;
    f.bones = 8;
    fake.answers[{"MODL", 1}].model = f;
    const auto update = [&] { return clue_build(s, fake.reader(), tpl, false, nullptr, kIndexClueRevision); };
    CHECK_EQ(update(), size_t{4});  // three models and the map, no other entries
    CHECK(query() == FactsAnswer::Ok);
    size_t same = 0, unread = 0;
    for (const auto& [base, row] : rows) {
        same += row == f;
        unread += row == ModelFactsClue{};
    }
    CHECK_EQ(same, size_t{1});
    CHECK_EQ(unread, rows.size() - 1);
    CHECK(rows.size() >= 3);
    CHECK_EQ(update(), size_t{0});
    // The same row through a change of the archive, and a write that fails changes nothing.
    const auto published = peek(s.db).meta;
    f.triangles = 1;
    fake.answers[{"MODL", 1}].model = f;
    BuildTestHooks fail;
    fail.fail = [](const char* site) { return std::strcmp(site, "insert_clue_model") == 0; };
    BuildOptions opt = s.options(&fail);
    opt.template_path = tpl;
    opt.clues = fake.reader();
    opt.clue_revision = "11";
    CHECK_FALSE(build_index(opt, nullptr, nullptr).ok());
    CHECK(peek(s.db).meta == published);
    clue_build(s, fake.reader(), tpl, false, nullptr, "11");
    CHECK(query() == FactsAnswer::Ok);
    CHECK_EQ(std::count_if(rows.begin(), rows.end(), [&](const auto& r) { return r.second == f; }), 1);
}

CM_TEST(index_clues, revision_nine_requires_the_material_list) {
    for (const char* table : {"model_looks", "materials"}) {
        Sandbox s("look_tables");
        write_archive(s.dat, clue_archive());
        const auto tpl = write_template(s, "tpl.json", R"({"chunks": {}})").string();
        FakeClues fake;
        clue_build(s, fake.reader(), tpl, false, nullptr, "9");
        CHECK(exec_on(s.db, (std::string("DROP TABLE ") + table).c_str()));
        auto options = s.options();
        options.template_path = tpl;
        options.clues = fake.reader();
        options.clue_revision = "9";
        const auto result = build_index(options, nullptr, nullptr);
        CHECK(result.outcome == BuildOutcome::Failed);
        CHECK_MSG(result.message.find("missing model_looks or materials") != std::string::npos, result.message);
    }
}

// Each different material is kept once, whatever number of models wear it, and goes with
// the last of them. An index from before the list opens and says that it is old.
CM_TEST(index_clues, materials_upgrade_are_kept_once_and_follow_the_models) {
    Sandbox s("materials");
    auto a = clue_archive();
    a.rows[0] = {tagged_packfile("AMAT", 0)};
    a.table.emplace_back(8103, 3);
    write_archive(s.dat, a);
    const auto tpl = write_template(s, "tpl.json", R"({"chunks": {}})").string();
    FakeClues fake;
    struct Got {
        MaterialsAnswer state{}, answer{};
        std::vector<MaterialRow> rows, of_shader;
        size_t count = 0, count_of_shader = 0;
        std::vector<std::pair<uint64_t, uint32_t>> wearers;
        std::optional<MaterialRecord> record;
        std::vector<std::pair<uint32_t, uint64_t>> looks;
    };
    constexpr uint64_t kBig = 0xFFFF'FFFF'0000'0011ull;   // past what SQLite's signed numbers hold
    auto query = [&] {
        std::string err;
        CHECK_MSG(castlemist::db::open(s.db.wstring(), err), err);
        bind_archive(identity_of(s.dat).to_string());
        Got g;
        g.state = materials_state();
        g.answer = load_materials([&](const MaterialRow& r, std::span<const uint8_t>) { g.rows.push_back(r); });
        load_materials([&](const MaterialRow& r, std::span<const uint8_t>) { g.of_shader.push_back(r); }, 1);
        count_materials(g.count);
        count_materials(g.count_of_shader, 1);
        load_material_wearers([&](uint64_t look, uint32_t base) { g.wearers.emplace_back(look, base); });
        g.record = material_record(kBig);
        load_model_looks(3, [&](uint32_t slot, uint64_t look) { g.looks.emplace_back(slot, look); });
        castlemist::db::close();
        bind_archive({});
        return g;
    };
    clue_build(s, fake.reader(), tpl, false, nullptr, "8");
    CHECK(exec_on(s.db, "DROP TABLE model_looks; DROP TABLE materials"));
    Got old = query();
    CHECK(old.state == MaterialsAnswer::OldIndex && old.answer == MaterialsAnswer::OldIndex);
    CHECK(old.rows.empty() && old.wearers.empty() && !old.record && old.looks.empty());

    auto material = [](uint32_t slot, uint32_t shader, uint64_t look, uint8_t tag) {
        ModelMaterialClue m;
        m.slot = slot, m.material_file_id = shader, m.texture_count = 3, m.look = look, m.file_count = 2;
        m.setting_count = 4, m.main_texture = 7004, m.data = {tag, 1};
        return m;
    };
    auto& first = fake.answers[{"MODL", 1}];
    first.kind = "gm";
    first.materials = {material(0, 7001, kBig, 1), material(2, 7001, kBig, 1), material(5, 999999, 22, 2)};
    fake.answers[{"MODL", 2}].materials = {material(1, 7101, kBig, 1)};
    auto upgrade = [&] { return clue_build(s, fake.reader(), tpl, false, nullptr, kIndexClueRevision); };
    CHECK_EQ(upgrade(), size_t{4});
    for (int i = 0; i < 2; ++i) {
        const Got g = query();
        CHECK(g.state == MaterialsAnswer::Ok && g.answer == MaterialsAnswer::Ok);
        CHECK_EQ(g.rows.size(), size_t{2});
        if (g.rows.size() == 2) {
            CHECK_EQ(g.rows[0].look, kBig);
            CHECK_EQ(g.rows[0].model_count, 2u);   // two slots of one model are one model
            CHECK_EQ(g.rows[0].texture_count, 2u);
            CHECK_EQ(g.rows[0].setting_count, 4);
            CHECK_EQ(g.rows[0].main_texture, 7004u);
            CHECK_EQ(g.rows[0].shader_base_id, 1u);
            CHECK_EQ(g.rows[1].shader_file_id, 999999u);
            CHECK_EQ(g.rows[1].shader_base_id, 0u);
        }
        CHECK(g.of_shader.size() == 1 && g.of_shader[0].look == kBig);
        CHECK_EQ(g.count, size_t{2});
        CHECK_EQ(g.count_of_shader, size_t{1});
        CHECK(g.wearers.size() == 3);
        CHECK(g.record.has_value());
        if (g.record) {
            CHECK(g.record->data == (std::vector<uint8_t>{1, 1}));
            CHECK_EQ(g.record->models.size(), size_t{2});
            if (g.record->models.size() == 2) {
                CHECK_EQ(g.record->models[0].base_id, 3u);
                CHECK_EQ(g.record->models[0].file_id, 8003u);
                CHECK_EQ(g.record->models[0].slot, 0u);
                CHECK_EQ(g.record->models[1].slot, 1u);
            }
        }
        CHECK(g.looks == (std::vector<std::pair<uint32_t, uint64_t>>{{0, kBig}, {2, kBig}, {5, 22}}));
        CHECK_EQ(upgrade(), size_t{0});
    }
    // A build that fails at a material leaves the published rows alone.
    a.rows[2] = {tagged_packfile("MODL", 1), 41};
    write_archive(s.dat, a);
    first.materials = {material(0, 7001, 33, 3)};
    BuildTestHooks fail;
    fail.fail = [](const char* site) { return std::strcmp(site, "insert_clue_look") == 0; };
    BuildOptions opt = s.options(&fail);
    opt.template_path = tpl;
    opt.clues = fake.reader();
    opt.clue_revision = kIndexClueRevision;
    CHECK_FALSE(build_index(opt, nullptr, nullptr).ok());
    CHECK_EQ(upgrade(), size_t{1});
    const Got after = query();
    CHECK_EQ(after.rows.size(), size_t{2});   // 22 went with its last model
    for (const MaterialRow& r : after.rows) CHECK(r.look != 22 && r.model_count == 1);
    // Materials over the cap fail the model's clue read, not the build.
    fake.answers[{"MODL", 2}].materials[0].data.assign(kMaxClueMaterialBytes + 1, 0);
    clue_build(s, fake.reader(), tpl, true, nullptr, kIndexClueRevision);
    CHECK_EQ(query().rows.size(), size_t{1});
}

CM_TEST(index_clues, model_shapes_upgrade_and_follow_the_model) {
    Sandbox s("model_shapes");
    auto a = clue_archive();
    write_archive(s.dat, a);
    const auto tpl = write_template(s, "tpl.json", R"({"chunks": {}})").string();
    FakeClues fake;
    using Shapes = std::map<uint32_t, std::vector<uint8_t>>;
    std::vector<std::vector<uint32_t>> textures;
    std::vector<uint32_t> files;
    auto query = [&] {
        std::string err;
        CHECK_MSG(castlemist::db::open(s.db.wstring(), err), err);
        bind_archive(identity_of(s.dat).to_string());
        Shapes out;
        CHECK(load_model_shapes([&](uint32_t base, std::span<const uint8_t> shape, uint32_t rig) {
            out[base].assign(shape.begin(), shape.end());
            CHECK_EQ(rig, 0u);
        }));
        textures = model_texture_bases({3, 6, 1}).value_or(std::vector<std::vector<uint32_t>>{});
        files = lowest_file_ids({3, 1000}).value_or(std::vector<uint32_t>{});
        castlemist::db::close();
        bind_archive({});
        return out;
    };
    // An index from before the shapes opens, and has none.
    clue_build(s, fake.reader(), tpl, false, nullptr, "7");
    CHECK(exec_on(s.db, "DROP TABLE model_shapes"));
    CHECK(query().empty());
    CHECK_EQ(textures.size(), size_t{3});
    if (textures.size() == 3) CHECK(textures[0].size() == 2 && textures[1].size() == 2 && textures[2].empty());
    CHECK(files == (std::vector<uint32_t>{8003, 0}));

    auto& first = fake.answers[{"MODL", 1}];
    first.shape = {1, 2, 3};
    fake.answers[{"MODL", 2}].shape = {4, 5};
    auto upgrade = [&] { return clue_build(s, fake.reader(), tpl, false, nullptr, kIndexClueRevision); };
    CHECK(upgrade() > 0);
    CHECK(query() == (Shapes{{3, {1, 2, 3}}, {6, {4, 5}}}));
    CHECK_EQ(upgrade(), size_t{0});
    CHECK_EQ(query().size(), size_t{2});
    // A build that fails at a shape leaves the published rows alone.
    a.rows[2] = {tagged_packfile("MODL", 1), 41};
    write_archive(s.dat, a);
    first.shape = {9};
    BuildTestHooks fail;
    fail.fail = [](const char* site) { return std::strcmp(site, "insert_clue_shape") == 0; };
    BuildOptions opt = s.options(&fail);
    opt.template_path = tpl;
    opt.clues = fake.reader();
    opt.clue_revision = kIndexClueRevision;
    CHECK_FALSE(build_index(opt, nullptr, nullptr).ok());
    CHECK_EQ(upgrade(), size_t{1});
    CHECK(query() == (Shapes{{3, {9}}, {6, {4, 5}}}));
    // A model that became something else has none, and one over the cap fails its clue read.
    a.rows[2] = {tagged_packfile("CINP", 0), 42};
    write_archive(s.dat, a);
    CHECK_EQ(upgrade(), size_t{1});
    CHECK(query() == (Shapes{{6, {4, 5}}}));
    fake.answers[{"MODL", 2}].shape.assign(kMaxClueShapeBytes + 1, 7);
    clue_build(s, fake.reader(), tpl, true, nullptr, kIndexClueRevision);
    CHECK(query().empty());
}

CM_TEST(index_clues, an_empty_material_lookup_still_checks_the_open_generation) {
    Sandbox s("material_generation");
    write_archive(s.dat, clue_archive());
    const auto tpl = write_template(s, "tpl.json", R"({"chunks": {}})").string();
    FakeClues fake;
    clue_build(s, fake.reader(), tpl, false, nullptr, "6");
    std::string why;
    bind_archive(identity_of(s.dat).to_string());
    for (const auto* key : {"generation_id", "clue_provenance", "clue_tables"}) {
        CHECK_MSG(castlemist::db::open(s.db.wstring(), why), why);
        const auto rows = material_models(1, &why);
        CHECK(rows && rows->empty() && why.empty());
        const auto original = peek(s.db).meta.at(key);
        const auto update = [&](const std::string& value) {
            return exec_on(s.db, ("UPDATE meta SET value='" + value + "' WHERE key='" + key + "'").c_str());
        };
        CHECK(update("changed"));
        CHECK(!material_models(1, &why));
        CHECK_MSG(why.find("index changed") != std::string::npos, why);
        castlemist::db::close();
        CHECK(update(original));
    }
    bind_archive({});
}

CM_TEST(index_clues, material_slots_upgrade_deduplicate_and_follow_the_model) {
    Sandbox s("material_slots");
    auto a = clue_archive();
    a.rows[0] = {tagged_packfile("AMAT", 0)};
    a.table.emplace_back(8103, 3);
    write_archive(s.dat, a);
    const auto tpl = write_template(s, "tpl.json", R"({"chunks": {}})").string();
    FakeClues fake;
    clue_build(s, fake.reader(), tpl, false, nullptr, "5");
    CHECK(exec_on(s.db, "DROP TABLE model_materials"));
    auto query = [&] {
        std::string err;
        CHECK_MSG(castlemist::db::open(s.db.wstring(), err), err);
        bind_archive(identity_of(s.dat).to_string());
        const auto models = material_models(1);
        bind_archive("other");
        CHECK(!material_models(1, &err));
        CHECK_MSG(err.find("different revision of Gw2.dat") != std::string::npos, err);
        castlemist::db::close();
        bind_archive({});
        return models;
    };
    CHECK(!query());
    auto& first = fake.answers[{"MODL", 1}];
    first.kind = "gm";
    first.materials = {{0, 7001, 1}, {2, 7101, 3}, {4, 7001, 0}};
    fake.answers[{"MODL", 2}].materials = {{1, 7101, 5}};
    auto upgrade = [&] { return clue_build(s, fake.reader(), tpl, false, nullptr, kIndexClueRevision); };
    CHECK_EQ(upgrade(), size_t{4});  // three models and the map, no other entries
    for (int i = 0; i < 2; ++i) {
        auto rows = query();
        CHECK(rows && rows->size() == 2);
        if (rows && rows->size() == 2) {
            CHECK_EQ((*rows)[0].base_id, 3u);
            CHECK_EQ((*rows)[0].file_id, 8003u);
            CHECK_EQ((*rows)[0].material_file_id, 7101u);
            CHECK((*rows)[0].other_material_ids == std::vector<uint32_t>{7001});
            CHECK_EQ((*rows)[0].texture_count, 3u);
            CHECK_EQ((*rows)[1].base_id, 6u);
        }
        CHECK_EQ(upgrade(), size_t{0});
    }
    // A failed replacement of a slot must leave the published rows untouched.
    const auto published = peek(s.db).meta;
    a.rows[2] = {tagged_packfile("MODL", 1), 41};
    write_archive(s.dat, a);
    first.materials = {{0, 7001, 2}};
    BuildTestHooks fail;
    fail.fail = [](const char* site) { return std::strcmp(site, "insert_clue_material") == 0; };
    BuildOptions opt = s.options(&fail);
    opt.template_path = tpl;
    opt.clues = fake.reader();
    opt.clue_revision = kIndexClueRevision;
    CHECK_FALSE(build_index(opt, nullptr, nullptr).ok());
    CHECK(peek(s.db).meta == published);
    CHECK_EQ(upgrade(), size_t{1});
    const auto replaced = query();
    CHECK(replaced && replaced->size() == 2 && replaced->front().material_file_id == 7001 &&
          replaced->front().other_material_ids.empty() && replaced->front().texture_count == 2);

    a.rows[2] = {tagged_packfile("CINP", 0), 42};  // same length, different MFT CRC
    write_archive(s.dat, a);
    CHECK_EQ(upgrade(), size_t{1});
    const auto rows = query();
    CHECK(rows && rows->size() == 1 && rows->front().base_id == 6);
}

CM_TEST(index_clues, only_containers_with_clues_are_read_for_them) {
    CHECK(is_clue_container("MODL"));
    CHECK(is_clue_container("mapc"));
    CHECK(is_clue_container("cmaC"));
    CHECK_FALSE(is_clue_container("modl"));
    CHECK_FALSE(is_clue_container("MODL "));
    CHECK(is_clue_container("ASND"));
    CHECK(is_clue_container("AFNT"));
    CHECK(is_clue_container("txtm"));
    CHECK_FALSE(is_clue_container("CINP"));
    CHECK_FALSE(is_clue_container(""));
    // Beyond packfiles: the entries the catalogue's byte readers file.
    for (const char* type : {"text", "dds", "png", "jpeg", "webp"}) CHECK(is_clue_entry(type, ""));
    CHECK_FALSE(is_clue_entry("strs", ""));  // its language comes from the text manifest
    CHECK(is_clue_entry("packfile", "MODL"));
    CHECK_FALSE(is_clue_entry("packfile", "CINP"));
    CHECK_FALSE(is_clue_entry("texture", ""));
    CHECK_FALSE(is_clue_entry("binary", ""));
    CHECK_FALSE(is_clue_entry("text", "MODL") && !is_clue_entry("text", ""));
}

CM_TEST(index_clues, manifest_paths_and_links_survive_index_upgrade_and_replacement) {
    Sandbox s("manifest_clues");
    Archive archive = clue_archive();
    // A complete main v1 chunk header. The fake clue reader supplies its rows.
    archive.rows.back() = {bytes("PF\x05\x00\x00\x00\x0c\x00", 8) + "cmaCmain" +
                           bytes("\x08\x00\x00\x00\x01\x00\x10\x00\x00\x00\x00\x00", 12)};
    archive.table.emplace_back(8103, 3);
    archive.table.emplace_back(8203, 3);
    write_archive(s.dat, archive);
    const fs::path tpl = write_template(s, "tpl.json", R"({"chunks": {}})");
    const ClueReader reader = [](const std::string&, const std::string& container, const std::vector<uint8_t>&,
                                 const nlohmann::json&, EntryClues& out) {
        out.status = ClueRead::Ok;
        if (container == "cmaC")
            out.manifest_models = {{8203, 126, ""}, {8003, 0, ""}, {8003, 123, "Creature\\Crab.amdl2"},
                                   {8003, 124, "Creature\\Other.amdl2"}, {8006, 125, ""}};
    };
    CHECK_EQ(clue_build(s, reader, tpl.string(), false, nullptr, "2"), size_t{9});
    // Simulate a published generation from before cmaC had clue rows.
    CHECK(exec_on(s.db, "DROP TABLE manifest_models; DELETE FROM clue_reads WHERE base_id=9;"));
    CHECK_EQ(clue_build(s, reader, tpl.string(), false, nullptr, "2"), size_t{0});
    auto check_index = [&](bool has_clues) {
        std::string error;
        CHECK_MSG(castlemist::db::open(s.db.wstring(), error), error);
        castlemist::db::bind_archive(identity_of(s.dat).to_string());
        std::map<uint32_t, std::string> paths;
        castlemist::db::load_model_asset_paths([&](uint32_t model, const char* path) {
            paths.try_emplace(model, path);
        });
        const auto link = castlemist::db::model_collision_file_id(8003);
        const auto alias = castlemist::db::model_collision_file_id(8103);
        CHECK(link.has_value() == has_clues);
        CHECK(alias.has_value() == has_clues);
        if (has_clues) {
            CHECK_EQ(*link, 123u);
            CHECK_EQ(*alias, 126u);
            const auto exact_alias = castlemist::db::model_collision_file_id(8203);
            CHECK(exact_alias.has_value());
            CHECK_EQ(*exact_alias, 126u);
            CHECK(!castlemist::db::model_collision_file_id(8008));
            // The other way round: a collision file names its model and the path.
            const auto model = castlemist::db::collision_model_link(123);
            CHECK(model.has_value());
            if (model) {
                CHECK_EQ(model->model_file_id, 8003u);
                CHECK_EQ(model->asset_path, "Creature" + std::string(1, char(92)) + "Crab.amdl2");
            }
            CHECK(!castlemist::db::collision_model_link(8003));   // a model is no collision file
            CHECK(!castlemist::db::collision_model_link(0));
            CHECK_EQ(paths.size(), size_t{1});
            CHECK_EQ(paths.at(3), "Creature\\Crab.amdl2");
            CHECK(castlemist::db::packfiles_with_chunk("main", 1) == std::vector<uint32_t>{9});
        } else {
            CHECK(paths.empty());
        }
        castlemist::db::bind_archive("other");
        CHECK(castlemist::db::packfiles_with_chunk("main", 1).empty());
        CHECK(!castlemist::db::model_collision_file_id(8003));
        CHECK(!castlemist::db::collision_model_link(123));
        castlemist::db::close();
        castlemist::db::bind_archive({});
    };
    check_index(false);
    CHECK_EQ(clue_build(s, reader, tpl.string(), false, nullptr, "3"), size_t{5});
    check_index(true);

    // Losing just the table leaves the stamp and the cmaC read record intact.
    // The same reader must reject that generation instead of reporting it up to date.
    CHECK(exec_on(s.db, "DROP TABLE manifest_models"));
    const auto damaged = slurp(s.db);
    auto options = s.options();
    options.template_path = tpl.string();
    options.clues = reader;
    options.clue_revision = "3";
    const auto result = build_index(options, nullptr, nullptr);
    CHECK(result.outcome == BuildOutcome::Failed);
    CHECK_MSG(result.message.find("manifest_models") != std::string::npos, result.message);
    CHECK(slurp(s.db) == damaged);

    // On a patch the old index seeds a new one. Re-read the manifest as well as
    // the changed entry, even though its read record still matches.
    ++archive.rows[0].crc;
    write_archive(s.dat, archive);
    CHECK_EQ(clue_build(s, reader, tpl.string(), false, nullptr, "3"), size_t{2});
    check_index(true);

    // The table alone is insufficient too. Keep a working copy from before the
    // damage, then check that resuming it also invalidates reads for a lost table.
    CHECK(fs::copy_file(s.db, s.working()));
    CHECK(exec_on(s.working(), "UPDATE meta SET value='working' WHERE key='generation_state';"
                               "DROP TABLE manifest_models;"));
    CHECK(exec_on(s.db, "DELETE FROM clue_reads WHERE base_id=9"));
    const auto uncovered = build_index(options, nullptr, nullptr);
    CHECK(uncovered.outcome == BuildOutcome::Failed);
    CHECK_MSG(uncovered.message.find("incomplete clue provenance") != std::string::npos, uncovered.message);
    ++archive.rows[0].crc;
    write_archive(s.dat, archive);
    CHECK_EQ(clue_build(s, reader, tpl.string(), false, nullptr, "3"), size_t{2});
    check_index(true);

    // A manifest changed to another type loses its rows.
    archive.rows.back() = {"strs" + std::string(28, '\0')};
    write_archive(s.dat, archive);
    CHECK_EQ(clue_build(s, reader, tpl.string(), false, nullptr, "3"), size_t{1});
    check_index(false);
}

// Clue tables need a reader and a template; with both, every model and map has a
// clue_reads row and the index is stamped. Without, nothing is stamped.
CM_TEST(index_clues, the_stamp_needs_a_reader_and_a_template) {
    Sandbox s("clue_stamp");
    write_archive(s.dat, clue_archive());
    const FakeClues fake;
    const fs::path tpl = write_template(s, "tpl.json", R"({"chunks": {}})");

    CHECK_EQ(clue_build(s, {}, tpl.string()), size_t{9});  // no reader
    CHECK_FALSE(stamped_with_clues(s.db));
    ClueDump d = clue_dump(s.db);
    CHECK(d.tables);  // created empty
    CHECK(d.status.empty() && d.textures.empty() && d.maps.empty());

    // A reader but no template: the reader is never called.
    CHECK_EQ(clue_build(s, fake.reader(), ""), size_t{0});
    CHECK_EQ(fake.calls->load(), 0);
    CHECK_FALSE(stamped_with_clues(s.db));

    // Both: only the models and the map are read again (4 of 9 rows).
    CHECK_EQ(clue_build(s, fake.reader(), tpl.string()), size_t{4});
    CHECK_EQ(fake.calls->load(), 4);
    CHECK(stamped_with_clues(s.db));
    CHECK(published_is(peek(s.db), identity_of(s.dat)));
    d = clue_dump(s.db);
    CHECK(d.status == (std::map<long long, long long>{{3, 0}, {6, 0}, {7, 0}, {8, 0}}));
    CHECK(d.textures == kFakeTextures);
    CHECK(d.maps == kFakeMaps);

    // Nothing changed: nothing read, rows and stamp kept.
    CHECK_EQ(clue_build(s, fake.reader(), tpl.string()), size_t{0});
    CHECK_EQ(fake.calls->load(), 4);
    CHECK(stamped_with_clues(s.db));
    CHECK(clue_dump(s.db).textures == kFakeTextures);

    // A full build gives the same rows.
    CHECK_EQ(clue_build(s, fake.reader(), tpl.string(), /*full=*/true), size_t{9});
    d = clue_dump(s.db);
    CHECK(stamped_with_clues(s.db));
    CHECK(d.textures == kFakeTextures);
    CHECK(d.maps == kFakeMaps);
}

// An index written before the clue tables existed (no tables at all) still reads, says
// it has no clues, and is upgraded by re-reading its models and maps only.
CM_TEST(index_clues, an_index_without_the_tables_reads_and_upgrades) {
    Sandbox s("clue_old");
    write_archive(s.dat, clue_archive());
    const fs::path tpl = write_template(s, "tpl.json", R"({"chunks": {}})");
    CHECK_EQ(clue_build(s, {}, tpl.string()), size_t{9});
    CHECK(exec_on(s.db, "DROP TABLE clue_reads; DROP TABLE model_textures; DROP TABLE map_models;"));
    CHECK_FALSE(clue_dump(s.db).tables);

    std::string err;
    CHECK(castlemist::db::open(s.db.wstring(), err));
    castlemist::db::bind_archive(identity_of(s.dat).to_string());
    CHECK(castlemist::db::usable_for_archive());
    CHECK(castlemist::db::lookup(3).found);
    CHECK_FALSE(castlemist::db::status().clue_tables);
    CHECK(castlemist::db::rare_texture_shares(3, 10).empty());
    size_t total = 99;
    CHECK(castlemist::db::maps_placing(3, 10, &total).empty());
    CHECK_EQ(total, size_t{0});
    castlemist::db::close();

    // A build without a reader leaves it as it is.
    CHECK_EQ(clue_build(s, {}, tpl.string()), size_t{0});
    CHECK_FALSE(stamped_with_clues(s.db));
    CHECK(published_is(peek(s.db), identity_of(s.dat)));

    const FakeClues fake;
    CHECK_EQ(clue_build(s, fake.reader(), tpl.string()), size_t{4});
    CHECK(stamped_with_clues(s.db));
    CHECK(clue_dump(s.db).textures == kFakeTextures);
}

// An index of clue revision 3 from before the texture tables (no texture_metadata, no
// texture_mips, no texture_tables stamp) gains them on the next incremental build, which
// reads the texture entries and nothing else: the clue rows, their provenance and the
// clue stamp come through untouched, and no clue is read again.
CM_TEST(index_clues, an_index_without_texture_tables_gains_them_and_keeps_its_clues) {
    Sandbox s("clue_textures");
    write_archive(s.dat, clue_archive());
    const fs::path tpl = write_template(s, "tpl.json", R"({"chunks": {}})");
    const FakeClues fake;
    CHECK_EQ(clue_build(s, fake.reader(), tpl.string(), false, nullptr, "3"), size_t{9});
    CHECK(stamped_with_clues(s.db));
    CHECK(peek(s.db).meta["texture_tables"] == kIndexTextureRevision);
    CHECK(exec_on(s.db, "DROP TABLE texture_mips; DROP TABLE texture_metadata;"
                        "DELETE FROM meta WHERE key='texture_tables';"));
    const ClueDump before = clue_dump(s.db);
    const auto provenance = clue_provenance(s.db);
    const std::string stamp = peek(s.db).meta["clue_provenance"];
    CHECK(stamp.starts_with("r3:"));
    const int calls = fake.calls->load();

    // Base ids 1, 4 and 5 are the textures.
    CHECK_EQ(clue_build(s, fake.reader(), tpl.string(), false, nullptr, "3"), size_t{3});
    CHECK_EQ(fake.calls->load(), calls);
    const ClueDump after = clue_dump(s.db);
    CHECK(after.status == before.status);
    CHECK(after.textures == before.textures);
    CHECK(after.maps == before.maps);
    CHECK(clue_provenance(s.db) == provenance);
    CHECK(stamped_with_clues(s.db));
    Peek k = peek(s.db);
    CHECK(k.meta["clue_provenance"] == stamp);
    CHECK(k.meta["texture_tables"] == kIndexTextureRevision);
    CHECK(published_is(k, identity_of(s.dat)));
    CHECK(entry_text(s.db, 1, "type") == "texture");
    {
        sqlite3* db = nullptr;
        int64_t rows = -1;
        if (sqlite3_open_v2(utf8(s.db).c_str(), &db, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK) {
            sqlite3_stmt* st = nullptr;
            if (sqlite3_prepare_v2(db, "SELECT COUNT(*) FROM texture_metadata t JOIN entries e USING (base_id) "
                                       "WHERE e.type = 'texture' AND t.fingerprint = e.fingerprint "
                                       "AND t.provenance = ?", -1, &st, nullptr) == SQLITE_OK) {
                sqlite3_bind_text(st, 1, kIndexTextureRevision, -1, SQLITE_STATIC);
                if (sqlite3_step(st) == SQLITE_ROW) rows = sqlite3_column_int64(st, 0);
            }
            sqlite3_finalize(st);
        }
        sqlite3_close(db);
        CHECK_EQ(rows, int64_t{3});
    }
    // The reader sees both kinds of table.
    std::string err;
    CHECK(castlemist::db::open(s.db.wstring(), err));
    castlemist::db::bind_archive(identity_of(s.dat).to_string());
    CHECK(castlemist::db::status().clue_tables);
    CHECK(castlemist::db::status().texture_tables);
    CHECK(castlemist::db::lookup_texture(4).found);
    CHECK_FALSE(castlemist::db::lookup_texture(3).found);  // a model
    CHECK_FALSE(castlemist::db::rare_texture_shares(3, 10).empty());
    castlemist::db::close();
    castlemist::db::bind_archive("");

    // Nothing left to do.
    CHECK_EQ(clue_build(s, fake.reader(), tpl.string(), false, nullptr, "3"), size_t{0});
    CHECK_EQ(fake.calls->load(), calls);
}

CM_TEST(index_clues, the_reader_still_answers_with_older_clues) {
    Sandbox s("clue_revision");
    write_archive(s.dat, clue_archive());
    const FakeClues fake;
    const fs::path tpl = write_template(s, "tpl.json", R"({"chunks": {}})");
    const std::string archive = identity_of(s.dat).to_string();
    for (const char* revision : {"2", kIndexClueRevision}) {
        CHECK(clue_build(s, fake.reader(), tpl.string(), false, nullptr, revision) > 0);
        std::string err;
        CHECK(castlemist::db::open(s.db.wstring(), err));
        castlemist::db::bind_archive(archive);
        const IndexStatus st = castlemist::db::status();
        CHECK(st.matched && st.clue_tables);
        const ModelClues clues = model_clues(3);
        CHECK(clues.answer == ClueAnswer::Answered);
        CHECK_EQ(clues.shares.size(), size_t{2});
        castlemist::db::close();
    }
    castlemist::db::bind_archive("");
}

// The queries the guess worker makes: rare shared textures (compared by entry, so two
// fileIds of one texture are one texture) and the maps placing a model.
CM_TEST(index_clues, queries_answer_rare_textures_and_maps) {
    Sandbox s("clue_query");
    write_archive(s.dat, clue_archive());
    const FakeClues fake;
    const fs::path tpl = write_template(s, "tpl.json", R"({"chunks": {}})");
    CHECK_EQ(clue_build(s, fake.reader(), tpl.string()), size_t{9});

    std::string err;
    CHECK(castlemist::db::open(s.db.wstring(), err));
    castlemist::db::bind_archive(identity_of(s.dat).to_string());
    CHECK(castlemist::db::status().clue_tables);

    // Model 3: texture entry 1 (7001; model 6 lists it as 7101) and entry 4 (with 8).
    auto shares = castlemist::db::rare_texture_shares(3, 3);
    CHECK_EQ(shares.size(), size_t{2});
    if (shares.size() == 2) {
        CHECK_EQ(shares[0].texture_file_id, 7001u);
        CHECK_EQ(shares[0].models, 2u);
        CHECK(shares[0].others == std::vector<uint32_t>{6});
        CHECK_EQ(shares[1].texture_file_id, 7004u);
        CHECK(shares[1].others == std::vector<uint32_t>{8});
    }
    // Over the cap (2 models > 1): nothing.
    CHECK(castlemist::db::rare_texture_shares(3, 1).empty());
    CHECK(castlemist::db::rare_texture_shares(3, 0).empty());
    CHECK_EQ(castlemist::db::rare_texture_shares(3, 3, 1).size(), size_t{1});  // max_textures
    // Model 8: 9999 resolves to no entry and no other model lists it: not a share.
    shares = castlemist::db::rare_texture_shares(8, 3);
    CHECK_EQ(shares.size(), size_t{2});
    // Not a model, or nothing at all.
    CHECK(castlemist::db::rare_texture_shares(7, 3).empty());
    CHECK(castlemist::db::rare_texture_shares(0, 3).empty());
    CHECK(castlemist::db::rare_texture_shares(0xFFFFFFFFu, 3).empty());

    size_t total = 0;
    auto maps = castlemist::db::maps_placing(8, 4, &total);
    CHECK_EQ(total, size_t{1});
    CHECK(maps.size() == 1 && maps[0].map_base_id == 7u && maps[0].placements == 5u);
    maps = castlemist::db::maps_placing(3, 4);
    CHECK(maps.size() == 1 && maps[0].placements == 2u);
    CHECK(castlemist::db::maps_placing(3, 0, &total).empty());
    CHECK_EQ(total, size_t{1});  // the total still counts
    CHECK(castlemist::db::maps_placing(1, 4).empty());
    const auto placed = castlemist::db::placed_models();
    CHECK(placed.has_value());
    if (placed) {
        CHECK(placed->size() >= 2);
        for (size_t i = 0; i < placed->size(); ++i) {   // each as maps_placing() has it, most first
            const auto& m = (*placed)[i];
            uint32_t n = 0;
            for (const auto& at : castlemist::db::maps_placing(m.base_id, 100, &total)) n += at.placements;
            CHECK_EQ(m.placements, n);
            CHECK_EQ(size_t{m.maps}, total);
            CHECK(m.file_id != 0);
            if (i) CHECK((*placed)[i - 1].placements >= m.placements);
        }
    }

    // Another revision bound: no answers.
    castlemist::db::bind_archive("cmrev1:1:1:00");
    CHECK(castlemist::db::rare_texture_shares(3, 3).empty());
    CHECK(castlemist::db::maps_placing(3, 4).empty());
    CHECK(!castlemist::db::placed_models());
    castlemist::db::close();
}

// A reader that throws, or answers past the caps, fails that entry's clues only: the
// build completes and is stamped (the entry was read; it has no clues).
CM_TEST(index_clues, a_failing_reader_fails_one_entry_not_the_build) {
    Sandbox s("clue_fail");
    Archive a = clue_archive();
    a.rows[5].payload = tagged_packfile("MODL", 0xEE);
    a.rows[7].payload = tagged_packfile("MODL", 0xCC);
    write_archive(s.dat, a);
    const FakeClues fake;
    const fs::path tpl = write_template(s, "tpl.json", R"({"chunks": {}})");
    CHECK_EQ(clue_build(s, fake.reader(), tpl.string()), size_t{9});
    CHECK(published_is(peek(s.db), identity_of(s.dat)));
    CHECK(stamped_with_clues(s.db));
    const ClueDump d = clue_dump(s.db);
    CHECK(d.status == (std::map<long long, long long>{{3, 0}, {6, 2}, {7, 0}, {8, 2}}));
    CHECK(d.textures == (std::set<std::pair<long long, long long>>{{3, 7001}, {3, 7004}}));
    // Failed entries are not retried by an unchanged rebuild.
    CHECK_EQ(clue_build(s, fake.reader(), tpl.string()), size_t{0});
}

// A template change re-reads every model's and map's clues (review R25 H1: a template
// can change what the same bytes decode to), Unsupported ones included.
CM_TEST(index_clues, a_template_change_re_reads_every_clue_entry) {
    Sandbox s("clue_tpl");
    Archive a = clue_archive();
    a.rows[5].payload = tagged_packfile("MODL", 9);  // the fake reader does not know tag 9
    write_archive(s.dat, a);
    const FakeClues fake;
    const fs::path tpl = write_template(s, "tpl.json", R"({"chunks": {}})");
    CHECK_EQ(clue_build(s, fake.reader(), tpl.string()), size_t{9});
    CHECK_EQ(clue_dump(s.db).status.at(6), 1LL);
    CHECK(stamped_with_clues(s.db));
    write_template(s, "tpl.json", R"({"chunks": {"GEOM": {"3": "GeomV3"}}})");
    CHECK_EQ(clue_build(s, fake.reader(), tpl.string()), size_t{4});
    CHECK(stamped_with_clues(s.db));
    CHECK_EQ(clue_dump(s.db).status.at(6), 1LL);
    // The same template again: nothing.
    CHECK_EQ(clue_build(s, fake.reader(), tpl.string()), size_t{0});
}

// Archive changes: a changed model is read again with its clues; a removed one takes
// its rows with it; a build without the reader drops the stamp (its changed rows have
// no clues) and the next build with it reads just those.
CM_TEST(index_clues, clue_rows_follow_their_entries) {
    Sandbox s("clue_change");
    Archive a = clue_archive();
    write_archive(s.dat, a);
    const FakeClues fake;
    const fs::path tpl = write_template(s, "tpl.json", R"({"chunks": {}})");
    CHECK_EQ(clue_build(s, fake.reader(), tpl.string()), size_t{9});

    // Model 8 removed (with the cinematic row after it). The file-id table keeps its size, so
    // the other payloads stay where they were; 8008 now maps past the last entry.
    Archive b = a;
    b.rows.resize(7);
    write_archive(s.dat, b);
    CHECK_EQ(clue_build(s, fake.reader(), tpl.string()), size_t{0});
    CHECK(published_is(peek(s.db), identity_of(s.dat)));
    CHECK(stamped_with_clues(s.db));
    ClueDump d = clue_dump(s.db);
    CHECK(d.status == (std::map<long long, long long>{{3, 0}, {6, 0}, {7, 0}}));
    CHECK(d.textures == (std::set<std::pair<long long, long long>>{{3, 7001}, {3, 7004}, {6, 7005}, {6, 7101}}));

    // Model 3 changed, built without the reader: no clues for it, no stamp.
    b.rows[2].crc = 0x99;
    write_archive(s.dat, b);
    CHECK_EQ(clue_build(s, {}, tpl.string()), size_t{1});
    CHECK_FALSE(stamped_with_clues(s.db));
    d = clue_dump(s.db);
    CHECK(d.status.count(3) == 0);
    CHECK(d.textures == (std::set<std::pair<long long, long long>>{{6, 7005}, {6, 7101}}));

    // With the reader again: that one entry.
    CHECK_EQ(clue_build(s, fake.reader(), tpl.string()), size_t{1});
    CHECK(stamped_with_clues(s.db));
    CHECK_EQ(clue_dump(s.db).textures.size(), size_t{4});
}

// A builder that predates the clue tables re-reads a patched model and leaves its clue
// rows (and drops the stamp): those rows carry the old fingerprint, so the next build
// with a reader reads that model again instead of trusting them.
CM_TEST(index_clues, clue_rows_of_other_bytes_are_read_again) {
    Sandbox s("clue_stale");
    write_archive(s.dat, clue_archive());
    const FakeClues fake;
    const fs::path tpl = write_template(s, "tpl.json", R"({"chunks": {}})");
    CHECK_EQ(clue_build(s, fake.reader(), tpl.string()), size_t{9});
    CHECK(exec_on(s.db, "UPDATE clue_reads SET fingerprint='stale' WHERE base_id=3;"
                        "DELETE FROM meta WHERE key='clue_tables';"));
    CHECK_FALSE(stamped_with_clues(s.db));
    CHECK_EQ(clue_build(s, fake.reader(), tpl.string()), size_t{1});
    CHECK(stamped_with_clues(s.db));
    CHECK(clue_dump(s.db).textures == kFakeTextures);
}

// ---- review R25: clue provenance (H1), the working-file reader (H2), the bounded queue
// (M4), the bounded queries (M5) and determinism (L3)

namespace {

/// The ordered clue answers of every model of @p db, through index_db as the guess
/// worker asks (bound to @p id), for comparing builds.
std::string query_dump(const fs::path& db, const ArchiveIdentity& id, const std::vector<uint32_t>& models) {
    std::string out, err;
    if (!castlemist::db::open(db.wstring(), err)) return "open failed: " + err;
    castlemist::db::bind_archive(id.to_string());
    for (uint32_t m : models) {
        const ModelClues c = model_clues(m, {});
        out += std::to_string(m) + ":" + std::to_string(static_cast<int>(c.answer)) + ":";
        for (const TextureShare& s : c.shares) {
            out += "t" + std::to_string(s.texture_file_id) + "/" + std::to_string(s.texture_base_id) + "/" +
                   std::to_string(s.models) + "[";
            for (uint32_t o : s.others) out += std::to_string(o) + ",";
            out += "]";
        }
        for (const MapPlacement& p : c.maps) out += "m" + std::to_string(p.map_base_id) + "x" + std::to_string(p.placements);
        out += "#" + std::to_string(c.map_total) + ";";
    }
    castlemist::db::bind_archive("");
    castlemist::db::close();
    return out;
}

const std::vector<uint32_t> kClueModels = {3, 6, 8};

} // namespace

// Two readers, or two templates, that give different valid answers for the same bytes:
// every clue row records which one read it, and a build with the other reads them all
// again (review R25 H1). The archive is the same throughout, so only provenance can tell.
CM_TEST(index_clues, rows_carry_the_reader_and_template_that_read_them) {
    Sandbox s("clue_prov");
    write_archive(s.dat, clue_archive());
    FakeClues a, b;
    b.shift = 100000;  // reader b: other answers for the same bytes
    const fs::path t1 = write_template(s, "t1.json", R"({"chunks": {}})");
    const fs::path t2 = write_template(s, "t2.json", R"({"chunks": {}, "shift": 500000})");

    CHECK_EQ(clue_build(s, a.reader(), t1.string(), false, nullptr, "1"), size_t{9});
    CHECK(stamped_with_clues(s.db));
    CHECK(clue_dump(s.db).textures == kFakeTextures);
    const auto p1 = clue_provenance(s.db);
    CHECK_EQ(p1.size(), size_t{4});
    CHECK_EQ(peek(s.db).meta.at("clue_provenance"), p1.at(3));

    // Reader b, revision 2: all four read again, b's answers.
    CHECK_EQ(clue_build(s, b.reader(), t1.string(), false, nullptr, "2"), size_t{4});
    CHECK(stamped_with_clues(s.db));
    ClueDump d = clue_dump(s.db);
    CHECK(d.textures.count({3, 107001}) == 1 && d.textures.count({3, 7001}) == 0);
    const auto p2 = clue_provenance(s.db);
    CHECK(p2.at(3) != p1.at(3));
    for (const auto& [base, prov] : p2) CHECK_EQ(prov, p2.at(3));

    // Template t2 with reader b: again all four, now shifted by both.
    CHECK_EQ(clue_build(s, b.reader(), t2.string(), false, nullptr, "2"), size_t{4});
    d = clue_dump(s.db);
    CHECK(d.textures.count({3, 607001}) == 1);
    CHECK(d.maps.count({7, 608003, 2}) == 1);
    // Unchanged: nothing.
    CHECK_EQ(clue_build(s, b.reader(), t2.string(), false, nullptr, "2"), size_t{0});
    CHECK(stamped_with_clues(s.db));
}

// A build with clues off (another template) in between: it changes the index's template
// digest but leaves the clue rows of the old template behind, unstamped. The next build
// with clues and that template must read them all again -- the old code re-read only
// Unsupported rows when the digest differed, and here it no longer does.
namespace {

/// entry_facts and entry_links, as (base_id, kind, width, height) and (base_id, file_id, tag).
struct FactDump {
    std::set<std::tuple<long long, std::string, long long, long long>> facts;
    std::set<std::tuple<long long, long long, long long>> links;
};

FactDump fact_dump(const fs::path& p) {
    FactDump d;
    sqlite3* db = nullptr;
    if (sqlite3_open_v2(utf8(p).c_str(), &db, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK) {
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT base_id, kind, width, height FROM entry_facts", -1, &st, nullptr) ==
            SQLITE_OK)
            while (sqlite3_step(st) == SQLITE_ROW) {
                const unsigned char* k = sqlite3_column_text(st, 1);
                d.facts.emplace(sqlite3_column_int64(st, 0), k ? reinterpret_cast<const char*>(k) : "",
                                sqlite3_column_int64(st, 2), sqlite3_column_int64(st, 3));
            }
        sqlite3_finalize(st);
        st = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT base_id, file_id, tag FROM entry_links", -1, &st, nullptr) == SQLITE_OK)
            while (sqlite3_step(st) == SQLITE_ROW)
                d.links.emplace(sqlite3_column_int64(st, 0), sqlite3_column_int64(st, 1), sqlite3_column_int64(st, 2));
        sqlite3_finalize(st);
    }
    sqlite3_close(db);
    return d;
}

/// The links of @p d, for a failure message.
std::string links_text(const FactDump& d) {
    std::string t = "links";
    for (const auto& [b, f, tag] : d.links)
        t += " " + std::to_string(b) + ":" + std::to_string(f) + ":" + std::to_string(tag);
    return t;
}

/// The catalogue's facts, as a reader that knows only them: a model's parts, the files a
/// text manifest lists by language and a font table's glyph pages, and an image's size.
ClueReader fact_reader() {
    return [](const std::string& type, const std::string& container, const std::vector<uint8_t>&,
              const nlohmann::json&, EntryClues& out) {
        out.status = ClueRead::Ok;
        if (container == "MODL") out.kind = "gsm";
        else if (container == "txtm") out.links = {{8001, 1}, {8002, 3}, {8001, 2}};  // 8001 twice: kept once
        else if (container == "AFNT") out.links = {{8003, 0}};
        else if (type == "png") out.width = 8, out.height = 4;
        else out.status = ClueRead::Unsupported;
    };
}

} // namespace

/// baseIds 1..6: model, the file-id table, text manifest, font table, image, cinematic;
/// fileIds 8001..8003 name the cinematic, 9001 the model, 9003 the manifest.
Archive fact_archive() {
    Archive a;
    std::string png = "\x89PNG\r\n\x1a\n";
    png += std::string(24, '\0');
    a.rows = {{tagged_packfile("MODL", 1)}, {""}, {tagged_packfile("txtm", 0)}, {tagged_packfile("AFNT", 0)}, {png},
              {tagged_packfile("CINP", 0)}};
    a.table = {{8001, 6}, {8002, 6}, {8003, 6}, {9001, 1}, {9003, 3}};
    return a;
}

// The fact tables (clue revision 4) are written with the other clue rows, kept by a
// build that changes nothing (its reconcile step included), and leave with their entry.
CM_TEST(index_clues, the_catalogue_facts_follow_their_entries) {
    Sandbox s("clue_facts");
    Archive a = fact_archive();
    write_archive(s.dat, a);
    const fs::path tpl = write_template(s, "tpl.json", R"({"chunks": {}})");
    CHECK_EQ(clue_build(s, fact_reader(), tpl.string(), false, nullptr, "4"), size_t{6});
    const FactDump want{{{1, "gsm", 0, 0}, {5, "", 8, 4}}, {{3, 8001, 1}, {3, 8002, 3}, {4, 8003, 0}}};
    FactDump d = fact_dump(s.db);
    CHECK(d.facts == want.facts);
    CHECK_MSG(d.links == want.links, links_text(d));

    // Nothing changed: nothing read, every row kept.
    CHECK_EQ(clue_build(s, fact_reader(), tpl.string(), false, nullptr, "4"), size_t{0});
    d = fact_dump(s.db);
    CHECK(d.facts == want.facts);
    CHECK(d.links == want.links);

    // The manifest becomes a cinematic: its links go, the font table's stay.
    a.rows[2] = {tagged_packfile("CINP", 1)};
    ++a.rows[2].crc;  // the MFT says it changed
    write_archive(s.dat, a);
    CHECK_EQ(clue_build(s, fact_reader(), tpl.string(), false, nullptr, "4"), size_t{1});
    d = fact_dump(s.db);
    CHECK(d.links == (std::set<std::tuple<long long, long long, long long>>{{4, 8003, 0}}));
    CHECK(d.facts == want.facts);

    // A full build gives the same rows.
    CHECK_EQ(clue_build(s, fact_reader(), tpl.string(), true, nullptr, "4"), size_t{6});
    CHECK(fact_dump(s.db).links == (std::set<std::tuple<long long, long long, long long>>{{4, 8003, 0}}));
}

CM_TEST(index_clues, model_rig_links_survive_publication_and_leave_with_the_model) {
    Sandbox s("clue_model_rig");
    Archive a = fact_archive();
    write_archive(s.dat, a);
    const auto tpl = write_template(s, "tpl.json", R"({"chunks": {}})");
    const ClueReader read = [](const std::string&, const std::string& container,
                               const std::vector<uint8_t>&, const nlohmann::json&, EntryClues& out) {
        out.status = ClueRead::Ok;
        if (container == "MODL") {
            out.kind = "gacx";
            out.links = {{3141, kModelRigLinkTag}};
        }
    };
    clue_build(s, read, tpl.string(), false, nullptr, kIndexClueRevision);
    const std::vector<std::pair<uint32_t, uint32_t>> want{{1, 3141}};
    std::vector<std::pair<uint32_t, uint32_t>> links;
    std::string error;
    CHECK(castlemist::db::open(s.db.wstring(), error));
    castlemist::db::bind_archive(identity_of(s.dat).to_string());
    CHECK(load_model_rig_links([&](uint32_t base, uint32_t file) { links.emplace_back(base, file); }));
    CHECK(links == want);
    castlemist::db::bind_archive("");
    castlemist::db::close();

    CHECK_EQ(clue_build(s, read, tpl.string(), false, nullptr, kIndexClueRevision), size_t{0});
    CHECK_EQ(fact_dump(s.db).links.size(), size_t{1});
    a.rows[0] = {tagged_packfile("CINP", 1)};
    ++a.rows[0].crc;
    write_archive(s.dat, a);
    clue_build(s, read, tpl.string(), false, nullptr, kIndexClueRevision);
    CHECK(fact_dump(s.db).links.empty());
}

// An index of clue revision 3 (from before the fact tables, which it lacks) updated to
// revision 4 one row per batch, the update failing at the last fact or link insert,
// after earlier batches committed, then run again: it reads only what was not
// committed, and ends with the same facts and links as a clean revision 4 build.
CM_TEST(index_clues, an_update_from_revision_3_resumes_to_the_same_facts) {
    Sandbox f("clue_facts_clean");
    write_archive(f.dat, fact_archive());
    const fs::path ftpl = write_template(f, "tpl.json", R"({"chunks": {}})");
    clue_build(f, fact_reader(), ftpl.string(), false, nullptr, "4");
    const FactDump want = fact_dump(f.db);
    CHECK(!want.facts.empty() && !want.links.empty());
    // A revision 3 index without the fact tables, as an older builder left it.
    auto seed = [](const std::string& name) {
        auto s = std::make_unique<Sandbox>(name);
        write_archive(s->dat, fact_archive());
        const fs::path tpl = write_template(*s, "tpl.json", R"({"chunks": {}})");
        clue_build(*s, fact_reader(), tpl.string(), false, nullptr, "3");
        CHECK(exec_on(s->db, "DROP TABLE entry_facts; DROP TABLE entry_links;"));
        CHECK(fact_dump(s->db).facts.empty());
        return std::make_pair(std::move(s), tpl);
    };
    for (const char* site : {"insert_clue_fact", "insert_clue_link"}) {
        // The update undisturbed: how many entries it reads, how often it reaches the site.
        int total = 0;
        size_t read_all = 0;
        {
            auto [c, tpl] = seed(std::string("clue_facts_count_") + site);
            BuildTestHooks count;
            count.batch_rows = 1;
            count.fail = [&](const char* at) { return std::strcmp(at, site) == 0 && (++total, false); };
            read_all = clue_build(*c, fact_reader(), tpl.string(), false, &count, "4");
            CHECK(fact_dump(c->db).facts == want.facts);
        }
        CHECK_MSG(total >= 2, std::string(site) + " reached fewer than twice");
        // The same update failing at the site's last call: the batches before it commit.
        auto [s, tpl] = seed(std::string("clue_facts_r3_") + site);
        int calls = 0;
        BuildTestHooks fail_last;
        fail_last.batch_rows = 1;
        fail_last.fail = [&](const char* at) { return std::strcmp(at, site) == 0 && ++calls == total; };
        BuildOptions o = s->options(&fail_last);
        o.template_path = tpl.string();
        o.clues = fact_reader();
        o.clue_revision = "4";
        CHECK_FALSE(build_index(o, nullptr, nullptr).ok());
        CHECK_EQ(calls, total);
        CHECK(fs::exists(s->working()));
        // The retry reuses the committed rows: it reads fewer entries than the whole update.
        const size_t read_again = clue_build(*s, fact_reader(), tpl.string(), false, nullptr, "4");
        CHECK_MSG(read_again < read_all,
                  std::string(site) + ": read " + std::to_string(read_again) + " of " + std::to_string(read_all));
        const FactDump d = fact_dump(s->db);
        CHECK_MSG(d.facts == want.facts, site);
        CHECK_MSG(d.links == want.links, std::string(site) + " " + links_text(d));
    }
}

// The category tree's loaders (index_db.h): base-id order, no statement left open by a
// callback that throws (a connection with one lingers after close and holds the file),
// and an SQLite failure reported instead of a part taken for the whole.
CM_TEST(index_clues, the_catalogue_loaders_release_their_statements_and_report_failures) {
    Sandbox s("clue_facts_load");
    write_archive(s.dat, fact_archive());
    const fs::path tpl = write_template(s, "tpl.json", R"({"chunks": {}})");
    clue_build(s, fact_reader(), tpl.string(), false, nullptr, "4");
    const fs::path moved = fs::path(utf8(s.db) + ".moved");
    auto movable = [&] {
        std::error_code ec;
        fs::rename(s.db, moved, ec);
        if (ec) return false;
        fs::rename(moved, s.db, ec);
        return !ec;
    };
    std::string err;
    CHECK(castlemist::db::open(s.db.wstring(), err));
    castlemist::db::bind_archive(identity_of(s.dat).to_string());
    CHECK(castlemist::db::status().fact_tables);
    CHECK_FALSE(movable());  // open: the file is held (what the checks below rely on)
    std::vector<uint32_t> bases, facts;
    CHECK(load_catalog_entries([&](const CatalogEntryRow& r) { bases.push_back(r.base_id); }));
    CHECK_EQ(bases.size(), size_t{6});
    CHECK(std::is_sorted(bases.begin(), bases.end()));
    CHECK(load_entry_facts([&](uint32_t b, const char*, uint32_t, uint32_t) { facts.push_back(b); }));
    CHECK(facts == (std::vector<uint32_t>{1, 5}));
    CHECK(load_model_words([](uint32_t, const char*) { CHECK(false); }));
    // A model's words stand behind its parts: the parts are the fact, the words apart.
    castlemist::db::close();
    CHECK(exec_on(s.db, "UPDATE entry_facts SET kind='gsm Skull pile' WHERE base_id=5"));
    CHECK(castlemist::db::open(s.db.wstring(), err));
    std::string kind, words;
    CHECK(load_entry_facts([&](uint32_t b, const char* k, uint32_t, uint32_t) { if (b == 5) kind = k; }));
    CHECK(load_model_words([&](uint32_t b, const char* w) { words += std::to_string(b) + w; }));
    CHECK_EQ(kind, std::string("gsm"));
    CHECK_EQ(words, std::string("5Skull pile"));
    int thrown = 0;
    try {
        load_entry_facts([](uint32_t, const char*, uint32_t, uint32_t) { throw std::runtime_error("stop"); });
    } catch (const std::runtime_error&) {
        ++thrown;
    }
    try {
        load_catalog_entries([](const CatalogEntryRow&) { throw std::runtime_error("stop"); });
    } catch (const std::runtime_error&) {
        ++thrown;
    }
    CHECK_EQ(thrown, 2);
    castlemist::db::bind_archive("");
    castlemist::db::close();
    CHECK(movable());  // closed for good: no statement kept the connection alive

    // A fact table the stamp promises but SQLite cannot read: false, not an empty answer.
    CHECK(exec_on(s.db, "ALTER TABLE entry_facts RENAME TO entry_facts_gone;"));
    CHECK(castlemist::db::open(s.db.wstring(), err));
    castlemist::db::bind_archive(identity_of(s.dat).to_string());
    CHECK(castlemist::db::status().fact_tables);
    CHECK_FALSE(load_entry_facts([](uint32_t, const char*, uint32_t, uint32_t) {}));
    CHECK(load_font_glyph_files([](uint32_t) {}));
    CHECK(load_catalog_entries([](const CatalogEntryRow&) {}));
    castlemist::db::bind_archive("");
    castlemist::db::close();
    // No index that may answer: no entries is no catalogue.
    CHECK_FALSE(load_catalog_entries([](const CatalogEntryRow&) {}));
}

CM_TEST(index_clues, a_build_without_clues_in_between_cannot_stamp_stale_rows) {
    Sandbox s("clue_between");
    write_archive(s.dat, clue_archive());
    FakeClues fake;
    const fs::path t1 = write_template(s, "t1.json", R"({"chunks": {}})");
    const fs::path t2 = write_template(s, "t2.json", R"({"chunks": {}, "shift": 500000})");
    CHECK_EQ(clue_build(s, fake.reader(), t1.string()), size_t{9});
    CHECK(stamped_with_clues(s.db));

    CHECK_EQ(clue_build(s, {}, t2.string()), size_t{0});  // clues off, template t2
    CHECK_FALSE(stamped_with_clues(s.db));
    CHECK(clue_dump(s.db).textures == kFakeTextures);       // t1's rows, still there
    CHECK_EQ(peek(s.db).meta.at("template_digest").size(), size_t{64});

    CHECK_EQ(clue_build(s, fake.reader(), t2.string()), size_t{4});
    CHECK(stamped_with_clues(s.db));
    const ClueDump d = clue_dump(s.db);
    CHECK(d.textures.count({3, 507001}) == 1 && d.textures.count({3, 7001}) == 0);

    // A clue_tables stamp without its provenance (what a builder that did not check each
    // row's provenance wrote) does not count: the index answers no clues, and the next
    // build verifies the rows and stamps them properly without reading anything.
    CHECK(exec_on(s.db, "DELETE FROM meta WHERE key='clue_provenance';"));
    std::string err;
    CHECK(castlemist::db::open(s.db.wstring(), err));
    castlemist::db::bind_archive(identity_of(s.dat).to_string());
    CHECK_FALSE(castlemist::db::status().clue_tables);
    CHECK(model_clues(3).answer == ClueAnswer::NoTables);
    castlemist::db::bind_archive("");
    castlemist::db::close();
    CHECK_EQ(clue_build(s, fake.reader(), t2.string()), size_t{0});
    CHECK(stamped_with_clues(s.db));
}

// An upgrade to another template stopped part-way (a crash after a committed batch),
// then a build with clues off, then the upgrade again: the result is the same as a
// fresh build with the new template.
CM_TEST(index_clues, a_stopped_upgrade_resumes_with_the_new_provenance) {
    Sandbox s("clue_stop");
    write_archive(s.dat, clue_archive());
    FakeClues fake;
    const fs::path t1 = write_template(s, "t1.json", R"({"chunks": {}})");
    const fs::path t2 = write_template(s, "t2.json", R"({"chunks": {}, "shift": 500000})");
    CHECK_EQ(clue_build(s, fake.reader(), t1.string()), size_t{9});

    BuildTestHooks stop_after_one;
    stop_after_one.batch_rows = 1;
    stop_after_one.stop = [](const char* step) { return std::strcmp(step, "batch_committed") == 0; };
    BuildOptions o = s.options(&stop_after_one);
    o.template_path = t2.string();
    o.clues = fake.reader();
    o.clue_revision = "1";
    CHECK_FALSE(build_index(o, nullptr, nullptr).ok());
    CHECK(fs::exists(s.working()));
    CHECK(stamped_with_clues(s.db));  // the published index is untouched
    CHECK(clue_dump(s.db).textures == kFakeTextures);

    // Clues off: it finishes the entries the stopped build had marked for reading (their
    // clue rows go), and publishes without the stamp.
    CHECK(clue_build(s, {}, t2.string()) <= size_t{4});
    CHECK_FALSE(stamped_with_clues(s.db));
    CHECK(clue_build(s, fake.reader(), t2.string()) > 0);
    CHECK(stamped_with_clues(s.db));
    const ClueDump resumed = clue_dump(s.db);

    Sandbox f("clue_stop_fresh");
    write_archive(f.dat, clue_archive());
    const fs::path ft2 = write_template(f, "t2.json", R"({"chunks": {}, "shift": 500000})");
    CHECK_EQ(clue_build(f, fake.reader(), ft2.string()), size_t{9});
    const ClueDump fresh = clue_dump(f.db);
    CHECK(resumed.status == fresh.status);
    CHECK(resumed.textures == fresh.textures);
    CHECK(resumed.maps == fresh.maps);
    CHECK(clue_provenance(s.db) == clue_provenance(f.db));
}

// Review R25 H2. Publication deferred (a reader holds the published index), so archive
// A's complete generation waits in out.db.working. A reader opens that file directly and
// binds A. Then a build for archive B reuses the working file in place and commits a
// batch of B's rows before it stops. From then on that reader answers nothing -- not B's
// rows against A's ids -- though its cached stamp still says A. The app holding the
// published out.db is unaffected.
CM_TEST(index_clues, a_reader_of_a_working_file_answers_nothing_once_a_build_reuses_it) {
    Sandbox s("clue_working");
    FakeClues fake;
    const fs::path tpl = write_template(s, "tpl.json", R"({"chunks": {}})");
    Archive a0 = clue_archive();
    a0.rows[4].crc = 0x40;  // A0: one texture's row differs
    write_archive(s.dat, a0);
    CHECK_EQ(clue_build(s, fake.reader(), tpl.string()), size_t{9});
    const ArchiveIdentity id0 = identity_of(s.dat);

    // Something holds the published file open: publication of A is deferred.
    sqlite3* holder = nullptr;
    CHECK(sqlite3_open_v2(utf8(s.db).c_str(), &holder, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK);
    sqlite3_stmt* hold = nullptr;
    CHECK(sqlite3_prepare_v2(holder, "SELECT COUNT(*) FROM entries", -1, &hold, nullptr) == SQLITE_OK);
    CHECK(sqlite3_step(hold) == SQLITE_ROW);  // a read transaction stays open while the statement is
    write_archive(s.dat, clue_archive());
    const ArchiveIdentity ida = identity_of(s.dat);
    BuildOptions o = s.options();
    o.template_path = tpl.string();
    o.clues = fake.reader();
    o.clue_revision = "1";
    const BuildResult deferred = build_index(o, nullptr, nullptr);
    CHECK_MSG(deferred.outcome == BuildOutcome::PendingPromotion, deferred.message);
    CHECK_EQ(peek(s.working()).meta.at("generation_state"), std::string("complete"));

    // The candidate reader, bound to A: it answers A's clues.
    std::string err;
    CHECK(castlemist::db::open(s.working().wstring(), err));
    castlemist::db::bind_archive(ida.to_string());
    CHECK(castlemist::db::status().matched);
    ModelClues c = model_clues(3);
    CHECK(c.answer == ClueAnswer::Answered);
    CHECK(!c.shares.empty() && c.shares[0].texture_file_id == 7001u);
    CHECK(castlemist::db::lookup(3).found);

    // Archive B: model 3's bytes (and clues) change. Its build reuses the working file in
    // place and stops after its first batch -- B's row for model 3 is committed.
    Archive b = clue_archive();
    b.rows[2].payload = tagged_packfile("MODL", 3);
    b.rows[2].crc = 0x77;
    write_archive(s.dat, b);
    BuildTestHooks stop_after_one;
    stop_after_one.batch_rows = 1;
    stop_after_one.stop = [](const char* step) { return std::strcmp(step, "batch_committed") == 0; };
    BuildOptions ob = s.options(&stop_after_one);
    ob.template_path = tpl.string();
    ob.clues = fake.reader();
    ob.clue_revision = "1";
    CHECK_FALSE(build_index(ob, nullptr, nullptr).ok());
    CHECK_EQ(peek(s.working()).meta.at("generation_state"), std::string("working"));

    // The candidate's cached stamp still says A, but nothing answers from the file.
    CHECK(castlemist::db::status().matched);
    c = model_clues(3);
    CHECK(c.answer == ClueAnswer::Changed);
    CHECK(c.shares.empty() && c.maps.empty());
    CHECK(castlemist::db::rare_texture_shares(3, 10).empty());
    CHECK_FALSE(castlemist::db::lookup(3).found);
    CHECK(castlemist::db::query_base_ids("", "MODL", 0, false, false, 100).empty());
    CHECK_EQ(castlemist::db::entry_count(), size_t{0});
    CHECK(castlemist::db::containers().empty());
    castlemist::db::bind_archive("");
    castlemist::db::close();

    // The published index, opened as the app opens it, still answers for A0.
    sqlite3_finalize(hold);
    sqlite3_close(holder);
    CHECK(castlemist::db::open(s.db.wstring(), err));
    castlemist::db::bind_archive(id0.to_string());
    CHECK(castlemist::db::status().matched);
    CHECK(castlemist::db::lookup(3).found);
    CHECK_EQ(castlemist::db::entry_count(), size_t{9});
    c = model_clues(3);
    CHECK(c.answer == ClueAnswer::Answered && !c.shares.empty());
    castlemist::db::bind_archive("");
    castlemist::db::close();
}

namespace {

/// clue_archive() with @p extra more models (tag 0xBB: a large clue payload).
Archive big_clue_archive(size_t extra) {
    Archive a = clue_archive();
    for (size_t i = 0; i < extra; ++i) {
        a.rows.push_back({tagged_packfile("MODL", 0xBB)});
        a.table.emplace_back(20000 + static_cast<uint32_t>(i), static_cast<uint32_t>(a.rows.size()));
    }
    return a;
}

FakeClues big_fake() {
    FakeClues f;
    EntryClues big;
    big.status = ClueRead::Ok;
    for (uint32_t t = 0; t < 1000; ++t) big.textures.push_back(30000 + t);
    f.answers[{"MODL", 0xBB}] = big;
    return f;
}

} // namespace

// Review R25 M4: a writer slower than the readers holds them back. The queue never holds
// more than its cap (each entry here is about 4 KB of textures), and a cancel while the
// producers wait ends the build promptly; the next build resumes to the same rows a
// build that was never cancelled writes.
CM_TEST(index_clues, a_slow_writer_holds_the_readers_back_and_a_cancel_still_ends_the_build) {
    Sandbox s("clue_queue");
    write_archive(s.dat, big_clue_archive(40));
    const FakeClues fake = big_fake();
    const fs::path tpl = write_template(s, "tpl.json", R"({"chunks": {}})");

    std::atomic<size_t> high{0}, pushes{0};
    BuildTestHooks h;
    h.batch_rows = 5;
    h.queue_bytes = 12000;  // about two entries
    h.queued = [&](size_t bytes) {
        ++pushes;
        size_t was = high.load();
        while (bytes > was && !high.compare_exchange_weak(was, bytes)) {
        }
    };
    h.fail = [](const char* site) {
        if (std::strcmp(site, "insert_entry") == 0) Sleep(3);  // the slow writer
        return false;
    };
    BuildOptions o = s.options(&h);
    o.threads = 4;
    o.template_path = tpl.string();
    o.clues = fake.reader();
    o.clue_revision = "1";
    CHECK(build_index(o, nullptr, nullptr).ok());
    CHECK_EQ(pushes.load(), size_t{49});
    CHECK(high.load() > 4000);
    CHECK_MSG(high.load() <= 12000, "queued " + std::to_string(high.load()) + " bytes, cap 12000");
    CHECK(stamped_with_clues(s.db));
    const ClueDump full = clue_dump(s.db);
    CHECK_EQ(full.textures.size(), kFakeTextures.size() + 40 * 1000);

    // Again from nothing, cancelled once a few entries are queued: the producers are
    // waiting on the full queue, and must notice.
    Sandbox c("clue_queue_cancel");
    write_archive(c.dat, big_clue_archive(40));
    const fs::path ctpl = write_template(c, "tpl.json", R"({"chunks": {}})");
    std::atomic<bool> cancel{false};
    pushes = 0;
    h.queued = [&](size_t) {
        if (++pushes == 6) cancel = true;
    };
    BuildOptions oc = c.options(&h);
    oc.threads = 4;
    oc.template_path = ctpl.string();
    oc.clues = fake.reader();
    oc.clue_revision = "1";
    const auto t0 = std::chrono::steady_clock::now();
    const BuildResult r = build_index(oc, nullptr, &cancel);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    CHECK(r.outcome == BuildOutcome::Cancelled);
    CHECK_MSG(ms < 5000, "cancel took " + std::to_string(ms) + " ms");
    CHECK(pushes.load() < 49);
    CHECK(clue_build(c, fake.reader(), ctpl.string()) > 0);
    CHECK(stamped_with_clues(c.db));
    const ClueDump resumed = clue_dump(c.db);
    CHECK(resumed.status == full.status);
    CHECK(resumed.textures == full.textures);
}

// Review R25 M5: one texture entry with many fileIds, each listed by another model. The
// query follows the entry's fileIds and stops one model past the cap instead of
// gathering every user; the other texture still answers. A cancel or a spent budget
// interrupts a long query on the clue connection and is not an answer.
CM_TEST(index_clues, many_alias_hits_stay_within_the_query_limits) {
    Sandbox s("clue_alias");
    // baseId 1: texture T (fileIds 8000..8299), 2: table, 3: texture U (9001),
    // 4..303: models; model i lists T's alias 8000 + (i - 4); models 4 and 5 also list U.
    // Model 4 also lists an unshared texture (8999).
    // 304..306: maps placing model 4 (fileId 10004).
    Archive a;
    const std::string tex = "ATEXDXT5" + std::string(24, '\0');
    a.rows = {{tex}, {""}, {tex}};
    for (uint32_t i = 0; i < 300; ++i) a.rows.push_back({tagged_packfile("MODL", 1)});
    for (int m = 0; m < 3; ++m) a.rows.push_back({tagged_packfile("mapc", 1)});
    for (uint32_t i = 0; i < 300; ++i) a.table.emplace_back(8000 + i, 1);
    a.table.emplace_back(9001, 3);
    for (uint32_t b = 4; b <= 306; ++b) a.table.emplace_back(10000 + b, b);
    write_archive(s.dat, a);
    // The reader keys on the entry's fileId-free bytes, so it answers by the order it is
    // called in: one thread, baseIds in order.
    auto next_model = std::make_shared<std::atomic<uint32_t>>(4);
    const ClueReader reader = [next_model](const std::string&, const std::string& container,
                                           const std::vector<uint8_t>&, const nlohmann::json&, EntryClues& out) {
        out.status = ClueRead::Ok;
        if (container == "mapc") {
            out.placements = {{10004, 2}};
            return;
        }
        const uint32_t b = (*next_model)++;
        out.textures = {8000 + (b - 4)};
        if (b == 4) out.textures.push_back(8999);
        if (b == 4 || b == 5) out.textures.push_back(9001);
    };
    const fs::path tpl = write_template(s, "tpl.json", R"({"chunks": {}})");
    CHECK_EQ(clue_build(s, reader, tpl.string()), size_t{306});
    CHECK(stamped_with_clues(s.db));

    std::string err;
    CHECK(castlemist::db::open(s.db.wstring(), err));
    castlemist::db::bind_archive(identity_of(s.dat).to_string());
    ModelClues c = model_clues(4);
    CHECK(c.answer == ClueAnswer::Answered);
    CHECK_EQ(c.shares.size(), size_t{1});  // T is over the cap; U is shared with model 5
    if (c.shares.size() == 1) {
        CHECK_EQ(c.shares[0].texture_file_id, 9001u);
        CHECK_EQ(c.shares[0].texture_base_id, 3u);
        CHECK(c.shares[0].others == std::vector<uint32_t>{5});
    }
    // Three of the model's texture rows, eleven of T's users, one of 8999's,
    // two of U's, and three map rows.
    CHECK_MSG(c.rows_read <= 3 + 11 + 1 + 2 + 3, "read " + std::to_string(c.rows_read) + " rows");
    CHECK_EQ(c.map_total, size_t{3});
    CHECK_FALSE(c.map_total_capped);

    ModelClueLimits lim;
    lim.max_textures = 1;
    c = model_clues(4, lim);
    CHECK(c.answer == ClueAnswer::Answered);
    CHECK_EQ(c.shares.size(), size_t{1});
    CHECK_EQ(c.shares[0].texture_file_id, 9001u);

    lim.max_texture_rows = 2;
    c = model_clues(4, lim);
    CHECK(c.answer == ClueAnswer::Answered);
    CHECK(c.shares.empty());  // U is past the scan cap.
    CHECK_EQ(c.map_total, size_t{3});
    CHECK_MSG(c.rows_read <= 2 + 11 + 1 + 3, "read " + std::to_string(c.rows_read) + " rows");

    lim = {};
    lim.max_map_rows = 2;
    c = model_clues(4, lim);
    CHECK(c.map_total_capped);
    CHECK_EQ(c.map_total, size_t{2});

    // A cap past every user: T is followed through all 300 fileIds -- long enough for the
    // progress handler -- and a cancel or a spent budget interrupts it.
    lim = {};
    lim.max_models = 1000;
    lim.max_texture_files = 1000;
    c = model_clues(4, lim);
    CHECK(c.answer == ClueAnswer::Answered);
    CHECK_EQ(c.shares.size(), size_t{2});
    CHECK_EQ(c.shares[0].models, 2u);
    CHECK_EQ(c.shares[1].models, 300u);
    std::atomic<bool> cancel{true};
    c = model_clues(4, lim, &cancel);
    CHECK(c.answer == ClueAnswer::Cancelled);
    CHECK(c.shares.empty());
    lim.max_steps = 1000;
    c = model_clues(4, lim);
    CHECK(c.answer == ClueAnswer::Failed);
    // The connection is fine afterwards.
    CHECK(model_clues(4).answer == ClueAnswer::Answered);
    castlemist::db::bind_archive("");
    castlemist::db::close();
}

// Review R25 L3: the clue rows, and what the queries answer from them, do not depend
// on how the build ran -- one thread, four threads, or a build that failed after a
// clue_reads row was inserted but before its texture rows, then resumed.
CM_TEST(index_clues, the_same_rows_however_the_build_ran) {
    FakeClues fake;
    auto run = [&](const char* name, int threads, bool fail_once, std::string& queries) {
        Sandbox s(name);
        write_archive(s.dat, clue_archive());
        const fs::path tpl = write_template(s, "tpl.json", R"({"chunks": {}})");
        BuildTestHooks h;
        h.batch_rows = 2;
        std::vector<std::string> sites;
        bool failed = false;
        h.fail = [&](const char* site) {
            if (!fail_once || failed) return false;
            if (std::strncmp(site, "insert_clue_", 12) == 0) sites.push_back(site);
            if (std::strcmp(site, "insert_clue_texture") == 0) {
                failed = true;
                return true;
            }
            return false;
        };
        BuildOptions o = s.options(&h);
        o.threads = threads;
        o.template_path = tpl.string();
        o.clues = fake.reader();
        o.clue_revision = "1";
        const BuildResult r = build_index(o, nullptr, nullptr);
        if (fail_once) {
            CHECK_FALSE(r.ok());
            CHECK(failed);
            CHECK(!sites.empty() && sites.front() == "insert_clue_read");  // the marker went in first
            CHECK(clue_build(s, fake.reader(), tpl.string()) > 0);
        } else {
            CHECK(r.ok());
        }
        CHECK(stamped_with_clues(s.db));
        queries = query_dump(s.db, identity_of(s.dat), kClueModels);
        return std::make_pair(clue_dump(s.db), clue_provenance(s.db));
    };
    std::string q1, q4, qr;
    const auto one = run("clue_det_1", 1, false, q1);
    const auto four = run("clue_det_4", 4, false, q4);
    const auto resumed = run("clue_det_r", 1, true, qr);
    for (const auto* d : {&four, &resumed}) {
        CHECK(d->first.status == one.first.status);
        CHECK(d->first.textures == one.first.textures);
        CHECK(d->first.maps == one.first.maps);
        CHECK(d->second == one.second);
    }
    CHECK(one.first.textures == kFakeTextures);
    CHECK_EQ(q4, q1);
    CHECK_EQ(qr, q1);
    CHECK(q1.find(":0:t7001/1/2[6,]") != std::string::npos);  // model 3 shares texture entry 1 with 6
}

// ---- what a build tells its UI after the last entry, and what it leaves behind

// After the last entry, a build still checks every row, finalizes the file and publishes
// it. Each phase is reported, so a UI does not show a finished scan as a finished build.
CM_TEST(index_generation, every_phase_after_the_scan_is_reported) {
    Sandbox s("phases");
    write_archive(s.dat, v1());
    std::vector<BuildPhase> seen;
    size_t last_step = 0, last_steps = 0;
    BuildOptions o = s.options();
    const BuildResult r = build_index(o, [&](const BuildProgress& p) {
        if (seen.empty() || seen.back() != p.phase) seen.push_back(p.phase);
        CHECK_EQ(p.loading_mft, p.phase == BuildPhase::LoadingMft);
        CHECK_EQ(p.publishing, p.phase >= BuildPhase::Checking);
        if (p.phase == BuildPhase::Checking && p.steps) {
            CHECK(p.step <= p.steps);
            last_step = p.step;
            last_steps = p.steps;
        }
    }, nullptr);
    CHECK(r.ok());
    CHECK(seen == std::vector<BuildPhase>({BuildPhase::LoadingMft, BuildPhase::Preparing, BuildPhase::Reading,
                                           BuildPhase::Checking, BuildPhase::Finalizing, BuildPhase::Publishing}) ||
          seen == std::vector<BuildPhase>({BuildPhase::LoadingMft, BuildPhase::Preparing, BuildPhase::Checking,
                                           BuildPhase::Finalizing, BuildPhase::Publishing}));  // too few rows for Reading
    // The check covers every file-id pair and every row: 5 + 6 here.
    CHECK_EQ(last_steps, size_t{11});
    CHECK_EQ(last_step, last_steps);
}

namespace {

BuildResult leave_complete_candidate(const Sandbox& s, bool full = false) {
    BuildTestHooks stop;
    stop.stop = [](const char* at) { return std::strcmp(at, "before_rename") == 0; };
    BuildResult r = s.build(&stop, nullptr, full);
    CHECK(r.outcome == BuildOutcome::Failed);
    CHECK_EQ(r.message, std::string("stopped before_rename"));
    CHECK_FALSE(r.generation_id.empty());
    return r;
}

} // namespace

CM_TEST(index_generation, a_build_checks_the_selected_destination_before_reusing_it) {
    Sandbox s("selected_destination");
    write_archive(s.dat, v1());

    std::string error;
    CHECK(index_destination_identity(utf8(s.dir / "new_folder" / "index.db"), error) == std::string{});
    CHECK(error.empty());
    const auto missing = index_destination_identity(utf8(s.db), error);
    CHECK(missing == std::string{});
    const auto first = s.build();
    CHECK(first.ok());

    BuildOptions o = s.options();
    o.expected_destination = missing;
    auto refused = build_index(o, {}, nullptr);
    CHECK(refused.outcome == BuildOutcome::Failed);
    CHECK(refused.message.find("changed after it was selected") != std::string::npos);
    CHECK_FALSE(fs::exists(s.working()));

    const auto selected = index_destination_identity(utf8(s.db), error);
    CHECK(selected.has_value() && !selected->empty());
    CHECK(exec_on(s.db, "PRAGMA journal_mode=WAL;"));
    CHECK(index_destination_identity(utf8(s.db), error) == selected);
    o.expected_destination = selected;
    CHECK(build_index(o, {}, nullptr).ok());  // the builder normalizes its own target
    CHECK(index_destination_identity(utf8(s.db), error) == selected);

    const auto newer = s.build(nullptr, nullptr, true);
    CHECK(newer.ok());
    CHECK(newer.generation_id != first.generation_id);
    CHECK(index_destination_identity(utf8(s.db), error) != selected);
    refused = build_index(o, {}, nullptr);
    CHECK(refused.outcome == BuildOutcome::Failed);
    CHECK_EQ(peek(s.db).meta.at("generation_id"), newer.generation_id);
}

CM_TEST(index_generation, deferred_publication_rechecks_the_selected_file_before_rename) {
    Sandbox s("selected_destination_retry"), other("selected_destination_other");
    write_archive(s.dat, v1());
    write_archive(other.dat, v2());
    CHECK(s.build().ok());
    const auto newer = other.build();
    CHECK(newer.ok());
    const auto candidate = leave_complete_candidate(s, true);

    std::string error;
    const auto selected = index_destination_identity(utf8(s.db), error);
    CHECK(selected.has_value() && !selected->empty());
    BuildTestHooks hooks;
    hooks.stop = [&](const char* at) {
        if (std::strcmp(at, "before_rename") == 0)
            CHECK(MoveFileExW(other.db.c_str(), s.db.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH));
        return false;
    };
    const auto r = publish_index(utf8(s.db), s.dat.string(), candidate.generation_id,
                                 &hooks, nullptr, {}, false, 0, selected);
    CHECK_MSG(r.outcome == BuildOutcome::Failed, r.message);
    CHECK_MSG(r.message.find("changed after it was selected") != std::string::npos, r.message);
    CHECK_EQ(peek(s.db).meta.at("generation_id"), newer.generation_id);
    CHECK_EQ(peek(s.working()).meta.at("generation_id"), candidate.generation_id);
}

CM_TEST(index_generation, normal_build_verifies_the_published_generation_and_preserves_saved_work) {
    Sandbox s("verify_published_fast_path");
    write_archive(s.dat, v1());
    const auto existing = s.build();
    CHECK(existing.ok());
    write_archive(s.dat, v2());
    BuildTestHooks hooks;
    hooks.stop = [](const char* at) { return std::strcmp(at, "before_complete") == 0; };
    const auto working = s.build(&hooks);
    CHECK(working.outcome == BuildOutcome::Failed);
    CHECK_EQ(peek(s.working()).meta.at("generation_id"), working.generation_id);
    write_archive(s.dat, v1());

    CHECK(exec_on(s.db, "UPDATE file_ids SET base_id=2 WHERE file_id=7001"));
    const auto refused = s.build();
    CHECK_MSG(refused.outcome == BuildOutcome::Failed, refused.message);
    CHECK_MSG(refused.message.find("--replace-damaged") != std::string::npos, refused.message);
    CHECK_EQ(peek(s.db).meta.at("generation_id"), existing.generation_id);
    CHECK_EQ(peek(s.working()).meta.at("generation_id"), working.generation_id);

    auto repair = s.options();
    repair.replace_damaged = true;
    const auto repaired = build_index(repair, {}, nullptr);
    CHECK_MSG(repaired.ok(), repaired.message);
    CHECK(published_is(peek(s.db), identity_of(s.dat)));
    CHECK_EQ(peek(s.db).mapping.at(7001), 4LL);
}

CM_TEST(index_generation, recovery_never_replaces_an_existing_destination) {
    for (const bool same_revision : {false, true}) {
        Sandbox s(same_revision ? "recovery_same_revision" : "recovery_other_revision");
        write_archive(s.dat, v1());
        const auto published = s.build();
        CHECK(published.ok());
        if (!same_revision) write_archive(s.dat, v2());
        const auto candidate = leave_complete_candidate(s, true);

        const auto refused = publish_index(utf8(s.db), s.dat.string(), candidate.generation_id,
                                            nullptr, nullptr, {}, true);
        CHECK(refused.outcome == BuildOutcome::Failed);
        CHECK(refused.message.find("already exists") != std::string::npos);
        CHECK_EQ(peek(s.db).meta.at("generation_id"), published.generation_id);
        CHECK_EQ(peek(s.working()).meta.at("generation_id"), candidate.generation_id);

        CHECK(publish_index(utf8(s.db), s.dat.string(), candidate.generation_id).ok());
        CHECK(publish_index(utf8(s.db), s.dat.string(), candidate.generation_id, nullptr, nullptr, {}, true).ok());
    }
}

CM_TEST(index_generation, recovery_preserves_a_destination_created_before_rename) {
    Sandbox s("recovery_new_destination"), other("recovery_other_index");
    write_archive(s.dat, v1());
    write_archive(other.dat, v2());
    const auto existing = other.build();
    CHECK(existing.ok());
    const auto candidate = leave_complete_candidate(s);
    BuildTestHooks hooks;
    hooks.stop = [&](const char* at) {
        if (std::strcmp(at, "before_rename") == 0) fs::copy_file(other.db, s.db);
        return false;
    };
    const auto r = publish_index(utf8(s.db), s.dat.string(), candidate.generation_id, &hooks, nullptr, {}, true);
    CHECK(r.outcome == BuildOutcome::Failed);
    CHECK_EQ(peek(s.db).meta.at("generation_id"), existing.generation_id);
    CHECK_EQ(peek(s.working()).meta.at("generation_id"), candidate.generation_id);
}

CM_TEST(index_generation, recovery_requires_an_expected_and_recorded_generation) {
    Sandbox s("recovery_generation_id");
    write_archive(s.dat, v1());
    const auto candidate = leave_complete_candidate(s);
    CHECK(publish_index(utf8(s.db), s.dat.string(), {}, nullptr, nullptr, {}, true).outcome == BuildOutcome::Failed);
    CHECK_FALSE(fs::exists(s.db));

    CHECK(exec_on(s.working(), "DELETE FROM meta WHERE key='generation_id'"));
    const auto pending = pending_index(utf8(s.db));
    CHECK(pending.kind == PendingIndex::Kind::Unfinished);
    CHECK(pending.generation_id.empty());
    const auto r = publish_index(utf8(s.db), s.dat.string(), candidate.generation_id, nullptr, nullptr, {}, true);
    CHECK(r.outcome == BuildOutcome::Failed);
    CHECK(r.message.find("no generation ID") != std::string::npos);
    CHECK(publish_index(utf8(s.db), s.dat.string()).outcome == BuildOutcome::Failed);
    CHECK_FALSE(fs::exists(s.db));
}

CM_TEST(index_generation, direct_publication_validates_schema_and_archive_rows_before_preparing_target) {
    const std::pair<const char*, const char*> changes[] = {
        {"DROP TABLE chunks", "candidate_schema"},
        {"UPDATE entries SET fingerprint='' WHERE base_id=3", "does not match the archive"},
        {"UPDATE file_ids SET base_id=2 WHERE file_id=7001", "file ID mapping"},
        {"DELETE FROM meta WHERE key='parser_version'", "provenance"},
    };
    for (const auto& [sql, reason] : changes) {
        Sandbox s("candidate_validation");
        write_archive(s.dat, v1());
        const auto existing = s.build();
        CHECK(existing.ok());
        write_archive(s.dat, v2());
        const auto candidate = leave_complete_candidate(s);
        CHECK(exec_on(s.working(), sql));
        CHECK_EQ(peek(s.working()).entries, static_cast<long long>(identity_of(s.dat).entries));

        BuildTestHooks hooks;
        bool prepared = false;
        hooks.stop = [&](const char* step) {
            if (std::strcmp(step, "before_prepare_target") == 0) prepared = true;
            return false;
        };
        const auto r = publish_index(utf8(s.db), s.dat.string(), candidate.generation_id, &hooks);
        CHECK_MSG(r.outcome == BuildOutcome::Failed, r.message);
        CHECK_MSG(r.message.find(reason) != std::string::npos, r.message);
        CHECK_FALSE(prepared);
        CHECK_EQ(peek(s.db).meta.at("generation_id"), existing.generation_id);
        CHECK(s.build().ok());
        CHECK(published_is(peek(s.db), identity_of(s.dat)));
    }
}

CM_TEST(index_generation, direct_publication_checks_integrity_beyond_entry_and_file_id_counts) {
    Sandbox s("candidate_damaged_pages");
    write_archive(s.dat, v1());
    const auto existing = s.build();
    CHECK(existing.ok());
    write_archive(s.dat, v2());
    const auto candidate = leave_complete_candidate(s);

    // Simulate damaged trailing pages without truncating the file. SQLite can
    // still read the tables that pending inspection uses.
    CHECK(exec_on(s.working(), "CREATE TABLE notes(note BLOB); INSERT INTO notes VALUES (zeroblob(65536));"));
    {
        std::fstream index(s.working(), std::ios::in | std::ios::out | std::ios::binary);
        const std::array<char, 8192> unreadable_contents{};
        index.seekp(-static_cast<std::streamoff>(unreadable_contents.size()), std::ios::end);
        index.write(unreadable_contents.data(), unreadable_contents.size());
        CHECK(index.good());
    }
    CHECK(pending_index(utf8(s.db)).kind == PendingIndex::Kind::Complete);
    BuildTestHooks hooks;
    bool checked_integrity = false;
    hooks.fail = [&](const char* site) {
        if (std::strcmp(site, "candidate_integrity") == 0) checked_integrity = true;
        return false;
    };
    const auto r = publish_index(utf8(s.db), s.dat.string(), candidate.generation_id, &hooks);
    CHECK_MSG(r.outcome == BuildOutcome::Failed, r.message);
    CHECK_MSG(checked_integrity, r.message);
    CHECK_MSG(r.message.find("integrity") != std::string::npos, r.message);
    CHECK_EQ(peek(s.db).meta.at("generation_id"), existing.generation_id);
}

CM_TEST(index_generation, sharing_violations_before_rename_can_retry_or_cancel) {
    using namespace std::chrono_literals;
    Sandbox s("sharing_before_rename");
    write_archive(s.dat, v1());
    const auto existing = s.build();
    CHECK(existing.ok());
    write_archive(s.dat, v2());
    const auto candidate = leave_complete_candidate(s);
    auto lock = [](const fs::path& path) {
        return CreateFileW(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    };

    for (const auto& path : {s.working(), s.db}) {
        HANDLE holder = lock(path);
        CHECK(holder != INVALID_HANDLE_VALUE);
        const auto deferred = publish_index(utf8(s.db), s.dat.string(), candidate.generation_id,
                                            nullptr, nullptr, {}, false, 0);
        CloseHandle(holder);
        CHECK_MSG(deferred.outcome == BuildOutcome::PendingPromotion, deferred.message);
        CHECK_EQ(deferred.generation_id, candidate.generation_id);
    }

    HANDLE holder = lock(s.working());
    CHECK(holder != INVALID_HANDLE_VALUE);
    std::atomic<bool> cancel{false};
    {
        std::jthread request_cancel([&] {
            std::this_thread::sleep_for(100ms);
            cancel = true;
        });
        const auto r = publish_index(utf8(s.db), s.dat.string(), candidate.generation_id,
                                     nullptr, &cancel, {}, false, 2000);
        CHECK_MSG(r.outcome == BuildOutcome::Cancelled, r.message);
    }
    CloseHandle(holder);
    CHECK_EQ(peek(s.db).meta.at("generation_id"), existing.generation_id);

    holder = lock(s.db);
    CHECK(holder != INVALID_HANDLE_VALUE);
    {
        std::jthread release([holder] {
            std::this_thread::sleep_for(200ms);
            CloseHandle(holder);
        });
        const auto published = publish_index(utf8(s.db), s.dat.string(), candidate.generation_id);
        CHECK_MSG(published.ok(), published.message);
    }
    CHECK_EQ(peek(s.db).meta.at("generation_id"), candidate.generation_id);
}

CM_TEST(index_generation, pending_inspection_defers_during_the_builders_wal_transition) {
    Sandbox s("pending_wal_transition");
    write_archive(s.dat, v1());
    BuildTestHooks h;
    h.batch_rows = 1;
    bool inspected_before_wal = false;
    h.fail = [&](const char* at) {
        if (!inspected_before_wal && std::strcmp(at, "journal_wal") == 0) {
            inspected_before_wal = true;
            const auto before = listing(s.dir);
            PendingIndex inspection;
            std::thread([&] { inspection = pending_index(utf8(s.db)); }).join();
            CHECK(inspection.kind == PendingIndex::Kind::Unreadable);
            CHECK(listing(s.dir) == before);
        }
        return false;
    };
    h.stop = [&](const char* at) {
        if (std::strcmp(at, "batch_committed") != 0) return false;
        // The hook is on the writer thread; the calling thread holds the lock.
        const auto before = listing(s.dir);
        CHECK(pending_index(utf8(s.db)).kind == PendingIndex::Kind::Unreadable);
        CHECK(listing(s.dir) == before);
        return true;
    };
    CHECK(s.build(&h).outcome == BuildOutcome::Failed);
    CHECK(inspected_before_wal);
    CHECK(pending_index(utf8(s.db)).kind == PendingIndex::Kind::Unfinished);
}

CM_TEST(index_generation, pending_index_names_what_a_build_left) {
    Sandbox s("pending");
    write_archive(s.dat, v1());
    // Nothing there; no folder at all.
    CHECK(pending_index(utf8(s.db)).kind == PendingIndex::Kind::None);
    CHECK(pending_index(utf8(s.dir / "no_such_folder" / "x.db")).kind == PendingIndex::Kind::None);

    // A cancelled first build: unfinished, resumable.
    std::atomic<bool> cancel{true};
    BuildTestHooks h;
    h.batch_rows = 1;
    CHECK(s.build(&h, &cancel).outcome == BuildOutcome::Cancelled);
    PendingIndex p = pending_index(utf8(s.db));
    CHECK(p.kind == PendingIndex::Kind::Unfinished);
    CHECK_EQ(p.working_path, utf8(s.working()));
    CHECK(p.generation_id.empty());

    // A build that got as far as the rename (the app closed there, or db_path was held):
    // complete, with the generation to publish and the archive it came from.
    BuildTestHooks stop;
    stop.stop = [](const char* at) { return std::strcmp(at, "before_rename") == 0; };
    CHECK(s.build(&stop).outcome == BuildOutcome::Failed);
    p = pending_index(utf8(s.db));
    CHECK(p.kind == PendingIndex::Kind::Complete);
    CHECK_EQ(p.generation_id, peek(s.working()).meta.at("generation_id"));
    CHECK_EQ(p.dat_path, s.dat.string());
    // Looking left nothing behind that would block the publication, which reads nothing.
    CHECK(listing(s.dir) == std::vector<std::string>({"gw2_index.db.working", "synth.dat"}));
    const BuildResult pub = publish_index(utf8(s.db), p.dat_path, p.generation_id, nullptr, nullptr, {}, true);
    CHECK(pub.outcome == BuildOutcome::Completed);
    CHECK(published_is(peek(s.db), identity_of(s.dat)));
    CHECK(pending_index(utf8(s.db)).kind == PendingIndex::Kind::None);

    // A complete candidate an older parser version left (review R45 L4): publication would
    // refuse it, so it is reported as unfinished -- a build resumes it -- not offered for
    // publication.
    fs::remove(s.db);
    CHECK(s.build(&stop).outcome == BuildOutcome::Failed);
    CHECK(exec_on(s.working(), "UPDATE meta SET value='2' WHERE key='parser_version'"));
    p = pending_index(utf8(s.db));
    CHECK(p.kind == PendingIndex::Kind::Unfinished);
    CHECK(p.generation_id.empty());
    CHECK_EQ(p.dat_path, s.dat.string());
    CHECK(s.build().ok());
    CHECK(published_is(peek(s.db), identity_of(s.dat)));
    CHECK_EQ(peek(s.db).meta.at("parser_version"), std::string(kParserVersion));
    CHECK(pending_index(utf8(s.db)).kind == PendingIndex::Kind::None);

    // A file castlemist did not write.
    { std::ofstream(s.working(), std::ios::binary) << "not ours"; }
    p = pending_index(utf8(s.db));
    CHECK(p.kind == PendingIndex::Kind::Foreign);
    CHECK_FALSE(p.why.empty());
}

// A working file still in WAL mode (a build stopped mid-way) is not opened: even a
// read-only connection may leave a -shm, which would then block its publication.
CM_TEST(index_generation, pending_index_does_not_open_a_wal_working_file) {
    Sandbox s("pending_wal");
    write_archive(s.dat, v1());
    BuildTestHooks h;
    h.batch_rows = 1;
    h.stop = [](const char* at) { return std::strcmp(at, "batch_committed") == 0; };
    CHECK(s.build(&h).outcome == BuildOutcome::Failed);
    {
        std::ifstream f(s.working(), std::ios::binary);
        char hdr[20] = {};
        f.read(hdr, sizeof hdr);
        CHECK_EQ(int(hdr[18]), 2);  // WAL
    }
    const std::vector<std::string> before = listing(s.dir);
    CHECK(pending_index(utf8(s.db)).kind == PendingIndex::Kind::Unfinished);
    CHECK(listing(s.dir) == before);
    CHECK(s.build().ok());  // and the next build resumes and publishes it
    CHECK(pending_index(utf8(s.db)).kind == PendingIndex::Kind::None);
}

// The app opens its index by whatever spelling found it (index_ui.cpp tries relative and
// "..\" candidates), while a save dialog returns a full path: both name one file.
CM_TEST(index_generation, an_open_index_keeps_the_spelling_it_was_opened_by) {
    Sandbox s("spelling");
    write_archive(s.dat, v1());
    CHECK(s.build().ok());
    const fs::path dotted = s.dir / ".." / s.dir.filename() / "gw2_index.db";
    std::string err;
    CHECK(castlemist::db::open(dotted.wstring(), err));
    CHECK(castlemist::db::path() == dotted.wstring());
    CHECK(castlemist::db::path() != s.db.wstring());  // a text comparison misses that it is the same file
    write_archive(s.dat, v2());
    CHECK(s.build().outcome == BuildOutcome::PendingPromotion);  // so the window's own reader blocks it
    castlemist::db::close();
    CHECK(publish_index(utf8(s.db), s.dat.string()).outcome == BuildOutcome::Completed);
}

CM_TEST(index_generation, archive_path_metadata_uses_utf8) {
    Sandbox sandbox("path_encoding");
    for (const wchar_t* name : {L"\u00e9.dat", L"\u4f8b.dat", L"\u0416.dat", L"\u03b1.dat", L"\u0e02.dat"}) {
        const fs::path path = sandbox.dir / name;
        const std::wstring wide = path.wstring();
        if (castlemist::core::from_ansi(castlemist::core::to_ansi(wide)) == wide) {
            sandbox.dat = path;
            break;
        }
    }
    write_archive(sandbox.dat, v1());
    BuildOptions opt;
    opt.dat_path = castlemist::core::to_ansi(sandbox.dat.wstring());
    opt.db_path = utf8(sandbox.db);
    opt.threads = 1;
    CHECK(build_index(opt, nullptr, nullptr).ok());
    CHECK_EQ(peek(sandbox.db).meta.at("dat_path"), utf8(sandbox.dat));
}

// ---- an update of the index in use: what it reads again, what it keeps, when it needs the file

namespace {

/// One text column of a query on @p p, a line per row; "(error)" when it cannot be asked.
std::string answer(const fs::path& p, const char* sql) {
    std::string out;
    sqlite3* db = nullptr;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_open_v2(utf8(p).c_str(), &db, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK &&
        sqlite3_prepare_v2(db, sql, -1, &st, nullptr) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            const unsigned char* t = sqlite3_column_text(st, 0);
            out += std::string(t ? reinterpret_cast<const char*>(t) : "(null)") + "\n";
        }
    } else {
        out = "(error)";
    }
    sqlite3_finalize(st);
    sqlite3_close(db);
    return out;
}

/// clue_build() with kinds to keep; returns how many entries the reader was asked about.
int kept_build(const Sandbox& s, const FakeClues& fake, const fs::path& tpl, const char* rev,
               const std::vector<ClueKind>& kinds) {
    const int before = fake.calls->load();
    BuildOptions o = s.options();
    o.template_path = tpl.string();
    o.clues = fake.reader();
    o.clue_revision = rev;
    o.clue_kinds = kinds;
    const BuildResult r = build_index(o, nullptr, nullptr);
    CHECK_MSG(r.ok(), r.message);
    return fake.calls->load() - before;
}

} // namespace

// A newer reader reads again only the kinds it reads differently. The archive has three models
// and one map; the map's clues are the same since revision 2.
CM_TEST(index_clues, an_update_keeps_the_kinds_a_newer_reader_reads_the_same) {
    Sandbox s("kept_kinds");
    Archive a = clue_archive();
    write_archive(s.dat, a);
    const FakeClues fake;
    const fs::path tpl = write_template(s, "tpl.json", R"({"chunks": {}})");
    const std::vector<ClueKind> maps = {{"mapc", "", 2, true}};
    clue_build(s, fake.reader(), tpl.string(), false, nullptr, "2");
    const ClueDump before = clue_dump(s.db);

    // No list: everything with clues is read again, as before.
    const int all = kept_build(s, fake, tpl, "3", {});
    CHECK(all >= 4);
    // With the map on it, one entry fewer, and the same clues under the new revision.
    CHECK_EQ(kept_build(s, fake, tpl, "4", maps), all - 1);
    const ClueDump after = clue_dump(s.db);
    CHECK(after.status == before.status);
    CHECK(after.textures == before.textures);
    CHECK(after.maps == before.maps);
    std::set<std::string> stamps;
    for (const auto& [id, how] : clue_provenance(s.db)) stamps.insert(how);
    CHECK_EQ(stamps.size(), size_t{1});
    CHECK(stamps.begin()->rfind("r4:", 0) == 0);
    // Nothing is left to do.
    CHECK_EQ(kept_build(s, fake, tpl, "4", maps), 0);

    // A map with other bytes is read again, whatever the list says.
    ++a.rows[6].crc;
    write_archive(s.dat, a);
    CHECK_EQ(kept_build(s, fake, tpl, "5", maps), all);
    // Read by a revision before the one named: read again.
    CHECK_EQ(kept_build(s, fake, tpl, "6", {{"mapc", "", 6, true}}), all);
    // An older program does not take over what a newer one read.
    CHECK_EQ(kept_build(s, fake, tpl, "5", maps), all);
}

// Another struct template can change every answer that is read with it, and no other.
CM_TEST(index_clues, an_update_with_another_template_keeps_only_what_needs_none) {
    Sandbox s("kept_template");
    write_archive(s.dat, clue_archive());
    const FakeClues fake;
    const fs::path one = write_template(s, "one.json", R"({"chunks": {}})");
    const fs::path two = write_template(s, "two.json", R"({"chunks": {}, "other": 1})");
    clue_build(s, fake.reader(), one.string(), false, nullptr, "2");
    const int all = kept_build(s, fake, one, "3", {});
    CHECK_EQ(kept_build(s, fake, two, "3", {{"mapc", "", 2, true}}), all);
    CHECK_EQ(kept_build(s, fake, one, "3", {{"mapc", "", 2, false}}), all - 1);
}

// Somebody's own tables in the index, and the files the app keeps beside it, are the same after
// an update; after a stopped one too, and what was written in between is not lost.
CM_TEST(index_generation, an_update_keeps_what_others_put_in_and_beside_the_index) {
    Sandbox s("others");
    write_archive(s.dat, v1());
    CHECK(s.build().ok());
    CHECK(exec_on(s.db, "CREATE TABLE \"my \"\"notes\"\"\" (id INTEGER PRIMARY KEY, base_id INT UNIQUE, note TEXT);"
                        "CREATE INDEX my_notes_text ON \"my \"\"notes\"\"\" (note);"
                        "INSERT INTO \"my \"\"notes\"\"\" VALUES (4, 3, 'a good hat'), (9, 6, NULL);"
                        "CREATE TABLE empty_one (x)"));
    const char* const beside[] = {".history.db", ".history.db-wal"};
    for (const char* name : beside) std::ofstream(fs::path(utf8(s.db) + name), std::ios::binary) << "kept" << name;
    std::ofstream(s.dir / "gw2_fx_index.bin", std::ios::binary) << "particles";
    std::ofstream(s.dir / "my words.txt", std::ios::binary) << "mine";
    const std::vector<std::string> files = listing(s.dir);
    const char* const kNotes = "SELECT id || '/' || base_id || '/' || ifnull(note, 'none') FROM \"my \"\"notes\"\"\" ORDER BY id";
    CHECK_EQ(answer(s.db, kNotes), std::string("4/3/a good hat\n9/6/none\n"));

    // Stopped when the new index is complete: the old one is whole, notes and all.
    write_archive(s.dat, v2());
    const std::string old = slurp(s.db);
    BuildTestHooks h;
    h.stop = [](const char* at) { return std::strcmp(at, "before_complete") == 0; };
    CHECK(s.build(&h).outcome == BuildOutcome::Failed);
    CHECK(slurp(s.db) == old);
    CHECK(exec_on(s.db, "UPDATE \"my \"\"notes\"\"\" SET note = 'a better hat' WHERE id = 4"));

    CHECK(s.build().ok());
    CHECK(published_is(peek(s.db), identity_of(s.dat)));
    CHECK_EQ(answer(s.db, kNotes), std::string("4/3/a better hat\n9/6/none\n"));
    CHECK_EQ(answer(s.db, "SELECT name FROM sqlite_master WHERE name IN ('my_notes_text', 'empty_one') ORDER BY name"),
             std::string("empty_one\nmy_notes_text\n"));
    CHECK(listing(s.dir) == files);
    for (const char* name : beside) CHECK_EQ(slurp(fs::path(utf8(s.db) + name)), std::string("kept") + name);
    CHECK_EQ(slurp(s.dir / "gw2_fx_index.bin"), std::string("particles"));

    // And a full build, which reads every entry again, keeps them as well.
    CHECK(s.build(nullptr, nullptr, true).ok());
    CHECK_EQ(answer(s.db, kNotes), std::string("4/3/a better hat\n9/6/none\n"));
}

// The program that has the index open answers from it until the new one is complete, and is
// asked once to let go of it. A build that ends before that never asks.
CM_TEST(index_generation, an_open_index_is_let_go_only_to_be_replaced) {
    Sandbox s("release");
    write_archive(s.dat, v1());
    CHECK(s.build().ok());
    std::string err;
    CHECK(castlemist::db::open(s.db.wstring(), err));
    write_archive(s.dat, v2());

    int asked = 0;
    bool complete = false;
    BuildOptions o = s.options();
    o.release_destination = [&] {
        ++asked;
        complete = published_is(peek(s.working()), identity_of(s.dat));
        castlemist::db::close();
    };
    std::atomic<bool> cancel{false};
    BuildResult r = build_index(o, [&](const BuildProgress& p) { if (p.publishing) cancel = true; }, &cancel);
    CHECK(r.outcome == BuildOutcome::Cancelled);
    CHECK_EQ(asked, 0);
    CHECK(castlemist::db::is_open());

    r = build_index(o, nullptr, nullptr);
    CHECK_MSG(r.outcome == BuildOutcome::Completed, r.message);
    CHECK_EQ(asked, 1);
    CHECK(complete);
    CHECK(published_is(peek(s.db), identity_of(s.dat)));

    // The same when only the last step of an earlier build is left.
    write_archive(s.dat, v3());
    CHECK(leave_complete_candidate(s).outcome == BuildOutcome::Failed);
    r = build_index(o, nullptr, nullptr);
    CHECK_MSG(r.outcome == BuildOutcome::Completed, r.message);
    CHECK_EQ(asked, 2);
}

// Somebody who is reading the index at that moment does not make the update read everything again.
CM_TEST(index_generation, an_update_reuses_the_rows_of_an_index_that_is_being_read) {
    Sandbox s("read_meanwhile");
    write_archive(s.dat, v1());
    CHECK(s.build().ok());
    CHECK(exec_on(s.db, "CREATE TABLE mine (x); INSERT INTO mine VALUES ('kept')"));
    sqlite3* db = nullptr;
    sqlite3_stmt* st = nullptr;
    CHECK(sqlite3_open_v2(utf8(s.db).c_str(), &db, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK);
    CHECK(sqlite3_prepare_v2(db, "SELECT base_id FROM entries", -1, &st, nullptr) == SQLITE_OK);
    CHECK(sqlite3_step(st) == SQLITE_ROW);
    Archive a = v1();
    a.rows[4].crc = 0x55;
    write_archive(s.dat, a);
    BuildOptions o = s.options();
    o.release_destination = [&] {
        sqlite3_finalize(st);
        sqlite3_close(db);
    };
    BuildTestHooks each;
    each.batch_rows = 1;
    o.hooks = &each;
    size_t read = 0, kept = 0;
    const BuildResult r = build_index(o, [&](const BuildProgress& p) {
        if (p.phase == BuildPhase::Checking) read = p.processed, kept = p.skipped;
    }, nullptr);
    CHECK_MSG(r.outcome == BuildOutcome::Completed, r.message);
    CHECK_EQ(read, size_t{1});
    CHECK_EQ(kept, size_t{5});
    CHECK_EQ(answer(s.db, "SELECT x FROM mine"), std::string("kept\n"));
}

// The time left is worked out from the work done: it grows to its total, and leaves out what
// needs no reading.
CM_TEST(index_generation, the_work_reported_covers_only_what_is_read) {
    Sandbox s("work");
    Archive a = v1();
    a.rows.insert(a.rows.end(), 3000, Row{packfile()});
    write_archive(s.dat, a);
    const auto run = [&] {
        uint64_t last = 0, total = 0;
        CHECK(build_index(s.options(), [&](const BuildProgress& p) {
            if (p.phase != BuildPhase::Reading) return;
            CHECK(p.work >= last);
            CHECK(p.work <= p.work_total);
            last = p.work;
            total = p.work_total;
        }, nullptr).ok());
        return std::pair{last, total};
    };
    const auto [done, total] = run();
    CHECK(done > 0);
    CHECK(total > 3000 * uint64_t{32768});
    a.rows[4].crc = 0x55;
    write_archive(s.dat, a);
    CHECK(run().second < 2 * uint64_t{32768} + 1000);  // one entry
}

CM_TEST(index_generation, the_room_an_update_needs_is_known_before_it_starts) {
    Sandbox s("room");
    CHECK_EQ(index_update_bytes(utf8(s.db)), uint64_t{0});
    const uint64_t spare = uint64_t{256} << 20;
    std::ofstream(s.db, std::ios::binary) << std::string(100000, 'x');
    CHECK_EQ(index_update_bytes(utf8(s.db)), 200000 + spare);
    std::ofstream(s.working(), std::ios::binary) << std::string(50000, 'x');
    std::ofstream(fs::path(utf8(s.working()) + "-wal"), std::ios::binary) << std::string(30000, 'x');
    CHECK_EQ(index_update_bytes(utf8(s.db)), 120000 + spare);
    std::ofstream(s.working(), std::ios::binary) << std::string(900000, 'x');
    CHECK_EQ(index_update_bytes(utf8(s.db)), spare);
}
