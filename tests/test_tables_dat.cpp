/// @file
/// @brief Real-data checks for the two table viewers: the map list (mMet, fileId 198302)
///        and the model collision manifest (cmaC, fileId 198320).
///
/// Both need Gw2.dat; the collision table needs the struct template too, and checks
/// what each file is against GW2_TEST_INDEX_DB when one is given. Exact counts are
/// checked only against the archive revision they were measured on (2026-12-21, the
/// archive patched 2026-12-20); another archive prints its own.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_db.h"
#include "castlemist/format/map_metadata.h"
#include "castlemist/ui/shell_tables.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace db = castlemist::db;
namespace fmt = castlemist::format;
namespace gw2 = castlemist::test::gw2;
namespace sh = castlemist::ui::shell;

namespace {

/// The archive the exact counts below were measured on.
constexpr const char* kMeasuredRevision = "cmrev1:823656:1129292:38e3a3ad91429d8f813903aff156363bf9be686a9c3ed30a38adb61f44b54ef0";

constexpr uint32_t kMapList = 198302;      // also fileId 3851120
constexpr uint32_t kCollision = 198320;    // also fileId 3851410

Gw2Dat& shared_dat() {
    static Gw2Dat dat;
    static int state = 0;  // 0 untried, 1 open, 2 absent
    if (state == 0) {
        state = 2;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!castlemist::test::gate_data_free() && path && *path) {
            try {
                load_dat_file(dat, path);
                if (!dat.mft_data_list.empty()) state = 1;
            } catch (const std::exception&) {
            }
        }
    }
    if (state != 1) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return dat;
}

bool measured(Gw2Dat& dat) {
    const std::string revision = db::archive_identity_of(dat).to_string();
    const bool same = revision == kMeasuredRevision;
    if (!same) std::printf("\n  Another archive (%s): its counts are printed, not checked.\n", revision.c_str());
    return same;
}

} // namespace

CM_TEST(tables_dat, map_list_198302) {
    Gw2Dat& dat = shared_dat();
    const uint32_t row = FIXTURE_ROW(dat, kMapList, "mMet");
    // Both file ids name the one entry.
    CHECK_EQ(get_by_base_id(dat, 3851120), row + 1);
    const std::vector<uint8_t> bytes = gw2::row_bytes(dat, row);
    const fmt::MapMetadata m = fmt::read_map_metadata(bytes);
    CHECK(m.ok);
    CHECK(m.error.empty());
    CHECK(!m.maps.empty());

    // The game searches the list by id: sorted, and no id twice.
    std::map<int, size_t> by_type;
    std::map<int, int> type_of;
    for (size_t i = 0; i < m.maps.size(); ++i) {
        if (i) CHECK(m.maps[i - 1].map_id < m.maps[i].map_id);
        CHECK(m.maps[i].type < 20);   // the game's MAP_TYPES (docs/research/gw2-map-metadata.md)
        ++by_type[m.maps[i].type];
        type_of[m.maps[i].map_id] = m.maps[i].type;
    }
    std::printf("\n  mMet fileId %u, baseId %u: %zu bytes, %zu maps, ids %u..%u\n  types:", kMapList, row + 1, bytes.size(),
                m.maps.size(), unsigned(m.maps.front().map_id), unsigned(m.maps.back().map_id));
    for (const auto& [type, n] : by_type) std::printf(" %d x%zu", type, n);
    std::printf("\n");

    // Maps the web API names, whatever the patch: Queensdale is a public map, the
    // Eternal Battlegrounds the centre, the Alpine Borderlands the green and blue homes.
    CHECK_EQ(type_of.at(15), 5);
    CHECK_EQ(type_of.at(38), 9);
    CHECK_EQ(type_of.at(95), 11);
    CHECK_EQ(type_of.at(96), 10);
    CHECK_EQ(type_of.at(968), 15);

    sh::MapTable table;
    table.set(m.maps);
    CHECK_EQ(table.total(), m.maps.size());
    CHECK_EQ(table.types().size(), by_type.size() + 1);
    table.show("", 5, sh::MapColumn::Id, false);
    CHECK_EQ(table.size(), by_type[5]);
    table.show("queens", -1, sh::MapColumn::Id, false);   // no map names in this file
    CHECK_EQ(table.size(), size_t{0});
    table.show("edge of the mists", -1, sh::MapColumn::Id, false);
    CHECK_EQ(table.size(), by_type[15]);

    if (measured(dat)) {
        CHECK_EQ(bytes.size(), size_t{3804});
        CHECK_EQ(m.maps.size(), size_t{1249});
        CHECK_EQ(int(m.maps.back().map_id), 1656);
        const std::map<int, size_t> want = {{0, 1}, {1, 1}, {2, 38}, {4, 1037}, {5, 104}, {7, 7}, {9, 1},
                                            {10, 3}, {11, 4}, {12, 3}, {14, 1}, {15, 1}, {16, 47}, {18, 1}};
        CHECK(by_type == want);
        table.show("", -1, sh::MapColumn::Id, false);
        CHECK_EQ(table.summary(), std::string("1,249 maps"));
        table.show("", 4, sh::MapColumn::Id, false);
        CHECK_EQ(table.summary(), std::string("1,037 of 1,249 maps"));
    }

    // The real file cut short never reads: a message, no maps.
    for (size_t n = 0; n < bytes.size(); n += 7) {
        const std::vector<uint8_t> cut(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(n));
        const fmt::MapMetadata c = fmt::read_map_metadata(cut);
        CHECK(!c.ok);
        CHECK(!c.error.empty());
        CHECK(c.maps.empty());
    }
}

CM_TEST(tables_dat, collision_table_198320) {
    Gw2Dat& dat = shared_dat();
    if (!gw2::ensure_template()) SKIP_NO_DATA("set GW2_TEST_TEMPLATE");
    const uint32_t row = FIXTURE_ROW(dat, kCollision, "cmaC");
    CHECK_EQ(get_by_base_id(dat, 3851410), row + 1);
    const std::vector<uint8_t> bytes = gw2::row_bytes(dat, row);
    const auto tpl = castlemist::tpl::get();
    const sh::CollisionDoc doc = sh::read_collision_doc(bytes, tpl.get());
    CHECK(doc.ok);
    CHECK(doc.error.empty());
    CHECK(!doc.entries.empty());

    // What each file is, from the index when there is one for this archive.
    struct CloseIndex {
        bool open = false;
        ~CloseIndex() {
            if (!open) return;
            db::close();
            db::bind_archive({});
        }
    } index;
    if (const char* path = std::getenv("GW2_TEST_INDEX_DB"); path && std::filesystem::exists(path)) {
        std::string error;
        if (db::open(std::filesystem::path(path).wstring(), error)) {
            index.open = true;
            db::bind_archive(db::archive_identity_of(dat).to_string());
            if (!db::usable_for_archive()) {
                db::close();
                db::bind_archive({});
                index.open = false;
            }
        }
    }
    sh::CollisionLookup lookup;
    lookup.base_of = [&](uint32_t id) { return get_by_base_id(dat, id); };
    if (index.open) lookup.type_of = [](uint32_t base) { return db::lookup(base).container; };

    sh::CollisionTable table;
    table.set(doc.entries, lookup);
    CHECK_EQ(table.total(), doc.entries.size());
    CHECK_EQ(table.size(), doc.entries.size());
    std::printf("\n  cmaC fileId %u, baseId %u: %zu bytes, %zu rows, %zu dropped paths, %zu rows with a missing file, "
                "%zu with scales%s\n",
                kCollision, row + 1, bytes.size(), table.total(), doc.dropped_paths, table.missing(), table.scaled(),
                index.open ? "" : " (no index: file kinds not checked)");

    // Shown by path: that is the file's own order, so the first screen is the file's start.
    std::set<uint32_t> models;
    size_t links = 0, not_modl = 0, not_hvkc = 0;
    for (size_t i = 0; i < table.size(); ++i) {
        const sh::CollisionRow& r = table.at(i);
        CHECK_EQ(r.folder + r.name, doc.entries[i].asset_path);
        CHECK_EQ(r.model_id, doc.entries[i].model_file_id);
        CHECK_EQ(r.collision_id, doc.entries[i].collision_file_id);
        models.insert(r.model_id);
        if (r.model_base && r.collision_base) ++links;
        if (index.open) {
            if (r.type != "MODL") ++not_modl;
            if (r.collision_base && db::lookup(r.collision_base).container != "hvkC") ++not_hvkc;
        }
    }
    CHECK_EQ(models.size(), table.total());   // one row per model
    CHECK_EQ(links, table.total());           // every id opens an entry
    CHECK_EQ(table.missing(), size_t{0});
    CHECK_EQ(not_modl, size_t{0});
    CHECK_EQ(not_hvkc, size_t{0});

    // The crab of the reference picture, found by name, by model id and by collision id.
    for (const char* text : {"creature\\animal\\crab\\crab.amdl2", "3705521", "3744242"}) {
        table.show(text, sh::CollisionColumn::Path, false);
        bool found = false;
        for (size_t i = 0; i < table.size(); ++i)
            if (table.at(i).name == "Crab.amdl2" && table.at(i).model_id == 3705521 && table.at(i).collision_id == 3744242)
                found = true;
        CHECK(found);
        CHECK(table.size() < 20);
    }
    // Every column sorts every row.
    table.show("", sh::CollisionColumn::Model, false);
    CHECK_EQ(table.size(), table.total());
    for (size_t i = 1; i < table.size(); ++i) CHECK(table.at(i - 1).model_id < table.at(i).model_id);
    table.show("", sh::CollisionColumn::Collision, true);
    for (size_t i = 1; i < table.size(); ++i) CHECK(table.at(i - 1).collision_id >= table.at(i).collision_id);
    table.show("", sh::CollisionColumn::Name, false);
    CHECK_EQ(table.size(), table.total());

    if (measured(dat)) {
        CHECK_EQ(bytes.size(), size_t{1750964});
        CHECK_EQ(table.total(), size_t{9252});
        CHECK_EQ(doc.dropped_paths, size_t{0});
        CHECK_EQ(table.scaled(), size_t{0});
        table.show("", sh::CollisionColumn::Path, false);
        CHECK_EQ(table.summary(), std::string("9,252 models with collision"));
        CHECK_EQ(table.at(0).name, std::string("Expac3_080_theonlyone_da_hee.amdl2"));
        CHECK_EQ(table.at(0).model_id, 2586563u);
        CHECK_EQ(table.at(0).collision_id, 2586537u);
    }

    // The real file cut short never reads: a message, no rows.
    for (size_t n = 0; n < bytes.size(); n += 30011) {
        const std::vector<uint8_t> cut(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(n));
        const sh::CollisionDoc c = sh::read_collision_doc(cut, tpl.get());
        CHECK(!c.ok);
        CHECK(!c.error.empty());
        CHECK(c.entries.empty());
    }
}
