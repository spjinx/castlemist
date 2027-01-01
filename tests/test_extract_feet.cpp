/// @file
/// @brief The feet on a sloping ground (castlemist/extract/foot_pose.h, grounded_rig.h) and the list in a
///        rig's file that turns them on (castlemist/extract/rig_props.h). Made-up rigs and files only.

#include "test_framework.h"

#include "anim_view_fixture.h"

#include "castlemist/extract/foot_pose.h"
#include "castlemist/extract/grounded_rig.h"
#include "castlemist/extract/rig_props.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <vector>

using namespace anim_fixture;
using castlemist::granny::PoseXform;
using Pose = ex::FootPose::Pose;

namespace {

constexpr float kDegree = 3.14159265f / 180.0f;
constexpr float kAnkle = 3.5f;
// A leg that is nearly straight bends a little more than it has to, as in the game: its foot ends this near.
constexpr float kReach = 0.3f;

struct Prop { const char* id; uint32_t type; uint64_t value; };
uint64_t bits(float v) { uint32_t u; std::memcpy(&u, &v, 4); return u; }

/// A list as the game lays it out with 32-bit pointers, 32 bytes an entry.
std::vector<uint8_t> props_payload(const std::vector<Prop>& props) {
    Payload p;
    const size_t root = p.alloc(16), list = p.alloc(32 * props.size());
    p.arr(root + 8, uint32_t(props.size()), list);
    for (size_t i = 0; i < props.size(); ++i) {
        p.u64(list + 32 * i, tok(props[i].id));
        p.u32(list + 32 * i + 8, props[i].type);
        p.u64(list + 32 * i + 20, props[i].value);
    }
    return p.b;
}
std::vector<uint8_t> props_file(const std::vector<uint8_t>& payload) { return make_packfile("MODL", {{"PRPS", 0, payload}}); }

/// Two legs that bend forward, a body and a hand. Ahead is -Y, up -Z, left +X.
struct Body {
    std::vector<const char*> names{"root", "pelvis", "hipl", "kneel", "anklel", "toel", "hipr", "kneer", "ankler", "toer", "head"};
    std::vector<int> parents{-1, 0, 1, 2, 3, 4, 1, 6, 7, 8, 1};
    Pose rest{11};
    ex::RigProps props;
    ex::FootPose feet;

    Body() {
        const float at[11][3] = {{0, 0, 0}, {0, 0, -44}, {4.5f, 0, -42}, {4.5f, -2, -23}, {4.5f, 2, -kAnkle}, {4.5f, -4, -1},
                                 {-4.5f, 0, -42}, {-4.5f, -2, -23}, {-4.5f, 2, -kAnkle}, {-4.5f, -4, -1}, {0, 0, -70}};
        for (size_t i = 0; i < 11; ++i) std::memcpy(rest[i].pos, at[i], sizeof at[i]);
        for (const size_t knee : {3, 7}) {   // its third axis goes to the right: what `zplus` names
            const float lin[9] = {0, 0, -1, 0, 1, 0, 1, 0, 0};
            std::memcpy(rest[knee].lin, lin, sizeof lin);
        }
        props.found = props.foot_ik = true;
        set(feet);
    }
    void set(ex::FootPose& f, std::shared_ptr<const ex::AimIkDoc> groups = nullptr) const {
        std::vector<uint64_t> joints;
        for (const char* n : names) joints.push_back(tok(n));
        f.set_rig(props, std::move(groups), joints, parents, rest);
    }
    /// A made-up walk: the feet go to and fro, and each is lifted on its way ahead.
    Pose walk(float t) const {
        Pose p = rest;
        for (const int side : {0, 1}) {
            const size_t hip = side ? 6 : 2;
            const float a = 2 * 3.14159265f * (t + 0.5f * float(side)), lift = std::max(0.0f, std::cos(a)) * 8;
            const float to[3] = {rest[hip].pos[0], -12 * std::sin(a), -kAnkle - lift};
            const float dy = to[1] - rest[hip].pos[1], dz = to[2] - rest[hip].pos[2], d = std::hypot(dy, dz);
            const float up = apart(rest[hip], rest[hip + 1]), low = apart(rest[hip + 1], rest[hip + 2]);
            const float along = std::min((d * d + up * up - low * low) / (2 * d), up), off = std::sqrt(std::max(0.0f, up * up - along * along));
            p[hip + 1].pos[1] = rest[hip].pos[1] + dy / d * along - dz / d * off;
            p[hip + 1].pos[2] = rest[hip].pos[2] + dz / d * along + dy / d * off;
            for (int k = 1; k < 3; ++k) {
                p[hip + 3].pos[k] = to[k] + rest[hip + 3].pos[k] - rest[hip + 2].pos[k];
                p[hip + 2].pos[k] = to[k];
            }
        }
        return p;
    }
    static float apart(const PoseXform& a, const PoseXform& b) {
        return std::hypot(a.pos[0] - b.pos[0], a.pos[1] - b.pos[1], a.pos[2] - b.pos[2]);
    }
};

bool near(float a, float b, float by) { return std::fabs(a - b) <= by; }
bool same(const Pose& a, const Pose& b) { return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(PoseXform)) == 0; }
bool sound(const Pose& p) {
    return std::all_of(p.begin(), p.end(), [](const PoseXform& b) {
        return std::all_of(b.pos, b.pos + 3, [](float v) { return std::isfinite(v); }) && std::all_of(b.lin, b.lin + 9, [](float v) { return std::isfinite(v); });
    });
}
ex::SlopedGround slope(float degrees, float turn = 0, float step = 0) { return {true, degrees, turn, step}; }
ex::GroundFn fn(const ex::SlopedGround& g) { return [g](float x, float y) { return g.at(x, y); }; }
/// @p clip on @p g, all the way.
Pose on(ex::FootPose& feet, const Pose& clip, const ex::SlopedGround& g) {
    feet.advance(clip, fn(g), 0, true);
    Pose p = clip;
    feet.apply(p);
    feet.apply_chains(p);
    return p;
}
/// Which way the underside of bone @p b faces when it faced straight down in @p was: degrees from there.
float tilt(const PoseXform& was, const PoseXform& b) {
    float trace = 0;
    for (int i = 0; i < 9; ++i) trace += was.lin[i] * b.lin[i];
    return std::acos(std::clamp((trace - 1) / 2, -1.0f, 1.0f)) / kDegree;
}
/// No bone of the legs is longer or shorter than in @p clip.
bool as_long(const Body& body, const Pose& clip, const Pose& p) {
    for (size_t i = 2; i < 10; ++i) {
        const size_t up = size_t(body.parents[i]);
        if (!near(Body::apart(p[i], p[up]), Body::apart(clip[i], clip[up]), 2e-3f)) return false;
    }
    return true;
}
/// The knee is ahead of the line from hip to ankle: it bends as a knee does.
bool bends_ahead(const Pose& p, size_t hip) {
    const float t = (p[hip + 1].pos[2] - p[hip].pos[2]) / (p[hip + 2].pos[2] - p[hip].pos[2]);
    return p[hip + 1].pos[1] < p[hip].pos[1] + t * (p[hip + 2].pos[1] - p[hip].pos[1]) + 1e-3f;   // or it is straight
}

} // namespace

CM_TEST(extract_feet, the_rigs_list_is_read) {
    const std::vector<uint8_t> payload = props_payload({{"footik", 0, 1}, {"footikee01", 2, tok("anklel")}, {"footikee02", 2, tok("ankler")},
        {"footikax01", 2, tok("zplus")}, {"footikax02", 2, tok("xminus")}, {"masterscale", 1, bits(1.5f)}, {"torient", 0, 1},
        {"torientfw", 1, bits(25)}, {"ikchaingroup", 2, tok("crab")}, {"ikenabled", 0, 0}});
    const ex::RigProps p = ex::read_rig_props(props_file(payload));
    CHECK(p.found && p.foot_ik && p.tilts && !p.chains);
    CHECK(p.feet[0] == tok("anklel") && p.feet[1] == tok("ankler") && !p.feet[2] && !p.feet[3]);
    CHECK(p.hinges[0] == tok("zplus") && p.hinges[1] == tok("xminus"));
    CHECK(p.chain_group == tok("crab"));
    CHECK(p.master_scale == 1.5f && p.tilt_ahead == 25 && p.tilt_side == 10);

    // A number of the wrong kind says nothing.
    const ex::RigProps odd = ex::read_rig_props(props_file(props_payload({{"footik", 1, bits(1)}, {"ikchaingroup", 0, 7}, {"masterscale", 1, bits(NAN)}})));
    CHECK(odd.found && !odd.foot_ik && !odd.chain_group && odd.chains && odd.master_scale == 1);

    // No list, a damaged one, half a file.
    CHECK(!ex::read_rig_props(std::vector<uint8_t>{}).found);
    CHECK(!ex::read_rig_props(make_packfile("MODL", {{"mach", 1, mach_payload()}})).found);
    for (const uint32_t bad : {0u, 11u, 0x08000001u, 0xffffffffu}) {
        Payload b{payload};
        b.u32(8, bad);
        CHECK(!ex::read_rig_props(props_file(b.b)).found);
    }
    Payload far{payload};
    far.u32(12, 0x7fffff00);
    CHECK(!ex::read_rig_props(props_file(far.b)).found);
    const std::vector<uint8_t> whole = props_file(payload);
    for (size_t n = 0; n < whole.size(); ++n) (void)ex::read_rig_props(std::vector<uint8_t>(whole.begin(), whole.begin() + std::ptrdiff_t(n)));
}

CM_TEST(extract_feet, only_a_rig_with_two_feet_stands) {
    Body body;
    CHECK(body.feet.can_stand() && body.feet.legs() == 2 && body.feet.chains() == 0);
    ex::FootPose f;
    CHECK(!f.can_stand());
    CHECK(!f.advance(body.rest, fn(slope(20)), 0.1f) && !f.active());
    body.props.foot_ik = false;
    body.set(f);
    CHECK(!f.can_stand());
    body.props.foot_ik = true;
    body.props.feet[0] = tok("toel");
    body.props.feet[1] = tok("nobody");
    body.set(f);
    CHECK(!f.can_stand());
    body.props.feet[1] = tok("toer");
    body.set(f);
    CHECK(f.can_stand());
    body.props.feet[2] = tok("toer");   // three feet: not this
    body.set(f);
    CHECK(!f.can_stand());
    body.props.feet[0] = body.props.feet[1] = tok("root");   // nothing above it
    body.props.feet[2] = 0;
    body.set(f);
    CHECK(!f.can_stand());
}

CM_TEST(extract_feet, flat_ground_changes_nothing) {
    Body body;
    for (float t = 0; t < 1; t += 0.05f) {
        const Pose clip = body.walk(t);
        CHECK(same(on(body.feet, clip, slope(0)), clip));
        CHECK(!body.feet.active() && !body.feet.moving());
    }
    // Ground that is not there, or no number, is none.
    Pose p = body.rest;
    body.feet.advance(p, [](float, float) { return ex::GroundAt{}; }, 0, true);
    body.feet.apply(p);
    CHECK(same(p, body.rest));
    body.feet.advance(p, [](float, float) { ex::GroundAt g; g.there = true; g.height = NAN; return g; }, 0, true);
    body.feet.apply(p);
    CHECK(same(p, body.rest));
    // A hole deeper than a leg reaches is none either.
    body.feet.advance(p, [](float, float) { ex::GroundAt g; g.there = true; g.height = -500; return g; }, 0, true);
    CHECK(!body.feet.active());
}

CM_TEST(extract_feet, a_slope_puts_both_soles_on_it) {
    Body body;
    for (const float degrees : {5.0f, 10.0f, 20.0f, 30.0f})
        for (const float turn : {0.0f, 45.0f, 90.0f, 180.0f, 270.0f}) {
            const ex::SlopedGround g = slope(degrees, turn);
            const Pose p = on(body.feet, body.rest, g);
            CHECK(sound(p) && as_long(body, body.rest, p));
            for (const size_t foot : {4, 8}) {
                // The ankle is as high over the ground under it as on flat ground.
                CHECK(near(-p[foot].pos[2] - g.height(body.rest[foot].pos[0], body.rest[foot].pos[1]), kAnkle, kReach));
                CHECK(near(p[foot].pos[0], body.rest[foot].pos[0], kReach) && near(p[foot].pos[1], body.rest[foot].pos[1], kReach));
                CHECK(near(tilt(body.rest[foot], p[foot]), degrees, 0.1f));
                CHECK(bends_ahead(p, foot - 2));
            }
            CHECK(tilt(body.rest[10], p[10]) < 0.01f);   // the body stays upright
        }
    // A sole turns 35 degrees at most.
    CHECK(near(tilt(body.rest[4], on(body.feet, body.rest, slope(45))[4]), 35, 0.1f));
    // Uphill ahead: the toes come up.
    const Pose up = on(body.feet, body.rest, slope(20));
    CHECK(up[5].pos[2] - up[4].pos[2] < body.rest[5].pos[2] - body.rest[4].pos[2] - 1);
}

CM_TEST(extract_feet, one_foot_on_a_step) {
    Body body;
    const Pose p = on(body.feet, body.rest, slope(0, 0, 12));
    CHECK(near(-p[4].pos[2], 12 + kAnkle, kReach) && near(-p[8].pos[2], kAnkle, kReach));
    CHECK(near(body.feet.hips(), 0, 1e-4f));   // the lower foot decides
    CHECK(as_long(body, body.rest, p) && bends_ahead(p, 2));
    // Lifted at most half the way to the hip.
    const Pose high = on(body.feet, body.rest, slope(0, 0, 20));
    CHECK(near(-high[4].pos[2], (42 + kAnkle) / 2, 0.05f));
    // Higher than where the game starts to look: no ground, the foot stays where the clip has it.
    body.feet.advance(body.rest, [](float x, float) { return ex::GroundAt{true, x > 0 ? 30.0f : 0.0f}; }, 0, true);
    Pose wall = body.rest;
    body.feet.apply(wall);
    CHECK(same(wall, body.rest));
}

CM_TEST(extract_feet, no_walk_on_any_slope_breaks_a_leg) {
    Body body;
    for (const float degrees : {10.0f, 25.0f, 45.0f})
        for (const float turn : {0.0f, 90.0f, 135.0f, 180.0f})
            for (const float step : {0.0f, 15.0f})
                for (float t = 0; t < 1; t += 0.04f) {
                    const Pose clip = body.walk(t);
                    const Pose p = on(body.feet, clip, slope(degrees, turn, step));
                    CHECK(sound(p) && as_long(body, clip, p));
                    CHECK(bends_ahead(p, 2) && bends_ahead(p, 6));
                }
    // A leg of no length, a foot in the hip, bones that are no numbers.
    Pose nothing(11), bad = body.rest;
    for (float& v : bad[3].pos) v = NAN;
    for (const Pose& clip : {nothing, bad}) {
        Pose p = clip;
        body.feet.advance(p, fn(slope(30, 0, 5)), 0, true);
        body.feet.apply(p);
        CHECK(std::isfinite(p[10].pos[2]) && std::isfinite(p[8].pos[2]));
    }
    CHECK(sound(on(body.feet, body.rest, slope(20))));   // and what came before leaves no trace
}

CM_TEST(extract_feet, a_ground_with_floors_is_asked_near_the_foot) {
    // A roof high over the head and a cellar far below: only what is within a leg's reach is asked for.
    Body b;
    float most = 0, least = 1e9f;
    const ex::GroundRayFn floors = [&](float, float, float over, float under) {
        most = std::max(most, std::max(over, under)), least = std::min(least, std::min(over, under));
        ex::GroundAt g;
        for (const float at : {200.0f, 6.0f, -300.0f})
            if (!g.there && at <= over && at >= -under) g.there = true, g.height = at;
        return g;
    };
    b.feet.advance(b.rest, floors, 0, true);
    Pose p = b.rest;
    b.feet.apply(p);
    CHECK_NEAR(p[4].pos[2], -kAnkle - 6, kReach);
    CHECK_NEAR(p[8].pos[2], -kAnkle - 6, kReach);
    CHECK(least > 0 && most < 80);
}

CM_TEST(extract_feet, the_same_at_every_frame_rate) {
    const auto after = [](int fps, float seconds, bool walks) {
        Body body;
        body.feet.advance(body.rest, fn(slope(0)), 0);
        Pose p;
        for (int i = 1; i <= int(std::lround(seconds * float(fps))); ++i) {
            const Pose clip = walks ? body.walk(float(i) / float(fps)) : body.rest;
            body.feet.advance(clip, fn(slope(25)), 1.0f / float(fps));
            p = clip;
            body.feet.apply(p);
        }
        return p;
    };
    for (const float seconds : {0.1f, 0.2f, 0.5f})
        for (const bool walks : {false, true}) {
            const Pose slow = after(30, seconds, walks), fast = after(240, seconds, walks);
            for (size_t i = 0; i < slow.size(); ++i) CHECK(Body::apart(slow[i], fast[i]) < (walks ? 1.0f : 0.01f));
        }
}

CM_TEST(extract_feet, it_comes_smoothly_and_goes_at_once) {
    Body body;
    body.feet.advance(body.rest, fn(slope(0)), 0);
    float last = 0, biggest = 0;
    int frames = 0;
    for (; frames < 600; ++frames) {
        body.feet.advance(body.rest, fn(slope(30, 180)), 1 / 60.0f);
        Pose p = body.rest;
        body.feet.apply(p);
        biggest = std::max(biggest, std::fabs(p[5].pos[2] - body.rest[5].pos[2] - last));
        last = p[5].pos[2] - body.rest[5].pos[2];
        if (!body.feet.moving()) break;
    }
    CHECK(frames > 5 && frames < 60 && biggest < 2);
    CHECK(!body.feet.advance(body.rest, fn(slope(30, 180)), 0.1f));   // at rest
    CHECK(body.feet.active());
    body.feet.release();
    Pose p = body.rest;
    body.feet.apply(p);
    CHECK(!body.feet.active() && same(p, body.rest));
}

CM_TEST(extract_feet, the_legs_of_a_big_creature_reach_for_the_ground) {
    Body body;   // its two legs as chains of a group
    auto doc = std::make_shared<ex::AimIkDoc>();
    doc->ok = true;
    ex::IkChainGroup group;
    group.name = tok("crab");
    for (const char side : {'l', 'r'}) {
        ex::IkChain c;
        for (const char* n : {"ankle", "knee", "hip"}) c.bones.push_back(tok((std::string(n) + side).c_str()));
        c.ray = true;
        c.target_mode = 1;
        c.ray_direction[2] = 1;
        c.ray_flags = 1;
        c.smooth[2] = 0.5f;
        c.hyper_start = 0.1f;
        c.hyper_scale = 0.9f;
        group.chains.push_back(c);
    }
    doc->groups.push_back(group);
    body.props.foot_ik = false;
    body.props.chain_group = tok("crab");
    ex::FootPose feet;
    body.set(feet);
    CHECK(!feet.can_stand());   // the group is not known
    body.set(feet, doc);
    CHECK(feet.can_stand() && feet.legs() == 0 && feet.chains() == 2);
    CHECK(same(on(feet, body.rest, slope(0)), body.rest));
    const ex::SlopedGround g = slope(0, 0, 10);
    const Pose p = on(feet, body.rest, g);
    CHECK(sound(p) && as_long(body, body.rest, p) && bends_ahead(p, 2));
    CHECK(near(-p[4].pos[2], 10 + kAnkle, kReach) && near(-p[8].pos[2], kAnkle, kReach));
    CHECK(tilt(body.rest[4], p[4]) < 0.1f);      // its underside faces as before
    CHECK(same(Pose(p.begin(), p.begin() + 2), Pose(body.rest.begin(), body.rest.begin() + 2)));   // no hips here
    // A clip that turns the chains off lets the legs go.
    for (int i = 0; i < 120; ++i) feet.advance(body.rest, fn(g), 1 / 60.0f, false, false);
    Pose off = body.rest;
    feet.apply_chains(off);
    CHECK(same(off, body.rest) && !feet.active());
}

CM_TEST(extract_feet, a_view_keeps_them_from_frame_to_frame) {
    Body body;
    std::vector<castlemist::granny::PoseBone> bones(11);
    std::vector<std::array<float, 16>> inverse(11);
    for (size_t i = 0; i < 11; ++i) {
        // Turned back and moved back, for row vectors.
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) inverse[i][size_t(4 * r + c)] = body.rest[i].lin[3 * r + c];
        for (int c = 0; c < 3; ++c) {
            float v = 0;
            for (int r = 0; r < 3; ++r) v -= body.rest[i].pos[r] * body.rest[i].lin[3 * r + c];
            inverse[i][size_t(12 + c)] = v;
        }
        inverse[i][15] = 1;
        bones[i].name = body.names[i];
        bones[i].parent = body.parents[i];
        bones[i].invWorld = inverse[i].data();
    }
    ex::GroundedRig rig;
    rig.set_rig(body.props, nullptr, bones);
    CHECK(rig.can_stand() && !rig.on());
    const auto shown = [&] { Pose p = body.rest; rig.apply(p); return p; };
    CHECK(!rig.step(body.rest, 0, 0, true, 0.01f, false) && same(shown(), body.rest));
    rig.set_ground(slope(20));
    CHECK(rig.on() && rig.step(body.rest, 0, 0, true, 0, false));   // the first frame shows it done
    const Pose done = shown();
    CHECK(!rig.moving() && !same(done, body.rest));
    rig.set_ground(slope(20, 180));
    CHECK(!rig.step(body.rest, 0, 0, true, 0, false) || rig.moving());   // then it takes its time
    CHECK(rig.step(body.rest, 1, 0, true, 0, false) && !rig.moving());   // another clip: at once
    rig.set_ground(slope(20));
    CHECK(rig.step(body.rest, 1, 0, true, 0, true) && same(shown(), done));   // so with the clock held
    CHECK(!rig.step(body.rest, 1, 0, true, 0, true));
    rig.set_ground({});
    CHECK(rig.step(body.rest, 1, 0, true, 0, false) && same(shown(), body.rest));
    CHECK(!rig.step(body.rest, 1, 0, true, 0, false));

    // Nobody stands in a clip that swims or jumps: let go at once, and at once back.
    std::vector<castlemist::granny::Anim> clips(3);
    clips[0].name = "ugmwalk   f";
    clips[1].name = "uwmswim   f";
    clips[2].name = "uamfall";
    rig.set_clips(body.props, {1, 2, 3}, clips);
    rig.set_ground(slope(20));
    for (const int off : {1, 2}) {
        CHECK(rig.step(body.rest, 0, 0, true, 0, false) && same(shown(), done));
        CHECK(rig.step(body.rest, off, 0, true, 0, false) && same(shown(), body.rest) && !rig.moving());
        CHECK(!rig.step(body.rest, off, 0.1f, true, 0.1f, false));
    }
    for (const char* n : {"wwtidleswml", "wamfall08", "hamjump"}) CHECK(ex::off_the_ground(n));
    for (const char* n : {"", "walk", "ugmwalk   f", "hammer", "damage", "swim", "attack", "uamland"}) CHECK(!ex::off_the_ground(n));
}
