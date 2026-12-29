/// @file
/// @brief The props' particles in the Map window (src/render/world_fx.h): which placements show theirs,
///        where their sprites go, what a prepared model holds, and that Effects off draws nothing.
///
/// The last test needs GW2_TEST_DAT and GW2_TEST_TEMPLATE; it skips without them.

#include "render_view_device.h"
#include "ripper_real_data.h"
#include "test_framework.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/render/world_prep.h"
#include "castlemist/render/world_view.h"
#include "castlemist/world/load_world.h"

#include "detail/mesh_bake.h"
#include "world_camera.h"
#include "world_fx.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>

using namespace castlemist::render;

namespace {

FxPlace place(float x, float y = 0, float z = 0, float radius = 50) {
    FxPlace p;
    p.centre[0] = x; p.centre[1] = y; p.centre[2] = z;
    p.radius = radius;
    return p;
}

/// What a camera at 0 that looks along +X picks.
std::vector<FxPick> pick(const std::vector<FxPlace>& at, const std::vector<uint32_t>& live, const FxLimits& l = {}, float farD = 50000) {
    WorldCamera c;
    c.farDist = farD;
    float planes[6][4];
    frustum_planes(world_camera_viewproj(c, 16.0f / 9.0f), planes);
    return pick_effects(at, c.pos, planes, farD, live, l);
}

/// One cloud of one steady emitter: two white particles every 20 ms, half a second each, about 20 units wide.
ModelPreview steady_model() {
    ModelPreview m;
    m.materials.resize(1);
    ParticleEmitterCPU e;
    e.spawnPeriod = 0.02f;
    e.spawnProbability = 100;
    e.spawnGroupSize[0] = e.spawnGroupSize[1] = 2;
    e.lifetime[0] = e.lifetime[1] = 0.5f;
    e.spawnShape = 4;
    e.spawnRadius[0] = 5;
    e.spawnRadius[1] = 10;
    for (int k = 0; k < 4; ++k) e.colorBegin[0][k] = e.colorBegin[1][k] = e.colorEnd[0][k] = e.colorEnd[1][k] = 1.0f;
    e.opacityCurve = {{0.0f, 1.0f}, {1.0f, 1.0f}};
    e.scaleCurve = {{0.0f, 1.0f}, {1.0f, 1.0f}};
    for (auto& axis : e.scaleInitial) axis[0] = axis[1] = 10;
    m.emitters = {e};
    ParticleCloudCPU c;
    c.materialIndex = 0;
    c.emitterIndices = {0};
    m.clouds = {c};
    return m;
}

HWND hidden_window(int w, int h) {
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "cm_test_world_fx";
    RegisterClassA(&wc);   // fails harmlessly when already registered
    return CreateWindowExA(0, wc.lpszClassName, "world_fx test", WS_POPUP, 0, 0, w, h, nullptr, nullptr, wc.hInstance, nullptr);
}

} // namespace

CM_TEST(world_fx, reach_grows_with_size_between_two_limits) {
    const FxLimits l;
    CHECK_NEAR(fx_reach(1, l), l.reachMin, 1e-3f);
    CHECK_NEAR(fx_reach(100, l), 100 * l.reachPerRadius, 1e-2f);
    CHECK_NEAR(fx_reach(1e6f, l), l.reachMax, 1e-2f);
    CHECK_EQ(fx_reach(std::nanf(""), l), 0.0f);
}

CM_TEST(world_fx, picks_what_is_near_and_in_view_nearest_first) {
    // 0: near, 1: nearer, 2: behind, 3: out of reach, 4: fading at the end of its reach, 5: not a number
    const FxLimits l;
    const float reach = fx_reach(50, l);
    const std::vector<FxPlace> at = {place(1000), place(400), place(-1000), place(reach + 200), place(reach - reach / 20),
                                     place(std::nanf(""))};
    const auto got = pick(at, std::vector<uint32_t>(at.size(), 10));
    CHECK_EQ(got.size(), size_t(3));
    if (got.size() != 3) return;
    CHECK_EQ(got[0].place, 1u);
    CHECK_EQ(got[1].place, 0u);
    CHECK_EQ(got[2].place, 4u);
    CHECK_NEAR(got[0].fade, 1, 1e-5f);
    CHECK(got[2].fade > 0.05f && got[2].fade < 0.7f);
    // Not past the camera's far distance; from inside the smoke it is at hand, wherever the camera looks.
    CHECK_EQ(pick(at, {}, l, 500).size(), size_t(1));
    CHECK_EQ(pick({place(-30)}, {}).size(), size_t(1));
}

CM_TEST(world_fx, the_limits_take_the_far_ones_and_fade_the_last) {
    std::vector<FxPlace> at;
    for (int i = 0; i < 40; ++i) at.push_back(place(500 + 40.0f * i));
    FxLimits l;
    l.places = 10;
    auto got = pick(at, std::vector<uint32_t>(at.size(), 1), l);
    CHECK_EQ(got.size(), size_t(10));
    for (size_t i = 0; i < got.size(); ++i) CHECK_EQ(got[i].place, static_cast<uint32_t>(i));   // the nearest ten
    CHECK_NEAR(got[0].fade, 1, 1e-5f);
    CHECK(got[9].fade < got[0].fade);

    l.places = 100;
    l.particles = 1000;
    got = pick(at, std::vector<uint32_t>(at.size(), 100), l);
    CHECK(got.size() <= 10 && got.size() >= 9);
    CHECK(got.back().fade < 0.6f);
    // One too big is passed over for a smaller one behind it; the nearest shows whatever it needs.
    std::vector<uint32_t> live(at.size(), 100);
    live[1] = 5000;
    got = pick(at, live, l);
    CHECK(got.size() > 2 && got[1].place == 2u);
    live[0] = 5000;
    got = pick(at, live, l);
    CHECK_EQ(got.size(), size_t(1));
    if (!got.empty()) CHECK_NEAR(got[0].fade, 1, 1e-5f);
}

CM_TEST(world_fx, sprites_go_through_the_placement) {
    // Turned a quarter about Z, twice the size, moved.
    Mat4 w = identity();
    w.m[0] = 0; w.m[1] = 2; w.m[4] = -2; w.m[5] = 0; w.m[10] = 2;
    w.m[12] = 100; w.m[13] = 200; w.m[14] = 300;
    SpriteSet s;
    s.vtx.push_back({1, 2, 3, 0.25f, 0.5f, -1, 1, 0.1f, 0.2f, 0.3f, 0.8f});
    std::vector<PartVtx> out(1);
    append_sprites(s, w, 0.5f, out);
    CHECK_EQ(out.size(), size_t(2));
    CHECK_NEAR(out[1].x, 100 - 4, 1e-4f);
    CHECK_NEAR(out[1].y, 200 + 2, 1e-4f);
    CHECK_NEAR(out[1].z, 300 + 6, 1e-4f);
    CHECK_NEAR(out[1].a, 0.4f, 1e-5f);
    CHECK_NEAR(out[1].g, 0.2f, 1e-5f);
    CHECK_NEAR(out[1].u, 0.25f, 1e-6f);
    // A map direction in the model, of length 1, comes back where it was through the matrix.
    const Vec3 v = norm(Vec3{0.3f, -0.8f, 0.5f}), m = fx_to_model(v, w);
    CHECK_NEAR(dot(m, m), 1, 1e-4f);
    const Vec3 back = norm(Vec3{m.x * w.m[0] + m.y * w.m[4] + m.z * w.m[8], m.x * w.m[1] + m.y * w.m[5] + m.z * w.m[9],
                                m.x * w.m[2] + m.y * w.m[6] + m.z * w.m[10]});
    CHECK_NEAR(dot(back, v), 1, 1e-4f);
}

// One white sprite 20 wide at 100 in front covers 20 x 20 of a screen 100 high and 200 wide there.
CM_TEST(world_fx, fill_counts_screens) {
    SpriteSet s;
    const float q[6][2] = {{-10, -10}, {10, -10}, {10, 10}, {-10, -10}, {10, 10}, {-10, 10}};
    for (const auto& c : q) s.vtx.push_back({0, c[0], c[1], 0, 0, 0, 0, 1, 1, 1, 1});
    Mat4 w = identity();
    w.m[12] = 100;
    const float eye[3] = {0, 0, 0};
    CHECK_NEAR(fx_fill(s, w, eye, {1, 0, 0}, 1, 2), 400.0f / 20000, 1e-5f);
    CHECK_NEAR(fx_fill(s, w, eye, {-1, 0, 0}, 1, 2), 0, 1e-6f);   // behind
    w.m[12] = 1;
    CHECK_NEAR(fx_fill(s, w, eye, {1, 0, 0}, 1, 2), 1, 1e-6f);    // no more than the screen
}

CM_TEST(world_fx, a_prepared_model_burns_already) {
    const ModelPreview m = steady_model();
    const auto fx = prepare_world_effects(m, 2);
    CHECK(fx != nullptr);
    if (!fx) return;
    CHECK_EQ(fx->runs.size(), size_t(2));   // no more dice than placements
    CHECK_EQ(prepare_world_effects(m, 50)->runs.size(), size_t(kFxVariants));
    for (const auto& r : fx->runs) CHECK(r.sim && r.sim->frame().particles.size() > 30);
    CHECK(fx->sphere.radius > 10 && fx->sphere.radius < 60);
    CHECK(prepare_world_effects(m, 0) == nullptr);
    CHECK(prepare_world_effects(ModelPreview{}, 3) == nullptr);
    ModelPreview lamp;   // a light and no particle: ready with no simulation; one that is off is nothing
    lamp.effectLights.resize(2);
    lamp.effectLights[1].intensity = 0;
    const auto lit = prepare_world_effects(lamp, 3);
    CHECK(lit != nullptr);
    CHECK_EQ(lit->lights.size(), size_t(1));
    CHECK(lit->runs.empty() && lit->motions.empty());
    lamp.effectLights.erase(lamp.effectLights.begin());
    CHECK(prepare_world_effects(lamp, 3) == nullptr);
    // A burst that is over is never seen: nothing starts it again.
    ModelPreview burst = m;
    burst.emitters[0].emitterFlags |= 0x8;
    CHECK(prepare_world_effects(burst, 1) == nullptr);
}

// A placement that plays a clip has its effects on the clip's bones; one that names no clip keeps the resting ones.
CM_TEST(world_fx, effects_follow_a_moving_prop) {
    ModelPreview m = steady_model();
    m.joints.resize(1);
    m.joints[0].name = "arm";
    m.emitters[0].boneJoint = 0;
    castlemist::granny::Anim clip;
    clip.name = "swing";
    clip.duration = 100;
    castlemist::granny::Track t;
    t.name = "arm";
    t.pos.fmt = 1;   // not the identity
    t.pos.degree = 1;
    t.pos.dim = 3;
    t.pos.knots = {0, 100};
    t.pos.controls = {0, 0, 0, 1000, 0, 0};
    clip.tracks = {t};
    m.animClips = {clip};
    m.animClipTokens = {77};
    m.animClipVis.resize(1);
    const auto fx = prepare_world_effects(m, 3, {77, 0, 88});
    CHECK(fx != nullptr);
    if (!fx) return;
    CHECK_EQ(fx->motions.size(), size_t(1));
    CHECK_EQ(fx->runs.size(), size_t(2));   // the one at rest and the one with an unknown clip
    CHECK(fx->sphere.radius < 60);
    FxMotion& moving = *fx->motions.at(0);
    CHECK_EQ(moving.sequence, uint64_t(77));
    CHECK(moving.sphere.radius > 70);       // the way the arm went in fifteen seconds is in it
    const auto middle = [&](double at) {
        for (int i = 0; i < 40; ++i) { moving.pose(at); moving.run.step(0.02f); }
        float x = 0;
        const auto& ps = moving.run.sim->frame().particles;
        for (const auto& p : ps) x += p.pos.x / static_cast<float>(ps.size());
        return x;
    };
    CHECK_NEAR(middle(50), 500, 15);
    CHECK_NEAR(middle(110), 100, 15);       // round again
    // Every placement plays it: no resting run at all. The clip's keys hide the bone from the start: nothing shows.
    CHECK(prepare_world_effects(m, 2, {77, 77})->runs.empty());
    m.animClipVis[0] = {{castlemist::model::tokenizeBoneName("arm"), {0.0f}}};
    CHECK(prepare_world_effects(m, 1, {77}) == nullptr);
}

// A plant's effects go when the plant does, and with its layer.
CM_TEST(world_fx, plants_show_theirs_no_farther_than_themselves) {
    std::vector<FxPlace> at = {place(600), place(600), place(1600)};
    at[1].on = FxPlace::On::Plant;
    at[2].on = FxPlace::On::LoosePlant;
    at[1].fadeAway = at[2].fadeAway = 1000;
    WorldCamera c;
    float planes[6][4];
    frustum_planes(world_camera_viewproj(c, 16.0f / 9.0f), planes);
    const auto n = [&](const FxKinds& k) { return pick_effects(at, c.pos, planes, 50000, {}, {}, k).size(); };
    CHECK_EQ(n({}), size_t(2));
    CHECK_EQ(n({true, true, true, 2}), size_t(3));
    CHECK_EQ(n({true, true, false, 2}), size_t(2));
    CHECK_EQ(n({true, false, true, 2}), size_t(1));
    CHECK_EQ(n({false, true, true, 0.4f}), size_t(0));
}

// Lightning is drawn with the particles: its quads, its material's gain, and no soft rim.
CM_TEST(world_fx, a_beam_is_drawn_with_the_particles) {
    ModelPreview m;
    m.materials.resize(1);
    LightningBoltCPU b;
    b.nodes.resize(2);
    b.nodes[0].children = {1};
    b.nodes[0].flags = 2;   // a start
    b.nodes[1].radius[0] = b.nodes[1].radius[1] = 80;
    for (int k = 0; k < 3; ++k) b.colorBegin[k] = b.colorEnd[k] = 0xffffffff;
    b.lifetime[0] = b.lifetime[1] = 1;
    b.thicknessRange[0] = b.thicknessRange[1] = 4;
    b.numSegments = 5;
    b.frequency = 4;
    b.probability = 100;
    b.groupMin = b.groupMax = 1;
    m.lightning = {b};
    const auto fx = prepare_world_effects(m, 1);
    CHECK(fx != nullptr);
    if (!fx) return;
    CHECK_EQ(fx->runs.size(), size_t(1));
    CHECK(!fx->runs[0].sim && fx->runs[0].live() >= 15);
    CHECK(fx->sphere.radius > 80);
    SpriteSet s;
    append_bolts(fx->runs[0].bolts, {1, 0, 0}, [](uint32_t) { return 2.0f; }, s);
    CHECK_EQ(s.vtx.size(), fx->runs[0].live() * 6);
    CHECK_EQ(s.spans.size(), size_t(1));
    CHECK(!s.vtx.empty() && s.vtx[0].lu == 0 && s.vtx[0].lv == 0 && s.vtx[0].r == 2);
    s = {};
    append_bolts(fx->runs[0].bolts, {1, 0, 0}, [](uint32_t) { return -1.0f; }, s);
    CHECK(s.vtx.empty());   // a distortion
}

CM_TEST(world_fx, effects_draw_only_while_on) {
    HWND wnd = hidden_window(320, 240);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    castlemist::world::WorldScene s;
    s.hasBounds = true;
    s.bounds[0] = s.bounds[1] = -500;
    s.bounds[2] = s.bounds[3] = 500;
    s.models.push_back({1234});
    for (int i = 0; i < 2; ++i) {
        castlemist::world::PropInstance p;
        p.world[0] = p.world[5] = p.world[10] = p.world[15] = 1;
        p.world[12] = 200 + 100.0f * i;
        s.props.push_back(p);
    }
    v.set_world(s);
    WorldEffectLoad l;
    l.fx = prepare_world_effects(steady_model(), 2);
    v.add_effects({l, WorldEffectLoad{}, WorldEffectLoad{7, l.fx}});   // null and a model the map has not: ignored
    WorldCamera cam;   // at 0, along +X
    v.render(cam);
    CHECK_EQ(v.stats().particles, 0);
    CHECK_EQ(v.stats().draws, 0);
    CHECK_FALSE(v.animating());

    v.set_effects(true);
    v.render(cam);
    WorldViewStats st = v.stats();
    CHECK_EQ(st.effectModels, 1);
    CHECK_EQ(st.effectPlacements, 2);
    CHECK_EQ(st.effectsShown, 2);
    CHECK(st.particles > 60);
    CHECK(st.draws > 0);
    CHECK(v.animating());
    v.set_layer(WorldLayer::Props, false);
    v.render(cam);
    CHECK_EQ(v.stats().particles, 0);
    v.set_layer(WorldLayer::Props, true);
    // A new device, the world and the models again, as the window does after a reset.
    RECREATE_VIEW(v, wnd);
    v.set_world(s);
    v.set_effects(true);
    v.add_effects({l});
    v.render(cam);
    CHECK(v.stats().particles > 60);

    v.set_effects(false);
    v.render(cam);
    CHECK_EQ(v.stats().particles, 0);
    CHECK_EQ(v.stats().draws, 0);
}

// Lion's Arch: the torch 233262 and the waterfall 1011430 have particles, with textures and blends of their own; a load
// without the traced materials (the map's model pool) would not know the blends.
CM_TEST(world_fx, real_torch_and_waterfall) {
    const char* path = castlemist::test_ripper::real_dat();
    Gw2Dat dat;
    load_dat_file(dat, path);
    for (const uint32_t file : {233262u, 1011430u, 192666u}) {   // and one with lightning (map 1839188)
        const auto m = load_model_by_fileid(dat, file, ModelLoadOptions{/*wantGame=*/true, /*decodeTextures=*/false});
        CHECK(m != nullptr);
        if (!m) continue;
        const auto fx = prepare_world_effects(*m, 3);
        CHECK(fx != nullptr);
        if (!fx) continue;
        size_t live = 0, blended = 0;
        for (const auto& r : fx->runs) live += r.sim ? r.sim->frame().particles.size() : 0;
        for (const auto& c : m->clouds)
            if (c.materialIndex < fx->materials.size() && fx->materials[c.materialIndex].hasRenderState) ++blended;
        std::printf("    %u: %zu clouds, %zu particles in %zu runs, radius %.0f, %zu textures\n", file, m->clouds.size(), live,
                    fx->runs.size(), fx->sphere.radius, world_effect_texture_ids(*m).size());
        CHECK_EQ(blended, m->clouds.size());
        CHECK(live > 0 || !m->lightning.empty());
        if (!m->lightning.empty()) {
            std::printf("    %zu bolts, %zu quads live\n", m->lightning.size(), fx->runs.empty() ? size_t{0} : fx->runs[0].bolts.segments());
            for (const auto& b : m->lightning) CHECK(!b.nodes.empty() && b.frequency >= 0 && b.probability >= 0 && b.probability <= 100 && b.groupMax < 1000);
        }
        CHECK(fx->sphere.radius > 5 && fx->sphere.radius < 5000);
        CHECK(!world_effect_texture_ids(*m).empty());
    }
}
