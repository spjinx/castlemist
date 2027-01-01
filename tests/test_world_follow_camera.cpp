/// @file
/// @brief The camera behind the walker (castlemist/world/follow_camera.h) between made-up walls,
///        on a slope, under a low ceiling and at the water.

#include "test_framework.h"

#include "castlemist/world/follow_camera.h"

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

using namespace castlemist::world;

namespace {

/// Two triangles from four corners; up is positive here.
void sheet(std::vector<float>& t, const float (&a)[3], const float (&b)[3], const float (&c)[3], const float (&d)[3]) {
    for (const float* p : {a, b, c, a, c, d})
        for (int k = 0; k < 3; ++k) t.push_back(k == 2 ? -p[k] : p[k]);
}
void floor_at(std::vector<float>& t, float x0, float y0, float x1, float y1, float up) {
    sheet(t, {x0, y0, up}, {x1, y0, up}, {x1, y1, up}, {x0, y1, up});
}
void wall(std::vector<float>& t, float x0, float y0, float x1, float y1, float low, float high) {
    sheet(t, {x0, y0, low}, {x1, y1, low}, {x1, y1, high}, {x0, y0, high});
}

struct Look {
    float f[3];
    Look(float yaw, float pitch) {
        const float r = 3.14159265f / 180;
        f[0] = std::cos(yaw * r) * std::cos(pitch * r), f[1] = std::sin(yaw * r) * std::cos(pitch * r), f[2] = -std::sin(pitch * r);
    }
};

WaterBody sea_at(float up) {
    WaterBody b;
    Water w;
    w.hasHavkSurfaceZ = true;
    w.havkFlags = 1;
    w.havkSurfaceZ = -up;
    b.set(w);
    return b;
}

void rest(FollowCamera& c, const FollowBody& b, const Look& l, double seconds = 4) {
    for (double t = 0; t < seconds; t += 1 / 60.0) c.step(b, l.f, 1 / 60.0);
}

float away(const float a[3], const float b[3]) { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }

bool free_way(const CollisionIndex& index, const float a[3], const float b[3]) {
    const float dir[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const float far = std::hypot(dir[0], dir[1], dir[2]);
    return far < 1e-3f || !index.raycast(a, dir, far);
}

}   // namespace

CM_TEST(world_follow_camera, a_ball_stops_at_a_wall_an_edge_and_a_corner_and_slides_past_what_it_only_touches) {
    std::vector<float> t;
    wall(t, 100, -50, 100, 50, -50, 50);
    const auto index = CollisionIndex::from_triangles(t, {});
    const float from[3] = {0, 0, 0}, to[3] = {200, 0, 0};
    CHECK(std::fabs(sweep_ball(index, from, to, 20) - 0.4f) < 0.001f);
    // Beside its edge: the ball meets it later.
    const float low[3] = {0, 62, 0}, far[3] = {200, 62, 0};
    CHECK(std::fabs(sweep_ball(index, low, far, 20) * 200 - (100 - 16)) < 0.1f);
    const float past[3] = {0, 71, 0}, on[3] = {200, 71, 0};
    CHECK_EQ(sweep_ball(index, past, on, 20), 1.0f);
    // Along it, touching: it goes on. Towards it from there: it does not.
    const float beside[3] = {85, 0, 0}, along[3] = {85, 40, 0}, back[3] = {0, 0, 0}, in[3] = {120, 0, 0};
    CHECK_EQ(sweep_ball(index, beside, along, 20), 1.0f);
    CHECK_EQ(sweep_ball(index, beside, back, 20), 1.0f);
    CHECK(sweep_ball(index, beside, in, 20) < 0.01f);
}

CM_TEST(world_follow_camera, the_wheel_goes_from_far_to_first_person_and_back_one_click_at_a_time) {
    std::vector<float> t;
    floor_at(t, -5000, -5000, 5000, 5000, 0);
    const auto index = CollisionIndex::from_triangles({}, t);
    FollowCamera c(&index);
    FollowBody b;
    const Look look(90, -13);
    c.set_distance(600);
    rest(c, b, look);
    CHECK(std::fabs(c.distance() - 600) < 1);
    CHECK_EQ(c.body_shows(), 1.0f);
    // 56 for the body, 18 and 75 over it.
    CHECK(std::fabs(-c.look_at()[2] - 149) < 1);
    int clicks = 0;
    while (!c.first_person() && clicks < 20) c.wheel(1), ++clicks;
    CHECK_EQ(clicks, 7);
    rest(c, b, look);
    CHECK(std::fabs(-c.eye()[2] - 56) < 2);
    CHECK_EQ(c.body_shows(), 0.0f);
    c.wheel(1);
    CHECK(c.first_person());
    c.wheel(-1);
    CHECK(!c.first_person());
    CHECK(std::fabs(c.wanted() - 100) < 0.1f);
    // On a mount the way is longer.
    b.ride = Ride::Beetle;
    rest(c, b, look);
    CHECK(std::fabs(c.distance() - 180) < 1);
    c.wheel(-20);
    rest(c, b, look);
    CHECK(std::fabs(c.distance() - 800) < 1);
}

CM_TEST(world_follow_camera, a_wall_behind_brings_it_nearer_at_once_and_it_goes_back_softly) {
    std::vector<float> t, land;
    floor_at(land, -5000, -5000, 5000, 5000, 0);
    wall(t, -200, 0, 200, 0, 0, 400);
    const auto index = CollisionIndex::from_triangles(t, land);
    FollowCamera c(&index);
    c.set_distance(500);
    FollowBody b;
    const Look look(90, 0);
    b.feet[1] = 150, b.feet[0] = 0;
    rest(c, b, look, 1);
    CHECK(c.eye()[1] > FollowCamera::kBall - 0.1f);
    CHECK(c.distance() < 150);
    // Out from behind the wall.
    float last = c.distance(), most = 0;
    for (int i = 0; i < 600; ++i) {
        b.feet[0] = std::min(b.feet[0] + 5.0f, 600.0f);
        c.step(b, look.f, 1 / 60.0);
        most = std::max(most, c.distance() - last);
        last = c.distance();
    }
    CHECK(most < 500 * 1.5f / 60 + 0.5f);
    CHECK(std::fabs(last - 500) < 2);
}

CM_TEST(world_follow_camera, looking_up_from_the_ground_keeps_it_over_the_ground_also_on_a_slope) {
    std::vector<float> land;
    sheet(land, {-3000, -3000, -1500}, {3000, -3000, 1500}, {3000, 3000, 1500}, {-3000, 3000, -1500});
    const auto index = CollisionIndex::from_triangles({}, land);
    FollowCamera c(&index);
    c.set_distance(600);
    for (float yaw = 0; yaw < 360; yaw += 15) {
        for (float pitch = -72; pitch <= 72; pitch += 12) {
            FollowBody b;
            b.moved = true;
            c.step(b, Look(yaw, pitch).f, 1 / 60.0);
            const float over = -c.eye()[2] - c.eye()[0] * 0.5f;
            CHECK(over * std::cos(std::atan(0.5f)) > FollowCamera::kBall - 0.2f);
        }
    }
}

CM_TEST(world_follow_camera, a_walk_through_a_crooked_house_never_in_a_wall_never_behind_one_no_jump_outward) {
    std::vector<float> t, land;
    floor_at(land, -3000, -3000, 3000, 3000, 0);
    // Rooms of 300 with doors, a low ceiling over half of them, and posts.
    for (int i = -4; i <= 4; ++i) {
        const float at = i * 300.0f;
        for (int k = -4; k < 4; ++k) {
            const float a = k * 300.0f;
            if ((i + k) % 3 != 0) wall(t, at, a, at, a + 300, 0, 260), wall(t, a, at, a + 300, at, 0, 260);
            else wall(t, at, a, at, a + 100, 0, 260), wall(t, at, a + 200, at, a + 300, 0, 260);
        }
    }
    floor_at(t, -1200, -1200, 0, 1200, 90);
    floor_at(t, 0, -1200, 1200, 0, 200);
    for (int i = 0; i < 12; ++i) {
        const float x = -1000 + i * 170.0f, y = 640 - i * 130.0f;
        wall(t, x, y, x + 12, y + 5, 0, 260);
    }
    const auto index = CollisionIndex::from_triangles(t, land);
    Traveler walker(&index, nullptr);
    const float start[3] = {150, 150, -10};
    CHECK(walker.stand(start));
    FollowCamera c(&index);
    c.set_distance(450);
    std::mt19937 dice(7);
    std::uniform_real_distribution<float> any(-1, 1);
    TravelInput in;
    in.foot.speed = 300;
    float yaw = 0, pitch = -10, turn = 0, tilt = 0;
    float nearest = 1e9f, out = 0, last = 0;
    int behind = 0;
    for (int i = 0; i < 60 * 120; ++i) {
        if (i % 40 == 0) turn = any(dice) * 6, tilt = any(dice) * 3, in.jump = any(dice) > 0.4f, in.foot.forward = any(dice) > -0.8f;
        yaw += turn;
        pitch = std::clamp(pitch + tilt, -72.0f, 72.0f);
        const Look look(yaw, pitch);
        in.foot.look[0] = look.f[0], in.foot.look[1] = look.f[1];
        const WalkResult r = walker.step(in, 1 / 60.0);
        FollowBody b;
        const TravelNow now = walker.now();
        std::copy(now.feet, now.feet + 3, b.feet);
        b.height = walker.walker().height();
        b.landed = r.landed;
        b.moved = r.recovered;
        c.step(b, look.f, 1 / 60.0);
        const float middle[3] = {b.feet[0], b.feet[1], b.feet[2] - 30};
        const float high[3] = {b.feet[0], b.feet[1], c.look_at()[2]};
        if (!free_way(index, middle, high) || !free_way(index, high, c.look_at()) || !free_way(index, c.look_at(), c.eye())) ++behind;
        // How near the eye is to anything: the ball that still has room.
        const float* e = c.eye();
        for (const float ball : {2.0f, 5.0f, 10.0f, 21.0f}) {
            std::vector<uint32_t> found;
            const float lo[3] = {e[0] - ball, e[1] - ball, e[2] - ball}, hi[3] = {e[0] + ball, e[1] + ball, e[2] + ball};
            index.triangles_in(lo, hi, found);
            bool touches = false;
            for (const uint32_t tri : found) {
                const float* p = index.triangle(tri);
                // All sheets here are flat along an axis or nearly so: the plane says enough.
                const float u[3] = {p[3] - p[0], p[4] - p[1], p[5] - p[2]}, v[3] = {p[6] - p[0], p[7] - p[1], p[8] - p[2]};
                float n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
                const float len = std::hypot(n[0], n[1], n[2]);
                const float d = std::fabs((e[0] - p[0]) * n[0] + (e[1] - p[1]) * n[1] + (e[2] - p[2]) * n[2]) / len;
                if (d < ball) touches = true;
            }
            if (touches) { nearest = std::min(nearest, ball); break; }
        }
        if (i) out = std::max(out, c.distance() - last);
        last = c.distance();
    }
    CHECK_EQ(behind, 0);
    CHECK(nearest > 2.0f);
    CHECK(out < 450 * 1.5f / 60 + 1);
}

CM_TEST(world_follow_camera, at_the_water_the_eye_and_what_it_looks_at_are_on_one_side_of_the_surface) {
    std::vector<float> land;
    floor_at(land, -5000, -5000, 5000, 5000, -2000);
    const auto index = CollisionIndex::from_triangles({}, land);
    const WaterBody water = sea_at(0);
    FollowCamera c(&index, &water);
    c.set_distance(400);
    int split = 0, close = 0;
    for (float pitch = -70; pitch <= 70; pitch += 10) {
        for (float feet = -300; feet <= 60; feet += 7) {
            FollowBody b;
            b.feet[2] = -feet;
            b.moved = true;
            const Look look(20, pitch);
            c.step(b, look.f, 1 / 60.0);
            b.moved = false;
            rest(c, b, look, 0.5);
            const float eye = -c.eye()[2], at = -c.look_at()[2];
            if ((eye > 0) != (at > 0)) ++split;
            if (std::fabs(eye) < FollowCamera::kBall) ++close;
        }
    }
    CHECK_EQ(split, 0);
    CHECK_EQ(close, 0);
    // A dive goes to the other side once, and softly.
    FollowBody b;
    b.moved = true;
    const Look look(0, -10);
    float before[3];
    c.step(b, look.f, 1 / 60.0);
    b.moved = false;
    std::copy(c.eye(), c.eye() + 3, before);
    int crossed = 0;
    float most = 0;
    for (int i = 0; i < 240; ++i) {
        b.feet[2] += 2;
        c.step(b, look.f, 1 / 60.0);
        crossed += (before[2] < 0) != (c.eye()[2] < 0);
        most = std::max(most, away(before, c.eye()));
        std::copy(c.eye(), c.eye() + 3, before);
    }
    CHECK_EQ(crossed, 1);
    CHECK(most < 40);
}

CM_TEST(world_follow_camera, a_hard_landing_dips_the_view_and_a_jump_lifts_it_half_as_fast) {
    std::vector<float> t;
    floor_at(t, -5000, -5000, 5000, 5000, 0);
    const auto index = CollisionIndex::from_triangles({}, t);
    FollowCamera c(&index);
    c.set_distance(100);
    FollowBody b;
    const Look look(0, 0);
    rest(c, b, look);
    const float quiet = -c.look_at()[2];
    b.feet[2] = -150, b.height = 150;
    rest(c, b, look);
    CHECK(std::fabs(-c.look_at()[2] - quiet - 112.5f) < 1);
    b.feet[2] = 0, b.height = 0;
    rest(c, b, look);
    b.landed = 700;
    c.step(b, look.f, 1 / 60.0);
    b.landed = 0;
    float lowest = quiet;
    for (int i = 0; i < 90; ++i) c.step(b, look.f, 1 / 60.0), lowest = std::min(lowest, -c.look_at()[2]);
    CHECK(quiet - lowest > 30);
    CHECK(quiet - lowest < 50);
    CHECK(std::fabs(-c.look_at()[2] - quiet) < 1);
}
