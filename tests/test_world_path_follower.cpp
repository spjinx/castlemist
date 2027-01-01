/// @file
/// @brief Tests for PathFollower (castlemist/world/path_follower.h) on made-up ground: flat, a slope, stairs, a wall,
///        a cliff, a gap, water, and points it can not get to.

#include "test_framework.h"

#include "castlemist/world/path_follower.h"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace castlemist::world;

namespace {

/// A strip from x0 to x1, 400 wide, from height h0 up to h1.
void strip(std::vector<float>& t, float x0, float x1, float h0, float h1) {
    const float v[] = {x0, -200, -h0, x1, -200, -h1, x1, 200, -h1, x0, -200, -h0, x1, 200, -h1, x0, 200, -h0};
    t.insert(t.end(), v, v + 18);
}
/// Across the way at @p x, from height h0 to h1.
void upright(std::vector<float>& t, float x, float h0, float h1) {
    const float v[] = {x, -200, -h0, x, 200, -h0, x, 200, -h1, x, -200, -h0, x, 200, -h1, x, -200, -h1};
    t.insert(t.end(), v, v + 18);
}
PathPoint at(float x, float up, float y = 0) { return {x, y, -up}; }

struct Seen {
    float fastest = 0, slowest = 1e9f, jump = 0, low = 1e9f, high = -1e9f;   // speeds over the map, the biggest move up or down between two pictures, heights
    int falls = 0, landed = 0;
    float fell = 0, last = 0;
};
/// @p seconds at 100 pictures a second.
Seen run(PathFollower& f, float seconds) {
    Seen s;
    PathNow was = f.now();
    for (int i = 0; i < static_cast<int>(seconds * 100); ++i) {
        const PathStep r = f.step(0.01);
        const PathNow n = f.now();
        const float fast = std::hypot(n.feet[0] - was.feet[0], n.feet[1] - was.feet[1]) * 100;
        s.fastest = std::max(s.fastest, fast), s.slowest = std::min(s.slowest, fast);
        s.jump = std::max(s.jump, std::fabs(n.feet[2] - was.feet[2]));
        s.low = std::min(s.low, -n.feet[2]), s.high = std::max(s.high, -n.feet[2]);
        s.falls += n.doing == PathDoing::Falls && was.doing != PathDoing::Falls;
        if (r.landed) ++s.landed, s.fell = r.fell;
        was = n;
    }
    return s;
}

} // namespace

CM_TEST(world_path, it_goes_there_and_back_at_an_even_speed) {
    std::vector<float> t;
    strip(t, -500, 500, 0, 0);
    const auto idx = CollisionIndex::from_triangles(t, {});
    PathFollower f(&idx);
    PathRules r;
    r.rest = 1;
    f.set({at(0, 0), at(80, 0)}, r);
    CHECK_EQ(f.reached(), size_t{2});
    CHECK(f.problems().empty());
    CHECK_NEAR(f.length(), 80.0f, 0.1f);
    Seen s = run(f, 0.9f);
    CHECK_NEAR(s.fastest, 80.0f, 0.1f);
    CHECK_NEAR(f.now().feet[0], 80 * 0.9f - 3.2f, 0.5f);   // what shows is up to one step behind
    CHECK(f.now().doing == PathDoing::Goes);
    run(f, 0.3f);
    CHECK(f.now().doing == PathDoing::Stands);
    CHECK_NEAR(f.now().feet[0], 80.0f, 0.01f);
    CHECK_NEAR(f.now().heading, 0.0f, 0.01f);
    // Then it turns on the spot, half a turn at 240 degrees a second, and goes back.
    run(f, 1.2f);
    CHECK(f.now().doing == PathDoing::Turns);
    CHECK_NEAR(std::fabs(f.now().turn), 240.0f, 0.1f);
    CHECK_NEAR(f.now().feet[0], 80.0f, 0.01f);
    run(f, 0.8f);
    CHECK(f.now().doing == PathDoing::Goes);
    CHECK_NEAR(std::fabs(f.now().heading), 180.0f, 0.01f);
    CHECK(f.now().feet[0] < 79);
}

CM_TEST(world_path, round_it_turns_on_the_way_and_never_stands) {
    std::vector<float> t;
    strip(t, -500, 500, 0, 0);
    const auto idx = CollisionIndex::from_triangles(t, {});
    PathFollower f(&idx);
    PathRules r;
    r.end = PathEnd::Round;
    f.set({at(0, 0), at(100, 0), at(100, 0, 100), at(0, 0, 100)}, r);
    CHECK(f.goes_round());
    CHECK_NEAR(f.length(), 400.0f, 0.5f);
    run(f, 0.1f);
    float most = 0;
    for (int i = 0; i < 1000; ++i) {
        f.step(0.01);
        CHECK(f.now().doing == PathDoing::Goes);
        most = std::max(most, std::fabs(f.now().turn));
    }
    CHECK_NEAR(most, 240.0f, 0.1f);
    // Two points have no round.
    f.set({at(0, 0), at(100, 0)}, r);
    CHECK(!f.goes_round() && f.problems().empty());
}

CM_TEST(world_path, on_a_slope_the_speed_counts_along_the_ground) {
    std::vector<float> t;
    strip(t, -200, 0, 0, 0);
    strip(t, 0, 1000, 0, 1000);   // 45 degrees
    strip(t, 1000, 1200, 1000, 1000);
    const auto idx = CollisionIndex::from_triangles(t, {});
    PathFollower f(&idx);
    f.set({at(-100, 0), at(900, 900)}, {});
    CHECK_EQ(f.reached(), size_t{2});
    run(f, 4);
    const Seen s = run(f, 2);
    CHECK_NEAR(s.fastest, 80 * 0.7071f, 0.3f);
    CHECK_NEAR(-f.now().feet[2], f.now().feet[0], 0.1f);   // no lag into the hill
    CHECK_NEAR(f.now().normal[0], -0.7071f, 0.001f);
    CHECK_EQ(s.falls, 0);
}

CM_TEST(world_path, too_steep_is_said_and_left_out) {
    std::vector<float> t;
    strip(t, -200, 0, 0, 0);
    strip(t, 0, 200, 0, 400);   // 63 degrees
    strip(t, 200, 500, 400, 400);
    const auto idx = CollisionIndex::from_triangles(t, {});
    PathFollower f(&idx);
    f.set({at(-150, 0), at(-50, 0), at(300, 400)}, {});
    CHECK_EQ(f.reached(), size_t{2});
    CHECK_EQ(f.problems().size(), size_t{1});
    CHECK_EQ(f.problems()[0].point, size_t{2});
    CHECK(f.problems()[0].why == PathTrouble::Steep || f.problems()[0].why == PathTrouble::Wall);
    const Seen s = run(f, 10);   // it goes between the two it gets to
    CHECK_NEAR(s.high, 0.0f, 0.01f);
    CHECK(f.now().feet[0] <= -50);
}

CM_TEST(world_path, stairs_are_climbed_without_a_jerk) {
    std::vector<float> t;
    strip(t, -200, 0, 0, 0);
    for (int i = 0; i < 20; ++i) {
        upright(t, static_cast<float>(i) * 16, static_cast<float>(i) * 10, static_cast<float>(i + 1) * 10);
        strip(t, static_cast<float>(i) * 16, static_cast<float>(i + 1) * 16, static_cast<float>(i + 1) * 10, static_cast<float>(i + 1) * 10);
    }
    strip(t, 320, 600, 200, 200);
    const auto idx = CollisionIndex::from_triangles(t, {});
    PathFollower f(&idx);
    f.set({at(-100, 0), at(400, 200)}, {});
    CHECK(f.problems().empty());
    CHECK(!f.starts_again());   // and down again
    const Seen up = run(f, 7);
    CHECK_NEAR(-f.now().feet[2], 200.0f, 0.5f);
    CHECK_EQ(up.falls, 0);
    CHECK(up.jump < 2.5f);   // an edge is 10 high
    const Seen down = run(f, 11);
    CHECK_NEAR(f.now().feet[2], 0.0f, 0.5f);
    CHECK_EQ(down.falls, 0);
    CHECK_EQ(down.landed, 0);
}

CM_TEST(world_path, an_edge_higher_than_a_step_is_a_wall) {
    std::vector<float> t;
    strip(t, -200, 100, 0, 0);
    upright(t, 100, 0, 30);
    strip(t, 100, 400, 30, 30);
    const auto idx = CollisionIndex::from_triangles(t, {});
    PathFollower f(&idx);
    f.set({at(0, 0), at(200, 30)}, {});
    CHECK_EQ(f.reached(), size_t{1});
    CHECK(f.problems().size() == 1 && f.problems()[0].why == PathTrouble::Wall);
    CHECK(run(f, 3).fastest == 0);
    CHECK(f.now().doing == PathDoing::Stands);
    PathRules big;
    big.step = 32;   // a creature of its own
    f.set({at(0, 0), at(200, 30)}, big);
    CHECK_EQ(f.reached(), size_t{2});
}

CM_TEST(world_path, a_small_drop_is_no_fall_and_a_cliff_is_one) {
    for (const float deep : {20.0f, 28.0f, 300.0f}) {
        std::vector<float> t;
        strip(t, -200, 0, deep, deep);
        strip(t, 0, 800, 0, 0);
        upright(t, 0, 0, deep);
        const auto idx = CollisionIndex::from_triangles(t, {});
        PathFollower f(&idx);
        f.set({at(-80, deep), at(400, 0)}, {});
        CHECK_EQ(f.reached(), size_t{2});
        // Up again it can only get over a step of 24: else it starts again from above.
        CHECK_EQ(f.starts_again(), deep > 24);
        CHECK_EQ(f.problems().size(), size_t{deep > 24 ? 1u : 0u});
        if (deep > 24) CHECK(f.problems()[0].back && f.problems()[0].point == 0);
        const Seen s = run(f, 4);
        CHECK_NEAR(f.now().feet[2], 0.0f, 0.01f);
        CHECK_EQ(s.falls, deep > 100 ? 1 : 0);   // 28 deep it comes down with 270 a second, and 280 count
        CHECK_EQ(s.landed, deep > 100 ? 1 : 0);
        if (deep > 100) CHECK_NEAR(s.fell, 300.0f, 0.1f);
        if (deep < 24) continue;
        run(f, 4.5f);   // 6 s there, 2 s of rest, then anew from above
        CHECK_NEAR(-f.now().feet[2], deep, 0.01f);
    }
}

CM_TEST(world_path, over_a_gap_it_falls_and_in_a_hole_without_ground_it_does_not_go) {
    std::vector<float> t;
    strip(t, -200, 0, 0, 0);
    strip(t, 300, 600, 0, 0);
    auto idx = CollisionIndex::from_triangles(t, {});
    PathFollower f(&idx);
    f.set({at(-100, 0), at(400, 0)}, {});
    CHECK_EQ(f.reached(), size_t{1});
    CHECK(f.problems()[0].why == PathTrouble::NoGround);
    // With a floor below it gets down there, but not up on the other side.
    strip(t, -200, 600, -500, -500);
    upright(t, 300, -500, 0);
    idx = CollisionIndex::from_triangles(t, {});
    f.set({at(-100, 0), at(100, -500), at(400, 0)}, {});
    CHECK_EQ(f.reached(), size_t{2});
    CHECK(f.starts_again());
    CHECK(f.problems()[0].why == PathTrouble::Wall);
    CHECK_EQ(run(f, 4.5f).landed, 1);
}

CM_TEST(world_path, a_point_in_the_air_is_not_reached) {
    std::vector<float> t;
    strip(t, -500, 500, 0, 0);
    const auto idx = CollisionIndex::from_triangles(t, {});
    PathFollower f(&idx);
    f.set({at(0, 0), at(100, 0), at(200, 90)}, {});
    CHECK_EQ(f.reached(), size_t{2});
    CHECK(f.problems().size() == 1 && f.problems()[0].point == 2 && f.problems()[0].why == PathTrouble::Height);
    // The first one: it stands there, as the game leaves a body over no ground at the height of its point.
    f.set({at(0, 500), at(100, 0)}, {});
    CHECK_EQ(f.reached(), size_t{0});
    run(f, 2);
    CHECK_NEAR(-f.now().feet[2], 500.0f, 0.01f);
    f.set({}, {});
    CHECK(f.trail().empty() && f.problems().empty());
    f.step(1);
}

CM_TEST(world_path, under_a_roof_it_stays_under_it) {
    std::vector<float> t;
    strip(t, -500, 500, 0, 0);
    strip(t, -100, 100, 75, 75);
    const auto idx = CollisionIndex::from_triangles(t, {});
    PathFollower f(&idx);
    f.set({at(-300, 0), at(300, 0)}, {});
    CHECK(f.problems().empty());
    CHECK_NEAR(run(f, 8).high, 0.0f, 0.01f);
}

CM_TEST(world_path, in_deep_water_it_swims_on_top) {
    std::vector<float> t;
    strip(t, -500, 0, 20, 20);
    strip(t, 0, 200, 20, -180);
    strip(t, 200, 800, -180, -180);
    const auto idx = CollisionIndex::from_triangles(t, {});
    WaterBody sea;
    Water w;
    w.hasHavkSurfaceZ = true;
    w.havkFlags = 1;
    w.havkSurfaceZ = 0;
    sea.set(w);
    PathFollower f(&idx, &sea);
    f.set({at(-100, 20), at(500, -180)}, {});
    CHECK(f.problems().empty());
    const Seen s = run(f, 6);
    CHECK(f.now().doing == PathDoing::Swims && f.now().swims);
    CHECK_NEAR(s.low, -kFloatsHigh, 0.2f);
    run(f, 13);   // to its end, and home
    CHECK(f.now().doing != PathDoing::Swims);
}

CM_TEST(world_path, more_points_do_not_send_it_back_to_the_start) {
    std::vector<float> t;
    strip(t, -500, 500, 0, 0);
    const auto idx = CollisionIndex::from_triangles(t, {});
    PathFollower f(&idx);
    f.set({at(0, 0), at(200, 0)}, {});
    run(f, 1);
    const float here = f.now().feet[0];
    f.set({at(0, 0), at(200, 0), at(200, 0, 100)}, {});
    CHECK_NEAR(f.now().feet[0], here, 0.01f);
    PathRules fast;
    fast.speed = kCreatureRun;
    f.set({at(0, 0), at(200, 0), at(200, 0, 100)}, fast);
    CHECK_NEAR(f.now().feet[0], here, 0.01f);
    CHECK_NEAR(f.now().speed, kCreatureRun, 0.01f);
    // Another path: one that starts near is walked to, one far off is jumped to.
    f.set({at(here + 40, 0, 30), at(300, 0)}, {});
    CHECK_NEAR(f.now().feet[0], here, 0.01f);
    f.set({at(-400, 0), at(300, 0)}, {});
    CHECK_NEAR(f.now().feet[0], -400.0f, 0.01f);
}
