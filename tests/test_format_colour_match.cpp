/// @file
/// @brief Colours as the eye sees them (format/colour_match.h): the published CIEDE2000 test pairs, a colour as text,
///        and the main colours of a picture.

#include "test_framework.h"

#include "castlemist/format/colour_match.h"

#include <cmath>
#include <vector>

using namespace castlemist::colour;

// Sharma, Wu and Dalal, "The CIEDE2000 Color-Difference Formula", 2005, table 1.
CM_TEST(colour_match, the_published_differences) {
    struct Pair {
        Lab a, b;
        double apart;
    };
    const Pair pairs[] = {
        {{50, 2.6772, -79.7751}, {50, 0, -82.7485}, 2.0425},
        {{50, 3.1571, -77.2803}, {50, 0, -82.7485}, 2.8615},
        {{50, 0, 0}, {50, -1, 2}, 2.3669},
        {{50, 2.49, -0.001}, {50, -2.49, 0.0009}, 7.1792},
        {{50, 2.49, -0.001}, {50, -2.49, 0.0011}, 7.2195},
        {{50, 2.5, 0}, {73, 25, -18}, 27.1492},
        {{50, 2.5, 0}, {61, -5, 29}, 22.8977},
        {{50, 2.5, 0}, {56, -27, -3}, 31.9030},
        {{50, 2.5, 0}, {58, 24, 15}, 19.4535},
        {{60.2574, -34.0099, 36.2677}, {60.4626, -34.1751, 39.4387}, 1.2644},
        {{63.0109, -31.0961, -5.8663}, {62.8187, -29.7946, -4.0864}, 1.2630},
        {{35.0831, -44.1164, 3.7933}, {35.0232, -40.0716, 1.5901}, 1.8645},
        {{6.7747, -0.2908, -2.4247}, {5.8714, -0.0985, -2.2286}, 0.6377},
        {{2.0776, 0.0795, -1.1350}, {0.9033, -0.0636, -0.5514}, 0.9082},
    };
    for (const Pair& p : pairs) {
        CHECK(std::abs(difference(p.a, p.b) - p.apart) < 0.0001);
        CHECK(std::abs(difference(p.b, p.a) - p.apart) < 0.0001);
    }
}

CM_TEST(colour_match, there_and_back) {
    const Lab white = to_lab({255, 255, 255}), black = to_lab({0, 0, 0}), red = to_lab({255, 0, 0});
    CHECK(std::abs(white.l - 100) < 0.01 && std::abs(white.a) < 0.05 && std::abs(white.b) < 0.05);
    CHECK(std::abs(black.l) < 0.01);
    CHECK(std::abs(red.l - 53.24) < 0.05 && std::abs(red.a - 80.09) < 0.1 && std::abs(red.b - 67.2) < 0.1);
    int off = 0;
    for (int r = 0; r < 256; r += 15)
        for (int g = 0; g < 256; g += 15)
            for (int b = 0; b < 256; b += 15) {
                const Rgb8 c{static_cast<uint8_t>(r), static_cast<uint8_t>(g), static_cast<uint8_t>(b)};
                off += to_rgb(to_lab(c)) != c;
            }
    CHECK_EQ(off, 0);
    // No screen shows this green: a paler one of the same lightness.
    const Lab far{50, -120, 30}, near = to_lab(to_rgb(far));
    CHECK(std::abs(near.l - 50) < 1.5);
    CHECK(near.a < -20 && near.b > 0);
}

CM_TEST(colour_match, a_colour_as_text) {
    CHECK(parse_hex("#A0522D") == (Rgb8{0xA0, 0x52, 0x2D}));
    CHECK(parse_hex(" a0522d ") == (Rgb8{0xA0, 0x52, 0x2D}));
    CHECK(parse_hex("#abc") == (Rgb8{0xAA, 0xBB, 0xCC}));
    for (const char* bad : {"", "#", "#12", "#12345", "#1234567", "#GG0000", "red", "# 123456"}) CHECK_FALSE(parse_hex(bad).has_value());
    CHECK_EQ(to_hex({0xA0, 0x52, 0x2D}), std::string("#A0522D"));
    CHECK_EQ(to_hex({0, 1, 255}), std::string("#0001FF"));
}

CM_TEST(colour_match, the_main_colours_of_a_picture) {
    // Three stripes, one twice as wide, a corner of another colour, and a see-through part that must not count.
    const int w = 100, h = 60;
    std::vector<uint8_t> px;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const Rgb8 c = x < 40 ? Rgb8{30, 60, 160} : x < 60 ? Rgb8{200, 40, 40} : x < 80 ? Rgb8{230, 220, 200} : Rgb8{0, 255, 0};
            px.insert(px.end(), {c[0], c[1], c[2], static_cast<uint8_t>(x < 80 ? 255 : 0)});
        }
    const std::vector<MainColour> all = main_colours(px.data(), w, h, 5);
    CHECK_EQ(all.size(), size_t{3});
    if (all.size() != 3) return;
    CHECK(all[0].rgb == (Rgb8{30, 60, 160}));
    CHECK(all[1].rgb == (Rgb8{200, 40, 40}));
    CHECK(all[2].rgb == (Rgb8{230, 220, 200}));
    CHECK(std::abs(all[0].share - 0.5f) < 0.02f && std::abs(all[1].share - 0.25f) < 0.02f);
    CHECK_EQ(main_colours(px.data(), w, h, 2).size(), size_t{2});
    CHECK(main_colours(nullptr, 0, 0, 5).empty());
    const std::vector<uint8_t> clear(400, 0);
    CHECK(main_colours(clear.data(), 10, 10, 5).empty());
}
