/// @file
/// @brief Props without a clip of their own in the Map window (render/world_rest.h): what their model's rest clip
///        changes, that they play it, and that they come back to it from another clip.

#include "render_view_device.h"
#include "test_framework.h"

#include "castlemist/extract/clip_material_anim.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/render/world_prep.h"
#include "castlemist/render/world_rest.h"
#include "castlemist/render/world_view.h"
#include "castlemist/world/homestead.h"

#include "world_props.h"

#include <cmath>
#include <cstdlib>
#include <memory>
#include <vector>

using namespace castlemist::render;
using castlemist::model::tokenizeBoneName;

namespace {

/// A line of @p values, one a second, @p dim floats each.
castlemist::granny::Curve line(int dim, std::vector<float> values) {
    castlemist::granny::Curve c;
    c.fmt = 1;
    c.degree = 1;
    c.dim = dim;
    for (size_t i = 0; i * static_cast<size_t>(dim) < values.size(); ++i) c.knots.push_back(static_cast<float>(i));
    c.controls = std::move(values);
    return c;
}

castlemist::granny::Anim clip(const char* name, float seconds, std::vector<float> way = {}) {
    castlemist::granny::Anim a;
    a.valid = true;
    a.name = name;
    a.duration = seconds;
    if (!way.empty()) {
        castlemist::granny::Track t;
        t.name = "arm";
        t.pos = line(3, std::move(way));
        a.tracks = {t};
    }
    return a;
}

/// A square of half size 40 that faces -X and hangs on the joint "arm". At rest it rises 200 in two seconds and is back
/// where it began; "down" holds it 200 lower.
std::shared_ptr<ModelPreview> sign() {
    auto m = std::make_shared<ModelPreview>();
    m->joints.resize(1);
    m->joints[0].name = "arm";
    m->materials.resize(1);
    ModelMeshCPU q;
    q.hasSkin = true;
    for (int k = 0; k < 4; ++k) {
        GVertex g{};
        g.py = k == 1 || k == 2 ? 40.0f : -40.0f;
        g.pz = k >= 2 ? 40.0f : -40.0f;
        g.nx = -1;
        g.bwt[0] = 1;
        q.vertices.push_back(g);
    }
    q.indices = {0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2};
    m->meshes = {q};
    m->radius = 57;
    m->animClips = {clip("zeropose", 2, {0, 0, 0, 0, 0, -200, 0, 0, 0}), clip("down", 2, {0, 0, 200, 0, 0, 200, 0, 0, 200})};
    m->animClipTokens = {tokenizeBoneName("zeropose"), tokenizeBoneName("down")};
    return m;
}

castlemist::world::PropInstance placed(float y, const char* group) {
    castlemist::world::PropInstance p;
    p.world[0] = p.world[5] = p.world[10] = p.world[15] = 1;
    p.world[12] = 1000;
    p.world[13] = y;
    p.group = group;
    return p;
}

WorldModelLoad load_of(const std::shared_ptr<ModelPreview>& m) {
    WorldModelLoad l(0u, m, prepare_world_model_shared(*m, true));
    l.rest = world_rest(*m);
    return l;
}

} // namespace

CM_TEST(world_rest, what_a_rest_clip_changes) {
    auto m = sign();
    const uint64_t rest = tokenizeBoneName("zeropose");
    CHECK(world_rest(*m) == (WorldRest{.clip = rest, .bones = true, .moves = true}));
    // One that holds a part where the file does not have it is played too, but nothing goes on.
    m->animClips[0] = clip("zeropose", 2, {0, 0, 50, 0, 0, 50, 0, 0, 50});
    CHECK(world_rest(*m) == (WorldRest{.clip = rest, .bones = true}));
    // One that has everything as in the file, or moves a joint nothing hangs on, costs nothing.
    m->animClips[0] = clip("zeropose", 2, {0, 0, 0, 0, 0, 0});
    CHECK(world_rest(*m) == WorldRest{});
    m->animClips[0] = clip("zeropose", 2);
    CHECK(world_rest(*m) == WorldRest{});
    m->animClips[0] = clip("zeropose", 2, {0, 0, 0, 0, 0, -200});
    for (GVertex& g : m->meshes[0].vertices) g.bwt[0] = 0;
    CHECK(world_rest(*m) == WorldRest{});
    // Nor does another clip count, however it moves.
    m = sign();
    m->animClipTokens[0] = tokenizeBoneName("open");
    CHECK(world_rest(*m) == WorldRest{});
    CHECK(world_rest(ModelPreview{}) == WorldRest{});
    // In two parts: a start and a loop.
    m->animClipTokens = {tokenizeBoneName("zeropose") + (8ull << 60), tokenizeBoneName("zeropose") + (4ull << 60)};
    CHECK(world_rest(*m) == (WorldRest{.clip = rest, .bones = true, .moves = true}));
}

CM_TEST(world_rest, a_rest_clip_that_only_glows_or_slides) {
    auto m = sign();
    m->animClips[0] = clip("zeropose", 2);
    m->materials[0].materialId = 7;
    ModelMatConstAnimCPU glow;
    glow.materialId = 7;
    glow.constToken = 99;
    glow.initial[0] = 1;
    m->animClipConsts = {{glow}, {}};
    const uint64_t rest = tokenizeBoneName("zeropose");
    CHECK(world_rest(*m) == (WorldRest{.clip = rest, .materials = true}));
    m->animClipConsts[0][0].hasTrack = true;
    m->animClipConsts[0][0].curve = line(1, {0, 1, 0});
    CHECK(world_rest(*m) == (WorldRest{.clip = rest, .materials = true, .moves = true}));
    m->animClipConsts[0][0].materialId = 8;   // of no material here
    CHECK(world_rest(*m) == WorldRest{});
    // A picture that slides: the Materials look has that one, where it is the diffuse.
    ModelUvAnimCPU u;
    u.uvAnimId = 3;
    u.type = castlemist::extract::kUvAnimTypeV;
    u.hasTrack = true;
    u.curve = line(1, {0, 0.5f, 1});
    m->animClipConsts.clear();
    m->animClipUvs = {{u}, {}};
    CHECK(world_rest(*m) == WorldRest{});
    ModelUvAnimBinding b;
    b.uvAnimId = 3;
    m->materials[0].uvAnimBindings = {b};
    CHECK(world_rest(*m) == (WorldRest{.clip = rest, .materials = true, .moves = true}));
    m->materials[0].diffuseUvAnim = 3;
    CHECK(world_rest(*m) == (WorldRest{.clip = rest, .materials = true, .slides = true, .moves = true}));
    float by[2] = {0.25f, 0.25f};
    clip_slide(*m, 0, 0.5f, 0, by);
    CHECK_NEAR(by[0], 0.25f, 1e-5f);
    CHECK_NEAR(by[1], 0.5f, 1e-5f);
    clip_slide(*m, 1, 0.5f, 0, by);
    clip_slide(*m, 0, 0.5f, 5, by);   // no such material
    CHECK_NEAR(by[1], 0.5f, 1e-5f);
}

CM_TEST(world_rest, what_another_clip_does_to_the_materials) {
    auto m = sign();
    const uint64_t down = tokenizeBoneName("down");
    CHECK(world_clip_look(*m, down) == WorldClipLook{});
    m->materials[0].materialId = 7;
    ModelMatConstAnimCPU glow;
    glow.materialId = 7;
    glow.constToken = 99;
    glow.initial[0] = 1;
    m->animClipConsts = {{}, {glow}};
    CHECK(world_clip_look(*m, down) == (WorldClipLook{.materials = true}));
    CHECK(world_clip_look(*m, tokenizeBoneName("zeropose")) == WorldClipLook{});
    CHECK(world_clip_look(*m, 12345) == WorldClipLook{});   // no such clip
    ModelUvAnimCPU u;
    u.uvAnimId = 3;
    u.type = castlemist::extract::kUvAnimTypeU;
    u.hasTrack = true;
    u.curve = line(1, {0, 0.5f, 1});
    m->animClipUvs = {{}, {u}};
    ModelUvAnimBinding b;
    b.uvAnimId = 3;
    m->materials[0].uvAnimBindings = {b};
    m->materials[0].diffuseUvAnim = 3;
    CHECK(world_clip_look(*m, down) == (WorldClipLook{.materials = true, .slides = true}));
}

CM_TEST(world_rest, a_rest_clip_that_only_moves_a_light) {
    auto m = sign();
    m->animClips[0] = clip("zeropose", 2);
    EffectLightCPU l;
    l.boneJoint = 0;
    m->effectLights = {l};
    CHECK(world_rest(*m) == WorldRest{});
    EffectTrackCPU t;
    t.target = EffectTrackTarget::Light;
    t.boneJoint = 0;
    t.type = 4;
    t.hasTrack = true;
    t.curve = line(1, {0, 1, 0});
    m->animClipEffectTracks = {{t}, {}};
    CHECK(world_rest(*m) == (WorldRest{.clip = tokenizeBoneName("zeropose"), .lights = true, .moves = true}));
}

CM_TEST(world_rest, which_props_play_it) {
    CHECK(plays_rest_clip(placed(0, "propArray")));
    CHECK(plays_rest_clip(placed(0, castlemist::world::kHomesteadGroup)));
    CHECK_FALSE(plays_rest_clip(placed(0, "propInstanceArray")));
    castlemist::world::PropInstance p = placed(0, "propAnimArray");
    p.animSequence = 5;
    CHECK_FALSE(plays_rest_clip(p));
}

CM_TEST(world_rest, props_play_it_and_come_back_to_it) {
    HWND wnd = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 240, 240, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    v.resize(240, 240);
    const uint64_t rest = tokenizeBoneName("zeropose"), down = tokenizeBoneName("down");
    // From the left: one at rest, one of an array, one the map gave a clip.
    castlemist::world::WorldScene s;
    s.models.push_back({1234});
    s.props = {placed(300, "propArray"), placed(0, "propInstanceArray"), placed(-300, "propAnimArray")};
    s.props[2].animSequence = down;
    const auto m = sign();
    v.set_told_clips({{0, {down}}});

    WorldCamera cam;   // at 0, along +X
    std::vector<uint8_t> none, rgba;
    v.set_world({});
    v.render(cam);
    CHECK(v.read_pixels(none));
    v.set_world(s);
    v.add_models({load_of(m)});
    CHECK_EQ(v.stats().animated, 2);
    CHECK(v.animating());
    /// The middle row of what each third of the picture shows, less the picture's own middle.
    const auto heights = [&](double at) {
        v.set_time(at);
        v.render(cam);
        CHECK(v.read_pixels(rgba));
        std::vector<int> sum(3), n(3);
        for (size_t i = 0; i + 3 < rgba.size() && rgba.size() == none.size(); i += 4) {
            const size_t x = i / 4 % 240, y = i / 4 / 240;
            if (std::abs(rgba[i] - none[i]) + std::abs(rgba[i + 1] - none[i + 1]) + std::abs(rgba[i + 2] - none[i + 2]) <= 6) continue;
            sum[x / 80] += static_cast<int>(y) - 120;
            ++n[x / 80];
        }
        for (size_t k = 0; k < 3; ++k) {
            CHECK(n[k] > 20);
            sum[k] = n[k] ? sum[k] / n[k] : 999;
        }
        return sum;
    };
    for (const WorldShading look : {WorldShading::Materials, WorldShading::Shader, WorldShading::InGame}) {
        v.set_shading(look);
        const auto began = heights(0), up = heights(1), round = heights(2.0001);
        CHECK(std::abs(began[0]) <= 1 && std::abs(round[0]) <= 1);
        CHECK(up[0] < -10);                                        // it rose
        CHECK(std::abs(up[1]) <= 1);                               // of an array: it never moves
        CHECK(began[2] > 10 && std::abs(up[2] - began[2]) <= 1);   // its own clip
    }
    CHECK_EQ(v.prop_clip(0).clip, rest);
    CHECK_EQ(v.prop_clip(1).clip, uint64_t{0});
    CHECK_EQ(v.prop_clip(2).clip, down);

    // A state of the map gives it another clip, and takes it back: it rests again, where one that never left it is.
    castlemist::world::MapShown all, told;
    told.prop = {1, 1, 1};
    told.clip = {down, 0, 0};
    v.set_time(3);
    v.set_shown(told, false);
    CHECK_EQ(v.prop_clip(0).clip, down);
    CHECK(heights(5)[0] > 10);
    v.set_shown(all, false);
    CHECK_EQ(v.prop_clip(0).clip, rest);
    CHECK_NEAR(v.prop_clip(0).seconds, 1, 1e-4f);
    CHECK(heights(5)[0] < -10);
    CHECK_EQ(v.stats().animated, 2);

    // The state before the model: the same, both ways.
    v.set_world(s);
    v.set_shown(told, false);
    v.add_models({load_of(m)});
    CHECK_EQ(v.prop_clip(0).clip, down);
    v.set_shown(all, false);
    CHECK_EQ(v.prop_clip(0).clip, rest);

    // Once only: it stays where the clip ends.
    s.props[0].flags = castlemist::world::kPropPlayOnce;
    m->animClips[0] = clip("zeropose", 2, {0, 0, 0, 0, 0, -100, 0, 0, -200});
    v.set_world(s);
    v.add_models({load_of(m)});
    CHECK(heights(50)[0] < -10);

    // A model whose rest clip changes nothing stays a still one.
    s.props = {placed(300, "propArray"), placed(0, "propArray"), placed(-300, "propArray")};
    m->animClips[0] = clip("zeropose", 2);
    v.set_world(s);
    v.add_models({load_of(m)});
    CHECK_EQ(v.stats().animated, 0);
    CHECK_EQ(v.prop_clip(0).clip, uint64_t{0});
}
