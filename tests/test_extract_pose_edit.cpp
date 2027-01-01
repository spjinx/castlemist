/// @file
/// @brief The pose editor (castlemist/extract/pose_edit.h) and its files (pose_file.h) on two
///        made-up bodies: how far a joint goes, reaching, the mirror, undo, and one body's pose on
///        the other.

#include "test_framework.h"

#include "castlemist/extract/pose_edit.h"
#include "castlemist/extract/pose_file.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace ex = castlemist::extract;
using castlemist::granny::PoseXform;
using ex::PoseRole;
using ex::PoseSide;
using ex::PoseTurn;
using ex::PoseVec;

namespace {

bool near(float a, float b, float by = 0.02f) { return std::fabs(a - b) <= by; }
float apart(PoseVec a, PoseVec b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); }

/// Puts joints down by name and place. Each gets axes of its own, as an artist's program would
/// leave them: nothing may depend on them.
struct Body {
    std::vector<ModelJoint> joints;
    std::vector<ex::RigNodeKind> kinds;

    int at(const std::string& name) const {
        for (size_t i = 0; i < joints.size(); ++i)
            if (joints[i].name == name) return static_cast<int>(i);
        return -1;
    }
    void add(const std::string& name, const std::string& parent, float x, float y, float z) {
        ModelJoint j;
        j.name = "bone:" + name;
        j.parent = parent.empty() ? -1 : at("bone:" + parent);
        const float turn = 0.7f * static_cast<float>(joints.size() + 1), c = std::cos(turn), s = std::sin(turn);
        // Its frame: a turn about the up axis. Columns are the bone's axes; the inverse for row vectors.
        const float inv[16] = {c, -s, 0, 0, s, c, 0, 0, 0, 0, 1, 0, -(x * c + y * s), x * s - y * c, -z, 1};
        std::memcpy(j.invWorld, inv, sizeof inv);
        j.pos[0] = x, j.pos[1] = y, j.pos[2] = z;
        joints.push_back(j);
        kinds.push_back(ex::RigNodeKind::Bone);
    }
    /// The left one, and the right one across the middle.
    void both(const std::string& name, const std::string& parent, float x, float y, float z) {
        for (const char* side : {"L", "R"}) {
            const auto sided = [&](std::string n) {
                if (const size_t i = n.find('@'); i != std::string::npos) n.replace(i, 1, side);
                return n;
            };
            add(sided(name), sided(parent), side[0] == 'L' ? x : -x, y, z);
        }
    }
};

Body person() {
    Body b;
    b.add("root", "", 0, 0, 0);
    b.add("COG", "root", 0, 0, -44);
    b.add("Pelvis", "COG", 0, 0, -44);
    b.add("Spine01", "COG", 0, 0, -48);
    b.add("Spine02", "Spine01", 0, 0, -54);
    b.add("Neck01", "Spine02", 0, 0, -64);
    b.add("Head", "Neck01", 0, 0, -68);
    b.both("Clavicle@", "Spine02", 2, 0, -62);
    b.both("Shoulder@", "Clavicle@", 7, 0, -61);
    b.both("Elbow@", "Shoulder@", 12, 1, -51);
    b.both("TwistWrist@", "Elbow@", 14, 0, -47);
    b.both("Wrist@", "Elbow@", 16, -1, -42);
    b.both("Thumb@01", "Wrist@", 16, -3, -41);
    b.both("Thumb@02", "Thumb@01", 16.4f, -4, -39);
    for (const auto& [finger, y] : {std::pair{"Index", -2.5f}, {"Middle", -1.5f}, {"Ring", -0.5f}, {"Pinky", 0.5f}})
        for (int k = 1; k <= 3; ++k)
            b.both(std::string(finger) + "@0" + std::to_string(k), k == 1 ? "Wrist@" : std::string(finger) + "@0" + std::to_string(k - 1),
                   17.0f + 0.5f * static_cast<float>(k), y, -39.0f + 1.4f * static_cast<float>(k));
    b.both("Hip@", "Pelvis", 4, 0, -42);
    b.both("Knee@", "Hip@", 5, -1, -23);
    b.both("Ankle@", "Knee@", 5, 1, -4);
    b.both("Ball@", "Ankle@", 5, -4, -1);
    b.add("BackCloth01", "Pelvis", 0, 3, -40);
    return b;
}

/// Twice as big, a long neck, two joints a finger and no ring finger, knees bent at rest, a tail.
Body beast() {
    Body b;
    b.add("COG", "", 0, 0, -80);
    b.add("Pelvis", "COG", 0, 0, -80);
    b.add("Spine01", "COG", 0, 0, -88);
    b.add("Spine02", "Spine01", 0, -2, -98);
    b.add("Spine03", "Spine02", 0, -4, -108);
    b.add("Spine04", "Spine03", 0, -6, -118);
    b.add("Neck01", "Spine04", 0, -10, -122);
    b.add("Neck02", "Neck01", 0, -14, -126);
    b.add("Head", "Neck02", 0, -18, -130);
    b.both("Clavicle@", "Spine04", 4, -6, -116);
    b.both("Shoulder@", "Clavicle@", 16, -6, -114);
    b.both("Elbow@", "Shoulder@", 26, -4, -92);
    b.both("Wrist@", "Elbow@", 34, -8, -70);
    b.both("Thumb@01", "Wrist@", 34, -12, -68);
    for (const auto& [finger, y] : {std::pair{"Index", -10.0f}, {"Middle", -7.0f}})
        for (int k = 1; k <= 2; ++k)
            b.both(std::string(finger) + "@0" + std::to_string(k), k == 1 ? "Wrist@" : std::string(finger) + "@01",
                   36.0f + static_cast<float>(k), y, -66.0f + 4 * static_cast<float>(k));
    b.both("Hip@", "Pelvis", 9, 0, -76);
    b.both("Knee@", "Hip@", 12, -14, -48);
    b.both("Ankle@", "Knee@", 12, 8, -20);
    b.both("Ball@", "Ankle@", 12, -4, -2);
    for (int k = 1; k <= 5; ++k)
        b.add("Tail0" + std::to_string(k), k == 1 ? "Pelvis" : "Tail0" + std::to_string(k - 1), 0, 4 + 9 * static_cast<float>(k), -74);
    return b;
}

struct Posed {
    std::shared_ptr<const ex::PoseRig> rig;
    ex::PoseEditor edit;
    explicit Posed(const Body& b) : rig(std::make_shared<ex::PoseRig>(ex::pose_rig(b.joints, b.kinds))), edit(rig, ex::rest_pose(*rig)) {}
    int i(const char* name) const { return rig->find(name); }
    const ex::PoseJoint& joint(const char* name) const { return rig->joints[static_cast<size_t>(i(name))]; }
    PoseVec at(const char* name) const {
        const float* p = edit.world()[static_cast<size_t>(i(name))].pos;
        return {p[0], p[1], p[2]};
    }
    PoseVec rest(const char* name) const {
        const float* p = joint(name).rest.pos;
        return {p[0], p[1], p[2]};
    }
    bool turn(const char* name, PoseTurn t) { return edit.set_turn(i(name), t); }
};

/// The biggest way any joint is from where it is in @p b.
float farthest(const ex::RigPose& a, const ex::RigPose& b) {
    float most = a.size() == b.size() ? 0.0f : 1e9f;
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) {
        for (int k = 0; k < 3; ++k) most = std::max(most, std::fabs(a[i].pos[k] - b[i].pos[k]));
        for (int k = 0; k < 9; ++k) most = std::max(most, std::fabs(a[i].lin[k] - b[i].lin[k]));
    }
    return most;
}

} // namespace

CM_TEST(extract_pose, a_rig_is_read_by_its_names) {
    const Posed p(person());
    CHECK(p.rig->usable() && !p.rig->flat);
    CHECK(p.joint("ElbowL").role == PoseRole::Elbow && p.joint("ElbowL").side == PoseSide::Left);
    CHECK_EQ(p.joint("ElbowL").label, std::string("Left elbow"));
    CHECK_EQ(p.joint("WristR").label, std::string("Right hand"));
    CHECK_EQ(p.joint("Spine02").label, std::string("Back 2"));
    CHECK_EQ(p.joint("Neck01").label, std::string("Neck"));   // the only one: no number
    CHECK_EQ(p.joint("IndexR02").label, std::string("Right index finger 2"));
    CHECK_EQ(p.joint("ElbowL").partner, p.i("ElbowR"));
    CHECK(p.joint("IndexL01").part == ex::PosePart::Hands && p.joint("KneeR").part == ex::PosePart::Body);
    for (const char* hidden : {"root", "TwistWristL", "BackCloth01"}) CHECK(!p.joint(hidden).handle);
    CHECK_EQ(p.joint("TwistWristR").twist_of, p.i("WristR"));
    CHECK_EQ(p.joint("WristL").next, p.i("MiddleL01"));
    CHECK_EQ(p.joint("Spine02").next, p.i("Neck01"));
    for (const ex::PoseJoint& j : p.rig->joints) {   // three axes at right angles, bend x side = turn
        const PoseVec a = j.axes[0], b = j.axes[1], c = j.axes[2];
        CHECK(near(a.y * b.z - a.z * b.y, c.x, 1e-3f) && near(a.z * b.x - a.x * b.z, c.y, 1e-3f) && near(a.x * b.y - a.y * b.x, c.z, 1e-3f));
    }
    const ex::PoseName wing = ex::pose_name("WingAR06");
    CHECK(wing.role == PoseRole::Wing && wing.side == PoseSide::Right && wing.number == 6);
    CHECK(ex::pose_name("PinkyFrontL03").finger == 4 && ex::pose_name("ClavHelpL01").role == PoseRole::Other);
}

CM_TEST(extract_pose, a_rig_that_hangs_on_one_node_gets_its_chains_from_the_names) {
    Body b = beast();
    const Posed whole(b);
    for (size_t i = 1; i < b.joints.size(); ++i) b.joints[i].parent = 0;
    const Posed p(b);
    CHECK(p.rig->flat);
    for (const char* name : {"ElbowL", "WristR", "Head", "Neck02", "Neck01", "Tail04", "Tail01", "KneeL", "MiddleR02", "Spine03", "HipR"})
        CHECK_EQ(p.joint(name).parent, whole.joint(name).parent);
}

CM_TEST(extract_pose, a_rig_with_unknown_names_offers_its_bones) {
    Body b;
    b.add("root", "", 0, 0, 0);
    b.add("joint1", "root", 0, 0, -10);
    b.add("joint2", "joint1", 0, 0, -20);
    b.add("joint3", "joint2", 0, 0, -30);
    const Posed p(b);
    CHECK(p.rig->usable() && !p.joint("root").handle && p.joint("joint2").handle && p.joint("joint3").handle);
    CHECK_EQ(p.joint("joint2").label, std::string("Joint 2"));
    CHECK(!ex::PoseRig{}.usable());
    CHECK(!ex::PoseEditor{}.on());
}

CM_TEST(extract_pose, it_begins_with_exactly_the_pose_it_was_given) {
    Posed p(person());
    CHECK(farthest(p.edit.world(), ex::rest_pose(*p.rig)) < 1e-3f);
    // Turned, moved, stretched, and one bone shrunk to nothing, as clips do to hide one.
    ex::RigPose odd = ex::rest_pose(*p.rig);
    for (size_t i = 0; i < odd.size(); ++i) {
        const float a = 0.3f * static_cast<float>(i % 7), c = std::cos(a), s = std::sin(a), big = 1 + 0.1f * static_cast<float>(i % 3);
        const float turn[9] = {1, 0, 0, 0, c, -s, 0, s, c};
        float lin[9] = {};
        for (int r = 0; r < 3; ++r)
            for (int k = 0; k < 3; ++k)
                for (int m = 0; m < 3; ++m) lin[r * 3 + k] += turn[r * 3 + m] * odd[i].lin[m * 3 + k] * (i == 9 ? 0.0f : big);
        std::memcpy(odd[i].lin, lin, sizeof lin);
        odd[i].pos[1] += static_cast<float>(i % 5);
    }
    p.edit.start_from(odd);
    CHECK(farthest(p.edit.world(), odd) < 2e-3f);
    CHECK(!p.edit.changed() && !p.edit.can_undo());
}

CM_TEST(extract_pose, both_sides_bend_the_same_way) {
    Posed p(person());
    CHECK(p.turn("ElbowL", {90, 0, 0}) && p.turn("ElbowR", {90, 0, 0}));
    const PoseVec l = p.at("WristL"), r = p.at("WristR");
    CHECK(l.y < p.at("ElbowL").y - 5);   // the arm folds to the front
    CHECK(near(l.x, -r.x) && near(l.y, r.y) && near(l.z, r.z));
    p.turn("KneeL", {80, 0, 0});
    CHECK(p.at("AnkleL").y > p.at("KneeL").y + 5);   // a knee to the back
    p.turn("HipL", {60, 0, 0});
    CHECK(p.at("KneeL").y < p.at("HipL").y - 5);
    p.turn("ShoulderL", {0, 60, 0});
    CHECK(p.at("ElbowL").x > p.rest("ElbowL").x + 3);   // away from the body
    p.turn("Spine01", {30, 0, 0});
    CHECK(p.at("Head").y < -5);                          // a bow
    p.turn("IndexL01", {80, 0, 0});
    const PoseTurn t = p.edit.turn(p.i("IndexL01"));
    CHECK(near(t.bend, 80, 0.1f) && near(t.side, 0, 0.1f) && near(t.turn, 0, 0.1f));
}

CM_TEST(extract_pose, the_three_numbers_come_back) {
    const Posed p(person());
    for (const char* name : {"ShoulderL", "ShoulderR", "Head", "ThumbR01"})
        for (const PoseTurn t : {PoseTurn{40, -20, 70}, {-100, 30, -90}, {0, 0, 179}, {0, 0, 0}, {5, 0, 0}}) {
            const PoseTurn back = ex::turn_of(p.joint(name), ex::quat_of(p.joint(name), t));
            CHECK(near(back.bend, t.bend, 0.1f) && near(back.side, t.side, 0.1f) && near(back.turn, t.turn, 0.1f));
        }
}

CM_TEST(extract_pose, limits_hold_until_they_are_switched_off) {
    Posed p(person());
    float lo, hi;
    p.edit.range(p.i("KneeL"), 0, lo, hi);
    CHECK(lo > -20 && lo < 0 && hi > 120 && hi <= 150);   // straight, and no further
    p.turn("KneeL", {-90, 60, 0});
    CHECK(near(p.edit.turn(p.i("KneeL")).bend, lo, 0.1f) && std::fabs(p.edit.turn(p.i("KneeL")).side) < 6);
    p.turn("ElbowL", {-90, 0, 0});
    CHECK(p.edit.turn(p.i("ElbowL")).bend > -30);
    p.edit.set_limits(false);
    p.turn("KneeL", {-90, 0, 0});
    CHECK(near(p.edit.turn(p.i("KneeL")).bend, -90, 0.1f));
    const float bad = std::numeric_limits<float>::quiet_NaN();
    p.turn("KneeL", {bad, 0, 0});
    CHECK(std::isfinite(p.at("AnkleL").x));

    // A clip that goes further than most: that far stays allowed.
    Posed q(person());
    q.edit.set_limits(false);
    q.turn("Head", {80, 0, 0});
    const ex::RigPose far = q.edit.world();
    q.edit.start_from(far);
    q.edit.set_limits(true);
    q.edit.range(q.i("Head"), 0, lo, hi);
    CHECK(near(hi, 80, 0.2f) && near(q.edit.turn(q.i("Head")).bend, 80, 0.2f));
}

CM_TEST(extract_pose, a_hand_reaches_and_the_elbow_bends_the_right_way) {
    for (const bool big : {false, true}) {
        Posed p(big ? beast() : person());
        const float s = big ? 2.0f : 1.0f;
        for (const char* side : {"L", "R"}) {
            const float x = side[0] == 'L' ? s : -s;
            const std::string wrist = std::string("Wrist") + side, elbow = std::string("Elbow") + side;
            const PoseVec shoulder = p.rest((std::string("Shoulder") + side).c_str());
            for (const PoseVec by : {PoseVec{4 * x, -12 * s, 4 * s}, {2 * x, -10 * s, -6 * s}, {8 * x, -4 * s, 12 * s}, {3 * x, -6 * s, 3 * s}}) {
                const PoseVec to{shoulder.x + by.x, shoulder.y + by.y, shoulder.z + by.z};
                CHECK(p.edit.pull(p.i(wrist.c_str()), to));
                CHECK(apart(p.at(wrist.c_str()), to) < 0.1f * s);
                CHECK(p.edit.turn(p.i(elbow.c_str())).bend > -20);
            }
            // Out of reach: straight at it, and no longer than the arm is.
            p.edit.pull(p.i(wrist.c_str()), {shoulder.x + 20 * x, shoulder.y - 100 * s, shoulder.z});
            const float arm = apart(p.at(wrist.c_str()), shoulder);
            CHECK(arm < 23 * s * 1.3f && arm > 15 * s && p.at(wrist.c_str()).y < shoulder.y - 12 * s);
        }
    }
}

CM_TEST(extract_pose, a_foot_reaches_and_stays_flat) {
    Posed p(person());
    const PoseVec toe_before{p.at("BallL").x - p.at("AnkleL").x, p.at("BallL").y - p.at("AnkleL").y, p.at("BallL").z - p.at("AnkleL").z};
    const PoseVec to{6, -12, -16};
    CHECK(p.edit.pull(p.i("AnkleL"), to));
    CHECK(apart(p.at("AnkleL"), to) < 0.1f);
    CHECK(p.edit.turn(p.i("KneeL")).bend > 20);
    const PoseVec toe{p.at("BallL").x - p.at("AnkleL").x, p.at("BallL").y - p.at("AnkleL").y, p.at("BallL").z - p.at("AnkleL").z};
    CHECK(apart(toe, toe_before) < 0.2f);
}

CM_TEST(extract_pose, the_body_goes_down_and_the_feet_stay) {
    Posed p(person());
    CHECK(p.edit.pull(p.i("COG"), {0, 2, -30}));
    CHECK(near(p.at("COG").z, -30, 0.05f) && near(p.at("Head").z, -54, 0.1f));
    for (const char* foot : {"AnkleL", "AnkleR"}) CHECK(apart(p.at(foot), p.rest(foot)) < 0.15f);
    CHECK(p.edit.turn(p.i("KneeR")).bend > 30);
    p.edit.reset_all();
    p.edit.set_feet_stay(false);
    p.edit.move_body({0, 0, -10});
    CHECK(near(p.at("AnkleL").z, p.rest("AnkleL").z - 10));
    CHECK(near(p.edit.feet_gap(), 10 / p.rig->height, 1e-3f));
    p.edit.stand(0);
    CHECK(near(p.at("AnkleL").z, p.rest("AnkleL").z));
}

CM_TEST(extract_pose, a_head_turns_the_neck_and_a_tail_goes_as_one) {
    Posed p(beast());
    const PoseVec head = p.at("Head");
    CHECK(p.edit.pull(p.i("Head"), {head.x + 6, head.y, head.z}));
    CHECK(p.at("Head").x > 3 && apart(p.at("Neck01"), p.rest("Neck01")) < 0.01f);
    const PoseVec tip = p.at("Tail05"), to{tip.x + 14, tip.y - 6, tip.z - 10};
    CHECK(p.edit.pull(p.i("Tail05"), to));
    CHECK(apart(p.at("Tail05"), to) < 1.5f);
    int bent = 0;
    for (const char* t : {"Tail01", "Tail02", "Tail03", "Tail04"}) {
        const PoseTurn a = p.edit.turn(p.i(t));
        bent += std::fabs(a.bend) + std::fabs(a.side) > 1;
    }
    CHECK(bent >= 3);
    CHECK(!p.edit.pull(-1, to) && !p.edit.pull(p.i("Tail05"), {std::numeric_limits<float>::infinity(), 0, 0}));
}

CM_TEST(extract_pose, a_wrist_takes_its_helper_along) {
    Posed p(person());
    const ex::RigPose before = p.edit.world();
    p.turn("WristL", {0, 0, 80});
    const auto moved = [&](const char* name) {
        const size_t i = static_cast<size_t>(p.i(name));
        float d = 0;
        for (int k = 0; k < 9; ++k) d = std::max(d, std::fabs(p.edit.world()[i].lin[k] - before[i].lin[k]));
        return d;
    };
    CHECK(moved("TwistWristL") > 0.3f && moved("TwistWristL") < moved("WristL"));
    CHECK(moved("ElbowL") < 1e-4f && moved("TwistWristR") < 1e-4f);
}

CM_TEST(extract_pose, one_side_is_put_on_the_other) {
    Posed p(person());
    p.turn("ShoulderL", {70, 40, 20});
    p.turn("ElbowL", {80, 0, 0});
    p.turn("WristL", {10, 5, 40});
    p.turn("Head", {0, 0, 40});
    const PoseVec hand = p.at("WristL"), head = p.at("Head");
    CHECK(p.edit.copy_side(PoseSide::Left));
    CHECK(apart(p.at("WristR"), {-hand.x, hand.y, hand.z}) < 0.02f && apart(p.at("WristL"), hand) < 1e-3f);
    CHECK(apart(p.at("Head"), head) < 1e-3f);
    CHECK(near(p.edit.turn(p.i("WristR")).turn, 40, 0.1f));
    CHECK(!p.edit.copy_side(PoseSide::Middle));

    // The whole figure in a mirror; twice is where it began.
    p.turn("ElbowR", {20, 0, 0});
    p.turn("Spine01", {10, 20, 15});
    const ex::RigPose before = p.edit.world();
    const PoseVec left = p.at("WristL"), nose = p.at("Head");
    p.edit.flip();
    CHECK(apart(p.at("WristR"), {-left.x, left.y, left.z}) < 0.05f && apart(p.at("Head"), {-nose.x, nose.y, nose.z}) < 0.05f);
    p.edit.flip();
    CHECK(farthest(p.edit.world(), before) < 0.05f);
}

CM_TEST(extract_pose, undo_goes_back_step_by_step) {
    Posed p(person());
    const ex::RigPose rest = p.edit.world();
    CHECK(!p.edit.undo() && !p.edit.redo());
    p.edit.begin_step();
    for (int i = 0; i < 20; ++i) p.turn("ElbowL", {static_cast<float>(i * 4), 0, 0});   // one drag
    const ex::RigPose one = p.edit.world();
    p.edit.begin_step();   // a click that changes nothing is no step
    p.edit.begin_step();
    p.turn("Head", {20, 0, 0});
    CHECK(p.edit.can_undo() && p.edit.undo());
    CHECK(farthest(p.edit.world(), one) < 1e-4f && p.edit.can_redo());
    CHECK(p.edit.undo());
    CHECK(farthest(p.edit.world(), rest) < 1e-4f && !p.edit.can_undo());
    CHECK(p.edit.redo() && farthest(p.edit.world(), one) < 1e-4f);
    p.edit.begin_step();
    p.edit.reset(p.i("ElbowL"));
    CHECK(farthest(p.edit.world(), rest) < 1e-4f && !p.edit.can_redo() && !p.edit.changed());
    CHECK(p.edit.undo() && farthest(p.edit.world(), one) < 1e-4f);
}

CM_TEST(extract_pose, hand_shapes) {
    Posed p(person());
    p.turn("ElbowL", {30, 0, 0});
    const PoseVec elbow = p.at("ElbowL"), wrist = p.at("WristL");
    const float open = apart(p.at("IndexL03"), wrist);
    CHECK(p.edit.set_hand(PoseSide::Left, ex::usual_hand(ex::HandShape::Fist)));
    CHECK(apart(p.at("IndexL03"), wrist) < open * 0.8f && apart(p.at("ElbowL"), elbow) < 1e-4f);
    CHECK(apart(p.at("IndexR03"), p.rest("IndexR03")) < 1e-3f);
    p.edit.set_hand(PoseSide::Left, ex::usual_hand(ex::HandShape::Point));
    CHECK(apart(p.at("IndexL03"), wrist) > open * 0.95f && apart(p.at("PinkyL03"), wrist) < open * 0.9f);
    const ex::HandTurns h = p.edit.hand(PoseSide::Left);
    CHECK(near(h.of[4][1].bend, 84, 0.1f));

    Body none;
    none.add("COG", "", 0, 0, -10);
    none.add("Spine01", "COG", 0, 0, -20);
    none.add("Head", "Spine01", 0, 0, -30);
    CHECK(!Posed(none).edit.set_hand(PoseSide::Left, h));
    ex::HandTurns out;
    CHECK(!ex::hand_from_clips(*p.rig, person().joints, {}, ex::HandShape::Fist, out));
}

CM_TEST(extract_pose, a_saved_pose_comes_back_as_it_was) {
    Posed p(person());
    p.turn("ShoulderL", {70, 40, 20});
    p.turn("IndexR02", {60, 0, 0});
    p.edit.move_body({1, 2, 8});
    const std::string text = ex::write_pose(ex::keep_pose(p.edit, "My\nwave ", "Human male"));
    CHECK(text.starts_with("Castlemist pose 1\nname My wave\nmodel Human male\n"));
    CHECK(text.find("bone ShoulderL 70 40 20\n") != std::string::npos);
    CHECK(text.find("Head") == std::string::npos);   // as at rest: not in it

    std::string windows = "\xEF\xBB\xBF";
    for (const char c : text) windows += c == '\n' ? std::string("\r\n") : std::string(1, c);
    for (const std::string& t : {text, windows}) {
        const auto f = ex::read_pose(t);
        CHECK(f.has_value());
        if (!f) return;
        CHECK_EQ(f->name, std::string("My wave"));
        Posed q(person());
        q.turn("Head", {30, 0, 0});   // goes back to rest
        CHECK(ex::apply_pose(q.edit, *f) > 0);
        CHECK(farthest(q.edit.world(), p.edit.world()) < 0.02f);
    }
}

CM_TEST(extract_pose, a_broken_file_is_no_pose) {
    CHECK(!ex::read_pose("").has_value());
    CHECK(!ex::read_pose("{\"pose\": 1}").has_value());
    const auto f = ex::read_pose("Castlemist pose 1\nbone ElbowL 90 0\nbone ElbowL x 0 0\nbone\nbone KneeL nan 0 0\n"
                                 "move COG 1e30 0 0\nwhat is this\nbone Head 20 0 0\nbone Nobody 5 5 5");
    CHECK(f.has_value());
    if (!f) return;
    CHECK_EQ(f->bones.size(), size_t(2));
    Posed p(person());
    CHECK_EQ(ex::apply_pose(p.edit, *f), 1);
    CHECK(near(p.edit.turn(p.i("Head")).bend, 20, 0.01f));

    const auto other = ex::read_pose("Castlemist pose 1\nbone Rotor 20 0 0");
    CHECK(other && ex::apply_pose(p.edit, *other) == 0);
    CHECK(near(p.edit.turn(p.i("Head")).bend, 20, 0.01f));   // nothing of it fits: left alone
}

CM_TEST(extract_pose, another_body_takes_the_pose_as_well_as_it_can) {
    Posed p(person());
    p.turn("ShoulderR", {90, 20, 0});
    p.turn("ElbowR", {70, 0, 0});
    p.turn("Spine01", {20, 0, 0});
    p.turn("Spine02", {20, 0, 0});
    p.turn("Neck01", {0, 0, 30});
    p.edit.pull(p.i("COG"), {0, 0, -34});   // a crouch, feet on the ground
    const auto f = ex::read_pose(ex::write_pose(ex::keep_pose(p.edit, "Crouch", "")));
    CHECK(f.has_value());
    if (!f) return;
    Posed q(beast());
    CHECK(ex::apply_pose(q.edit, *f) >= 8);
    CHECK(near(q.edit.turn(q.i("ElbowR")).bend, 70, 0.1f));
    float back = 0;
    for (const char* s : {"Spine01", "Spine02", "Spine03", "Spine04"}) back += q.edit.turn(q.i(s)).bend;
    CHECK(near(back, 40, 0.2f));   // the same bow over twice the bones
    CHECK(near(q.edit.turn(q.i("Neck01")).turn + q.edit.turn(q.i("Neck02")).turn, 30, 0.2f));
    CHECK(near(q.edit.feet_gap(), f->feet, 2e-3f));   // it stands
    CHECK(q.at("WristR").y < q.at("ShoulderR").y);
}
