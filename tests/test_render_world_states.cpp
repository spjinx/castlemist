/// @file
/// @brief The states of a layout's decorations in the Map window (render/world_prep.h, WorldView::set_prop_state): a
///        lamp that is switched on and off, the parts its clips show and hide on the way, its lights and particles.

#include "render_view_device.h"
#include "test_framework.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/render/world_prep.h"
#include "castlemist/render/world_view.h"
#include "castlemist/world/homestead.h"

#include "world_fx.h"
#include "world_props.h"

#include <array>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <vector>

using namespace castlemist::render;
using castlemist::model::tokenizeBoneName;
using castlemist::world::PropPlay;

namespace {

uint64_t part(const char* name, uint64_t number) { return tokenizeBoneName(name) + (number << 60); }

/// A box of half size @p r round (0, 0, @p z) that hangs on joint @p joint.
ModelMeshCPU box(float r, float z, int joint, int source) {
    ModelMeshCPU m;
    m.sourceIndex = source;
    m.hasSkin = true;
    for (int face = 0; face < 6; ++face) {
        const int axis = face / 2;
        const float side = face % 2 ? 1.0f : -1.0f;
        const auto first = static_cast<uint32_t>(m.vertices.size());
        for (int k = 0; k < 4; ++k) {
            float p[3], n[3] = {0, 0, 0};
            p[axis] = side * r;
            p[(axis + 1) % 3] = (k == 1 || k == 2 ? r : -r);
            p[(axis + 2) % 3] = (k >= 2 ? r : -r);
            n[axis] = side;
            GVertex g{};
            g.px = p[0]; g.py = p[1]; g.pz = p[2] + z;
            g.nx = n[0]; g.ny = n[1]; g.nz = n[2];
            g.bidx[0] = static_cast<uint32_t>(joint);
            g.bwt[0] = 1;
            m.vertices.push_back(g);
        }
        for (const uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u, 0u, 2u, 1u, 0u, 3u, 2u}) m.indices.push_back(first + i);   // both sides
    }
    return m;
}

castlemist::granny::Anim clip(const char* name, float seconds) {
    castlemist::granny::Anim a;
    a.valid = true;
    a.name = name;
    a.duration = seconds;
    return a;
}

/// A lamp: its foot, and a big glow that is there while it is on. "on" is a start of a second, which shows the
/// glow half way, and a loop. "off" hides it. At rest it is off.
std::shared_ptr<ModelPreview> lamp() {
    auto m = std::make_shared<ModelPreview>();
    m->joints.resize(2);
    m->joints[0].name = "foot";
    m->joints[1].name = "glow";
    m->joints[1].parent = 0;
    m->materials.resize(1);
    m->meshes = {box(20, 0, 0, 0), box(60, 0, 1, 1)};
    const uint64_t glow = tokenizeBoneName("glow");
    m->meshes[1].visBone = glow;
    m->radius = 104;
    m->animClips = {clip("zeropose", 1), clip("off", 1), clip("on04", 1), clip("on08", 2)};
    m->animClipTokens = {tokenizeBoneName("zeropose"), tokenizeBoneName("off"), part("on", 4), part("on", 8)};
    m->animClipVis = {{{glow, {0.0f}}}, {{glow, {0.0f}}}, {{glow, {0.0f, 0.5f}}}, {}};
    EffectLightCPU l;
    l.boneJoint = 1;
    l.intensity = 0;
    m->effectLights = {l};
    EffectTrackCPU t;
    t.target = EffectTrackTarget::Light;
    t.boneJoint = 1;
    t.type = 4;
    t.initial[0] = 0.3f;
    m->animClipEffectTracks = {{}, {}, {}, {t}};
    return m;
}

} // namespace

CM_TEST(world_states, a_model_and_its_states) {
    const auto m = lamp();
    const WorldModelStates s = world_model_states(*m);
    CHECK_EQ(s.list.size(), size_t{2});
    if (s.list.size() != 2) return;
    CHECK(s.list[0] == (WorldPropState{tokenizeBoneName("off"), "Off", -1, 1, -1, false}));
    CHECK(s.list[1] == (WorldPropState{tokenizeBoneName("on"), "On", 2, 3, -1, true}));
    CHECK_EQ(s.atRest, 0);
    CHECK_EQ(s.rest, uint64_t(0));   // the rest clip moves nothing
    CHECK(state_play(&s.list[0], s.list[1]) == (PropPlay{{2, 3}, false}));
    CHECK(state_play(nullptr, s.list[0]) == (PropPlay{{1}, true}));
    WorldPropState out = s.list[1];
    out.end = 0;
    CHECK(state_play(&out, s.list[0]) == (PropPlay{{0, 1}, true}));   // the way out comes first
    // The glow comes in the middle of the start and stays.
    CHECK(play_parts(*m, {{2, 3}, false}) == (std::vector<WorldPartsStep>{{0, {1}}, {0.5, {}}}));
    CHECK(play_parts(*m, {{3, 1}, true}) == (std::vector<WorldPartsStep>{{0, {}}, {2, {1}}}));
    // A rest clip that moves something is played.
    castlemist::granny::Track t;
    t.name = "glow";
    t.pos.fmt = 1;
    t.pos.degree = 1;
    t.pos.dim = 3;
    t.pos.knots = {0, 1};
    t.pos.controls = {0, 0, 0, 0, 0, 30};
    m->animClips[0].tracks = {t};
    CHECK_EQ(world_model_states(*m).rest, tokenizeBoneName("zeropose"));
}

// The spare slots: one for each set of parts, taken when it is first shown.
CM_TEST(world_states, slots_for_the_parts_a_state_shows) {
    castlemist::world::WorldScene s;
    s.models.resize(2);
    s.props.resize(2);
    s.props[1].model = 1;
    PropSwapSlots slots;
    slots.reset(s);
    CHECK_EQ(slots.size(), size_t{2});   // the map's own props need none
    s.props[1].group = castlemist::world::kHomesteadGroup;
    slots.reset(s);
    CHECK(slots.size() > 3);
    slots.settle(1, *lamp(), {{0, {1}}});
    bool fresh = true;
    CHECK_EQ(slots.take(1, {1}, fresh), uint32_t{1});   // as at rest
    CHECK_FALSE(fresh);
    const uint32_t lit = slots.take(1, {}, fresh);
    CHECK(fresh && lit >= 2);
    CHECK_EQ(slots.model_of(lit), uint32_t{1});
    CHECK(slots.hidden(lit).empty());
    CHECK_EQ(slots.take(1, {}, fresh), lit);
    CHECK_FALSE(fresh);
    CHECK_EQ(slots.take(lit, {1}, fresh), uint32_t{1});   // and back
    size_t taken = 0;
    for (int k = 2; k < 40; ++k) taken += slots.take(1, {k}, fresh) != 1;
    CHECK_EQ(taken, slots.size() - 3);   // then there is no room, and it stays as it is
    // A prop of the map that a state can give two clips.
    s.props[1].group = "propAnimArray";
    slots.reset(s, {{1, {7, 8}}});
    CHECK_EQ(slots.size(), size_t{6});
}

CM_TEST(world_states, lights_go_by_the_state) {
    const auto m = lamp();
    const auto fx = prepare_world_effects(*m, 1, {0}, true);
    CHECK(fx != nullptr);
    if (!fx) return;
    CHECK(fx->lights_at(0).empty());
    CHECK(fx->lights_at(tokenizeBoneName("off")).empty());
    const auto& on = fx->lights_at(tokenizeBoneName("on"));
    CHECK_EQ(on.size(), size_t{1});
    if (!on.empty()) CHECK_NEAR(on[0].intensity, 0.3, 1e-6);
    CHECK(prepare_world_effects(*m, 1, {0}) == nullptr);   // a map's own prop: dark for good
}

// The light of a map's prop goes by the clip the prop plays, on the map's clock as its bones do.
CM_TEST(world_states, a_light_flickers_with_its_props_clip) {
    auto m = lamp();
    const uint64_t rest = tokenizeBoneName("zeropose"), on = tokenizeBoneName("on");
    m->effectLights[0].intensity = 0.5f;
    m->animClipVis[0].clear();
    EffectTrackCPU t = m->animClipEffectTracks[3][0];
    t.hasTrack = true;
    t.curve.fmt = 1;
    t.curve.degree = 1;
    t.curve.dim = 1;
    t.curve.knots = {0, 0.5f, 1};
    t.curve.controls = {0, 2, 0};
    m->animClipEffectTracks[0] = {t};
    const auto fx = prepare_world_effects(*m, 3, {0, rest, on});
    CHECK(fx != nullptr);
    if (!fx) return;
    // One that never moves keeps the light of the file.
    CHECK_EQ(fx->lights_at(0).size(), size_t{1});
    CHECK_NEAR(fx->lights_at(0).at(0).intensity, 0.5, 1e-6);
    CHECK(!fx->lights_at(0).at(0).run);
    // At rest it goes from 0 to 2 and back in the clip's one second, round and round.
    const auto& flickers = fx->lights_at(rest);
    CHECK_EQ(flickers.size(), size_t{1});
    CHECK(flickers.at(0).run != nullptr);
    if (!flickers.at(0).run) return;
    CHECK_NEAR(flickers.at(0).run->strength(0), 0, 1e-5);
    CHECK_NEAR(flickers.at(0).run->strength(0.25), 1, 1e-5);
    CHECK_NEAR(flickers.at(0).run->strength(7.5), 2, 1e-5);
    CHECK_NEAR(flickers.at(0).run->mean(), 1, 1e-3);
    // Its own clip, in two parts: dark until the glow comes in the middle of the start, then 0.3.
    const auto& own = fx->lights_at(on);
    CHECK_EQ(own.size(), size_t{1});
    CHECK(own.at(0).run != nullptr);
    if (!own.at(0).run) return;
    CHECK_NEAR(own.at(0).run->strength(0.2), 0, 1e-5);
    CHECK_NEAR(own.at(0).run->strength(0.7), 0.5, 1e-5);
    CHECK_NEAR(own.at(0).run->strength(1.5), 0.3, 1e-5);
}

CM_TEST(world_states, a_decoration_is_switched) {
    HWND wnd = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 200, 200, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    v.resize(200, 200);
    castlemist::world::WorldScene s;
    s.models.push_back({1234});
    for (int i = 0; i < 3; ++i) {
        castlemist::world::PropInstance p;
        p.world[0] = p.world[5] = p.world[10] = p.world[15] = 1;
        p.world[12] = 1000;
        p.world[13] = i == 1 ? 300.0f : i == 2 ? -300.0f : 0.0f;
        if (i < 2) p.group = castlemist::world::kHomesteadGroup;
        s.props.push_back(p);
    }
    v.set_world(s);
    const auto m = lamp();
    const uint64_t on = tokenizeBoneName("on"), off = tokenizeBoneName("off");
    WorldModelLoad load(0u, m, prepare_world_model_shared(*m, true));
    load.hidden = {{0, {1}}};
    load.states = world_model_states(*m);
    CHECK(v.prop_states(0).empty());   // not in yet
    CHECK_FALSE(v.set_prop_state(0, on));
    v.add_models({load});
    CHECK_EQ(v.prop_states(0).size(), size_t{2});
    CHECK(v.prop_states(2).empty());   // the map's own
    CHECK_FALSE(v.set_prop_state(2, on));
    CHECK_FALSE(v.set_prop_state(0, 12345));
    CHECK(v.prop_shows(0) == (WorldPropShows{0, off}));

    WorldCamera cam;   // at 0, along +X
    std::vector<uint8_t> none, rgba;
    v.set_layer(WorldLayer::Props, false);
    v.set_layer(WorldLayer::Homestead, false);
    v.render(cam);
    CHECK(v.read_pixels(none));
    v.set_layer(WorldLayer::Props, true);
    v.set_layer(WorldLayer::Homestead, true);
    // How much of the picture the lamps at the left, in the middle and at the right cover.
    const auto covered = [&](double at) {
        v.set_time(at);
        v.render(cam);
        CHECK(v.read_pixels(rgba));
        std::vector<int> n(3);
        for (size_t i = 0; i + 3 < rgba.size() && rgba.size() == none.size(); i += 4) {
            const size_t x = i / 4 % 200;
            if (std::abs(rgba[i] - none[i]) + std::abs(rgba[i + 1] - none[i + 1]) + std::abs(rgba[i + 2] - none[i + 2]) > 6) ++n[x * 3 / 200];
        }
        return n;
    };
    const std::vector<int> dark = covered(10);
    for (const int n : dark) CHECK(n > 10);
    CHECK_EQ(v.stats().animated, 0);

    for (const WorldShading look : {WorldShading::Materials, WorldShading::InGame}) {
        v.set_shading(look);
        CHECK(v.set_prop_state(0, on));
        CHECK(v.prop_shows(0) == (WorldPropShows{on, on}));
        CHECK(v.prop_shows(1) == (WorldPropShows{0, off}));
        CHECK(covered(10.4) == dark);        // the start has begun: no glow yet
        CHECK_NEAR(v.prop_clip(0).seconds, 0.4, 1e-4);
        CHECK(v.prop_clip(0).clip != 0 && v.prop_clip(0).duration >= 0.5f);
        CHECK_EQ(v.prop_clip(1).clip, uint64_t{0});
        const std::vector<int> lit = covered(10.6);
        CHECK(lit[1] > 4 * dark[1]);         // it grew
        CHECK(lit[0] == dark[0] && lit[2] == dark[2]);
        CHECK(covered(99) == lit);           // and it stays
        CHECK(v.set_prop_state(0, off));
        CHECK(covered(99.1) == dark);
        CHECK(v.set_prop_state(0, on));
        CHECK(v.set_prop_state(0, 0));       // as it was placed, at once
        CHECK(v.prop_shows(0) == (WorldPropShows{0, off}));
        CHECK(covered(120) == dark);
        v.set_time(10);
    }
    CHECK_EQ(v.stats().animated, 1);
    // Where time stands still there is no way over.
    v.set_motion(false);
    CHECK(v.set_prop_state(0, on));
    CHECK(covered(10)[1] > 4 * dark[1]);
    v.set_world(s);
    v.add_models({load});
    CHECK(v.prop_shows(0) == (WorldPropShows{0, off}));
}

// The keeps of the World versus World maps: a version's walls are placed with a clip that hides their stone, and its
// state has them play one that shows it.
CM_TEST(world_states, a_state_of_the_map_shows_the_parts_of_its_clip) {
    HWND wnd = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 200, 200, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    v.resize(200, 200);
    const uint64_t on = tokenizeBoneName("on"), off = tokenizeBoneName("off");
    castlemist::world::WorldScene s;
    s.models.push_back({1234});
    for (int i = 0; i < 2; ++i) {
        castlemist::world::PropInstance p;
        p.world[0] = p.world[5] = p.world[10] = p.world[15] = 1;
        p.world[12] = 1000;
        p.world[13] = i ? -300.0f : 300.0f;
        p.group = "propAnimArray";
        p.animSequence = off;
        s.props.push_back(p);
    }
    const auto m = lamp();
    WorldModelLoad load(0u, m, prepare_world_model_shared(*m, true));
    load.hidden = {{off, {1}}};
    castlemist::world::MapShown all, lit;
    lit.prop = {1, 1};
    lit.clip = {on, 0};

    WorldCamera cam;   // at 0, along +X
    std::vector<uint8_t> none, rgba;
    v.set_world({});
    v.render(cam);
    CHECK(v.read_pixels(none));
    const auto covered = [&](double at) {
        v.set_time(at);
        v.render(cam);
        CHECK(v.read_pixels(rgba));
        std::pair<int, int> n;   // left, right
        for (size_t i = 0; i + 3 < rgba.size() && rgba.size() == none.size(); i += 4)
            if (std::abs(rgba[i] - none[i]) + std::abs(rgba[i + 1] - none[i + 1]) + std::abs(rgba[i + 2] - none[i + 2]) > 6)
                ++(i / 4 % 200 < 100 ? n.first : n.second);
        return n;
    };
    v.set_told_clips({{0, {on}}});
    for (const bool before : {false, true}) {   // the state comes before the model, or after it
        v.set_time(10);
        v.set_world(s);
        if (before) v.set_shown(lit, false);
        v.add_models({load});
        if (!before) {
            const auto dark = covered(10);
            CHECK(dark.first > 10 && std::abs(dark.first - dark.second) < 10);
            v.set_shown(lit, false);
            CHECK(covered(10.4) == dark);   // its start, before the glow comes
        }
        const auto now = covered(20);
        CHECK(std::max(now.first, now.second) > 4 * std::min(now.first, now.second));
        v.set_shown(all, false);
        const auto again = covered(21);
        CHECK(std::abs(again.first - again.second) < 10);
        v.set_shown(lit, false);
        CHECK(covered(40) == now);
    }
}

CM_TEST(world_states, a_colour_over_the_picture) {
    HWND wnd = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    v.resize(64, 64);
    const auto middle = [&] {
        std::vector<uint8_t> px;
        v.render(WorldCamera{});
        CHECK(v.read_pixels(px));
        const size_t at = (32 * 64 + 32) * 4;
        return std::array<int, 3>{px[at], px[at + 1], px[at + 2]};
    };
    const std::array<int, 3> plain = middle();
    CHECK(v.set_curtain({1, 1, 1, 1}));
    CHECK_FALSE(v.set_curtain({1, 1, 1, 1}));
    CHECK(middle() == (std::array<int, 3>{255, 255, 255}));
    CHECK(v.set_curtain({0, 0, 0, 0.5f}));
    const std::array<int, 3> half = middle();
    for (size_t k = 0; k < 3; ++k) CHECK(std::abs(half[k] - plain[k] / 2) <= 1);
    CHECK(v.set_curtain({1, 0, 0, 0}));   // none of it
    CHECK(middle() == plain);
}
