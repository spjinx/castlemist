/// @file
/// @brief The ground tree of the Unity export and its player (castlemist/ripper/move_pad.h):
///        where the clips lie, how much of each plays, that Unity's builder goes by the same
///        rules, and that the pad and the export pick the same clips on the archive.

#include "ripper_real_data.h"

#include "castlemist/db/index_db.h"
#include "castlemist/native/granny_pose.hpp"
#include "castlemist/ripper/blend_tree.h"
#include "castlemist/ripper/clip_feet.h"
#include "castlemist/ripper/move_data.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

using namespace castlemist::ripper;
namespace cm = castlemist::model;
namespace ex = castlemist::extract;
namespace gr = castlemist::granny;

namespace {

/// A plan of its states' names alone: clip i is that of state i.
struct Made {
    AnimatorPlan plan;
    std::vector<float> speeds;
    std::vector<MoveClip> clips;
    Made& add(const std::string& state, float inches, float yaw = 0.0f, float seconds = 1.0f) {
        AnimatorState s;
        s.name = state;
        s.clip = static_cast<int>(speeds.size());
        s.yawDegrees = yaw;
        plan.states.push_back(s);
        plan.clips.push_back(s.clip);
        speeds.push_back(inches);
        MoveClip c;
        c.name = state;
        c.duration = seconds;
        c.speed = inches;
        clips.push_back(c);
        return *this;
    }
};
constexpr float kWalk = 78.74016f, kRun = 208.6614f, kSprint = 295.2756f;   // 2, 5.3 and 7.5 m/s

/// A player's body: eight ways to walk and run, three to sprint.
Made body() {
    Made m;
    m.add("Ground Idle", 0.0f, 0.0f, 3.0f).add("Ground Alert", 0.0f, 0.0f, 2.0f);
    m.add("Ground Walk Forward", kWalk, 0, 1.2f).add("Ground Walk Backward", kWalk).add("Ground Walk Left", kWalk, 270);
    m.add("Ground Walk Right", kWalk, 270).add("Ground Walk Forward Left", kWalk, 45).add("Ground Walk Forward Right", kWalk, 315);
    m.add("Ground Run Forward", kRun, 0, 0.7f).add("Ground Run Left", kRun, 0, 0.7f).add("Ground Run Right", kRun, 0, 0.7f);
    m.add("Ground Run Forward Left", kRun, 45, 0.7f).add("Ground Run Forward Right", kRun, 315, 0.7f);
    m.add("Ground Sprint Forward", kSprint, 0, 0.6f).add("Ground Sprint Forward Left", kSprint, 45, 0.6f);
    m.add("Ground Sprint Forward Right", kSprint, 315, 0.6f).add("Air Jump", 0.0f);
    return m;
}
GroundTree tree_of(const Made& m) { return ground_tree(m.plan, m.speeds); }

float share(const GroundTree& t, const std::string& state, float right, float ahead) {
    const std::vector<float> w = place_shares(t.places, right, ahead);
    for (size_t i = 0; i < w.size(); ++i)
        if (t.places[i].state == state) return w[i];
    return -1.0f;
}
float sum(const std::vector<float>& w) {
    float all = 0.0f;
    for (float v : w) all += v;
    return all;
}

std::string squeezed(const std::string& s) {
    std::string out;
    for (char c : s)
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t') {
            if (!out.empty() && out.back() != ' ') out += ' ';
        } else {
            out += c;
        }
    return out;
}

}  // namespace

// -------------------------------------------------------------------- feet --

namespace {

/// Two feet under a hip 40 high that go round once a second. Each stands for the first part of its round
/// and goes back 80 a second there; @p speeds: another speed for the right one, @p lift: how high both go,
/// @p same: both at once.
gr::Anim two_feet(float left, float right, float lift, bool same = false) {
    gr::Anim a;
    a.valid = true;
    a.duration = 1.0f;
    for (const bool r : {false, true}) {
        gr::Track t;
        t.name = r ? "footr" : "footl";
        t.pos.fmt = gr::F_K32fC32f;
        t.pos.degree = 1;
        t.pos.dim = 3;
        const float speed = r ? right : left, stand = 0.6f;
        for (int i = 0; i <= 120; ++i) {
            const float at = static_cast<float>(i) / 120.0f, own = std::fmod(at + (r && !same ? 0.5f : 0.0f), 1.0f);
            const float swing = own < stand ? 0.0f : (own - stand) / (1.0f - stand);
            const float y = own < stand ? speed * (own - stand / 2) : speed * stand * (0.5f - swing);
            t.pos.knots.push_back(at);
            t.pos.controls.insert(t.pos.controls.end(), {r ? -5.0f : 5.0f, y, 40.0f - lift * std::sin(3.14159265f * swing)});
        }
        a.tracks.push_back(std::move(t));
    }
    return a;
}

/// Up is -Z: the hip at 40, the feet on the ground.
struct Legs {
    float hip[3] = {0, 0, -40}, foot[3] = {0, 0, 40};
    std::vector<gr::PoseBone> bones = {{"hip", -1, hip}, {"footl", 0, foot}, {"footr", 0, foot}};
};

}  // namespace

CM_TEST(ripper_move_pad, standing_feet_tell_how_fast_a_clip_goes) {
    const Legs legs;
    CHECK_NEAR(feet_speed(legs.bones, two_feet(80, 80, 6)), 80.0f, 0.5f);
    CHECK_NEAR(feet_speed(legs.bones, two_feet(-200, -200, 6)), 200.0f, 1.0f);   // backward
    CHECK_NEAR(feet_speed(legs.bones, two_feet(80, 88, 6)), 84.0f, 1.0f);       // a limp
}

CM_TEST(ripper_move_pad, feet_that_do_not_walk_tell_nothing) {
    const Legs legs;
    CHECK_EQ(feet_speed(legs.bones, two_feet(80, 80, 0)), 0.0f);          // slides or hangs: no lift
    CHECK_EQ(feet_speed(legs.bones, two_feet(80, 160, 6)), 0.0f);         // the two do not agree
    CHECK_EQ(feet_speed(legs.bones, two_feet(80, -80, 6)), 0.0f);         // one each way
    CHECK_EQ(feet_speed(legs.bones, two_feet(80, 80, 6, true)), 0.0f);    // both at once: swims, jumps
    CHECK_EQ(feet_speed(legs.bones, two_feet(0, 0, 6)), 0.0f);            // on the spot
    CHECK_EQ(feet_speed({}, two_feet(80, 80, 6)), 0.0f);
    CHECK_EQ(feet_speed(legs.bones, gr::Anim{}), 0.0f);
}

// ------------------------------------------------------------------ places --

CM_TEST(ripper_move_pad, every_clip_lies_where_it_goes_and_how_fast) {
    const GroundTree t = tree_of(body());
    CHECK_EQ(t.places.size(), size_t(15));   // not the ready stance, not the jump
    CHECK_EQ(t.places[0].state, std::string("Ground Idle"));
    CHECK_NEAR(t.places[0].speed(), 0.0f, 1e-6);
    CHECK(t.moves());
    const auto at = [&](const std::string& n) {
        for (const MovePlace& p : t.places)
            if (p.state == n) return p;
        return MovePlace{};
    };
    CHECK_NEAR(at("Ground Walk Forward").ahead, 2.0f, 1e-3);
    CHECK_NEAR(at("Ground Walk Backward").ahead, -2.0f, 1e-3);
    CHECK_NEAR(at("Ground Run Left").right, -5.3f, 1e-3);
    CHECK_NEAR(at("Ground Run Left").ahead, 0.0f, 1e-6);
    CHECK_NEAR(at("Ground Sprint Forward Right").right, 7.5f * std::sqrt(0.5f), 1e-3);
    CHECK_NEAR(at("Ground Sprint Forward Right").ahead, 7.5f * std::sqrt(0.5f), 1e-3);
    CHECK_NEAR(at("Ground Sprint Forward Right").yaw, -45.0f, 1e-3);   // turned to the right
    CHECK_NEAR(at("Ground Run Forward Left").yaw, 45.0f, 1e-3);
    CHECK(at("Ground Run Forward").ownSpeed);
}

CM_TEST(ripper_move_pad, a_weapon_stands_ready_and_a_clip_without_a_speed_says_so) {
    Made m = body();
    m.plan.stance = 'g';
    CHECK_EQ(tree_of(m).places[0].state, std::string("Ground Alert"));
    m.plan.states[1].clip = -1;
    CHECK_EQ(tree_of(m).places[0].state, std::string("Ground Idle"));

    const Made some = Made().add("Ground Idle", 0).add("Ground Walk Forward", 0).add("Ground Run Forward", kRun);
    const GroundTree feet = ground_tree(some.plan, some.speeds, {0.0f, kWalk, kWalk});   // only where there is no other
    CHECK(!feet.places[1].ownSpeed && feet.places[1].byFeet);
    CHECK_NEAR(feet.places[1].ahead, 2.0f, 1e-3);
    CHECK(feet.places[2].ownSpeed && !feet.places[2].byFeet);
    CHECK_NEAR(feet.places[2].ahead, 5.3f, 1e-3);
    const GroundTree t = tree_of(some);
    CHECK_FALSE(t.places[1].byFeet);
    CHECK_FALSE(t.places[1].ownSpeed);
    CHECK_NEAR(t.places[1].ahead, kNoClipSpeed, 1e-6);
    CHECK_FALSE(tree_of(Made().add("Ground Idle", 0).add("Air Fall", 0)).moves());
}

CM_TEST(ripper_move_pad, the_rings_have_the_speed_of_the_clip_ahead) {
    const std::vector<MoveRing> r = ground_rings(tree_of(body()));
    CHECK_EQ(r.size(), size_t(3));
    CHECK_EQ(r[0].name, std::string("Walk"));
    CHECK_NEAR(r[1].speed, 5.3f, 1e-3);
    CHECK_EQ(r[2].name, std::string("Sprint"));
    const std::vector<MoveRing> same = ground_rings(tree_of(Made().add("Ground Walk Left", 40).add("Ground Run Forward", 200).add("Ground Sprint Forward", 200)));
    CHECK_EQ(same.size(), size_t(2));
    CHECK_EQ(same[1].name, std::string("Run, sprint"));
}

CM_TEST(ripper_move_pad, only_stances_with_ground_clips_of_their_own_are_offered) {
    const auto tok = [](const char* s) { return cm::tokenizeBoneName(s); };
    const auto state = [&](const char* name, const char* clip) {
        cm::AnimMachineState s;
        s.name = name;
        cm::AnimMachineAction a;
        a.kind = cm::AnimMachineAction::PlayAnimation;
        a.sequence = tok(clip);
        s.actions = {a};
        return s;
    };
    cm::AnimMachine m;
    m.states = {state("Ground Idle", "_gmidle"), state("Ground Alert", "_gmalert"), state("Ground Run Forward", "_gmrun____f"),
                state("Air Fall", "_amfall"), state("Ground Walk Forward", "ugmwalk___f")};
    const std::vector<char> got = ground_tree_stances(m, {tok("wgmalert"), tok("ugmrun____f"), tok("gamfall"), tok("ggmrun____f"), tok("ugmwalk___f")});
    CHECK_EQ(std::string(got.begin(), got.end()), std::string("ugw"));
}

// ------------------------------------------------------------------ shares --

CM_TEST(ripper_move_pad, on_a_clip_only_that_clip_plays) {
    const GroundTree t = tree_of(body());
    for (const MovePlace& p : t.places) CHECK_NEAR(share(t, p.state, p.right, p.ahead), 1.0f, 1e-4);
}

CM_TEST(ripper_move_pad, between_two_clips_they_share) {
    const GroundTree t = tree_of(body());
    CHECK_NEAR(share(t, "Ground Walk Forward", 0, 3.65f), 0.5f, 1e-3);   // half way from walk to run
    CHECK_NEAR(share(t, "Ground Run Forward", 0, 3.65f), 0.5f, 1e-3);
    CHECK_NEAR(share(t, "Ground Idle", 0, 0.5f), 0.75f, 1e-3);
    // Half way between straight and the diagonal, at a run.
    const float a = 22.5f * 3.14159265f / 180.0f;
    CHECK_NEAR(share(t, "Ground Run Forward", 5.3f * std::sin(a), 5.3f * std::cos(a)), 0.5f, 1e-3);
    CHECK_NEAR(share(t, "Ground Run Forward Right", 5.3f * std::sin(a), 5.3f * std::cos(a)), 0.5f, 1e-3);
    // Faster than the fastest: that one, no more.
    CHECK_NEAR(share(t, "Ground Sprint Forward", 0, 20.0f), 1.0f, 1e-3);
}

CM_TEST(ripper_move_pad, the_shares_add_up_and_never_jump) {
    const GroundTree t = tree_of(body());
    for (int turn = 0; turn < 360; turn += 5) {
        const float a = static_cast<float>(turn) * 3.14159265f / 180.0f;
        std::vector<float> last;
        for (float v = 0.0f; v < 9.0f; v += 0.02f) {
            const std::vector<float> w = place_shares(t.places, v * std::sin(a), v * std::cos(a));
            CHECK_NEAR(sum(w), 1.0f, 1e-3);
            for (size_t i = 0; i < w.size(); ++i) {
                CHECK(w[i] >= 0.0f && w[i] <= 1.0001f);
                if (!last.empty()) CHECK(std::fabs(w[i] - last[i]) < 0.06f);
            }
            last = w;
        }
    }
}

CM_TEST(ripper_move_pad, left_and_right_are_mirrored) {
    const GroundTree t = tree_of(body());
    for (const float right : {0.4f, 1.7f, 3.0f, 6.0f})
        for (const float ahead : {-3.0f, 0.0f, 1.0f, 4.0f}) {
            CHECK_NEAR(share(t, "Ground Run Left", -right, ahead), share(t, "Ground Run Right", right, ahead), 1e-4);
            CHECK_NEAR(share(t, "Ground Walk Backward", -right, ahead), share(t, "Ground Walk Backward", right, ahead), 1e-4);
        }
    // Two clips that go opposite ways: to the side of both, both count the same.
    const GroundTree two = tree_of(Made().add("Ground Walk Forward", kWalk).add("Ground Walk Backward", kWalk));
    CHECK_NEAR(share(two, "Ground Walk Forward", 2.0f, 0.0f), 0.5f, 1e-3);
    CHECK_NEAR(share(two, "Ground Walk Forward", -2.0f, 0.0f), 0.5f, 1e-3);
    CHECK_NEAR(sum(place_shares(two.places, 0.0f, 0.0f)), 1.0f, 1e-3);
}

CM_TEST(ripper_move_pad, two_clips_in_one_place_halve_it) {
    const GroundTree t = tree_of(Made().add("Ground Idle", 0).add("Ground Walk Forward", 0).add("Ground Run Forward", 0));
    CHECK_NEAR(share(t, "Ground Walk Forward", 0, kNoClipSpeed), 0.5f, 1e-4);
    CHECK_NEAR(share(t, "Ground Run Forward", 0, kNoClipSpeed), 0.5f, 1e-4);
    CHECK(place_shares({}, 1, 1).empty());
}

// ------------------------------------------------------------------ player --

CM_TEST(ripper_move_pad, the_velocity_follows_the_dot_and_the_clips_go_round_together) {
    const Made m = body();
    MovePad pad(tree_of(m), m.clips);
    CHECK_EQ(pad.layers().size(), size_t(1));   // standing, before the first step
    CHECK_NEAR(pad.reach(), 7.5f * 1.1f, 1e-2);
    pad.ask(100.0f, 0.0f);
    CHECK_NEAR(pad.asked_right(), pad.reach(), 1e-3);
    pad.ask(0.0f, 3.65f);
    pad.step(0.02f);
    CHECK(pad.ahead() > 0.1f && pad.ahead() < 3.0f);
    for (int i = 0; i < 100; ++i) pad.step(0.02f);
    CHECK_NEAR(pad.speed(), 3.65f, 1e-4);
    CHECK_EQ(pad.layers().size(), size_t(2));
    // Walk 1.2 s, run 0.7 s, half and half: a round takes 0.95 s, and both are at the same part of it.
    const MoveLayer walk = pad.layers()[0], run = pad.layers()[1];
    CHECK_NEAR(walk.time / 1.2f, run.time / 0.7f, 1e-4);
    pad.step(0.095f);
    const float went = pad.layers()[0].time / 1.2f - walk.time / 1.2f;
    CHECK_NEAR(went < 0 ? went + 1 : went, 0.1f, 1e-3);
    // A diagonal is the straight clip, turned.
    pad.ask(3.0f, 3.0f);
    for (int i = 0; i < 100; ++i) pad.step(0.02f);
    for (const MoveLayer& l : pad.layers()) CHECK_NEAR(l.yaw, -45.0f, 1e-3);
    pad.ask(0.0f, 0.0f);
    for (int i = 0; i < 100; ++i) pad.step(0.02f);
    CHECK_EQ(pad.layers().size(), size_t(1));
    CHECK_EQ(pad.layers()[0].clip, 0);
}

CM_TEST(ripper_move_pad, a_turned_layer_turns_the_figure_in_its_share) {
    // One root and a bone on it; the clip leaves both where the rig has them.
    const float root[3] = {1, 2, 3}, arm[3] = {0, -4, 1}, tilt[4] = {0.3f, 0.1f, 0.2f, 0.927f};
    std::vector<gr::PoseBone> bones(2);
    bones[0].name = "root";
    bones[0].parent = -1;
    bones[0].localPos = root;
    bones[0].localQuat = tilt;
    bones[1].name = "arm";
    bones[1].parent = 0;
    bones[1].localPos = arm;
    const gr::Anim clip{};
    const std::vector<int> none(2, -1);
    const auto pose = [&](std::vector<gr::PoseLayer> layers, float yaw) {
        std::vector<gr::PoseXform> out;
        gr::composeMix(bones, layers, yaw, 0.0f, out);
        return out;
    };
    const auto same = [](const std::vector<gr::PoseXform>& a, const std::vector<gr::PoseXform>& b) {
        for (size_t i = 0; i < a.size(); ++i) {
            for (int k = 0; k < 3; ++k) CHECK_NEAR(a[i].pos[k], b[i].pos[k], 1e-4);
            for (int k = 0; k < 9; ++k) CHECK_NEAR(a[i].lin[k], b[i].lin[k], 1e-4);
        }
    };
    const gr::PoseLayer plain{&clip, &none, 0.0f, 1.0f, false};
    gr::PoseLayer turned = plain;
    turned.yaw = 0.8f;
    same(pose({turned}, 0.0f), pose({plain}, 0.8f));     // alone: as if the whole figure is turned
    same(pose({turned, turned}, 0.5f), pose({plain}, 1.3f));
    // Half of it turned by 0.8: the turn itself is half as much.
    std::vector<gr::PoseXform> half = pose({plain, turned}, 0.0f), as = pose({plain}, 0.4f);
    for (int k = 0; k < 9; ++k) CHECK_NEAR(half[0].lin[k], as[0].lin[k], 1e-4);
}

// ------------------------------------------------------------------ export --

// Unity builds the tree from the plan by itself. When its rules change, ground_tree() has to follow.
CM_TEST(ripper_move_pad, unity_builds_the_tree_by_the_same_rules) {
    std::ifstream f(std::filesystem::path(CM_TEST_DATA_DIR) / "../../tools/unity/CastlemistAvatar/Editor/GW2Animator.cs", std::ios::binary);
    const std::string cs = squeezed(std::string(std::istreambuf_iterator<char>(f), {}));
    CHECK_FALSE(cs.empty());
    for (const char* rule : {
             "blendType = BlendTreeType.FreeformDirectional2D, blendParameter = \"VelocityX\", blendParameterY = \"VelocityZ\"",
             "if (centre != null) tree.AddChild(centre, Vector2.zero);",
             "float speed = speeds.TryGetValue(states[n].clip, out float v) && v > 0.01f ? v : fallbackSpeed; tree.AddChild(m, Direction(n) * speed);",
             "string idleName = weapon && states.TryGetValue(\"Ground Alert\", out var alert) && clips.ContainsKey(alert.clip ?? \"\") ? \"Ground Alert\" : \"Ground Idle\";",
             "n.StartsWith(\"Ground Walk\") || n.StartsWith(\"Ground Run\") || n.StartsWith(\"Ground Sprint\")",
             "idleMotion, moveNames, 5f);",
             "if (name.Contains(\"Forward\")) z += 1; if (name.Contains(\"Backward\")) z -= 1; if (name.EndsWith(\" Left\")) x -= 1; "
             "if (name.EndsWith(\" Right\")) x += 1; var d = new Vector2(x, z); return d == Vector2.zero ? new Vector2(0, 1) : d.normalized;",
             "return Turned(c, -s.yawDegrees,",
         }) {
        if (cs.find(rule) == std::string::npos) std::printf("    not in GW2Animator.cs any more: %s\n", rule);
        CHECK(cs.find(rule) != std::string::npos);
    }
}

// The export's own text of a plan, letter by letter.
CM_TEST(ripper_move_pad, the_exports_plan_stays_the_same_byte_for_byte) {
    Made m = Made().add("Ground Idle", 0, 0, 3.3333333f).add("Ground Run Forward", 208.66141f, 0, 0.7f).add("Ground Walk Left", 78.7f, 270, 1.1f);
    m.plan.clips = {0, 1, 2, 9};
    const std::vector<std::string> names = {"ugmidle", "ugmrun_f", "ugmwalk_b"};
    const std::vector<float> seconds = {3.3333333f, 0.7f, 1.1f};
    const std::string metres =
        R"({"clips":[{"duration":3.3333332538604736,"moveSpeed":0.0,"name":"ugmidle"},{"duration":0.69999998807)"
        R"(9071,"moveSpeed":5.299999749755859,"name":"ugmrun_f"},{"duration":1.100000023841858,"moveSpeed":1.99)"
        R"(89799224853515,"name":"ugmwalk_b"},{"duration":0.0,"moveSpeed":0.0,"name":null}],"extras":{},"format)"
        R"(":"castlemist-animator","guesses":[],"missing":[],"stance":"u","standIns":[],"states":[{"blendIn":0.)"
        R"(0,"clip":"ugmidle","flags":0,"name":"Ground Idle","source":null,"template":"","yawDegrees":0.0},{"bl)"
        R"(endIn":0.0,"clip":"ugmrun_f","flags":0,"name":"Ground Run Forward","source":null,"template":"","yawD)"
        R"(egrees":0.0},{"blendIn":0.0,"clip":"ugmwalk_b","flags":0,"name":"Ground Walk Left","source":null,"te)"
        R"(mplate":"","yawDegrees":270.0}],"transitions":[],"units":"metres","version":1})";
    CHECK_EQ(animator_json(m.plan, names, seconds, m.speeds, true).dump(), metres);
    const std::string inches =
        R"([{"duration":3.3333332538604736,"moveSpeed":0.0,"name":"ugmidle"},{"duration":0.699999988079071,"mov)"
        R"(eSpeed":208.66140747070313,"name":"ugmrun_f"},{"duration":1.100000023841858,"moveSpeed":78.699996948)"
        R"(24219,"name":"ugmwalk_b"},{"duration":0.0,"moveSpeed":0.0,"name":null}])";
    CHECK_EQ(animator_json(m.plan, names, seconds, m.speeds, false)["clips"].dump(), inches);
}

namespace {

struct Archive {
    Gw2Dat dat;
    ex::AnimGraphView graph;
    const nlohmann::json* tpl = nullptr;
};
Archive& archive() {
    static Archive a;
    const char* path = castlemist::test_ripper::real_dat();
    if (!a.tpl) {
        load_dat_file(a.dat, path);
        a.tpl = castlemist::tpl::get().get();
        a.graph = ex::read_anim_graph(ex::anim_file_reader(a.dat)(184788), *a.tpl);
    }
    return a;
}
MoveModel load(uint32_t file, char stance = 0) {
    Archive& a = archive();
    const auto read = ex::anim_file_reader(a.dat);
    return load_move_model(file, a.graph, [&] { return read_move_library(read); }, *a.tpl, read, {}, stance);
}

}  // namespace

// The same clips, speeds and turns as in the file the export writes, for every stance of a body.
CM_TEST(ripper_move_pad_data, the_pad_and_the_export_make_the_same_tree) {
    Archive& a = archive();
    const char* index = std::getenv("GW2_TEST_INDEX_DB");
    if (!index || !*index) SKIP_NO_DATA("needs GW2_TEST_INDEX_DB");
    std::string err;
    if (!castlemist::db::open(std::filesystem::path(index).wstring(), err)) SKIP_NO_DATA(err);
    constexpr uint32_t kHumanFemale = 29193;
    const auto t0 = std::chrono::steady_clock::now();
    const std::vector<char> stances = load(kHumanFemale).stances;
    std::printf("    stances %s, one read %.1f s\n", std::string(stances.begin(), stances.end()).c_str(),
                std::chrono::duration<float>(std::chrono::steady_clock::now() - t0).count());
    CHECK(stances.size() > 3 && stances[0] == 'u');
    const CharacterAnimator an = plan_character_animator(a.dat, "HumanFemale", std::string(stances.begin(), stances.end()), true);
    castlemist::db::close();
    CHECK_EQ(an.error, std::string());
    CHECK_EQ(an.skeletonFile, kHumanFemale);
    uint64_t hash = 1469598103934665603ull;
    for (const unsigned char c : an.json.dump()) hash = (hash ^ c) * 1099511628211ull;
    std::printf("    export %zu bytes, hash %016llx\n", an.json.dump().size(), static_cast<unsigned long long>(hash));

    for (size_t s = 0; s < stances.size(); ++s) {
        const nlohmann::json& plan = an.json["stances"][s];
        std::map<std::string, float> speeds;
        for (const auto& c : plan["clips"]) speeds.emplace(c["name"].get<std::string>(), c["moveSpeed"].get<float>());
        const MoveModel m = load(kHumanFemale, stances[s]);
        CHECK_EQ(m.error, std::string());
        CHECK(m.setup.stance == stances[s] && m.ground.stance == stances[s]);
        size_t found = 0;
        std::string line;
        for (const auto& st : plan["states"]) {
            const std::string name = st["name"];
            if (!is_ground_tree_state(name) || st["clip"].is_null()) continue;
            const auto p = std::find_if(m.ground.places.begin(), m.ground.places.end(), [&](const MovePlace& x) { return x.state == name; });
            if (p == m.ground.places.end()) {
                CHECK(name == "Ground Idle" || name == "Ground Alert");
                continue;
            }
            ++found;
            // The export names a second clip of the same name "name_2".
            const std::string clip = clip_name_of(m.setup.clips[static_cast<size_t>(p->clip)].token), out = st["clip"];
            CHECK_EQ(out.substr(0, clip.size()), clip);
            const float speed = speeds.at(out);
            if (p->ownSpeed && p != m.ground.places.begin()) CHECK_NEAR(p->speed(), speed, 1e-3);
            CHECK_NEAR(std::cos((p->yaw - st["yawDegrees"].get<float>()) * 3.14159265f / 180.0f), 1.0f, 1e-5);
            char b[96];
            std::snprintf(b, sizeof b, " %s=%s@%.2f/%.0f", name.c_str() + 7, clip.c_str(), p->speed(), p->yaw);
            line += b;
        }
        CHECK_EQ(found, m.ground.places.size());
        CHECK(m.ground.moves());
        std::printf("    %s:%s\n", stance_label(stances[s]).c_str(), line.c_str());
    }
}

// Clips that hold a speed, measured as if they did not; then the walk with a scepter, which holds none.
CM_TEST(ripper_move_pad_data, the_feet_come_close_to_the_speed_a_clip_holds) {
    Archive& a = archive();
    const auto read = ex::anim_file_reader(a.dat);
    size_t known = 0, told = 0, near = 0;
    for (const uint32_t file : {29193u, 1750322u}) {   // a human woman's clips, a creature
        const MoveModel m = load(file);
        CHECK_EQ(m.error, std::string());
        const cm::Skeleton rig = rig_of(read(file), *a.tpl, read);
        CHECK(!rig.bones.empty());
        const std::vector<gr::PoseBone> bones = pose_bones(rig);
        for (const MovePlace& p : m.ground.places) {
            if (p.speed() <= 0.0f || !p.ownSpeed) continue;
            const float feet = feet_speed(bones, (*m.clips)[static_cast<size_t>(p.clip)]) * 0.0254f;
            ++known;
            if (feet <= 0.0f) continue;
            ++told;
            near += std::fabs(feet / p.speed() - 1.0f) < 0.1f;
            std::printf("    %u %s: holds %.2f, feet %.2f\n", file, p.state.c_str(), p.speed(), feet);
        }
    }
    std::printf("    %zu clips, the feet tell for %zu, %zu within a tenth\n", known, told, near);
    CHECK(known >= 10 && told * 2 > known && near * 10 >= told * 8);

    const MoveModel m = load(29193, 'a');
    const auto walk = std::find_if(m.ground.places.begin(), m.ground.places.end(), [](const MovePlace& p) { return p.state == "Ground Walk Forward"; });
    CHECK(walk != m.ground.places.end());
    CHECK(!walk->ownSpeed && walk->byFeet);
    CHECK_NEAR(walk->speed(), 2.03f, 0.1f);   // the bare walk holds 80 inches
}

CM_TEST(ripper_move_pad_data, creatures_have_a_pad_and_mounts_have_none) {
    for (const uint32_t file : {1750322u, 16010u}) {   // the second: a human
        const MoveModel m = load(file);
        CHECK_EQ(m.error, std::string());
        CHECK(m.ground.moves());
        std::printf("    %u, stances %s:", file, std::string(m.stances.begin(), m.stances.end()).c_str());
        for (const MoveRing& r : ground_rings(m.ground)) std::printf(" %s %.2f", r.name.c_str(), r.speed);
        std::printf(", %zu clips\n", m.ground.places.size());
        MovePad pad(m.ground, m.setup.clips);
        pad.ask(0.0f, pad.reach());
        for (int i = 0; i < 60; ++i) pad.step(0.05f);
        CHECK_NEAR(sum(pad.shares()), 1.0f, 1e-3);
    }
    for (const uint32_t file : {1749836u, 2245424u}) {
        const MoveModel mount = load(file);
        CHECK_EQ(mount.error, std::string());
        CHECK(mount.mount);
        CHECK_FALSE(mount.ground.moves());
        CHECK(mount.stances.empty());
    }
}
