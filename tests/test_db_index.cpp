/// @file
/// @brief Tests for the read-only gw2index SQLite accessor.
///
/// The fixture is a real SQLite file built here with the same schema
/// `gw2index` writes, so the queries under test run against real SQL rather
/// than a stub. Two schema variants are exercised: the current one with an
/// `uncompressed_size` column, and the older one that only has `size_final` --
/// the accessor has to work with both, because indexes built months apart are
/// still on disk.

#include "test_framework.h"

#include "castlemist/db/index_db.h"

#include "sqlite3.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>

namespace {

/// @brief A SQLite file that deletes itself when the test ends.
class TempDb {
public:
    explicit TempDb(const char* tag) {
        char buf[MAX_PATH_LEN];
        std::snprintf(buf, sizeof buf, "gw2b_test_index_%s.db", tag);
        path_ = buf;
        std::remove(path_.c_str());
    }
    ~TempDb() {
        castlemist::db::close();
        std::remove(path_.c_str());
    }

    const std::string& path() const { return path_; }
    std::wstring wpath() const { return std::wstring(path_.begin(), path_.end()); }

    /// @brief Run a batch of statements, failing the test if SQLite rejects any.
    void exec(const char* sql) {
        sqlite3* db = nullptr;
        if (sqlite3_open(path_.c_str(), &db) != SQLITE_OK) {
            sqlite3_close(db);
            ::castlemist::test::fail(__FILE__, __LINE__, "could not create " + path_);
        }
        char* err = nullptr;
        int rc = sqlite3_exec(db, sql, nullptr, nullptr, &err);
        std::string message = err ? err : "";
        sqlite3_free(err);
        sqlite3_close(db);
        if (rc != SQLITE_OK) ::castlemist::test::fail(__FILE__, __LINE__, "sqlite: " + message);
    }

private:
    static constexpr size_t MAX_PATH_LEN = 260;
    std::string path_;
};

/// The schema `gw2index` writes, minus the columns nothing here reads.
const char* kSchema = R"(
CREATE TABLE meta (key TEXT PRIMARY KEY, value TEXT);
CREATE TABLE entries (
    base_id INTEGER PRIMARY KEY, type TEXT, container TEXT, error TEXT, magic TEXT,
    size INTEGER, size_stripped INTEGER, size_final INTEGER,
    uncompressed_size INTEGER, comp_flag INTEGER, actually_compressed INTEGER);
CREATE TABLE file_ids (file_id INTEGER, base_id INTEGER);
CREATE TABLE chunks (base_id INTEGER, seq INTEGER, fourcc TEXT, version INTEGER, struct_variant TEXT);

INSERT INTO meta VALUES ('dat_path', 'C:\Games\Gw2.dat');
INSERT INTO entries VALUES (100,'packfile','MODL','','PF',  1000, 990, 4000, 4000, 8, 1);
INSERT INTO entries VALUES (101,'texture', 'ATEX','','ATEX', 2000,1990, 8000, 8000, 8, 1);
INSERT INTO entries VALUES (102,'packfile','cntc','','PF',  3000,2990,12000,12000, 0, 0);
INSERT INTO entries VALUES (103,'texture', '',    '','ATEX', 500, 490, 1000, 1000, 8, 1);

INSERT INTO file_ids VALUES (2440959, 100);
INSERT INTO chunks VALUES (100, 0, 'GEOM', 3, 'ModelFileGeometryV3');
INSERT INTO chunks VALUES (100, 1, 'MODL', 65, 'ModelFileDataV65');
)";

} // namespace

CM_TEST(index_db, starts_closed) {
    castlemist::db::close();
    CHECK_FALSE(castlemist::db::is_open());
    CHECK_EQ(castlemist::db::entry_count(), size_t{0});
    CHECK(castlemist::db::types().empty());
}

CM_TEST(index_db, opening_a_missing_file_reports_an_error) {
    std::string err;
    CHECK_FALSE(castlemist::db::open(L"no_such_index_file_12345.db", err));
    CHECK_FALSE(err.empty());
    CHECK_FALSE(castlemist::db::is_open());
}

CM_TEST(index_db, opening_a_missing_file_creates_nothing) {
    // With the directory present, sqlite3_open16 would happily create the file.
    std::filesystem::create_directories("dumps/index");
    std::string err;
    CHECK_FALSE(castlemist::db::open(L"dumps/index/__cm_missing_12345.db", err));
    CHECK(err.find("no such file") != std::string::npos);
    CHECK_FALSE(castlemist::db::open(L"no_such_index_file_12345.db", err));
    CHECK_FALSE(std::filesystem::exists("dumps/index/__cm_missing_12345.db"));
    CHECK_FALSE(std::filesystem::exists("no_such_index_file_12345.db"));
}

CM_TEST(index_db, reads_metadata_and_counts) {
    TempDb db("meta");
    db.exec(kSchema);

    std::string err;
    CHECK(castlemist::db::open(db.wpath(), err));
    CHECK(castlemist::db::is_open());
    CHECK_EQ(castlemist::db::entry_count(), size_t{4});
    CHECK_EQ(castlemist::db::dat_path(), std::wstring(L"C:\\Games\\Gw2.dat"));
}

CM_TEST(index_db, open_file_identity_survives_a_change_of_working_directory) {
    TempDb db("current_file");
    db.exec(kSchema);
    const auto cwd = std::filesystem::current_path();
    const auto file = cwd / db.wpath();
    std::string error;
    CHECK(castlemist::db::open(db.wpath(), error));
    CHECK(castlemist::db::is_open_file(file.wstring()));

    struct RestoreDirectory {
        std::filesystem::path original;
        ~RestoreDirectory() {
            std::error_code error;
            std::filesystem::current_path(original, error);
        }
    } restore{cwd};
    std::filesystem::current_path(cwd.parent_path());
    const auto relative = cwd.filename() / db.wpath();
    CHECK(castlemist::db::is_open_file(relative.wstring()));
    CHECK_FALSE(castlemist::db::is_open_file(db.wpath()));
    CHECK_EQ(castlemist::db::path(), db.wpath());
}

CM_TEST(index_db, lists_distinct_types_and_containers) {
    TempDb db("distinct");
    db.exec(kSchema);
    std::string err;
    CHECK(castlemist::db::open(db.wpath(), err));

    auto types = castlemist::db::types();
    CHECK_EQ(types.size(), size_t{2});
    CHECK_EQ(types[0], std::string("packfile")); // sorted
    CHECK_EQ(types[1], std::string("texture"));

    // The empty container of base 103 must not become a blank filter entry.
    auto containers = castlemist::db::containers();
    CHECK_EQ(containers.size(), size_t{3});
    CHECK_EQ(containers[0], std::string("ATEX"));
}

CM_TEST(index_db, filters_by_type_and_container) {
    TempDb db("filter");
    db.exec(kSchema);
    std::string err;
    CHECK(castlemist::db::open(db.wpath(), err));

    auto all = castlemist::db::query_base_ids("", "", 0, false, false, 100);
    CHECK_EQ(all.size(), size_t{4});

    auto packfiles = castlemist::db::query_base_ids("packfile", "", 0, false, false, 100);
    CHECK_EQ(packfiles.size(), size_t{2});

    auto modl = castlemist::db::query_base_ids("packfile", "MODL", 0, false, false, 100);
    CHECK_EQ(modl.size(), size_t{1});
    CHECK_EQ(modl[0], 100u);

    auto none = castlemist::db::query_base_ids("texture", "MODL", 0, false, false, 100);
    CHECK(none.empty());
}

CM_TEST(index_db, respects_the_row_limit) {
    TempDb db("limit");
    db.exec(kSchema);
    std::string err;
    CHECK(castlemist::db::open(db.wpath(), err));
    CHECK_EQ(castlemist::db::query_base_ids("", "", 0, false, false, 2).size(), size_t{2});
}

// A fileId is not a baseId: it has to be resolved through the file_ids table.
CM_TEST(index_db, looks_up_by_base_id_and_by_file_id) {
    TempDb db("byid");
    db.exec(kSchema);
    std::string err;
    CHECK(castlemist::db::open(db.wpath(), err));

    auto by_base = castlemist::db::query_base_ids("", "", 101, false, true, 10);
    CHECK_EQ(by_base.size(), size_t{1});
    CHECK_EQ(by_base[0], 101u);

    auto by_file = castlemist::db::query_base_ids("", "", 2440959, true, true, 10);
    CHECK_EQ(by_file.size(), size_t{1});
    CHECK_EQ(by_file[0], 100u);

    CHECK(castlemist::db::query_base_ids("", "", 999999, true, true, 10).empty());
}

CM_TEST(index_db, lookup_returns_sizes_flags_and_chunks) {
    TempDb db("lookup");
    db.exec(kSchema);
    std::string err;
    CHECK(castlemist::db::open(db.wpath(), err));

    castlemist::db::EntryInfo info = castlemist::db::lookup(100);
    CHECK(info.found);
    CHECK_EQ(info.type, std::string("packfile"));
    CHECK_EQ(info.container, std::string("MODL"));
    CHECK_EQ(info.size, 1000LL);
    CHECK_EQ(info.size_final, 4000LL);
    CHECK_EQ(info.comp_flag, 8);
    CHECK_EQ(info.actually_compressed, 1);
    CHECK_EQ(info.chunks.size(), size_t{2});
    CHECK(info.chunks[0].find("GEOM") != std::string::npos);

    CHECK_FALSE(castlemist::db::lookup(4242).found);
}

CM_TEST(index_db, streams_the_metadata_and_size_maps) {
    TempDb db("maps");
    db.exec(kSchema);
    std::string err;
    CHECK(castlemist::db::open(db.wpath(), err));

    int rows = 0;
    castlemist::db::load_meta_map([&](uint32_t, const char*, const char*) { ++rows; });
    CHECK_EQ(rows, 4);

    long long total = 0;
    castlemist::db::load_size_map([&](uint32_t, long long size) { total += size; });
    CHECK_EQ(total, 25000LL);
}

// Older indexes have no `uncompressed_size` column; the accessor must fall back
// to `size_final` rather than failing every size query.
CM_TEST(index_db, works_on_an_index_without_the_uncompressed_size_column) {
    TempDb db("legacy");
    db.exec(R"(
CREATE TABLE meta (key TEXT PRIMARY KEY, value TEXT);
CREATE TABLE entries (
    base_id INTEGER PRIMARY KEY, type TEXT, container TEXT, error TEXT, magic TEXT,
    size INTEGER, size_stripped INTEGER, size_final INTEGER,
    comp_flag INTEGER, actually_compressed INTEGER);
CREATE TABLE file_ids (file_id INTEGER, base_id INTEGER);
CREATE TABLE chunks (base_id INTEGER, seq INTEGER, fourcc TEXT, version INTEGER, struct_variant TEXT);
INSERT INTO meta VALUES ('dat_path','D:\old.dat');
INSERT INTO entries VALUES (7,'texture','ATEX','','ATEX',10,9,777,8,1);
)");
    std::string err;
    CHECK(castlemist::db::open(db.wpath(), err));
    CHECK_EQ(castlemist::db::lookup(7).size_final, 777LL);

    long long total = 0;
    castlemist::db::load_size_map([&](uint32_t, long long size) { total += size; });
    CHECK_EQ(total, 777LL);
}

// ---------------------------------------------------------------------------
// The real index, when one is present. Everything above proves the SQL is
// self-consistent; this proves it matches what `gw2index` actually writes.
// ---------------------------------------------------------------------------

namespace {

/// @brief Open the workspace's real index, or skip.
/// @see docs/generating-data.md for how gw2_index.db is produced.
void open_real_index() {
    // The data-free gate must not find the index by climbing to a dumps/ beside the build.
    if (::castlemist::test::gate_data_free()) SKIP_NO_DATA("no gw2_index.db (set GW2_TEST_INDEX_DB)");
    const char* env = std::getenv("GW2_TEST_INDEX_DB");
    std::string err;
    if (env && *env) {
        std::string path(env);
        if (castlemist::db::open(std::wstring(path.begin(), path.end()), err)) return;
        SKIP("GW2_TEST_INDEX_DB did not open: " + err);
    }
    // The test binary runs from build/<preset>/bin/, so three levels up is the
    // repository root and dumps/index/ is where tools/gw2index writes.
    for (const wchar_t* candidate : {
             L"../../../dumps/index/gw2_index.db",
             L"dumps/index/gw2_index.db",
             L"../dumps/index/gw2_index.db",
         }) {
        if (castlemist::db::open(candidate, err)) return;
    }
    SKIP_NO_DATA("no gw2_index.db (set GW2_TEST_INDEX_DB)");
}

} // namespace

CM_TEST(real_index, matches_the_schema_the_indexer_writes) {
    open_real_index();
    CHECK(castlemist::db::is_open());

    // A full Gw2.dat index holds hundreds of thousands of entries.
    CHECK(castlemist::db::entry_count() > 100000);
    CHECK_FALSE(castlemist::db::dat_path().empty());

    auto types = castlemist::db::types();
    CHECK_FALSE(types.empty());

    auto containers = castlemist::db::containers();
    CHECK_FALSE(containers.empty());
    bool has_cntc = false;
    for (const std::string& c : containers) has_cntc = has_cntc || c == "cntc";
    CHECK(has_cntc);

    castlemist::db::close();
}

// The cntc entries the extract tests use must actually be indexed as cntc.
CM_TEST(real_index, finds_the_cntc_packfiles) {
    open_real_index();
    auto cntc = castlemist::db::query_base_ids("packfile", "cntc", 0, false, false, 100);
    CHECK_FALSE(cntc.empty());

    castlemist::db::EntryInfo info = castlemist::db::lookup(cntc[0]);
    CHECK(info.found);
    CHECK_EQ(info.container, std::string("cntc"));
    CHECK(info.size_final > info.size);   // a cntc is heavily compressed
    castlemist::db::close();
}

// The texture tables answer only from a complete generation stamped texture_tables, and
// through the same generation guard as every other data query: rows an unfinished or
// unstamped build left are never shown.
CM_TEST(index_db, texture_metadata_needs_the_texture_stamp) {
    TempDb db("texture");
    db.exec(kSchema);
    db.exec(R"(
CREATE TABLE texture_metadata (base_id INTEGER PRIMARY KEY, fourcc TEXT, format_id INTEGER, width INTEGER,
    height INTEGER, mip_count INTEGER, surface_bytes INTEGER, complete INTEGER, error TEXT, fingerprint TEXT,
    provenance TEXT);
CREATE TABLE texture_mips (base_id INTEGER, level INTEGER, width INTEGER, height INTEGER, flags INTEGER,
    surface_bytes INTEGER, PRIMARY KEY(base_id, level)) WITHOUT ROWID;
INSERT INTO texture_metadata VALUES (101,'DXT5',24,64,32,2,2560,1,'','f','1');
INSERT INTO texture_mips VALUES (101,1,32,16,0,512);
INSERT INTO texture_mips VALUES (101,0,64,32,16,2048);
INSERT INTO texture_metadata VALUES (103,'DXT1',NULL,8,8,0,0,0,'ATEX: truncated stream','f','1');
)");
    std::string err;
    // Legacy (no stamp at all): the rows exist but do not count.
    CHECK(castlemist::db::open(db.wpath(), err));
    CHECK_FALSE(castlemist::db::status().texture_tables);
    CHECK_FALSE(castlemist::db::lookup_texture(101).found);
    castlemist::db::close();

    const std::string rev = "cmrev1:4:1:" + std::string(64, 'a');
    const std::string stamp = "INSERT OR REPLACE INTO meta VALUES ('schema_version','2');"
                              "INSERT OR REPLACE INTO meta VALUES ('generation_state','complete');"
                              "INSERT OR REPLACE INTO meta VALUES ('generation_id','g1');"
                              "INSERT OR REPLACE INTO meta VALUES ('archive_revision','" + rev + "');";
    // Complete, without the texture stamp (an index from before the tables).
    db.exec(stamp.c_str());
    CHECK(castlemist::db::open(db.wpath(), err));
    CHECK_FALSE(castlemist::db::status().texture_tables);
    CHECK_FALSE(castlemist::db::lookup_texture(101).found);
    castlemist::db::close();

    db.exec("INSERT OR REPLACE INTO meta VALUES ('texture_tables','1');");
    castlemist::db::bind_archive(rev);
    CHECK(castlemist::db::open(db.wpath(), err));
    CHECK(castlemist::db::status().texture_tables);
    const castlemist::db::TextureMetadata t = castlemist::db::lookup_texture(101);
    CHECK(t.found);
    CHECK(t.complete);
    CHECK_EQ(t.fourcc, std::string("DXT5"));
    CHECK_EQ(t.format_id, 24);
    CHECK_EQ(t.mip_count, 2);
    CHECK_EQ(t.surface_bytes, 2560LL);
    CHECK_EQ(t.mips.size(), size_t{2});
    if (t.mips.size() == 2) {
        CHECK_EQ(t.mips[0].level, 0);  // level order, whatever the insert order
        CHECK_EQ(t.mips[0].flags, 16u);
        CHECK_EQ(t.mips[1].width, 32);
    }
    const castlemist::db::TextureMetadata failed = castlemist::db::lookup_texture(103);
    CHECK(failed.found);
    CHECK_FALSE(failed.complete);
    CHECK_EQ(failed.format_id, -1);
    CHECK(failed.mips.empty());
    CHECK_EQ(failed.error, std::string("ATEX: truncated stream"));
    CHECK_FALSE(castlemist::db::lookup_texture(100).found);  // not a texture

    // Another generation in the same file (a working index rebuilt in place): nothing.
    db.exec("UPDATE meta SET value='g2' WHERE key='generation_id';");
    CHECK_FALSE(castlemist::db::lookup_texture(101).found);
    castlemist::db::close();
    // Bound to another archive revision: nothing either.
    castlemist::db::bind_archive("cmrev1:4:1:" + std::string(64, 'b'));
    CHECK(castlemist::db::open(db.wpath(), err));
    CHECK_FALSE(castlemist::db::lookup_texture(101).found);
    castlemist::db::bind_archive("");
}

CM_TEST(index_db, close_is_idempotent) {
    TempDb db("close");
    db.exec(kSchema);
    std::string err;
    CHECK(castlemist::db::open(db.wpath(), err));
    castlemist::db::close();
    castlemist::db::close();
    CHECK_FALSE(castlemist::db::is_open());
}

// T09b-F01 (settles T01-F08): the UI thread opens and closes the index while detached workers
// (preview extraction, character export) query it. One thread opens one of two indexes, looks an
// entry up and closes, 10,000 times; another looks up, reads path() and counts entries the whole
// time. Every answer must come from one index or the other, whole, and nothing may crash. The two
// indexes differ in entry 100's type and in their entry counts, so a read that mixed them shows.
CM_TEST(index_db, open_lookup_close_from_two_threads) {
    namespace db = castlemist::db;
    TempDb a("stress_a"), b("stress_b");
    a.exec(kSchema);
    b.exec(kSchema);
    b.exec("UPDATE entries SET type='stressb' WHERE base_id=100;"
           "INSERT INTO entries VALUES (104,'texture','','','ATEX',1,1,1,1,0,0);");
    const std::wstring wa = a.wpath(), wb = b.wpath();
    constexpr int kIterations = 10000;
    std::atomic<bool> done{false};
    std::atomic<int> bad{0}, opened{0};
    std::atomic<long long> reads{0};   // a slow run passes two billion
    std::string first_bad;
    std::mutex bad_mutex;
    auto note = [&](const std::string& what) {
        if (bad.fetch_add(1) == 0) {
            std::lock_guard<std::mutex> lock(bad_mutex);
            first_bad = what;
        }
    };
    std::thread worker([&] {
        while (!done.load()) {
            const db::EntryInfo e = db::lookup(100);
            if (e.found && e.type != "packfile" && e.type != "stressb") note("lookup type '" + e.type + "'");
            if (e.found && e.chunks.size() != 2) note("lookup chunks " + std::to_string(e.chunks.size()));
            const std::wstring p = db::path();
            if (!p.empty() && p != wa && p != wb) note("path() torn");
            const size_t n = db::entry_count();
            if (n != 0 && n != 4 && n != 5) note("entry_count " + std::to_string(n));
            reads.fetch_add(1);
        }
    });
    for (int i = 0; i < kIterations; ++i) {
        std::string err;
        const bool ok = db::open((i & 1) ? wb : wa, err);
        if (!ok) note("open: " + err);
        else opened.fetch_add(1);
        const db::EntryInfo e = db::lookup(100);
        if (ok && (!e.found || e.type != ((i & 1) ? "stressb" : "packfile"))) note("own lookup '" + e.type + "'");
        db::close();
    }
    done = true;
    worker.join();
    std::printf("    stress: %d opens, %lld worker reads, %d bad%s%s\n", opened.load(), reads.load(), bad.load(),
                first_bad.empty() ? "" : ", first: ", first_bad.c_str());
    CHECK_EQ(bad.load(), 0);
    CHECK_EQ(opened.load(), kIterations);
    CHECK(reads.load() > 0);
    CHECK_FALSE(db::is_open());
}
