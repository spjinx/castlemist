/// @file
/// @brief Tests for which of a map's sounds are heard (world/map_sound_set.h): volume by distance,
///        the filters, places that are one sound, left and right, and the ambience beds.

#include "test_framework.h"

#include "castlemist/world/frame.h"
#include "castlemist/world/map_sound_set.h"
#include "castlemist/world/sound_curves.h"

#include <cmath>
#include <limits>
#include <vector>

namespace cm = castlemist::model;
namespace cw = castlemist::world;

namespace {

constexpr float kMetre = 1.0f / static_cast<float>(cw::kMetresPerMapUnit);
const float kOrigin[3] = {0, 0, 0}, kRight[3] = {0, 1, 0}, kAhead[3] = {1, 0, 0};

std::vector<cw::HeardSpot> heard(const cw::MapSoundSet& s) { return cw::hear_spots(s, kOrigin, kRight, kAhead, 12); }

cw::MapSoundDef sound(float lo, float hi) {
    cw::MapSoundDef d;
    d.byDistance.points = {{lo, 1.0f}, {hi, 0.0f}};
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

std::vector<uint32_t> beds(const cw::MapSoundSet& s, float hour, bool underwater) {
    std::vector<uint32_t> out;
    for (const cw::HeardBed& b : cw::pick_heard_beds(s, hour, underwater)) out.push_back(b.bed);
    return out;
}

} // namespace

CM_TEST(map_sound_set, a_curve_is_straight_lines_with_both_ends_held) {
    cw::MapSoundCurve c;
    CHECK_NEAR(c.at(5), 1, 1e-6);                         // no curve: no change
    c.points = {{2.0f, 0.8f}, {7.0f, 0.2f}, {12.0f, 0.1f}};
    CHECK_NEAR(c.at(0), 0.8, 1e-6);
    CHECK_NEAR(c.at(4.5f), 0.5, 1e-6);
    CHECK_NEAR(c.at(9.5f), 0.15, 1e-6);
    CHECK_NEAR(c.at(1000), 0.1, 1e-6);                    // it does not go silent by itself
    CHECK_NEAR(c.at(std::numeric_limits<float>::quiet_NaN()), 0, 1e-6);
    c.points = {{0.0f, 0.4f}};                            // one value: the same everywhere
    CHECK_NEAR(c.at(50), 0.4, 1e-6);
}

CM_TEST(map_sound_set, a_stored_zero_is_silence_and_a_pitch_is_held_to_the_games_range) {
    cm::SoundParam p;
    CHECK(cw::sound_volume_range(p) == (std::pair<float, float>{0.0f, 0.0f}));
    p.value = 1.5f;
    CHECK(cw::sound_volume_range(p) == (std::pair<float, float>{1.0f, 1.0f}));
    CHECK(cw::sound_pitch_range(p) == (std::pair<float, float>{1.5f, 1.5f}));
    p.type = 1;
    p.hasRandom = true;
    p.randomMin = 6.0f;
    p.randomMax = 0.1f;
    CHECK(cw::sound_volume_range(p) == (std::pair<float, float>{0.1f, 1.0f}));
    CHECK(cw::sound_pitch_range(p) == (std::pair<float, float>{0.25f, 4.0f}));
    p.type = 2;                                           // follows a property: not known here
    CHECK(cw::sound_volume_range(p) == (std::pair<float, float>{1.0f, 1.0f}));
}

CM_TEST(map_sound_set, the_flags_choose_between_the_sounds_curve_and_its_categorys) {
    cm::MetaSound m;
    m.hasAttenuation = true;                              // it stores a curve ...
    cm::Extractor::AudioSettings::Category c;
    c.hasCurves = true;
    CHECK(cw::sound_curve(m, cm::kCurveVolumeA, &c) == &c.volumeA);   // ... but no flag names it
    CHECK(cw::sound_curve(m, cm::kCurveVolumeB, &c) == &c.volumeB);
    CHECK(cw::sound_curve(m, cm::kCurveVolumeA, nullptr) == nullptr);
    m.flags = 0x800;
    CHECK(cw::sound_curve(m, cm::kCurveVolumeA, &c) == &m.attenuationData.curve[cm::kCurveVolumeA]);
    CHECK(cw::sound_curve(m, cm::kCurveVolumeB, &c) == &c.volumeB);
    m.flags = 0x20;                                       // all of its own
    CHECK(cw::sound_curve(m, cm::kCurveVolumeB, &c) == &m.attenuationData.curve[cm::kCurveVolumeB]);
    const std::pair<uint32_t, cm::SoundCurve> flags[] = {{0x100, cm::kCurveLowPass}, {0x200, cm::kCurvePan3D}, {0x400, cm::kCurveSpread3D}, {0x20000, cm::kCurveHighPass}};
    const cm::SoundParam* kinds[] = {&c.lowPass, &c.pan3D, &c.spread3D, &c.highPass};
    for (size_t i = 0; i < 4; ++i) {
        m.flags = flags[i].first;
        CHECK(cw::sound_curve(m, flags[i].second, &c) == &m.attenuationData.curve[flags[i].second]);
        m.flags = 0;
        CHECK(cw::sound_curve(m, flags[i].second, &c) == kinds[i]);
    }
}

CM_TEST(map_sound_set, volume_and_curves_are_multiplied_and_held_to_one) {
    cw::MapSoundSet s = row({25.5f, -25.5f});             // half as loud there; one ahead, one behind
    s.sounds[0].byAngle.points = s.sounds[1].byAngle.points = {{0.0f, 1.0f}, {180.0f, 0.5f}};
    s.sounds[0].volume = s.sounds[1].volume = 1.5f;
    auto h = heard(s);
    CHECK_EQ(h.size(), size_t(2));
    if (h.size() == 2) {
        CHECK_NEAR(h[0].gain, 0.75, 1e-3);
        CHECK_NEAR(h[1].gain, 0.375, 1e-3);
    }
    s.sounds[0].volume = 4;
    s.sounds[1].byHour.points = {{0.0f, 1.0f}, {12.0f, 0.0f}};   // a night sound, at noon
    h = heard(s);
    CHECK_EQ(h.size(), size_t(1));
    if (!h.empty()) CHECK_NEAR(h[0].gain, 1, 1e-6);
}

CM_TEST(map_sound_set, all_in_reach_are_heard_nearest_first) {
    cw::MapSoundSet s = row({30, 10, 60, 20, 5});
    CHECK(ids(heard(s)) == (std::vector<uint32_t>{4, 1, 3, 0}));   // 60 m: out of range
    s.sounds[0].byDistance.points = {{1.0f, 1.0f}, {20.0f, 0.03f}};   // it never goes quite silent ...
    s.sounds[0].reach = 20;
    CHECK(ids(heard(s)) == (std::vector<uint32_t>{4, 1, 3}));         // ... but it ends a tenth past its reach
}

CM_TEST(map_sound_set, filters_go_by_distance_and_by_where_the_camera_looks) {
    using By = cw::MapSoundDriven::By;
    cw::MapSoundSet s = row({5, 45, -45});
    for (cw::MapSoundDef& d : s.sounds) {
        d.dull = {{{{8.0f, 0.0f}, {40.0f, 0.13f}}}, By::Metres};
        d.thin = {{{{0.0f, 0.0f}, {180.0f, 0.2f}}}, By::Angle};
        d.around = {{{{0.0f, 1.0f}, {10.0f, 0.0f}}}, By::Metres};
    }
    auto h = heard(s);
    CHECK_EQ(h.size(), size_t(3));
    if (h.size() != 3) return;
    CHECK_NEAR(h[0].dull, 0, 1e-6);
    CHECK_NEAR(h[1].dull, 0.13, 1e-5);
    CHECK_NEAR(h[1].thin, 0, 1e-5);
    CHECK_NEAR(h[2].thin, 0.2, 1e-5);                       // right behind
    CHECK_NEAR(h[0].around, 0.5, 1e-5);
    CHECK_NEAR(h[1].around, 0, 1e-5);
    s.sounds[1].placed.usual = 0.25f;                       // three quarters of it have no place
    CHECK_NEAR(heard(s)[1].around, 0.75, 1e-5);
    s.sounds[0].dull = {{{{0.5f, 0.0f}, {2.0f, 0.3f}}}, By::Size};
    s.spots[0].size = 2;
    CHECK_NEAR(heard(s)[0].dull, 0.3, 1e-5);
}

CM_TEST(map_sound_set, a_row_of_joined_places_is_one_sound_that_slides_along) {
    cw::MapSoundSet s = row({0, 0, 0, 0});
    for (uint32_t i = 0; i < 4; ++i) {                      // every 4 m, 3 m to the side of the way
        s.spots[i].sound = 0;
        s.spots[i].pos[0] = 4.0f * static_cast<float>(i) * kMetre;
        s.spots[i].pos[1] = 3 * kMetre;
    }
    s.sounds[0].joinMetres = 15;
    float before = 0;
    for (float x = 0; x <= 12; x += 0.1f) {
        const float ear[3] = {x * kMetre, 0, 0};
        const auto h = cw::hear_spots(s, ear, kRight, kAhead, 12);
        CHECK_EQ(h.size(), size_t(1));
        if (h.size() != 1) return;
        CHECK(h[0].joined);
        CHECK_NEAR(h[0].pos[0] / kMetre, x, 0.01);          // always right beside
        CHECK_NEAR(h[0].away, 3, 0.01);
        CHECK(std::fabs(h[0].pos[0] / kMetre - before) < 0.11);
        before = h[0].pos[0] / kMetre;
    }
    const float past[3] = {22 * kMetre, 0, 0};              // past the end: the last one
    CHECK_NEAR(cw::hear_spots(s, past, kRight, kAhead, 12)[0].pos[0] / kMetre, 12, 1e-3);
    const float far[3] = {28 * kMetre, 0, 0};
    CHECK(cw::hear_spots(s, far, kRight, kAhead, 12).empty());
    s.spots[3].away = s.spots[2].away = s.spots[1].away = true;   // one alone
    CHECK_NEAR(heard(s)[0].away, 3, 1e-3);
    s.sounds[0].joinMetres = 0;
    for (cw::MapSoundSpot& p : s.spots) p.away = false;
    CHECK_EQ(heard(s).size(), size_t(4));
}

CM_TEST(map_sound_set, a_large_thing_is_heard_from_further_away) {
    cw::MapSoundSet s = row({20, 20, 20});
    s.sounds[1].bySize = s.sounds[2].bySize = true;
    s.spots[1].size = 2;                                  // twice as large: as loud at 20 m as else at 10
    s.spots[2].size = 0.25f;                              // 80 m
    s.spots[0].size = 2;                                  // its sound does not ask for it
    const auto h = heard(s);
    CHECK_EQ(h.size(), 2u);
    if (h.size() != 2) return;
    CHECK_NEAR(h[0].metres, 20, 1e-3);
    CHECK_NEAR(h[1].metres, 10, 1e-3);
    CHECK_NEAR(h[1].away, 20, 1e-3);
    CHECK_NEAR(h[1].gain, 1 - 9 / 49.0, 1e-4);
    s.spots[1].size = 0;                                  // held to a thousandth: too far to be heard, and no crash
    CHECK(ids(heard(s)) == std::vector<uint32_t>{0});
}

CM_TEST(map_sound_set, a_decoration_sounds_as_the_state_it_is_in) {
    constexpr uint64_t on = 0x111, off = 0x222;
    cw::MapSoundSet s = row({2, 2, 2});
    auto lamp = std::make_shared<cw::PieceSounds>();   // a tick at any time, a hum while on
    lamp->always = {{0}};
    lamp->byClip = {{on, {{0}, {1}}}, {off, {{0}}}};
    for (size_t i = 0; i < 3; ++i) {
        s.spots[i].prop = 7;
        s.spots[i].piece = true;
    }
    s.spots[1].clip = on;
    s.spots[2].clip = off;
    s.pieces[7] = {lamp, 1, 0};
    const auto with = [&](const std::map<uint32_t, uint64_t>& states) {
        return ids(cw::hear_spots(s, kOrigin, kRight, kAhead, 12, states));
    };
    CHECK(with({}) == (std::vector<uint32_t>{0}));
    // The clip's number in front of its name does not matter.
    CHECK(with({{7, on | (uint64_t{8} << 60)}}) == (std::vector<uint32_t>{1}));
    CHECK(with({{7, off}}) == (std::vector<uint32_t>{2}));
    CHECK(with({{8, on}}) == (std::vector<uint32_t>{0}));   // another one
    s.pieces[7].clip = on;                                  // placed as one that is on
    CHECK(with({}) == (std::vector<uint32_t>{1}));
    CHECK(with({{7, off}}) == (std::vector<uint32_t>{2}));
}

CM_TEST(map_sound_set, what_is_not_on_the_map_is_silent) {
    cw::MapSoundSet s = row({1, 2, 3});
    for (uint32_t i = 0; i < 3; ++i) s.spots[i].prop = i;
    cw::SoundArea forge;
    forge.dataId = 7;
    forge.offAtStart = true;
    s.areas = {forge, {}};
    cw::MapShown shown;
    shown.prop = {1, 0, 1};
    shown.areas = {{7, true}};
    const cw::MapSoundSet now = cw::shown_sounds(s, shown);
    CHECK(ids(heard(now)) == (std::vector<uint32_t>{0, 2}));
    CHECK(!now.areas[0].offAtStart && !now.areas[1].offAtStart);
    CHECK(ids(heard(cw::shown_sounds(s, {}))) == (std::vector<uint32_t>{0, 1, 2}));
    CHECK(cw::shown_sounds(s, {}).areas[0].offAtStart);   // nobody turned it on
}

CM_TEST(map_sound_set, left_and_right_follow_the_camera) {
    cw::MapSoundSet s = row({0});
    s.spots[0].pos[1] = 10 * kMetre;
    CHECK_NEAR(heard(s)[0].pan, 1, 1e-4);
    const float left[3] = {0, -1, 0};
    CHECK_NEAR(cw::hear_spots(s, kOrigin, left, kAhead, 12)[0].pan, -1, 1e-4);
    s.spots[0].pos[1] = 0;                                  // inside it: no side, and no division by zero
    CHECK_NEAR(heard(s)[0].pan, 0, 1e-4);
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
    CHECK(beds(s, 12, false) == (std::vector<uint32_t>{1, 5, 0}));   // loops first
    CHECK(beds(s, 0, false) == (std::vector<uint32_t>{2, 5, 0}));
    CHECK(beds(s, 12, true) == (std::vector<uint32_t>{4}));
    CHECK_EQ(cw::pick_heard_beds(s, 12, false, 1).size(), size_t(1));
}

CM_TEST(map_sound_set, a_bed_with_a_curve_by_the_hour_goes_by_it_and_not_by_its_name) {
    using T = cw::SoundTime;
    cw::MapSoundSet s;
    for (int i = 0; i < 2; ++i) s.sounds.push_back(sound(0, 1));
    s.sounds[0].volume = 0.5f;
    s.sounds[0].byHour.points = {{5.0f, 0.0f}, {6.0f, 1.0f}, {20.0f, 1.0f}, {21.0f, 0.0f}};
    s.beds = {{0, T::Dusk, false}, {1, T::Night, false}};
    auto h = cw::pick_heard_beds(s, 12, false);
    CHECK(h.size() == 1 && h[0].bed == 0);
    if (!h.empty()) CHECK_NEAR(h[0].gain, 0.5, 1e-6);
    h = cw::pick_heard_beds(s, 5.5f, false);              // half way up at dawn
    CHECK(h.size() == 1);
    if (!h.empty()) CHECK_NEAR(h[0].gain, 0.25, 1e-6);
    CHECK(beds(s, 0, false) == (std::vector<uint32_t>{1}));
}

CM_TEST(map_sound_set, under_water_a_kind_goes_by_the_games_mix) {
    namespace ex = castlemist::extract;
    ex::SoundMixes m;
    m.mixes.resize(2);
    m.mixes[0].label = "default";
    m.mixes[0].kinds = {{1, 0.708f}, {2, 0.4f}};
    m.mixes[1].label = "underwtr";
    m.mixes[1].kinds = {{1, 0.562f, 0.6f}};
    cw::MapSoundDef prop, music, other;
    cw::set_under_water(prop, m, 1);
    cw::set_under_water(music, m, 2);
    cw::set_under_water(other, m, 3);
    CHECK_NEAR(20 * std::log10(prop.waterGain), -2, 0.02);
    CHECK_EQ(prop.waterDull, 0.6f);
    CHECK_EQ(music.waterGain, 1.0f);   // the mix does not name it
    CHECK_EQ(music.waterDull, 0.0f);
    CHECK_EQ(other.waterGain, 1.0f);
    m.mixes.pop_back();
    cw::MapSoundDef without;
    cw::set_under_water(without, m, 1);
    CHECK_EQ(without.waterGain, 1.0f);
}
