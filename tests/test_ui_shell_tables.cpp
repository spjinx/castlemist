// The map list and collision manifest tables (castlemist/ui/shell_tables.h) and the viewer
// registry's picks for them. Hand-made files and rows, no archive.

#include "test_framework.h"

#include "castlemist/ui/shell_tables.h"
#include "castlemist/ui/shell_viewers.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>

#include <nlohmann/json.hpp>

namespace {

namespace fmt = castlemist::format;
namespace sh = castlemist::ui::shell;
using nlohmann::json;

std::vector<fmt::MapMetadataEntry> sample_maps() {
    // In id order, as the file has them.
    return {{1, 1}, {15, 5}, {17, 5}, {18, 5}, {33, 4}, {38, 9}, {94, 12}, {95, 11}, {96, 10}, {350, 2}, {549, 2}, {900, 3}};
}

std::vector<int> ids(const sh::MapTable& t) {
    std::vector<int> v;
    for (size_t i = 0; i < t.size(); ++i) v.push_back(t.at(i).map_id);
    return v;
}

const auto kTemplate = json::parse(R"({
    "fileTypes": {"main": {"main": {"1": "Root_AAAA"}}},
    "types": {
        "Root_AAAA": {"fields": [{"name": "files", "kind": "array_ptr", "element": {"struct": "Row_BBBB"}}]},
        "Row_BBBB": {"fields": [
            {"name": "modelFileStr", "kind": "wchar_ptr"},
            {"name": "modelFile", "kind": "fileref"},
            {"name": "collisionFile", "kind": "fileref"},
            {"name": "scales", "kind": "array_ptr", "element": "float"}
        ]}
    }
})");

/// A cmaC packfile with 64-bit pointers: the rows, then each row's path and file references.
struct CmacFile {
    struct Row {
        std::string path;   // ASCII
        uint32_t model, collision;
    };
    std::vector<uint8_t> bytes;

    void put(size_t at, uint64_t value, size_t size) {
        for (size_t i = 0; i < size; ++i) bytes.at(at + i) = static_cast<uint8_t>(value >> (i * 8));
    }
    size_t grow(size_t n) {
        const size_t at = bytes.size();
        bytes.resize(at + n, 0);
        return at;
    }
    /// The packed file reference of @p id (core::decode_fileref's inverse).
    size_t fileref(uint32_t id) {
        const size_t at = grow(6);
        const uint32_t v = id + 0xFF00FF - 0x100;
        put(at, v % 0xFF00 + 0x100, 2);
        put(at + 2, v / 0xFF00, 2);
        return at;
    }

    explicit CmacFile(const std::vector<Row>& rows) {
        constexpr size_t kRoot = 28, kStride = 36;
        bytes.assign(kRoot + 12, 0);
        std::memcpy(bytes.data(), "PF", 2);
        put(2, 5, 2);
        put(6, 12, 2);
        std::memcpy(bytes.data() + 8, "cmaCmain", 8);
        put(20, 1, 2);
        put(22, 16, 2);
        const size_t first = grow(rows.size() * kStride);
        put(kRoot, rows.size(), 4);
        put(kRoot + 4, first - (kRoot + 4), 8);
        for (size_t i = 0; i < rows.size(); ++i) {
            const size_t row = first + i * kStride;
            const size_t path = grow((rows[i].path.size() + 1) * 2);
            for (size_t k = 0; k < rows[i].path.size(); ++k) put(path + k * 2, static_cast<uint8_t>(rows[i].path[k]), 2);
            put(row, path - row, 8);
            if (rows[i].model) put(row + 8, fileref(rows[i].model) - (row + 8), 8);
            if (rows[i].collision) put(row + 16, fileref(rows[i].collision) - (row + 16), 8);
        }
        put(16, bytes.size() - 20, 4);
    }
};

const std::vector<CmacFile::Row> kRows = {
    {"Creature\\Animal\\Crab\\Crab.amdl2", 3705521, 3744242},
    {"Prop\\Setdressing\\Wvw\\Wvwlever.amdl2", 1228155, 1228149},
    {"Item\\Bundle\\Stoneblock.amdl2", 62516, 0},
};

sh::CollisionLookup sample_lookup() {
    sh::CollisionLookup l;
    // Every file but 1228149 is in the "archive": base = file id + 1.
    l.base_of = [](uint32_t id) { return id == 1228149 ? 0u : id + 1; };
    l.type_of = [](uint32_t base) { return std::string(base == 3705522 ? "animated" : "static"); };
    return l;
}

std::vector<std::string> names(const sh::CollisionTable& t) {
    std::vector<std::string> v;
    for (size_t i = 0; i < t.size(); ++i) v.push_back(t.at(i).name);
    return v;
}

} // namespace

// ------------------------------------------------------------- the maps --

CM_TEST(shell_tables, map_type_labels_and_counts) {
    CHECK_EQ(sh::map_type_label(5), std::string("Public"));
    CHECK_EQ(sh::map_type_label(3), std::string("Type 3"));
    sh::MapTable t;
    t.set(sample_maps());
    CHECK_EQ(t.total(), size_t{12});
    CHECK_EQ(t.size(), size_t{12});
    CHECK_EQ(t.summary(), std::string("12 maps"));
    const auto& types = t.types();
    CHECK_EQ(types.size(), size_t{10});   // All, then 1 2 3 4 5 9 10 11 12
    CHECK_EQ(types[0].type, -1);
    CHECK_EQ(types[0].label, std::string("All"));
    CHECK_EQ(types[0].count, size_t{12});
    CHECK_EQ(types[1].label, std::string("Type 1"));
    CHECK_EQ(types[2].label, std::string("2 PvP"));
    CHECK_EQ(types[2].count, size_t{2});
    CHECK_EQ(types[3].label, std::string("Type 3"));
    CHECK_EQ(types[5].label, std::string("5 Public"));
    CHECK_EQ(types[5].count, size_t{3});
    for (size_t i = 2; i < types.size(); ++i) CHECK(types[i - 1].type < types[i].type);

    sh::MapTable one;
    one.set({{15, 5}});
    CHECK_EQ(one.summary(), std::string("1 map"));
    sh::MapTable none;
    none.set({});
    CHECK_EQ(none.summary(), std::string("0 maps"));
    CHECK_EQ(none.types().size(), size_t{1});
}

CM_TEST(shell_tables, maps_filter_by_id_type_and_name) {
    sh::MapTable t;
    t.set(sample_maps());
    t.show("", 5, sh::MapColumn::Id, false);
    CHECK(ids(t) == std::vector<int>({15, 17, 18}));
    CHECK_EQ(t.summary(), std::string("3 of 12 maps"));
    t.show("9", -1, sh::MapColumn::Id, false);     // the id contains 9
    CHECK(ids(t) == std::vector<int>({94, 95, 96, 549, 900}));
    t.show("PUBLIC", -1, sh::MapColumn::Id, false);   // the type's name, case ignored
    CHECK(ids(t) == std::vector<int>({15, 17, 18}));
    t.show("type 3", -1, sh::MapColumn::Id, false);   // a type without a name
    CHECK(ids(t) == std::vector<int>({900}));
    t.show("1", 5, sh::MapColumn::Id, false);      // both at once
    CHECK(ids(t) == std::vector<int>({15, 17, 18}));
    t.show("7", 5, sh::MapColumn::Id, false);
    CHECK(ids(t) == std::vector<int>({17}));
    t.show("zzz", -1, sh::MapColumn::Id, false);
    CHECK_EQ(t.size(), size_t{0});
    CHECK_EQ(t.summary(), std::string("0 of 12 maps"));
}

// A selected map keeps its row through a new order; a row without a file says why it opens nothing.
CM_TEST(shell_tables, maps_are_found_again_and_say_when_they_have_no_file) {
    sh::MapTable t;
    t.set(sample_maps());
    CHECK_EQ(t.row_of(15), 1);
    t.show("", -1, sh::MapColumn::Id, true);
    CHECK_EQ(t.row_of(15), 10);
    t.show("", 4, sh::MapColumn::Id, false);
    CHECK_EQ(t.row_of(15), -1);

    sh::MapRow m;
    CHECK_EQ(sh::map_row_tip(m, true), std::string("No map file is known for this map."));
    CHECK_EQ(sh::map_row_tip(m, false), std::string("No map file is known yet."));
    m.file_id = 77;
    CHECK_EQ(sh::map_row_tip(m, true), std::string("Map file 77 is not in this Gw2.dat."));
}

CM_TEST(shell_tables, maps_sort_by_each_column) {
    sh::MapTable t;
    t.set(sample_maps());
    t.show("", -1, sh::MapColumn::Id, true);
    CHECK(ids(t) == std::vector<int>({900, 549, 350, 96, 95, 94, 38, 33, 18, 17, 15, 1}));
    // By type number; maps of one type stay in id order.
    t.show("", -1, sh::MapColumn::Type, false);
    CHECK(ids(t) == std::vector<int>({1, 350, 549, 900, 33, 15, 17, 18, 38, 96, 95, 94}));
    t.show("", -1, sh::MapColumn::Type, true);
    CHECK(ids(t) == std::vector<int>({94, 95, 96, 38, 15, 17, 18, 33, 900, 350, 549, 1}));
    // By type name: named types A to Z, then the ones without a name by number.
    t.show("", -1, sh::MapColumn::TypeName, false);
    for (size_t i = 1; i < t.size(); ++i) {
        const std::string a = fmt::map_type_name(t.at(i - 1).type), b = fmt::map_type_name(t.at(i).type);
        CHECK(a.empty() ? b.empty() : (b.empty() || a <= b));
    }
    CHECK_EQ(int(t.at(t.size() - 1).map_id), 900);
    CHECK_EQ(int(t.at(t.size() - 2).map_id), 1);
}

CM_TEST(shell_tables, maps_show_and_find_their_names) {
    sh::MapTable t;
    t.set(sample_maps());
    CHECK_EQ(t.named(), size_t{0});
    std::vector<fmt::MapName> rows = {{15, 192711, 5, "Queensdale", "ValleyHill"}, {17, 184799, 5, "", "Dummy"},
                                      {38, 131944, 9, "Eternal Battlegrounds", "WvWCenter"}, {5000, 1, 4, "Not in the list", "X"}};
    t.set_names(fmt::MapNames(std::move(rows)));
    CHECK_EQ(t.named(), size_t{2});
    t.show("queens", -1, sh::MapColumn::Id, false);
    CHECK(ids(t) == std::vector<int>({15}));
    CHECK_EQ(t.at(0).name, std::string("Queensdale"));
    CHECK_EQ(t.at(0).file_id, 192711u);
    t.show("valleyhill", -1, sh::MapColumn::Id, false);
    CHECK(ids(t) == std::vector<int>({15}));
    t.show("131944", -1, sh::MapColumn::Id, false);
    CHECK(ids(t) == std::vector<int>({38}));
    // By name: the game's names, the developers' words, then none; each kept in id order.
    t.show("", -1, sh::MapColumn::Name, false);
    CHECK_EQ(int(t.at(0).map_id), 38);
    CHECK_EQ(int(t.at(1).map_id), 15);
    CHECK_EQ(int(t.at(2).map_id), 17);
    t.show("", -1, sh::MapColumn::File, true);
    CHECK_EQ(int(t.at(0).map_id), 15);
    // A new list has no names until they are given.
    t.set(sample_maps());
    t.show("queens", -1, sh::MapColumn::Id, false);
    CHECK_EQ(t.size(), size_t{0});
}

// ------------------------------------------------- the collision manifest --

CM_TEST(shell_tables, collision_doc_reads_with_the_shared_reader) {
    const CmacFile f(kRows);
    const sh::CollisionDoc d = sh::read_collision_doc(f.bytes, &kTemplate);
    CHECK(d.ok);
    CHECK(d.error.empty());
    CHECK_EQ(d.entries.size(), size_t{3});
    CHECK_EQ(d.dropped_paths, size_t{0});
    CHECK_EQ(d.entries[0].asset_path, kRows[0].path);
    CHECK_EQ(d.entries[0].model_file_id, 3705521u);
    CHECK_EQ(d.entries[0].collision_file_id, 3744242u);
    CHECK_EQ(d.entries[2].collision_file_id, 0u);
}

CM_TEST(shell_tables, collision_doc_says_why_it_did_not_read) {
    const CmacFile f(kRows);
    // No struct template.
    const sh::CollisionDoc none = sh::read_collision_doc(f.bytes, nullptr);
    CHECK(!none.ok);
    CHECK(none.error.find("struct template") != std::string::npos);
    // A template without the layout.
    const json bare = json::object();
    CHECK(sh::read_collision_doc(f.bytes, &bare).error.find("template") != std::string::npos);
    // Another file.
    CHECK_EQ(sh::read_collision_doc({'P', 'F', 0, 0}, &kTemplate).error, std::string("This is not a collision manifest (cmaC)."));
    // Cut at any length: a message and no rows, never a read past the end.
    for (size_t n = 0; n < f.bytes.size(); ++n) {
        const std::vector<uint8_t> cut(f.bytes.begin(), f.bytes.begin() + static_cast<std::ptrdiff_t>(n));
        const sh::CollisionDoc d = sh::read_collision_doc(cut, &kTemplate);
        CHECK(!d.ok);
        CHECK(!d.error.empty());
        CHECK(d.entries.empty());
    }
    // A row count the file does not hold.
    CmacFile more(kRows);
    more.put(28, 4000, 4);
    const sh::CollisionDoc bad = sh::read_collision_doc(more.bytes, &kTemplate);
    CHECK(!bad.ok);
    CHECK(bad.error.find("cut off or damaged") != std::string::npos);
}

CM_TEST(shell_tables, collision_rows_split_the_path_and_link_what_resolves) {
    const sh::CollisionDoc d = sh::read_collision_doc(CmacFile(kRows).bytes, &kTemplate);
    sh::CollisionTable t;
    t.set(d.entries, sample_lookup());
    CHECK_EQ(t.total(), size_t{3});
    CHECK_EQ(t.summary(), std::string("3 models with collision"));
    // Shown by path, A to Z.
    CHECK(names(t) == std::vector<std::string>({"Crab.amdl2", "Stoneblock.amdl2", "Wvwlever.amdl2"}));
    const sh::CollisionRow& crab = t.at(0);
    CHECK_EQ(crab.folder, std::string("Creature\\Animal\\Crab\\"));
    CHECK_EQ(crab.model, std::string("3705521"));
    CHECK_EQ(crab.collision, std::string("3744242"));
    CHECK_EQ(crab.model_base, 3705522u);
    CHECK_EQ(crab.collision_base, 3744243u);
    CHECK_EQ(crab.type, std::string("animated"));
    const sh::CollisionRow& stone = t.at(1);
    CHECK_EQ(stone.collision, std::string("none"));   // a null reference
    CHECK_EQ(stone.collision_base, 0u);
    CHECK_EQ(stone.type, std::string("static"));
    const sh::CollisionRow& lever = t.at(2);
    CHECK_EQ(lever.collision, std::string("1228149"));
    CHECK_EQ(lever.collision_base, 0u);               // named, but not in the archive
    CHECK_EQ(t.missing(), size_t{1});
    CHECK_EQ(t.scaled(), size_t{0});

    // Without an archive nothing links and no type is known.
    sh::CollisionTable bare;
    bare.set(d.entries, {});
    CHECK_EQ(bare.at(0).model_base, 0u);
    CHECK(bare.at(0).type.empty());
    // The catalogue arrives later: the types are read again.
    sh::CollisionTable late;
    sh::CollisionLookup l = sample_lookup();
    l.type_of = nullptr;
    late.set(d.entries, l);
    CHECK(late.at(0).type.empty());
    late.set_types(sample_lookup().type_of);
    CHECK_EQ(late.at(0).type, std::string("animated"));

    // A path with no folder, and a row without one.
    sh::CollisionTable odd;
    odd.set({{"Loose.amdl2", 5, 6, {1.0f, 2.0f}}, {"", 7, 8, {}}}, sample_lookup());
    odd.show("", sh::CollisionColumn::Model, false);
    CHECK_EQ(odd.at(0).name, std::string("Loose.amdl2"));
    CHECK(odd.at(0).folder.empty());
    CHECK(odd.at(1).name.empty());
    CHECK_EQ(odd.scaled(), size_t{1});
    CHECK_EQ(odd.at(0).scales, size_t{2});
}

CM_TEST(shell_tables, collision_rows_filter_and_sort) {
    const sh::CollisionDoc d = sh::read_collision_doc(CmacFile(kRows).bytes, &kTemplate);
    sh::CollisionTable t;
    t.set(d.entries, sample_lookup());
    t.show("SETDRESSING", sh::CollisionColumn::Path, false);   // the path, case ignored
    CHECK(names(t) == std::vector<std::string>({"Wvwlever.amdl2"}));
    CHECK_EQ(t.summary(), std::string("1 of 3 models"));
    t.show("62516", sh::CollisionColumn::Path, false);         // a model file id
    CHECK(names(t) == std::vector<std::string>({"Stoneblock.amdl2"}));
    t.show("3744", sh::CollisionColumn::Path, false);          // part of a collision file id
    CHECK(names(t) == std::vector<std::string>({"Crab.amdl2"}));
    t.show("animated", sh::CollisionColumn::Path, false);      // the type
    CHECK(names(t) == std::vector<std::string>({"Crab.amdl2"}));
    t.show("nothing like it", sh::CollisionColumn::Path, false);
    CHECK_EQ(t.size(), size_t{0});

    t.show("", sh::CollisionColumn::Name, true);
    CHECK(names(t) == std::vector<std::string>({"Wvwlever.amdl2", "Stoneblock.amdl2", "Crab.amdl2"}));
    t.show("", sh::CollisionColumn::Path, true);
    CHECK(names(t) == std::vector<std::string>({"Wvwlever.amdl2", "Stoneblock.amdl2", "Crab.amdl2"}));
    t.show("", sh::CollisionColumn::Model, false);             // by number, not by text
    CHECK(names(t) == std::vector<std::string>({"Stoneblock.amdl2", "Wvwlever.amdl2", "Crab.amdl2"}));
    t.show("", sh::CollisionColumn::Collision, false);         // the null reference first
    CHECK(names(t) == std::vector<std::string>({"Stoneblock.amdl2", "Wvwlever.amdl2", "Crab.amdl2"}));
    t.show("", sh::CollisionColumn::Type, false);              // equal types stay in file order
    CHECK(names(t) == std::vector<std::string>({"Crab.amdl2", "Wvwlever.amdl2", "Stoneblock.amdl2"}));
    t.show("", sh::CollisionColumn::Type, true);
    CHECK(names(t) == std::vector<std::string>({"Wvwlever.amdl2", "Stoneblock.amdl2", "Crab.amdl2"}));
}

// The real file has 9,252 rows: every one stays loaded, and a search or a sort is a pass
// over row numbers. The times are printed; the bound is loose (a busy machine, a debug build).
CM_TEST(shell_tables, a_full_size_collision_table_sorts_and_searches_at_once) {
    std::vector<fmt::CollisionManifestEntry> entries;
    constexpr uint32_t kCount = 9252;
    for (uint32_t i = 0; i < kCount; ++i) {
        fmt::CollisionManifestEntry e;
        const uint32_t k = (i * 7919u) % kCount;   // every number once, shuffled
        e.asset_path = "Prop\\Setdressing\\Group" + std::to_string(k % 97) + "\\Sub" + std::to_string(k % 13) + "\\Model" +
                       std::to_string(k) + ".amdl2";
        e.model_file_id = 100000 + k;
        e.collision_file_id = 900000 - k;
        entries.push_back(std::move(e));
    }
    sh::CollisionLookup l;
    l.base_of = [](uint32_t id) { return id + 1; };
    l.type_of = [](uint32_t base) { return std::string(base % 3 ? "static" : "animated"); };
    using clock = std::chrono::steady_clock;
    const auto t0 = clock::now();
    sh::CollisionTable t;
    t.set(entries, l);
    const auto t1 = clock::now();
    CHECK_EQ(t.size(), size_t{kCount});
    for (const auto column : {sh::CollisionColumn::Name, sh::CollisionColumn::Path, sh::CollisionColumn::Model,
                              sh::CollisionColumn::Type, sh::CollisionColumn::Collision})
        for (const bool descending : {false, true}) {
            t.show("", column, descending);
            CHECK_EQ(t.size(), size_t{kCount});
        }
    const auto t2 = clock::now();
    t.show("", sh::CollisionColumn::Model, false);
    for (size_t i = 1; i < t.size(); ++i) CHECK(t.at(i - 1).model_id < t.at(i).model_id);
    t.show("", sh::CollisionColumn::Collision, true);
    for (size_t i = 1; i < t.size(); ++i) CHECK(t.at(i - 1).collision_id > t.at(i).collision_id);
    const auto t3 = clock::now();
    size_t found = 0;
    for (const char* text : {"m", "mo", "mod", "model9", "model92", "group5\\", "animated", "1000", "zzz"}) {
        t.show(text, sh::CollisionColumn::Path, false);
        found += t.size();
    }
    const auto t4 = clock::now();
    CHECK(found > kCount);
    const auto ms = [](clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); };
    std::printf("\n  9,252 rows: build %.1f ms, 10 sorts %.1f ms, 9 searches %.1f ms\n", ms(t1 - t0), ms(t2 - t1), ms(t4 - t3));
    CHECK(ms(t1 - t0) < 2000);
    CHECK(ms(t2 - t1) < 5000);
    CHECK(ms(t4 - t3) < 2000);
}

// -------------------------------------------------------------- registry --

CM_TEST(shell_tables, the_registry_picks_the_table_cards) {
    sh::EntryFacts f;
    f.loaded = true;
    f.text_view = true;   // what both files were before: plain text
    f.table_doc = 1;
    CHECK_EQ(std::string(sh::pick_viewer(f).id), std::string("table.maps"));
    CHECK(sh::pick_viewer(f).host == sh::ViewerHost::SlintCard);
    CHECK_EQ(sh::view_kind_of("table.maps", f, false), 63);
    f.table_doc = 2;
    CHECK_EQ(std::string(sh::pick_viewer(f).id), std::string("table.collision"));
    CHECK_EQ(sh::view_kind_of("table.collision", f, false), 64);
    // Raw export stays on both.
    const auto& acts = sh::pick_viewer(f).actions;
    CHECK(std::find(acts.begin(), acts.end(), std::string("export.decompressed")) != acts.end());
    f.table_doc = 0;
    CHECK_EQ(std::string(sh::pick_viewer(f).id), std::string("text.view"));
    // Not while the entry is still loading.
    sh::EntryFacts loading;
    loading.loading = true;
    loading.table_doc = 1;
    CHECK_EQ(std::string(sh::pick_viewer(loading).id), std::string("loading"));
}
