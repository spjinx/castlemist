/// @file
/// @brief Bones that swing (castlemist/extract/spring_bones.h): each limit and flag of the client on made-up rigs,
///        at any frame rate, after a pause, dragged about, and at rest.

#include "test_framework.h"

#include "castlemist/extract/spring_bones.h"

#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <numbers>
#include <vector>

namespace ex = castlemist::extract;
using castlemist::granny::PoseXform;
using castlemist::model::SpringBone;
using castlemist::model::SpringLink;
using castlemist::model::SpringValue;
using namespace castlemist::model;
using V3 = std::array<float, 3>;
using Mat = std::array<float, 16>;

namespace {

constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kRad = kPi / 180;

float dot(const V3& a, const V3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
V3 minus(const V3& a, const V3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
float length(const V3& a) { return std::sqrt(dot(a, a)); }
float degrees_between(const V3& a, const V3& b) { return std::acos(std::clamp(dot(a, b) / (length(a) * length(b)), -1.0f, 1.0f)) / kRad; }

Mat at(V3 p) { return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, p[0], p[1], p[2], 1}; }
/// Turned about Z, then put at @p p (row vectors).
Mat turned(float degrees, V3 p) {
    const float c = std::cos(degrees * kRad), s = std::sin(degrees * kRad);
    return {c, s, 0, 0, -s, c, 0, 0, 0, 0, 1, 0, p[0], p[1], p[2], 1};
}

/// A row of bones that stand straight in the model: root, joint, tip, 10 apart along @p way.
struct Rig {
    std::vector<V3> place;
    std::vector<int> parent;
    std::vector<V3> local;
    std::vector<Mat> inv;
    std::vector<std::shared_ptr<SpringBone>> spring;

    int add(int up, V3 step) {
        const V3 base = up >= 0 ? place[static_cast<size_t>(up)] : V3{0, 0, 0};
        parent.push_back(up);
        local.push_back(step);
        place.push_back({base[0] + step[0], base[1] + step[1], base[2] + step[2]});
        inv.push_back(at({-place.back()[0], -place.back()[1], -place.back()[2]}));
        spring.push_back(nullptr);
        return static_cast<int>(place.size()) - 1;
    }
    SpringBone& swing(int bone, uint32_t flags) {
        auto s = std::make_shared<SpringBone>();
        s->bone = static_cast<uint64_t>(bone) + 100;
        s->flags = flags;
        (*s)[SpringValue::AngleStop] = kPi;       // no limit unless a test sets one
        (*s)[SpringValue::AngleStart] = kPi;
        (*s)[SpringValue::EllipseRatio] = 1;
        (*s)[SpringValue::Drag] = 6;
        spring[static_cast<size_t>(bone)] = s;
        return *s;
    }
    ex::SpringRig make() const {
        std::vector<ex::SpringRig::Bone> bones;
        for (size_t b = 0; b < place.size(); ++b)
            bones.push_back({b + 100, parent[b], local[b].data(), inv[b].data(), spring[b]});
        return ex::SpringRig(bones);
    }
    ex::SpringRig::Pose pose() const {
        ex::SpringRig::Pose out;
        for (const V3& p : place) {
            PoseXform x{};
            x.lin[0] = x.lin[4] = x.lin[8] = 1;
            std::copy(p.begin(), p.end(), x.pos);
            out.push_back(x);
        }
        return out;
    }
};

/// root (0,0,0), joint and tip along X; Z points down in the game.
Rig arm() {
    Rig r;
    r.add(-1, {0, 0, 0});
    r.add(0, {10, 0, 0});
    r.add(1, {10, 0, 0});
    return r;
}

V3 pos(const ex::SpringRig::Pose& p, int b) { return {p[static_cast<size_t>(b)].pos[0], p[static_cast<size_t>(b)].pos[1], p[static_cast<size_t>(b)].pos[2]}; }
V3 axis(const ex::SpringRig::Pose& p, int b, int c) { const float* m = p[static_cast<size_t>(b)].lin; return {m[c], m[3 + c], m[6 + c]}; }

struct Run {
    ex::SpringRig rig;
    ex::SpringRig::Pose clip;
    ex::SpringState state;
    ex::SpringFrame frame;

    explicit Run(const Rig& r) : rig(r.make()), clip(r.pose()) { frame.seconds = 1.0f / 60; }
    bool step() { return rig.advance(state, clip, frame); }
    void steps(int n) { for (int i = 0; i < n; ++i) step(); }
    ex::SpringRig::Pose now() const {
        ex::SpringRig::Pose p = clip;
        rig.apply(state, p);
        return p;
    }
};

bool sound(const ex::SpringRig::Pose& p, float reach = 1e4f) {
    for (const PoseXform& x : p) {
        for (const float v : x.lin) if (!std::isfinite(v) || std::fabs(v) > 100) return false;
        for (const float v : x.pos) if (!std::isfinite(v) || std::fabs(v) > reach) return false;
    }
    return true;
}
/// The three sides stay square and 1 long.
bool rigid(const PoseXform& x) {
    for (int a = 0; a < 3; ++a)
        for (int b = 0; b < 3; ++b) {
            const float d = x.lin[a] * x.lin[b] + x.lin[3 + a] * x.lin[3 + b] + x.lin[6 + a] * x.lin[6 + b];
            if (std::fabs(d - (a == b ? 1.0f : 0.0f)) > 1e-3f) return false;
        }
    return true;
}

} // namespace

CM_TEST(springs, nothing_to_do_without_a_swinging_bone) {
    Rig r = arm();
    CHECK(!r.make().any());
    r.swing(1, kSpringEllipse | kSpringRigRest);       // no limit of its own: the client does not load it
    CHECK(!r.make().any());
    r.swing(0, kSpringCone);                           // a root hangs on nothing
    CHECK(!r.make().any());
    Run run(r);
    CHECK(!run.step());
    CHECK(!run.state.moving());
}

CM_TEST(springs, hangs_down_and_keeps_its_length) {
    Rig r = arm();
    r.swing(1, kSpringCone)[SpringValue::Gravity] = 0.05f;
    Run run(r);
    CHECK(run.step());
    const auto p = run.now();
    CHECK_NEAR(length(pos(p, 1)), 10.0f, 1e-3f);       // turned about the root, no longer than before
    CHECK_NEAR(pos(p, 1)[2], 10.0f, 0.05f);            // straight down is +Z
    CHECK_NEAR(length(minus(pos(p, 2), pos(p, 1))), 10.0f, 1e-3f);
    CHECK_NEAR(degrees_between(minus(pos(p, 2), pos(p, 1)), pos(p, 1)), 0.0f, 0.5f);   // what hangs on it goes along
    CHECK(rigid(p[1]) && rigid(p[2]));
    CHECK_NEAR(pos(p, 0)[2], 0.0f, 1e-6f);
}

CM_TEST(springs, cone_holds_it_at_its_last_angle) {
    for (const float stop : {10.0f, 35.0f, 80.0f}) {
        Rig r = arm();
        SpringBone& s = r.swing(1, kSpringCone);
        s[SpringValue::Gravity] = 0.1f;
        s[SpringValue::AngleStart] = 0;
        s[SpringValue::AngleStop] = stop * kRad;
        Run run(r);
        run.step();
        run.rig.settle(run.state, run.clip, run.frame);
        CHECK_NEAR(degrees_between(pos(run.now(), 1), {1, 0, 0}), stop, 0.05f);
    }
}

CM_TEST(springs, cone_pulls_it_back_as_strongly_as_its_curve_says) {
    // At rest gravity and the pull are even: 384 g cos(a) / length = strength * curve(a / stop), where a is
    // the angle gravity has just made, a step before the pull.
    const float gravity = 0.02f, strength = 3, stop = 90 * kRad;
    float seen[5];
    for (const uint8_t curve : {0, 1, 2, 3, 4}) {
        Rig r = arm();
        SpringBone& s = r.swing(1, kSpringCone);
        s[SpringValue::Gravity] = gravity;
        s[SpringValue::AngleStop] = stop;
        s[SpringValue::AngleStart] = 0;
        s[SpringValue::AngleStrength] = strength;
        s.angleCurve = curve;
        Run run(r);
        run.step();
        run.rig.settle(run.state, run.clip, run.frame, 20);
        seen[curve] = degrees_between(pos(run.now(), 1), {1, 0, 0});
        if (curve == 1) continue;                       // the same pull at every angle: up at the clip's place
        const float a = seen[curve] * kRad, t = (a + gravity * 384 * std::cos(a) / 10 / 60) / stop;
        const float c = curve == 0 ? t : curve == 2 ? std::sqrt(t) : curve == 3 ? t * t : t * t * (3 - 2 * t);
        CHECK_NEAR(gravity * 384 * std::cos(a) / 10, strength * c, 0.03f);
    }
    CHECK(seen[1] < 1.0f);
    CHECK(seen[2] < seen[0] && seen[0] < seen[3]);
}

CM_TEST(springs, ellipse_is_wider_one_way) {
    const auto lean = [](V3 wind, float ratio, float offset) {
        Rig r = arm();
        SpringBone& s = r.swing(1, kSpringCone | kSpringEllipse);
        s[SpringValue::Wind] = 1;
        s[SpringValue::AngleStart] = 0;
        s[SpringValue::AngleStop] = 20 * kRad;
        s[SpringValue::EllipseRatio] = ratio;
        s[SpringValue::TwistOffset] = offset;
        Run run(r);
        std::copy(wind.begin(), wind.end(), run.frame.wind);
        run.step();
        run.rig.settle(run.state, run.clip, run.frame);
        return degrees_between(pos(run.now(), 1), {1, 0, 0});
    };
    const float y = lean({0, 2000, 0}, 2, 0), z = lean({0, 0, 2000}, 2, 0);
    CHECK_NEAR(std::min(y, z), 20.0f, 0.1f);
    CHECK_NEAR(std::max(y, z), 40.0f, 0.1f);
    const float y2 = lean({0, 2000, 0}, 2, kPi / 2), z2 = lean({0, 0, 2000}, 2, kPi / 2);   // a quarter turn swaps them
    CHECK_NEAR(y2, z, 0.1f);
    CHECK_NEAR(z2, y, 0.1f);
    CHECK_NEAR(lean({0, 2000, 0}, 1, 0), 20.0f, 0.1f);
}

CM_TEST(springs, hinge_swings_in_one_plane) {
    for (const float offset : {0.0f, 0.6f, kPi / 2}) {
        Rig r = arm();
        SpringBone& s = r.swing(1, kSpringCone | kSpringHinge);
        s[SpringValue::Wind] = 3;
        s[SpringValue::AngleStart] = 0;
        s[SpringValue::AngleStop] = 60 * kRad;
        s[SpringValue::AngleStrength] = 5;
        s[SpringValue::TwistOffset] = offset;
        Run run(r);
        V3 side{0, 0, 0};
        float most = 0;
        for (int i = 0; i < 240; ++i) {     // wind from all sides
            run.frame.wind[1] = 900 * std::cos(0.07f * static_cast<float>(i));
            run.frame.wind[2] = 900 * std::sin(0.07f * static_cast<float>(i));
            run.step();
            const V3 p = pos(run.now(), 1);
            const V3 off{0, p[1], p[2]};
            if (length(off) < 0.5f) continue;
            if (length(side) == 0) side = off;
            const float a = degrees_between(off, side);
            CHECK(a < 0.2f || a > 179.8f);
            most = std::max(most, length(off));
        }
        CHECK(most > 2);
    }
}

CM_TEST(springs, twist_stops_at_its_limit) {
    // A bone along X on a root that turns about X: the tangent stays behind, up to the limit.
    Rig r = arm();
    SpringBone& s = r.swing(1, kSpringCone | kSpringTwist);
    s[SpringValue::TwistStart] = 0;
    s[SpringValue::TwistStop] = 30 * kRad;
    Run run(r);
    run.step();
    const V3 side0 = axis(run.now(), 1, 1);
    CHECK_NEAR(degrees_between(side0, {0, 1, 0}), 0.0f, 0.1f);
    const auto roll = [&](float degrees) {
        for (PoseXform& x : run.clip) {
            const float c = std::cos(degrees * kRad), n = std::sin(degrees * kRad);
            const float m[9] = {1, 0, 0, 0, c, -n, 0, n, c};
            std::copy(m, m + 9, x.lin);
        }
    };
    for (int d = 1; d <= 20; ++d) roll(static_cast<float>(d)), run.step();
    CHECK_NEAR(degrees_between(axis(run.now(), 1, 1), side0), 0.0f, 0.5f);     // stays as it was
    for (int d = 21; d <= 80; ++d) roll(static_cast<float>(d)), run.step();
    CHECK_NEAR(degrees_between(axis(run.now(), 1, 1), side0), 50.0f, 0.5f);    // 80 less the 30 it may lag
    CHECK_NEAR(length(minus(pos(run.now(), 1), {10, 0, 0})), 0.0f, 0.01f);
    CHECK(rigid(run.now()[1]));

    // With a pull it comes back all the way.
    (*std::const_pointer_cast<SpringBone>(r.spring[1]))[SpringValue::TwistStrength] = 4;
    r.spring[1]->twistCurve = 1;
    Run back(r);
    back.step();
    for (int d = 1; d <= 40; ++d) {
        run.frame.seconds = back.frame.seconds;
        const float c = std::cos(static_cast<float>(d) * kRad), n = std::sin(static_cast<float>(d) * kRad);
        const float m[9] = {1, 0, 0, 0, c, -n, 0, n, c};
        for (PoseXform& x : back.clip) std::copy(m, m + 9, x.lin);
        back.step();
    }
    back.steps(60);
    CHECK_NEAR(degrees_between(axis(back.now(), 1, 1), axis(back.clip, 1, 1)), 0.0f, 0.2f);
    CHECK(!back.state.moving());
}

CM_TEST(springs, stretch_stays_between_its_limits) {
    const auto hang = [](float gravity, float strength, float inner, float outer) {
        Rig r;
        r.add(-1, {0, 0, 0});
        r.add(0, {0, 0, 10});                    // already hangs
        SpringBone& s = r.swing(1, kSpringCone | kSpringStretch);
        s[SpringValue::Gravity] = gravity;
        s[SpringValue::InnerStop] = inner;
        s[SpringValue::OuterStop] = outer;
        s[SpringValue::InnerStrength] = s[SpringValue::OuterStrength] = strength;
        Run run(r);
        run.step();
        run.rig.settle(run.state, run.clip, run.frame, 20);
        CHECK(!run.state.moving());
        return pos(run.now(), 1)[2];
    };
    CHECK_NEAR(hang(0.05f, 0, 2, 4), 14.0f, 0.01f);      // pulled out as far as it goes
    CHECK_NEAR(hang(-0.05f, 0, 2, 4), 8.0f, 0.3f);       // pushed together (upright: it may lean a little)
    CHECK_NEAR(hang(0.05f, 0, 2, 0), 10.0f, 0.01f);      // no limit written: stiff
    CHECK_NEAR(hang(0.05f, 38.4f, 2, 4), 11.68f, 0.03f); // 19.2 a second down, 38.4 * 2/4 up; seen before a step down
}

CM_TEST(springs, turns_the_bone_above_and_what_hangs_on_it) {
    Rig r;
    r.add(-1, {0, 0, 0});
    r.add(0, {10, 0, 0});        // turned by its child
    r.add(1, {10, 0, 0});        // the spring
    r.add(1, {0, 5, 0});         // a brother of the spring
    r.swing(2, kSpringCone | kSpringTurnsParent)[SpringValue::Gravity] = 0.05f;
    Run run(r);
    run.step();
    const auto p = run.now();
    CHECK_NEAR(length(minus(pos(p, 1), {10, 0, 0})), 0.0f, 1e-4f);     // stays where it is ...
    CHECK_NEAR(axis(p, 1, 0)[2], 1.0f, 0.01f);                         // ... but points down
    CHECK_NEAR(length(minus(pos(p, 2), {10, 0, 10})), 0.0f, 0.1f);
    CHECK_NEAR(length(minus(pos(p, 3), pos(p, 1))), 5.0f, 1e-3f);
    CHECK_NEAR(dot(minus(pos(p, 3), pos(p, 1)), axis(p, 1, 0)), 0.0f, 0.01f);
    CHECK(rigid(p[1]) && rigid(p[2]) && rigid(p[3]));
    std::vector<size_t> moved;
    run.rig.each_moved([&](size_t b) { moved.push_back(b); });
    CHECK(moved == (std::vector<size_t>{1, 2, 3}));
}

CM_TEST(springs, rests_where_the_clip_or_the_skeleton_puts_it) {
    for (const bool rig : {false, true}) {
        Rig r = arm();
        SpringBone& s = r.swing(1, kSpringCone | (rig ? kSpringRigRest : 0u));
        s[SpringValue::AngleStart] = 0;
        s[SpringValue::AngleStop] = 0;           // no way to lean at all
        Run run(r);
        run.clip[1].pos[0] = 0, run.clip[1].pos[1] = 12;      // the clip has it elsewhere
        run.clip[2].pos[0] = 0, run.clip[2].pos[1] = 22;
        run.steps(5);
        const V3 want = rig ? V3{10, 0, 0} : V3{0, 12, 0};
        CHECK_NEAR(length(minus(pos(run.now(), 1), want)), 0.0f, 0.01f);
    }
}

CM_TEST(springs, blend_follows_the_clip_and_far_models_do_too) {
    const auto lean = [](float blend, float fade, uint32_t more) {
        Rig r = arm();
        SpringBone& s = r.swing(1, kSpringCone | more);
        s[SpringValue::Gravity] = 0.1f;
        s[SpringValue::AnimBlend] = blend;
        Run run(r);
        run.frame.fade = fade;
        run.step();
        run.rig.settle(run.state, run.clip, run.frame);
        return degrees_between(pos(run.now(), 1), {1, 0, 0});
    };
    CHECK_NEAR(lean(0, 0, 0), 90.0f, 0.5f);
    CHECK_NEAR(lean(0.5f, 0, 0), 45.0f, 0.5f);
    CHECK_NEAR(lean(1, 0, 0), 0.0f, 0.01f);
    CHECK_NEAR(lean(0, 1, 0), 0.0f, 0.01f);
    CHECK_NEAR(lean(0, 0.5f, 0), 45.0f, 0.5f);
    CHECK_NEAR(lean(0, 1, kSpringNoFade), 90.0f, 0.5f);
}

CM_TEST(springs, the_models_own_movement_swings_it_unless_the_file_says_no) {
    const auto lag = [](uint32_t more, float blend, bool turn) {
        Rig r = arm();
        SpringBone& s = r.swing(1, kSpringCone | more);
        s[SpringValue::AnimBlend] = blend;
        s[SpringValue::Drag] = 1;
        Run run(r);
        run.frame.placement = nullptr;
        run.step();
        float most = 0;
        Mat m;
        for (int i = 1; i <= 20; ++i) {
            m = turn ? turned(static_cast<float>(3 * i), {0, 0, 0}) : at({0, static_cast<float>(i), 0});
            run.frame.placement = m.data();
            run.step();
            most = std::max(most, degrees_between(pos(run.now(), 1), {1, 0, 0}));
        }
        return most;
    };
    for (const bool turn : {false, true}) {
        CHECK(lag(0, 0, turn) > 20);
        CHECK_NEAR(lag(kSpringMovesAlong, 0, turn), 0.0f, 0.1f);
        CHECK_NEAR(lag(kSpringMovesPartly, 0, turn), 0.0f, 0.1f);          // 1 - animBlend of it: all
        CHECK(lag(kSpringMovesPartly, 0.6f, turn) > 2);
    }
}

CM_TEST(springs, links_keep_a_distance_along_their_direction) {
    // A coat flap (1) and a leg (3) beside each other; the flap must stay 4 or more in front of the leg.
    const auto flap = [](float least, float most, float leg) {
        Rig r;
        r.add(-1, {0, 0, 0});
        r.add(0, {0, 6, 10});
        r.add(0, {0, 0, 5});
        r.add(2, {0, 0, 5});
        SpringBone& s = r.swing(1, kSpringCone);
        s[SpringValue::Gravity] = 0.05f;
        s.links.push_back({103, 0, 0, {least, most}});      // angle 0, azimuth 0: along -Y
        s.links.back().angle = 0;
        Run run(r);
        run.clip[3].pos[1] = leg;
        run.step();
        run.rig.settle(run.state, run.clip, run.frame, 10);
        const V3 p = pos(run.now(), 1);
        CHECK_NEAR(length(p), std::sqrt(136.0f), 0.01f);
        return leg - p[1];                                   // how far along -Y from the leg
    };
    CHECK(flap(-100, 100, 0) < 0.5f && flap(-100, 100, 0) > -0.5f);     // free: hangs under the root
    CHECK_NEAR(flap(4, 100, 0), 4.0f, 0.3f);
    CHECK_NEAR(flap(-100, -3, 0), -3.0f, 0.3f);
    CHECK_NEAR(flap(4, 100, 6), 6.0f, 0.5f);                 // far enough already
    // Tipped by its two angles.
    Rig r = arm();
    r.add(0, {0, 0, 1});
    SpringBone& s = r.swing(1, kSpringCone);
    s.links.push_back({103, 90, 0, {5, 100}});               // tipped 90 degrees about -X: along Z, one way or the other
    Run run(r);
    run.steps(200);
    CHECK_NEAR(std::fabs(pos(run.now(), 1)[2] - 1), 5.0f, 0.3f);
}

CM_TEST(springs, a_clip_changes_its_numbers) {
    Rig r = arm();
    SpringBone& s = r.swing(1, kSpringCone);
    s[SpringValue::Gravity] = 0.1f;
    castlemist::granny::Anim still, waves;
    waves.springTracks.push_back({101, static_cast<uint8_t>(SpringValue::AnimBlend), -1, 1.0f});
    waves.springTracks.push_back({999, static_cast<uint8_t>(SpringValue::Gravity), -1, 5.0f});    // of no bone here
    waves.springTracks.push_back({101, 200, -1, 5.0f});                                            // of no number
    Run run(r);
    ex::SpringClip clip[2] = {{&waves, 0, 1}, {&still, 0, 1}};
    run.frame.clips = clip;
    run.frame.clip_count = 1;
    run.steps(3);
    CHECK_NEAR(degrees_between(pos(run.now(), 1), {1, 0, 0}), 0.0f, 0.01f);
    run.frame.clip_count = 0;                                     // the clip is over: the file's numbers again
    run.steps(300);
    CHECK_NEAR(degrees_between(pos(run.now(), 1), {1, 0, 0}), 90.0f, 1.0f);
    CHECK(!run.state.moving());
    // Two clips at once: by strength, of those that have a say.
    castlemist::granny::Anim half = waves;
    half.springTracks[0].initial = 0.5f;
    clip[0] = {&waves, 0, 0.25f}, clip[1] = {&half, 0, 0.75f};
    run.frame.clip_count = 2;
    run.steps(300);
    CHECK_NEAR(degrees_between(pos(run.now(), 1), {1, 0, 0}), 90.0f * (1 - 0.625f), 1.0f);
}

CM_TEST(springs, looks_the_same_at_any_frame_rate) {
    // Let go from the side: where it is half a second later, and how far it swung over.
    const auto swing = [](int rate) {
        Rig r = arm();
        SpringBone& s = r.swing(1, kSpringCone);
        s[SpringValue::Gravity] = 0.03f;
        s[SpringValue::Drag] = 2;
        Run run(r);
        run.step();
        run.rig.settle(run.state, run.clip, run.frame);
        for (PoseXform& x : run.clip) {            // the root turns a quarter: down is now sideways for the clip
            const float m[9] = {0, 0, 1, 0, 1, 0, -1, 0, 0};
            const V3 p{x.pos[0], x.pos[1], x.pos[2]};
            std::copy(m, m + 9, x.lin);
            x.pos[0] = p[2], x.pos[2] = -p[0];
        }
        run.frame.wind[0] = 0;
        run.frame.seconds = 1.0f / static_cast<float>(rate);
        Mat m;
        float most = 0;
        for (int i = 1; i <= rate; ++i) {          // one second, pushed along for the first quarter
            const float t = std::min(static_cast<float>(i) / static_cast<float>(rate), 0.25f);
            m = at({80 * t, 0, 0});
            run.frame.placement = m.data();
            run.step();
            const auto p = run.now();
            if (!sound(p)) return -1.0f;
            most = std::max(most, degrees_between(pos(p, 1), {0, 0, 1}));
        }
        return most;
    };
    const float at60 = swing(60);
    CHECK(at60 > 10 && at60 < 120);
    for (const int rate : {10, 20, 30, 50, 75, 120, 144, 240}) CHECK_NEAR(swing(rate), at60, at60 * 0.12f);
}

CM_TEST(springs, survives_pauses_drags_jumps_and_nonsense) {
    for (const uint32_t more : {0u, uint32_t{kSpringMovesAlong}, uint32_t{kSpringMovesPartly}, uint32_t{kSpringTurnsParent}}) {
        Rig r;
        r.add(-1, {0, 0, 0});
        for (int i = 0; i < 6; ++i) r.add(i, {0, 1, 4});
        for (int i = 1; i <= 6; ++i) {
            SpringBone& s = r.swing(i, kSpringCone | kSpringTwist | kSpringStretch | more);
            s[SpringValue::Gravity] = 0.3f;
            s[SpringValue::Wind] = 1;
            s[SpringValue::Drag] = i % 2 ? 0.0f : 90.0f;
            s[SpringValue::AngleStart] = 0;
            s[SpringValue::AngleStop] = 1;
            s[SpringValue::AngleStrength] = 400;
            s[SpringValue::InnerStop] = s[SpringValue::OuterStop] = 1;
            s[SpringValue::InnerStrength] = s[SpringValue::OuterStrength] = 3000;
            s[SpringValue::TwistStop] = 0.5f;
            s[SpringValue::TwistStrength] = 300;
        }
        Run run(r);
        const auto rest = r.pose();
        uint32_t seed = 7;
        const auto random = [&] { seed = seed * 1664525u + 1013904223u; return static_cast<float>(seed >> 8) / 16777216.0f; };
        Mat m = at({0, 0, 0});
        for (int i = 0; i < 1500; ++i) {
            const float jump = i % 97 == 0 ? 5000.0f : 30.0f;
            m = turned(360 * random(), {jump * random(), jump * random(), jump * random()});
            run.frame.placement = m.data();
            run.frame.seconds = i % 53 == 0 ? 30.0f : i % 31 == 0 ? 0.0f : 0.004f + 0.1f * random();
            for (float& w : run.frame.wind) w = 4000 * (random() - 0.5f);
            run.clip = rest;
            for (size_t b = 1; b < run.clip.size(); ++b) run.clip[b].pos[0] += 3 * random();
            run.step();
            const auto p = run.now();
            if (!sound(p, 200)) { CHECK(sound(p, 200)); break; }
            for (size_t b = 1; b < p.size(); ++b) {      // 1 longer at most than the clip has it
                const float now = length(minus(pos(p, static_cast<int>(b)), pos(p, static_cast<int>(b) - 1)));
                const float want = length(minus(pos(run.clip, static_cast<int>(b)), pos(run.clip, static_cast<int>(b) - 1)));
                CHECK(now <= want + 1.01f && now >= want - 1.01f);
            }
        }
        // Not a number, no size, no time: it goes on as if nothing had been.
        const float nan = std::numeric_limits<float>::quiet_NaN();
        run.clip = rest;
        run.clip[1].pos[0] = nan;
        run.step();
        run.clip = rest;
        for (float& v : run.clip[0].lin) v = 0;
        run.step();
        run.clip = rest;
        run.frame.wind[1] = nan;
        run.step();
        for (float& w : run.frame.wind) w = 0;
        run.frame.seconds = nan;
        run.step();
        run.frame.seconds = -1;
        run.step();
        run.frame.seconds = 1.0f / 60;
        run.steps(300);
        CHECK(sound(run.now(), 200));
        ex::SpringRig::Pose small(2);                  // a pose of some other model
        run.rig.advance(run.state, small, run.frame);
        run.rig.apply(run.state, small);
    }
}

CM_TEST(springs, comes_to_rest_and_wakes_again) {
    Rig r = arm();
    SpringBone& s = r.swing(1, kSpringCone);
    s[SpringValue::Gravity] = 0.05f;
    s[SpringValue::Wind] = 1;
    Run run(r);
    CHECK(run.step());                      // found at rest: nobody saw it fall
    CHECK(!run.state.moving());
    CHECK(!run.step());
    CHECK(run.rig.feels_wind());
    const Mat m = at({0, 20, 0});           // moved with the Move panel
    run.frame.placement = m.data();
    CHECK(run.step());
    CHECK(run.state.moving());
    run.steps(3);
    CHECK(std::fabs(pos(run.now(), 1)[1]) > 1);
    int n = 0;
    while (run.step() && n < 2000) ++n;
    CHECK(n > 10 && n < 1200);
    CHECK_NEAR(pos(run.now(), 1)[2], 10.0f, 0.05f);
    run.frame.wind[1] = 900;                // a wind
    CHECK(run.step());
    run.steps(400);
    CHECK(!run.state.moving());
    CHECK(pos(run.now(), 1)[1] > 3);
    run.clip[0].pos[0] += 1;                // a clip
    CHECK(run.step());
}

CM_TEST(springs, a_cape_costs_next_to_nothing) {
    Rig r;
    r.add(-1, {0, 0, 0});
    for (int i = 1; i < 150; ++i) r.add(i - 1, {0, i % 2 ? 1.0f : -1.0f, 3});
    for (int i = 100; i < 130; ++i) {
        SpringBone& s = r.swing(i, kSpringCone | kSpringTwist | kSpringStretch);
        s[SpringValue::Gravity] = 0.1f;
    }
    Run run(r);
    run.step();
    const auto begin = std::chrono::steady_clock::now();
    for (int i = 0; i < 200; ++i) {
        run.clip[100].pos[0] = 0.01f * static_cast<float>(i);
        run.step();
        run.now();
    }
    const double each = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count() / 200;
    std::printf("  30 springs of 150 bones: %.3f ms a frame\n", each);
    CHECK(each < 5);
}
