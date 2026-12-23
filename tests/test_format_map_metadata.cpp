// The mMet map list reader (castlemist/format/map_metadata.h). Hand-made files, no archive.

#include "test_framework.h"

#include "castlemist/format/map_metadata.h"

#include <cstring>
#include <string>
#include <utility>

namespace {

namespace fmt = castlemist::format;

/// An mMet packfile: PF header (12), one "Main" v0 chunk whose root is {u32 count, ptr},
/// then the packed 3-byte records.
struct MapFile {
    std::vector<uint8_t> bytes;
    size_t ptr;
    static constexpr size_t kRoot = 28;

    void put(size_t at, uint64_t value, size_t size) {
        for (size_t i = 0; i < size; ++i) bytes.at(at + i) = static_cast<uint8_t>(value >> (i * 8));
    }

    MapFile(size_t pointer_size, const std::vector<std::pair<uint16_t, uint8_t>>& maps) : ptr(pointer_size) {
        const size_t first = kRoot + 4 + ptr;
        bytes.assign(first + maps.size() * 3, 0);
        std::memcpy(bytes.data(), "PF", 2);
        put(2, ptr == 8 ? 5 : 1, 2);
        put(6, 12, 2);
        std::memcpy(bytes.data() + 8, "mMetMain", 8);
        put(16, bytes.size() - 20, 4);   // the bytes after the chunk's name and size
        put(20, 0, 2);                   // version 0
        put(22, 16, 2);                  // the chunk's header size
        put(kRoot, maps.size(), 4);
        put(kRoot + 4, first - (kRoot + 4), ptr);
        for (size_t i = 0; i < maps.size(); ++i) {
            put(first + i * 3, maps[i].first, 2);
            put(first + i * 3 + 2, maps[i].second, 1);
        }
    }
};

const std::vector<std::pair<uint16_t, uint8_t>> kMaps = {{1, 1}, {15, 5}, {38, 9}, {94, 12}, {1625, 4}, {65535, 255}};

} // namespace

CM_TEST(map_metadata, reads_both_pointer_widths) {
    for (size_t ptr : {size_t{4}, size_t{8}}) {
        const MapFile f(ptr, kMaps);
        const fmt::MapMetadata m = fmt::read_map_metadata(f.bytes);
        CHECK(m.ok);
        CHECK(m.error.empty());
        CHECK_EQ(m.maps.size(), kMaps.size());
        for (size_t i = 0; i < kMaps.size() && i < m.maps.size(); ++i) {
            CHECK_EQ(m.maps[i].map_id, kMaps[i].first);
            CHECK_EQ(m.maps[i].type, kMaps[i].second);
        }
    }
}

CM_TEST(map_metadata, an_empty_list_reads) {
    MapFile f(8, {});
    CHECK(fmt::read_map_metadata(f.bytes).ok);
    CHECK(fmt::read_map_metadata(f.bytes).maps.empty());
    // No maps and a null pointer: still an empty list.
    f.put(MapFile::kRoot + 4, 0, 8);
    CHECK(fmt::read_map_metadata(f.bytes).ok);
}

// A file cut at any length never reads past its end: it fails with a message, or (cut
// nowhere) reads whole.
CM_TEST(map_metadata, every_cut_fails_with_a_message) {
    for (size_t ptr : {size_t{4}, size_t{8}}) {
        const MapFile f(ptr, kMaps);
        for (size_t n = 0; n < f.bytes.size(); ++n) {
            // An exact-size copy, so a read past the end is one past the allocation.
            const std::vector<uint8_t> cut(f.bytes.begin(), f.bytes.begin() + static_cast<std::ptrdiff_t>(n));
            const fmt::MapMetadata m = fmt::read_map_metadata(cut);
            CHECK(!m.ok);
            CHECK(!m.error.empty());
            CHECK(m.maps.empty());
        }
    }
}

CM_TEST(map_metadata, bad_counts_and_pointers_fail) {
    auto fails = [](const MapFile& f) {
        const fmt::MapMetadata m = fmt::read_map_metadata(f.bytes);
        return !m.ok && !m.error.empty() && m.maps.empty();
    };
    for (size_t ptr : {size_t{4}, size_t{8}}) {
        MapFile more(ptr, kMaps);   // one map more than the file holds
        more.put(MapFile::kRoot, kMaps.size() + 1, 4);
        CHECK(fails(more));
        MapFile huge(ptr, kMaps);
        huge.put(MapFile::kRoot, 0xFFFFFFFFu, 4);
        CHECK(fails(huge));
        MapFile many(ptr, kMaps);   // more than a 16-bit id can name
        many.put(MapFile::kRoot, fmt::kMaxMapMetadataEntries + 1, 4);
        CHECK(fails(many));
        MapFile null(ptr, kMaps);   // maps, but no pointer to them
        null.put(MapFile::kRoot + 4, 0, ptr);
        CHECK(fails(null));
        MapFile before(ptr, kMaps); // points before the chunk's data
        before.put(MapFile::kRoot + 4, ptr == 8 ? ~uint64_t{0} - 63 : 0xFFFFFFC0u, ptr);
        CHECK(fails(before));
        MapFile after(ptr, kMaps);  // points past the end
        after.put(MapFile::kRoot + 4, 0x7FFFFFF0u, ptr);
        CHECK(fails(after));
        MapFile edge(ptr, kMaps);   // points at the last byte: no room for one record
        edge.put(MapFile::kRoot + 4, edge.bytes.size() - 1 - (MapFile::kRoot + 4), ptr);
        CHECK(fails(edge));
        MapFile chunk(ptr, kMaps);  // the chunk says it is longer than the file
        chunk.put(16, chunk.bytes.size(), 4);
        CHECK(fails(chunk));
        MapFile header(ptr, kMaps); // the chunk's header size passes the chunk
        header.put(22, 0xFFFF, 2);
        CHECK(fails(header));
    }
}

CM_TEST(map_metadata, other_files_are_refused) {
    CHECK(!fmt::read_map_metadata({}).ok);
    CHECK(!fmt::read_map_metadata({'P', 'F'}).ok);
    MapFile other(8, kMaps);
    std::memcpy(other.bytes.data() + 8, "cmaC", 4);
    CHECK_EQ(fmt::read_map_metadata(other.bytes).error, std::string("This is not a map metadata file (mMet)."));
    MapFile no_main(8, kMaps);
    std::memcpy(no_main.bytes.data() + 12, "main", 4);   // the name is case sensitive
    CHECK(!fmt::read_map_metadata(no_main.bytes).ok);
    MapFile newer(8, kMaps);
    newer.put(20, 1, 2);
    CHECK(!fmt::read_map_metadata(newer.bytes).ok);
    CHECK(fmt::read_map_metadata(newer.bytes).error.find("version 1") != std::string::npos);
}

// Only the type numbers checked against the web API have a name; the rest have none.
CM_TEST(map_metadata, type_names) {
    CHECK_EQ(std::string(fmt::map_type_name(5)), std::string("Public"));
    CHECK_EQ(std::string(fmt::map_type_name(4)), std::string("Instance"));
    CHECK_EQ(std::string(fmt::map_type_name(16)), std::string("Public"));
    CHECK_EQ(std::string(fmt::map_type_name(9)), std::string("Center"));
    for (int type : {0, 1, 3, 6, 8, 13, 17, 18, 19})
        CHECK_EQ(std::string(fmt::map_type_name(static_cast<uint8_t>(type))), std::string());
    CHECK_EQ(std::string(fmt::map_type_name(20)), std::string());
    CHECK_EQ(std::string(fmt::map_type_name(255)), std::string());
}
