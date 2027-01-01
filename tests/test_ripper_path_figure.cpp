/// @file
/// @brief What a creature on a path plays (castlemist/ripper/path_figure.h): the states on made-up machines, the
///        clips of a model without one, and with the archive a wolf that walks, runs, turns and falls.

#include "gw2_fixture.h"

#include "castlemist/extract/character_sound.h"
#include "castlemist/ripper/path_figure.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

using namespace castlemist::ripper;
namespace cm = castlemist::model;
namespace ex = castlemist::extract;
namespace gw2 = castlemist::test::gw2;
namespace w = castlemist::world;

namespace {

uint64_t token(const std::string& name) { return cm::tokenizeBoneName(name.c_str()); }

cm::AnimMachine machine(const std::vector<std::string>& states) {
    cm::AnimMachine m;
    for (const std::string& name : states) {
        cm::AnimMachineState s;
        s.name = name;
        m.states.push_back(s);
    }
    return m;
}

w::PathNow now(w::PathDoing doing, float speed = 0, float turn = 0) {
    w::PathNow n;
    n.doing = doing, n.speed = speed, n.turn = turn;
    n.grounded = doing != w::PathDoing::Falls;
    return n;
}

std::string plays(const MoveRunner& r) {
    if (r.layers().empty()) return "";
    const auto most = std::ranges::max_element(r.layers(), {}, [](const MoveLayer& l) { return l.additive ? 0.0f : l.weight; });
    std::string out;
    for (const char c : r.setup().clips[static_cast<size_t>(most->clip)].name)
        if (c != ' ') out += c;
    return out;
}

}  // namespace

CM_TEST(ripper_path_figure, a_creature_gets_the_state_of_what_it_does) {
    const cm::AnimMachine full = machine({"Ground Idle", "Ground Turn Left", "Ground Turn Right", "Ground Walk Forward", "Ground Run Forward", "Air Fall", "Air Fall Forward"});
    const cm::AnimMachine poor = machine({"Ground Idle", "Ground Walk Forward"});
    const GaitLimits gaits = creature_gaits(80, 240);
    using D = w::PathDoing;
    CHECK_EQ(path_state(full, gaits, now(D::Stands)), std::string("Ground Idle"));
    CHECK_EQ(path_state(full, gaits, now(D::Turns, 0, 200)), std::string("Ground Turn Left"));
    CHECK_EQ(path_state(full, gaits, now(D::Turns, 0, -200)), std::string("Ground Turn Right"));
    CHECK_EQ(path_state(poor, gaits, now(D::Turns, 0, -200)), std::string("Ground Idle"));
    CHECK_EQ(path_state(full, gaits, now(D::Goes, 80)), std::string("Ground Walk Forward"));
    CHECK(path_state(full, gaits, now(D::Goes, 240)) != "Ground Walk Forward");
    CHECK_EQ(path_state(full, gaits, now(D::Falls, 80)), std::string("Air Fall Forward"));
    CHECK_EQ(path_state(full, gaits, now(D::Falls)), std::string("Air Fall"));
    CHECK_EQ(path_state(poor, gaits, now(D::Falls, 80)), std::string("Ground Walk Forward"));
    CHECK_EQ(path_state(full, gaits, now(D::Swims, 80)), std::string("Water Surface Swim Forward"));
    CHECK_EQ(path_state(full, gaits, now(D::Floats)), std::string("Water Surface Idle"));
}

CM_TEST(ripper_path_figure, clips_are_found_by_name) {
    const NamedMoves usual = named_moves({token("dgmwalk   f"), token("ugmrun    f"), token("ugmwalk   f"), token("ugmidle"), token("ugmwalk   b")});
    CHECK_EQ(usual.stand, 3);
    CHECK_EQ(usual.walk, 2);
    CHECK_EQ(usual.run, 1);
    const NamedMoves plain = named_moves({token("attack"), token("idle"), token("walk")});
    CHECK_EQ(plain.stand, 1);
    CHECK_EQ(plain.walk, 2);
    CHECK_EQ(plain.run, -1);
    CHECK(!named_moves({token("open"), token("close")}).goes());
}

CM_TEST(ripper_path_figure, a_model_without_a_machine_walks_with_its_own_clips) {
    ModelPreview m;
    for (const char* n : {"idle", "walk"}) {
        castlemist::granny::Anim a;
        a.name = n;
        a.duration = 1;
        m.animClips.push_back(a);
        m.animClipTokens.push_back(token(n));
    }
    const MoveModel own = named_move_model(m);
    CHECK_EQ(own.error, std::string());
    CHECK(can_go(own.setup));
    CHECK(!can_go({}));
    PathFigure f(own.setup, {});
    const auto go = [&](const w::PathNow& n) { for (int i = 0; i < 40; ++i) f.step(n, {}, 1 / 60.0f); };
    go(now(w::PathDoing::Stands));
    CHECK_EQ(plays(f.runner()), std::string("idle"));
    go(now(w::PathDoing::Goes, 80));
    CHECK_EQ(plays(f.runner()), std::string("walk"));
    go(now(w::PathDoing::Goes, 240));
    CHECK_EQ(plays(f.runner()), std::string("walk"));
    CHECK(!named_move_model({}).error.empty());
    PathFigure none(MoveSetup{}, {});
    none.step(now(w::PathDoing::Goes, 80), {}, 0.1f);
    CHECK(none.runner().layers().empty());
}

CM_TEST(ripper_path_figure, the_body_tilts_with_the_ground_when_the_model_says_so) {
    ex::RigProps tilt;
    tilt.tilts = true, tilt.tilt_ahead = 20, tilt.tilt_back = 15, tilt.tilt_side = 10;
    const auto figure = [&](const ex::RigProps& rig, float heading) {
        MoveSetup s;
        s.machine = std::make_shared<const cm::AnimMachine>(machine({"Ground Idle"}));
        PathFigure f(s, rig);
        w::PathNow n = now(w::PathDoing::Stands);
        // The ground climbs 30 degrees to the east.
        n.normal[0] = -0.5f, n.normal[2] = -0.866f;
        n.heading = heading;
        for (int i = 0; i < 60; ++i) f.step(n, {}, 1 / 60.0f);
        return std::pair{f.pitch(), f.roll()};
    };
    CHECK_NEAR(figure(tilt, 0).first, 15, 0.1f);       // up: nose up, as far as it may
    CHECK_NEAR(figure(tilt, 180).first, -20, 0.1f);
    CHECK_NEAR(figure(tilt, 90).first, 0, 0.1f);
    CHECK_NEAR(figure(tilt, 90).second, 10, 0.1f);     // the ground falls to its left
    CHECK_NEAR(figure(tilt, 270).second, -10, 0.1f);
    CHECK_NEAR(figure({}, 0).first, 0, 0.1f);
}

CM_TEST(ripper_path_figure, a_wolf_walks_runs_turns_and_falls) {
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !*path || !gw2::ensure_template()) SKIP_NO_DATA("no Gw2.dat or template (GW2_TEST_DAT, GW2_TEST_TEMPLATE)");
    Gw2Dat dat;
    load_dat_file(dat, path);
    const nlohmann::json& tpl = *castlemist::tpl::get();
    const auto read = ex::anim_file_reader(dat);
    const ex::AnimGraphView graph = ex::read_anim_graph(read(184788), tpl);
    if (!graph.ok) SKIP_NO_DATA("the archive has no animation graph");
    std::shared_ptr<const MoveLibrary> library;
    MoveModel m = load_move_model(24958, graph, [&] { return library ? library : library = read_move_library(read); }, tpl, read, {}, 0, w::Ride::Foot);
    CHECK_EQ(m.error, std::string());
    CHECK(can_go(m.setup));
    CHECK(find_state(*m.setup.machine, "Air Fall") && find_state(*m.setup.machine, "Ground Turn Left"));
    m.setup.gaits = creature_gaits(w::kCreatureWalk, w::kCreatureRun);

    // Ground at 0, then a cliff of 300.
    std::vector<float> t;
    const auto floor = [&](float x0, float x1, float up) {
        for (const auto& p : {std::pair{x0, -900.0f}, {x1, -900.0f}, {x1, 900.0f}, {x0, -900.0f}, {x1, 900.0f}, {x0, 900.0f}}) t.insert(t.end(), {p.first, p.second, -up});
    };
    floor(-900, 500, 0);
    floor(500, 1800, -300);
    const auto idx = w::CollisionIndex::from_triangles({}, t);
    std::map<std::string, std::map<std::string, float>> seen;
    float empty = 0;
    for (const float speed : {w::kCreatureWalk, w::kCreatureRun}) {
        w::PathFollower follower(&idx);
        w::PathRules rules;
        rules.speed = speed;
        follower.set({{0, 0, 0}, {300, 300, 0}, {-300, 300, 0}, {900, 0, 300}}, rules);
        PathFigure f(m.setup, {});
        bool landed = false;
        for (int i = 0; i < 60 * 60; ++i) {
            if (i == 60 * 45) follower.set({{0, 0, 0}, {200, 0, 0}}, rules);   // there and back: it turns where it stands
            const w::PathStep came = follower.step(1 / 60.0);
            f.step(follower.now(), came, 1 / 60.0f);
            landed |= came.landed;
            float all = 0;
            for (const MoveLayer& l : f.runner().layers()) all += l.additive ? 0 : l.weight;
            if (std::fabs(all - 1) > 0.01f) empty += 1 / 60.0f;
            seen[f.runner().status().state][plays(f.runner())] += 1 / 60.0f;
        }
        CHECK(landed);
    }
    for (const auto& [state, clips] : seen)
        for (const auto& [clip, s] : clips) std::printf("  %-28s %-14s %5.1f s\n", state.c_str(), clip.c_str(), s);
    CHECK_NEAR(empty, 0, 0.1f);
    CHECK(seen.contains("Ground Idle"));
    CHECK(seen.contains("Ground Walk Forward"));
    CHECK(seen.contains("Ground Turn Left") || seen.contains("Ground Turn Right"));
    CHECK(seen.contains("Ground Sprint Forward"));
    CHECK(seen.contains("Air Fall Forward") || seen.contains("Air Fall"));
    CHECK(seen["Ground Walk Forward"]["ugmwalkf"] > 10);
    CHECK(seen["Ground Sprint Forward"]["ugmrunf"] > 10);
}
