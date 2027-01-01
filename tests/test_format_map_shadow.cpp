/// @file
/// @brief The map shadow reader's bounds and decode (format/map_shadow.h), on
///        synthetic `mpsd` packfiles (docs/research/gw2-map-shadows.md).

#include "test_framework.h"

#include "map_shadow_fixture.h"

#include "castlemist/format/map_shadow.h"
#include "castlemist/native/cmp_compress_method0.hpp"

#include <bit>
#include <cstring>
#include <string>
#include <vector>

namespace {

namespace fmt = castlemist::format;

using namespace map_shadow_fixture;

/// 8 x 8 pixels in four 4 x 4 tiles: flat 0.25, flat 1.0 (clear), and two packed.
std::vector<Tile> four_tiles() {
    std::vector<uint16_t> a(16), b(16);
    for (int i = 0; i < 16; ++i) a[i] = static_cast<uint16_t>(i * 4096);   // 0 .. 61440
    a[5] = 65534;    // the far end of the tile's own range
    a[6] = 65535;    // outside
    a[7] = 100;      // back down: the running sum wraps
    for (int i = 0; i < 16; ++i) b[i] = static_cast<uint16_t>(65533 - i);
    return {flat(0.25f), flat(1.0f), packed(0.5f, 0.75f, a), packed(0.0f, 1.0f, b)};
}

} // namespace

CM_TEST(format_map_shadow, a_good_file_reads_and_decodes_at_both_pointer_sizes) {
    for (size_t ptr : {size_t{4}, size_t{8}}) {
        for (uint16_t version : {uint16_t{0}, uint16_t{1}}) {
            const ShadowBytes f(ptr, version, 8, 8, 4, 4, four_tiles());
            const fmt::MapShadow s = fmt::read_map_shadow(f.bytes.data(), f.bytes.size());
            CHECK(s.ok());
            CHECK_FALSE(s.empty());
            CHECK_EQ(s.version, version);
            CHECK_EQ(s.pointer_size, static_cast<int>(ptr));
            CHECK_EQ(s.width, 8u);
            CHECK_EQ(s.height, 8u);
            CHECK_EQ(s.columns, 2u);
            CHECK_EQ(s.rows, 2u);
            CHECK_EQ(s.tiles.size(), size_t{4});
            CHECK_EQ(s.flat_tiles, size_t{2});
            CHECK_EQ(s.packed_tiles, size_t{2});
            CHECK_EQ(s.world_to_shadow[0], 1.0f);
            CHECK_EQ(s.world_to_shadow[15], 16.0f);
            CHECK_EQ(s.s[0], 100.0f);
            CHECK_EQ(s.u[1], 105.0f);
            CHECK_EQ(s.has_light, version >= 1);
            if (version >= 1) {
                CHECK_EQ(s.eye[0], 200.0f);
                CHECK_EQ(s.dir[0], 203.0f);
                CHECK_EQ(s.up[2], 208.0f);
            }

            const fmt::MapShadowImage im = fmt::decode_map_shadow(f.bytes.data(), f.bytes.size(), s);
            CHECK(im.ok());
            CHECK_EQ(im.width, 8);
            CHECK_EQ(im.height, 8);
            auto at = [&](int x, int y) { return static_cast<size_t>(y) * 8 + x; };
            // Tile 0 (top left): flat 0.25.
            CHECK_EQ(im.kind[at(0, 0)], fmt::kShadowDepth);
            CHECK_EQ(im.depth[at(3, 3)], 0.25f);
            // Tile 1 (top right): flat 1.0 is clear.
            CHECK_EQ(im.kind[at(4, 0)], fmt::kShadowOpen);
            CHECK_EQ(im.kind[at(7, 3)], fmt::kShadowOpen);
            // Tile 2 (bottom left): codes i * 4096 over 0.5 .. 0.75, with the two special codes.
            CHECK_EQ(im.depth[at(0, 4)], 0.5f);
            CHECK_NEAR(im.depth[at(1, 4)], 0.5f + 0.25f * 4096.0f / 65534.0f, 1e-6f);
            CHECK_NEAR(im.depth[at(3, 7)], 0.5f + 0.25f * 61440.0f / 65534.0f, 1e-6f);
            CHECK_EQ(im.kind[at(1, 5)], fmt::kShadowDepth);
            CHECK_EQ(im.depth[at(1, 5)], 0.75f);
            CHECK_EQ(im.kind[at(2, 5)], fmt::kShadowOutside);
            CHECK_EQ(im.kind[at(3, 5)], fmt::kShadowDepth);
            CHECK_NEAR(im.depth[at(3, 5)], 0.5f + 0.25f * 100.0f / 65534.0f, 1e-6f);
            // Tile 3 (bottom right): the top ordinary code.
            CHECK_NEAR(im.depth[at(4, 4)], 65533.0f / 65534.0f, 1e-6f);
            CHECK_EQ(im.counts[fmt::kShadowDepth], size_t{16 + 15 + 16});
            CHECK_EQ(im.counts[fmt::kShadowOpen], size_t{16});
            CHECK_EQ(im.counts[fmt::kShadowOutside], size_t{1});
            CHECK_EQ(im.depth_min, 0.25f);
            CHECK_NEAR(im.depth_max, 65533.0f / 65534.0f, 1e-6f);

            const std::vector<uint8_t> rgba = fmt::map_shadow_rgba(im);
            CHECK_EQ(rgba.size(), size_t{8 * 8 * 4});
            CHECK_EQ(rgba[at(0, 0) * 4], 0);          // the nearest depth is black
            CHECK_EQ(rgba[at(0, 0) * 4 + 3], 255);
            CHECK_EQ(rgba[at(4, 4) * 4], 255);        // the farthest is white
            CHECK_EQ(rgba[at(4, 0) * 4 + 3], 0);      // clear is transparent
            CHECK_EQ(rgba[at(2, 5) * 4 + 3], 0);      // so is outside
        }
    }
}

CM_TEST(format_map_shadow, the_depths_for_drawing_are_the_clients) {
    std::vector<Tile> tiles = four_tiles();
    tiles[1].mode = 0;
    tiles[1].raw = {0, 0, 0, 0};
    const ShadowBytes f(8, 1, 8, 8, 4, 4, tiles);
    const fmt::MapShadow s = fmt::read_map_shadow(f.bytes.data(), f.bytes.size());
    const fmt::MapShadowDepths d = fmt::decode_map_shadow_depths(f.bytes.data(), f.bytes.size(), s);
    CHECK(d.ok());
    CHECK_EQ(d.width, 8u);
    CHECK_EQ(d.height, 8u);
    const auto at = [&](int x, int y) { return static_cast<int>(d.depth[static_cast<size_t>(y) * 8 + x]); };
    CHECK_EQ(at(3, 3), 16384);                                  // flat 0.25
    CHECK_EQ(at(4, 0), 0);                                      // a flat 0.0 stays 0
    CHECK_EQ(at(0, 4), 32768);                                  // code 0: the range's near end, 0.5
    CHECK_EQ(at(1, 5), 49151);                                  // 65534: its far end, 0.75
    CHECK_EQ(at(2, 5), 65535);                                  // 65535: nothing there, the far end of the box
    CHECK_NEAR(at(4, 4), 65533.0 / 65534.0 * 65535.0, 1.0);

    int asked = 0;
    const fmt::MapShadowDepths stopped = fmt::decode_map_shadow_depths(f.bytes.data(), f.bytes.size(), s, [&] { ++asked; return true; });
    CHECK_FALSE(stopped.ok());
    CHECK_EQ(asked, 1);
    CHECK(stopped.depth.empty());
    fmt::MapShadow bad = s;
    bad.columns = 3;
    CHECK_FALSE(fmt::decode_map_shadow_depths(f.bytes.data(), f.bytes.size(), bad).ok());
    bad = s;
    bad.tiles[2].size = 3;   // cut off
    CHECK_FALSE(fmt::decode_map_shadow_depths(f.bytes.data(), f.bytes.size(), bad).ok());
}

CM_TEST(format_map_shadow, a_flat_tile_of_zero_is_a_hole) {
    std::vector<Tile> tiles = four_tiles();
    tiles[1].mode = 0;
    tiles[1].raw = {0, 0, 0, 0};
    const ShadowBytes f(8, 1, 8, 8, 4, 4, tiles);
    const fmt::MapShadow s = fmt::read_map_shadow(f.bytes.data(), f.bytes.size());
    const fmt::MapShadowImage im = fmt::decode_map_shadow(f.bytes.data(), f.bytes.size(), s);
    CHECK(im.ok());
    CHECK_EQ(im.counts[fmt::kShadowNoData], size_t{16});
    CHECK_EQ(im.kind[4], fmt::kShadowNoData);
    CHECK(im.depth_min > 0.0f);                          // it does not stretch the greys
    CHECK_EQ(fmt::map_shadow_rgba(im)[4 * 4 + 3], 0);    // and is see-through
}

CM_TEST(format_map_shadow, a_step_keeps_every_nth_pixel) {
    const ShadowBytes f(8, 1, 8, 8, 4, 4, four_tiles());
    const fmt::MapShadow s = fmt::read_map_shadow(f.bytes.data(), f.bytes.size());
    const fmt::MapShadowImage full = fmt::decode_map_shadow(f.bytes.data(), f.bytes.size(), s);
    const fmt::MapShadowImage half = fmt::decode_map_shadow(f.bytes.data(), f.bytes.size(), s, 2);
    CHECK(half.ok());
    CHECK_EQ(half.step, 2);
    CHECK_EQ(half.width, 4);
    CHECK_EQ(half.height, 4);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) {
            CHECK_EQ(half.depth[static_cast<size_t>(y) * 4 + x], full.depth[static_cast<size_t>(y) * 2 * 8 + x * 2]);
            CHECK_EQ(half.kind[static_cast<size_t>(y) * 4 + x], full.kind[static_cast<size_t>(y) * 2 * 8 + x * 2]);
        }
    CHECK_EQ(fmt::map_shadow_step(s, 64), 1);
    CHECK_EQ(fmt::map_shadow_step(s, 63), 2);
    CHECK_EQ(fmt::map_shadow_step(s, 16), 2);
    CHECK_EQ(fmt::map_shadow_step(s, 15), 4);
}

CM_TEST(format_map_shadow, a_picture_that_is_not_whole_tiles_is_cropped) {
    // 6 x 5 pixels in 4 x 4 tiles: 2 x 2 tiles, the right and bottom ones cut.
    const ShadowBytes f(4, 1, 6, 5, 4, 4, four_tiles());
    const fmt::MapShadow s = fmt::read_map_shadow(f.bytes.data(), f.bytes.size());
    CHECK(s.ok());
    const fmt::MapShadowImage im = fmt::decode_map_shadow(f.bytes.data(), f.bytes.size(), s);
    CHECK(im.ok());
    CHECK_EQ(im.width, 6);
    CHECK_EQ(im.height, 5);
    CHECK_EQ(im.depth.size(), size_t{30});
    CHECK_EQ(im.kind[4], fmt::kShadowOpen);                   // tile 1, first row
    CHECK_EQ(im.depth[static_cast<size_t>(4) * 6], 0.5f);     // tile 2, first pixel
}

CM_TEST(format_map_shadow, a_cut_off_file_gives_a_reason_at_every_length) {
    for (size_t ptr : {size_t{4}, size_t{8}}) {
        const ShadowBytes f(ptr, 1, 8, 8, 4, 4, four_tiles());
        size_t read_errors = 0, decode_errors = 0;
        for (size_t n = 0; n < f.bytes.size(); ++n) {
            // An exact-size copy, so a read past the end is a read past the allocation.
            const std::vector<uint8_t> cut(f.bytes.begin(), f.bytes.begin() + static_cast<std::ptrdiff_t>(n));
            const fmt::MapShadow s = fmt::read_map_shadow(cut.data(), cut.size());
            if (!s.ok()) {
                ++read_errors;
                CHECK(s.tiles.empty());
                CHECK_FALSE(s.error.empty());
                continue;
            }
            const fmt::MapShadowImage im = fmt::decode_map_shadow(cut.data(), cut.size(), s);
            if (!im.ok()) ++decode_errors;
        }
        // The chunk says it is longer than any cut file, so every cut is caught on read.
        CHECK_EQ(read_errors, f.bytes.size());
        CHECK_EQ(decode_errors, size_t{0});
        const std::vector<uint8_t> cut(f.bytes.begin(), f.bytes.end() - 3);
        const fmt::MapShadow s = fmt::read_map_shadow(cut.data(), cut.size());
        CHECK(s.error.find("cut off") != std::string::npos);
    }
}

CM_TEST(format_map_shadow, a_cut_off_tile_inside_a_whole_chunk_is_caught) {
    // The chunk length is right but the last tile claims more bytes than the file has.
    ShadowBytes f(8, 1, 8, 8, 4, 4, four_tiles());
    const size_t rec = f.table() + 3 * (8 + f.ptr);
    f.put(rec + 4, 100000, 4);
    fmt::MapShadow s = fmt::read_map_shadow(f.bytes.data(), f.bytes.size());
    CHECK_FALSE(s.ok());
    CHECK(s.error.find("tile 3 of 4") != std::string::npos);

    // A tile pointer that leaves the file, forwards and backwards.
    ShadowBytes g(8, 1, 8, 8, 4, 4, four_tiles());
    g.put(g.table() + 8, 0x7FFFFFFFFFFFull, 8);
    CHECK_FALSE(fmt::read_map_shadow(g.bytes.data(), g.bytes.size()).ok());
    g.put(g.table() + 8, static_cast<uint64_t>(-100000ll), 8);
    CHECK_FALSE(fmt::read_map_shadow(g.bytes.data(), g.bytes.size()).ok());

    // The tile table pointer leaves the file.
    ShadowBytes h(4, 1, 8, 8, 4, 4, four_tiles());
    h.put(ShadowBytes::root + 20, 0x7FFFFFF0u, 4);
    s = fmt::read_map_shadow(h.bytes.data(), h.bytes.size());
    CHECK_FALSE(s.ok());
    CHECK(s.error.find("tile list") != std::string::npos);
}

CM_TEST(format_map_shadow, a_damaged_packed_tile_gives_a_reason) {
    // The packed tile's stream is cut short: fewer bytes than its pixels need.
    std::vector<Tile> tiles = four_tiles();
    {
        const ShadowBytes whole(8, 1, 8, 8, 4, 4, tiles);
        const fmt::MapShadow ws = fmt::read_map_shadow(whole.bytes.data(), whole.bytes.size());
        const fmt::MapShadowTile& t = ws.tiles[2];
        tiles[2].raw.assign(whole.bytes.begin() + static_cast<std::ptrdiff_t>(t.offset),
                            whole.bytes.begin() + static_cast<std::ptrdiff_t>(t.offset + 8));
    }
    const ShadowBytes f(8, 1, 8, 8, 4, 4, tiles);
    const fmt::MapShadow s = fmt::read_map_shadow(f.bytes.data(), f.bytes.size());
    CHECK(s.ok());
    const fmt::MapShadowImage im = fmt::decode_map_shadow(f.bytes.data(), f.bytes.size(), s);
    CHECK_FALSE(im.ok());
    CHECK(im.error.find("tile 2 of 4") != std::string::npos);
    CHECK(im.depth.empty());
    CHECK(fmt::map_shadow_rgba(im).empty());

    // Noise instead of a stream: an error or a picture, never a crash.
    for (uint32_t seed = 1; seed <= 200; ++seed) {
        std::vector<Tile> noisy = four_tiles();
        uint32_t x = seed * 2654435761u;
        noisy[3].raw.resize(4 + seed % 61);
        for (uint8_t& b : noisy[3].raw) {
            x = x * 1664525u + 1013904223u;
            b = static_cast<uint8_t>(x >> 24);
        }
        noisy[3].raw[3] &= 0x0F;   // keep "Method 0" so the stream is tried, not just refused
        const ShadowBytes n(4, 1, 8, 8, 4, 4, noisy);
        const fmt::MapShadow ns = fmt::read_map_shadow(n.bytes.data(), n.bytes.size());
        CHECK(ns.ok());
        const fmt::MapShadowImage ni = fmt::decode_map_shadow(n.bytes.data(), n.bytes.size(), ns);
        if (ni.ok()) CHECK_EQ(ni.depth.size(), size_t{64});
        else CHECK(ni.error.find("tile 3 of 4") != std::string::npos);
    }
}

CM_TEST(format_map_shadow, an_unknown_tile_mode_is_named) {
    std::vector<Tile> tiles = four_tiles();
    tiles[1].mode = 1;
    tiles[1].raw = {1, 2, 3, 4};
    const ShadowBytes f(4, 1, 8, 8, 4, 4, tiles);
    const fmt::MapShadow s = fmt::read_map_shadow(f.bytes.data(), f.bytes.size());
    CHECK(s.ok());
    const fmt::MapShadowImage im = fmt::decode_map_shadow(f.bytes.data(), f.bytes.size(), s);
    CHECK_FALSE(im.ok());
    CHECK(im.error.find("mode 1") != std::string::npos);
    CHECK(im.error.find("tile 1 of 4") != std::string::npos);
}

CM_TEST(format_map_shadow, a_wrong_version_or_shape_is_refused) {
    ShadowBytes v2(8, 1, 8, 8, 4, 4, four_tiles());
    v2.put(ShadowBytes::chunk + 8, 2, 2);
    fmt::MapShadow s = fmt::read_map_shadow(v2.bytes.data(), v2.bytes.size());
    CHECK_FALSE(s.ok());
    CHECK(s.error.find("version 2") != std::string::npos);

    // Three tiles listed where the size needs four.
    std::vector<Tile> three = four_tiles();
    three.pop_back();
    const ShadowBytes few(4, 1, 8, 8, 4, 4, three);
    s = fmt::read_map_shadow(few.bytes.data(), few.bytes.size());
    CHECK_FALSE(s.ok());
    CHECK(s.error.find("3 tiles") != std::string::npos);

    // A size or tile size no real file has.
    ShadowBytes huge(4, 1, 8, 8, 4, 4, four_tiles());
    huge.put(ShadowBytes::root, 0x40000000u, 4);
    CHECK_FALSE(fmt::read_map_shadow(huge.bytes.data(), huge.bytes.size()).ok());
    ShadowBytes zero_tile(4, 1, 8, 8, 4, 4, four_tiles());
    zero_tile.put(ShadowBytes::root + 8, 0, 4);
    CHECK_FALSE(fmt::read_map_shadow(zero_tile.bytes.data(), zero_tile.bytes.size()).ok());

    // Not a packfile, and a packfile without the chunk.
    const std::vector<uint8_t> text = {'h', 'e', 'l', 'l', 'o', ' ', 'w', 'o', 'r', 'l', 'd', '!', '!'};
    s = fmt::read_map_shadow(text.data(), text.size());
    CHECK(s.error.find("not a PF packfile") != std::string::npos);
    ShadowBytes other(4, 1, 8, 8, 4, 4, four_tiles());
    std::memcpy(other.bytes.data() + ShadowBytes::chunk, "shex", 4);
    s = fmt::read_map_shadow(other.bytes.data(), other.bytes.size());
    CHECK(s.error.find("no shad chunk") != std::string::npos);
}

CM_TEST(format_map_shadow, an_empty_file_says_so) {
    fmt::MapShadow s = fmt::read_map_shadow(nullptr, 0);
    CHECK_FALSE(s.ok());
    CHECK(s.error.find("empty") != std::string::npos);
    const std::vector<uint8_t> none;
    s = fmt::read_map_shadow(none.data(), none.size());
    CHECK(s.error.find("empty") != std::string::npos);

    // A whole packfile with no picture in it reads, and is empty.
    const ShadowBytes no_tiles(8, 1, 0, 0, 64, 64, {});
    s = fmt::read_map_shadow(no_tiles.bytes.data(), no_tiles.bytes.size());
    CHECK(s.ok());
    CHECK(s.empty());
    const fmt::MapShadowImage im = fmt::decode_map_shadow(no_tiles.bytes.data(), no_tiles.bytes.size(), s);
    CHECK_FALSE(im.ok());
    CHECK(im.error.find("no picture") != std::string::npos);
}

CM_TEST(format_map_shadow, the_owner_list_names_the_map) {
    CHECK_EQ(fmt::map_shadow_owner(192445), 192711u);   // Queensdale
    CHECK_EQ(fmt::map_shadow_owner(0), 0u);
    CHECK_EQ(fmt::map_shadow_owner(1), 0u);
    CHECK_EQ(fmt::map_shadow_owner(0xFFFFFFFFu), 0u);
}
