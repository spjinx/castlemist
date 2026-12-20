/// @file
/// @brief Tests for the top-mip span check the classic texture upload makes
///        (castlemist/render/texture_span.h).

#include "test_framework.h"

#include "castlemist/render/texture_span.h"

using namespace castlemist::gfx;

namespace {
constexpr uint32_t kRGBA8 = 28;
constexpr uint32_t kBC1 = 71;
constexpr uint32_t kBC7 = 98;
constexpr uint32_t kBC6H = 95;
constexpr uint32_t kRGBA16F = 10;
} // namespace

CM_TEST(texture_span, uncompressed_rows_need_the_pitch_times_rows) {
    // 3 x 2 RGBA8, tight: 12 bytes a row.
    CHECK(texture_span_fits(kRGBA8, 3, 2, 12, 24));
    CHECK(!texture_span_fits(kRGBA8, 3, 2, 12, 23));
    // A padded pitch: the last row needs only its own pixels.
    CHECK(texture_span_fits(kRGBA8, 3, 2, 16, 16 + 12));
    CHECK(!texture_span_fits(kRGBA8, 3, 2, 16, 16 + 11));
    // A pitch shorter than a row.
    CHECK(!texture_span_fits(kRGBA8, 3, 2, 8, 1000));
    CHECK(texture_span_fits(kRGBA16F, 2, 2, 16, 32));
    CHECK(!texture_span_fits(kRGBA16F, 2, 2, 16, 31));
}

CM_TEST(texture_span, block_formats_count_rows_of_blocks) {
    // 5 x 5 BC1: 2 x 2 blocks of 8 bytes.
    CHECK_EQ(texture_row_bytes(kBC1, 5), uint64_t(16));
    CHECK(texture_span_fits(kBC1, 5, 5, 16, 32));
    CHECK(!texture_span_fits(kBC1, 5, 5, 16, 31));
    // BC7 and BC6H blocks are 16 bytes.
    CHECK(texture_span_fits(kBC7, 4, 4, 16, 16));
    CHECK(!texture_span_fits(kBC7, 8, 4, 16, 1000));  // pitch below two blocks
    CHECK(texture_span_fits(kBC6H, 1, 1, 16, 16));
    CHECK(!texture_span_fits(kBC6H, 1, 1, 16, 15));
}

CM_TEST(texture_span, a_short_dds_payload_is_refused) {
    // A 4096 x 4096 BC1 header over a 64 KiB payload.
    CHECK(!texture_span_fits(kBC1, 4096, 4096, 8192, 65536));
    // Huge sizes do not wrap around.
    CHECK(!texture_span_fits(kRGBA8, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 4096));
}

CM_TEST(texture_span, unknown_formats_and_empty_sizes_are_refused) {
    CHECK_EQ(texture_layout(0).unit_bytes, uint32_t(0));
    CHECK(!texture_span_fits(0, 4, 4, 16, 1 << 20));
    CHECK(!texture_span_fits(kRGBA8, 0, 4, 16, 1 << 20));
    CHECK(!texture_span_fits(kRGBA8, 4, 0, 16, 1 << 20));
}
