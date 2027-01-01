/// @file
/// @brief Tests for the standalone "DDS " header parser.
///
/// The pitch is the interesting part: `DdsInfo::sys_mem_pitch` is what D3D11
/// wants (bytes per row of *blocks*), which is not what the DDS file's
/// `dwPitchOrLinearSize` holds for a block-compressed texture -- there it is the
/// total size of the top mip. Handing D3D the file's value produces a garbled
/// or crashing upload, so the fixtures below deliberately store a wrong value in
/// that field and check the parser ignores it.

#include "test_framework.h"

#include "castlemist/format/dds.h"

#include <cstring>
#include <dxgiformat.h>
#include <vector>

namespace {

void put32(std::vector<uint8_t>& v, uint32_t x) {
    for (int i = 0; i < 4; ++i) v.push_back(uint8_t(x >> (8 * i)));
}

constexpr uint32_t kDdpfFourCC = 0x4;

/// @brief Build a minimal DDS file.
/// @param fourcc    Pixel-format fourcc ("DXT1", "DXT5", "DX10", ...).
/// @param dx10_fmt  DXGI format for the DX10 extension header (0 = no extension).
std::vector<uint8_t> make_dds(const char* fourcc, uint32_t w, uint32_t h,
                              uint32_t dx10_fmt = 0, size_t payload = 4096) {
    std::vector<uint8_t> f;
    f.insert(f.end(), {'D', 'D', 'S', ' '});
    put32(f, 124);                 // header size
    put32(f, 0x000A1007);          // flags
    put32(f, h);
    put32(f, w);
    put32(f, 0xDEADBEEF);          // dwPitchOrLinearSize: deliberately not the D3D pitch
    put32(f, 0);                   // depth
    put32(f, 1);                   // mip count
    for (int i = 0; i < 11; ++i) put32(f, 0); // reserved1

    put32(f, 32);                  // pixel format size
    put32(f, kDdpfFourCC);
    f.insert(f.end(), fourcc, fourcc + 4);
    for (int i = 0; i < 5; ++i) put32(f, 0); // bit counts / masks

    put32(f, 0x1000);              // caps
    put32(f, 0);                   // caps2
    put32(f, 0);                   // caps3
    put32(f, 0);                   // caps4
    put32(f, 0);                   // reserved2

    if (dx10_fmt) {
        put32(f, dx10_fmt);
        put32(f, 3);               // D3D10_RESOURCE_DIMENSION_TEXTURE2D
        put32(f, 0);               // misc flag
        put32(f, 1);               // array size
        put32(f, 0);               // misc flags 2
    }
    f.resize(f.size() + payload, 0xAB);
    return f;
}

} // namespace

CM_TEST(dds, rejects_non_dds_buffers) {
    std::vector<uint8_t> junk(256, 0);
    CHECK_FALSE(castlemist::dds::parse_dds(junk.data(), junk.size()).has_value());

    std::vector<uint8_t> empty;
    CHECK_FALSE(castlemist::dds::parse_dds(empty.data(), empty.size()).has_value());
    CHECK_FALSE(castlemist::dds::parse_dds(nullptr, 0).has_value());
}

CM_TEST(dds, rejects_a_truncated_header) {
    auto f = make_dds("DXT1", 64, 64);
    f.resize(60);
    CHECK_FALSE(castlemist::dds::parse_dds(f.data(), f.size()).has_value());
}

CM_TEST(dds, parses_dxt1_as_bc1) {
    auto f = make_dds("DXT1", 256, 128);
    auto info = castlemist::dds::parse_dds(f.data(), f.size());
    CHECK(info.has_value());
    CHECK_EQ(info->dxgi_format, uint32_t{DXGI_FORMAT_BC1_UNORM});
    CHECK_EQ(info->width, 256u);
    CHECK_EQ(info->height, 128u);
    CHECK_EQ(info->data_offset, size_t{128}); // 4 magic + 124 header
}

CM_TEST(dds, parses_dxt5_as_bc3) {
    auto f = make_dds("DXT5", 64, 64);
    auto info = castlemist::dds::parse_dds(f.data(), f.size());
    CHECK(info.has_value());
    CHECK_EQ(info->dxgi_format, uint32_t{DXGI_FORMAT_BC3_UNORM});
}

CM_TEST(dds, parses_the_dx10_extension_header) {
    auto f = make_dds("DX10", 32, 32, DXGI_FORMAT_BC7_UNORM);
    auto info = castlemist::dds::parse_dds(f.data(), f.size());
    CHECK(info.has_value());
    CHECK_EQ(info->dxgi_format, uint32_t{DXGI_FORMAT_BC7_UNORM});
    CHECK_EQ(info->data_offset, size_t{148}); // 128 + 20-byte DX10 header
}

// 8 bytes per 4x4 block for BC1: a 256-wide texture is 64 blocks wide = 512 B.
CM_TEST(dds, pitch_is_bytes_per_row_of_blocks_not_the_file_field) {
    auto f = make_dds("DXT1", 256, 128);
    auto info = castlemist::dds::parse_dds(f.data(), f.size());
    CHECK(info.has_value());
    CHECK_EQ(info->sys_mem_pitch, 512u);
    CHECK_NE(info->sys_mem_pitch, 0xDEADBEEFu); // the file's dwPitchOrLinearSize
}

// 16 bytes per block for BC3.
CM_TEST(dds, pitch_accounts_for_the_block_size) {
    auto f = make_dds("DXT5", 256, 128);
    auto info = castlemist::dds::parse_dds(f.data(), f.size());
    CHECK(info.has_value());
    CHECK_EQ(info->sys_mem_pitch, 1024u);
}

// A 1x1 or 2x2 BCn texture still occupies one whole 4x4 block.
CM_TEST(dds, sub_block_sized_textures_round_up_to_one_block) {
    auto f = make_dds("DXT1", 1, 1);
    auto info = castlemist::dds::parse_dds(f.data(), f.size());
    CHECK(info.has_value());
    CHECK_EQ(info->sys_mem_pitch, 8u);
}

CM_TEST(dds, rejects_an_unrecognized_fourcc) {
    auto f = make_dds("XXXX", 64, 64);
    CHECK_FALSE(castlemist::dds::parse_dds(f.data(), f.size()).has_value());
}

namespace {

/// @brief A legacy (no FourCC) uncompressed 32-bit DDS with the given masks
///        and pixel bytes, as GW2's star atlas 187543 is stored
///        (docs/research/gw2-sky.md §8.2: A8R8G8B8, one mip).
std::vector<uint8_t> make_rgb32_dds(uint32_t w, uint32_t h, uint32_t r, uint32_t g, uint32_t b, uint32_t a,
                                    const std::vector<uint8_t>& pixels) {
    std::vector<uint8_t> f;
    f.insert(f.end(), {'D', 'D', 'S', ' '});
    put32(f, 124);
    put32(f, 0x0000100F);          // flags (caps, height, width, pitch, pixelformat)
    put32(f, h);
    put32(f, w);
    put32(f, w * 4);               // pitch
    put32(f, 0);
    put32(f, 1);
    for (int i = 0; i < 11; ++i) put32(f, 0);
    put32(f, 32);
    put32(f, a ? 0x41u : 0x40u);   // DDPF_RGB (| DDPF_ALPHAPIXELS)
    put32(f, 0);                   // no FourCC
    put32(f, 32);
    put32(f, r);
    put32(f, g);
    put32(f, b);
    put32(f, a);
    put32(f, 0x1000);
    for (int i = 0; i < 4; ++i) put32(f, 0);
    f.insert(f.end(), pixels.begin(), pixels.end());
    return f;
}

} // namespace

// A8R8G8B8 stores each texel as bytes B, G, R, A; the decode gives R, G, B, A
// with row 0 the first stored row.
CM_TEST(dds, decodes_a8r8g8b8_to_rgba8) {
    const std::vector<uint8_t> px = {
        10, 20, 30, 40,    50, 60, 70, 80,      // row 0: (B,G,R,A) texels
        90, 100, 110, 120, 130, 140, 150, 160,  // row 1
    };
    auto f = make_rgb32_dds(2, 2, 0x00FF0000u, 0x0000FF00u, 0x000000FFu, 0xFF000000u, px);
    uint32_t w = 0, h = 0;
    std::vector<uint8_t> rgba;
    CHECK(castlemist::dds::decode_rgba8(f.data(), f.size(), w, h, rgba));
    CHECK_EQ(w, 2u);
    CHECK_EQ(h, 2u);
    const std::vector<uint8_t> want = {30, 20, 10, 40, 70, 60, 50, 80, 110, 100, 90, 120, 150, 140, 130, 160};
    CHECK(rgba == want);
}

// A8B8G8R8 is already R, G, B, A in memory; X8R8G8B8 has no alpha (opaque).
CM_TEST(dds, decodes_rgba_order_and_missing_alpha) {
    const std::vector<uint8_t> px = {1, 2, 3, 4};
    auto abgr = make_rgb32_dds(1, 1, 0x000000FFu, 0x0000FF00u, 0x00FF0000u, 0xFF000000u, px);
    uint32_t w = 0, h = 0;
    std::vector<uint8_t> rgba;
    CHECK(castlemist::dds::decode_rgba8(abgr.data(), abgr.size(), w, h, rgba));
    CHECK(rgba == (std::vector<uint8_t>{1, 2, 3, 4}));
    auto xrgb = make_rgb32_dds(1, 1, 0x00FF0000u, 0x0000FF00u, 0x000000FFu, 0, px);
    CHECK(castlemist::dds::decode_rgba8(xrgb.data(), xrgb.size(), w, h, rgba));
    CHECK(rgba == (std::vector<uint8_t>{3, 2, 1, 255}));
}

// Block-compressed or short files are not decoded (BCn has its own GPU path).
CM_TEST(dds, decode_rgba8_rejects_bcn_and_truncated_pixels) {
    uint32_t w = 0, h = 0;
    std::vector<uint8_t> rgba;
    auto bc = make_dds("DXT1", 4, 4);
    CHECK_FALSE(castlemist::dds::decode_rgba8(bc.data(), bc.size(), w, h, rgba));
    auto shortf = make_rgb32_dds(2, 2, 0x00FF0000u, 0x0000FF00u, 0x000000FFu, 0xFF000000u,
                                 std::vector<uint8_t>(12, 0));
    CHECK_FALSE(castlemist::dds::decode_rgba8(shortf.data(), shortf.size(), w, h, rgba));
}

// The three small layouts the archive also holds: one 8-bit channel (503 files), A4R4G4B4 (5) and
// one float a pixel, FourCC 114 (43, such as 3317433), whose own range becomes black to white.
CM_TEST(dds, decode_rgba8_reads_one_channel_16_bit_and_float_files) {
    uint32_t w = 0, h = 0;
    std::vector<uint8_t> rgba;
    auto masks = [](std::vector<uint8_t> f, uint32_t flags, uint32_t bits, uint32_t r, uint32_t a) {
        std::memcpy(&f[80], &flags, 4);
        std::memcpy(&f[88], &bits, 4);
        std::memcpy(&f[92], &r, 4);
        std::memcpy(&f[104], &a, 4);
        return f;
    };
    const auto grey = masks(make_rgb32_dds(2, 1, 0, 0, 0, 0, {7, 200}), 0x20000u, 8, 0xFF, 0);
    CHECK(castlemist::dds::decode_rgba8(grey.data(), grey.size(), w, h, rgba));
    CHECK_EQ(w, 2u);
    CHECK_EQ(h, 1u);
    CHECK(rgba == (std::vector<uint8_t>{7, 7, 7, 255, 200, 200, 200, 255}));
    CHECK_FALSE(castlemist::dds::decode_rgba8(grey.data(), grey.size() - 1, w, h, rgba));

    const auto argb4 = masks(make_rgb32_dds(1, 1, 0, 0, 0, 0, {0x21, 0xF3}), 0x41u, 16, 0x0F00, 0xF000);
    CHECK(castlemist::dds::decode_rgba8(argb4.data(), argb4.size(), w, h, rgba));
    CHECK(rgba == (std::vector<uint8_t>{0x33, 0x22, 0x11, 0xFF}));
    CHECK_FALSE(castlemist::dds::decode_rgba8(argb4.data(), argb4.size() - 1, w, h, rgba));

    const float px[3] = {0.5f, 0.75f, 1.0f};
    auto r32f = make_dds("r\0\0\0", 3, 1, 0, sizeof px);
    std::memcpy(&r32f[128], px, sizeof px);
    CHECK(castlemist::dds::decode_rgba8(r32f.data(), r32f.size(), w, h, rgba));
    CHECK_EQ(w, 3u);
    CHECK(rgba == (std::vector<uint8_t>{0, 0, 0, 255, 128, 128, 128, 255, 255, 255, 255, 255}));
    CHECK_FALSE(castlemist::dds::decode_rgba8(r32f.data(), r32f.size() - 1, w, h, rgba));
}

// ---------------------------------------------------------------------------
// parse_texture_2d / rgba8_mip: the stored mip chain. The cases follow upstream
// castlemist 3f7674e's gw2bgfx selftest (Ridwan Hidayatullah, MIT).
// ---------------------------------------------------------------------------

namespace {

void put_at(std::vector<uint8_t>& v, size_t offset, uint32_t x) {
    for (size_t i = 0; i < 4; ++i) v[offset + i] = uint8_t(x >> (8 * i));
}

/// A 2x2 A8R8G8B8 DDS with two mips and a padded top level: 12-byte rows
/// (two texels + four bytes of padding), then the 1x1 level.
std::vector<uint8_t> make_padded_bgra_chain() {
    std::vector<uint8_t> b(128 + 24 + 4, 0);
    put_at(b, 0, 0x20534444);   // "DDS "
    put_at(b, 4, 124);
    put_at(b, 8, 0x8);          // DDSD_PITCH
    put_at(b, 12, 2);           // height
    put_at(b, 16, 2);           // width
    put_at(b, 20, 12);          // pitch
    put_at(b, 28, 2);           // mips
    put_at(b, 76, 32);
    put_at(b, 80, 0x41);        // DDPF_RGB | DDPF_ALPHAPIXELS
    put_at(b, 88, 32);
    put_at(b, 92, 0x00FF0000u);
    put_at(b, 96, 0x0000FF00u);
    put_at(b, 100, 0x000000FFu);
    put_at(b, 104, 0xFF000000u);
    put_at(b, 128, 0x3FFF0000u); // red, alpha 63
    put_at(b, 132, 0x800000FFu); // blue, alpha 128
    put_at(b, 140, 0xFF00FF00u); // green on the next row
    put_at(b, 152, 0x120000FFu); // blue in mip 1, alpha 18
    return b;
}

} // namespace

CM_TEST(dds, texture_2d_reads_a_padded_bgra_mip_chain) {
    const auto b = make_padded_bgra_chain();
    const auto t = castlemist::dds::parse_texture_2d(b.data(), b.size());
    CHECK(t.has_value());
    if (!t) return;
    CHECK_EQ(t->mips.size(), size_t{2});
    CHECK_FALSE(t->block_compressed);
    CHECK_FALSE(t->force_opaque);
    CHECK(castlemist::dds::rgba8_mip(b.data(), b.size(), *t, 0) ==
          (std::vector<uint8_t>{255, 0, 0, 63, 0, 0, 255, 128, 0, 255, 0, 255, 0, 0, 0, 0}));
    // The lower mip starts after the PADDED top-level rows.
    CHECK(castlemist::dds::rgba8_mip(b.data(), b.size(), *t, 1) == (std::vector<uint8_t>{0, 0, 255, 18}));
    CHECK(castlemist::dds::rgba8_mip(b.data(), b.size(), *t, 2).empty());
}

// X8R8G8B8: DDPF_RGB without DDPF_ALPHAPIXELS. The alpha mask and the fourth
// bytes are left set; the flag alone says there is no alpha, so it samples opaque.
CM_TEST(dds, texture_2d_x8_without_the_alpha_flag_is_opaque) {
    auto b = make_padded_bgra_chain();
    put_at(b, 80, 0x40);
    const auto t = castlemist::dds::parse_texture_2d(b.data(), b.size());
    CHECK(t.has_value());
    if (!t) return;
    CHECK(t->force_opaque);
    CHECK_EQ(t->pixel_flags, 0x40u);
    const auto m0 = castlemist::dds::rgba8_mip(b.data(), b.size(), *t, 0);
    CHECK(m0 == (std::vector<uint8_t>{255, 0, 0, 255, 0, 0, 255, 255, 0, 255, 0, 255, 0, 0, 0, 255}));
    // Named: CHECK_EQ binds a reference, which would outlive a temporary vector.
    const auto m1 = castlemist::dds::rgba8_mip(b.data(), b.size(), *t, 1);
    CHECK_EQ(m1.size(), size_t{4});
    if (m1.size() != 4) return;
    CHECK_EQ(m1[3], uint8_t{255});

    // decode_rgba8 (top mip, packed rows) follows the same rule.
    const std::vector<uint8_t> px = {1, 2, 3, 4};
    auto x = make_rgb32_dds(1, 1, 0x00FF0000u, 0x0000FF00u, 0x000000FFu, 0xFF000000u, px);
    put_at(x, 80, 0x40);
    uint32_t w = 0, h = 0;
    std::vector<uint8_t> rgba;
    CHECK(castlemist::dds::decode_rgba8(x.data(), x.size(), w, h, rgba));
    CHECK(rgba == (std::vector<uint8_t>{3, 2, 1, 255}));
}

CM_TEST(dds, texture_2d_rejects_a_truncated_chain_and_a_short_pitch) {
    auto b = make_padded_bgra_chain();
    CHECK_FALSE(castlemist::dds::parse_texture_2d(b.data(), b.size() - 1).has_value());
    put_at(b, 20, 4);   // pitch below one row of two texels
    CHECK_FALSE(castlemist::dds::parse_texture_2d(b.data(), b.size()).has_value());
}

// BC1 below 4x4 still takes whole blocks per level: 4x4 then 2x2, 8 bytes each.
CM_TEST(dds, texture_2d_bc1_mips_use_whole_blocks) {
    auto b = make_padded_bgra_chain();
    put_at(b, 8, 0x80000);      // DDSD_LINEARSIZE
    put_at(b, 12, 4);
    put_at(b, 16, 4);
    put_at(b, 20, 8);
    put_at(b, 80, 0x4);         // DDPF_FOURCC
    put_at(b, 84, 0x31545844);  // "DXT1"
    b.resize(128 + 16);
    const auto t = castlemist::dds::parse_texture_2d(b.data(), b.size());
    CHECK(t.has_value());
    if (!t) return;
    CHECK(t->block_compressed);
    CHECK_EQ(t->mips.size(), size_t{2});
    CHECK_EQ(t->mips[0].row_pitch, size_t{8});
    CHECK_EQ(t->mips[1].offset, size_t{136});
    CHECK_EQ(t->mips[1].row_pitch, size_t{8});
    CHECK(castlemist::dds::rgba8_mip(b.data(), b.size(), *t, 0).empty());
}

// A cube map is not a 2D texture: left to bgfx's own loader.
CM_TEST(dds, texture_2d_rejects_a_cube_map) {
    auto b = make_padded_bgra_chain();
    put_at(b, 112, 0x0000FE00u);  // caps2: CUBEMAP | all faces
    CHECK_FALSE(castlemist::dds::parse_texture_2d(b.data(), b.size()).has_value());
}

// A cubemap as Direct3D takes it: each face with its whole chain, then the next face.
CM_TEST(dds, cube_reads_six_faces_of_mips) {
    const auto cube = [](size_t payload) {
        auto b = make_dds("DXT1", 8, 8, 0, payload);
        put_at(b, 28, 3u);            // 8, 4 and 2 texels: 32, 8 and 8 bytes
        put_at(b, 112, 0x0000FE00u);  // caps2: CUBEMAP | all faces
        return b;
    };
    auto b = cube(6 * 48);
    const auto c = castlemist::dds::parse_cube(b.data(), b.size());
    CHECK(c.has_value());
    if (!c) return;
    CHECK_EQ(c->dxgi_format, uint32_t(DXGI_FORMAT_BC1_UNORM));
    CHECK(c->size == 8 && c->mip_count == 3 && c->levels.size() == 18);
    CHECK(c->levels[0].offset == 128 && c->levels[0].row_pitch == 16);
    CHECK(c->levels[2].offset == 128 + 40 && c->levels[2].width == 2 && c->levels[2].row_pitch == 8);
    CHECK_EQ(c->levels[3].offset, size_t(128 + 48));
    const auto refused = [](const std::vector<uint8_t>& d) { return !castlemist::dds::parse_cube(d.data(), d.size()); };
    CHECK(refused(cube(6 * 48 - 1)));    // too short for its last level
    put_at(b, 112, 0x00000600u);         // one face only
    CHECK(refused(b));
    put_at(b, 112, 0u);                  // flat
    CHECK(refused(b));
    b = cube(6 * 48);
    put_at(b, 28, 5u);                   // more levels than 8 texels have
    CHECK(refused(b));
}
