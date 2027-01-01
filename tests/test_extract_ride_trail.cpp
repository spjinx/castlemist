/// @file
/// @brief What a mount leaves behind: the steps of four feet, prints with a picture of their own, what it stirs up near the
///        ground, what hangs on its moves, and nothing in the air.

#include "test_framework.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/extract/ride_trail.h"
#include "castlemist/native/gw2model.hpp"

#include <cmath>
#include <set>
#include <string>
#include <vector>

using namespace castlemist::extract;
namespace gr = castlemist::granny;

namespace {

uint64_t tok(const char* s) { return castlemist::model::tokenizeBoneName(s); }

constexpr const char* kFeet[4] = {"wristr", "wristl", "ankler", "anklel"};
constexpr const char* kPaws[4] = {"handr", "handl", "ballr", "balll"};

/// A beast with four feet at the corners of a square, all looking ahead (-y). Its list: a step of each foot in "run", dust
/// while it runs, an effect of the jump, one that hangs on a modifier.
struct Beast {
    std::vector<gr::PoseBone> rig;
    std::vector<gr::PoseXform> pose;
    std::shared_ptr<RideMarks> marks = std::make_shared<RideMarks>();
    std::shared_ptr<RideLive> live = std::make_shared<RideLive>();
    std::shared_ptr<WornLive> models = std::make_shared<WornLive>();
    RideTrail trail;
    RideClip clip{tok("run"), 0, 1, 1, 0};
    TrailMap map;
    int ground = ride_ground("snd");
    float above = 0;
    bool grounded = true;
    std::set<std::string> on;
    float moved = 0;

    /// An effect with one model at @p bone. @return its place.
    int effect(const char* bone, double length) {
        WornEffect e;
        e.lengths = {length};
        models->effects.push_back(e);
        marks->effects.push_back({RideShow{.file = 7, .at = tok(bone)}});
        live->shows.push_back({static_cast<int>(models->effects.size()) - 1});
        return static_cast<int>(marks->effects.size()) - 1;
    }
    RideMark& mark(RideMark::What what, const char* in, int first, int last) {
        RideMark& m = marks->marks.emplace_back();
        m.what = what, m.clip = tok(in), m.first = first, m.last = last, m.again = true;
        return m;
    }
    Beast() {
        rig.push_back({"root", -1});
        pose.push_back({});
        for (int i = 0; i < 4; ++i) {
            const float x = i % 2 ? 10.0f : -10.0f, y = i < 2 ? -20.0f : 20.0f;   // its left is +x, ahead is -y
            rig.push_back({kFeet[i], 0});
            rig.push_back({kPaws[i], 0});
            gr::PoseXform foot, paw;
            foot.pos[0] = paw.pos[0] = x;
            foot.pos[1] = y + 3, paw.pos[1] = y;
            pose.push_back(foot), pose.push_back(paw);
        }
        map.ground = [](const std::array<float, 3>&) {
            GroundAt g;
            g.there = true, g.height = 0;
            g.normal[0] = g.normal[1] = 0, g.normal[2] = -1;
            return g;
        };
        RideMarks::ByGround dust, print;
        dust.fill(-1), print.fill(-1);
        dust[static_cast<size_t>(ride_ground("snd"))] = effect("balll", 0.5);
        dust[kRideWater] = effect("balll", 0.5);
        print[static_cast<size_t>(ride_ground("snd"))] = 1;
        marks->dust.push_back(dust);
        marks->prints.push_back(print);
        marks->pictures = {{.file = 1, .side = 5, .ahead = 5}, {.file = 2, .side = 5, .ahead = 7, .mirrored = true, .life = 10}};
        for (int i = 0; i < 4; ++i) {
            RideMark& m = mark(RideMark::What::Step, "run", 5 + 6 * i, 5 + 6 * i);
            m.heel = tok(kFeet[i]), m.ball = tok(kPaws[i]);
            m.by_ground = m.print = 0;
        }
    }
    void go(double seconds) {
        if (!live->marks) {
            live->marks = marks, live->live = models;
            live->material = {0, 1};
            live->picture = std::make_shared<ModelPreview>();
            trail.set(live);
        }
        for (double left = seconds; left > 1e-6; left -= 1 / 60.0) {
            clip.time += 1 / 60.0f;
            if (clip.time > clip.duration) clip.time = std::fmod(clip.time, clip.duration);
            map.at.pos[1] -= moved / 60;
            const std::vector<RideClip> playing{clip};
            RideTrail::Now now;
            now.seconds = 1 / 60.0;
            now.playing = &playing, now.rig = &rig, now.pose = &pose, now.map = &map;
            now.ground = ground, now.above = above, now.grounded = grounded;
            now.on = [this](const std::string& name) { return on.count(name) != 0; };
            trail.step(now);
        }
    }
};

}  // namespace

CM_TEST(extract_ride_trail, the_games_numbers_of_the_ground) {
    CHECK_EQ(ride_ground("crm"), 0);
    CHECK_EQ(ride_ground("snw"), 8);
    CHECK_EQ(ride_ground("wad"), 12);
    CHECK_EQ(ride_ground("cla"), 19);
    CHECK_EQ(ride_ground(""), -1);
    CHECK_EQ(ride_ground("none"), -1);
}

CM_TEST(extract_ride_trail, four_feet_step_and_stay_where_they_were) {
    Beast b;
    b.moved = 300;
    b.go(0.95);
    CHECK_EQ(b.trail.prints().size(), size_t(4));
    const auto p = b.trail.prints();
    if (p.size() != 4) return;
    std::set<float> sides;
    for (const Trail::Print& one : p) {
        sides.insert(one.at[0]);
        CHECK_NEAR(one.ahead[1], -7, 1e-3);   // it looks where the foot does
        CHECK_NEAR(one.side[0], -5, 1e-3);    // and its right edge is at the right, which is -x
        CHECK(one.mirrored);
        CHECK_EQ(one.material, 1);
    }
    CHECK_EQ(sides.size(), size_t(2));
    CHECK_NEAR(p[1].at[1] - p[0].at[1], -300 * 6 / 30.0, 6);   // the right front, then the left front, 6 frames later
    CHECK_EQ(b.trail.left().size(), size_t(2));                // the dust of the first two has run out
    const float was = b.trail.prints()[0].at[1];
    b.go(0.5);
    CHECK_NEAR(b.trail.prints()[0].at[1], was, 1e-4);
    b.go(8);
    CHECK(b.trail.prints().size() > 30);
    b.trail.rest(12);
    CHECK(b.trail.prints().empty());
    CHECK(b.trail.left().empty());
}

CM_TEST(extract_ride_trail, nothing_in_the_air_and_nothing_where_the_game_has_none) {
    Beast b;
    b.grounded = false, b.above = 200;
    b.go(3);
    CHECK(b.trail.prints().empty());
    CHECK(b.trail.left().empty());
    b.grounded = true, b.above = 0;
    b.ground = ride_ground("stn");
    b.go(3);
    CHECK(b.trail.prints().empty());
    CHECK(b.trail.left().empty());
    b.ground = -1;
    b.go(1);
    CHECK(b.trail.left().empty());
    // Water splashes at its surface and keeps no print.
    b.ground = kRideWater;
    b.map.water = -9;
    b.go(0.3);
    CHECK_FALSE(b.trail.left().empty());
    CHECK(b.trail.prints().empty());
    for (const Trail::Left& l : b.trail.left()) CHECK_NEAR(l.at.pos[2], -9, 1e-4);
}

CM_TEST(extract_ride_trail, dust_of_a_run_goes_along_until_it_leaves_the_ground) {
    Beast b;
    b.marks->marks.clear();
    RideMark& m = b.mark(RideMark::What::Ground, "run", -1, -1);
    m.by_ground = 0, m.within = 10, m.loops = m.ends = m.follows = true;
    b.moved = 300;
    b.go(2);
    CHECK_EQ(b.trail.left().size(), size_t(1));
    if (b.trail.left().empty()) return;
    const uint64_t first = b.trail.left()[0].id;
    CHECK(b.trail.left()[0].loop);
    CHECK_NEAR(b.trail.left()[0].at.pos[1], 20 - 600, 6);   // with the bone it hangs on
    b.ground = kRideWater;                                  // another ground, another dust
    b.go(0.05);
    CHECK(b.trail.left().back().id != first);
    b.above = 30;
    b.go(0.05);
    for (const Trail::Left& l : b.trail.left()) {
        CHECK_FALSE(l.follows);
        CHECK_FALSE(l.loop);
        CHECK(l.stop >= 0);
    }
    b.go(1);
    CHECK(b.trail.left().empty());
    b.above = 5;
    b.go(0.05);
    CHECK_EQ(b.trail.left().size(), size_t(1));
}

CM_TEST(extract_ride_trail, an_effect_that_hangs_on_a_move) {
    Beast b;
    b.marks->marks.clear();
    const int glow = b.effect("root", 0.5);
    RideMark& m = b.mark(RideMark::What::Effect, "run", -1, -1);
    m.effect = glow, m.only_with = "drift", m.loops = m.ends = m.follows = true;
    b.go(1);
    CHECK(b.trail.left().empty());
    b.on = {"drift"};
    b.go(1);
    CHECK_EQ(b.trail.left().size(), size_t(1));
    b.on.clear();
    b.go(0.8);
    CHECK(b.trail.left().empty());
}

CM_TEST(extract_ride_trail, a_clip_without_weight_shows_what_asks_for_none) {
    // As the siege turtle's jets: in a clip that runs over the others and moves nothing.
    Beast b;
    b.marks->marks.clear();
    RideMark& jet = b.mark(RideMark::What::Effect, "over", 0, 50);
    jet.effect = b.effect("root", 0.5), jet.only_with = "hop", jet.loops = jet.follows = true;
    RideMark& other = b.mark(RideMark::What::Effect, "over", 0, 50);
    other.effect = b.effect("root", 0.5), other.only_with = "hop", other.loops = other.follows = true, other.least = 0.01f;
    b.clip = {tok("over"), 0, 0, 1 / 30.0f, 0};
    b.on = {"hop"};
    b.go(0.1);
    CHECK_EQ(b.trail.left().size(), size_t(1));
    const uint64_t first = b.trail.left().front().id;
    b.go(0.4);
    CHECK_EQ(b.trail.left().size(), size_t(1));
    CHECK_EQ(b.trail.left().front().id, first);   // a clip that short goes round all the time: still the same jet
}

CM_TEST(extract_ride_trail, one_jump_one_effect) {
    Beast b;
    b.marks->marks.clear();
    const int puff = b.effect("root", 0.2);
    RideMark& m = b.mark(RideMark::What::Effect, "jump", 0, -1);
    m.effect = puff, m.again = false, m.follows = true, m.least = 0.01f;
    b.clip = {tok("jump"), -1 / 60.0f, 1, 1, 0};
    std::set<uint64_t> seen;
    const auto watch = [&](double seconds) {
        for (double t = 0; t < seconds; t += 1 / 60.0) {
            b.go(1 / 60.0);
            for (const Trail::Left& l : b.trail.left()) seen.insert(l.id);
        }
    };
    watch(0.5);
    CHECK_EQ(seen.size(), size_t(1));
    b.clip.time = 0;   // it jumps once more before the clip is through: the clip goes back
    watch(0.1);
    CHECK_EQ(seen.size(), size_t(2));
}

CM_TEST(extract_ride_trail, two_clips_in_a_mix_step_once) {
    Beast b;
    for (RideMark& m : b.marks->marks) m.blocks = {{1, 0.3f}};
    b.marks->marks.resize(1);
    b.marks->marks.push_back(b.marks->marks[0]);
    b.marks->marks.back().clip = tok("sprint");
    b.go(1 / 60.0);
    std::vector<RideClip> both{{tok("run"), 0, 0.5f, 1, 0}, {tok("sprint"), 0, 0.5f, 1, 0}};
    for (int i = 0; i < 50; ++i) {
        for (RideClip& c : both) c.time += 1 / 60.0f;
        RideTrail::Now now;
        now.seconds = 1 / 60.0;
        now.playing = &both, now.rig = &b.rig, now.pose = &b.pose, now.map = &b.map;
        now.ground = b.ground, now.grounded = true;
        b.trail.step(now);
    }
    CHECK_EQ(b.trail.prints().size(), size_t(1));
}
