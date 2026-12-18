#include "test_framework.h"

#include "castlemist/format/collision_manifest.h"

#include <bit>
#include <cstring>
#include <limits>
#include <string_view>

#include <nlohmann/json.hpp>

namespace {

namespace fmt = castlemist::format;
using Status = fmt::CollisionManifestRead;
using nlohmann::json;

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

struct ManifestBytes {
    std::vector<uint8_t> bytes = std::vector<uint8_t>(160, 0);
    static constexpr size_t root = 28, row = 48, path = 96, model = 85, collision = 91, scales = 144;

    void put(size_t at, uint64_t value, size_t size) {
        for (size_t i = 0; i < size; ++i)
            bytes.at(at + i) = static_cast<uint8_t>(value >> (i * 8));
    }

    explicit ManifestBytes(size_t ptr) {
        std::memcpy(bytes.data(), "PF", 2);
        put(2, ptr == 8 ? 5 : 1, 2);
        put(6, 12, 2);
        std::memcpy(bytes.data() + 8, "cmaCmain", 8);
        put(16, bytes.size() - 20, 4);
        put(20, 1, 2);
        put(22, 16, 2);
        put(root, 1, 4);
        put(root + 4, row - (root + 4), ptr);
        put(row, path - row, ptr);
        put(row + ptr, model - (row + ptr), ptr);
        put(row + 2 * ptr, collision - (row + 2 * ptr), ptr);
        put(row + 3 * ptr, 2, 4);
        put(row + 3 * ptr + 4, scales - (row + 3 * ptr + 4), ptr);
        put(model, 0x101, 2);
        put(model + 2, 0x103, 2);
        put(collision, 0x102, 2);
        put(collision + 2, 0x100, 2);
        const std::u16string_view name = u"Crab_\U0001F980.amdl2";
        for (size_t i = 0; i < name.size(); ++i)
            put(path + i * 2, name[i], 2);
        put(scales, std::bit_cast<uint32_t>(0.5f), 4);
        put(scales + 4, std::bit_cast<uint32_t>(2.0f), 4);
    }
};

} // namespace

CM_TEST(collision_manifest, reads_both_pointer_widths_with_template_aliases) {
    for (size_t ptr : {4u, 8u}) {
        ManifestBytes pf(ptr);
        std::vector<fmt::CollisionManifestEntry> rows;
        CHECK(fmt::read_collision_manifest(pf.bytes, kTemplate, rows) == Status::Ok);
        CHECK_EQ(rows.size(), size_t{1});
        CHECK_EQ(rows[0].asset_path, "Crab_\xf0\x9f\xa6\x80.amdl2");
        CHECK_EQ(rows[0].model_file_id, 195842u);
        CHECK_EQ(rows[0].collision_file_id, 3u);
        CHECK(rows[0].scales == std::vector<float>({0.5f, 2.0f}));
    }

    auto direct = kTemplate;
    direct["fileTypes"]["cmaC"] = direct["fileTypes"]["main"];
    direct["fileTypes"].erase("main");
    std::vector<fmt::CollisionManifestEntry> rows;
    CHECK(fmt::read_collision_manifest(ManifestBytes(8).bytes, direct, rows) == Status::Ok);
}

CM_TEST(collision_manifest, requires_the_chunk_version_and_complete_layout) {
    ManifestBytes pf(8);
    std::vector<fmt::CollisionManifestEntry> rows(1);
    auto wrong = kTemplate;
    wrong["types"]["Row_BBBB"]["fields"][3]["element"] = "dword";
    CHECK(fmt::read_collision_manifest(pf.bytes, wrong, rows) == Status::Unsupported);
    CHECK(rows.empty());
    pf.put(20, 0, 2);
    CHECK(fmt::read_collision_manifest(pf.bytes, kTemplate, rows) == Status::NotManifest);
    pf.put(20, 1, 2);
    pf.bytes[8] = 'x';
    CHECK(fmt::read_collision_manifest(pf.bytes, kTemplate, rows) == Status::NotManifest);
}

CM_TEST(collision_manifest, accepts_null_refs_empty_arrays_and_backwards_pointers) {
    ManifestBytes pf(8);
    pf.put(ManifestBytes::row + 8, 0, 8);  // null model
    pf.put(ManifestBytes::row + 16, static_cast<uint64_t>(-24), 8);
    pf.put(40, 0x100, 2);
    pf.put(42, 0x100, 2);
    pf.put(ManifestBytes::row + 24, 0, 4);
    pf.put(ManifestBytes::row + 28, 0, 8);
    std::vector<fmt::CollisionManifestEntry> rows;
    CHECK(fmt::read_collision_manifest(pf.bytes, kTemplate, rows) == Status::Ok);
    CHECK_EQ(rows.size(), size_t{1});
    CHECK_EQ(rows[0].model_file_id, 0u);
    CHECK_EQ(rows[0].collision_file_id, 1u);
    CHECK(rows[0].scales.empty());

    pf.put(ManifestBytes::root, 0, 4);
    pf.put(ManifestBytes::root + 4, 0, 8);
    CHECK(fmt::read_collision_manifest(pf.bytes, kTemplate, rows) == Status::Ok);
    CHECK(rows.empty());
}

CM_TEST(collision_manifest, rejects_truncated_spans_bad_offsets_and_unterminated_paths) {
    const ManifestBytes good(8);
    std::vector<fmt::CollisionManifestEntry> rows;
    auto malformed = [&](const ManifestBytes& pf) {
        rows.resize(1);
        CHECK(fmt::read_collision_manifest(pf.bytes, kTemplate, rows) == Status::Malformed);
        CHECK(rows.empty());
    };
    auto bad = good;
    bad.bytes.pop_back();
    malformed(bad);
    bad = good;
    bad.put(22, 15, 2);
    malformed(bad);
    bad = good;
    bad.put(28, 0xffffffff, 4);
    malformed(bad);
    bad = good;
    bad.put(32, 0, 8);
    malformed(bad);
    bad = good;
    bad.put(56, std::numeric_limits<uint64_t>::max() / 2 + 1, 8);
    malformed(bad);
    bad = good;
    bad.put(64, 94, 8);  // fileref target has only two bytes left
    malformed(bad);
    bad = good;
    bad.put(72, 5, 4);  // float array extends outside its chunk
    malformed(bad);
    bad = good;
    bad.put(48, 110, 8);
    bad.put(158, 'a', 2);  // UTF-16 path without a terminator
    malformed(bad);
}

CM_TEST(collision_manifest, a_bad_path_drops_only_that_path) {
    std::vector<fmt::CollisionManifestEntry> rows;
    size_t dropped = 99;
    auto read = [&](const ManifestBytes& pf) {
        CHECK(fmt::read_collision_manifest(pf.bytes, kTemplate, rows, &dropped) == Status::Ok);
        CHECK_EQ(rows.size(), size_t{1});
        CHECK_EQ(rows[0].model_file_id, 195842u);
        CHECK_EQ(rows[0].collision_file_id, 3u);
        CHECK(rows[0].scales == std::vector<float>({0.5f, 2.0f}));
    };
    ManifestBytes pf(8);
    read(pf);
    CHECK_EQ(dropped, size_t{0});
    pf.put(ManifestBytes::path, 0xd800, 2);  // unpaired surrogate
    read(pf);
    CHECK(rows[0].asset_path.empty());
    CHECK_EQ(dropped, size_t{1});

    // 1,024 UTF-16 units is the longest path kept.
    for (size_t units : {1024u, 1025u}) {
        ManifestBytes longer(8);
        const size_t at = longer.bytes.size();
        longer.bytes.resize(at + 2 * units + 2, 0);
        longer.put(16, longer.bytes.size() - 20, 4);
        longer.put(ManifestBytes::row, at - ManifestBytes::row, 8);
        for (size_t i = 0; i < units; ++i) longer.put(at + 2 * i, 'a', 2);
        read(longer);
        CHECK_EQ(rows[0].asset_path, units == 1024 ? std::string(1024, 'a') : std::string());
        CHECK_EQ(dropped, size_t{units == 1024 ? 0u : 1u});
    }
}
