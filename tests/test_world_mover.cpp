/// @file
/// @brief The movers (castlemist/world/mover.h) against the numbers of
///        docs/research/gw2-movement-numbers.md. The nine mounts of the archive are checked
///        in test_ripper_move.cpp; here a mount is made up, with values like the raptor's.

#include "test_framework.h"

#include "castlemist/world/mover.h"

#include <cmath>

using namespace castlemist::world;

namespace {

const float kLevel[3] = {0, 0, 1};

/// A body on flat ground that never ends.
struct Flat {
    FootMover m;
    StepClock clock{kFootStep};
    float x = 0, y = 0, z = 0;   // z is up
    float air = 0, airX = 0;     // of the last time off the ground, to the exact moment
    bool flying = false;

    void go(const FootInput& in, float seconds, int fps = 60) {
        for (int i = 0, n = static_cast<int>(std::lround(seconds * static_cast<float>(fps))); i < n; ++i)
            for (int due = clock.add(1.0 / fps); due > 0; --due) one(in);
    }
    void one(const FootInput& in) {
        m.step(in, flying ? Footing::Air : Footing::Ground, kLevel);
        x += m.moved[0];
        y += m.moved[1];
        if (!flying) return;
        const float before = m.speed[2] + kGravity * clock.step();
        if (z + m.moved[2] <= 0) {
            const float t = (before + std::sqrt(before * before + 2 * kGravity * z)) / kGravity;
            air += t;
            airX += m.speed[0] * t;
            z = 0;
            flying = false;
            m.speed[2] = 0;
            return;
        }
        z += m.moved[2];
        air += clock.step();
        airX += m.moved[0];
    }
    void jump() {
        m.jump();
        flying = true;
        air = airX = 0;
    }
};

FootInput keys(bool f, bool b, bool l, bool r) {
    FootInput in;
    in.forward = f;
    in.back = b;
    in.left = l;
    in.right = r;
    return in;
}

std::shared_ptr<MountPackage> mount() {
    using namespace param;
    auto p = std::make_shared<MountPackage>();
    MountSettings& s = p->settings;
    const auto set = [&s](int id, float low, float top, float value) { s[id] = {low, top, value}; };
    set(kTopSpeed, 0, 1000, 1000);
    set(kForwardTop, 0, 600, 600);
    set(kBackTop, 0, 180, 180);
    set(kSideTop, 0, 100, 100);
    set(kUpTop, 0, 1200, 1200);
    set(kDownTop, 0, 1200, 1200);
    set(kQuickerForward, 0, 600, 600);
    set(kQuickerBack, 0, 270, 270);
    set(kTurnQuicker, 0, 100000, 100000);
    set(kTurnSlower, 0, 100000, 100000);
    set(kTurnTop, 160, 200, 160);
    set(kFrictionForward, 0.05f, 0.05f, 0.05f);
    set(kFrictionBack, 0.05f, 0.05f, 0.05f);
    set(kStopping, 1, 800, 800);
    set(kJumpHeight, 110, 392, 56);   // cut to 110
    set(kFallTop, 0, 1024, 1024);
    set(kPull, 0, 1300, 1300);
    MountCondition walking;
    walking.kind = MountCondition::Walking;
    MountVariant v;
    v.when = {walking};
    v.settings = s;
    MountModifier slow;
    slow.factors = {{kForwardTop, 0.2f, false}};
    v.modifiers = {slow};
    p->variants = {v};
    return p;
}

} // namespace

CM_TEST(world_mover, a_run_starts_and_stops_as_in_the_game) {
    Flat b;
    const FootInput run = keys(true, false, false, false);
    b.one(run);
    CHECK_NEAR(b.m.speed[0], 64.0f, 1e-3);   // at most 1600 in/s2
    b.one(run);
    b.one(run);
    b.one(run);
    CHECK_NEAR(b.m.speed[0], 256.0f, 1e-3);
    b.one(run);
    CHECK_NEAR(b.m.speed[0], 256.0f + 38.0f * 0.95f, 1e-3);   // 0.2 s
    b.go(run, 1.0f);
    CHECK_NEAR(b.m.speed[0], 294.0f, 1e-2);
    b.go({}, 0.4f);
    CHECK_NEAR(b.m.speed[0], 0.0f, 1e-2);
}

CM_TEST(world_mover, each_way_has_its_own_speed) {
    struct Case {
        FootInput in;
        float speed, angle;
    };
    for (const Case& c : {Case{keys(true, false, false, false), 294, 0}, Case{keys(true, false, true, false), 294, 40},
                          Case{keys(true, false, false, true), 294, -40}, Case{keys(false, false, true, false), 180, 90},
                          Case{keys(false, true, false, false), 105, 180}, Case{keys(false, true, true, false), 105, 140},
                          Case{keys(true, true, false, true), 180, -90}, Case{keys(true, true, true, true), 0, 0}}) {
        Flat b;
        b.go(c.in, 1.0f);
        CHECK_NEAR(std::hypot(b.m.speed[0], b.m.speed[1]), c.speed, 1e-2);
        CHECK_NEAR(b.m.speed[0], c.speed * std::cos(c.angle * 0.0174533f), 1e-2);
        CHECK_NEAR(b.m.speed[1], c.speed * std::sin(c.angle * 0.0174533f), 1e-2);
    }
}

CM_TEST(world_mover, a_jump_is_56_inches_high_and_173_long) {
    Flat b;
    const FootInput run = keys(true, false, false, false);
    b.go(run, 1.0f);
    b.jump();
    CHECK_NEAR(b.m.speed[2], 382.0f, 0.5f);
    float high = 0;
    while (b.flying) {
        b.one(run);
        // The top lies between two steps.
        if (b.flying) high = std::max(high, b.z + b.m.speed[2] * std::fabs(b.m.speed[2]) / (-2 * kGravity) * (b.m.speed[2] < 0 ? 1 : 0));
    }
    CHECK_NEAR(high, 56.0f, 0.1f);
    CHECK_NEAR(b.air, 0.587f, 1e-3);
    CHECK_NEAR(b.airX, 173.0f, 0.5f);
}

CM_TEST(world_mover, a_fall_is_at_its_fastest_after_403_inches) {
    FootMover m;
    float fell = 0, slower = 0;
    for (int i = 0; i < 50; ++i) {
        m.step({}, Footing::Air, kLevel);
        fell -= m.moved[2];
        if (m.speed[2] > -1024.0f) slower = fell;
    }
    CHECK_NEAR(m.speed[2], -1024.0f, 1e-3);
    CHECK(slower < 403.3f);
    CHECK(slower > 350.0f);
    // In 2 s: 403 inches to the fastest, then 1024 a second.
    CHECK_NEAR(fell, 403.3f + 1024.0f * (2.0f - 1024.0f / 1300.0f), 0.1f);
}

CM_TEST(world_mover, in_the_air_it_steers_as_on_the_ground) {
    Flat b;
    const FootInput run = keys(true, false, false, false);
    b.go(run, 1.0f);
    b.m.jump();
    b.m.step({}, Footing::Air, kLevel);
    CHECK_NEAR(b.m.speed[0], 294.0f - 64.0f, 1e-2);   // no key: it stops
    for (int i = 0; i < 6; ++i) b.m.step({}, Footing::Air, kLevel);
    CHECK_NEAR(b.m.speed[0], 0.0f, 0.1f);
    FootMover still, ground;
    still.jump();
    for (int i = 0; i < 6; ++i) {
        still.step(run, Footing::Air, kLevel);
        ground.step(run, Footing::Ground, kLevel);
        CHECK_NEAR(still.speed[0], ground.speed[0], 1e-3);
    }
    // Back in the middle of a jump: 105 the other way.
    for (int i = 0; i < 20; ++i) still.step(keys(false, true, false, false), Footing::Air, kLevel);
    CHECK_NEAR(still.speed[0], -105.0f, 0.01f);
}

CM_TEST(world_mover, just_over_an_edge_the_pull_is_three_times_as_strong) {
    FootMover air, edge;
    air.step({}, Footing::Air, kLevel);
    edge.step({}, Footing::Edge, kLevel);
    CHECK_NEAR(air.speed[2], -1300 * 0.04f, 1e-3);
    CHECK_NEAR(edge.speed[2], -3900 * 0.04f, 1e-3);
    CHECK_NEAR(edge.moved[2], -0.5f * 3900 * 0.04f * 0.04f, 1e-3);
}

CM_TEST(world_mover, fifty_degrees_is_the_steepest) {
    CHECK(walkable(std::cos(49.9f * 0.0174533f)));
    CHECK_FALSE(walkable(std::cos(50.1f * 0.0174533f)));
}

CM_TEST(world_mover, every_picture_rate_gives_the_same) {
    float first[3] = {0, 0, 0};
    for (const int fps : {30, 60, 144}) {
        Flat b;
        b.go(keys(true, false, true, false), 1.0f, fps);
        b.jump();
        b.go(keys(true, false, false, false), 1.0f, fps);
        b.go(keys(false, true, false, false), 1.0f, fps);
        const float now[3] = {b.x, b.y, b.air};
        for (int k = 0; k < 3; ++k) {
            if (fps == 30) first[k] = now[k];
            CHECK_NEAR(now[k], first[k], 1e-3);
        }
    }
    const auto p = mount();
    float at30 = 0;
    for (const int fps : {30, 60, 144}) {
        MountMover m(p);
        StepClock clock(MountMover::kStep);
        MountInput in;
        in.forward = 1;
        float x = 0;
        for (int i = 0; i < fps * 3 / 2; ++i)
            for (int due = clock.add(1.0 / fps); due > 0; --due) {
                m.step(in);
                x += m.forward() * clock.step();
            }
        if (fps == 30) at30 = x;
        CHECK_NEAR(x, at30, 0.01f);
    }
}

CM_TEST(world_mover, a_mount_speeds_up_against_friction_and_stops_with_force) {
    const MountNumbers n = mount_numbers(mount());
    CHECK_NEAR(n.forward, 600, 1e-2);
    CHECK_NEAR(n.back, 180, 1e-2);
    CHECK_NEAR(n.walk, 120, 1e-2);
    CHECK_NEAR(n.seconds, 0.99f * 600 / 535, 0.01f);     // 600 - 0.05 x 1300
    CHECK_NEAR(n.stopSeconds, 600.0f / 865, 0.01f);      // 800 + 65
    CHECK_NEAR(n.stopWay, 600.0f * 600 / (2 * 865), 2.0f);
    CHECK_NEAR(n.jump, 110, 0.1f);
}

CM_TEST(world_mover, a_mount_walks_backward_and_brakes_when_you_press_back) {
    // "Backward" friction is for what goes against the keys. It is far more than what the back key adds.
    auto p = mount();
    p->settings[param::kFrictionBack] = {1, 1, 1};
    CHECK_NEAR(mount_numbers(p).back, 180, 1e-2);
    MountMover m(p);
    MountInput run, back;
    run.forward = back.back = 1;
    for (int i = 0; i < 480; ++i) m.step(run);
    for (int i = 0; i < 60; ++i) m.step(back);
    CHECK_NEAR(m.forward(), 600 - 0.25f * (270 + 1300), 1.0f);
}

CM_TEST(world_mover, the_keys_push_some_mounts_only_to_a_limit) {
    auto p = mount();
    p->settings[param::kPushLimited] = {0, 1, 1};
    p->settings[param::kPushTop] = {550, 550, 550};
    CHECK_NEAR(mount_numbers(p).forward, 550, 1e-2);
}

CM_TEST(world_mover, a_mount_can_not_go_sideways_on_the_ground) {
    MountMover m(mount());
    MountInput in;
    in.left = 1;
    for (int i = 0; i < 240; ++i) m.step(in);
    CHECK_NEAR(m.left(), 0, 1e-6);
    CHECK_NEAR(m.forward(), 0, 1e-6);
}

CM_TEST(world_mover, curves_and_factors_count_as_in_the_program) {
    using namespace param;
    const auto p = mount();
    MountModifier m;
    MountCurve half;           // half its range at any speed
    half.input = kSpeed;
    half.output = kForwardTop;
    half.scale = 0;
    half.shiftY = 0.5f;
    m.sets = {half};
    p->always = {m};
    // A new mover has read its curves once.
    CHECK_NEAR(MountMover(p).value(kForwardTop), 300, 1e-3);
    MountCurve full = half;    // two curves: their weighted middle
    full.shiftY = 1.0f;
    full.weight = 3.0f;
    p->always[0].sets = {half, full};
    CHECK_NEAR(MountMover(p).value(kForwardTop), (300 + 3 * 600) / 4.0f, 1e-3);
    MountCurve alone = half;   // a weight under 0 counts alone, before and after others
    alone.shiftY = 0.1f;
    alone.weight = -1.0f;
    p->always[0].sets = {full, alone, half};
    CHECK_NEAR(MountMover(p).value(kForwardTop), 60, 1e-3);
    // A factor of one kind is cut to the range, the other is not.
    p->always[0].sets.clear();
    p->always[0].factors = {{kForwardTop, 1.5f, true}};
    CHECK_NEAR(MountMover(p).value(kForwardTop), 600, 1e-3);
    p->always[0].factors = {{kForwardTop, 1.5f, false}};
    CHECK_NEAR(MountMover(p).value(kForwardTop), 900, 1e-3);
    // The shapes.
    MountCurve c;
    c.kind = 1;
    CHECK_NEAR(c.at(0.5f), 0.5f, 1e-5);
    c.kind = 3;
    c.steepness = 2;
    CHECK_NEAR(c.at(0.5f), 0.25f, 1e-5);
    c.kind = 5;
    CHECK_NEAR(c.at(0.5f), 1.0f, 1e-5);
}
