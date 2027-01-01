/// @file
/// @brief The notes about the maps beside the index (castlemist/db/map_note_store.h).

#include "test_framework.h"

#include "castlemist/db/asset_age.h"
#include "castlemist/db/map_note_store.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
using castlemist::db::MapFile;
using castlemist::db::MapNoteStore;
using Bytes = std::vector<uint8_t>;

struct Scratch {
    fs::path root = fs::current_path() / ("cm_map_notes_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Scratch() { CHECK(fs::create_directory(root)); }
    ~Scratch() {
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator(root, ec)) fs::remove(entry.path(), ec);
        fs::remove(root, ec);
    }
    fs::path file() const { return root / "x.db.mapnotes.db"; }
};

constexpr uint64_t kPlenty = 1'000'000;

MapFile map(uint32_t id, uint32_t crc, uint64_t offset = 1000) { return {id, id * 2, offset, 5000, crc, 9000}; }

/// A version with these maps, all of them noted.
void note(MapNoteStore& s, const std::string& revision, int64_t when, const std::vector<std::pair<MapFile, Bytes>>& maps, uint64_t most = kPlenty) {
    std::string error;
    CHECK(s.begin(revision, when, error));
    for (const auto& [file, bytes] : maps) CHECK(s.add(revision, file, 1, bytes, error));
    CHECK(s.finish(revision, most, error));
    CHECK_EQ(error, std::string());
}

} // namespace

CM_TEST(map_note_store, a_map_keeps_its_note_until_it_changes) {
    const Scratch dir;
    std::string error;
    auto s = MapNoteStore::open(dir.file(), error);
    CHECK(s != nullptr);
    CHECK(s->versions(error).empty());
    note(*s, "one", 10, {{map(7, 1), Bytes{1}}, {map(8, 2), Bytes{2}}, {map(9, 3), Bytes{3}}});
    CHECK(s->begin("two", 20, error));
    CHECK(s->add("two", map(8, 22), 1, Bytes{22}, error));
    CHECK(s->gone("two", 9, error));
    // Not ready yet: nobody is told a half.
    CHECK(!s->note("two", 7, 1, error).has_value());
    CHECK(s->finish("two", kPlenty, error));
    CHECK(s->note("two", 7, 1, error) == Bytes{1});
    CHECK(s->note("two", 8, 1, error) == Bytes{22});
    CHECK(!s->note("two", 9, 1, error).has_value());
    CHECK(s->note("one", 8, 1, error) == Bytes{2});
    CHECK(s->note("one", 9, 1, error) == Bytes{3});
    CHECK(!s->note("one", 10, 1, error).has_value());
    CHECK(!s->note("three", 7, 1, error).has_value());
    CHECK(!s->note("two", 7, 2, error).has_value());   // an earlier reader's
    CHECK(s->newest(2, error).empty());
    CHECK(s->note("two", 7, 0, error).has_value());
    CHECK(s->file("two", 8, error)->same_bytes(map(8, 22)));
    CHECK(s->file("one", 8, error)->same_bytes(map(8, 2)));
    CHECK(!s->file("two", 9, error).has_value());
    const auto newest = s->newest(1, error);
    CHECK_EQ(newest.size(), 2u);
    CHECK(newest[1].same_bytes(map(8, 22, 77)));
    CHECK(!newest[1].same_bytes(map(8, 2)));
    CHECK_EQ(s->versions(error).size(), 2u);
    CHECK_EQ(s->bytes(), 4u);
}

CM_TEST(map_note_store, one_block_files_have_to_be_at_the_same_place) {
    const MapFile a = map(1, castlemist::db::kOneBlockCrc, 100), b = map(1, castlemist::db::kOneBlockCrc, 200);
    CHECK(a.same_bytes(a));
    CHECK(!a.same_bytes(b));
}

CM_TEST(map_note_store, goes_on_where_it_stopped) {
    const Scratch dir;
    std::string error;
    {
        auto s = MapNoteStore::open(dir.file(), error);
        CHECK(s->begin("one", 10, error));
        CHECK(s->add("one", map(7, 1), 1, Bytes{1}, error));
    }
    auto s = MapNoteStore::open(dir.file(), error);
    const auto versions = s->versions(error);
    CHECK_EQ(versions.size(), 1u);
    CHECK(!versions[0].complete);
    CHECK_EQ(s->newest(1, error).size(), 1u);
    CHECK(s->begin("one", 11, error));
    CHECK(s->add("one", map(7, 1), 1, Bytes{4}, error));   // again, in place of the first
    CHECK(s->finish("one", kPlenty, error));
    CHECK(s->note("one", 7, 1, error) == Bytes{4});
}

CM_TEST(map_note_store, the_oldest_go_when_it_is_too_much) {
    const Scratch dir;
    std::string error;
    auto s = MapNoteStore::open(dir.file(), error);
    for (uint32_t v = 1; v <= 6; ++v)
        note(*s, std::to_string(v), v, {{map(7, v), Bytes(100, static_cast<uint8_t>(v))}, {map(8, 5), Bytes(100, 9)}}, 450);
    CHECK(s->bytes() <= 450);
    CHECK(s->note("6", 7, 1, error) == Bytes(100, 6));
    CHECK(s->note("5", 7, 1, error) == Bytes(100, 5));
    CHECK(!s->note("1", 7, 1, error).has_value());
    CHECK(s->note("6", 8, 1, error).has_value());
    // Two of each stay whatever it takes: without them the next update tells nothing.
    CHECK(s->begin("7", 7, error));
    CHECK(s->add("7", map(7, 70), 1, Bytes(100, 7), error));
    CHECK(s->finish("7", 1, error));
    CHECK(s->note("6", 7, 1, error).has_value());
    CHECK(s->note("7", 7, 1, error).has_value());
}

CM_TEST(map_note_store, damaged_or_missing) {
    const Scratch dir;
    std::string error;
    CHECK(MapNoteStore::open_to_read(dir.file(), error) == nullptr);
    CHECK(!fs::exists(dir.file()));   // reading makes none
    std::ofstream(dir.file(), std::ios::binary) << std::string(5000, 'x');
    CHECK(MapNoteStore::open_to_read(dir.file(), error) == nullptr);
    CHECK(!error.empty());
    error.clear();
    auto s = MapNoteStore::open(dir.file(), error);
    CHECK(s != nullptr);
    note(*s, "one", 1, {{map(7, 1), Bytes{1}}});
    s.reset();
    // Cut off in the middle.
    fs::resize_file(dir.file(), fs::file_size(dir.file()) / 2);
    s = MapNoteStore::open(dir.file(), error);
    CHECK(s != nullptr);
    note(*s, "two", 2, {{map(7, 1), Bytes{1}}});
    CHECK(s->note("two", 7, 1, error).has_value());
}
