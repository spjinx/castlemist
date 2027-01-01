/// @file
/// @brief How large a list reads its pictures (castlemist/ui/picture_side.h).

#include "test_framework.h"

#include "castlemist/ui/picture_side.h"

#include <algorithm>
#include <vector>

using namespace castlemist::ui;

CM_TEST(shell_picture_side, a_picture_has_the_pixels_it_is_drawn_on) {
    CHECK_EQ(picture_side(40, 1.0f), 40);
    CHECK_EQ(picture_side(40, 1.25f), 50);
    CHECK_EQ(picture_side(26, 1.5f), 39);
    CHECK_EQ(picture_side(22, 1.75f), 39);   // 38.5
    CHECK_EQ(picture_side(0, 1.5f), 1);      // never nothing
}

CM_TEST(shell_picture_side, one_key_for_a_file_and_a_size) {
    const uint64_t key = sized_key(0xFFFF0001u, 60);
    CHECK_EQ(file_of_key(key), 0xFFFF0001u);
    CHECK_EQ(side_of_key(key), 60);
    CHECK_EQ(side_of_key(sized_key(7, -46)), -46);   // a model's, in Favorites
    CHECK_EQ(file_of_key(sized_key(7, -46)), 7u);
    CHECK(sized_key(7, 40) != sized_key(7, 60));
}

CM_TEST(shell_picture_side, a_picture_is_made_to_fit_and_never_larger) {
    // Thin white lines on black: with lines left out some would be gone and the others as bright as before.
    std::vector<uint8_t> px(64 * 32 * 4, 255);
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 64; ++x) std::fill_n(px.begin() + (y * 64 + x) * 4, 3, x % 4 ? uint8_t{0} : uint8_t{255});
    const auto half = fit_picture(64, 32, px, 16, 40);
    CHECK_EQ(half.w, 16);
    CHECK_EQ(half.h, 8);
    int least = 255, most = 0;
    for (size_t i = 0; i < half.px.size(); i += 4) least = std::min<int>(least, half.px[i]), most = std::max<int>(most, half.px[i]);
    CHECK(least > 40 && most < 200 && most - least <= 2);   // all the same grey

    const auto high = fit_picture(64, 32, px, 200, 16);   // the height is what is short
    CHECK_EQ(high.w, 32);
    CHECK_EQ(high.h, 16);
    const auto small = fit_picture(64, 32, px, 96, 96);
    CHECK_EQ(small.w, 64);
    CHECK(small.px == px);
    CHECK(fit_picture(0, 0, {}, 40, 40).px.empty());
}
