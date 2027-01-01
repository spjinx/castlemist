/// @file
/// @brief The one pass that fills the list's index columns (src/ui/detail/index_columns.h)
///        gives what the separate reads gave: load_meta_map(), load_size_map(), types()
///        and containers(), on an index of today and on an older one.

#include "test_framework.h"

#include "castlemist/db/index_db.h"
#include "castlemist/db/catalog_table.h"

#include "detail/index_columns.h"

#include "sqlite3.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace db = castlemist::db;
using castlemist::ui::IndexColumns;
using castlemist::ui::IndexMeta;

namespace {

struct TempIndex {
    std::filesystem::path path;
    TempIndex(const char* tag, const std::string& sql)
        : path(std::filesystem::temp_directory_path() / (std::string("cm_index_columns_") + tag + ".db")) {
        std::filesystem::remove(path);
        sqlite3* h = nullptr;
        const int opened = sqlite3_open(path.string().c_str(), &h);
        const int rc = opened == SQLITE_OK ? sqlite3_exec(h, sql.c_str(), nullptr, nullptr, nullptr) : opened;
        sqlite3_close(h);
        CHECK_EQ(rc, SQLITE_OK);
        std::string err;
        CHECK(db::open(path.wstring(), err));
    }
    ~TempIndex() {
        db::close();
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
};

std::string index_sql(bool with_uncompressed) {
    const std::string extra = with_uncompressed ? "uncompressed_size INTEGER, " : "";
    const auto row = [&](const char* head, const char* final_size, const char* real) {
        return std::string("INSERT INTO entries VALUES (") + head + ",'','PF',10,10," + final_size + "," +
               (with_uncompressed ? std::string(real) + "," : std::string()) + "8,1);";
    };
    return "CREATE TABLE meta (key TEXT PRIMARY KEY, value TEXT);"
           "CREATE TABLE entries (base_id INTEGER PRIMARY KEY, type TEXT, container TEXT, error TEXT, magic TEXT,"
           " size INTEGER, size_stripped INTEGER, size_final INTEGER, " + extra +
           " comp_flag INTEGER, actually_compressed INTEGER);"
           "CREATE TABLE file_ids (file_id INTEGER, base_id INTEGER);"
           "CREATE TABLE chunks (base_id INTEGER, seq INTEGER, fourcc TEXT, version INTEGER, struct_variant TEXT);" +
           row("1,'packfile','MODL'", "4000", "4001") + row("2,'texture',''", "50", "51") +
           row("3,'packfile','AMAT'", "0", "0") + row("4,'',''", "7", "8") + row("5,NULL,NULL", "9", "NULL") +
           // Far past the row count: base ids of a small archive need not be dense.
           row("90000,'packfile','MODL'", "600", "601");
}

void same_as_the_separate_reads() {
    const IndexColumns c = castlemist::ui::read_index_columns();

    std::map<uint32_t, std::pair<std::string, std::string>> meta;
    db::load_meta_map([&](uint32_t id, const char* t, const char* k) { meta[id] = {t ? t : "", k ? k : ""}; });
    CHECK_EQ(meta.size(), size_t{6});
    const auto name = [](const std::vector<std::string>& names, uint32_t at) {
        return at == IndexMeta::kNoName ? std::string() : names.at(at);
    };
    for (uint32_t id : {0u, 1u, 2u, 3u, 4u, 5u, 6u, 8u, 89999u, 90000u, 90001u, 0xFFFFFFFFu}) {
        IndexMeta::Entry e;
        const auto want = meta.find(id);
        CHECK_EQ(c.meta.get(id, e), want != meta.end());
        if (want == meta.end()) continue;
        CHECK_EQ(name(c.type_names, e.type), want->second.first);
        CHECK_EQ(name(c.container_names, e.container), want->second.second);
    }

    std::map<uint32_t, uint64_t> sizes, got;
    db::load_size_map([&](uint32_t id, long long s) { if (s > 0) sizes[id] = static_cast<uint64_t>(s); });
    CHECK_FALSE(sizes.empty());
    for (size_t i = 0; i < c.sizes.size(); ++i)
        if (c.sizes[i]) got[static_cast<uint32_t>(i)] = c.sizes[i];
    CHECK(got == sizes);

    const auto sorted = [](std::vector<std::string> v) { std::sort(v.begin(), v.end()); return v; };
    CHECK(sorted(c.type_names) == sorted(db::types()));
    CHECK(sorted(c.container_names) == sorted(db::containers()));
}

} // namespace

CM_TEST(index_columns, one_pass_gives_what_the_separate_reads_gave) {
    TempIndex index("now", index_sql(true));
    same_as_the_separate_reads();
}

CM_TEST(index_columns, also_on_an_index_without_the_uncompressed_size_column) {
    TempIndex index("old", index_sql(false));
    same_as_the_separate_reads();
}

CM_TEST(index_columns, without_a_chunks_table_the_entries_still_answer) {
    TempIndex index("nochunks", index_sql(true) + "DROP TABLE chunks;");
    CHECK_FALSE(db::load_catalog_entries([](const db::CatalogEntryRow&) {}));  // the list does not need it
    same_as_the_separate_reads();
}

CM_TEST(index_columns, an_independent_reader_does_not_join_the_catalogues_snapshot) {
    TempIndex index("independent", "PRAGMA journal_mode=WAL;" + index_sql(true));
    // Hold the original connection on the first row while another connection commits.
    // Reading through the original connection would still give the old six rows.
    size_t rows = 0;
    CHECK(db::load_catalog_entries([&](const db::CatalogEntryRow&) {
        if (++rows != 1) return;
        sqlite3* writer = nullptr;
        CHECK_EQ(sqlite3_open(index.path.string().c_str(), &writer), SQLITE_OK);
        const int rc = sqlite3_exec(writer, "INSERT INTO entries (base_id,type) VALUES (7,'texture')", nullptr, nullptr, nullptr);
        sqlite3_close(writer);
        CHECK_EQ(rc, SQLITE_OK);
        const db::OwnConnection own;
        const IndexColumns fresh = castlemist::ui::read_index_columns();
        IndexMeta::Entry e;
        CHECK(fresh.meta.get(7, e));
        CHECK_EQ(fresh.type_names.at(e.type), std::string("texture"));
    }));
    CHECK_EQ(rows, 6u);
}

CM_TEST(index_columns, only_a_model_with_a_geom_chunk_is_told_to_have_one) {
    TempIndex index("geom", index_sql(true) +
        "INSERT INTO entries (base_id,type,container) VALUES (10,'packfile','MODL'),(11,'packfile','MODL');"
        // Out of order, twice, on entries that are no model, and on none at all.
        "INSERT INTO chunks (base_id,fourcc) VALUES (90000,'GEOM'),(1,'GEOM'),(1,'GEOM'),(10,'SKEL'),(2,'GEOM'),"
        "(3,'GEOM'),(NULL,'GEOM'),(99,'GEOM');");
    std::vector<uint32_t> bases, models;
    CHECK(db::load_catalog_entries([&](const db::CatalogEntryRow& r) {
        bases.push_back(r.base_id);
        if (r.geom) models.push_back(r.base_id);
    }));
    CHECK(bases == std::vector<uint32_t>({1, 2, 3, 4, 5, 10, 11, 90000}));
    CHECK(models == std::vector<uint32_t>({1, 90000}));
}

CM_TEST(index_columns, compact_catalogue_preserves_the_strings_and_kinds_after_rehash) {
    TempIndex index("compact", index_sql(true) +
        "WITH RECURSIVE n(i) AS (SELECT 10 UNION ALL SELECT i + 1 FROM n WHERE i < 1024) "
        "INSERT INTO entries (base_id,type,container,magic,uncompressed_size) "
        "SELECT i,'texture','','long unusual magic ' || i,i FROM n;"
        "INSERT INTO chunks (base_id,fourcc) VALUES (1,'GEOM');");
    db::CatalogTable table;
    std::vector<db::CatalogInput> full;
    CHECK(db::load_catalog_inputs(full) == nullptr);
    CHECK(table.read() == nullptr);
    CHECK_EQ(table.rows.size(), full.size());
    CHECK(table.rows.front().type.view().data() == table.rows.back().type.view().data());
    for (size_t i = 0; i < full.size(); ++i) {
        const auto got = table.rows[i].input();
        CHECK_EQ(got.base_id, full[i].base_id);
        CHECK_EQ(got.type, full[i].type);
        CHECK_EQ(got.container, full[i].container);
        CHECK_EQ(got.magic, full[i].magic);
        CHECK_EQ(got.size, full[i].size);
        CHECK_EQ(got.geom, full[i].geom);
    }
    CHECK(db::classify_rows(table.rows, 0) == db::classify_rows(full, 0));
    CHECK(table.read() == nullptr);
    CHECK_EQ(table.rows.size(), full.size());
    CHECK_EQ(table.rows.front().input().container, std::string("MODL"));
}

CM_TEST(index_columns, a_stopped_read_ends_at_once) {
    TempIndex index("stop", index_sql(true) + "WITH RECURSIVE n(i) AS (SELECT 200000 UNION ALL SELECT i + 1 FROM n WHERE i < 300000) "
                                              "INSERT INTO entries (base_id, type, size_final, uncompressed_size) "
                                              "SELECT i, 'texture', 5, 5 FROM n;");
    size_t all = 0, some = 0;
    CHECK(db::load_catalog_entries([&](const db::CatalogEntryRow&) { ++all; }));
    std::atomic<bool> stop{false};
    {
        const db::StopReads until(stop);
        CHECK_FALSE(db::load_catalog_entries([&](const db::CatalogEntryRow&) {
            if (++some == 10) stop = true;
        }));
        CHECK(some >= 10);
        CHECK(some < all / 10);
    }
    CHECK(db::load_catalog_entries([](const db::CatalogEntryRow&) {}));   // another read is not stopped
}

CM_TEST(index_columns, a_base_id_no_archive_has_is_left_out) {
    TempIndex index("huge", index_sql(true) + "INSERT INTO entries (base_id, type, size_final, uncompressed_size) "
                                              "VALUES (4000000000, 'packfile', 5, 5);");
    const IndexColumns c = castlemist::ui::read_index_columns();
    IndexMeta::Entry e;
    CHECK(c.meta.get(90000, e));
    CHECK_FALSE(c.meta.get(4000000000u, e));
    CHECK(c.sizes.size() < 200000);
}

CM_TEST(index_columns, no_index_gives_nothing) {
    db::close();
    const IndexColumns c = castlemist::ui::read_index_columns();
    IndexMeta::Entry e;
    CHECK_FALSE(c.meta.get(1, e));
    CHECK(c.type_names.empty() && c.container_names.empty());
}
