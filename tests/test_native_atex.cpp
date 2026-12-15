#include "test_framework.h"

#include "castlemist/native/gw2_atex.hpp"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace {

using Bytes = std::vector<uint8_t>;

void word(Bytes& bytes, uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8)
        bytes.push_back(static_cast<uint8_t>(value >> shift));
}

Bytes texture(std::string_view format, uint32_t width, uint32_t height, uint32_t flags,
              const Bytes& payload) {
    Bytes bytes{'A', 'T', 'E', 'X'};
    bytes.insert(bytes.end(), format.begin(), format.end());
    word(bytes, height << 16 | width);
    word(bytes, static_cast<uint32_t>(8 + payload.size()));
    word(bytes, flags);
    bytes.insert(bytes.end(), payload.begin(), payload.end());
    return bytes;
}

gw2atex::Texture inflate(const Bytes& bytes) {
    return gw2atex::inflate(bytes.data(), bytes.size());
}

void check_bad_texture(const Bytes& bytes, std::string_view reason) {
    bool rejected = false;
    try {
        inflate(bytes);
    } catch (const std::runtime_error& ex) {
        rejected = ex.what() == reason;
    }
    CHECK(rejected);
}

Bytes dictionary_payload(Bytes token_bytes) {
    Bytes payload(32);
    for (size_t i = 0; i < payload.size(); ++i)
        payload[i] = static_cast<uint8_t>(i);
    payload.insert(payload.end(), token_bytes.begin(), token_bytes.end());
    payload.resize((payload.size() + 3) & ~size_t{3});
    for (size_t i = 0; i < payload.size(); i += 4)
        std::reverse(payload.begin() + i, payload.begin() + i + 4);
    return payload;
}

} // namespace

CM_TEST(atex, dictionary_fill_and_literal) {
    const Bytes payload = dictionary_payload({0x20, 0x80, 80, 81, 82, 83, 84, 85, 86, 87});
    const auto t = inflate(texture("DXT1", 8, 4, 0x200, payload));
    CHECK_EQ(t.levels.size(), size_t{1});
    const Bytes expected{16, 17, 18, 19, 20, 21, 22, 23, 80, 81, 82, 83, 84, 85, 86, 87};
    CHECK_EQ(t.levels[0].data, expected);
}

CM_TEST(atex, dictionary_rejects_truncation_and_bad_runs) {
    check_bad_texture(texture("DXT1", 4, 4, 0x200, Bytes(32)), "ATEX: truncated stream");
    check_bad_texture(texture("DXT1", 4, 4, 0x200, dictionary_payload({0x80})),
                      "ATEX: truncated dictionary literals");
    for (uint8_t invalid : {0x01, 0x40, 0x90})
        check_bad_texture(texture("DXT1", 4, 4, 0x200, dictionary_payload({invalid})),
                          "ATEX: bad dictionary run code");
}

CM_TEST(atex, white_fill_uses_fe_in_first_byte) {
    Bytes payload;
    word(payload, 0xC0000000);  // one block, fill
    const auto t = inflate(texture("DXT1", 4, 4, 0x1, payload));
    CHECK_EQ(t.levels.size(), size_t{1});
    const Bytes expected{0xFE, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    CHECK_EQ(t.levels[0].data, expected);
}

CM_TEST(atex, bc7_color_fill_reconstructs_the_second_half) {
    Bytes payload;
    word(payload, 0xC0); // RGB zero, then one block, fill
    const Bytes first_half{0x40, 2, 3, 4, 5, 6, 7, 8};
    payload.insert(payload.end(), first_half.begin(), first_half.end());
    const auto t = inflate(texture("BC7X", 4, 4, 0x8, payload));
    CHECK_EQ(t.levels.size(), size_t{1});
    // The zero-RGB block has endpoints 1 and 0 and sixteen 2-bit indices of 1.
    const Bytes expected{0x40, 2, 3, 4, 5, 6, 7, 8, 1, 0, 0, 0, 0x55, 0x55, 0x55, 0x55};
    CHECK_EQ(t.levels[0].data, expected);
}

CM_TEST(atex, rejects_truncated_rle_and_block_planes) {
    check_bad_texture(texture("DXT1", 4, 4, 0x1, {0, 0, 0}), "ATEX: truncated stream");
    check_bad_texture(texture("DXT1", 4, 4, 0, Bytes(7)), "ATEX: truncated stream");
    check_bad_texture(texture("DXT5", 4096, 4096, 0x8, Bytes(4)), "ATEX: truncated stream");
}

CM_TEST(atex, missing_mips_report_whether_the_texture_is_damaged) {
    using castlemist::atex::decode;
    using castlemist::atex::parse;
    const Bytes valid = texture("DXT1", 8, 8, 0, Bytes(32));
    auto check_missing = [](const castlemist::atex::Texture& t, int level, const char* reason) {
        try {
            decode(t, level);
        } catch (const std::runtime_error& ex) {
            CHECK_EQ(std::string(ex.what()), std::string(reason));
            return;
        }
        CHECK(false);
    };

    auto parsed = parse(valid.data(), valid.size());
    CHECK(parsed.complete);
    check_missing(parsed, 1, "ATEX: no mip level 1 (1 available)");
    check_missing(parsed, -1, "ATEX: no mip level -1 (1 available)");

    parsed = parse(valid.data(), valid.size() - 1);
    CHECK_FALSE(parsed.complete);
    check_missing(parsed, 0, "ATEX: no mip level 0 (truncated or corrupt mip data, 0 available)");

    Bytes partial = valid;
    word(partial, 16); // a 4x4 level with missing flags and block
    parsed = parse(partial.data(), partial.size());
    CHECK_FALSE(parsed.complete);
    CHECK_EQ(decode(parsed).width, 8);
    check_missing(parsed, 1, "ATEX: no mip level 1 (truncated or corrupt mip data, 1 available)");
}

CM_TEST(atex, rejects_truncated_and_oversized_uncompressed_levels) {
    const Bytes pixels{1, 2, 3, 4};
    const auto t = inflate(texture("30CU", 1, 1, 0, pixels));
    CHECK_EQ(t.levels.size(), size_t{1});
    CHECK_EQ(t.levels[0].data, pixels);
    check_bad_texture(texture("30CU", 1, 1, 0, {1, 2, 3}), "ATEX: truncated stream");
    check_bad_texture(texture("30CU", 65535, 65535, 0, pixels), "ATEX: level exceeds 64 Mi pixels");

    Bytes oversized_section = texture("30CU", 1, 1, 0, pixels);
    oversized_section[15] = 0xFF;
    check_bad_texture(oversized_section, "ATEX: bad section size");
}
