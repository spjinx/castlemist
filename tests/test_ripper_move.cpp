/// @file
/// @brief Movement as the game picks it (castlemist/ripper/move_state.h, move_tree.h,
///        move_data.h), against docs/research/gw2-proofs-movement.md: the limits between
///        walk, run and sprint, the named transitions, the steps of the blend trees, and
///        the landing tree of the archive with its four inputs.

#include "gw2_fixture.h"

#include "castlemist/ripper/animator.h"
#include "castlemist/ripper/move_data.h"
#include "castlemist/world/load_world.h"
#include "castlemist/world/travel.h"
#include "castlemist/world/water_body.h"

#include <cmath>
#include <cstring>
#include <random>
#include <set>
#include <string>
#include <vector>

using namespace castlemist::ripper;
namespace cm = castlemist::model;
namespace ex = castlemist::extract;
namespace gw2 = castlemist::test::gw2;

namespace {

uint64_t token(const std::string& name) { return cm::tokenizeBoneName(name.c_str()) & 0x0FFFFFFFFFFFFFFFull; }

MoveClip clip(const std::string& name, float seconds = 1.0f, float speed = 0.0f) {
    MoveClip c;
    c.token = token(name);
    c.name = name;
    c.duration = seconds;
    c.speed = speed;
    return c;
}

cm::AnimMachineAction play(const std::string& name, float in = 0.25f, float out = 0.25f, uint32_t flags = 0) {
    cm::AnimMachineAction a;
    a.kind = cm::AnimMachineAction::PlayAnimation;
    a.sequence = token(name);
    a.blendInTime = in;
    a.blendOutTime = out;
    a.flags = flags;
    return a;
}
cm::AnimMachineState state(const std::string& name, const std::string& clip_name) {
    cm::AnimMachineState s;
    s.name = name;
    s.actions = {play(clip_name)};
    return s;
}
cm::AnimMachineTransition change(const std::string& target, const std::string& name, const std::string& clip_name) {
    cm::AnimMachineTransition t;
    t.name = name;
    t.targetStateName = target;
    t.actions = {play(clip_name, 0.1f, 0.2f, 0x10)};
    return t;
}

/// A body that walks, runs, sprints forward, falls and lands.
MoveSetup body() {
    cm::AnimMachine m;
    m.states = {state("Ground Idle", "ugmidle"),        state("Ground Alert", "ugmalert"),
                state("Ground Fidget", "ugmfidget"),    state("Ground Walk Forward", "ugmwalk   f"),
                state("Ground Run Forward", "ugmrun    f"), state("Ground Sprint Forward", "ugmsprint f"),
                state("Ground Walk Backward", "ugmwalk   b"), state("Ground Run Left", "ugmrun    l"),
                state("Air Jump", "uamjump"),           state("Air Fall", "uamfall")};
    m.states[0].transitions = {change("Ground Run Forward", "", "ugtidlerunf")};
    m.states[9].transitions = {change("Ground Idle", "Land", "uamland    s")};
    MoveSetup s;
    s.machine = std::make_shared<const cm::AnimMachine>(m);
    s.clips = {clip("ugmidle", 3), clip("ugmalert", 2), clip("ugmfidget", 1.5f), clip("ugmwalk   f", 1, 80), clip("ugmrun    f", 0.7f, 210),
               clip("ugmsprint f", 0.6f, 300), clip("ugmwalk   b", 1, 80), clip("ugmrun    l", 0.7f, 190), clip("uamjump", 0.4f),
               clip("uamfall", 0.5f), clip("ugtidlerunf", 0.5f), clip("uamland    s", 0.6f)};
    return s;
}

void run(MoveRunner& r, float seconds) {
    for (float t = 0; t < seconds; t += 1.0f / 60.0f) r.step(1.0f / 60.0f);
}
/// The names that play, strongest first.
std::string strongest(const MoveRunner& r) {
    return r.layers().empty() ? "" : r.setup().clips[static_cast<size_t>(r.layers().front().clip)].name;
}
float ordinary(const std::vector<MoveLayer>& layers) {
    float all = 0;
    for (const MoveLayer& l : layers)
        if (!l.additive) all += l.weight;
    return all;
}

TreeNode leaf(const std::string& name, bool loops = true) {
    TreeNode n;
    n.kind = 1;
    n.token = token(name);
    n.minLoops = n.maxLoops = loops ? -1 : 1;
    return n;
}
/// A tree run at one input for a while; the strength of clip @p at.
struct TreeAt {
    BlendTree tree;
    std::vector<MoveClip> clips;
    MoveParams params;
    std::unique_ptr<TreeRun> run;

    void begin() {
        run = std::make_unique<TreeRun>(tree, clips, [this](uint64_t t) {
            for (size_t i = 0; i < clips.size(); ++i)
                if (clips[i].token == t) return static_cast<int>(i);
            return -1;
        }, 1);
    }
    void go(float seconds) {
        for (float t = 0; t < seconds; t += 0.01f) run->step(0.01f, params);
    }
    float weight(int at) const {
        float w = 0;
        for (const MoveLayer& l : run->layers())
            if (l.clip == at) w += l.weight;
        return w;
    }
};

struct Archive {
    Gw2Dat dat;
    const nlohmann::json* tpl = nullptr;
    ex::AnimGraphView graph;
    std::shared_ptr<const MoveLibrary> library;
};
Archive& archive() {
    static Archive a;
    static int state = 0;
    if (!state) {
        state = 2;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!castlemist::test::gate_data_free() && path && *path && gw2::ensure_template()) {
            try {
                load_dat_file(a.dat, path);
                a.tpl = castlemist::tpl::get().get();
                const auto read = ex::anim_file_reader(a.dat);
                a.graph = ex::read_anim_graph(read(184788), *a.tpl);
                a.library = read_move_library(read);
                if (a.graph.ok) state = 1;
            } catch (const std::exception&) {
            }
        }
    }
    if (state != 1) SKIP_NO_DATA("no Gw2.dat or template (GW2_TEST_DAT, GW2_TEST_TEMPLATE)");
    return a;
}
MoveModel load(uint32_t file) {
    Archive& a = archive();
    return load_move_model(file, a.graph, [&a] { return a.library; }, *a.tpl, ex::anim_file_reader(a.dat));
}

}  // namespace

// ------------------------------------------------------------------- rules --

CM_TEST(ripper_move, walk_run_and_sprint_change_at_the_games_limits) {
    const GaitLimits g;
    CHECK_EQ(gait_state(104.9f, MoveDir::Forward, g), std::string("Ground Walk Forward"));
    CHECK_EQ(gait_state(105.0f, MoveDir::Forward, g), std::string("Ground Run Forward"));
    CHECK_EQ(gait_state(279.9f, MoveDir::ForwardLeft, g), std::string("Ground Run Forward Left"));
    CHECK_EQ(gait_state(280.0f, MoveDir::ForwardRight, g), std::string("Ground Sprint Forward Right"));
    for (const float v : {50.0f, 200.0f, 500.0f}) {
        CHECK_EQ(gait_state(v, MoveDir::Back, g), std::string("Ground Walk Backward"));
        CHECK_EQ(gait_state(v, MoveDir::BackLeft, g), std::string("Ground Walk Backward Left"));
    }
    CHECK_EQ(gait_state(500.0f, MoveDir::Left, g), std::string("Ground Run Left"));
    CHECK_EQ(gait_state(500.0f, MoveDir::Right, g), std::string("Ground Run Right"));
}

CM_TEST(ripper_move, a_creature_has_limits_of_its_own) {
    const GaitLimits g = creature_gaits(60.0f, 300.0f);
    CHECK_NEAR(g.run, 80.0f, 1e-3);
    CHECK_NEAR(g.sprint, 180.0f, 1e-3);
    CHECK_NEAR(creature_gaits(60.0f, 300.0f, 250.0f).sprint, 250.0f, 1e-3);
}

CM_TEST(ripper_move, how_far_it_fell_names_the_landing) {
    CHECK_EQ(landing_name(31.9f), std::string());
    CHECK_EQ(landing_name(32.0f), std::string("Land"));
    CHECK_EQ(landing_name(399.9f), std::string("Land"));
    CHECK_EQ(landing_name(400.0f), std::string("Land Hard"));
}

CM_TEST(ripper_move, a_named_transition_falls_back_as_in_the_game) {
    cm::AnimMachineState s;
    s.name = "Air Fall";
    s.transitions = {change("Ground Idle", "", "a"), change("Ground Idle", "Land", "b"), change("Ground Run Forward", "", "c")};
    CHECK(find_transition(s, "Ground Idle", "Land Hard") == &s.transitions[1]);
    CHECK(find_transition(s, "Ground Idle", "Land") == &s.transitions[1]);
    CHECK(find_transition(s, "Ground Idle", "Lightweight") == &s.transitions[0]);
    CHECK(find_transition(s, "Ground Run Forward", "Land Hard") == &s.transitions[2]);
    CHECK(find_transition(s, "Ground Alert", "Land") == nullptr);
    s.transitions.push_back(change("Ground Idle", "Land Hard", "d"));
    CHECK(find_transition(s, "Ground Idle", "Land Hard") == &s.transitions[3]);
}

CM_TEST(ripper_move, the_keys_make_eight_directions) {
    MoveInput in;
    in.forward = true;
    CHECK(in.direction() == MoveDir::Forward);
    in.right = true;
    CHECK(in.direction() == MoveDir::ForwardRight);
    in.back = true;   // forward and back cancel out
    CHECK(in.direction() == MoveDir::Right);
    in.forward = false;
    CHECK(in.direction() == MoveDir::BackRight);
    in.left = true;
    CHECK(in.direction() == MoveDir::Back);
    in.back = false;
    CHECK_FALSE(in.moving());
}

// ------------------------------------------------------------------ runner --

CM_TEST(ripper_move, it_starts_runs_and_stops) {
    MoveRunner r(body());
    run(r, 0.5f);
    CHECK_EQ(r.status().state, std::string("Ground Idle"));
    CHECK_EQ(strongest(r), std::string("ugmidle"));
    r.input.forward = true;
    r.input.speed = 210;
    run(r, 0.25f);
    CHECK_EQ(r.status().state, std::string("Ground Run Forward"));
    CHECK_EQ(r.status().transition, std::string("Ground Idle to Ground Run Forward"));
    CHECK(r.status().changing);
    CHECK_NEAR(r.status().blendIn, 0.1f, 1e-4);
    CHECK_NEAR(r.status().blendOut, 0.2f, 1e-4);
    CHECK_EQ(strongest(r), std::string("ugtidlerunf"));
    run(r, 1.0f);
    CHECK_NEAR(r.status().speed, 210.0f, 1e-2);
    CHECK_FALSE(r.status().changing);
    CHECK_EQ(strongest(r), std::string("ugmrun    f"));
    CHECK_NEAR(r.layers().front().weight, 1.0f, 1e-3);
    r.input.speed = 300;
    run(r, 1.0f);
    CHECK_EQ(r.status().state, std::string("Ground Sprint Forward"));
    CHECK_EQ(r.status().transition, std::string());
    r.input.forward = false;
    run(r, 0.5f);
    CHECK_EQ(r.status().state, std::string("Ground Idle"));
    CHECK_NEAR(r.status().speed, 0.0f, 1e-4);
}

CM_TEST(ripper_move, the_strengths_always_add_up_to_one) {
    MoveRunner r(body());
    const auto check = [&](float seconds) {
        for (float t = 0; t < seconds; t += 1.0f / 60.0f) {
            r.step(1.0f / 60.0f);
            CHECK_NEAR(ordinary(r.layers()), 1.0f, 1e-3);
            for (const MoveLayer& l : r.layers()) CHECK(l.time >= 0.0f && l.time <= r.setup().clips[static_cast<size_t>(l.clip)].duration);
        }
    };
    check(0.3f);
    r.input.forward = true;
    for (const float v : {210.0f, 80.0f, 300.0f, 210.0f}) {
        r.input.speed = v;
        check(0.15f);
    }
    r.jump();
    check(2.0f);
    r.input.forward = false;
    check(1.0f);
}

CM_TEST(ripper_move, a_run_plays_as_fast_as_the_ground_passes) {
    MoveRunner r(body());
    r.input.forward = true;
    r.input.speed = 105;   // half of what the clip was made for
    run(r, 2.0f);
    CHECK_EQ(strongest(r), std::string("ugmrun    f"));
    const float before = r.layers().front().time;
    r.step(0.1f);
    float gone = r.layers().front().time - before;
    if (gone < 0) gone += 0.7f;
    CHECK_NEAR(gone, 0.05f, 1e-3);
}

CM_TEST(ripper_move, backward_walks_and_a_fight_changes_the_idle) {
    MoveRunner r(body());
    r.input.back = true;
    r.input.speed = 400;
    run(r, 0.5f);
    CHECK_EQ(r.status().state, std::string("Ground Walk Backward"));
    CHECK(r.status().speed <= 105.0f);
    r.input.back = false;
    r.input.alert = true;
    run(r, 0.5f);
    CHECK_EQ(r.status().state, std::string("Ground Alert"));
}

CM_TEST(ripper_move, two_keys_and_the_side_have_the_games_speeds) {
    MoveRunner r(body());
    r.input.speed = 294;
    r.input.left = true;
    run(r, 1.0f);
    CHECK_NEAR(r.status().aside, 180.0f, 0.1f);
    r.input.forward = true;
    run(r, 1.0f);
    CHECK_NEAR(r.status().ahead, 294.0f * 0.7660f, 0.1f);
    CHECK_NEAR(r.status().aside, 294.0f * 0.6428f, 0.1f);
    r.input.forward = false;
    r.input.back = true;
    run(r, 1.0f);
    CHECK_NEAR(r.status().ahead, -105.0f * 0.7660f, 0.1f);
    CHECK_NEAR(r.status().aside, 105.0f * 0.6428f, 0.1f);
}

CM_TEST(ripper_move, a_jump_rises_and_falls_as_long_as_in_the_game) {
    MoveRunner r(body());
    run(r, 1.0f);
    r.input.fall = 56;   // back to the ground it left
    r.jump();
    float up = 0, air = 0;
    for (; r.in_air() && air < 3; air += 0.01f) {
        r.step(0.01f);
        if (r.status().state == "Air Jump") up += 0.01f;
    }
    CHECK_NEAR(up, 0.294f, 0.045f);   // it moves in steps of 0.04 s
    CHECK_NEAR(air, 0.587f, 0.045f);
}

CM_TEST(ripper_move, it_fidgets_now_and_then_and_goes_back) {
    MoveRunner r(body());
    int fidgets = 0;
    bool was = false;
    for (int i = 0; i < 60 * 90; ++i) {
        r.step(1.0f / 60.0f);
        const bool now = r.status().state == "Ground Fidget";
        fidgets += now && !was;
        was = now;
    }
    CHECK(fidgets >= 3);
    CHECK(fidgets <= 18);
}

CM_TEST(ripper_move, a_hard_landing_without_its_own_takes_the_plain_one) {
    for (const auto& [fall, name] : {std::pair{20.0f, ""}, {200.0f, "Land"}, {900.0f, "Land"}}) {
        MoveRunner r(body());
        run(r, 3.0f);
        r.input.fall = fall;
        r.jump();
        run(r, 0.1f);
        CHECK_EQ(r.status().state, std::string("Air Jump"));
        std::string seen;
        for (int i = 0; i < 200 && r.in_air(); ++i) r.step(1.0f / 60.0f);
        CHECK_EQ(r.status().state, std::string("Ground Idle"));
        CHECK_EQ(r.status().transitionName, std::string(name));
        CHECK_EQ(r.status().changing, *name != 0);
    }
}

CM_TEST(ripper_move, a_state_the_machine_lacks_is_said) {
    MoveRunner r(body());
    r.input.left = true;
    r.input.speed = 60;
    run(r, 0.5f);
    CHECK_EQ(r.status().state, std::string("Ground Walk Forward"));
    CHECK_EQ(r.status().notes.size(), size_t(1));
    r.input.speed = 200;
    run(r, 0.5f);
    CHECK_EQ(r.status().state, std::string("Ground Run Left"));
    CHECK(r.status().notes.empty());
}

CM_TEST(ripper_move, only_the_games_list_gives_a_stand_in) {
    MoveSetup s = body();
    s.stance = 'c';
    CHECK_EQ(move_clip(s, token(" gmrun    f"), true), -1);   // "cgmrun    f" is not there
    s.stance = 'u';
    s.clips = {clip("ugmrunup  f"), clip("ugmrun    f")};   // letters where the name has none: another clip
    CHECK_EQ(move_clip(s, token(" gmrun    f"), true), 1);
    s = body();
    s.stance = 'c';
    cm::AnimFallback f;
    f.source = token("cgmrun    f");
    f.targets = {token("wgmrun    f"), token("ugmrun    f")};
    s.fallbacks = {f};
    bool stand_in = false;
    CHECK_EQ(move_clip(s, token(" gmrun    f"), true, &stand_in), 4);
    CHECK(stand_in);
}

// ------------------------------------------------------------------- trees --

CM_TEST(ripper_move_tree, the_stronger_of_two_wins) {
    // Kind 15: a lean to the left or to the right, as strong as the turn.
    TreeAt t;
    t.clips = {clip("left"), clip("right")};
    TreeNode two;
    two.kind = 15;
    two.param = param::kTurnLeft;
    two.param2 = param::kTurnRight;
    two.blendIn = two.blendOut = 0.2f;
    two.children = {1, 2};
    t.tree.nodes = {two, leaf("left"), leaf("right")};
    t.tree.root = 0;
    t.tree.layer = 4;
    t.params.at[param::kTurnLeft].top = t.params.at[param::kTurnRight].top = 160;
    t.begin();
    t.params.set(param::kTurnLeft, 80);
    t.go(1);
    CHECK_NEAR(t.weight(0), 0.5f, 1e-3);
    CHECK_NEAR(t.weight(1), 0.0f, 1e-3);
    t.params.set(param::kTurnRight, 160);
    t.go(0.05f);   // the old side goes first
    CHECK(t.weight(0) < 0.5f);
    CHECK_NEAR(t.weight(1), 0.0f, 1e-3);
    t.go(1);
    CHECK_NEAR(t.weight(0), 0.0f, 1e-3);
    CHECK_NEAR(t.weight(1), 1.0f, 1e-3);
}

CM_TEST(ripper_move_tree, a_mix_goes_by_the_share_of_the_range) {
    TreeAt t;
    t.clips = {clip("run", 0.8f), clip("sprint", 0.6f)};
    TreeNode mix;
    mix.kind = 8;
    mix.param = param::kForward;
    mix.limit = 0.4f;
    mix.limit2 = 0.6f;
    mix.children = {1, 2};
    t.tree.nodes = {mix, leaf("run"), leaf("sprint")};
    t.tree.root = 0;
    t.params.at[param::kForward].top = 600;
    t.begin();
    t.params.set(param::kForward, 200);
    t.go(1);
    CHECK_NEAR(t.weight(0), 1.0f, 1e-3);
    t.params.set(param::kForward, 300);
    t.go(1);
    CHECK_NEAR(t.weight(0), 0.5f, 1e-3);
    CHECK_NEAR(t.weight(1), 0.5f, 1e-3);
    // Both take the same steps.
    float place[2] = {};
    for (const MoveLayer& l : t.run->layers()) place[l.clip] = l.time / t.clips[static_cast<size_t>(l.clip)].duration;
    CHECK_NEAR(place[0], place[1], 1e-3);
    t.params.set(param::kForward, 600);
    t.go(1);
    CHECK_NEAR(t.weight(1), 1.0f, 1e-3);
}

CM_TEST(ripper_move_tree, a_lean_without_weight_still_runs) {
    TreeAt t;
    t.clips = {clip("lean", 0.8f)};
    TreeNode by;
    by.kind = 11;
    by.param = param::kForward;
    by.children = {1};
    t.tree.nodes = {by, leaf("lean")};
    t.tree.nodes[1].additive = true;
    t.tree.root = 0;
    t.params.at[param::kForward].top = 100;
    t.begin();
    t.go(1);
    CHECK(t.run->layers().empty());
    CHECK_EQ(t.run->still().size(), size_t(1));
    t.params.set(param::kForward, 100);
    t.go(1);
    CHECK_EQ(t.run->layers().size(), size_t(1));
    CHECK(t.run->still().empty());
}

CM_TEST(ripper_move_tree, a_clip_in_parts_starts_once_and_goes_round) {
    std::vector<MoveClip> clips = {clip("start", 0.5f), clip("loop", 1.0f), clip("end", 0.25f), clip("all", 1.75f), clip("plain", 1.0f)};
    clips[3].start = 0;
    clips[3].loop = 1;
    clips[3].end = 2;
    const auto part = [&](float time) {
        const MoveLayer l = clip_part(clips, {3, time, 1.0f, false});
        return std::pair{l.clip, std::round(l.time * 100.0f) / 100.0f};
    };
    CHECK(part(0.2f) == (std::pair{0, 0.2f}));
    CHECK(part(0.7f) == (std::pair{1, 0.2f}));
    CHECK(part(1.6f) == (std::pair{2, 0.1f}));
    CHECK_EQ(clip_part(clips, {4, 0.3f, 1.0f, false}).clip, 4);
    float at = 0.0f;
    CHECK_FALSE(advance_clip(clips, 3, at, 1.4f, true));
    CHECK(advance_clip(clips, 3, at, 0.2f, true));   // back to the loop's start, not to the start
    CHECK_NEAR(at, 0.6f, 1e-4);
    CHECK(advance_clip(clips, 3, at, 9.0f, false));
    CHECK_NEAR(at, 1.75f, 1e-4);
    at = 0.9f;
    CHECK(advance_clip(clips, 4, at, 0.2f, true));
    CHECK_NEAR(at, 0.1f, 1e-4);
}

CM_TEST(ripper_move_tree, a_limit_swaps_and_a_test_ends_the_tree) {
    TreeAt t;
    t.clips = {clip("slow"), clip("fast")};
    TreeNode swap;
    swap.kind = 12;
    swap.param = param::kForward;
    swap.limit = 0.5f;
    swap.blendIn = 0.2f;
    swap.children = {2, 3};
    TreeNode ends;
    ends.kind = 20;
    ends.param = param::kKeyForward;
    ends.op = 3;
    ends.limit = 0.5f;
    ends.least = 0.3f;
    ends.blendOut = 0.1f;
    ends.children = {1};
    t.tree.nodes = {ends, swap, leaf("slow"), leaf("fast")};
    t.tree.root = 0;
    t.params.at[param::kForward].top = 600;
    t.params.at[param::kKeyForward].top = 1;
    t.params.set(param::kKeyForward, 1);
    t.begin();
    t.go(1);
    CHECK_NEAR(t.weight(0), 1.0f, 1e-3);
    t.params.set(param::kForward, 400);
    t.go(0.1f);
    CHECK_NEAR(t.weight(0) + t.weight(1), 1.0f, 1e-3);
    CHECK(t.weight(0) > 0.2f && t.weight(1) > 0.2f);
    t.go(0.3f);
    CHECK_NEAR(t.weight(1), 1.0f, 1e-3);
    CHECK_FALSE(t.run->ending());
    t.params.set(param::kKeyForward, 0);
    t.go(0.05f);
    CHECK(t.run->ending());
    t.go(0.2f);
    CHECK(t.run->gone());
}

CM_TEST(ripper_move_tree, a_step_waits_for_a_modifier) {
    for (const uint32_t kind : {16u, 17u, 23u, 25u}) {
        TreeAt t;
        t.clips = {clip("without"), clip("with")};
        TreeNode waits;
        waits.kind = kind;
        waits.modifier = "Aaaaa.bbbbb";
        waits.blendIn = 0.1f;
        waits.children = {1, 2, -1, -1};
        t.tree.nodes = {waits, leaf("without"), leaf("with")};
        t.tree.root = 0;
        t.begin();
        t.go(0.3f);
        CHECK_NEAR(t.weight(0), 1.0f, 1e-3);
        CHECK(t.run->waits_on_skill());   // nobody says what is on
        bool on = false;
        t.params.wears = [&](const std::string& name) { return on && name == "Aaaaa.bbbbb"; };
        t.go(0.3f);
        CHECK_NEAR(t.weight(0), 1.0f, 1e-3);
        CHECK(t.run->waits_on_skill() == (kind == 25));
        on = true;
        t.go(0.3f);
        CHECK_NEAR(t.weight(1), kind == 16 || kind == 23 ? 1.0f : 0.0f, 1e-3);   // 17 asks at its start alone
        t.begin();
        t.go(0.3f);
        CHECK_NEAR(t.weight(1), kind == 25 ? 0.0f : 1.0f, 1e-3);
        on = false;
        t.go(0.3f);
        CHECK_NEAR(t.weight(0), kind == 17 ? 0.0f : 1.0f, 1e-3);
    }
}

CM_TEST(ripper_move_tree, the_games_landing_tree_with_its_four_inputs) {
    Archive& a = archive();
    CHECK(a.library != nullptr);
    std::shared_ptr<const BlendTree> tree;
    for (const auto& t : a.library->trees)
        if (t->name == "T0xy2.Rnqiz") tree = t;
    if (!tree) SKIP_NO_DATA("this archive has no tree T0xy2.Rnqiz");
    struct Case {
        bool forward, back, walk;
        const char* clip;
    };
    for (const Case& c : {Case{false, false, false, "ummlandb   s"}, Case{true, false, false, "ummlandb  fs"},
                          Case{true, false, true, "ummlandwlk"}, Case{false, true, false, "ummland   bs"}}) {
        TreeAt t;
        t.tree = *tree;
        for (const TreeNode& n : tree->nodes)
            if (n.kind <= 2 && n.token) {
                t.clips.push_back(clip(cm::labelName64(n.token)));
                t.clips.back().token = n.token;
            }
        for (const auto& [id, top] : {std::pair{param::kSpeed, 600.0f}, {param::kForward, 600.0f}, {param::kBack, 180.0f},
                                      {param::kKeyForward, 1.0f}, {param::kKeyBack, 1.0f}, {param::kWalk, 1.0f}})
            t.params.at[static_cast<size_t>(id)].top = top;
        t.params.set(param::kKeyForward, c.forward);
        t.params.set(param::kKeyBack, c.back);
        t.params.set(param::kKeys, static_cast<float>(c.forward + c.back));
        t.params.set(param::kWalk, c.walk);
        t.begin();
        t.go(0.05f);
        std::string best;
        float most = 0;
        for (const MoveLayer& l : t.run->layers())
            if (!l.additive && l.weight > most) {
                most = l.weight;
                best = t.clips[static_cast<size_t>(l.clip)].name;
            }
        while (!best.empty() && best.back() == ' ') best.pop_back();
        CHECK_EQ(best, std::string(c.clip));
        if (!c.forward && !c.back) {
            t.go(0.4f);
            CHECK_FALSE(t.run->ending());
            t.params.set(param::kKeyForward, 1);
            t.params.set(param::kKeys, 1);
            t.go(0.05f);
            CHECK(t.run->ending());
        }
    }
}

// ----------------------------------------------------------------- archive --

CM_TEST(ripper_move_data, every_blend_tree_of_the_game_reads) {
    Archive& a = archive();
    CHECK(a.library->trees.size() > 300);
    CHECK(a.library->unread <= 1);
    CHECK_EQ(a.library->unreadPackages, size_t(0));
    CHECK(a.library->packages.size() > 50);
    const auto raptor = a.library->packages.find(1749836);
    CHECK(raptor != a.library->packages.end());
    CHECK_NEAR(raptor->second->settings[param::kForwardTop].top, 600.0f, 0.5f);
    CHECK_EQ(raptor->second->always.size(), size_t(1));
    CHECK_EQ(raptor->second->variants.size(), size_t(4));
}

CM_TEST(ripper_move_data, the_nine_mounts_move_as_the_game_says) {
    // docs/research/gw2-movement-numbers.md, section 4; by the package's code name.
    struct Row {
        const char* package;
        float forward, back, walk, seconds, stopSeconds, stopWay, turnStanding, turnRunning, jump;
    };
    const Row rows[] = {{"L3J6E.lptuO", 600, 180, 120, 1.1f, 0.7f, 207, 200, 160, 110},
                        {"EbrNG.NXW1T", 575, 180, 126.5f, 0.97f, 0.7f, 190, 140, 250, 200},
                        {"6Hmw8.azsxy", 550, 200, 250, 0.8f, 1.2f, 332, 150, 210, 80},
                        {"+ILhx.3PxGi", 625, 140, 125, 1.2f, 0.7f, 224, 120, 160, 110},
                        {"nYWex.ojJEZ", 500, 130, 125, 0.8f, 0.75f, 187, 100, 170, 180},
                        {"Tgce8.3wXI6", 610.9f, 64.8f, 61.1f, 4.8f, 0.9f, 279, 149, 116, 80},
                        {"C3dJ5.faGGk", 687.5f, 130, 171.9f, 1.2f, 0.65f, 220, 100, 170, 90},
                        {"soUQE.X7UEf", 500, 130, 125, 0.8f, 0.75f, 187, 100, 170, 120},
                        {"tbPUM.jieLY", 400, 56, 28, 3.0f, 1.3f, 253, 60, 120, 0}};
    Archive& a = archive();
    std::vector<castlemist::world::MountNumbers> all;
    for (const Row& r : rows) {
        std::shared_ptr<const castlemist::world::MountPackage> p;
        for (const auto& [model, package] : a.library->packages)
            if (package->name == r.package) p = package;
        CHECK(p != nullptr);
        if (!p) continue;
        const castlemist::world::MountNumbers n = castlemist::world::mount_numbers(p);
        std::printf("    %s: %.1f back %.1f walk %.1f in %.2f s, stops in %.2f s %.0f in, turns %.0f to %.0f, jump %.0f\n", r.package,
                    n.forward, n.back, n.walk, n.seconds, n.stopSeconds, n.stopWay, n.turnStanding, n.turnRunning, n.jump);
        all.push_back(n);
    }
    CHECK_EQ(all.size(), std::size(rows));
    for (size_t i = 0; i < all.size(); ++i) {
        const Row& r = rows[i];
        const castlemist::world::MountNumbers& n = all[i];
        CHECK_NEAR(n.forward, r.forward, 0.1f);
        CHECK_NEAR(n.back, r.back, 0.1f);
        CHECK_NEAR(n.walk, r.walk, 0.1f);
        CHECK_NEAR(n.seconds, r.seconds, 0.06f);
        CHECK_NEAR(n.stopSeconds, r.stopSeconds, 0.06f);
        CHECK_NEAR(n.stopWay, r.stopWay, 2.0f);
        CHECK_NEAR(n.turnStanding, r.turnStanding, 1.0f);
        CHECK_NEAR(n.turnRunning, r.turnRunning, 1.0f);
        CHECK_NEAR(n.jump, r.jump, 1.0f);
    }
}

CM_TEST(ripper_move_data, each_mount_makes_its_own_move) {
    // docs/research/gw2-movement-numbers.md, "The moves": how high, how far and how fast on flat ground.
    namespace w = castlemist::world;
    const auto kit = archive().library->travel;
    CHECK(kit != nullptr);
    CHECK(kit->modifiers.size() > 300);
    for (int r = 1; r < w::kRides; ++r) CHECK(kit->has(static_cast<w::Ride>(r)));
    std::vector<float> ground;
    for (const float f : {-60000.f, -60000.f, 0.f, 60000.f, -60000.f, 0.f, 60000.f, 60000.f, 0.f, -60000.f, -60000.f, 0.f, 60000.f, 60000.f, 0.f, -60000.f, 60000.f, 0.f})
        ground.push_back(f);
    const w::CollisionIndex index = w::CollisionIndex::from_triangles({}, ground);
    struct Row {
        w::Ride ride;
        float runs;                       // seconds forward before the key
        bool w::TravelInput::*key;
        float holds, after;               // seconds
        bool forward;                     // the key for it stays down
        float high, far, fast;            // 0 = not looked at
    };
    using In = w::TravelInput;
    const Row rows[] = {{w::Ride::Raptor, 2, &In::jump, 1.2f, 1, true, 157, 1708, 1560},
                        {w::Ride::Springer, 0, &In::jump, 1, 3, false, 1151, 0, 0},
                        {w::Ride::Jackal, 0, &In::move, 0.08f, 1, false, 0, 0, 2500},
                        {w::Ride::Skimmer, 0, &In::jump, 2, 0.1f, false, 270, 0, 0},
                        {w::Ride::Griffon, 1, &In::jump, 1, 1, true, 474, 0, 750},
                        {w::Ride::Beetle, 5, &In::jump, 0.08f, 2, true, 0, 0, 1800},
                        {w::Ride::Warclaw, 1, &In::move, 0.08f, 1, true, 61, 766, 1448},
                        {w::Ride::Skyscale, 0, &In::jump, 7, 1, false, 1589, 0, 0},
                        {w::Ride::Turtle, 1, &In::jump, 4, 0.1f, true, 642, 0, 400}};
    for (const Row& r : rows) {
        w::Traveler t(&index, nullptr);
        t.equip(kit);
        const float at[3] = {0, 0, 0};
        CHECK(t.stand(at));
        CHECK(t.ride(r.ride));
        float high = 0, far = 0, fast = 0, left = 0;
        bool stood = true;
        w::TravelInput in;
        const auto go = [&](float seconds) {
            for (int i = 0, n = static_cast<int>(std::lround(seconds * 25)); i < n; ++i) {
                t.step(in, 0.04);
                const w::TravelNow now = t.now();
                high = std::max(high, -now.feet[2] - 1.6f);
                fast = std::max(fast, now.speed);
                if (stood && !now.grounded) left = now.feet[0];
                if (!stood && now.grounded) far = std::max(far, now.feet[0] - left);
                stood = now.grounded;
            }
        };
        in.foot.forward = r.runs > 0;
        go(r.runs);
        in.foot.forward = r.forward;
        in.*r.key = true;
        go(r.holds);
        in.*r.key = false;
        go(r.after);
        std::printf("    %s: %.0f high, %.0f far, %.0f fast\n", w::ride_name(r.ride), high, far, fast);
        if (r.high > 0) CHECK_NEAR(high, r.high, 0.02f * r.high);
        if (r.far > 0) CHECK_NEAR(far, r.far, 0.05f * r.far);
        if (r.fast > 0) CHECK_NEAR(fast, r.fast, 0.01f * r.fast);
    }
}

CM_TEST(ripper_move_data, a_mount_tilts_with_the_hill) {
    const MoveModel m = load(1749836);   // a raptor: at most 30 degrees up and down, 5 to a side while it runs
    MoveRunner r(m.setup);
    run(r, 1.0f);
    CHECK_NEAR(r.pitch(), 0.0f, 1e-3);
    r.input.slope = 20;
    float before = 0, half = 0;
    for (int i = 0; i < 200; ++i) {
        r.step(0.01f);
        CHECK(r.pitch() >= before - 1e-3f);   // it never swings past
        before = r.pitch();
        if (half == 0 && r.pitch() > 10) half = static_cast<float>(i) * 0.01f;
    }
    CHECK_NEAR(r.pitch(), 20.0f, 0.1f);
    CHECK(half > 0.2f && half < 0.35f);   // a spring of 30 needs 1.68 / sqrt(30) = 0.3 s for half the way
    CHECK_NEAR(r.roll(), 0.0f, 1e-3);
    // Across the hill its left side is down.
    r.input.left = true;
    run(r, 3.0f);
    CHECK_NEAR(r.pitch(), 0.0f, 0.5f);
    CHECK_NEAR(r.roll(), 5.0f, 0.1f);
    r.input.left = false;
    r.input.slope = 45;
    MoveRunner steep(m.setup);
    steep.input.slope = 45;
    run(steep, 3.0f);
    CHECK_NEAR(steep.pitch(), 35.0f, 0.1f);   // standing it follows a little more
}

CM_TEST(ripper_move_data, a_player_body_runs) {
    const MoveModel m = load(16010);
    CHECK_EQ(m.error, std::string());
    CHECK(m.player);
    CHECK_FALSE(m.mount);
    CHECK_EQ(m.clips->size(), m.setup.clips.size());
    MoveRunner r(m.setup);
    run(r, 0.5f);
    CHECK_EQ(r.status().state, std::string("Ground Idle"));
    r.input.forward = true;
    r.input.speed = 210;
    run(r, 2.0f);
    CHECK_EQ(r.status().state, std::string("Ground Run Forward"));
    CHECK_EQ(strongest(r), std::string("ugmrun    f"));
    CHECK(r.status().notes.empty());
}

CM_TEST(ripper_move_data, a_mount_runs_turns_and_brakes) {
    const MoveModel m = load(1749836);
    CHECK_EQ(m.error, std::string());
    CHECK(m.mount);
    CHECK_EQ(m.settings_of, 0u);
    MoveRunner r(m.setup);
    run(r, 1.0f);
    CHECK_EQ(r.status().state, std::string("Mount Ground Idle"));
    CHECK_FALSE(r.status().trees.empty());
    r.input.forward = true;
    run(r, 4.0f);
    CHECK_EQ(r.status().state, std::string("Mount Ground Moving"));
    CHECK_NEAR(r.status().speed, 600.0f, 1.0f);
    CHECK_NEAR(ordinary(r.layers()), 1.0f, 1e-3);
    r.input.turnLeft = true;
    run(r, 1.0f);
    bool leans = false;
    for (const MoveLayer& l : r.layers()) leans = leans || (l.additive && l.weight > 0.3f);
    CHECK(leans);
    // To the side it turns and runs that way, never an empty pose.
    r.input.turnLeft = r.input.forward = false;
    r.input.left = true;
    for (int i = 0; i < 180; ++i) {
        r.step(1.0f / 60.0f);
        CHECK_NEAR(ordinary(r.layers()), 1.0f, 1e-3);
    }
    CHECK_NEAR(r.yaw(), 90.0f, 0.5f);
    CHECK_NEAR(r.status().aside, 600.0f, 1.0f);
    CHECK_NEAR(r.status().ahead, 0.0f, 6.0f);
    CHECK_NEAR(r.params().value(param::kSide), 0.0f, 1e-3);
    // The fall is a name for a start and a loop.
    r.input.left = false;
    r.input.fall = 800;
    r.jump();
    run(r, 1.2f);
    CHECK_EQ(r.status().state, std::string("Mount Air Fall"));
    CHECK_EQ(strongest(r).substr(0, 7), std::string("ummfall"));
    run(r, 3.0f);
    r.input.forward = true;
    run(r, 2.0f);
    r.input.forward = false;
    r.step(1.0f / 60.0f);
    CHECK_EQ(r.status().state, std::string("Mount Ground Idle"));
    CHECK(r.status().changing);
    run(r, 4.0f);
    CHECK_NEAR(r.status().speed, 0.0f, 0.01f);
}

// What the clips of "Move" show and hide comes with them, clip by clip. In these two some clips hide a
// part that others show, so it comes or goes while they blend (119 models of the archive do that).
CM_TEST(ripper_move_data, the_clips_bring_what_they_show_and_hide) {
    for (const uint32_t file : {1750322u, 2245424u}) {
        const MoveModel m = load(file);
        CHECK_EQ(m.error, std::string());
        CHECK(m.clip_parts && m.clip_parts->size() == m.clips->size());
        size_t hiding = 0;
        for (const ex::ClipVisTracks& t : *m.clip_parts) hiding += !t.empty();
        std::printf("    %u: %zu of %zu clips hide something\n", file, hiding, m.clip_parts->size());
        CHECK(hiding > 0 && hiding < m.clip_parts->size());
    }
}

// Every way to travel over Queensdale with keys as they come: through no wall, through no ground, and never lost.
CM_TEST(ripper_move_data, no_move_goes_through_the_walls_or_the_ground_of_a_real_map) {
    namespace w = castlemist::world;
    Archive& a = archive();
    static_cast<void>(FIXTURE_ROW(a.dat, 192711, "mapc"));
    const w::WorldScene map = w::load_world(a.dat, 192711, *castlemist::tpl::get());
    const w::CollisionIndex index = w::CollisionIndex::build(map, true);
    w::WaterBody water;
    water.set(map.water);
    const float up[3] = {0, 0, -1};
    const auto roof = [&](const float feet[3]) {
        const float knees[3] = {feet[0], feet[1], feet[2] - 10};
        return index.raycast(knees, up, 100000.0f, w::kHitTerrain).has_value();
    };
    for (int r = 0; r < w::kRides; ++r) {
        const auto ride = static_cast<w::Ride>(r);
        int runs = 0, lost = 0, through = 0, under = 0;
        float fastest = 0;
        for (int place = 0; place < 36; ++place) {
            const float from[3] = {map.bounds[0] + (map.bounds[2] - map.bounds[0]) * static_cast<float>(place % 6 + 1) / 7.0f,
                                   map.bounds[1] + (map.bounds[3] - map.bounds[1]) * static_cast<float>(place / 6 + 1) / 7.0f, 0};
            w::Traveler t(&index, &water);
            t.equip(a.library->travel);
            t.border(map.bounds, map.bounds + 2);
            if (!t.stand(from) || !t.ride(ride)) continue;   // the skiff: only where it is wet
            ++runs;
            std::mt19937 dice(static_cast<unsigned>(place));
            const auto one_in = [&](unsigned n) { return dice() % n == 0; };
            w::TravelInput in;
            float way = static_cast<float>(place), last[3], feet[3];
            t.walker().feet(last);
            bool below = roof(last);
            for (int picture = 0, left = 0; picture < 900; ++picture) {
                if (left-- <= 0) {
                    left = 10 + static_cast<int>(dice() % 70);
                    in.foot.forward = !one_in(5);
                    in.foot.back = one_in(10);
                    in.foot.left = one_in(5);
                    in.foot.right = one_in(5);
                    in.jump = one_in(2);
                    in.down = one_in(4);
                    in.move = one_in(3);
                    in.pitch = static_cast<float>(dice() % 100) - 60.0f;
                    way += (static_cast<float>(dice() % 100) - 50.0f) * 0.02f;
                    in.foot.look[0] = std::cos(way);
                    in.foot.look[1] = std::sin(way);
                }
                const w::WalkResult result = t.step(in, 1.0 / 60);
                t.walker().feet(feet);
                fastest = std::max(fastest, t.now().speed);
                lost += result.recovered || result.gaveUp;
                const float middle[3] = {last[0], last[1], last[2] - 36};
                float to[3] = {feet[0] - last[0], feet[1] - last[1], feet[2] - last[2]};
                const float length = std::sqrt(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
                if (length > 1e-3f && !result.recovered) {
                    for (float& f : to) f /= length;
                    through += index.raycast(middle, to, length, w::kHitAll).has_value();
                }
                if (!below && roof(feet)) below = true, ++under;
                std::copy(feet, feet + 3, last);
            }
        }
        std::printf("    %-14s %2d places, up to %.0f in/s: %d times lost, %d through a wall, %d under the ground\n", w::ride_name(ride), runs, fastest, lost,
                    through, under);
        CHECK(runs > 30 || ride == w::Ride::Skiff);
        CHECK_EQ(lost + through + under, 0);
    }
}
