/// @file
/// @brief A mirror picture file made for the tests: six sides, each of one color.

#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

namespace castlemist::test {

/// A DDS file of @p side points a side and @p levels sizes; side f has the color @p rgb[f]. Each smaller size is
/// @p step darker in red than the one before.
inline std::vector<uint8_t> mirror_file(const std::array<std::array<uint8_t, 3>, 6>& rgb, uint32_t side = 64, uint32_t levels = 4, int step = 0) {
    std::vector<uint8_t> b(128, 0);
    const auto put = [&](size_t at, uint32_t v) { std::memcpy(b.data() + at, &v, 4); };
    std::memcpy(b.data(), "DDS ", 4);
    put(4, 124);
    put(12, side);
    put(16, side);
    put(28, levels > 1 ? levels : 0);   // as the game's files with one size
    put(76, 32);
    put(80, 0x41);
    put(88, 32);
    put(92, 0xFF0000);
    put(96, 0xFF00);
    put(100, 0xFF);
    put(104, 0xFF000000);
    put(112, 0xFE00);
    for (const auto& c : rgb)
        for (uint32_t l = 0; l < levels; ++l)
            for (uint32_t i = 0; i < (side >> l) * (side >> l); ++i)
                b.insert(b.end(), {c[2], c[1], static_cast<uint8_t>(c[0] - static_cast<int>(l) * step), 255});
    return b;
}
/// All six sides alike.
inline std::vector<uint8_t> mirror_file(uint8_t r, uint8_t g, uint8_t b) {
    std::array<std::array<uint8_t, 3>, 6> c;
    c.fill({r, g, b});
    return mirror_file(c);
}

} // namespace castlemist::test
