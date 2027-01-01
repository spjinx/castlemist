/// @file
/// @brief The game's aim settings (castlemist/extract/aim_ik.h) and the turn made with them
///        (castlemist/extract/aim_pose.h): a made-up anic file and rig, and the archive's own.

#include "test_framework.h"

#include "anim_view_fixture.h"

#include "castlemist/extract/aim_ik.h"
#include "castlemist/extract/aim_pose.h"
#include "castlemist/native/gw2model.hpp"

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

namespace {

constexpr float kDegree = 3.14159265f / 180.0f;

struct Bone { const char* name; float clamp, weight; };

/// One setting at @p at, with its bones after it.
void put_aim(Payload& p, size_t at, const char* name, const std::vector<Bone>& bones, const char* target) {
    p.u64(at, tok(name));
    p.u64(at + 8, tok("ikeye"));
    p.u64(at + 16, tok("iksight"));
    p.u64(at + 24, tok("head"));
    p.f32(at + 32, 90 * kDegree);
    p.f32(at + 36, 30 * kDegree);
    p.f32(at + 40, 1000);
    p.f32(at + 44, 700);
    if (!bones.empty()) {
        const size_t b = p.alloc(20 * bones.size());
        p.arr(at + 48, uint32_t(bones.size()), b);
        for (size_t i = 0; i < bones.size(); ++i) {
            p.u64(b + 20 * i, tok(bones[i].name));
            p.f32(b + 20 * i + 8, bones[i].clamp);
            p.f32(b + 20 * i + 12, bones[i].weight);
            p.f32(b + 20 * i + 16, 0.1f);
        }
    }
    if (target) {
        const size_t t = p.alloc(8);
        p.u64(t, tok(target));
        p.arr(at + 56, 1, t);
    }
    p.u8(at + 64, 3);
}

/// Four settings and one leg, as the game lays them out with 32-bit pointers.
std::vector<uint8_t> aim_payload() {
    Payload p;
    const size_t root = p.alloc(16), aims = p.alloc(4 * 65);
    p.arr(root, 4, aims);
    put_aim(p, aims, "disabled", {}, nullptr);
    put_aim(p, aims + 65, "idle", {{"spine", 30 * kDegree, 0.4f}, {"neck", 30 * kDegree, 0.2f}, {"head", 30 * kDegree, 0.4f}}, "aura");
    put_aim(p, aims + 130, "stiff", {{"spine", 5 * kDegree, 0.6f}, {"head", 80 * kDegree, 0.4f}}, "aura");
    put_aim(p, aims + 195, "tail", {{"tail", 30 * kDegree, 1.0f}}, "aura");
    const size_t group = p.alloc(16), leg = p.alloc(42), bones = p.alloc(24), ray = p.alloc(16);
    p.arr(root + 8, 1, group);
    p.u64(group, tok("crab"));
    p.arr(group + 8, 1, leg);
    p.u64(leg, tok("left"));
    p.f32(leg + 16, 0.9f);
    p.f32(leg + 20, 0.1f);
    p.f32(leg + 24, 0.5f);
    p.arr(leg + 28, 3, bones);
    p.u64(bones, tok("lfoot"));
    p.u64(bones + 8, tok("lknee"));
    p.u64(bones + 16, tok("lhip"));
    p.ptr(leg + 36, ray);
    p.u8(leg + 40, 1);
    p.u32(ray, 1);
    p.f32(ray + 12, 1.0f);
    return p.b;
}
std::vector<uint8_t> aim_file(std::vector<uint8_t> payload = aim_payload(), uint16_t version = 0) {
    return make_packfile("anic", {{"mach", 1, mach_payload()}, {"cnfg", version, std::move(payload)}});
}

/// A body along -Z (up), looking along -Y: hip, spine, neck, head, and on it the two eyes.
struct Rig {
    std::vector<const char*> names{"hip", "spine", "neck", "head", "ikeye", "iksight", "hand"};
    std::vector<int> parents{-1, 0, 1, 2, 3, 4, 1};
    ex::AimPose::Pose pose{7};
    ex::AimPose aim;

    explicit Rig(const std::vector<uint8_t>& file = aim_file()) {
        const float at[7][3] = {{0, 0, 0}, {0, 0, -20}, {0, 0, -30}, {0, 0, -35}, {0, -3, -38}, {0, -13, -38}, {20, 0, -20}};
        for (size_t i = 0; i < 7; ++i) std::memcpy(pose[i].pos, at[i], sizeof at[i]);
        std::vector<uint64_t> tokens;
        for (const char* n : names) tokens.push_back(tok(n));
        aim.set_rig(std::make_shared<const ex::AimIkDoc>(ex::read_aim_ik(file)), tokens, parents);
        aim.set_strength(1);   // as with someone picked as the target
    }
    /// The pose with the turn, all the way.
    ex::AimPose::Pose looking_at(std::array<float, 3> target, const char* asked = nullptr) {
        aim.set_on(true);
        aim.settle(pose, target.data(), asked ? tok(asked) : 0);
        return turned();
    }
    ex::AimPose::Pose turned() const {
        ex::AimPose::Pose out = pose;
        aim.apply(out);
        return out;
    }
};

/// Where the eyes of @p p look: degrees to the side and up.
std::array<float, 2> look(const ex::AimPose::Pose& p) {
    const float x = p[5].pos[0] - p[4].pos[0], y = p[5].pos[1] - p[4].pos[1], z = p[5].pos[2] - p[4].pos[2];
    return {std::atan2(x, -y) / kDegree, std::asin(std::clamp(-z / std::sqrt(x * x + y * y + z * z), -1.0f, 1.0f)) / kDegree};
}
/// A place @p side degrees to the side and @p up up, far from the head.
std::array<float, 3> place(float side, float up) {
    const float s = side * kDegree, u = up * kDegree;
    return {5000 * std::sin(s) * std::cos(u), -5000 * std::cos(s) * std::cos(u), -35 - 5000 * std::sin(u)};
}
bool near(float a, float b, float by = 0.05f) { return std::fabs(a - b) <= by; }
/// How far a bone of @p b is turned from the same one in @p a, in degrees.
float turn_of(const ex::AimPose::Pose& a, const ex::AimPose::Pose& b, size_t bone) {
    float trace = 0;
    for (int i = 0; i < 9; ++i) trace += a[bone].lin[i] * b[bone].lin[i];
    return std::acos(std::clamp((trace - 1) / 2, -1.0f, 1.0f)) / kDegree;
}
float apart(const PoseXform& a, const PoseXform& b) {
    return std::hypot(a.pos[0] - b.pos[0], a.pos[1] - b.pos[1], a.pos[2] - b.pos[2]);
}

} // namespace

CM_TEST(extract_aim, settings_are_read) {
    const ex::AimIkDoc d = ex::read_aim_ik(aim_file());
    CHECK_EQ(d.error, std::string());
    CHECK(d.ok);
    CHECK_EQ(d.aims.size(), size_t(4));
    CHECK_EQ(d.groups.size(), size_t(1));
    if (d.aims.size() != 4 || d.groups.size() != 1) return;
    CHECK(d.aims[0].name == tok("disabled") && d.aims[0].bones.empty() && d.aims[0].targets.empty());
    const ex::AimConfig& idle = d.aims[1];
    CHECK(d.find(tok("idle")) == &d.aims[1]);
    CHECK(d.find(tok("nobody")) == nullptr);
    CHECK(idle.eye == tok("ikeye") && idle.sight == tok("iksight") && idle.end == tok("head"));
    CHECK_EQ(idle.bones.size(), size_t(3));
    CHECK(idle.bones[1].bone == tok("neck") && idle.bones[1].weight == 0.2f && near(idle.bones[1].clamp / kDegree, 30));
    CHECK(idle.targets == std::vector<uint64_t>{tok("aura")});
    CHECK_EQ(int(idle.flags), 3);
    CHECK_EQ(idle.frustum_length, 1000.0f);
    const ex::IkChainGroup& g = d.groups[0];
    CHECK(g.name == tok("crab") && g.chains.size() == 1);
    CHECK((g.chains[0].bones == std::vector<uint64_t>{tok("lfoot"), tok("lknee"), tok("lhip")}));
    CHECK(g.chains[0].ray && g.chains[0].ray_flags == 1 && g.chains[0].ray_direction[2] == 1.0f && g.chains[0].target_mode == 1);
}

// A damaged file reads as nothing at all, with a reason; none of these may crash.
CM_TEST(extract_aim, damaged_settings_are_turned_down) {
    CHECK(!ex::read_aim_ik({}).ok);
    CHECK(!ex::read_aim_ik(make_packfile("anic", {{"mach", 1, mach_payload()}})).ok);
    CHECK(!ex::read_aim_ik(make_packfile("MODL", {{"cnfg", 0, aim_payload()}})).ok);
    CHECK(!ex::read_aim_ik(aim_file(aim_payload(), 1)).ok);

    const auto with = [](size_t at, uint32_t value) {
        Payload p{aim_payload()};
        p.u32(at, value);
        return ex::read_aim_ik(aim_file(p.b));
    };
    CHECK(!with(0, 0x7fffffff).ok);        // more settings than there is file
    CHECK(!with(4, 0x7fffff00).ok);        // a table past the end
    CHECK(!with(8, 100000).ok);            // more legs
    CHECK(!with(16 + 65 + 48, 0x01000000).ok);   // more bones
    CHECK(!with(16 + 65 + 32, 0x7fc00000).ok);   // no number
    CHECK(!with(16 + 65 + 32, 0x44000000).ok);   // no angle
    for (const ex::AimIkDoc& d : {with(0, 0x7fffffff), with(16 + 65 + 32, 0x7fc00000)}) CHECK(!d.error.empty() && d.aims.empty() && d.groups.empty());

    const std::vector<uint8_t> whole = aim_file();
    for (size_t n = 0; n < whole.size(); n += 3) {
        std::vector<uint8_t> cut(whole.begin(), whole.begin() + std::ptrdiff_t(n));
        (void)ex::read_aim_ik(cut);
    }
    size_t read = 0;
    for (size_t at = 0; at + 4 <= aim_payload().size(); ++at) read += with(at, 0xffffffff).ok;
    CHECK(read < aim_payload().size());
}

CM_TEST(extract_aim, a_setting_fits_a_rig_that_has_every_bone) {
    const ex::AimIkDoc d = ex::read_aim_ik(aim_file());
    const std::vector<uint64_t> joints{tok("spine"), tok("neck"), tok("head"), tok("ikeye"), 0, tok("iksight")};
    const ex::AimFit yes = ex::aim_fit(d.aims[1], joints), no = ex::aim_fit(d.aims[3], joints), off = ex::aim_fit(d.aims[0], joints);
    CHECK(yes.ok() && yes.eye == 3 && yes.sight == 5 && yes.end == 2);
    CHECK((yes.bones == std::vector<int>{0, 1, 2}));
    CHECK(!no.ok() && no.missing == std::vector<uint64_t>{tok("tail")});
    CHECK(!off.ok());   // it turns nothing

    ex::AimPose none;
    CHECK(!none.can_aim());
    none.set_rig(std::make_shared<const ex::AimIkDoc>(d), {tok("hip"), tok("head")}, {-1, 0});
    CHECK(!none.can_aim() && none.setting(tok("idle")) == -1);
    ex::AimPose::Pose pose(2);
    const float at[3] = {0, 0, 0};
    none.set_on(true);
    CHECK(!none.advance(pose, at, 0, 0.1f) && !none.active() && !none.moving());

    const Rig rig;
    CHECK(rig.aim.can_aim());
    CHECK_EQ(rig.aim.setting(0), 1);
    CHECK_EQ(rig.aim.setting(tok("stiff")), 2);
    CHECK_EQ(rig.aim.setting(tok("mount")), 1);      // the file has none of that name
    CHECK_EQ(rig.aim.setting(tok("tail")), 1);       // this rig has no tail
    CHECK_EQ(rig.aim.setting(tok("disabled")), -1);

    // A shark: every bone is there, but the head hangs from the hip and the spine leads to the tail.
    ex::AimPose shark;
    const std::vector<uint64_t> bones{tok("hip"), tok("spine"), tok("neck"), tok("head"), tok("ikeye"), tok("iksight")};
    ex::AimIkDoc spine_only = d;
    for (ex::AimConfig& c : spine_only.aims) std::erase_if(c.bones, [](const ex::AimBone& b) { return b.bone != tok("spine"); });
    const auto doc = std::make_shared<const ex::AimIkDoc>(spine_only);
    shark.set_rig(doc, bones, {-1, 0, 1, 0, 3, 4});
    CHECK(!shark.can_aim());
    shark.set_rig(doc, bones, {-1, 0, 1, 2, 3, 4});
    CHECK(shark.can_aim());
}

CM_TEST(extract_aim, the_eyes_meet_the_target_within_the_games_limits) {
    Rig rig;
    for (const auto& [side, up] : {std::array<float, 2>{40, 0}, {-60, 20}, {10, -25}, {0, 0}, {70, 25}}) {
        const std::array<float, 2> l = look(rig.looking_at(place(side, up)));
        CHECK(near(l[0], side, 0.1f) && near(l[1], up, 0.1f));
    }
    // Past them: 30 degrees up is all, 75 to the side; behind the back it looks straight ahead.
    CHECK(near(look(rig.looking_at(place(0, 80)))[1], 30));
    CHECK(near(look(rig.looking_at(place(76, 0)))[0], 75, 0.2f));
    const std::array<float, 2> behind = look(rig.looking_at(place(170, 10)));
    CHECK(near(behind[0], 0) && near(behind[1], 0));
    const float halfway = look(rig.looking_at(place(98, 0)))[0];
    CHECK(halfway > 20 && halfway < 70);

    // The camera in the head, and a target that is no number: no pose is broken by it.
    for (const float bad : {-35.0f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()})
        for (const PoseXform& b : rig.looking_at({0, 0, bad}))
            CHECK(std::isfinite(b.pos[0]) && std::isfinite(b.pos[1]) && std::isfinite(b.pos[2]) && std::isfinite(b.lin[4]));
}

CM_TEST(extract_aim, each_bone_turns_by_its_share_and_nothing_is_stretched) {
    Rig rig;
    const ex::AimPose::Pose p = rig.looking_at(place(50, 0));
    CHECK(near(turn_of(rig.pose, p, 0), 0));    // the hip stays
    CHECK(near(turn_of(rig.pose, p, 1), 20));   // 0.4 of 50
    CHECK(near(turn_of(rig.pose, p, 2), 30));   // + 0.2
    CHECK(near(turn_of(rig.pose, p, 3), 50));   // + 0.4
    CHECK(near(turn_of(rig.pose, p, 6), 20));   // the hand goes with the spine
    CHECK(apart(p[1], rig.pose[1]) < 1e-4f && apart(p[6], rig.pose[6]) > 5);
    for (size_t i = 1; i < p.size(); ++i) {
        const size_t up = size_t(rig.parents[i]);
        CHECK(near(apart(p[i], p[up]), apart(rig.pose[i], rig.pose[up]), 1e-3f));
    }
    // A bone at its limit hands the rest to the next: 5 of 36 degrees, then the head all it lacks.
    const ex::AimPose::Pose stiff = rig.looking_at(place(60, 0), "stiff");
    CHECK(near(turn_of(rig.pose, stiff, 1), 5));
    CHECK(near(turn_of(rig.pose, stiff, 3), 60));
    CHECK(near(look(stiff)[0], 60, 0.1f));
    // The clip's own look counts: eyes that already meet the target turn nothing.
    Rig there;
    there.pose = p;
    const ex::AimPose::Pose same = there.looking_at(place(50, 0));
    for (size_t i = 0; i < p.size(); ++i) CHECK(apart(same[i], p[i]) < 0.05f);
}

// With nobody picked the body makes 0.7 of the way.
CM_TEST(extract_aim, the_body_makes_a_part_of_the_turn) {
    Rig rig;
    rig.aim.set_strength(ex::AimPose::kNobodyPicked);
    const ex::AimPose::Pose p = rig.looking_at(place(50, 0));
    CHECK(near(turn_of(rig.pose, p, 1), 14) && near(turn_of(rig.pose, p, 3), 35) && near(look(p)[0], 35, 0.1f));
    Rig other;
    other.aim.set_strength(0);
    const ex::AimPose::Pose none = other.looking_at(place(50, 0));
    CHECK(turn_of(other.pose, none, 3) < 0.01f);
}

// The eyes go the rest of the way, together, as far as they can: 30 degrees to the side, 10 up.
CM_TEST(extract_aim, the_eyes_turn_too) {
    Rig rig;
    rig.names.insert(rig.names.end(), {"eyel", "eyer"});
    rig.parents.insert(rig.parents.end(), {3, 3});
    PoseXform eye;
    const float left[3] = {1.2f, -3, -38};
    std::memcpy(eye.pos, left, sizeof left);
    rig.pose.push_back(eye);
    eye.pos[0] = -1.2f;
    rig.pose.push_back(eye);
    std::vector<uint64_t> tokens;
    for (const char* n : rig.names) tokens.push_back(tok(n));
    rig.aim.set_rig(std::make_shared<const ex::AimIkDoc>(ex::read_aim_ik(aim_file())), tokens, rig.parents);
    rig.aim.set_strength(0.7f);
    // Which way an eye looks: its bone's -Y axis.
    const auto looks = [](const PoseXform& b) {
        return std::array<float, 2>{std::atan2(-b.lin[1], b.lin[4]) / kDegree, std::asin(std::clamp(b.lin[7], -1.0f, 1.0f)) / kDegree};
    };
    ex::AimPose::Pose p = rig.looking_at(place(50, 0));
    CHECK(near(turn_of(rig.pose, p, 3), 35));           // the head falls short, the eyes meet the target
    CHECK(near(looks(p[7])[0], 50, 0.1f) && near(looks(p[8])[0], 50, 0.1f));
    for (int k = 0; k < 9; ++k) CHECK(near(p[7].lin[k], p[8].lin[k], 1e-4f));
    CHECK(near(apart(p[7], p[8]), 2.4f, 1e-3f));

    rig.aim.set_strength(0);                            // the head stays: what the eyes do alone
    CHECK(near(looks(rig.looking_at(place(20, 0))[7])[0], 20, 0.1f));
    CHECK(near(looks(rig.looking_at(place(60, 0))[7])[0], 30, 0.1f));
    CHECK(near(looks(rig.looking_at(place(0, 25))[7])[1], 10, 0.1f));
    CHECK(near(looks(rig.looking_at(place(0, -25))[7])[1], -10, 0.1f));
    const std::array<float, 2> corner = looks(rig.looking_at(place(40, 20))[7]);
    CHECK(corner[0] > 5 && corner[0] < 29 && corner[1] > 5 && corner[1] < 10);

    rig.aim.set_on(false);
    const std::array<float, 3> target = place(50, 0);
    rig.aim.settle(rig.pose, target.data(), 0);
    p = rig.turned();
    CHECK(std::memcmp(p.data(), rig.pose.data(), p.size() * sizeof(PoseXform)) == 0);
}

CM_TEST(extract_aim, the_turn_comes_and_goes_smoothly_and_off_changes_nothing) {
    Rig rig;
    const std::array<float, 3> side = place(60, 0), other = place(-60, 0);
    CHECK(!rig.aim.advance(rig.pose, side.data(), 0, 0.1f));
    const auto untouched = [&] {
        const ex::AimPose::Pose p = rig.turned();
        return std::memcmp(p.data(), rig.pose.data(), p.size() * sizeof(PoseXform)) == 0;
    };
    CHECK(!rig.aim.active() && untouched());

    rig.aim.set_on(true);
    float last = 0, biggest = 0;
    int frames = 0;
    const auto run = [&](const std::array<float, 3>& target, uint64_t asked) {
        last = look(rig.turned())[0];
        biggest = 0;
        for (frames = 0; frames < 600; ++frames) {
            rig.aim.advance(rig.pose, target.data(), asked, 1 / 60.0f);
            const float now = look(rig.turned())[0];
            biggest = std::max(biggest, std::fabs(now - last));
            last = now;
            if (!rig.aim.moving()) break;
        }
    };
    run(side, 0);
    CHECK(near(last, 60, 0.2f));
    CHECK(biggest < 8 && frames > 20 && frames < 180);
    CHECK(!rig.aim.advance(rig.pose, side.data(), 0, 0.0f));   // at rest, with time standing still
    run(other, 0);
    CHECK(near(last, -60, 0.2f) && biggest < 14);
    run(other, tok("stiff"));       // another setting takes over without a jump
    CHECK(near(last, -60, 0.2f) && biggest < 3);
    run(other, tok("disabled"));    // a clip that wants to be left alone
    CHECK(near(last, 0) && biggest < 8 && !rig.aim.active());
    run(other, 0);
    CHECK(near(last, -60, 0.2f));

    // A picture keeps the turn it began with.
    const ex::AimPose::State held = rig.aim.state();
    const ex::AimPose::Pose before = rig.turned();
    rig.aim.settle(rig.pose, side.data(), 0);
    CHECK(near(look(rig.turned())[0], 60, 0.1f));
    rig.aim.set_state(held);
    const ex::AimPose::Pose after = rig.turned();
    CHECK(std::memcmp(before.data(), after.data(), before.size() * sizeof(PoseXform)) == 0);

    rig.aim.set_on(false);
    run(other, 0);
    CHECK(near(last, 0) && biggest < 8);
    CHECK(!rig.aim.active() && untouched());
}

CM_TEST(extract_aim, the_rest_pose_leaves_the_skin_where_it_is) {
    // Turned, scaled and moved: model -> bone, for row vectors.
    const float c = std::cos(0.7f), s = std::sin(0.7f);
    const float inverse[16] = {2 * c, 2 * s, 0, 0, -s, c, 0, 0, 0, 0, 0.5f, 0, 3, -4, 5, 1};
    const PoseXform bind = ex::bind_pose(inverse);
    castlemist::granny::PoseBone bone;
    bone.invWorld = inverse;
    float skin[16];
    castlemist::granny::skinMatrix(bone, bind, skin);
    for (int i = 0; i < 16; ++i) CHECK(near(skin[i], i % 5 == 0 ? 1.0f : 0.0f, 1e-5f));
    const float none[16] = {};
    CHECK_EQ(ex::bind_pose(none).lin[0], 1.0f);
}

CM_TEST(extract_aim, a_clip_says_which_setting_it_wants) {
    const cm::Model m = cm::Extractor(model_file(), animTemplate()).extract();
    CHECK_EQ(m.anim.clips.size(), size_t(2));
    if (m.anim.clips.size() != 2) return;
    CHECK_EQ(m.anim.clips[0].aimPreset, tok("melee"));   // its property aimikpreset
    CHECK_EQ(m.anim.clips[1].aimPreset, uint64_t(0));
}
