/// @file
/// @brief The wind of a map (castlemist/world/map_wind.h): the bytes of the environment as the client reads them, and
///        its mean and spread.

#include "test_framework.h"

#include "castlemist/world/map_wind.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace w = castlemist::world;
using Wind = castlemist::model::Extractor::MapWind;

namespace {
w::WindNow at(const Wind& a, double seconds) { return w::wind_at(w::wind_numbers(a), seconds); }
} // namespace

CM_TEST(map_wind, bytes_to_units_and_ways) {
    Wind a;
    a.speed = 17;                                  // 17 * 7.8125, the middle of the maps' winds
    w::WindNow n = at(a, 3);
    CHECK_NEAR(n.speed, 132.8125f, 1e-3f);
    CHECK_EQ(n.gust, 0.0f);
    CHECK_NEAR(n.dir[0], 1.0f, 1e-6f);
    a.azimuth = 64;                                // a quarter turn
    CHECK_NEAR(at(a, 3).dir[1], 1.0f, 1e-6f);
    a.elevation = 32;                              // 45 degrees down: +Z
    n = at(a, 3);
    CHECK_NEAR(n.dir[1], std::sqrt(0.5f), 1e-5f);
    CHECK_NEAR(n.dir[2], std::sqrt(0.5f), 1e-5f);
}

CM_TEST(map_wind, the_strongest_of_a_map) {
    castlemist::model::Extractor::MapSky sky;
    CHECK(w::wind_range(sky).most == 0 && w::wind_range(sky).usual == 0);
    sky.wind.resize(3);
    sky.wind[0].speed = 10, sky.wind[1].speed = 4, sky.wind[1].gust = 12, sky.wind[2].speed = 200;   // the third is never shown
    CHECK_NEAR(w::wind_range(sky).most, 16 * 7.8125f, 1e-3f);
    CHECK_NEAR(w::wind_range(sky).usual, 10 * 7.8125f, 1e-3f);   // by day, without the zones
    sky.wind[0].azimuth = 64;
    CHECK_NEAR(w::wind_range(sky).way[1], 1, 1e-5f);             // a quarter turn: along +Y
    sky.zones.resize(2);
    for (auto& z : sky.zones) z.wind.resize(1), z.wind[0].speed = 100;
    CHECK_NEAR(w::wind_range(sky).most, 16 * 7.8125f, 1e-3f);   // zones without a shape are nowhere
    sky.zones[1].shapeInfo.resize(1);
    CHECK_NEAR(w::wind_range(sky).most, 100 * 7.8125f, 1e-3f);
}

CM_TEST(map_wind, noise_turns_it_and_gusts_come_and_go) {
    Wind a;
    a.speed = 20, a.noise = 100, a.gust = 30, a.gustFreq = 60, a.gustSpeed = 128, a.hasGustSpeed = true;
    float least = 1e9f, most = 0, aside = 0, jump = 0, before = at(a, 0).gust;
    for (int i = 1; i < 6000; ++i) {
        const w::WindNow n = at(a, i / 60.0);
        CHECK_NEAR(std::hypot(n.dir[0], n.dir[1], n.dir[2]), 1.0f, 1e-4f);
        least = std::min(least, n.gust), most = std::max(most, n.gust);
        aside = std::max(aside, std::fabs(n.dir[1]));
        jump = std::max(jump, std::fabs(n.gust - before));
        before = n.gust;
    }
    CHECK(least >= 0 && most <= 1.01f * 30 * 7.8125f + 1e-2f && most - least > 60);
    CHECK(aside > 0.2f && jump < 10);
    CHECK_EQ(at(a, 77.5).gust, at(a, 77.5).gust);
}

// The game steps the gust with random numbers; over hours its mean for these two is 0.33 and 0.50 of the strength
// (+ 0.01), and the way it blows strays 8.4 degrees on average at noise 0.16.
CM_TEST(map_wind, the_games_mean_and_spread) {
    struct Map { float freq; double gust; };
    for (const Map& m : {Map{1.4f, 0.333}, Map{10, 0.498}}) {
        w::WindNumbers a;
        a.gust = 1, a.speed = 100, a.gustFreq = m.freq, a.gustSpeed = 1, a.noise = 0.16f;
        double gust = 0, stray = 0;
        const int n = 20000;
        for (int k = 0; k < n; ++k) {
            const w::WindNow now = w::wind_at(a, k * 0.37);
            gust += now.gust;
            stray += std::acos(std::min(now.dir[0], 1.0f)) * 180 / 3.14159265;
        }
        CHECK(std::fabs(gust / n - 0.01 - m.gust) < 0.02);
        CHECK(std::fabs(stray / n - 8.4) < 1.0);
    }
}

CM_TEST(map_wind, day_and_night_mix_their_numbers) {
    std::vector<Wind> slots;
    CHECK(!w::wind_by_day(slots, 1).blows());
    Wind day, night;
    day.speed = 10, night.speed = 40, night.azimuth = 64;
    slots = {day};
    CHECK_NEAR(w::wind_by_day(slots, 0).speed, 78.125f, 1e-3f);   // only one: it blows all the time
    slots = {day, night, Wind{}};
    CHECK_NEAR(w::wind_by_day(slots, 1).speed, 78.125f, 1e-3f);
    CHECK_NEAR(w::wind_by_day(slots, 0).speed, 312.5f, 1e-3f);
    CHECK_NEAR(w::wind_by_day(slots, 0).azimuth, 90, 1e-3f);
    CHECK_NEAR(w::wind_by_day(slots, 0.5f).speed, 195.3125f, 1e-3f);
    CHECK_NEAR(w::wind_by_day(slots, 0.5f).azimuth, 45, 1e-3f);   // the way turns, it is not two winds
}

// Walking into another wind: the gusts go on from where they are.
CM_TEST(map_wind, no_jump_from_one_wind_to_the_next) {
    w::WindNumbers a, b;
    a.gust = 200, a.gustFreq = 2, a.gustSpeed = 0.5f;
    b = a, b.gustFreq = 9, b.gustSpeed = 2;
    w::WindGusts view;
    CHECK_EQ(view.at(a, 1000).gust, w::wind_at(a, 1000).gust);   // alone it is the clock's
    float before = view.at(a, 1001).gust;
    CHECK_EQ(before, w::wind_at(a, 1001).gust);
    float jump = 0;
    for (int i = 1; i <= 600; ++i) {
        w::WindNumbers mix;
        const float t = std::min(static_cast<float>(i) / 300, 1.0f);
        mix.add(a, 1 - t), mix.add(b, t);
        const float now = view.at(mix, 1001 + i / 60.0).gust;
        jump = std::max(jump, std::fabs(now - before));
        before = now;
    }
    CHECK(jump < 12);
    CHECK_EQ(view.at(b, 1011).gust, before);          // a clock that stands still
    CHECK_EQ(view.at(b, 500).gust, w::wind_at(b, 500).gust);     // another moment
    view.at({}, 501);
    CHECK_EQ(view.at(b, 502).gust, w::wind_at(b, 502).gust);     // and after a calm
}
