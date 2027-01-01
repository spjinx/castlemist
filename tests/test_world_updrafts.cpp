/// @file
/// @brief Updrafts (castlemist/world/updrafts.h): which columns of a made-up map are some, the wind
///        in them, and a glider that is carried up.

#include "test_framework.h"

#include "castlemist/world/travel.h"
#include "castlemist/world/updrafts.h"
#include "castlemist/world/world_scene.h"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace castlemist::world;

namespace {

constexpr uint32_t kThinTall = 1195779, kTwin = 2859863;   // 152 wide, 1453 up, 526 down

void place(WorldScene& s, uint32_t file, float x, float y, float up, float scale, float lean = 0) {
    PropModel m;
    m.fileId = file;
    s.models.push_back(m);
    PropInstance p;
    p.model = static_cast<uint32_t>(s.models.size() - 1);
    const float c = std::cos(lean) * scale, n = std::sin(lean) * scale;
    const float world[16] = {c, 0, -n, 0, 0, scale, 0, 0, n, 0, c, 0, x, y, -up, 1};
    std::copy(world, world + 16, p.world);
    s.props.push_back(p);
}

struct Glider {
    CollisionIndex index;
    Traveler t;
    TravelInput in;

    explicit Glider(std::vector<Updraft> all) : index(CollisionIndex::from_triangles({}, ground())), t(&index, nullptr) { t.updrafts(std::move(all)); }
    static std::vector<float> ground() {
        const float r = 40000;
        return {-r, -r, 0, r, -r, 0, r, r, 0, -r, -r, 0, r, r, 0, -r, r, 0};
    }
    void open(float x, float y, float up) {
        const float at[3] = {x, y, -up};
        t.hang(at);
        in.jump = true;
        go(0.04f);
        in.jump = false;
        CHECK(t.now().doing == Doing::Gliding);
    }
    void go(float seconds) {
        for (int i = 0, n = static_cast<int>(std::lround(seconds * 25)); i < n; ++i) t.step(in, 0.04);
    }
    float up() const { return -t.now().feet[2]; }
};

Updraft column(float x, float y, float low, float high, float radius) {
    Updraft u;
    u.from[0] = u.to[0] = x;
    u.from[1] = u.to[1] = y;
    u.from[2] = -low;
    u.to[2] = -high;
    u.radius = radius;
    return u;
}

} // namespace

CM_TEST(world_updrafts, the_columns_of_a_map_are_found) {
    WorldScene s;
    place(s, 4711, 0, 0, 0, 1);                       // some other prop
    place(s, kThinTall, 100, 200, 1000, 2);
    place(s, kTwin, 5000, 0, 0, 1);
    place(s, kThinTall, 0, 0, 0, 1, 1.0f);            // leans far
    place(s, kThinTall, 0, 0, 0, 1, 3.14159f);        // on its head
    place(s, kThinTall, 0, 0, 0, 0);                  // nothing left of it
    CHECK(is_updraft_model(kThinTall));
    CHECK(is_updraft_model(kTwin));
    CHECK(!is_updraft_model(4711));
    CHECK(!is_updraft_model(0));
    const std::vector<Updraft> all = updrafts_of(s);
    CHECK(all.size() == 2);
    if (all.size() != 2) return;
    CHECK(all[0].prop == 1);
    CHECK(all[1].prop == 2);
    CHECK_NEAR(all[0].radius, 304.0f, 0.01f);
    CHECK_NEAR(all[0].from[0], 100.0f, 0.01f);
    CHECK_NEAR(all[0].from[2], -1000.0f + 1052.0f, 0.01f);
    CHECK_NEAR(all[0].to[2], -1000.0f - 2906.0f, 0.01f);
}

CM_TEST(world_updrafts, the_wind_blows_up_and_pulls_in_near_the_rim) {
    const std::vector<Updraft> one = {column(0, 0, 0, 1000, 200)};
    const auto at = [&one](float x, float up) {
        const float p[3] = {x, 0, -up};
        return wind_at(one, p);
    };
    CHECK(at(0, 500).inside);
    CHECK_NEAR(at(0, 500).push[2], -updraft::kPush, 0.01f);
    CHECK_NEAR(at(100, 500).push[0], 0.0f, 0.01f);
    CHECK_NEAR(at(150, 500).push[0], -0.5f * updraft::kPull, 0.01f);
    CHECK_NEAR(at(-200, 500).push[0], updraft::kPull, 0.01f);
    CHECK(!at(201, 500).inside);
    CHECK(!at(0, 1201).inside);
    CHECK(!at(0, -201).inside);
    // Two in one place blow twice as hard.
    const float p[3] = {0, 0, -500};
    CHECK_NEAR(wind_at({one[0], one[0]}, p).push[2], -2 * updraft::kPush, 0.01f);
}

CM_TEST(world_updrafts, the_wind_makes_nobody_too_fast) {
    GliderWind w;
    w.set({column(0, 0, 0, 100000, 200)});
    const float at[3] = {0, 0, -5000};
    float v[3] = {0, 0, 0};
    for (int i = 0; i < 50; ++i) CHECK(w.blow(at, v));
    CHECK_NEAR(v[2], updraft::kTop, 0.1f);
    v[2] = 900;                                       // who comes in faster stays as fast
    w.blow(at, v);
    CHECK_NEAR(v[2], 900.0f, 0.1f);
    const float out[3] = {900, 0, -5000};
    v[2] = -110;
    CHECK(!w.blow(out, v));
    CHECK_NEAR(v[2], -110.0f, 0.001f);
}

CM_TEST(world_updrafts, a_glider_goes_up_in_one_and_down_beside_it) {
    Glider in({column(0, 0, 0, 3000, 600)}), beside({column(0, 3000, 0, 3000, 600)}), none({});
    for (Glider* g : {&in, &beside, &none}) {
        g->in.foot.back = true;                       // slow, so it stays in
        g->open(-300, 0, 1000);
        g->go(3);
    }
    CHECK(in.up() > 1000 + 2 * 250);
    CHECK(beside.up() < 1000);
    CHECK(beside.up() == none.up());
    CHECK(in.t.now().doing == Doing::Gliding);
    // It comes out on the other side and sinks again.
    in.go(20);
    CHECK_NEAR(in.t.now().up, -110.0f, 1.0f);
    CHECK_NEAR(in.t.now().speed, 80.0f, 2.0f);
}

CM_TEST(world_updrafts, on_foot_there_is_no_wind) {
    Glider g({column(0, 0, -100, 3000, 600)});
    const float at[3] = {0, 0, 0};
    CHECK(g.t.stand(at));
    g.go(1);
    CHECK(g.t.now().grounded);
}
