/// @file
/// @brief A screenshot's camera out of the last readings of the game (castlemist/world/live_moments.h), and
///        the game's time of day (castlemist/world/day_clock.h).

#include "test_framework.h"

#include "made_up_game.h"

#include "castlemist/world/day_clock.h"
#include "castlemist/world/live_moments.h"

#include <string>

namespace cw = castlemist::world;

namespace {

/// The camera at @p x, 40 readings a second from @p from to @p to.
void stand(cw::LiveMoments& m, double from, double to, float x, uint32_t map = 15) {
    for (int k = 0; from + k * 0.025 <= to; ++k) {
        cw::LivePlace p;
        p.map_id = map;
        p.process = 100;
        p.eye[0] = x;
        p.look[0] = 1;
        p.fov = 0.873f;
        m.add(p, from + k * 0.025);
    }
}

} // namespace

CM_TEST(live_moments, a_still_camera_is_exact) {
    cw::LiveMoments m;
    stand(m, 1000, 1010, 50);
    const auto p = m.pick(1008);
    CHECK(p.has_value());
    CHECK(p->still);
    CHECK_EQ(p->place.eye[0], 50.f);
    CHECK(p->before >= 0 && p->before < 0.03);
}

CM_TEST(live_moments, the_reading_of_that_time_is_taken) {
    cw::LiveMoments m;
    stand(m, 1000, 1005, 50);
    stand(m, 1005.01, 1010, 900);
    CHECK_EQ(m.pick(1004.5)->place.eye[0], 50.f);
    CHECK(m.pick(1004.5)->still);
    const auto after = m.pick(1005.5);   // the picture can be of the place before the jump
    CHECK_EQ(after->place.eye[0], 900.f);
    CHECK_FALSE(after->still);
    CHECK_NEAR(after->moved, 850, 0.1);
    CHECK(m.pick(1006.5)->still);
}

CM_TEST(live_moments, turning_and_zooming_are_not_still) {
    cw::LiveMoments m;
    stand(m, 1000, 1005, 50);
    cw::LivePlace p;
    p.map_id = 15, p.process = 100;
    p.eye[0] = 50;
    p.look[0] = std::cos(0.02f), p.look[1] = std::sin(0.02f);
    p.fov = 0.9f;
    m.add(p, 1005.1);
    const auto got = m.pick(1005.2);
    CHECK_FALSE(got->still);
    CHECK_NEAR(got->turned, 0.02 * 57.29578, 0.01);
    CHECK_NEAR(got->zoomed, 0.027 * 57.29578, 0.01);
    CHECK_EQ(got->moved, 0.f);
}

CM_TEST(live_moments, no_place_no_camera) {
    cw::LiveMoments m;
    CHECK_FALSE(m.pick(1000).has_value());
    stand(m, 1000, 1005, 50);
    CHECK_FALSE(m.pick(999).has_value());      // before the first
    CHECK_FALSE(m.pick(1006.2).has_value());   // the game had stopped giving it
    CHECK(m.pick(1000.3).has_value());
    CHECK_FALSE(m.pick(1000.3)->still);        // nobody knows what it did before
    stand(m, 1005.1, 1007, 50, 16);
    CHECK_FALSE(m.pick(1005.5).has_value());   // another map: it can be of either
    CHECK_EQ(m.pick(1006.5)->place.map_id, 16u);
}

CM_TEST(live_moments, only_the_last_seconds_are_kept) {
    cw::LiveMoments m;
    stand(m, 1000, 1100, 50);
    CHECK(m.size() <= static_cast<size_t>(cw::kMomentsKept * 40) + 2);
    stand(m, 500, 501, 60);   // the clock was set back
    CHECK(m.size() <= 41);
}

CM_TEST(live_moments, a_picture_files_time) {
    CHECK_EQ(cw::picture_time(1000, 1000.4), 1000.0);   // written right after it was made
    CHECK_EQ(cw::picture_time(5000, 1000), 1000.0);     // a copy: made later than written
    CHECK_EQ(cw::picture_time(1000, 5000), 5000.0);     // the making of a deleted file of that name
    CHECK_EQ(cw::unix_from_file_time(116444736000000000ull + 15000000ull), 1.5);
}

CM_TEST(live_moments, the_recorder_reads_a_made_up_game) {
    const std::wstring block = made_up::block_name(L"recorder");
    cw::LiveRecorder r(block);
    made_up::Game g(15);
    g.see({1000, 2000, -300}, {0, 1, 0});
    Sleep(60);   // the recorder makes the block
    made_up::Writer w(block);
    double shot = 0;
    for (int k = 0; k < 90; ++k) {
        ++g.b.tick;
        w.write(g);
        Sleep(20);
        if (k == 85) shot = cw::unix_now();
    }
    const auto p = r.pick(shot);
    CHECK(p.has_value());
    CHECK(p->still);
    CHECK_NEAR(p->place.eye[0], 1000, 0.01);
    CHECK_NEAR(p->place.eye[2], -300, 0.01);
    CHECK_EQ(p->place.map_id, 15u);
    CHECK(r.state() == cw::LiveState::Live);
}

CM_TEST(day_clock, two_hours_are_a_day) {
    CHECK_EQ(cw::game_hour(0), 0.0);
    CHECK_EQ(cw::game_hour(7200 * 1000.0 + 300 * 6), 6.0);
    // The wiki's times of the day of most maps, UTC: day 04:30, dusk 05:40, night 05:45, dawn 06:25.
    const auto part = [](uint32_t map, int h, int m) { return cw::day_part(cw::day_cycle(map), cw::game_hour(1766966400.0 + h * 3600 + m * 60)); };
    CHECK(part(15, 4, 29) == cw::DayPart::Dawn && part(15, 4, 31) == cw::DayPart::Day);
    CHECK(part(15, 5, 39) == cw::DayPart::Day && part(15, 5, 41) == cw::DayPart::Dusk);
    CHECK(part(15, 5, 46) == cw::DayPart::Night && part(15, 6, 24) == cw::DayPart::Night && part(15, 6, 26) == cw::DayPart::Dawn);
}

CM_TEST(day_clock, cantha_has_its_own) {
    CHECK_EQ(cw::day_cycle(1422).day, 8);
    CHECK_EQ(cw::day_cycle(15).day, 6);
    CHECK(cw::day_part(cw::day_cycle(1422), 7.5) == cw::DayPart::Dawn);
    CHECK(cw::day_part(cw::day_cycle(1422), 20.5) == cw::DayPart::Night);
    CHECK(cw::day_part(cw::day_cycle(15), 20.5) == cw::DayPart::Dusk);
}
