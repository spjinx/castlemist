// The map shadow reader (castlemist/format/map_shadow.h) over the real archive:
// three files of different shapes, the entry extractor's picture, and every mpsd
// file of the archive (docs/research/gw2-map-shadows.md).

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/core/packfile.h"
#include "castlemist/db/index_db.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/format/map_shadow.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <string>

namespace db = castlemist::db;
namespace fmt = castlemist::format;
namespace fixture = castlemist::test::gw2;

namespace {

double ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

/// The shadow fileId a map's `shex` chunk names, or 0.
uint32_t shex_shadow(const std::vector<uint8_t>& map_bytes) {
    castlemist::core::PackfileReader r;
    size_t root = 0;
    if (!castlemist::core::open_chunk(map_bytes, "shex", r, root)) return 0;
    return r.fileref(root);
}

} // namespace

CM_TEST(map_shadow_dat, three_files_of_different_shapes_decode) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat");
    const char* dat_path = std::getenv("GW2_TEST_DAT");
    if (!dat_path || !std::filesystem::exists(dat_path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    Gw2Dat dat;
    load_dat_file(dat, dat_path);

    struct Want {
        uint32_t shadow, map, width, height;
        const char* what;
    };
    // Queensdale (a full-size outdoor map), a small instance and the largest picture.
    for (const Want& w : {Want{192445, 192711, 2304, 2240, "Queensdale"}, Want{197561, 197562, 448, 384, "small"},
                          Want{2414076, 2414140, 8192, 5760, "largest"}}) {
        const uint32_t row = FIXTURE_ROW(dat, w.shadow, "mpsd");
        const std::vector<uint8_t> bytes = fixture::row_bytes(dat, row);
        const fmt::MapShadow s = fmt::read_map_shadow(bytes.data(), bytes.size());
        if (!s.ok()) castlemist::test::fail(__FILE__, __LINE__, std::string(w.what) + ": " + s.error);
        CHECK_EQ(s.version, 1);
        CHECK_EQ(s.width, w.width);
        CHECK_EQ(s.height, w.height);
        CHECK_EQ(s.tile_width, 64u);
        CHECK_EQ(s.tile_height, 64u);
        CHECK_EQ(s.tiles.size(), static_cast<size_t>(w.width / 64) * (w.height / 64));
        CHECK_EQ(s.flat_tiles + s.packed_tiles, s.tiles.size());
        CHECK(s.has_light);
        // The sun's direction is a unit vector that points down (+z) and never along y.
        CHECK_NEAR(std::sqrt(s.dir[0] * s.dir[0] + s.dir[1] * s.dir[1] + s.dir[2] * s.dir[2]), 1.0f, 1e-3f);
        CHECK(s.dir[2] > 0.0f);
        CHECK_EQ(s.dir[1], 0.0f);
        CHECK_EQ(fmt::map_shadow_owner(w.shadow), w.map);

        const auto t0 = std::chrono::steady_clock::now();
        const fmt::MapShadowImage im = fmt::decode_map_shadow(bytes.data(), bytes.size(), s);
        const double took = ms_since(t0);
        if (!im.ok()) castlemist::test::fail(__FILE__, __LINE__, std::string(w.what) + ": " + im.error);
        CHECK_EQ(im.width, static_cast<int>(w.width));
        CHECK_EQ(im.height, static_cast<int>(w.height));
        CHECK(im.counts[fmt::kShadowDepth] > 0);
        CHECK(im.depth_min >= 0.0f);
        CHECK(im.depth_max <= 1.0f);
        CHECK(im.depth_min < im.depth_max);
        std::printf("\n  %s %u: %u x %u, %zu tiles (%zu flat), depth %.4f..%.4f, depth/clear/outside %.1f/%.1f/%.1f %%, "
                    "decode %.0f ms",
                    w.what, w.shadow, s.width, s.height, s.tiles.size(), s.flat_tiles, im.depth_min, im.depth_max,
                    100.0 * im.counts[0] / im.depth.size(), 100.0 * im.counts[1] / im.depth.size(),
                    100.0 * im.counts[2] / im.depth.size(), took);

        // The map's own shex chunk names this file.
        const uint32_t map_row = FIXTURE_ROW(dat, w.map, "mapc");
        CHECK_EQ(shex_shadow(fixture::row_bytes(dat, map_row)), w.shadow);
    }
    std::printf("\n");
}

CM_TEST(map_shadow_dat, queensdale_depth_matches_the_proven_values) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat");
    const char* dat_path = std::getenv("GW2_TEST_DAT");
    if (!dat_path || !std::filesystem::exists(dat_path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    Gw2Dat dat;
    load_dat_file(dat, dat_path);
    const std::vector<uint8_t> bytes = fixture::row_bytes(dat, FIXTURE_ROW(dat, 192445, "mpsd"));
    const fmt::MapShadow s = fmt::read_map_shadow(bytes.data(), bytes.size());
    CHECK(s.ok());
    CHECK_EQ(s.flat_tiles, size_t{442});
    // worldToShadow is the sun's box: u = right / half width, v = y / half height, depth along dir.
    CHECK_NEAR(s.world_to_shadow[0], 1.61616e-5f, 1e-9f);
    CHECK_NEAR(s.world_to_shadow[5], 2.83062e-5f, 1e-9f);
    CHECK_NEAR(s.world_to_shadow[14], 0.5f, 1e-6f);
    CHECK_NEAR(s.dir[0], 0.809017f, 1e-5f);
    CHECK_NEAR(s.dir[2], 0.587785f, 1e-5f);
    const fmt::MapShadowImage im = fmt::decode_map_shadow(bytes.data(), bytes.size(), s);
    CHECK(im.ok());
    CHECK_NEAR(im.depth_min, 0.0671135f, 1e-6f);
    // 34.4 % of the picture is flat 1.0 tiles and 4.5 % code 65535; code 65534 (22.7 %) is a depth.
    CHECK_NEAR(100.0 * im.counts[fmt::kShadowOutside] / im.depth.size(), 4.53, 0.01);
    CHECK_NEAR(100.0 * im.counts[fmt::kShadowDepth] / im.depth.size(), 61.11, 0.01);

    // The same file through the entry extractor: a picture, with its map in the label.
    const uint32_t row = FIXTURE_ROW(dat, 192445, "mpsd");
    const ExtractedEntry e = extract_entry(dat, row);
    CHECK(e.kind == PreviewKind::Image);
    CHECK(e.is_image);
    CHECK_EQ(e.preview_width, 2304u);
    CHECK_EQ(e.preview_height, 2240u);
    CHECK_EQ(e.preview_dxgi_format, 28u);
    CHECK_EQ(e.preview_pixels.size(), size_t{2304} * 2240 * 4);
    CHECK(e.preview_format_label.find("Map shadow") != std::string::npos);
    CHECK(e.preview_format_label.find("map file 192711") != std::string::npos);
    CHECK(e.preview_note.find(L"Belongs to map file 192711") != std::wstring::npos);
}

CM_TEST(map_shadow_dat, the_callers_file_ids_save_opening_the_archive_again) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat");
    const char* dat_path = std::getenv("GW2_TEST_DAT");
    if (!dat_path || !std::filesystem::exists(dat_path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    Gw2Dat dat;
    load_dat_file(dat, dat_path);
    // A small shadow, so the time is the archive's and not the picture's.
    const uint32_t row = FIXTURE_ROW(dat, 197561, "mpsd");
    const std::vector<uint32_t> ids = get_by_file_id(dat, row + 1);
    // As the browser's worker calls it: the path, a copy of the row, and the ids.
    auto t0 = std::chrono::steady_clock::now();
    const std::optional<ExtractedEntry> with =
        extract_entry_indexed(dat.file_info.file_path, dat.mft_data_list[row], row, {}, &ids);
    const double with_ms = ms_since(t0);
    // Without the ids the archive is opened to look them up, as before.
    t0 = std::chrono::steady_clock::now();
    const ExtractedEntry without = extract_entry_indexed(dat.file_info.file_path, dat.mft_data_list[row], row);
    const double without_ms = ms_since(t0);
    std::printf("\n  small shadow 197561: %.0f ms with the caller's file ids, %.0f ms without\n", with_ms, without_ms);
    CHECK(with.has_value());
    CHECK(with->kind == PreviewKind::Image);
    CHECK(with->preview_format_label.find("map file 197562") != std::string::npos);
    CHECK_EQ(with->preview_format_label, without.preview_format_label);
    CHECK(with->preview_note == without.preview_note);
    CHECK(with->preview_pixels == without.preview_pixels);
}

CM_TEST(map_shadow_dat, the_largest_file_opens_scaled_down) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat");
    const char* dat_path = std::getenv("GW2_TEST_DAT");
    if (!dat_path || !std::filesystem::exists(dat_path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    Gw2Dat dat;
    load_dat_file(dat, dat_path);
    const uint32_t row = FIXTURE_ROW(dat, 2414076, "mpsd");
    const auto t0 = std::chrono::steady_clock::now();
    const ExtractedEntry e = extract_entry(dat, row);
    std::printf("\n  largest file (8192 x 5760, %zu bytes): opened in %.0f ms\n", e.decompressed.size(), ms_since(t0));
    CHECK(e.kind == PreviewKind::Image);
    CHECK_EQ(e.preview_width, 4096u);
    CHECK_EQ(e.preview_height, 2880u);
    CHECK(e.preview_format_label.find("1/2 size") != std::string::npos);
}

CM_TEST(map_shadow_dat, every_mpsd_file_reads_and_decodes) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat and an index");
    const char* dat_path = std::getenv("GW2_TEST_DAT");
    const char* index_path = std::getenv("GW2_TEST_INDEX_DB");
    if (!dat_path || !std::filesystem::exists(dat_path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    if (!index_path || !std::filesystem::exists(index_path)) SKIP_NO_DATA("set GW2_TEST_INDEX_DB");

    Gw2Dat dat;
    load_dat_file(dat, dat_path);
    struct CloseIndex {
        ~CloseIndex() {
            db::close();
            db::bind_archive({});
        }
    } close;
    std::string error;
    if (!db::open(std::filesystem::path(index_path).wstring(), error)) castlemist::test::fail(__FILE__, __LINE__, error);
    db::bind_archive(db::archive_identity_of(dat).to_string());
    CHECK(db::usable_for_archive());

    size_t files = 0, failed = 0, tiles = 0, flat = 0, owned = 0, scaled = 0;
    uint64_t pixels = 0;
    std::map<uint16_t, size_t> versions;
    std::map<int, size_t> pointer_sizes;
    uint32_t max_w = 0, max_h = 0;
    size_t holes = 0;
    double slowest = 0;
    const auto t0 = std::chrono::steady_clock::now();
    for (uint32_t base : db::packfiles_with_chunk("shad", 1)) {
        uint32_t row = 0;
        CHECK(mft_row_of_base_id(dat, base, row));
        const std::vector<uint8_t> bytes = fixture::row_bytes(dat, row);
        ++files;
        const fmt::MapShadow s = fmt::read_map_shadow(bytes.data(), bytes.size());
        if (!s.ok()) {
            ++failed;
            std::printf("\n  base %u: %s", base, s.error.c_str());
            continue;
        }
        const int step = fmt::map_shadow_step(s, size_t{4096} * 4096);
        const auto t1 = std::chrono::steady_clock::now();
        const fmt::MapShadowImage im = fmt::decode_map_shadow(bytes.data(), bytes.size(), s, step);
        slowest = std::max(slowest, ms_since(t1));
        if (!im.ok()) {
            ++failed;
            std::printf("\n  base %u: %s", base, im.error.c_str());
            continue;
        }
        ++versions[s.version];
        ++pointer_sizes[s.pointer_size];
        tiles += s.tiles.size();
        flat += s.flat_tiles;
        pixels += static_cast<uint64_t>(s.width) * s.height;
        if (static_cast<uint64_t>(s.width) * s.height > static_cast<uint64_t>(max_w) * max_h) {
            max_w = s.width;
            max_h = s.height;
        }
        if (im.counts[fmt::kShadowNoData]) {
            ++holes;
            // The real depths start far from 0, so the holes are not part of them.
            CHECK(im.depth_min > 0.1f);
            std::printf("\n  base %u: %.1f %% without data, depth from %.3f", base, 100.0 * im.counts[fmt::kShadowNoData] / im.kind.size(),
                        im.depth_min);
        }
        if (step > 1) ++scaled;
        CHECK_EQ(s.tile_width, 64u);
        CHECK_EQ(s.tile_height, 64u);
        CHECK_EQ(s.width % 64, 0u);
        CHECK_EQ(s.height % 64, 0u);
        CHECK_EQ(s.flat_tiles + s.packed_tiles, s.tiles.size());
        CHECK(im.counts[fmt::kShadowDepth] > 0);
        for (uint32_t file_id : get_by_file_id(dat, base))
            if (fmt::map_shadow_owner(file_id)) {
                ++owned;
                break;
            }
    }
    std::printf("\n  %zu mpsd files, %zu failed; %zu tiles (%zu flat), %.0f megapixels; largest picture %u x %u; "
                "%zu shown scaled down; %zu with a known map; slowest decode %.0f ms, all in %.0f s\n",
                files, failed, tiles, flat, pixels / 1e6, max_w, max_h, scaled, owned, slowest, ms_since(t0) / 1000.0);
    for (const auto& [v, n] : versions) std::printf("  shad v%u: %zu\n", v, n);
    for (const auto& [p, n] : pointer_sizes) std::printf("  %d-byte pointers: %zu\n", p, n);
    CHECK(files >= 281);
    CHECK_EQ(failed, size_t{0});
    CHECK(holes >= 5);
    // The owner list is from one game build: most files must be in it, a later build may add some.
    CHECK(owned >= 250);
}
