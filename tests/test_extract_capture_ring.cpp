/// @file
/// @brief The colours and the progress of a capture point's ring (castlemist/extract/capture_ring.h), and
///        an effect that follows its owner's clip (castlemist/extract/clip_follow.h).

#include "test_framework.h"

#include "castlemist/extract/capture_ring.h"
#include "castlemist/extract/clip_follow.h"

#include <algorithm>
#include <array>
#include <vector>

namespace ex = castlemist::extract;
using Team = ex::CaptureTeam;

namespace {

/// @p way: the red of each pixel of a row; blue is 255, as in the game's file.
ModelTextureCPU row(const std::vector<int>& way, bool sweep) {
    ModelTextureCPU t;
    t.width = static_cast<int>(way.size());
    t.height = 1;
    for (const int r : way)
        for (const int v : {sweep ? r : 200, sweep ? r : 200, sweep ? 255 : 200, sweep ? 255 : r}) t.rgba.push_back(static_cast<uint8_t>(v));
    return t;
}

using Pixel = std::array<int, 4>;
Pixel pixel(const std::vector<uint8_t>& px, size_t i) { return {px[i * 4], px[i * 4 + 1], px[i * 4 + 2], px[i * 4 + 3]}; }

} // namespace

CM_TEST(capture_ring, the_teams_share_goes_round_the_circle) {
    const ModelTextureCPU picture = row({255, 128, 64, 0}, false), sweep = row({0, 64, 128, 250}, true);
    const Pixel grey = {100, 100, 100, 0}, red = {82, 6, 0, 0};
    const auto is = [](Pixel a, Pixel want, int alpha) {
        want[3] = alpha;
        return a == want;
    };
    std::vector<uint8_t> px = ex::compose_capture_ring(picture, sweep, Team::None, Team::Red, 0.4f);
    CHECK_EQ(px.size(), size_t{16});
    CHECK(is(pixel(px, 0), red, 255) && is(pixel(px, 1), red, 128));     // the picture's own alpha
    CHECK(is(pixel(px, 2), grey, 64) && is(pixel(px, 3), grey, 0));
    px = ex::compose_capture_ring(picture, sweep, Team::None, Team::Red, 64 / 255.0f + 0.05f);
    CHECK(pixel(px, 1) == (Pixel{91, 53, 50, 128}));                     // the edge: half of each
    px = ex::compose_capture_ring(picture, sweep, Team::None, Team::Red, 0);
    CHECK(is(pixel(px, 0), grey, 255));
    px = ex::compose_capture_ring(picture, sweep, Team::Blue, Team::Red, 1);
    CHECK(is(pixel(px, 0), red, 255) && is(pixel(px, 3), red, 0));       // all of it, the end too
    px = ex::compose_capture_ring(picture, sweep, Team::Blue, Team::Red, 0);
    CHECK(pixel(px, 0) == (Pixel{0, 58, 80, 255}));
    CHECK(ex::compose_capture_ring({}, sweep, Team::Blue, Team::Red, 0).empty());
    CHECK(ex::compose_capture_ring(picture, {}, Team::Blue, Team::Red, 0).empty());
}

CM_TEST(clip_follow, the_same_name_at_the_same_share) {
    const auto two = [](int i) { return i == 1 ? 2.0f : 5.0f; };
    const std::vector<uint64_t> own = {7, 9, 9};
    CHECK(ex::follow_clip(9, 1.0f, 4.0f, own, two) == (ex::FollowedClip{1, 0.5f}));
    CHECK(ex::follow_clip(8, 1.0f, 4.0f, own, two) == ex::FollowedClip{});   // it has none of that name
    CHECK(ex::follow_clip(0, 1.0f, 4.0f, {0}, two) == ex::FollowedClip{});
    CHECK(ex::follow_clip(7, 1.0f, 0.0f, own, two) == (ex::FollowedClip{0, 0.0f}));
}
