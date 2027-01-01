/// @file
/// @brief Tests for a vista's flight in the Map window (src/ui/detail/map_window_flight.h), on a made-up cutscene.

#include "test_framework.h"

#include "detail/map_window_flight.h"

#include <cmath>

using namespace castlemist::ui;
namespace ex = castlemist::extract;

namespace {

ex::CinematicTrackView curve(int type, std::vector<ex::CinematicCurveKey> keys) {
    ex::CinematicTrackView t;
    t.type = static_cast<uint8_t>(type);
    t.curveKey = std::move(keys);
    return t;
}
ex::CinematicGroupView group(ex::CinematicGroupKind kind, std::vector<ex::CinematicTrackView> tracks) {
    ex::CinematicGroupView g;
    g.kind = kind;
    g.track = std::move(tracks);
    return g;
}

/// Ten seconds from x = 0 to x = 1000 in a straight line, 40 degrees wide, white for the first two seconds.
ex::CinematicView scene() {
    ex::CinematicView v;
    v.ok = true;
    v.version = 36;
    auto& s = v.sequence.emplace_back();
    s.length = 10;
    s.trackGroup = {group(ex::CinematicGroupKind::Camera, {curve(24, {{0, 0, 1000, 1000}, {10, 1000, 1000, 1000}}), curve(13, {{0, 40, 0, 0}})}),
                    group(ex::CinematicGroupKind::ColourFilter, {curve(22, {{0, 100, -100, -100}, {2, 0, 0, 0}})})};
    return v;
}

MapWinFlight::Before before() {
    MapWinFlight::Before b;
    b.fly.pos[0] = -77;
    b.fly.speed = 1234;
    b.fovY = 1.1f;
    b.walking = true;
    return b;
}

} // namespace

CM_TEST(map_flight, runs_at_its_own_speed_and_goes_back) {
    MapWinFlight f;
    CHECK(!f.on());
    CHECK(f.start(ex::make_cinematic_play(scene(), 0), 42, true, "note", before(), 5));
    FlyState at;
    float fov = 0;
    CHECK(f.step(1, false, at, fov));   // waits for what is near, and shows its first place meanwhile
    CHECK(f.waiting());
    CHECK_NEAR(at.pos[0], 0, 1e-3);
    CHECK_NEAR(f.curtain()[3], 0, 1e-6);
    CHECK(f.step(0.1, true, at, fov));
    CHECK(!f.waiting());
    CHECK_NEAR(f.curtain()[3], 1, 1e-4);
    for (int i = 0; i < 20; ++i) CHECK(f.step(0.05, true, at, fov));
    CHECK_NEAR(f.time(), 1, 1e-6);
    CHECK_NEAR(at.pos[0], 100, 0.5);
    CHECK_NEAR(fov, 40 * 3.14159265 / 180, 1e-4);
    CHECK_NEAR(f.curtain()[3], 0.5, 0.01);
    f.pause(true);
    CHECK(f.step(1, true, at, fov));
    CHECK_NEAR(f.time(), 1, 1e-6);
    f.seek(5);
    CHECK(f.step(1, true, at, fov));
    CHECK_NEAR(at.pos[0], 500, 0.5);
    CHECK_NEAR(f.curtain()[3], 0, 1e-6);
    f.pause(false);
    CHECK(f.step(3, true, at, fov));   // a picture that took long is not jumped over
    CHECK_NEAR(f.time(), 5.25, 1e-6);
    f.seek(100);
    CHECK(!f.step(0.05, true, at, fov));
    const MapWinFlight::Before b = f.stop();
    CHECK_NEAR(b.fly.pos[0], -77, 1e-6);
    CHECK_NEAR(b.fly.speed, 1234, 1e-6);
    CHECK_NEAR(b.fovY, 1.1f, 1e-6);
    CHECK(b.walking);
    CHECK(!f.on());
}

CM_TEST(map_flight, waits_only_so_long_and_not_after_play) {
    MapWinFlight f;
    FlyState at;
    float fov = 0;
    CHECK(f.start(ex::make_cinematic_play(scene(), 0), 42, false, "", before(), 2));
    CHECK(f.step(1.5, false, at, fov));
    CHECK(f.waiting());
    CHECK(f.step(1, false, at, fov));
    CHECK(!f.waiting());
    MapWinFlight::Before other = before();
    other.fly.pos[0] = 5;
    CHECK(f.start(ex::make_cinematic_play(scene(), 0), 43, false, "", other, 2));   // another one meanwhile
    CHECK(f.waiting());
    f.pause(false);
    CHECK(!f.waiting());
    CHECK_NEAR(f.stop().fly.pos[0], -77, 1e-6);   // back to before the first
}

CM_TEST(map_flight, nothing_to_fly) {
    MapWinFlight f;
    CHECK(!f.start({}, 42, false, "", before(), 2));
    CHECK(!f.on());
}

CM_TEST(map_flight, words) {
    CHECK_EQ(flight_clock(0), std::string("0:00.0"));
    CHECK_EQ(flight_clock(75.29), std::string("1:15.2"));
    CHECK_EQ(flight_clock(-3), std::string("0:00.0"));
    ex::CinematicView v = scene();
    CHECK_EQ(flight_left_out(v, 0), std::string());
    CHECK_EQ(flight_left_out(v, 7), std::string());
    ex::CinematicTrackView say;
    say.type = 4;
    say.triggerKey.resize(1);
    v.sequence[0].trackGroup.push_back(group(ex::CinematicGroupKind::Audio, {say}));
    v.sequence[0].trackGroup.push_back(group(ex::CinematicGroupKind::Image, {curve(24, {})}));   // no keys: it does nothing
    CHECK_EQ(flight_left_out(v, 0), std::string("Not played here: its own sound"));
    v.sequence[0].trackGroup.push_back(group(ex::CinematicGroupKind::ScreenEffect, {curve(51, {{0, 1, 0, 0}})}));
    CHECK_EQ(flight_left_out(v, 0), std::string("Not played here: its own sound and lens blur"));
}
