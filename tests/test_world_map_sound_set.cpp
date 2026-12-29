/// @file
/// @brief Tests for which of a map's sounds are heard (world/map_sound_set.h): volume by distance,
///        the nearest ones within the limits, left and right, and the ambience beds.

#include "test_framework.h"

#include "castlemist/world/frame.h"
#include "castlemist/world/map_sound_set.h"

#include <cmath>
#include <limits>
#include <vector>

namespace cw = castlemist::world;

namespace {

constexpr float kMetre = 1.0f / static_cast<float>(cw::kMetresPerMapUnit);
const float kOrigin[3] = {0, 0, 0}, kRight[3] = {0, 1, 0};

cw::MapSoundDef sound(float lo, float hi) {
    cw::MapSoundDef d;
    d.minRange = lo;
    d.maxRange = hi;
    return d;
}

/// One sound of 1 to 50 m, and a spot at each of @p xs metres ahead.
cw::MapSoundSet row(const std::vector<float>& xs) {
    cw::MapSoundSet s;
    for (size_t i = 0; i < xs.size(); ++i) {
        s.sounds.push_back(sound(1, 50));
        cw::MapSoundSpot p;
        p.sound = static_cast<uint32_t>(i);
        p.pos[0] = xs[i] * kMetre;
        s.spots.push_back(p);
    }
    return s;
}

std::vector<uint32_t> ids(const std::vector<cw::HeardSpot>& h) {
    std::vector<uint32_t> out;
    for (const auto& x : h) out.push_back(x.spot);
    return out;
}

} // namespace

CM_TEST(map_sound_set, falloff_follows_the_stored_curve) {
    cw::MapSoundDef d = sound(2, 12);
    CHECK_NEAR(cw::map_sound_falloff(d, 0), 1, 1e-6);
    CHECK_NEAR(cw::map_sound_falloff(d, 7), 0.5, 1e-6);   // no curve: a straight line
    CHECK_NEAR(cw::map_sound_falloff(d, 12), 0, 1e-6);
    d.rolloff = {{0.0f, 0.8f}, {0.5f, 0.2f}, {1.0f, 0.0f}};
    CHECK_NEAR(cw::map_sound_falloff(d, 1), 0.8, 1e-6);
    CHECK_NEAR(cw::map_sound_falloff(d, 4.5f), 0.5, 1e-6);
    CHECK_NEAR(cw::map_sound_falloff(d, 9.5f), 0.1, 1e-6);
    CHECK_NEAR(cw::map_sound_falloff(d, 100), 0, 1e-6);
    CHECK_NEAR(cw::map_sound_falloff(d, std::numeric_limits<float>::quiet_NaN()), 0, 1e-6);
    d.rolloff = {{0.0f, 1.0f}, {0.5f, 0.6f}};             // a curve that stops half way still ends silent
    CHECK_NEAR(cw::map_sound_falloff(d, 9.5f), 0.3, 1e-6);
}

CM_TEST(map_sound_set, the_nearest_are_heard_up_to_the_limit) {
    const cw::MapSoundSet s = row({30, 10, 60, 20, 5});
    CHECK(ids(cw::pick_heard_spots(s, kOrigin, kRight, {})) == (std::vector<uint32_t>{4, 1, 3, 0}));   // 60 m: out of range
    CHECK(ids(cw::pick_heard_spots(s, kOrigin, kRight, {}, {2, 4})) == (std::vector<uint32_t>{4, 1}));
    std::vector<float> many;
    for (int i = 0; i < 300; ++i) many.push_back(1.0f + 0.1f * static_cast<float>(i));
    CHECK_EQ(cw::pick_heard_spots(row(many), kOrigin, kRight, {}).size(), size_t(12));
}

CM_TEST(map_sound_set, one_sound_does_not_take_every_voice) {
    cw::MapSoundSet s = row({1, 2, 3, 4, 5, 6, 40});
    for (size_t i = 0; i < 6; ++i) s.spots[i].sound = 0;   // six lamps with one hum, then a waterfall
    CHECK(ids(cw::pick_heard_spots(s, kOrigin, kRight, {})) == (std::vector<uint32_t>{0, 1, 2, 3, 6}));
}

CM_TEST(map_sound_set, a_playing_sound_keeps_its_voice_against_a_near_tie) {
    const cw::MapSoundSet s = row({10, 9.5f});
    CHECK(ids(cw::pick_heard_spots(s, kOrigin, kRight, {}, {1, 4})) == (std::vector<uint32_t>{1}));
    CHECK(ids(cw::pick_heard_spots(s, kOrigin, kRight, {0}, {1, 4})) == (std::vector<uint32_t>{0}));
    const cw::MapSoundSet far = row({10, 5});               // clearly nearer: it takes over
    CHECK(ids(cw::pick_heard_spots(far, kOrigin, kRight, {0}, {1, 4})) == (std::vector<uint32_t>{1}));
}

CM_TEST(map_sound_set, left_and_right_follow_the_camera) {
    cw::MapSoundSet s = row({0});
    s.spots[0].pos[1] = 10 * kMetre;
    CHECK_NEAR(cw::pick_heard_spots(s, kOrigin, kRight, {})[0].pan, 1, 1e-4);
    const float left[3] = {0, -1, 0};
    CHECK_NEAR(cw::pick_heard_spots(s, kOrigin, left, {})[0].pan, -1, 1e-4);
    s.spots[0].pos[1] = 0;                                  // inside it: no side, and no division by zero
    CHECK_NEAR(cw::pick_heard_spots(s, kOrigin, kRight, {})[0].pan, 0, 1e-4);
}

CM_TEST(map_sound_set, bed_sounds_keep_one_letter_set) {
    using T = cw::SoundTime;
    const std::vector<std::string> names = {"winddaya", "winddayb", "windngta", "birda", "birdb", "sea", "seatwo", "aurora"};
    const std::vector<bool> loops = {true, true, true, false, false, true, true, true};
    const std::vector<std::string> files = {"1", "2", "3", "4", "5", "6", "6", "7"};
    const auto got = cw::pick_bed_sounds(names, loops, files);
    const std::vector<std::pair<size_t, T>> want = {{0, T::Day}, {2, T::Night}, {3, T::Always}, {5, T::Always}, {7, T::Always}};
    CHECK(got == want);
}

CM_TEST(map_sound_set, beds_follow_the_time_of_day_and_the_water) {
    using T = cw::SoundTime;
    cw::MapSoundSet s;
    for (int i = 0; i < 6; ++i) s.sounds.push_back(sound(0, 1));
    s.sounds[0].loop = false;
    s.beds = {{0, T::Always, false}, {1, T::Day, false}, {2, T::Night, false}, {3, T::Dusk, false}, {4, T::Always, true}, {5, T::Always, false}};
    CHECK(cw::pick_heard_beds(s, false, false) == (std::vector<uint32_t>{1, 5, 0}));   // loops first
    CHECK(cw::pick_heard_beds(s, true, false) == (std::vector<uint32_t>{2, 5, 0}));
    CHECK(cw::pick_heard_beds(s, false, true) == (std::vector<uint32_t>{4}));
    CHECK_EQ(cw::pick_heard_beds(s, false, false, 1).size(), size_t(1));
}
