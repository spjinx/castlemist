/// @file
/// @brief The traveler (castlemist/world/travel.h) on made-up ground: glider, mounts, water, walls
///        and the way back to the feet. The mounts here are made up, all the same but for the ones
///        that fly; the game's own are checked in test_ripper_move.cpp.

#include "test_framework.h"

#include "castlemist/world/travel.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

using namespace castlemist::world;

namespace {

/// Two triangles from three corners; up is positive here.
void sheet(std::vector<float>& t, const float (&a)[3], const float (&b)[3], const float (&c)[3], const float (&d)[3]) {
    for (const float* p : {a, b, c, a, c, d})
        for (int k = 0; k < 3; ++k) t.push_back(k == 2 ? -p[k] : p[k]);
}
void floor_at(std::vector<float>& t, float x0, float y0, float x1, float y1, float up) {
    sheet(t, {x0, y0, up}, {x1, y0, up}, {x1, y1, up}, {x0, y1, up});
}
/// A wall without thickness, across the way east.
void wall_at(std::vector<float>& t, float x, float low, float high) {
    sheet(t, {x, -5000, low}, {x, 5000, low}, {x, 5000, high}, {x, -5000, high});
}

MountSettings made_up() {
    using namespace param;
    MountSettings s;
    const auto set = [&s](int id, float low, float top, float value) { s[id] = {low, top, value}; };
    set(kTopSpeed, 0, 3000, 3000);
    set(kForwardTop, 0, 600, 600);
    set(kBackTop, 0, 180, 180);
    set(kSideTop, 0, 100, 100);
    set(kUpTop, 0, 2000, 2000);
    set(kDownTop, 0, 2000, 2000);
    set(kKept, 10000, 10000, 10000);
    set(kQuickerForward, 0, 600, 600);
    set(kQuickerBack, 0, 270, 270);
    set(kTurnQuicker, 0, 100000, 100000);
    set(kTurnSlower, 0, 100000, 100000);
    set(kTurnTop, 160, 200, 160);
    set(kFrictionForward, 0.05f, 0.05f, 0.05f);
    set(kFrictionBack, 0.05f, 0.05f, 0.05f);
    set(kFrictionSide, 1, 1, 1);
    set(kStopping, 1, 800, 800);
    set(kJumpHeight, 110, 392, 110);
    set(kFallTop, 0, 1024, 1024);
    set(kPull, 0, 1300, 1300);
    set(kPitchUpTop, 0, 50, 50);
    set(kPitchDownTop, 0, 70, 70);
    set(kPitchControl, 0, 1, 0);
    set(kPullAlong, 0, 1, 1);
    set(kPullAcross, 0, 1, 1);
    set(kHoverHeight, 0, 270, 90);
    return s;
}

MountCondition in_place(MountPlace place) {
    MountCondition c;
    c.kind = MountCondition::Place;
    c.place = static_cast<uint32_t>(place);
    return c;
}

std::shared_ptr<const TravelKit> kit() {
    static const std::shared_ptr<const TravelKit> made = [] {
        auto k = std::make_shared<TravelKit>();
        auto runs = std::make_shared<MountPackage>();
        runs->settings = made_up();
        auto flies = std::make_shared<MountPackage>(*runs);
        MountVariant v;
        MountCondition air;
        air.kind = MountCondition::Or;
        air.of = {in_place(MountPlace::Jumping), in_place(MountPlace::Falling)};
        v.when = {air};
        v.settings = made_up();
        v.settings[param::kPitchControl].value = 1;
        v.settings[param::kFallTop].value = 150;
        v.settings[param::kForwardTop] = {0, 2000, 900};
        v.settings[param::kPull].value = 500;
        v.settings[param::kUpTop].value = 400;
        flies->variants = {v};
        for (int r = 1; r < kRides; ++r) {
            const bool wings = static_cast<Ride>(r) == Ride::Griffon || static_cast<Ride>(r) == Ride::Skyscale;
            k->mounts[static_cast<size_t>(r)] = {wings ? flies : runs, 20.0f};
        }
        // What the moves put on: a few of them, by the game's names.
        const auto add = [&k](const char* name, std::vector<MountFactor> factors) {
            MountModifier m;
            m.name = name;
            m.factors = std::move(factors);
            k->modifiers[name] = m;
        };
        add("+ILhx.80CmU", {{param::kForwardTop, 4, false}, {param::kTopSpeed, 4, false}, {param::kQuickerForward, 35, false}, {param::kPull, 0, false}});
        add("L3J6E.9ex6i", {{param::kForwardTop, 2.6f, false}});
        add("6Hmw8.H6Xhv", {{param::kHoverHeight, 3, false}});
        add("soUQE.70G8m", {{param::kPull, 0, false}, {param::kQuickerForward, 0, false}});
        return k;
    }();
    return made;
}

struct Trip {
    CollisionIndex index;
    WaterBody water;
    Traveler t;
    TravelInput in;
    float highest = -1e9f, farthest = -1e9f;
    bool recovered = false, splashed = false;

    explicit Trip(const std::vector<float>& things, const std::vector<float>& ground = {}, float sea = NAN)
        : index(CollisionIndex::from_triangles(things, ground)), water(sea_at(sea)), t(&index, &water) {
        t.equip(kit());
    }
    static WaterBody sea_at(float up) {
        WaterBody b;
        Water w;
        w.hasHavkSurfaceZ = std::isfinite(up);
        w.havkFlags = 1;
        w.havkSurfaceZ = -up;
        b.set(w);
        return b;
    }
    void stand(float x, float y, float up) {
        const float at[3] = {x, y, -up};
        CHECK(t.stand(at));
    }
    void hang(float x, float y, float up) {
        const float at[3] = {x, y, -up};
        t.hang(at);
    }
    void go(float seconds, int fps = 25) {
        for (int i = 0, n = static_cast<int>(std::lround(seconds * static_cast<float>(fps))); i < n; ++i) {
            const WalkResult r = t.step(in, 1.0 / fps);
            recovered = recovered || r.recovered;
            splashed = splashed || r.splashed;
            const TravelNow now = t.now();
            highest = std::max(highest, -now.feet[2]);
            farthest = std::max(farthest, now.feet[0]);
        }
    }
    void press(bool TravelInput::*key, float seconds) {
        in.*key = true;
        go(seconds);
        in.*key = false;
    }
    float up() const { return -t.now().feet[2]; }
};

std::vector<float> plain() {
    std::vector<float> g;
    floor_at(g, -40000, -40000, 40000, 40000, 0);
    return g;
}

const Ride kAll[] = {Ride::Raptor, Ride::Springer, Ride::Skimmer, Ride::Jackal, Ride::Griffon,
                     Ride::Beetle, Ride::Warclaw, Ride::Skyscale, Ride::Turtle};

} // namespace

CM_TEST(world_travel, thirty_and_144_pictures_a_second_give_the_same) {
    const std::vector<float> ground = plain();
    for (const Ride ride : {Ride::Foot, Ride::Raptor, Ride::Springer, Ride::Skimmer, Ride::Jackal, Ride::Griffon, Ride::Beetle, Ride::Warclaw,
                            Ride::Skyscale, Ride::Turtle}) {
        TravelNow first;
        for (const int fps : {30, 144}) {
            Trip a({}, ground);
            a.stand(0, 0, 0);
            CHECK(a.t.ride(ride));
            a.in.foot.forward = true;
            a.go(1.0f, fps);
            a.in.jump = true;
            a.go(1.0f, fps);
            a.in.jump = false;
            a.in.foot.left = true;
            a.go(0.5f, fps);
            a.in.jump = a.in.move = true;
            a.in.pitch = -30;
            a.go(0.5f, fps);
            a.in = {};
            a.go(1.0f, fps);
            const TravelNow n = a.t.now();
            if (fps == 30) first = n;
            for (int k = 0; k < 3; ++k) CHECK_NEAR(n.feet[k], first.feet[k], 0.05f);
            CHECK_NEAR(n.heading, first.heading, 0.01f);
            CHECK_NEAR(n.bar[0], first.bar[0], 1e-4f);
        }
    }
}

CM_TEST(world_travel, the_glider_sinks_110_and_goes_294) {
    Trip a({}, plain());
    a.hang(0, 0, 3000);
    a.go(0.2f);
    a.press(&TravelInput::jump, 0.08f);
    CHECK(a.t.now().doing == Doing::Gliding);
    a.go(5.0f);
    CHECK_NEAR(a.t.now().up, -110.0f, 1.0f);
    CHECK_NEAR(a.t.now().speed, 294.0f, 3.0f);
    a.in.foot.forward = true;
    a.go(4.0f);
    CHECK_NEAR(a.t.now().speed, 390.0f, 1.0f);
    a.in.foot.forward = false;
    a.in.foot.back = true;
    a.go(4.0f);
    CHECK_NEAR(a.t.now().speed, 80.0f, 2.0f);
    // It turns to where one looks.
    a.in.foot.look[0] = 0;
    a.in.foot.look[1] = 1;
    a.go(1.0f);
    CHECK_NEAR(a.t.now().heading, 90.0f, 0.5f);
    // The key closes it, and it opens again.
    a.in.foot.back = false;
    a.press(&TravelInput::jump, 0.08f);
    CHECK(a.t.now().doing == Doing::Falling);
    a.go(0.2f);
    a.press(&TravelInput::jump, 0.08f);
    CHECK(a.t.now().doing == Doing::Gliding);
    a.go(20.0f);
    CHECK(a.t.now().grounded);
    CHECK(a.t.now().doing == Doing::Standing);
}

CM_TEST(world_travel, no_move_passes_a_thin_wall) {
    std::vector<float> things;
    wall_at(things, 1000, 0, 6000);
    for (const Ride ride : kAll) {
        Trip a(things, plain());
        a.stand(700, 0, 0);
        CHECK(a.t.ride(ride));
        a.in.foot.forward = true;
        for (int i = 0; i < 8; ++i) {
            a.press(i % 2 ? &TravelInput::move : &TravelInput::jump, 0.6f);
            a.go(0.2f);
        }
        a.in.down = true;
        a.go(1.0f);
        CHECK(a.farthest > 900);
        CHECK(a.farthest <= 1000 - 24);
    }
}

CM_TEST(world_travel, no_move_passes_a_ceiling_or_the_ground) {
    std::vector<float> things;
    floor_at(things, -5000, -5000, 5000, 5000, 300);
    for (const Ride ride : kAll) {
        Trip a(things, plain());
        const float under[3] = {0, 0, -1};
        a.t.hang(under);
        a.go(0.2f);
        CHECK(a.t.ride(ride));
        for (int i = 0; i < 3; ++i) {
            a.press(&TravelInput::jump, 1.2f);
            a.go(1.0f);
        }
        a.in.down = true;
        a.go(2.0f);
        CHECK(a.highest > 50);
        CHECK(a.highest <= 300 - 70);
        CHECK(a.up() > -1);
    }
}

CM_TEST(world_travel, water_stops_a_fall_and_a_mount_that_can_not_swim_is_left) {
    for (const Ride ride : {Ride::Foot, Ride::Raptor, Ride::Griffon}) {
        Trip a({}, plain(), 2000);
        a.hang(0, 0, 2500);
        CHECK(a.t.ride(ride));
        a.go(6.0f);
        CHECK(a.splashed);
        CHECK(a.t.riding() == Ride::Foot);
        CHECK(a.t.now().doing == Doing::Swimming);
        CHECK_NEAR(a.up(), 2000 - 44, 3.0f);   // the feet float 41.6 to 46.4 under the surface
    }
    // Down with one key, up with the other.
    Trip a({}, plain(), 2000);
    a.hang(0, 0, 1990);
    a.go(1.0f);
    a.press(&TravelInput::down, 3.0f);
    CHECK(a.up() < 1300);
    CHECK(a.t.now().place == MountPlace::UnderWater);
    a.press(&TravelInput::jump, 4.0f);
    CHECK_NEAR(a.up(), 2000 - 42, 3.0f);
}

CM_TEST(world_travel, a_swimmer_walks_ashore) {
    std::vector<float> ground;
    floor_at(ground, -5000, -5000, 0, 5000, 0);
    sheet(ground, {0, -5000, 0}, {2000, -5000, 600}, {2000, 5000, 600}, {0, 5000, 0});
    Trip a({}, ground, 300);
    a.hang(-500, 0, 290);
    a.in.foot.forward = true;
    a.go(7.0f);
    CHECK(a.t.now().grounded);
    CHECK(a.up() > 300);
    CHECK_FALSE(a.recovered);
}

CM_TEST(world_travel, the_skimmer_floats_over_water_and_dives) {
    Trip a({}, plain(), 2000);
    a.hang(0, 0, 2300);
    CHECK(a.t.ride(Ride::Skimmer));
    a.in.foot.forward = true;
    a.go(3.0f);
    CHECK(a.t.now().place == MountPlace::OnWater);
    CHECK_NEAR(a.up(), 2090.0f, 3.0f);
    CHECK_NEAR(a.t.now().speed, 600.0f, 1.0f);
    a.press(&TravelInput::jump, 1.5f);
    CHECK(a.up() > 2200);
    CHECK(a.t.now().bar[0] < 0.8f);
    a.in.foot.forward = false;
    a.go(3.0f);
    a.press(&TravelInput::down, 0.2f);
    a.go(1.5f);
    CHECK(a.t.now().place == MountPlace::UnderWater);
    CHECK(a.up() < 1950);
    CHECK(a.t.riding() == Ride::Skimmer);
}

CM_TEST(world_travel, a_skiff_needs_water) {
    Trip dry({}, plain());
    dry.stand(0, 0, 0);
    CHECK_FALSE(dry.t.ride(Ride::Skiff));
    CHECK(dry.t.riding() == Ride::Foot);
    Trip a({}, plain(), 2000);
    a.hang(0, 0, 1990);
    a.go(1.0f);
    CHECK(a.t.ride(Ride::Skiff));
    a.in.foot.forward = true;
    a.go(3.0f);
    CHECK_NEAR(a.up(), 2000.0f, 1.0f);   // its deck is dry
    CHECK(a.t.now().feet[0] > 500);
}

CM_TEST(world_travel, the_moves_cost_energy_that_comes_back) {
    const std::vector<float> ground = plain();
    Trip a({}, ground);
    a.stand(0, 0, 0);
    CHECK(a.t.now().bar[0] < 0);   // on foot there is none
    CHECK(a.t.ride(Ride::Jackal));
    CHECK_NEAR(a.t.now().bar[0], 1.0f, 1e-3f);
    const float before = a.t.now().feet[0];
    a.press(&TravelInput::move, 0.08f);
    a.go(0.8f);
    CHECK(a.t.now().feet[0] - before > 400);   // forward without another key
    CHECK(a.t.now().bar[0] < 0.9f);
    a.go(4.0f);
    CHECK_NEAR(a.t.now().bar[0], 1.0f, 1e-3f);
    // A springer: 800 and 9.3 for each point of energy, straight up.
    Trip s({}, ground);
    s.stand(0, 0, 0);
    CHECK(s.t.ride(Ride::Springer));
    s.press(&TravelInput::jump, 1.0f);
    s.go(3.0f);
    CHECK_NEAR(s.highest, 1730.0f * 1730.0f / 2600.0f, 3.0f);
}

CM_TEST(world_travel, a_skyscale_clings_to_a_wall_and_rises_no_higher_than_its_limit) {
    std::vector<float> things;
    wall_at(things, 1000, 0, 9000);
    Trip a(things, plain());
    a.stand(700, 0, 0);
    CHECK(a.t.ride(Ride::Skyscale));
    a.in.jump = true;
    a.go(12.0f);
    // 110 of the jump, a moment up, then no push beyond 1350: the rest is what 400 a second still carry it.
    CHECK(a.highest > 1000);
    CHECK(a.highest < 110 + 250 + 1350 + 160);
    a.in.jump = false;
    a.in.foot.forward = true;
    a.go(3.0f);
    CHECK(a.t.now().doing == Doing::Climbing);
    const float hangs = a.up();
    a.go(1.0f);
    CHECK_NEAR(a.up(), hangs, 1.0f);
    a.press(&TravelInput::jump, 0.6f);   // a leap up the wall
    a.go(0.5f);
    CHECK(a.up() > hangs + 80);
}

CM_TEST(world_travel, one_key_leads_back_to_the_feet_at_once) {
    for (const Ride ride : kAll) {
        Trip a({}, plain());
        a.stand(0, 0, 0);
        CHECK(a.t.ride(ride));
        a.in.foot.forward = true;
        a.press(&TravelInput::jump, 0.7f);
        CHECK(a.t.ride(Ride::Foot));
        CHECK(a.t.riding() == Ride::Foot);
        CHECK(a.t.now().bar[0] < 0);
        a.in = {};
        a.go(4.0f);
        CHECK(a.t.now().grounded);
        CHECK(a.t.now().doing == Doing::Standing);
        CHECK_NEAR(a.up(), 1.6f, 1.0f);
    }
}

CM_TEST(world_travel, who_falls_out_of_the_world_stands_where_it_last_stood) {
    std::vector<float> ground;
    floor_at(ground, -400, -400, 400, 400, 0);
    for (const Ride ride : {Ride::Foot, Ride::Raptor, Ride::Beetle, Ride::Griffon, Ride::Skyscale}) {
        Trip a({}, ground);
        a.stand(0, 0, 0);
        CHECK(a.t.ride(ride));
        a.in.foot.forward = true;
        for (int i = 0; i < 500 && !a.recovered; ++i) a.go(0.04f);
        CHECK(a.recovered);
        a.in = {};
        a.go(1.0f);
        CHECK(a.t.now().grounded);
        CHECK(std::fabs(a.t.now().feet[0]) < 430);
        CHECK(a.t.riding() == ride);
    }
}

CM_TEST(world_travel, a_mount_the_archive_lacks_can_not_be_ridden) {
    Trip a({}, plain());
    a.stand(0, 0, 0);
    a.t.equip(nullptr);
    CHECK_FALSE(a.t.ride(Ride::Raptor));
    CHECK(a.t.ride(Ride::Foot));
    a.t.equip(std::make_shared<TravelKit>());
    CHECK_FALSE(a.t.ride(Ride::Raptor));
    a.in.foot.forward = true;
    a.go(1.0f);
    CHECK(a.t.now().feet[0] > 200);
    CHECK_EQ(std::string(ride_name(Ride::Beetle)), std::string("Roller beetle"));
    CHECK_EQ(std::string(doing_name(Doing::Dashing)), std::string("dashing"));
}

CM_TEST(world_travel, nobody_gets_over_the_border_of_the_map) {
    const float lo[2] = {-3000, -3000}, hi[2] = {3000, 3000};
    for (const Ride ride : {Ride::Foot, Ride::Raptor, Ride::Beetle, Ride::Griffon}) {
        Trip a({}, plain());
        a.t.border(lo, hi);
        a.stand(2000, 0, 0);
        CHECK(a.t.ride(ride));
        a.in.foot.forward = true;
        for (int i = 0; i < 250; ++i) {
            a.in.jump = i % 20 < 10;
            a.go(0.04f);
            CHECK(a.t.now().feet[0] <= 3000 - 128 + 0.01f);
        }
        CHECK_NEAR(a.t.now().feet[0], 3000 - 128, 1.0f);   // held there, and not put back
        CHECK_FALSE(a.recovered);
    }
}

CM_TEST(world_travel, who_swims_below_the_ground_of_the_map_is_put_back) {
    // The ground ends in the air over a sea without a bottom.
    std::vector<float> ground;
    floor_at(ground, -2000, -2000, 400, 2000, 500);
    Trip a({}, ground, 0.0f);
    a.stand(300, 0, 500);
    a.in.foot.forward = true;
    a.go(3.0f);
    CHECK_FALSE(a.recovered);   // beside it, it may swim
    CHECK(a.t.now().doing == Doing::Swimming);
    a.in.foot.look[0] = -1;
    a.in.foot.look[1] = 0;
    for (int i = 0; i < 250 && !a.recovered; ++i) a.go(0.04f);
    CHECK(a.recovered);
    a.in = {};
    a.go(1.0f);
    CHECK(a.t.now().feet[0] > 400 || a.t.now().grounded);
}

CM_TEST(world_travel, put_between_two_walls_it_comes_out_on_top) {
    std::vector<float> things;
    wall_at(things, -14, 0, 180);
    wall_at(things, 14, 0, 180);
    Trip a(things, plain());
    const float at[3] = {0, 0, 0};
    a.t.hang(at);
    a.go(0.04f);
    a.go(0.04f);
    const TravelNow now = a.t.now();
    CHECK(std::fabs(now.feet[0]) < 60);
    CHECK(-now.feet[2] > 100);   // over them, and not through one of them
}

// The siege turtle shakes the view as it lands after its hop, and as it gets into deep water and out. No other mount does.
CM_TEST(world_travel, the_turtle_shakes_the_view) {
    for (const Ride ride : {Ride::Turtle, Ride::Raptor}) {
        Trip a({}, plain());
        a.stand(0, 0, 0);
        CHECK(a.t.ride(ride));
        a.go(0.5f);
        CHECK_EQ(a.t.now().shakes, 0u);
        a.press(&TravelInput::jump, 0.08f);
        a.go(3.0f);
        CHECK(a.t.now().grounded);
        CHECK_EQ(a.t.now().shakes, ride == Ride::Turtle ? 1u : 0u);
    }
    // From the beach down into the sea and back.
    std::vector<float> ground;
    floor_at(ground, -3000, -2000, 0, 2000, 10);
    sheet(ground, {0, -2000, 10}, {600, -2000, -200}, {600, 2000, -200}, {0, 2000, 10});
    floor_at(ground, 600, -2000, 6000, 2000, -200);
    Trip a({}, ground, 0.0f);
    a.stand(-200, 0, 10);
    CHECK(a.t.ride(Ride::Turtle));
    a.in.foot.forward = true;
    for (int i = 0; i < 200 && a.t.now().feet[0] < 700; ++i) a.go(0.04f);
    CHECK(a.t.now().feet[0] >= 700);
    CHECK_EQ(a.t.now().shakes, 1u);
    a.in.foot.look[0] = -1, a.in.foot.look[1] = 0;
    for (int i = 0; i < 400 && a.t.now().feet[0] > -100; ++i) a.go(0.04f);
    CHECK(a.t.now().feet[0] <= -100);
    CHECK_EQ(a.t.now().shakes, 2u);
    // Another mount starts at nothing.
    CHECK(a.t.ride(Ride::Foot));
    CHECK_EQ(a.t.now().shakes, 0u);
}
