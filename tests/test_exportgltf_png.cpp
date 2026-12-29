/// @file
/// @brief Tests for the exports' PNG work (png_cache.h): the encoder writes stb_image_write's
///        bytes, a picture is encoded once, and parallel_for runs every item within its limits.

#include "test_framework.h"

#include "castlemist/exportgltf/png_cache.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <random>
#include <stdexcept>
#include <vector>

#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

using namespace castlemist::exportgltf;

namespace {

std::vector<uint8_t> stb_png(int w, int h, int c, const std::vector<uint8_t>& px) {
    int len = 0;
    unsigned char* p = stbi_write_png_to_mem(px.data(), w * c, w, h, c, &len);
    std::vector<uint8_t> out(p, p + len);
    STBIW_FREE(p);
    return out;
}

/// Pictures of every kind the filters and the match search treat apart.
std::vector<uint8_t> picture(int kind, int w, int h, int c, std::mt19937& rng) {
    std::vector<uint8_t> px(static_cast<size_t>(w) * static_cast<size_t>(h) * static_cast<size_t>(c));
    for (size_t i = 0; i < px.size(); ++i) {
        const size_t x = i / static_cast<size_t>(c) % static_cast<size_t>(w), y = i / static_cast<size_t>(c * w);
        switch (kind) {
            case 0: px[i] = 77; break;                                             // flat
            case 1: px[i] = static_cast<uint8_t>(rng()); break;                    // noise
            case 2: px[i] = static_cast<uint8_t>(x * 3 + y * 5); break;            // gradient
            case 3: px[i] = static_cast<uint8_t>((x / 8 + y / 8) % 2 * 200); break;  // blocks
            case 4: px[i] = static_cast<uint8_t>(rng() % 3 ? 10 : rng() % 7); break;  // short runs
            default: px[i] = i >= 7 && rng() % 9 ? px[i - 7] : static_cast<uint8_t>(rng());  // long matches
        }
    }
    return px;
}

}  // namespace

CM_TEST(png, encoder_writes_the_bytes_of_stb) {
    std::mt19937 rng(100);
    const int sizes[][2] = {{1, 1}, {2, 3}, {1, 40}, {40, 1}, {17, 9}, {64, 64}, {257, 33}, {200, 260}};
    int differ = 0;
    for (const auto& [w, h] : sizes)
        for (int c = 1; c <= 4; ++c)
            for (int kind = 0; kind <= 5; ++kind) {
                const std::vector<uint8_t> px = picture(kind, w, h, c, rng);
                if (encode_png_bytes(w, h, c, px.data()) != stb_png(w, h, c, px)) ++differ;
            }
    CHECK_EQ(differ, 0);
    CHECK(encode_png_bytes(0, 4, 4, nullptr).empty());
}

CM_TEST(png, a_picture_is_encoded_once) {
    std::mt19937 rng(7);
    const std::vector<uint8_t> a = picture(2, 32, 32, 4, rng), b = picture(3, 32, 32, 4, rng);
    PngCache cache;
    std::vector<PngBytes> got(40);
    parallel_for(got.size(), [&](size_t i) { got[i] = cache.get(32, 32, i % 2 ? b : std::vector<uint8_t>(a)); });
    CHECK_EQ(cache.encoded(), size_t{2});
    for (size_t i = 0; i < got.size(); ++i) CHECK(*got[i] == stb_png(32, 32, 4, i % 2 ? b : a));
    CHECK(*cache.get(16, 64, a) == stb_png(16, 64, 4, a));   // the same bytes in another shape
    CHECK(cache.get(64, 64, a)->empty());                    // too few pixels
}

CM_TEST(png, parallel_for_runs_each_item_once_within_its_memory) {
    std::vector<std::atomic<int>> ran(300);
    std::atomic<size_t> inUse{0}, most{0};
    const size_t each = kParallelBytes / 3 + 1;   // two at a time fit
    parallel_for(
        ran.size(),
        [&](size_t i) {
            const size_t now = inUse += each;
            size_t seen = most;
            while (now > seen && !most.compare_exchange_weak(seen, now)) {}
            ++ran[i];
            inUse -= each;
        },
        [&](size_t) { return each; });
    CHECK(std::all_of(ran.begin(), ran.end(), [](const std::atomic<int>& n) { return n == 1; }));
    CHECK(most <= each * 2);
    int alone = 0;   // an item larger than the limit still runs
    parallel_for(1, [&](size_t) { ++alone; }, [](size_t) { return kParallelBytes * 2; });
    CHECK_EQ(alone, 1);
    parallel_for(0, [&](size_t) { ++alone; });
    CHECK_EQ(alone, 1);
}

CM_TEST(png, parallel_for_starts_nothing_once_cancelled) {
    std::atomic<bool> cancel{false};
    std::atomic<int> ran{0};
    parallel_for(10000, [&](size_t) { ++ran; cancel = true; }, {}, &cancel);
    CHECK(ran >= 1 && ran < 10000);
    const int before = ran;
    parallel_for(50, [&](size_t) { ++ran; }, {}, &cancel);
    CHECK_EQ(ran.load(), before);
}

CM_TEST(png, parallel_for_throws_the_first_error_again) {
    std::string said;
    try {
        parallel_for(50, [](size_t i) { if (i == 5) throw std::runtime_error("no room"); });
    } catch (const std::runtime_error& e) {
        said = e.what();
    }
    CHECK_EQ(said, std::string("no room"));
}
