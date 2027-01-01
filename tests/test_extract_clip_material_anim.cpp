/// @file
/// @brief Tests for clip-driven material animation (clip_material_anim.cpp): the rest
///        state, a selected clip's samples, the uvAnim type -> axis mapping, UV-set
///        binding and conflicts, the constants of one material, the per-material plan the
///        renderers build at load, and the clamped track sampler.

#include "test_framework.h"

#include "castlemist/extract/clip_material_anim.h"
#include "castlemist/native/granny_anim.hpp"
#include "castlemist/native/gw2model_types.hpp"

#include <cmath>
#include <string>
#include <vector>

using namespace castlemist::extract;
namespace gr = castlemist::granny;

namespace {

// A one-component linear track from (0, a) to (dur, b).
gr::Curve ramp(float a, float b, float dur) {
    gr::Curve c;
    c.fmt = gr::F_K32fC32f;
    c.degree = 1;
    c.dim = 1;
    c.vector = true;
    c.knots = {0.0f, dur};
    c.controls = {a, b};
    return c;
}

ModelUvAnimCPU uv(uint32_t id, uint32_t type, float initial) {
    ModelUvAnimCPU k;
    k.uvAnimId = id;
    k.type = type;
    k.initial[0] = initial;
    return k;
}
ModelUvAnimCPU uv_track(uint32_t id, uint32_t type, float initial, float a, float b, float dur) {
    ModelUvAnimCPU k = uv(id, type, initial);
    k.hasTrack = true;
    k.curve = ramp(a, b, dur);
    return k;
}
ModelMatConstAnimCPU cst(uint32_t materialId, uint32_t token, float initial) {
    ModelMatConstAnimCPU k;
    k.materialId = materialId;
    k.constToken = token;
    for (float& f : k.initial) f = initial;
    return k;
}

gr::Anim named(const char* name) {
    gr::Anim a;
    a.name = name;
    return a;
}

const ClipMaterialFrame::Const* find_const(const ClipMaterialFrame& f, uint32_t token) {
    for (const auto& c : f.consts)
        if (c.token == token) return &c;
    return nullptr;
}

using UvClips = std::vector<std::vector<ModelUvAnimCPU>>;
using ConstClips = std::vector<std::vector<ModelMatConstAnimCPU>>;

}  // namespace

// MODL 2155705 (mft 564426) lists zeropose first; 499261 too. Any case, else -1.
CM_TEST(clip_material_anim, rest_clip_is_the_zeropose_clip) {
    CHECK_EQ(rest_clip_index({named("Idle"), named("ZeroPose"), named("SandL")}), 1);
    CHECK_EQ(rest_clip_index({named("zeropose")}), 0);
    CHECK_EQ(rest_clip_index({named("Idle"), named("zeropose_2")}), -1);
    CHECK_EQ(rest_clip_index({}), -1);
}

// The rest state takes the rest clip's initial first, then the first clip in file
// order that lists a target: 499261's vines rest at zeropose's 0, not Close's -0.5.
CM_TEST(clip_material_anim, rest_takes_the_rest_clip_initial_then_file_order) {
    const std::vector<ModelUvAnimBinding> b = {{0, 28}};
    UvClips uvs = {{uv(28, kUvAnimTypeV, -0.5f)},    // Close
                   {uv(28, kUvAnimTypeV, 0.0f)},     // zeropose
                   {uv(28, kUvAnimTypeV, -0.25f)}};  // another
    ClipMaterialFrame f;
    eval_clip_material(uvs, {}, 1, -1, 0.0f, 0, b, f);
    CHECK_EQ(f.uvDriven, 1);
    CHECK_NEAR(f.uvOffset[0][1], 0.0f, 0.0f);
    CHECK_NEAR(f.uvOffset[0][0], 0.0f, 0.0f);

    // No rest clip: the first clip in file order.
    eval_clip_material(uvs, {}, -1, -1, 0.0f, 0, b, f);
    CHECK_NEAR(f.uvOffset[0][1], -0.5f, 0.0f);

    // The rest clip does not list it: file order again.
    UvClips other = {{uv(28, kUvAnimTypeV, -0.5f)}, {}};
    eval_clip_material(other, {}, 1, -1, 0.0f, 0, b, f);
    CHECK_NEAR(f.uvOffset[0][1], -0.5f, 0.0f);
}

// A selected clip samples its track at t, held at the ends (granny::sample), and a
// target it lists without a track holds that clip's own initial.
CM_TEST(clip_material_anim, selected_clip_samples_its_track_or_holds_its_initial) {
    const std::vector<ModelUvAnimBinding> b = {{2, 71}, {0, 9}};
    UvClips uvs = {{uv(71, kUvAnimTypeU, 0.0f), uv(9, kUvAnimTypeV, 0.0f)},       // zeropose
                   {uv_track(71, kUvAnimTypeU, 0.0f, 0.0f, 1.0f, 1.0f)},          // SandL-like
                   {uv(9, kUvAnimTypeV, -0.5f)}};                                 // no track
    ClipMaterialFrame f;
    eval_clip_material(uvs, {}, 0, 1, 0.3f, 0, b, f);
    CHECK_NEAR(f.uvOffset[2][0], 0.3f, 1e-5f);
    CHECK_NEAR(f.uvOffset[0][1], 0.0f, 0.0f);   // not in the clip: rest
    eval_clip_material(uvs, {}, 0, 1, 5.0f, 0, b, f);
    CHECK_NEAR(f.uvOffset[2][0], 1.0f, 1e-5f);  // held after the end, not wrapped
    eval_clip_material(uvs, {}, 0, 1, -1.0f, 0, b, f);
    CHECK_NEAR(f.uvOffset[2][0], 0.0f, 1e-5f);  // held before the start

    eval_clip_material(uvs, {}, 0, 2, 0.7f, 0, b, f);
    CHECK_NEAR(f.uvOffset[0][1], -0.5f, 0.0f);
    CHECK_NEAR(f.uvOffset[2][0], 0.0f, 0.0f);   // back at rest

    // An out-of-range clip is the rest state.
    eval_clip_material(uvs, {}, 0, 7, 0.3f, 0, b, f);
    CHECK_NEAR(f.uvOffset[2][0], 0.0f, 0.0f);
}

// Type 3 moves U, type 4 moves V; other types are left alone and counted.
CM_TEST(clip_material_anim, type_3_is_u_type_4_is_v_others_are_counted) {
    const std::vector<ModelUvAnimBinding> b = {{1, 5}};
    UvClips uvs = {{uv(5, kUvAnimTypeU, 0.25f), uv(5, kUvAnimTypeV, -0.75f), uv(5, 0, 1.5f), uv(5, 2, 2.0f)}};
    ClipMaterialFrame f;
    eval_clip_material(uvs, {}, -1, -1, 0.0f, 0, b, f);
    CHECK_EQ(f.uvDriven, 1 << 1);
    CHECK_NEAR(f.uvOffset[1][0], 0.25f, 0.0f);
    CHECK_NEAR(f.uvOffset[1][1], -0.75f, 0.0f);
    CHECK_EQ(f.unknownTypes, 2);
    CHECK_EQ(f.uvConflicts, 0);

    // Only an unknown type: the set is not driven.
    UvClips rot = {{uv(5, 0, 1.5f)}};
    eval_clip_material(rot, {}, -1, -1, 0.0f, 0, b, f);
    CHECK_EQ(f.uvDriven, 0);
    CHECK_EQ(f.unknownTypes, 1);
    CHECK(f.empty());
}

// One id on two UV sets moves both; two ids on one set: the first texture's wins.
CM_TEST(clip_material_anim, uv_sets_follow_bindings_and_conflicts_keep_the_first) {
    UvClips uvs = {{uv(28, kUvAnimTypeV, -0.5f), uv(30, kUvAnimTypeU, 0.4f)}};
    ClipMaterialFrame f;
    eval_clip_material(uvs, {}, -1, -1, 0.0f, 0, {{0, 28}, {3, 28}}, f);
    CHECK_EQ(f.uvDriven, (1 << 0) | (1 << 3));
    CHECK_NEAR(f.uvOffset[3][1], -0.5f, 0.0f);
    CHECK_EQ(f.uvConflicts, 0);

    // 499261 material 7: two textures, both UV0, both id 28 -- not a conflict.
    eval_clip_material(uvs, {}, -1, -1, 0.0f, 0, {{0, 28}, {0, 28}}, f);
    CHECK_EQ(f.uvConflicts, 0);

    eval_clip_material(uvs, {}, -1, -1, 0.0f, 0, {{0, 30}, {0, 28}}, f);
    CHECK_EQ(f.uvConflicts, 1);
    CHECK_NEAR(f.uvOffset[0][0], 0.4f, 0.0f);
    CHECK_NEAR(f.uvOffset[0][1], 0.0f, 0.0f);   // id 28's V does not leak in

    // A binding beyond TexTransform7 is ignored; an unbound id reaches nothing.
    eval_clip_material(uvs, {}, -1, -1, 0.0f, 0, {{9, 28}, {1, 77}}, f);
    CHECK_EQ(f.uvDriven, 0);
}

// Constants: only this material's, rest from the initial, a clip's track at t.
CM_TEST(clip_material_anim, constants_are_filtered_by_material_id) {
    const uint32_t glow = 0x30000123u, opacity = 0x30000456u;
    ModelMatConstAnimCPU tracked = cst(21, opacity, 1.0f);
    tracked.hasTrack = true;
    tracked.curve = ramp(0.0f, 1.0f, 2.0f);
    ConstClips cs = {{cst(21, glow, 0.5f), cst(21, opacity, 1.0f), cst(22, glow, 9.0f)},  // zeropose
                     {tracked}};
    ClipMaterialFrame f;
    eval_clip_material({}, cs, 0, -1, 0.0f, 21, {}, f);
    CHECK_EQ(f.consts.size(), size_t{2});
    const auto* g = find_const(f, glow);
    CHECK(g != nullptr);
    if (g) CHECK_NEAR(g->value[0], 0.5f, 0.0f);
    CHECK_EQ(f.uvDriven, 0);
    CHECK(!f.empty());

    eval_clip_material({}, cs, 0, 1, 0.5f, 21, {}, f);
    const auto* o = find_const(f, opacity);
    CHECK(o != nullptr);
    if (o) CHECK_NEAR(o->value[0], 0.25f, 1e-5f);
    if (o) CHECK_NEAR(o->value[1], 1.0f, 0.0f);   // the track's dim is 1: the rest keep the initial
    g = find_const(f, glow);
    if (g) CHECK_NEAR(g->value[0], 0.5f, 0.0f);   // not in clip 1: rest

    eval_clip_material({}, cs, 0, 1, 0.5f, 22, {}, f);
    CHECK_EQ(f.consts.size(), size_t{1});
    if (!f.consts.empty()) CHECK_NEAR(f.consts[0].value[0], 9.0f, 0.0f);

    eval_clip_material({}, cs, 0, 1, 0.5f, 23, {}, f);
    CHECK(f.empty());
}

CM_TEST(clip_material_anim, material_has_clip_anims_by_id_or_binding) {
    UvClips uvs = {{}, {uv(28, kUvAnimTypeV, 0.0f)}};
    ConstClips cs = {{cst(21, 0x30000123u, 0.0f)}};
    CHECK(material_has_clip_anims(uvs, cs, 21, {}));
    CHECK(material_has_clip_anims(uvs, cs, 5, {{0, 28}}));
    CHECK(!material_has_clip_anims(uvs, cs, 5, {{0, 29}}));
    CHECK(!material_has_clip_anims(uvs, cs, 5, {}));
    CHECK(!material_has_clip_anims({}, {}, 21, {{0, 28}}));
}

CM_TEST(clip_material_anim, motion_needs_a_track_that_changes) {
    ModelUvAnimCPU flat = uv_track(1, kUvAnimTypeU, 0.0f, 0.5f, 0.5f, 1.0f);
    ModelUvAnimCPU moving = uv_track(1, kUvAnimTypeU, 0.0f, 0.0f, 1.0f, 1.0f);
    ModelUvAnimCPU none = uv(1, kUvAnimTypeU, 3.0f);
    CHECK(!clip_material_has_motion({flat, none}, {}));
    CHECK(clip_material_has_motion({flat, moving}, {}));
    ModelMatConstAnimCPU c = cst(21, 0x30000123u, 0.0f);
    c.hasTrack = true;
    c.curve = ramp(0.0f, 2.0f, 1.0f);
    CHECK(clip_material_has_motion({}, {c}));
    CHECK(!clip_material_has_motion({}, {}));
}

// A spline whose last knot comes before its clip's end: granny::sample extrapolates there,
// sample_clip_track (both renderers and `clips --material-anims`) holds the last knot's value.
CM_TEST(clip_material_anim, sample_clip_track_holds_past_the_last_knot) {
    const float init[4] = {7.0f, 8.0f, 9.0f, 10.0f};
    float v[4];

    // Linear, (0 s, 0) -> (1 s, 1), in a 2 s clip: R36's case (renderer 1.00, raw 1.50 at 1.5 s).
    const gr::Curve lin = ramp(0.0f, 1.0f, 1.0f);
    float raw[16] = {0};
    gr::sample(lin, 1.5f, raw, 1);
    CHECK(raw[0] > 1.25f);   // the sampler alone runs on past the knot
    sample_clip_track(true, lin, init, 1.5f, v);
    CHECK_NEAR(v[0], 1.0f, 1e-5f);
    CHECK_NEAR(v[1], 8.0f, 0.0f);   // dim 1: the rest keep the initial
    sample_clip_track(true, lin, init, 2.0f, v);
    CHECK_NEAR(v[0], 1.0f, 1e-5f);
    sample_clip_track(true, lin, init, -0.5f, v);
    CHECK_NEAR(v[0], 0.0f, 1e-5f);   // held before the first knot too
    sample_clip_track(true, lin, init, 0.25f, v);
    CHECK_NEAR(v[0], 0.25f, 1e-5f);

    // Quadratic, last knot at 1 s.
    gr::Curve quad;
    quad.fmt = gr::F_K32fC32f;
    quad.degree = 2;
    quad.dim = 1;
    quad.vector = true;
    quad.knots = {0.0f, 0.5f, 1.0f};
    quad.controls = {0.0f, 1.0f, 0.25f};
    float atEnd[16] = {0}, past[16] = {0};
    gr::sample(quad, 1.0f, atEnd, 1);
    gr::sample(quad, 1.75f, past, 1);
    CHECK(std::fabs(past[0] - atEnd[0]) > 1e-3f);   // extrapolated
    sample_clip_track(true, quad, init, 1.75f, v);
    CHECK_NEAR(v[0], atEnd[0], 1e-6f);
    sample_clip_track(true, quad, init, 1.0f, v);
    CHECK_NEAR(v[0], atEnd[0], 1e-6f);

    // No track: the initial, whatever the time.
    sample_clip_track(false, quad, init, 0.5f, v);
    CHECK_NEAR(v[0], 7.0f, 0.0f);
    CHECK_NEAR(v[3], 10.0f, 0.0f);
}

// A plan built once and evaluated over every clip and several times, with its output frame
// reused, gives what a fresh build-and-evaluate gives: nothing of one clip leaks into the next.
CM_TEST(clip_material_anim, a_reused_plan_matches_a_fresh_evaluation) {
    const uint32_t glow = 0x30000123u, opacity = 0x30000456u;
    ModelMatConstAnimCPU tracked = cst(21, opacity, 1.0f);
    tracked.hasTrack = true;
    tracked.curve = ramp(0.0f, 1.0f, 2.0f);
    // Duplicates (the later entry of a clip wins), an unknown type, a conflict on UV0 and an
    // id bound to two sets.
    UvClips uvs = {{uv(71, kUvAnimTypeU, 0.0f), uv(28, kUvAnimTypeV, 0.0f), uv(5, 0, 1.0f)},           // zeropose
                   {uv_track(71, kUvAnimTypeU, 0.0f, 0.0f, 1.0f, 1.0f), uv(71, kUvAnimTypeU, 0.6f)},  // dup
                   {uv_track(28, kUvAnimTypeV, 0.0f, 0.0f, -0.5f, 0.5f), uv(30, kUvAnimTypeU, 0.4f)},
                   {}};
    ConstClips cs = {{cst(21, glow, 0.5f), cst(21, opacity, 1.0f)}, {tracked, cst(22, glow, 3.0f)}, {}, {tracked}};
    const std::vector<ModelUvAnimBinding> b = {{2, 71}, {0, 28}, {3, 28}, {0, 30}, {1, 5}};

    const ClipMaterialPlan plan = build_clip_material_plan(uvs, cs, 0, 21, b);
    CHECK(plan.animated());
    CHECK_EQ(plan.rest.uvDriven, (1 << 0) | (1 << 2) | (1 << 3));
    CHECK_EQ(plan.rest.uvConflicts, 1);
    CHECK_EQ(plan.rest.unknownTypes, 1);
    CHECK_EQ(plan.uvTargets.size(), size_t{2});   // 71/U and 28/V; 30 lost UV0, type 0 drives nothing

    ClipMaterialFrame reused, fresh;
    for (int clip : {1, -1, 2, 3, 0, 9, 2, 1})
        for (float t : {0.0f, 0.2f, 0.5f, 0.9f, 3.0f}) {
            eval_clip_material(plan, uvs, cs, clip, t, reused);
            eval_clip_material(uvs, cs, 0, clip, t, 21, b, fresh);
            CHECK_EQ(reused.uvDriven, fresh.uvDriven);
            CHECK_EQ(reused.uvConflicts, fresh.uvConflicts);
            CHECK_EQ(reused.unknownTypes, fresh.unknownTypes);
            for (int n = 0; n < kClipUvSets; ++n) {
                CHECK_NEAR(reused.uvOffset[n][0], fresh.uvOffset[n][0], 0.0f);
                CHECK_NEAR(reused.uvOffset[n][1], fresh.uvOffset[n][1], 0.0f);
            }
            CHECK_EQ(reused.consts.size(), fresh.consts.size());
            for (size_t i = 0; i < reused.consts.size() && i < fresh.consts.size(); ++i) {
                CHECK_EQ(reused.consts[i].token, fresh.consts[i].token);
                for (int q = 0; q < 4; ++q) CHECK_NEAR(reused.consts[i].value[q], fresh.consts[i].value[q], 0.0f);
            }
        }

    // The duplicate: clip 1's second 71/U entry (no track, initial 0.6) is the one that holds.
    eval_clip_material(plan, uvs, cs, 1, 0.3f, reused);
    CHECK_NEAR(reused.uvOffset[2][0], 0.6f, 0.0f);
    // One id on two sets moves both.
    eval_clip_material(plan, uvs, cs, 2, 0.25f, reused);
    CHECK_NEAR(reused.uvOffset[0][1], -0.25f, 1e-5f);
    CHECK_NEAR(reused.uvOffset[3][1], -0.25f, 1e-5f);
    CHECK_NEAR(reused.uvOffset[0][0], 0.0f, 0.0f);   // id 30 lost UV0: its U never lands

    // Only unknown types: nothing to apply.
    const ClipMaterialPlan rot = build_clip_material_plan({{uv(5, 0, 1.5f)}}, {}, -1, 0, {{1, 5}});
    CHECK(!rot.animated());
    CHECK_EQ(rot.rest.unknownTypes, 1);
}

// Imports included or not: a parsed clip list moves materials when any clip lists a uvAnim or
// a matConstAnim (Game 1:1 decodes a rig-less model's clips then).
CM_TEST(clip_material_anim, clips_touch_materials_by_uv_or_constant) {
    std::vector<castlemist::model::AnimClip> clips(2);
    CHECK(!clips_touch_materials(clips));
    CHECK(!clips_touch_materials({}));
    clips[1].uvAnims.emplace_back();
    CHECK(clips_touch_materials(clips));
    clips[1].uvAnims.clear();
    clips[0].matConstAnims.emplace_back();
    CHECK(clips_touch_materials(clips));
}
