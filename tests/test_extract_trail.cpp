/// @file
/// @brief What a character leaves behind (castlemist/extract/trail.h), on a made-up walker: which foot leaves what, where,
///        and how it goes back under a character that walks on the spot.

#include "test_framework.h"

#include "castlemist/extract/trail.h"
#include "castlemist/format/content_map.h"
#include "castlemist/native/gw2model.hpp"

#include <algorithm>
#include <cmath>

using namespace castlemist::extract;
namespace gr = castlemist::granny;

namespace {

uint64_t tok(const char* s) { return castlemist::model::tokenizeBoneName(s); }

/// Two feet, eight units apart, and two hands. It looks along x; its right side is y.
struct Walker {
    static constexpr float kLeft[3] = {0, -4, 0}, kRight[3] = {0, 4, 0}, kToes[3] = {5, 0, 0}, kHand[3] = {0, 10, -40};
    std::vector<gr::PoseBone> rig{{"root", -1},        {"anklel", 0, kLeft}, {"actionpoint:BallL", 1, kToes}, {"bone:AnkleR", 0, kRight}, {"ballr", 3, kToes},
                                  {"lefthand", 0, kHand}, {"righthand", 0, kHand}};
    gr::Anim walk;
    Walker() {
        walk.duration = 1;
        walk.moveSpeed = 100;
        // Down for half of the round, and in that time 40 back.
        walk.tracks = {foot("anklel", -4, {0, 0.5f, 1}, {20, -20, 20}), foot("bone:AnkleR", 4, {0, 0.5f, 1}, {-20, 20, -20})};
        walk.marks = {{tok("lfootdown"), 0.02f}, {tok("lfootup"), 0.48f}, {tok("rfootdown"), 0.52f}, {tok("rfootup"), 0.98f}};
    }
    static gr::Track foot(const char* bone, float y, std::vector<float> at, const std::vector<float>& x) {
        gr::Track t;
        t.name = bone;
        t.pos.fmt = gr::F_K32fC32f;
        t.pos.dim = 3;
        t.pos.degree = 1;
        t.pos.knots = std::move(at);
        for (const float v : x) t.pos.controls.insert(t.pos.controls.end(), {v, y, 0});
        return t;
    }
};

WornEffect effect(WornEffect::By by, uint32_t file) {
    WornEffect e;
    e.by = by;
    e.file = file;
    e.lengths = {0.5};
    return e;
}

struct Run {
    Walker w;
    Trail trail;
    std::shared_ptr<WornLive> live = std::make_shared<WornLive>();
    float t = 0;
    StepGround ground = StepGround::Sand;
    uint64_t clip = 0;
    void go(double seconds, float rate = 1) {
        constexpr double kStep = 1 / 60.0;
        for (double left = seconds; left > 1e-6; left -= kStep) {
            t = std::fmod(t + static_cast<float>(kStep) * rate, w.walk.duration);
            std::vector<gr::PoseXform> pose;
            gr::composePose(w.rig, &w.walk, t, pose);
            const std::vector<TrailClip> playing{{&w.walk, t, 1}};
            Trail::Now now;
            now.seconds = kStep;
            now.playing = &playing;
            now.body_clip = clip;
            now.rig = &w.rig;
            now.pose = &pose;
            now.ground = ground;
            trail.step(now);
        }
    }
};

std::shared_ptr<WornPrints> prints() {
    auto p = std::make_shared<WornPrints>();
    p->half = 6;
    return p;
}

}  // namespace

CM_TEST(extract_trail, the_grounds_and_their_words) {
    CHECK(step_ground_of("drt") == StepGround::Dirt);
    CHECK(step_ground_of("snw") == StepGround::Snow);
    CHECK(step_ground_of("stn") == StepGround::Other);
    CHECK(keeps_prints(StepGround::Grass));
    CHECK_FALSE(keeps_prints(StepGround::Water));
    CHECK_FALSE(keeps_prints(StepGround::Other));
    set_step_ground("mud");
    CHECK(step_ground() == StepGround::Mud);
    set_step_ground("drt");
}

CM_TEST(extract_trail, the_ground_goes_back_under_a_foot_that_is_down) {
    Walker w;
    const auto v = ground_velocity(w.walk, w.rig);
    CHECK_NEAR(v[0], -100, 1e-2);
    CHECK_NEAR(v[1], 0, 1e-2);
    w.walk.moveSpeed = 0;   // a dance: it does not go anywhere
    CHECK_NEAR(ground_velocity(w.walk, w.rig)[0], 0, 1e-6);
    w.walk.moveSpeed = 100;
    w.walk.marks.clear();
    CHECK_NEAR(ground_velocity(w.walk, w.rig)[0], 0, 1e-6);
}

CM_TEST(extract_trail, dust_of_the_ground_at_each_step) {
    Run r;
    r.live->effects = {effect(WornEffect::By::Dust, 1), effect(WornEffect::By::Dust, 2)};
    r.live->effects[0].ground = static_cast<uint8_t>(StepGround::Sand);
    r.live->effects[1].ground = static_cast<uint8_t>(StepGround::Snow);
    r.live->effects[0].lengths = {0.6};
    r.trail.set(r.live);
    r.go(0.1);
    CHECK_EQ(r.trail.left().size(), size_t(1));
    if (r.trail.left().empty()) return;
    CHECK_EQ(r.trail.left()[0].effect, size_t(0));
    CHECK_NEAR(r.trail.left()[0].at.pos[1], -4, 1e-3);   // the left ball
    r.go(0.45);
    CHECK_EQ(r.trail.left().size(), size_t(2));
    r.go(2);
    CHECK(r.trail.left().size() <= 2);   // each ends with its clip
    r.ground = StepGround::Other;
    r.go(1.2);
    CHECK(r.trail.left().empty());
}

CM_TEST(extract_trail, a_weapons_own_step_goes_first_and_the_main_hands_before) {
    Run r;
    r.live->effects = {effect(WornEffect::By::Dust, 1), effect(WornEffect::By::Step, 2), effect(WornEffect::By::Step, 3)};
    r.live->effects[0].ground = static_cast<uint8_t>(StepGround::Sand);
    r.live->effects[1].off_hand = true;
    r.live->effects[2].stays = true;
    r.live->prints = prints();
    r.trail.set(r.live);
    r.go(0.6);
    CHECK_EQ(r.trail.left().size(), size_t(1));   // the first one is over
    r.go(0.1);
    for (const Trail::Left& l : r.trail.left()) CHECK_EQ(l.effect, size_t(2));
    CHECK(r.trail.prints().empty());
    r.live = std::make_shared<WornLive>(*r.live);
    r.live->effects.pop_back();
    r.trail.set(r.live);
    CHECK(r.trail.left().empty());   // its weapon is gone
    r.go(0.5);
    CHECK(!r.trail.left().empty() && r.trail.left().back().effect == 1);
}

CM_TEST(extract_trail, what_stays_goes_back_with_the_ground) {
    Run r;
    r.live->effects = {effect(WornEffect::By::Step, 1)};
    r.live->effects[0].stays = true;
    r.live->effects[0].lengths = {0.9};
    r.trail.set(r.live);
    r.go(0.1);
    CHECK_EQ(r.trail.left().size(), size_t(1));
    if (r.trail.left().empty()) return;
    const float x = r.trail.left()[0].at.pos[0], gone = r.trail.travelled()[0];
    r.go(0.3);
    CHECK_NEAR(r.trail.left()[0].at.pos[0], x - 30, 0.1);
    CHECK_NEAR(r.trail.travelled()[0], gone - 30, 0.1);
    r.go(0);   // nothing moves while the clip stands
    CHECK_NEAR(r.trail.left()[0].at.pos[0], x - 30, 0.1);
}

CM_TEST(extract_trail, prints_lie_on_the_ground_and_fade) {
    Run r;
    r.live->prints = prints();
    r.trail.set(r.live);
    r.go(1.0);
    std::vector<Trail::Print> p = r.trail.prints();
    CHECK_EQ(p.size(), size_t(2));
    if (p.size() != 2) return;
    CHECK(p[0].mirrored && !p[1].mirrored);
    CHECK_NEAR(p[1].ahead[0], 6, 1e-3);
    CHECK_NEAR(p[1].side[1], 6, 1e-3);   // to the right
    CHECK(p[0].at[2] < 0 && p[0].at[2] > -1);
    CHECK_NEAR(p[0].at[0], -20 + 5 - 100 * 0.52, 5);   // left where the foot went up, then half a round of ground
    CHECK_NEAR(p[0].strength, 1, 1e-6);
    r.go(8);
    CHECK_EQ(r.trail.prints().size(), size_t(18));
    r.go(6);
    CHECK(r.trail.prints().size() <= 22);   // the oldest are gone after 10 to 11 seconds
    r.ground = StepGround::Water;
    r.go(11.5);
    CHECK(r.trail.prints().empty());
    CHECK_FALSE(r.trail.any());
    CHECK_NEAR(r.trail.travelled()[0], 0, 1e-6);
}

CM_TEST(extract_trail, feet_on_the_spot_leave_one_print_each) {
    Run r;
    r.w.walk.moveSpeed = 0;
    r.live->prints = prints();
    r.trail.set(r.live);
    r.go(5);
    CHECK_EQ(r.trail.prints().size(), size_t(2));
}

CM_TEST(extract_trail, an_emotes_effects_play_with_its_clip) {
    Run r;
    r.w.walk.moveSpeed = 0;
    r.live->effects = {effect(WornEffect::By::Emote, 1), effect(WornEffect::By::Emote, 2)};
    for (WornEffect& e : r.live->effects) e.emote = tok("wave");
    r.live->effects[0].when = 4;   // once
    r.live->effects[0].offset = {1, 2, 3};
    r.trail.set(r.live);
    r.clip = tok("idle");
    r.go(0.5);
    CHECK(r.trail.left().empty());
    r.clip = tok("wave") | kClipLoop;
    r.t = 0;
    r.go(0.2);
    CHECK_EQ(r.trail.left().size(), size_t(2));
    if (r.trail.left().size() != 2) return;
    CHECK_NEAR(r.trail.left()[0].at.pos[2], 3, 1e-4);
    const uint64_t once = r.trail.left()[0].id, lasts = r.trail.left()[1].id;
    r.go(1);
    const auto has = [&](uint64_t id) { return std::any_of(r.trail.left().begin(), r.trail.left().end(), [&](const Trail::Left& l) { return l.id == id; }); };
    CHECK(has(lasts) && !has(once));   // the next round began: the short one again, the long one still
    CHECK_EQ(r.trail.left().size(), size_t(2));
    r.clip = tok("idle");
    r.go(0.1);
    CHECK(has(lasts));
    r.go(1);
    CHECK(r.trail.left().empty());
}

CM_TEST(extract_trail, one_that_fades_is_gone_soon_after_its_emote) {
    Run r;
    r.w.walk.moveSpeed = 0;
    r.live->effects = {effect(WornEffect::By::Emote, 1), effect(WornEffect::By::Emote, 2)};
    for (WornEffect& e : r.live->effects) e.emote = tok("wave"), e.lengths = {3};
    r.live->effects[0].fades = true;
    r.trail.set(r.live);
    r.clip = tok("wave") | kClipLoop;
    r.go(0.2);
    CHECK_EQ(r.trail.left().size(), size_t(2));
    for (const Trail::Left& l : r.trail.left()) CHECK_EQ(l.strength, 1.0f);
    r.clip = tok("idle");
    r.go(0.25);
    CHECK_EQ(r.trail.left().size(), size_t(2));
    for (const Trail::Left& l : r.trail.left()) {   // half of it is over
        if (l.effect == 0) CHECK(std::abs(l.strength - 0.5f) < 0.08f);
        else CHECK_EQ(l.strength, 1.0f);
    }
    r.go(0.15);
    CHECK_EQ(r.trail.left().size(), size_t(2));
    r.go(0.2);
    CHECK_EQ(r.trail.left().size(), size_t(1));   // the other one plays its end
    if (!r.trail.left().empty()) CHECK_EQ(r.trail.left()[0].effect, size_t(1));
}

CM_TEST(extract_trail, one_that_plays_once_goes_with_its_emote_when_it_fades) {
    Run r;
    r.w.walk.moveSpeed = 0;
    r.live->effects = {effect(WornEffect::By::Emote, 1), effect(WornEffect::By::Emote, 2)};
    for (WornEffect& e : r.live->effects) e.emote = tok("wave"), e.lengths = {3}, e.when = castlemist::cmap::ArmorEffect::kOnce;
    r.live->effects[0].fades = true;
    r.trail.set(r.live);
    r.clip = tok("wave") | kClipLoop;
    r.go(0.2);
    r.clip = tok("idle");
    r.go(0.6);
    CHECK_EQ(r.trail.left().size(), size_t(1));
    r.go(2);
    CHECK_EQ(r.trail.left().size(), size_t(1));   // the other one plays its three seconds
    r.go(0.4);
    CHECK(r.trail.left().empty());
}

CM_TEST(extract_trail, not_again_before_its_pause_is_over) {
    Run r;
    r.live->effects = {effect(WornEffect::By::Step, 1)};
    r.live->effects[0].pause = 1.9;
    r.trail.set(r.live);
    r.go(1.85);
    CHECK(r.trail.left().empty());
    r.go(0.4);
    CHECK_EQ(r.trail.left().size(), size_t(1));
}

CM_TEST(extract_trail, a_clip_moved_by_hand_leaves_nothing) {
    Run r;
    r.live->prints = prints();
    r.trail.set(r.live);
    r.go(0.1);
    r.t = 0.9f;
    r.go(0.02);
    CHECK(r.trail.prints().empty());
}

CM_TEST(extract_trail, on_a_map_it_stays_where_it_was_left) {
    // The walker looks to the north and goes up a hill of one in four, on the map's own numbers.
    Run r;
    r.live->effects = {effect(WornEffect::By::Dust, 1), effect(WornEffect::By::Dust, 2)};
    r.live->effects[0].ground = static_cast<uint8_t>(StepGround::Sand);
    r.live->effects[0].offset = {2, 0, 0};
    r.live->effects[0].stays = true;
    r.live->effects[0].scale = 2;
    r.live->effects[1].ground = static_cast<uint8_t>(StepGround::Water);
    r.live->effects[1].stays = true;
    r.live->prints = prints();
    r.trail.set(r.live);
    TrailMap map;
    const float turned[9] = {0, -1, 0, 1, 0, 0, 0, 0, 1};   // its x is the map's y
    std::copy(turned, turned + 9, map.at.lin);
    map.ground = [](const std::array<float, 3>& at) {
        GroundAt g;
        g.there = true, g.height = at[1] / 4;
        const float n = std::sqrt(17.0f);
        g.normal[1] = -1 / n, g.normal[2] = -4 / n;
        return g;
    };
    map.water = -77;
    float north = 5000;
    const auto go = [&](int frames) {
        for (int i = 0; i < frames; ++i) {
            r.t = std::fmod(r.t + 1 / 60.0f, 1.0f);
            north += 100 / 60.0f;
            map.at.pos[0] = 300, map.at.pos[1] = north, map.at.pos[2] = -north / 4;
            std::vector<gr::PoseXform> pose;
            gr::composePose(r.w.rig, &r.w.walk, r.t, pose);
            const std::vector<TrailClip> playing{{&r.w.walk, r.t, 1}};
            Trail::Now now;
            now.seconds = 1 / 60.0;
            now.playing = &playing;
            now.rig = &r.w.rig;
            now.pose = &pose;
            now.ground = r.ground;
            now.map = &map;
            r.trail.step(now);
        }
    };
    go(4);   // the left foot is down
    CHECK_EQ(r.trail.left().size(), size_t(1));
    if (r.trail.left().empty()) return;
    const Trail::Left first = r.trail.left()[0];
    CHECK_NEAR(first.at.pos[0], 304, 1e-2);   // the left ball, turned with the walker
    CHECK(first.at.pos[1] > 5000 && first.at.pos[1] < 5060);
    CHECK_NEAR(first.at.lin[3], 2, 1e-5);     // it looks where the walker looks, at its own size
    go(10);
    CHECK_EQ(r.trail.left()[0].id, first.id);
    CHECK_NEAR(r.trail.left()[0].at.pos[1], first.at.pos[1], 1e-4);   // the walker went on, the dust did not
    go(46);   // both feet went up once
    const auto marks = r.trail.prints();
    CHECK_EQ(marks.size(), size_t(2));
    if (marks.size() != 2) return;
    for (const Trail::Print& p : marks) {
        CHECK_NEAR(-p.at[2], p.at[1] / 4 + 0.15f, 1e-2);                 // on the hill
        CHECK_NEAR(p.ahead[2], -p.ahead[1] / 4, 1e-2);                   // and lying on it, its toes uphill
        CHECK(p.ahead[1] > 0);
    }
    go(30);
    CHECK_NEAR(r.trail.prints()[0].at[1], marks[0].at[1], 1e-3);
    CHECK_NEAR(r.trail.travelled()[1], 0, 1e-6);
    r.ground = StepGround::Water;
    go(60);
    const auto wet = std::ranges::find_if(r.trail.left(), [](const Trail::Left& l) { return l.effect == 1; });
    CHECK(wet != r.trail.left().end());
    if (wet != r.trail.left().end()) CHECK_NEAR(wet->at.pos[2], -77, 1e-4);   // on the water, not on the ground below it
    const size_t before = r.trail.prints().size();
    map.ground = {};
    r.ground = StepGround::Sand;
    go(60);
    CHECK(r.trail.prints().size() <= before);   // no ground, no print
}
