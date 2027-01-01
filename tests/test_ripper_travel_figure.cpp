/// @file
/// @brief What a body and the mounts play on a map (castlemist/ripper/travel_figure.h): the states on
///        made-up machines, and with the archive each move of each way to travel with its clip.

#include "gw2_fixture.h"

#include "castlemist/extract/character_sound.h"
#include "castlemist/format/collectibles.h"
#include "castlemist/format/cntc_pack.h"
#include "castlemist/ripper/move_data.h"
#include "castlemist/ripper/riders.h"
#include "castlemist/ripper/travel_figure.h"
#include "castlemist/world/water_body.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace castlemist::ripper;
namespace cm = castlemist::model;
namespace ex = castlemist::extract;
namespace gw2 = castlemist::test::gw2;
namespace w = castlemist::world;

namespace {

uint64_t token(const std::string& name) { return cm::tokenizeBoneName(name.c_str()) & 0x0FFFFFFFFFFFFFFFull; }

cm::AnimMachineState state(const std::string& name, const std::string& clip, float yaw = 0, float lean = 0) {
    cm::AnimMachineState s;
    s.name = name;
    if (yaw != 0 || lean != 0) {
        cm::AnimMachineAction t;
        t.kind = cm::AnimMachineAction::SetRotation;
        const float y = yaw * 0.00872665f, l = lean * 0.00872665f;
        t.rotation[0] = std::cos(y) * std::sin(l), t.rotation[1] = std::sin(y) * std::sin(l);
        t.rotation[2] = std::sin(y) * std::cos(l), t.rotation[3] = std::cos(y) * std::cos(l);
        s.actions.push_back(t);
    }
    cm::AnimMachineAction a;
    a.kind = cm::AnimMachineAction::PlayAnimation;
    a.sequence = token(clip);
    a.blendInTime = 0.2f;
    a.blendOutTime = -1;
    s.actions.push_back(a);
    return s;
}

MoveSetup body() {
    cm::AnimMachine m;
    m.states = {state("Ground Idle", "ugmidle"),         state("Ground Run Forward", "ugmrun    f"), state("Ground Walk Backward", "ugmwalk   b"),
                state("Ground Run Left", "ugmrun    l"), state("Air Jump", "uamjump"),               state("Air Fall", "uamfall"),
                state("Air Glide", "uamglide"),          state("Air Glide Forward", "uamglide  f"),  state("Water Idle", "wwmidle"),
                state("Water Swim Forward", "wwmswim   f"), state("Water Swim Up Forward", "wwmswim   f", 0, 22.5f),
                state("Water Surface Idle", "wwmidle"),  state("Water Surface Swim Forward", "uwmswim"),
                state("Water Surface Swim Left", "uwmswim", 90)};
    cm::AnimMachineTransition land;
    land.name = "Land";
    land.targetStateName = "Ground Idle";
    land.actions = state("", "uamland    s").actions;
    land.actions[0].flags = 0x10;
    m.states[5].transitions = {land};
    MoveSetup s;
    s.machine = std::make_shared<const cm::AnimMachine>(m);
    for (const char* n : {"ugmidle", "ugmrun    f", "ugmwalk   b", "ugmrun    l", "uamjump", "uamfall", "uamglide", "uamglide  f", "wwmidle", "wwmswim   f",
                          "uwmswim", "uamland    s"}) {
        MoveClip c;
        c.token = token(n);
        c.name = n;
        c.duration = 0.8f;
        s.clips.push_back(c);
    }
    return s;
}

std::string plays(const MoveRunner& r) {
    if (r.layers().empty()) return "";
    const auto most = std::ranges::max_element(r.layers(), {}, [](const MoveLayer& l) { return l.additive ? 0.0f : l.weight; });
    std::string s = r.setup().clips[static_cast<size_t>(most->clip)].name, out;
    for (const char c : s)
        if (c != ' ' || (!out.empty() && out.back() != ' ')) out += c;
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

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

w::WaterBody sea_at(float up) {
    w::WaterBody b;
    w::Water s;
    s.hasHavkSurfaceZ = true;
    s.havkFlags = 1;
    s.havkSurfaceZ = -up;
    b.set(s);
    return b;
}

w::CollisionIndex flat(float up, float wall = 0) {
    std::vector<float> t;
    constexpr float kFloor[6][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}}, kWall[6][2] = {{-1, 0}, {1, 0}, {1, 1}, {-1, 0}, {1, 1}, {-1, 1}};
    for (const auto& p : kFloor)
        t.insert(t.end(), {p[0] * 60000, p[1] * 60000, -up});
    std::vector<float> walls;
    if (wall > 0)
        for (const auto& p : kWall)
            walls.insert(walls.end(), {wall, p[0] * 60000, -up - p[1] * 20000});
    return w::CollisionIndex::from_triangles(walls, t);
}

}  // namespace

CM_TEST(ripper_travel_figure, a_walker_gets_the_state_of_what_it_does) {
    const MoveSetup s = body();
    const auto of = [&](w::Doing doing, float speed, float up, w::MountPlace place, MoveDir way, bool moving) {
        w::TravelNow n;
        n.doing = doing, n.speed = speed, n.up = up, n.place = place;
        return travel_state(*s.machine, s.gaits, n, way, moving);
    };
    using D = w::Doing;
    using P = w::MountPlace;
    CHECK_EQ(of(D::Standing, 0, 0, P::Ground, MoveDir::Forward, false), std::string("Ground Idle"));
    CHECK_EQ(of(D::Moving, 210, 0, P::Ground, MoveDir::Left, true), std::string("Ground Run Left"));
    CHECK_EQ(of(D::Moving, 130, 0, P::Ground, MoveDir::Back, true), std::string("Ground Walk Backward"));
    CHECK_EQ(of(D::Jumping, 0, 300, P::Jumping, MoveDir::Forward, false), std::string("Air Jump"));
    CHECK_EQ(of(D::Falling, 200, -300, P::Falling, MoveDir::Forward, true), std::string("Air Fall Forward"));
    CHECK_EQ(of(D::Gliding, 300, -60, P::Falling, MoveDir::Forward, false), std::string("Air Glide"));
    CHECK_EQ(of(D::Gliding, 300, -60, P::Falling, MoveDir::Right, true), std::string("Air Glide Right"));
    CHECK_EQ(of(D::Swimming, 0, 0, P::OnWater, MoveDir::Forward, false), std::string("Water Surface Idle"));
    CHECK_EQ(of(D::Swimming, 180, 0, P::OnWater, MoveDir::Forward, true), std::string("Water Surface Swim Forward"));
    CHECK_EQ(of(D::Swimming, 150, 20, P::UnderWater, MoveDir::Forward, true), std::string("Water Swim Forward"));
    CHECK_EQ(of(D::Swimming, 100, 130, P::UnderWater, MoveDir::Forward, true), std::string("Water Swim Up Forward"));
    CHECK_EQ(of(D::Swimming, 2, -90, P::UnderWater, MoveDir::Forward, false), std::string("Water Swim Down"));
}

CM_TEST(ripper_travel_figure, it_looks_where_it_goes_and_stands_as_it_stopped) {
    TravelFigure f(body());
    w::TravelNow n;
    w::TravelInput in;
    n.grounded = true;
    in.foot.look[0] = 1, in.foot.look[1] = 0;
    const auto go = [&](float s) { for (float t = 0; t < s; t += 1 / 60.0f) f.step(n, in, nullptr, 0, 1 / 60.0f); };
    go(0.5f);
    CHECK_NEAR(f.facing(), 0, 0.1f);
    // Looking round it while it stands turns nothing.
    in.foot.look[0] = 0, in.foot.look[1] = 1;
    go(1);
    CHECK_NEAR(f.facing(), 0, 0.1f);
    in.foot.left = true;
    n.doing = w::Doing::Moving, n.speed = 200, n.heading = 180;
    go(1);
    CHECK_NEAR(f.facing(), 90, 0.5f);
    CHECK_EQ(plays(f.runner()), std::string("ugmrun l"));
    // In the water a stroke to the side turns the whole figure that way.
    n.doing = w::Doing::Swimming, n.place = w::MountPlace::OnWater;
    go(1);
    CHECK_EQ(plays(f.runner()), std::string("uwmswim"));
    CHECK_NEAR(f.runner().yaw(), 90, 0.5f);
    in.foot.left = false, in.foot.forward = true;
    n.place = w::MountPlace::UnderWater, n.up = 170;
    go(1);
    CHECK_NEAR(f.pitch(), 22.5f, 0.5f);
}

CM_TEST(ripper_travel_figure, a_fall_ends_with_the_landing_and_a_step_down_does_not) {
    TravelFigure f(body());
    w::TravelNow n;
    const w::TravelInput in;
    n.grounded = true;
    const auto go = [&] { f.step(n, in, nullptr, 0, 1 / 60.0f); };
    for (int i = 0; i < 30; ++i) go();
    const auto drop = [&](float depth) {
        n.grounded = false, n.doing = w::Doing::Falling, n.place = w::MountPlace::Falling;
        for (int i = 0; i < 40; ++i) n.feet[2] += depth / 40, go();
        n.grounded = true, n.doing = w::Doing::Standing, n.place = w::MountPlace::Ground;
        go();
        const std::string change = f.runner().status().transitionName;
        for (int i = 0; i < 120; ++i) go();
        return change;
    };
    CHECK_EQ(drop(200), std::string("Land"));
    CHECK_EQ(drop(20), std::string());
}

// Any skin can be picked for the walk on a map: the mount in it stands, runs and jumps with clips of its own, and has a seat.
CM_TEST(ripper_travel_figure, a_mount_moves_in_each_of_its_skins) {
    Archive& a = archive();
    const auto read = ex::anim_file_reader(a.dat);
    const auto all = castlemist::collect::load_collectibles([&](uint32_t file) -> std::vector<uint8_t> {
        const uint32_t base = get_by_base_id(a.dat, file);
        if (!base || base > a.dat.mft_data_list.size()) return {};
        const MftData& e = a.dat.mft_data_list[base - 1];
        return castlemist::cntc::decompress_cntc(read_entry_bytes(a.dat.file_info.file_path, e), e.compression_flag != 0);
    });
    const auto riders = read_rider_library(read);
    constexpr w::Ride kRides[] = {w::Ride::Raptor, w::Ride::Springer, w::Ride::Skimmer, w::Ride::Jackal, w::Ride::Griffon,
                                  w::Ride::Beetle, w::Ride::Skyscale, w::Ride::Warclaw, w::Ride::Turtle, w::Ride::Skiff};
    const w::CollisionIndex land = flat(0);
    std::map<w::Ride, int> had;
    std::map<w::Ride, std::array<int, 4>> count;   // skins, that move, with a seat of their own, that miss a clip
    for (const auto& c : all.list) {
        if (c.kind != castlemist::collect::Kind::Mount || c.group >= std::size(kRides) || c.models.empty()) continue;
        const w::Ride ride = kRides[c.group];
        if (had[ride]++ % 12) continue;   // all 556 were tried once: that takes minutes
        auto& n = count[ride];
        ++n[0];
        const MoveModel m = load_move_model(c.models.front(), a.graph, [&a] { return a.library; }, *a.tpl, read, {}, 0, ride);
        n[2] += riders && riders->of(c.models.front());
        if (!m.error.empty()) {
            std::printf("    %s skin %u, model %u: %s\n", w::ride_name(ride), c.id, c.models.front(), m.error.c_str());
            continue;
        }
        ++n[1];
        w::Traveler t(&land, nullptr);
        t.equip(a.library->travel);
        float at[3] = {0, 0, 0}, empty = 0;
        t.stand(at);
        if (!t.ride(ride)) continue;   // the skiff, on land
        TravelFigure f(m.setup);
        w::TravelInput in;
        for (int i = 0; i < 180; ++i) {
            in.foot.forward = i > 40, in.jump = i > 120;
            t.step(in, 1 / 60.0);
            f.step(t.now(), in, t.mover(), t.slope(), 1 / 60.0f);
            float full = 0;
            for (const MoveLayer& l : f.runner().layers()) full += l.additive ? 0 : l.weight;
            if (std::fabs(full - 1) > 0.01f) empty += 1 / 60.0f;
        }
        n[3] += empty > 0.1f;
    }
    for (const auto& [ride, n] : count) {
        std::printf("    %s: %d skins, %d move, %d in the list of seats, %d miss a clip\n", w::ride_name(ride), n[0], n[1], n[2], n[3]);
        CHECK_EQ(n[1], n[0]);
        CHECK_EQ(n[2], n[0]);
        CHECK_EQ(n[3], 0);
    }
    CHECK(!count.empty());
}

// Every move of every way to travel, with the keys that make it, on flat ground, at a wall and in the sea. What each
// plays is the table in docs/research/gw2-engine-cameras.md.
CM_TEST(ripper_travel_figure, each_move_of_each_mount_has_a_clip) {
    Archive& a = archive();
    const auto kit = a.library->travel;
    const w::CollisionIndex land = flat(0, 6000), deep = flat(-3000);
    const w::WaterBody sea = sea_at(0);
    const uint32_t models[w::kRides] = {ex::character_body("human", "male")->model, 1749836, 1750673, 1750290, 1768278, 1818803, 1996517, 2109104, 2135476, 2563852, 2577407};
    std::map<w::Ride, std::map<w::Doing, std::map<std::string, float>>> seen;
    for (int r = 0; r < w::kRides; ++r) {
        const auto ride = static_cast<w::Ride>(r);
        const MoveModel m = load_move_model(models[r], a.graph, [&a] { return a.library; }, *a.tpl, ex::anim_file_reader(a.dat), {}, 0, ride);
        CHECK_EQ(m.error, std::string());
        if (!m.error.empty()) continue;
        for (const bool wet : {false, true}) {
            if (ride == w::Ride::Skiff && !wet) continue;
            w::Traveler t(wet ? &deep : &land, wet ? &sea : nullptr);
            t.equip(kit);
            float at[3] = {0, 0, 0};
            if (wet) t.hang(at);
            else CHECK(t.stand(at));
            w::TravelInput in;
            for (int i = 0; i < 60; ++i) t.step(in, 1 / 60.0);
            if (!t.ride(ride)) continue;
            TravelFigure f(m.setup);
            float empty = 0;
            // The keys one after the other, each a while: f forward, b back, l left, j jump, d down, m the second move, - none.
            for (const char* keys : {"f", "-", "b", "l", "f", "fj", "f", "fj", "fjf", "fd", "-", "j", "-", "jj", "d", "f", "fm", "f", "fld", "f", "m", "j", "f", "fj", "f", "j", "fj", "f", "f", "f"}) {
                const std::string k = keys;
                in.foot.forward = k.find('f') != std::string::npos, in.foot.back = k.find('b') != std::string::npos;
                in.foot.left = k.find('l') != std::string::npos;
                in.jump = k.find('j') != std::string::npos, in.down = k.find('d') != std::string::npos, in.move = k.find('m') != std::string::npos;
                in.pitch = in.down ? -30.0f : 0.0f;
                for (int i = 0; i < 90; ++i) {
                    if (i == 70) in.jump = false;
                    t.step(in, 1 / 60.0);
                    const w::TravelNow n = t.now();
                    if (n.ride != ride) break;
                    f.step(n, in, t.mover(), t.slope(), 1 / 60.0f);
                    float all = 0;
                    for (const MoveLayer& l : f.runner().layers()) all += l.additive ? 0 : l.weight;
                    if (std::fabs(all - 1) > 0.01f) empty += 1 / 60.0f;
                    seen[ride][n.doing][(f.runner().status().state + ": " + plays(f.runner()))] += 1 / 60.0f;
                }
            }
            CHECK(empty < 0.1f);
        }
    }
    for (const auto& [ride, moves] : seen)
        for (const auto& [doing, clips] : moves) {
            std::vector<std::pair<float, std::string>> list;
            for (const auto& [name, seconds] : clips) list.push_back({seconds, name});
            std::sort(list.rbegin(), list.rend());
            std::string line;
            for (size_t i = 0; i < std::min<size_t>(list.size(), doing == w::Doing::Swimming ? 14 : 6); ++i) line += (i ? " | " : "") + list[i].second;
            std::printf("    %s %s: %s\n", w::ride_name(ride), w::doing_name(doing), line.c_str());
        }
    for (int r = 0; r < w::kRides; ++r) CHECK(!seen[static_cast<w::Ride>(r)].empty());
    // The step of its tree that waits for "it moves over water" hears of it: with that clip comes its wake.
    CHECK(std::ranges::any_of(seen[w::Ride::Skiff], [](const auto& of) {
        return std::ranges::any_of(of.second, [](const auto& clip) { return clip.first.find("ummrun") != std::string::npos; });
    }));
}
