/// @file
/// @brief exportgltf::humanoid_map on made-up skeletons: a complete human, missing
///        hands, a four-legged rig with human bone names, renamed prefixes, wrong chains.

#include "test_framework.h"

#include "castlemist/exportgltf/humanoid_map.h"

#include <limits>
#include <string>
#include <vector>


using namespace castlemist::exportgltf;

namespace {

struct Rig {
    std::vector<ModelJoint> joints;
    std::string prefix = "bone:";

    int find(const std::string& bare) const {
        for (size_t i = 0; i < joints.size(); ++i)
            if (joints[i].name == prefix + bare || joints[i].name == bare) return static_cast<int>(i);
        return -1;
    }
    // GW2 model space: +X is left, -Z is up. `up` is given as a height.
    void add(const std::string& bare, const std::string& parent, float x, float y, float up, bool raw = false) {
        ModelJoint j;
        j.name = raw ? bare : prefix + bare;
        j.parent = parent.empty() ? -1 : find(parent);
        j.pos[0] = x;
        j.pos[1] = y;
        j.pos[2] = -up;
        joints.push_back(j);
    }
    void erase(const std::string& bare) {
        const int at = find(bare);
        if (at < 0) return;
        const int parent = joints[static_cast<size_t>(at)].parent;
        joints.erase(joints.begin() + at);
        for (ModelJoint& j : joints) {
            if (j.parent == at) j.parent = parent;
            if (j.parent > at) --j.parent;
        }
    }
};

// A person standing in a T-pose, 66 units tall at the head.
Rig human(const std::string& prefix = "bone:") {
    Rig r;
    r.prefix = prefix;
    r.add("root", "", 0, 0, 0);
    r.add("COG", "root", 0, 0, 38);
    r.add("Pelvis", "COG", 0, 0, 37);
    r.add("Spine01", "COG", 0, 0, 42);
    r.add("Spine02", "Spine01", 0, 0, 47);
    r.add("Spine03", "Spine02", 0, 0, 52);
    r.add("Neck01", "Spine03", 0, 0, 59);
    r.add("Head", "Neck01", 0, 0, 62);
    r.add("Jaw", "Head", 0, -2, 61);
    for (const char* side : {"L", "R"}) {
        const std::string s = side;
        const float d = s == "L" ? 1.0f : -1.0f;
        r.add("Eye" + s, "Head", d * 1.2f, -3, 64);
        r.add("Hip" + s, "Pelvis", d * 4, 0, 36);
        r.add("Knee" + s, "Hip" + s, d * 4, 0, 20);
        r.add("Ankle" + s, "Knee" + s, d * 4, 0, 3);
        r.add("Ball" + s, "Ankle" + s, d * 4, -5, 0.5f);
        r.add("Clavicle" + s, "Spine03", d * 2, 0, 56);
        r.add("Shoulder" + s, "Clavicle" + s, d * 7, 0, 56);
        r.add("Elbow" + s, "Shoulder" + s, d * 17, 0, 56);
        r.add("TwistElbow" + s, "Elbow" + s, d * 22, 0, 56);
        r.add("Wrist" + s, "Elbow" + s, d * 27, 0, 56);
        int n = 0;
        for (const char* finger : {"Thumb", "Index", "Middle", "Ring", "Pinky"}) {
            const float y = static_cast<float>(n++) - 2;
            r.add(std::string(finger) + s + "01", "Wrist" + s, d * 29, y, 56);
            r.add(std::string(finger) + s + "02", std::string(finger) + s + "01", d * 30, y, 56);
            r.add(std::string(finger) + s + "03", std::string(finger) + s + "02", d * 31, y, 56);
        }
        r.add("actionpoint:" + std::string(s == "L" ? "LeftHand" : "RightHand"), "Wrist" + s, d * 28, 0, 56, true);
    }
    return r;
}

// A four-legged animal whose rig reuses the human bone names: the body is level, the
// "arms" are front legs that reach the ground.
Rig quadruped() {
    Rig r;
    r.add("root", "", 0, 0, 0);
    r.add("COG", "root", 0, 20, 30);
    r.add("Pelvis", "COG", 0, 22, 30);
    r.add("Spine01", "COG", 0, 10, 30);
    r.add("Spine03", "Spine01", 0, -10, 30);
    r.add("Neck01", "Spine03", 0, -18, 33);
    r.add("Head", "Neck01", 0, -26, 35);
    for (const char* side : {"L", "R"}) {
        const std::string s = side;
        const float d = s == "L" ? 1.0f : -1.0f;
        r.add("Hip" + s, "Pelvis", d * 5, 22, 28);
        r.add("Knee" + s, "Hip" + s, d * 5, 24, 15);
        r.add("Ankle" + s, "Knee" + s, d * 5, 26, 2);
        r.add("Shoulder" + s, "Spine03", d * 5, -12, 28);
        r.add("Elbow" + s, "Shoulder" + s, d * 5, -12, 15);
        r.add("Wrist" + s, "Elbow" + s, d * 5, -12, 2);
        r.add("Tail0" + s, "Pelvis", 0, 30, 30);
    }
    return r;
}

bool has(const std::vector<std::string>& v, const std::string& x) {
    for (const std::string& s : v)
        if (s == x) return true;
    return false;
}

std::string mapped(const HumanoidMap& m, const std::string& human) {
    const HumanoidBone* b = m.find(human);
    return b ? b->name : std::string();
}

} // namespace

CM_TEST(humanoid, the_table_names_unity_bones) {
    CHECK_EQ(humanoid_bone_name("COG"), std::string("Hips"));
    CHECK_EQ(humanoid_bone_name("Spine03"), std::string("Chest"));
    CHECK_EQ(humanoid_bone_name("PinkyL02"), std::string("LeftLittleIntermediate"));
    CHECK_EQ(humanoid_bone_name("Jaw"), std::string("Jaw"));
    CHECK(humanoid_bone_name("Spine02").empty());
    CHECK(humanoid_bone_name("cog").empty());  // exact case here; humanoid_map is lenient
    CHECK_EQ(humanoid_known_bones().size(), size_t{55});
    CHECK_EQ(humanoid_required_bones().size(), size_t{15});
    // Every name the table gives is one Unity knows.
    for (const char* bare : {"COG", "Spine01", "Neck01", "Head", "ClavicleL", "ShoulderR", "ElbowL", "WristR", "HipL",
                             "KneeR", "AnkleL", "BallR", "EyeL", "ThumbR01", "IndexL03", "MiddleR02", "RingL01"})
        CHECK(has(humanoid_known_bones(), humanoid_bone_name(bare)));
}

CM_TEST(humanoid, a_complete_human_maps_every_bone) {
    const Rig r = human();
    const HumanoidMap m = humanoid_map(r.joints);
    CHECK(m.hasSkeleton);
    CHECK(m.humanoid);
    CHECK_FALSE(m.doubtful);
    CHECK(m.reason.empty());
    CHECK(m.missing.empty());
    CHECK(m.problems.empty());
    CHECK(m.dropped.empty());
    // 6 torso + jaw + 2 eyes + 2 x (4 leg + 4 arm + 15 finger) = 55 - UpperChest.
    CHECK_EQ(m.bones.size(), size_t{54});
    CHECK_EQ(mapped(m, "Hips"), std::string("bone:COG"));
    CHECK_EQ(mapped(m, "Spine"), std::string("bone:Spine01"));
    CHECK_EQ(mapped(m, "Chest"), std::string("bone:Spine03"));
    CHECK_EQ(mapped(m, "LeftUpperArm"), std::string("bone:ShoulderL"));
    CHECK_EQ(mapped(m, "RightShoulder"), std::string("bone:ClavicleR"));
    CHECK_EQ(mapped(m, "RightHand"), std::string("bone:WristR"));
    CHECK_EQ(mapped(m, "LeftToes"), std::string("bone:BallL"));
    CHECK_EQ(mapped(m, "RightLittleDistal"), std::string("bone:PinkyR03"));
    CHECK_EQ(mapped(m, "LeftEye"), std::string("bone:EyeL"));
    CHECK_EQ(mapped(m, "Jaw"), std::string("bone:Jaw"));
    CHECK(m.find("UpperChest") == nullptr);
    // HumanBodyBones order, and each joint index is the named joint.
    CHECK_EQ(m.bones.front().human, std::string("Hips"));
    for (const HumanoidBone& b : m.bones) CHECK_EQ(r.joints[static_cast<size_t>(b.joint)].name, b.name);
    CHECK(m.upright > 0.99f);
    CHECK(m.handHeight > 0.8f);
    CHECK(m.hipHeight > 0.5f && m.hipHeight < 0.7f);
}

CM_TEST(humanoid, missing_hands_is_no_humanoid_and_says_which) {
    Rig r = human();
    r.erase("WristL");
    r.erase("WristR");
    const HumanoidMap m = humanoid_map(r.joints);
    CHECK_FALSE(m.humanoid);
    CHECK_EQ(m.missing.size(), size_t{2});
    CHECK(has(m.missing, "LeftHand"));
    CHECK(has(m.missing, "RightHand"));
    CHECK_EQ(m.reason, std::string("Not a humanoid: it has no LeftHand, RightHand bones."));
    CHECK(m.doubtful);  // nearly a human: worth a look
    // The fingers hung from the hands: they are not mapped without them.
    CHECK(m.find("LeftIndexProximal") == nullptr);
    CHECK(has(m.dropped, "LeftIndexProximal"));
    CHECK(m.find("Hips") != nullptr);
}

CM_TEST(humanoid, a_quadruped_with_human_names_is_no_humanoid) {
    const HumanoidMap m = humanoid_map(quadruped().joints);
    CHECK(m.missing.empty());  // every required name is there
    CHECK_FALSE(m.humanoid);
    CHECK(has(m.problems, "the body is not upright"));
    CHECK_EQ(m.reason, std::string("Not a humanoid: the body is not upright."));
    CHECK(m.doubtful);
    CHECK(m.upright < 0.3f);
    CHECK(m.handHeight < 0.05f);
}

CM_TEST(humanoid, a_body_leaning_far_forward_is_no_humanoid) {
    // The springer mount's build: hind legs, a body at 50 degrees from upright, human names.
    Rig r = human();
    for (ModelJoint& j : r.joints) {
        const float up = -j.pos[2];
        if (up > 38) j.pos[1] -= (up - 38) * 1.2f;  // everything above the hips swings forward
    }
    const HumanoidMap m = humanoid_map(r.joints);
    CHECK_FALSE(m.humanoid);
    CHECK(m.upright > 0.55f && m.upright < 0.7f);
    CHECK(has(m.problems, "the body is not upright"));
}

CM_TEST(humanoid, a_rig_without_spine01_uses_spine02) {
    // Pedestrian NPC rigs: COG > Spine02 > Spine03.
    Rig r = human();
    r.erase("Spine01");
    const HumanoidMap m = humanoid_map(r.joints);
    CHECK(m.humanoid);
    CHECK_EQ(mapped(m, "Spine"), std::string("bone:Spine02"));
    CHECK_EQ(mapped(m, "Chest"), std::string("bone:Spine03"));
    // With a Spine01, Spine02 stays unmapped.
    CHECK_EQ(mapped(humanoid_map(human().joints), "Spine"), std::string("bone:Spine01"));
}

CM_TEST(humanoid, a_few_shared_names_is_plainly_no_humanoid) {
    Rig r;
    r.add("root", "", 0, 0, 0);
    r.add("COG", "root", 0, 0, 10);
    r.add("Spine01", "COG", 0, 0, 14);
    r.add("Head", "Spine01", 0, 0, 20);
    r.add("Tail01", "COG", 0, 5, 10);
    const HumanoidMap m = humanoid_map(r.joints);
    CHECK_FALSE(m.humanoid);
    CHECK_FALSE(m.doubtful);
    CHECK_EQ(m.missing.size(), size_t{12});
    CHECK_EQ(m.reason, std::string("Not a humanoid: it has only 3 of the 15 bones a human rig needs."));

    Rig prop;
    prop.add("Lid", "", 0, 0, 0);
    CHECK_EQ(humanoid_map(prop.joints).reason, std::string("Not a humanoid: it has none of the human bones."));

    const HumanoidMap none = humanoid_map({});
    CHECK_FALSE(none.hasSkeleton);
    CHECK_FALSE(none.humanoid);
    CHECK_EQ(none.reason, std::string("Not a humanoid: the model has no skeleton."));
}

CM_TEST(humanoid, prefixes_and_case_do_not_matter) {
    for (const char* prefix : {"", "Rig:bone:", "bone:"}) {
        const HumanoidMap m = humanoid_map(human(prefix).joints);
        CHECK(m.humanoid);
        CHECK_EQ(m.bones.size(), size_t{54});
        CHECK_EQ(mapped(m, "Hips"), std::string(prefix) + "COG");
    }
    Rig r = human();
    for (ModelJoint& j : r.joints)
        for (char& c : j.name)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    const HumanoidMap m = humanoid_map(r.joints);
    CHECK(m.humanoid);
    CHECK_EQ(mapped(m, "LeftUpperArm"), std::string("bone:shoulderl"));
    // An actionpoint is never a bone, whatever it is called.
    Rig ap = human();
    ap.erase("Head");
    ap.add("actionpoint:Head", "Neck01", 0, 0, 62, true);
    CHECK(has(humanoid_map(ap.joints).missing, "Head"));
}

CM_TEST(humanoid, the_parent_chain_must_be_a_body) {
    // Legs hung from the spine, arms from the hips: the names are right, the body is not.
    Rig r = human();
    for (const char* leg : {"HipL", "HipR"}) r.joints[static_cast<size_t>(r.find(leg))].parent = r.find("Spine03");
    HumanoidMap m = humanoid_map(r.joints);
    CHECK_FALSE(m.humanoid);
    CHECK(has(m.problems, "LeftUpperLeg is under Spine"));
    CHECK(m.doubtful);

    r = human();
    r.joints[static_cast<size_t>(r.find("ElbowL"))].parent = r.find("COG");
    m = humanoid_map(r.joints);
    CHECK_FALSE(m.humanoid);
    CHECK(has(m.problems, "LeftLowerArm is not under LeftUpperArm"));
    CHECK_EQ(m.reason, std::string("Not a humanoid: LeftLowerArm is not under LeftUpperArm."));

    // An optional bone in the wrong place is left out; the rig is still a humanoid.
    r = human();
    r.joints[static_cast<size_t>(r.find("IndexL02"))].parent = r.find("Head");
    r.joints[static_cast<size_t>(r.find("EyeR"))].parent = r.find("COG");
    m = humanoid_map(r.joints);
    CHECK(m.humanoid);
    CHECK(m.find("LeftIndexProximal") != nullptr);
    CHECK(m.find("LeftIndexIntermediate") == nullptr);
    CHECK(m.find("LeftIndexDistal") == nullptr);  // Unity wants the bone before it mapped
    CHECK(m.find("RightEye") == nullptr);
    CHECK(has(m.dropped, "RightEye"));

    // A parent loop must not hang.
    r = human();
    r.joints[static_cast<size_t>(r.find("root"))].parent = r.find("Head");
    m = humanoid_map(r.joints);
    CHECK_EQ(m.bones.size(), size_t{54});
}

CM_TEST(humanoid, a_bone_at_no_real_place_does_not_pass) {
    const float bad[] = {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()};
    for (const float v : bad)
        for (const char* bone : {"COG", "Head", "WristL", "AnkleR", "ElbowR"})
            for (int axis = 0; axis < 3; ++axis) {
                Rig r = human();
                r.joints[static_cast<size_t>(r.find(bone))].pos[axis] = v;
                const HumanoidMap m = humanoid_map(r.joints);
                CHECK_FALSE(m.humanoid);
                CHECK(m.reason.find("has no valid position") != std::string::npos);
            }
    // An optional bone is left out, and a bone that is not mapped does not matter.
    Rig r = human();
    r.joints[static_cast<size_t>(r.find("EyeL"))].pos[0] = bad[0];
    r.joints[static_cast<size_t>(r.find("Spine02"))].pos[0] = bad[0];
    const HumanoidMap m = humanoid_map(r.joints);
    CHECK(m.humanoid);
    CHECK(m.find("LeftEye") == nullptr);
    CHECK(has(m.dropped, "LeftEye"));
}

CM_TEST(humanoid, left_and_right_must_be_two_sides) {
    Rig r = human();
    for (ModelJoint& j : r.joints) j.pos[0] = 0;  // everything on the middle line
    const HumanoidMap m = humanoid_map(r.joints);
    CHECK_FALSE(m.humanoid);
    CHECK(has(m.problems, "left and right limbs are not on two sides"));
}

CM_TEST(humanoid, low_hanging_arms_still_stand_upright) {
    // An A-pose with the hands at hip height: a humanoid, and no close call.
    Rig r = human();
    auto hands_at = [&](float elbow, float wrist) {
        for (const char* s : {"L", "R"}) {
            r.joints[static_cast<size_t>(r.find(std::string("Elbow") + s))].pos[2] = -elbow;
            r.joints[static_cast<size_t>(r.find(std::string("Wrist") + s))].pos[2] = -wrist;
        }
    };
    hands_at(46, 36);
    HumanoidMap m = humanoid_map(r.joints);
    CHECK(m.humanoid);
    CHECK_FALSE(m.doubtful);
    // Arms that reach the ground (a long-armed dredge toy): still a humanoid, but doubtful.
    hands_at(30, 6);
    m = humanoid_map(r.joints);
    CHECK(m.humanoid);
    CHECK(m.doubtful);
    CHECK(m.handHeight < 0.2f);
}
