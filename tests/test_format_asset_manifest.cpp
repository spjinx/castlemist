/// @file
/// @brief The game's load lists (castlemist/format/asset_manifest.h) over hand-made files, whole and damaged.

#include "test_framework.h"

#include "asset_manifest_fixture.h"

#include <random>

using namespace castlemist::format;
namespace mk = cm_test_manifest;
using mk::Pack;

namespace {
const std::vector<mk::Group> kGroups = {{10, 11, 500, 1, "Global"}, {20, 21, 600, 9, "English"}, {30, 30, 0, 0, "MapX"}};
const std::vector<ManifestFile> kFiles = {{1, 1, 100, 0}, {2, 900, 200, 4}, {3, 3, 50, 0}};

// No crash, no more memory than the file has room for, whatever the bytes say.
void survives(const mk::Bytes& bytes) {
    const ManifestDirectory d = read_manifest_directory(bytes);
    const ManifestList l = read_manifest_list(bytes);
    CHECK(d.groups.size() * 20 <= bytes.size());
    CHECK(l.files.capacity() * 16 <= bytes.size());
    CHECK(l.streams.size() * 8 <= bytes.size());
}
} // namespace

CM_TEST(asset_manifest, a_directory_names_its_groups) {
    for (int pointer : {4, 8}) {
        const ManifestDirectory d = read_manifest_directory(mk::directory(211934, kGroups, pointer));
        CHECK(d.status == ManifestRead::Ok);
        CHECK_EQ(d.build, 211934u);
        CHECK_EQ(d.groups.size(), size_t(3));
        CHECK_EQ(d.groups[1].name, std::string("English"));
        CHECK_EQ(d.groups[1].asset_id, 20u);
        CHECK_EQ(d.groups[1].file_id, 21u);
        CHECK_EQ(d.groups[1].size, 600u);
        CHECK(d.groups[1].language());
        CHECK_FALSE(d.groups[0].language());
    }
}

CM_TEST(asset_manifest, a_list_has_its_files_and_both_kinds_of_links) {
    for (int pointer : {4, 8}) {
        // The link 1 > 3 is written both ways, as the game does: once here.
        const ManifestList l = read_manifest_list(mk::list(7, kFiles, {{2, 3}, {1, 3}}, {{1, 3}, {3, 1}}, pointer));
        CHECK(l.status == ManifestRead::Ok);
        CHECK_EQ(l.build, 7u);
        CHECK_EQ(l.record_bytes, uint64_t(350));
        CHECK(l.files == kFiles);
        CHECK(l.streams == (std::vector<ManifestStream>{{1, 3}, {2, 3}, {3, 1}}));
    }
    const ManifestList none = read_manifest_list(mk::list(7, {}));
    CHECK(none.status == ManifestRead::Ok);
    CHECK(none.files.empty());
}

CM_TEST(asset_manifest, other_files_and_newer_versions_are_told_apart) {
    CHECK(read_manifest_directory({}).status == ManifestRead::NotManifest);
    CHECK(read_manifest_list({'P', 'F'}).status == ManifestRead::NotManifest);
    CHECK(read_manifest_list(mk::directory(1, kGroups)).status == ManifestRead::NotManifest);   // a list that is the directory
    CHECK(read_manifest_directory(mk::list(1, kFiles)).status == ManifestRead::NotManifest);
    mk::Bytes newer = mk::list(1, kFiles);
    newer[20] = 7;
    CHECK(read_manifest_list(newer).status == ManifestRead::Newer);
    newer = mk::directory(1, kGroups);
    newer[20] = 2;
    CHECK(read_manifest_directory(newer).status == ManifestRead::Newer);
}

CM_TEST(asset_manifest, a_file_cut_anywhere_does_not_read) {
    for (const mk::Bytes& whole : {mk::directory(1, kGroups), mk::list(1, kFiles, {{1, 3}}, {{2, 3}})})
        for (size_t n = 0; n < whole.size(); ++n) {
            const mk::Bytes cut(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(n));
            CHECK(read_manifest_directory(cut).status != ManifestRead::Ok);
            CHECK(read_manifest_list(cut).status != ManifestRead::Ok);
        }
}

CM_TEST(asset_manifest, wrong_counts_and_pointers_are_damage) {
    const size_t w = 12, fields = Pack::root + 12;
    const mk::Bytes good = mk::list(1, kFiles, {{1, 3}}, {{2, 3}});
    const auto with = [](mk::Bytes b, size_t at, uint64_t v, size_t n) {
        for (size_t i = 0; i < n; ++i) b[at + i] = static_cast<uint8_t>(v >> (8 * i));
        return b;
    };
    for (size_t field = 0; field < 4; ++field) {
        const size_t at = fields + field * w;
        for (uint64_t count : {uint64_t(1000), uint64_t(0x7fffffff), uint64_t(0xffffffff)})
            CHECK(read_manifest_list(with(good, at, count, 4)).status == ManifestRead::Damaged);
        // Past the end, before the file, into the header, at itself, and the widest numbers.
        for (int64_t rel : {int64_t(1) << 20, -int64_t(at) - 100, -int64_t(at), int64_t(0), INT64_MAX, INT64_MIN})
            CHECK(read_manifest_list(with(good, at + 4, static_cast<uint64_t>(rel), 8)).status == ManifestRead::Damaged);
    }
    const mk::Bytes dir = mk::directory(1, kGroups);
    CHECK(read_manifest_directory(with(dir, Pack::root + 4, 0xffffffff, 4)).status == ManifestRead::Damaged);
    const size_t first = Pack::root + 4 + 2 * w;
    CHECK(read_manifest_directory(with(dir, first + 16, 0, 8)).status == ManifestRead::Damaged);   // a name that points at itself
    CHECK(read_manifest_directory(with(dir, dir.size() - 2, 'x', 2)).status == ManifestRead::Damaged);   // a name without an end
    std::vector<mk::Group> longest = {{1, 2, 3, 0, std::string(kManifestMaxName, 'a')}};
    CHECK(read_manifest_directory(mk::directory(1, longest)).status == ManifestRead::Ok);
    longest[0].name += 'a';
    CHECK(read_manifest_directory(mk::directory(1, longest)).status == ManifestRead::Damaged);
    CHECK(read_manifest_directory(mk::directory(1, std::vector<mk::Group>(kManifestMaxGroups + 1, kGroups[0]))).status ==
          ManifestRead::Damaged);
}

CM_TEST(asset_manifest, any_changed_bytes_are_survived) {
    std::mt19937 random(134);
    for (const mk::Bytes& whole : {mk::directory(1, kGroups), mk::list(1, kFiles, {{1, 3}}, {{2, 3}}),
                                   mk::list(1, kFiles, {{1, 3}}, {{2, 3}}, 4)})
        for (int run = 0; run < 4000; ++run) {
            mk::Bytes b = whole;
            for (int k = 0; k < 1 + run % 4; ++k) b[12 + random() % (b.size() - 12)] = static_cast<uint8_t>(random() % 3 ? random() : 0xff);
            survives(b);
        }
}
