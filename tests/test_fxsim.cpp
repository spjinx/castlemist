/// @file
/// @brief Tests for the fxsim layer: the reference particle sim over a ModelPreview.

#include "test_framework.h"

#include "castlemist/fxsim/lightning.h"
#include "castlemist/fxsim/sim.h"
#include "castlemist/fxsim/stats.h"
#include "castlemist/fxsim/features.h"
#include "castlemist/native/gw2model.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

using namespace castlemist;

namespace {

ModelPreview two_joint_model() {
    ModelPreview m;
    ModelJoint root;
    root.name = "root";
    ModelJoint hand;
    hand.name = "hand";
    hand.parent = 0;
    hand.pos[0] = 1; hand.pos[1] = 2; hand.pos[2] = 3;
    ModelJoint cloudBone;
    cloudBone.name = "fx";
    cloudBone.pos[2] = 9;
    m.joints = {root, hand, cloudBone};
    return m;
}

}  // namespace

// An emitter sits on its own bone, else on its cloud's bone.
CM_TEST(fxsim, make_input_attaches_by_bone) {
    ModelPreview m = two_joint_model();
    ParticleEmitterCPU own, inherits;
    own.boneJoint = 1;
    m.emitters = {own, inherits};
    ParticleCloudCPU c;
    c.boneJoint = 2;
    c.emitterIndices = {0, 1};
    m.clouds = {c};
    fxsim::SimInput in = fxsim::make_input(m);
    CHECK_EQ(in.emitters.size(), size_t{2});
    CHECK_EQ(in.emitters[0].cloud, 0);
    CHECK_NEAR(in.emitters[0].origin.x, 1.0f, 1e-6f);
    CHECK_NEAR(in.emitters[0].origin.z, 3.0f, 1e-6f);
    CHECK_NEAR(in.emitters[1].origin.z, 9.0f, 1e-6f);
    CHECK(in.warnings.empty());
}

CM_TEST(fxsim, make_input_skips_bad_emitter_index) {
    ModelPreview m = two_joint_model();
    m.emitters = {ParticleEmitterCPU{}};
    ParticleCloudCPU c;
    c.emitterIndices = {0, 7};
    m.clouds = {c};
    fxsim::SimInput in = fxsim::make_input(m);
    CHECK_EQ(in.emitters.size(), size_t{1});
    CHECK_EQ(in.warnings.size(), size_t{1});
}

CM_TEST(fxsim, make_input_without_skeleton_uses_origin) {
    ModelPreview m;
    ParticleEmitterCPU e;
    e.boneJoint = 4;              // no joints at all
    m.emitters = {e};
    ParticleCloudCPU c;
    c.emitterIndices = {0};
    m.clouds = {c};
    fxsim::SimInput in = fxsim::make_input(m);
    CHECK_EQ(in.emitters.size(), size_t{1});
    CHECK_NEAR(in.emitters[0].origin.x, 0.0f, 1e-6f);
    CHECK_NEAR(in.emitters[0].origin.z, 0.0f, 1e-6f);
}

namespace {

// One emitter in one cloud: a group of 1 every `period` s, 100 % chance, living `life` s.
fxsim::SimInput steady(float period, float life, float probability = 100.0f) {
    fxsim::SimInput in;
    in.clouds.resize(1);
    fxsim::EmitterIn e;
    e.cloud = 0;
    e.e.spawnPeriod = period;
    e.e.spawnProbability = probability;
    e.e.spawnGroupSize[0] = 1; e.e.spawnGroupSize[1] = 1;
    e.e.lifetime[0] = life; e.e.lifetime[1] = life;
    in.emitters.push_back(e);
    return in;
}

void run(fxsim::Sim& s, float seconds, float dt) {
    for (float t = 0; t < seconds - 1e-6f; t += dt) s.step(dt);
}

}  // namespace

// spawnPeriod 0.1 s, life 1 s: about 10 alive once the first ones start dying.
CM_TEST(fxsim, constant_rate_reaches_steady_count) {
    fxsim::Sim s(steady(0.1f, 1.0f), 1);
    run(s, 2.0f, 1.0f / 60.0f);
    const size_t n = s.frame().particles.size();
    CHECK(n >= 9 && n <= 11);
    CHECK(s.frame().time > 1.99f);
}

CM_TEST(fxsim, zero_period_or_chance_spawns_nothing) {
    fxsim::Sim a(steady(0.0f, 1.0f), 1);
    run(a, 1.0f, 0.1f);
    CHECK(a.frame().particles.empty());
    fxsim::Sim b(steady(0.1f, 1.0f, 0.0f), 1);
    run(b, 1.0f, 0.1f);
    CHECK(b.frame().particles.empty());
}

CM_TEST(fxsim, same_seed_same_frames) {
    fxsim::SimInput in = steady(0.05f, 2.0f);
    in.emitters[0].e.spawnRadius[0] = 1; in.emitters[0].e.spawnRadius[1] = 5;   // random positions
    in.emitters[0].e.spawnShape = 4;
    fxsim::Sim a(in, 7), b(in, 7), c(in, 8);
    run(a, 1.0f, 1.0f / 30.0f); run(b, 1.0f, 1.0f / 30.0f); run(c, 1.0f, 1.0f / 30.0f);
    CHECK_EQ(a.frame().particles.size(), b.frame().particles.size());
    bool same = true, differs = false;
    for (size_t i = 0; i < a.frame().particles.size() && i < c.frame().particles.size(); ++i) {
        same = same && a.frame().particles[i].pos.x == b.frame().particles[i].pos.x;
        differs = differs || a.frame().particles[i].pos.x != c.frame().particles[i].pos.x;
    }
    CHECK(same);
    CHECK(differs);
}

CM_TEST(fxsim, dt_zero_changes_nothing) {
    fxsim::Sim s(steady(0.1f, 1.0f), 1);
    run(s, 0.5f, 0.1f);
    const size_t n = s.frame().particles.size();
    const float t = s.frame().time;
    s.step(0.0f);
    s.step(-1.0f);
    CHECK_EQ(s.frame().particles.size(), n);
    CHECK_NEAR(s.frame().time, t, 1e-9f);
}

CM_TEST(fxsim, live_cap_counts_dropped) {
    fxsim::SimInput in = steady(0.001f, 100.0f);
    in.emitters[0].e.spawnGroupSize[0] = 1000; in.emitters[0].e.spawnGroupSize[1] = 1000;
    fxsim::Sim s(in, 1);
    s.step(0.1f);   // 99 or 100 groups of 1000 (0.1 / 0.001 accumulates in float)
    CHECK_EQ(s.frame().particles.size(), fxsim::kMaxParticles);
    CHECK(s.dropped() == size_t{99000} - fxsim::kMaxParticles || s.dropped() == size_t{100000} - fxsim::kMaxParticles);
}

// Velocity from the emitter's direction and speed, plus the cloud's gravity, integrated.
CM_TEST(fxsim, particles_move_with_velocity_and_gravity) {
    fxsim::SimInput in = steady(10.0f, 5.0f);   // one particle at t = 0... after the first period
    in.emitters[0].e.spawnPeriod = 0.01f;
    in.emitters[0].e.velocity[2][0] = 1; in.emitters[0].e.velocity[2][1] = 1;   // +Z
    in.emitters[0].e.velocity[3][0] = 10; in.emitters[0].e.velocity[3][1] = 10; // 10 units/s
    in.clouds[0].acceleration[2] = -10.0f;
    fxsim::Sim s(in, 1);
    s.step(0.01f);                               // spawns one
    CHECK_EQ(s.frame().particles.size(), size_t{1});
    for (int i = 0; i < 100; ++i) s.step(0.01f);
    const fxsim::Particle& p = s.frame().particles.front();
    CHECK(p.vel.z < 1.0f && p.vel.z > -1.0f);   // 10 - 10 * ~1 s
    CHECK(p.pos.z > 4.0f && p.pos.z < 6.0f);    // 10t - 5t^2 at t ~ 1
}

// Colour runs begin -> end by fx::colour_weight over the life fraction (period 1, falloff 0..1).
CM_TEST(fxsim, colour_follows_the_life_sweep) {
    fxsim::SimInput in = steady(10.0f, 1.0f);
    in.emitters[0].e.spawnPeriod = 0.5f;
    for (int r = 0; r < 2; ++r) {
        in.emitters[0].e.colorBegin[r][0] = 1; in.emitters[0].e.colorBegin[r][3] = 1;   // red
        in.emitters[0].e.colorEnd[r][2] = 1;   in.emitters[0].e.colorEnd[r][3] = 1;     // blue
    }
    in.emitters[0].e.colorPeriod = 1.0f;
    in.emitters[0].e.colorFalloff[0] = 0; in.emitters[0].e.colorFalloff[1] = 1;
    fxsim::Sim s(in, 1);
    s.step(0.5f);                       // spawn at 0.5
    for (int i = 0; i < 25; ++i) s.step(0.01f);
    const fxsim::Particle& p = s.frame().particles.front();
    CHECK_NEAR(p.colour[0], 0.75f, 0.02f);   // a quarter of the way through its 1 s life
    CHECK_NEAR(p.colour[2], 0.25f, 0.02f);
    CHECK_NEAR(p.colour[3], 1.0f, 1e-5f);
}

// Size = (scaleInitial + scaleChange * age) * scale preset (9: t^2); Y follows X under file flag 0x10.
CM_TEST(fxsim, size_follows_scale_preset) {
    fxsim::SimInput in = steady(10.0f, 1.0f);
    in.emitters[0].e.spawnPeriod = 0.5f;
    in.emitters[0].e.scaleInitial[0][0] = 4; in.emitters[0].e.scaleInitial[0][1] = 4;
    in.emitters[0].e.scaleInitial[1][0] = 9; in.emitters[0].e.scaleInitial[1][1] = 9;
    in.emitters[0].e.scaleCurvePreset = 9;
    in.emitters[0].e.flags = 0x10;
    fxsim::Sim s(in, 1);
    s.step(0.5f);
    for (int i = 0; i < 50; ++i) s.step(0.01f);
    const fxsim::Particle& p = s.frame().particles.front();
    CHECK_NEAR(p.size[0], 4.0f * 0.25f, 0.05f);   // t = 0.5 -> 0.25
    CHECK_NEAR(p.size[1], p.size[0], 1e-6f);
}

// Flipbook at fps > 0: frame = start + floor(age * fps) mod count; uv inside texCoordRect.
CM_TEST(fxsim, flipbook_frame_at_fps) {
    fxsim::SimInput in = steady(10.0f, 5.0f);
    in.emitters[0].e.spawnPeriod = 0.5f;
    auto& fb = in.emitters[0].e.flipbook;
    fb.present = true; fb.columns = 2; fb.rows = 2; fb.count = 4; fb.start = 0; fb.fps = 10;
    in.emitters[0].e.texCoordRect[0] = 0.5f; in.emitters[0].e.texCoordRect[1] = 0;
    in.emitters[0].e.texCoordRect[2] = 1;    in.emitters[0].e.texCoordRect[3] = 0.5f;
    fxsim::Sim s(in, 1);
    s.step(0.5f);
    for (int i = 0; i < 25; ++i) s.step(0.01f);   // age 0.25 -> frame 2 (column 0, row 1)
    const fxsim::Particle& p = s.frame().particles.front();
    CHECK_EQ(p.frame, 2);
    CHECK_NEAR(p.uv[0], 0.5f, 1e-5f);
    CHECK_NEAR(p.uv[1], 0.25f, 1e-5f);
    CHECK_NEAR(p.uv[2], 0.75f, 1e-5f);
    CHECK_NEAR(p.uv[3], 0.5f, 1e-5f);
}

// Stats count spawns and expiries per emitter and sample the live count each step.
CM_TEST(fxsim, stats_count_spawn_and_expiry) {
    fxsim::Sim s(steady(0.1f, 1.0f), 1);
    run(s, 2.0f, 0.1f);
    const fxsim::Stats& st = s.stats();
    CHECK_EQ(st.emitters.size(), size_t{1});
    CHECK(st.emitters[0].spawned >= 19 && st.emitters[0].spawned <= 21);
    CHECK(st.emitters[0].expired >= 9 && st.emitters[0].expired <= 11);
    CHECK_EQ(st.live.size(), size_t{20});
    CHECK_EQ(st.live.back(), static_cast<uint32_t>(s.frame().particles.size()));
}

// Spread: distances from the emitter at the 5th / 50th / 95th percentile, over all steps.
CM_TEST(fxsim, stats_spread_on_a_disc_shell) {
    fxsim::SimInput in = steady(0.01f, 0.5f);
    in.emitters[0].e.spawnShape = 0;
    in.emitters[0].e.spawnRadius[0] = 3; in.emitters[0].e.spawnRadius[1] = 3;   // a ring of radius 3
    fxsim::Sim s(in, 1);
    run(s, 1.0f, 0.05f);
    const fxsim::EmitterStats& e = s.stats().emitters[0];
    CHECK_NEAR(e.spread[0], 3.0f, 1e-3f);
    CHECK_NEAR(e.spread[2], 3.0f, 1e-3f);
    const nlohmann::json j = fxsim::stats_json(s.stats());
    CHECK_NEAR(j["emitters"][0]["spread"][1].get<double>(), 3.0, 1e-3);
    CHECK(j.contains("live"));
}

// emitterFlags 0x8: a burst emitter fires one group when its bone turns visible, nothing else
// (FUN_140acc370). Without a clip the bone is visible from the start: one group at t = 0.
CM_TEST(fxsim, burst_emitter_fires_once) {
    fxsim::SimInput in = steady(0.1f, 10.0f);
    in.emitters[0].e.emitterFlags = 0x8;
    in.emitters[0].e.spawnGroupSize[0] = 5; in.emitters[0].e.spawnGroupSize[1] = 5;
    fxsim::Sim s(in, 1);
    run(s, 3.0f, 0.1f);
    CHECK_EQ(s.frame().particles.size(), size_t{5});
    CHECK_EQ(s.stats().emitters[0].spawned, size_t{5});
}

// The Models tab's per-model counts, from a parsed model (fxsim::summarize).
CM_TEST(fxsim, summarize_counts_features) {
    castlemist::model::Model m;
    m.effects.clouds.resize(2);
    castlemist::model::ParticleEmitter a, b, c;
    a.hasPlane = true; a.alignmentType = 1;          // case 5
    b.hasPlane = true; b.alignmentType = 0;          // case 1
    b.emitterFlags = 0x8;                            // burst
    c.hasMesh = true;
    m.effects.emitters = {a, b, c};
    m.effects.streaks.resize(3);
    m.effects.lights.resize(1);
    m.effects.lightningSystems.resize(1);
    m.effects.lightningBolts.resize(4);
    castlemist::model::AnimClip clip;
    clip.effectTracks.resize(2);
    m.anim.clips = {clip, clip};
    const fxsim::ModelFeatures f = fxsim::summarize(m);
    CHECK_EQ(f.clouds, uint16_t{2});
    CHECK_EQ(f.emitters, uint16_t{3});
    CHECK_EQ(f.streaks, uint16_t{3});
    CHECK_EQ(f.lightning, uint16_t{4});
    CHECK_EQ(f.lights, uint16_t{1});
    CHECK_EQ(f.meshEmitters, uint16_t{1});
    CHECK_EQ(f.bursts, uint16_t{1});
    CHECK_EQ(f.clipTracks, uint16_t{4});
    CHECK_EQ(f.alignMask, uint8_t{(1u << 5) | (1u << 1)});
    CHECK(f.any());
    CHECK(!fxsim::summarize(castlemist::model::Model{}).any());
}

// A seek re-runs from 0 at the fixed step: the same frame as stepping there, backwards too.
CM_TEST(fxsim, seek_equals_stepping_and_goes_backwards) {
    fxsim::SimInput in = steady(0.05f, 2.0f);
    in.emitters[0].e.spawnShape = 4;
    in.emitters[0].e.spawnRadius[0] = 1; in.emitters[0].e.spawnRadius[1] = 5;
    fxsim::Sim stepped(in, 3);
    for (int i = 0; i < 60; ++i) stepped.step(1.0f / 60.0f);
    fxsim::Sim sought(in, 3);
    for (int i = 0; i < 100; ++i) sought.step(1.0f / 60.0f);   // run past, then seek back
    fxsim::seek(sought, in, 3, 1.0f / 60.0f, 1.0f);
    CHECK_EQ(sought.frame().particles.size(), stepped.frame().particles.size());
    CHECK(sought.frame().particles.front().pos.x == stepped.frame().particles.front().pos.x);
    fxsim::seek(sought, in, 3, 1.0f / 60.0f, -5.0f);           // clamps at 0
    CHECK(sought.frame().particles.empty());
    CHECK_NEAR(sought.frame().time, 0.0f, 1e-9f);
}

// ---- review fixes (B whole-branch review) ----

// Important 1: without stats the sim keeps no history (the app runs it for hours).
CM_TEST(fxsim, no_stats_keeps_no_history) {
    fxsim::Sim s(steady(0.01f, 1.0f), 1, false);
    run(s, 2.0f, 0.01f);
    CHECK(s.stats().live.empty());
    CHECK(s.stats().emitters[0].live.empty());
    CHECK(!s.frame().particles.empty());
}

// Important 2: spread covers the whole run, not the first 262,144 samples.
CM_TEST(fxsim, spread_covers_the_whole_run) {
    fxsim::SimInput in = steady(0.001f, 10.0f);
    in.emitters[0].e.velocity[0][0] = 1; in.emitters[0].e.velocity[0][1] = 1;
    in.emitters[0].e.velocity[3][0] = 10; in.emitters[0].e.velocity[3][1] = 10;
    fxsim::Sim s(in, 1);
    run(s, 3.0f, 1.0f / 60.0f);                 // ~3,000 live per step: the old cap filled in ~1.5 s
    CHECK(s.stats().emitters[0].spread[2] > 18.0f);
}

// Important 3: data that used to hang the spawn loop.
CM_TEST(fxsim, degenerate_spawn_data_terminates) {
    fxsim::Sim tiny(steady(1e-9f, 1.0f), 1);    // period under half an ulp of the accumulator
    tiny.step(0.05f);
    CHECK(tiny.frame().particles.size() <= fxsim::kMaxParticles);
    fxsim::Sim inf(steady(0.1f, 1.0f), 1);
    inf.step(std::numeric_limits<float>::infinity());
    CHECK(inf.frame().particles.empty());
    CHECK_NEAR(inf.frame().time, 0.0f, 1e-9f);
    fxsim::SimInput huge = steady(0.1f, 100.0f);
    huge.emitters[0].e.spawnGroupSize[0] = 2e9f; huge.emitters[0].e.spawnGroupSize[1] = 2e9f;
    fxsim::Sim h(huge, 1);
    h.step(0.1f);
    CHECK_EQ(h.frame().particles.size(), fxsim::kMaxParticles);
    CHECK(h.dropped() > size_t{1000000});
}

// Important 4: drag past 1/dt diverges as the client's formula does; stats stay finite.
CM_TEST(fxsim, runaway_drag_keeps_stats_finite) {
    fxsim::SimInput in = steady(0.1f, 50.0f);
    in.emitters[0].e.velocity[0][0] = 1; in.emitters[0].e.velocity[0][1] = 1;
    in.emitters[0].e.velocity[3][0] = 10; in.emitters[0].e.velocity[3][1] = 10;
    in.emitters[0].e.drag = 1000.0f;
    fxsim::Sim s(in, 1);
    run(s, 5.0f, 0.1f);
    const fxsim::EmitterStats& e = s.stats().emitters[0];
    CHECK(std::isfinite(e.spread[0]) && std::isfinite(e.spread[2]));
    CHECK(std::isfinite(e.meanSpeed));
}

// ---- 2026-12-21: emitters follow their joint's whole transform ----

namespace {

// A joint turned 90 degrees about Z (its X axis points along model +Y) and twice as long on
// its own X: model = joint * local.
void turned_and_stretched(fxsim::EmitterIn& e) {
    const float m[9] = {0, -1, 0, 2, 0, 0, 0, 0, 1};
    std::copy(m, m + 9, e.joint);
}

}  // namespace

// make_input: the joint's bind rotation and scale come along with its position, through the
// parent chain; the scale factor is the mean of the three axes.
CM_TEST(fxsim, make_input_takes_the_joint_rotation_and_scale) {
    ModelPreview m = two_joint_model();
    m.joints[0].localScale[0] = 2;                                  // the root is twice as long on X
    const float h = std::sqrt(0.5f);
    m.joints[1].localQuat[2] = h; m.joints[1].localQuat[3] = h;     // the hand: 90 degrees about Z
    ParticleEmitterCPU e;
    e.boneJoint = 1;
    m.emitters = {e};
    ParticleCloudCPU c;
    c.emitterIndices = {0};
    m.clouds = {c};
    const fxsim::SimInput in = fxsim::make_input(m);
    const float* j = in.emitters[0].joint;
    // the hand's X axis: turned to +Y, then stretched by the root on X only -> (0, 1, 0)
    CHECK_NEAR(j[0], 0.0f, 1e-5f); CHECK_NEAR(j[3], 1.0f, 1e-5f); CHECK_NEAR(j[6], 0.0f, 1e-5f);
    // the hand's Y axis: turned to -X, stretched to (-2, 0, 0)
    CHECK_NEAR(j[1], -2.0f, 1e-5f); CHECK_NEAR(j[4], 0.0f, 1e-5f);
    CHECK_NEAR(in.emitters[0].jointScale, std::cbrt(2.0f), 1e-5f);
    CHECK_NEAR(in.emitters[0].origin.x, 1.0f, 1e-6f);               // the position is as before
}

// At rest the "zeropose" clip hides some bones (a visibility key at 0). An emitter
// on such a bone, or in a cloud on one, spawns nothing until another clip shows the bone. The
// exports ask for every bone visible, as before.
CM_TEST(fxsim, make_input_hides_emitters_on_bones_the_rest_clip_hides) {
    ModelPreview m = two_joint_model();
    ParticleEmitterCPU onHand, onCloud, shown;
    onHand.boneJoint = 1;
    shown.boneJoint = 0;
    for (ParticleEmitterCPU* e : {&onHand, &onCloud, &shown}) {
        e->spawnPeriod = 0.1f; e->spawnProbability = 100; e->spawnGroupSize[0] = 1; e->lifetime[0] = 1;
    }
    m.emitters = {onHand, onCloud, shown};
    ParticleCloudCPU c;
    c.boneJoint = 2;
    c.emitterIndices = {0, 1, 2};
    m.clouds = {c};
    castlemist::granny::Anim open, rest;
    open.name = "Open";
    rest.name = "zeropose";
    m.animClips = {open, rest};
    using castlemist::model::tokenizeBoneName;
    m.animClipVis = {{{tokenizeBoneName("root"), {0.0f}}},                                  // not the rest clip
                     {{tokenizeBoneName("hand"), {0.0f}}, {tokenizeBoneName("fx"), {0.0f, 0.5f}},
                      {tokenizeBoneName("root"), {0.5f}}}};                                 // root: hidden later only
    const fxsim::SimInput all = fxsim::make_input(m);
    CHECK(!all.restClip);
    CHECK(!all.emitters[0].hidden && !all.emitters[1].hidden && !all.emitters[2].hidden);
    const fxsim::SimInput rest_in = fxsim::make_input(m, fxsim::Bones::AtRest);
    CHECK(rest_in.restClip);
    CHECK(rest_in.emitters[0].hidden);    // its own bone
    CHECK(rest_in.emitters[1].hidden);    // the cloud's bone
    CHECK(!rest_in.emitters[2].hidden);
    fxsim::Sim sim(rest_in, 1);
    for (int i = 0; i < 60; ++i) sim.step(1.0f / 60.0f);
    CHECK_EQ(sim.stats().emitters[0].spawned, size_t{0});
    CHECK_EQ(sim.stats().emitters[1].spawned, size_t{0});
    CHECK(sim.stats().emitters[2].spawned > 0);
    m.animClips.pop_back();               // no rest clip: nothing is hidden
    m.animClipVis.pop_back();
    CHECK(!fxsim::make_input(m, fxsim::Bones::AtRest).emitters[0].hidden);
}

// A joint that does not compute (damaged rotation) leaves the emitter at its position, unturned.
CM_TEST(fxsim, make_input_ignores_a_damaged_joint_matrix) {
    ModelPreview m = two_joint_model();
    m.joints[1].localScale[4] = std::numeric_limits<float>::quiet_NaN();
    m.joints[2].localScale[0] = m.joints[2].localScale[4] = m.joints[2].localScale[8] = 0;   // squashed flat
    ParticleEmitterCPU a, b;
    a.boneJoint = 1; b.boneJoint = 2;
    m.emitters = {a, b};
    ParticleCloudCPU c;
    c.emitterIndices = {0, 1};
    m.clouds = {c};
    const fxsim::SimInput in = fxsim::make_input(m);
    CHECK_NEAR(in.emitters[0].joint[0], 1.0f, 1e-6f);
    CHECK_NEAR(in.emitters[0].joint[4], 1.0f, 1e-6f);
    CHECK_NEAR(in.emitters[0].jointScale, 1.0f, 1e-6f);
    CHECK_NEAR(in.emitters[0].origin.z, 3.0f, 1e-6f);
    CHECK_NEAR(in.emitters[1].jointScale, 0.0f, 1e-6f);             // a flat joint: finite, so no sprite at all
    fxsim::Sim s(in, 1);
    for (int i = 0; i < 30; ++i) s.step(0.1f);
    CHECK(s.frame().particles.size() <= fxsim::kMaxParticles);
}

// Spawn: the shape, the velocity and the acceleration all go through the joint. A line along
// the emitter's X (6 long) lies along model Y, 12 long; +X at 5 units/s is +Y at 10.
CM_TEST(fxsim, spawn_follows_the_joint_rotation_and_scale) {
    fxsim::SimInput in = steady(0.01f, 100.0f);
    ParticleEmitterCPU& e = in.emitters[0].e;
    e.spawnShape = 1;
    e.spawnRadius[0] = 0; e.spawnRadius[1] = 3;
    e.velocity[0][0] = 1; e.velocity[0][1] = 1;
    e.velocity[3][0] = 5; e.velocity[3][1] = 5;
    e.acceleration[0][0] = 1; e.acceleration[0][1] = 1;
    e.acceleration[3][0] = 4; e.acceleration[3][1] = 4;
    in.emitters[0].origin = {10, 0, 0};
    turned_and_stretched(in.emitters[0]);
    fxsim::Sim s(in, 1);
    s.step(1.0f);   // 100 groups, none has moved yet
    CHECK(s.frame().particles.size() >= 99);
    float far = 0;
    for (const fxsim::Particle& p : s.frame().particles) {
        CHECK_NEAR(p.pos.x, 10.0f, 1e-4f);
        CHECK_NEAR(p.pos.z, 0.0f, 1e-4f);
        CHECK(std::fabs(p.pos.y) <= 6.0f + 1e-4f);
        far = std::max(far, std::fabs(p.pos.y));
        CHECK_NEAR(p.vel.x, 0.0f, 1e-4f);
        CHECK_NEAR(p.vel.y, 10.0f, 1e-4f);
        CHECK_NEAR(p.accel.y, 8.0f, 1e-4f);
    }
    CHECK(far > 3.5f);   // past the unscaled line's end
}

// The cloud's own drift and gravity stay in model axes for an ordinary emitter.
CM_TEST(fxsim, cloud_drift_ignores_the_joint_without_flag_4) {
    fxsim::SimInput in = steady(0.01f, 100.0f);
    in.clouds[0].velocity[2] = -40;
    in.clouds[0].acceleration[2] = -10;
    turned_and_stretched(in.emitters[0]);
    fxsim::Sim s(in, 1);
    s.step(0.01f);
    const fxsim::Particle& p = s.frame().particles.front();
    CHECK_NEAR(p.vel.z, -40.0f, 1e-4f);
    CHECK_NEAR(p.accel.z, -10.0f, 1e-4f);
    CHECK_NEAR(p.vel.y, 0.0f, 1e-4f);
}

// Sprite sizes and their rates grow with the joint's scale; file flags 0x4 keeps them as stored.
CM_TEST(fxsim, sizes_grow_with_the_joint_scale_unless_flag_4) {
    for (uint32_t flags : {0u, 0x4u}) {
        fxsim::SimInput in = steady(0.5f, 10.0f);
        ParticleEmitterCPU& e = in.emitters[0].e;
        e.flags = flags;
        e.scaleInitial[0][0] = e.scaleInitial[0][1] = 3;
        e.scaleInitial[1][0] = e.scaleInitial[1][1] = 5;
        e.scaleChange[0][0] = e.scaleChange[0][1] = 2;
        in.emitters[0].jointScale = 4;
        fxsim::Sim s(in, 1);
        s.step(0.5f);
        const float k = flags ? 1.0f : 4.0f;
        CHECK_NEAR(s.frame().particles.front().size[0], 3.0f * k, 1e-4f);
        CHECK_NEAR(s.frame().particles.front().size[1], 5.0f * k, 1e-4f);
        s.step(1.0f);
        CHECK_NEAR(s.frame().particles.front().size[0], (3.0f + 2.0f) * k, 1e-3f);
    }
}

// The joint draws no random numbers: the same seed spawns the same particles, only placed
// through the joint.
CM_TEST(fxsim, joint_keeps_the_random_sequence) {
    fxsim::SimInput plain = steady(0.05f, 2.0f);
    plain.emitters[0].e.spawnShape = 4;
    plain.emitters[0].e.spawnRadius[0] = 1; plain.emitters[0].e.spawnRadius[1] = 5;
    fxsim::SimInput turned = plain;
    turned_and_stretched(turned.emitters[0]);
    fxsim::Sim a(plain, 7), b(turned, 7);
    run(a, 1.0f, 1.0f / 30.0f); run(b, 1.0f, 1.0f / 30.0f);
    CHECK_EQ(a.frame().particles.size(), b.frame().particles.size());
    for (size_t i = 0; i < a.frame().particles.size() && i < b.frame().particles.size(); ++i) {
        const fx::Vec3 p = a.frame().particles[i].pos, q = b.frame().particles[i].pos;
        CHECK_NEAR(q.x, -p.y, 1e-4f);
        CHECK_NEAR(q.y, 2.0f * p.x, 1e-4f);
        CHECK_NEAR(q.z, p.z, 1e-4f);
        CHECK_NEAR(a.frame().particles[i].life, b.frame().particles[i].life, 1e-6f);
    }
}

// File flags 0x4: the particles live in the emitter's space, so the cloud's drift and gravity
// are in the joint's axes and at its scale (emitterFlags 0x100 has no part in it).
CM_TEST(fxsim, cloud_drift_follows_the_joint_under_flag_4) {
    for (uint32_t emitterFlags : {0u, 0x100u}) {
        fxsim::SimInput in = steady(0.01f, 100.0f);
        in.emitters[0].e.flags = 0x4;
        in.emitters[0].e.emitterFlags = emitterFlags;
        in.clouds[0].velocity[0] = -40;       // the joint's X is model +Y, twice as long
        in.clouds[0].acceleration[0] = 10;
        turned_and_stretched(in.emitters[0]);
        fxsim::Sim s(in, 1);
        s.step(0.01f);
        const fxsim::Particle& p = s.frame().particles.front();
        CHECK_NEAR(p.vel.x, 0.0f, 1e-4f);
        CHECK_NEAR(p.vel.y, -80.0f, 1e-3f);
        CHECK_NEAR(p.accel.y, 20.0f, 1e-3f);
    }
}

// File flags 0x4 keeps the emitter's own transform (2026-12-22: inferred from the files, see
// Sim::approximations). A ball of radius 23, moved 500 along X by the transform, on a joint
// scaled x0.1: radius 2.3 around (50, 0, 0).
CM_TEST(fxsim, flag_4_spawns_through_transform_and_joint) {
    fxsim::SimInput in = steady(0.001f, 100.0f);
    ParticleEmitterCPU& e = in.emitters[0].e;
    e.flags = 0x4;
    e.spawnShape = 4;
    e.spawnRadius[0] = 0; e.spawnRadius[1] = 23;
    e.hasTransform = true;
    e.transform[3] = 500;
    for (int k : {0, 4, 8}) in.emitters[0].joint[k] = 0.1f;
    fxsim::Sim s(in, 1);
    s.step(0.5f);
    CHECK(s.frame().particles.size() > 400);
    float far = 0;
    for (const fxsim::Particle& p : s.frame().particles) {
        const float dx = p.pos.x - 50.0f;
        far = std::max(far, std::sqrt(dx * dx + p.pos.y * p.pos.y + p.pos.z * p.pos.z));
    }
    CHECK(far <= 2.3f + 1e-3f);
    CHECK(far > 1.5f);
}

// Under flags 0x4 the cloud's drift goes through the transform and then the joint; without the
// flag only the particle's own velocity does.
CM_TEST(fxsim, cloud_drift_goes_through_the_transform_under_flag_4) {
    for (uint32_t flags : {0x4u, 0u}) {
        fxsim::SimInput in = steady(0.01f, 100.0f);
        ParticleEmitterCPU& e = in.emitters[0].e;
        e.flags = flags;
        e.hasTransform = true;
        e.transform[0] = 3;                   // X three times as long
        e.velocity[0][0] = e.velocity[0][1] = 1;
        e.velocity[3][0] = e.velocity[3][1] = 5;
        in.clouds[0].velocity[0] = 10;
        turned_and_stretched(in.emitters[0]); // X -> model +Y, twice as long
        fxsim::Sim s(in, 1);
        s.step(0.01f);
        const fxsim::Particle& p = s.frame().particles.front();
        if (flags) {
            CHECK_NEAR(p.vel.x, 0.0f, 1e-3f);
            CHECK_NEAR(p.vel.y, (5.0f + 10.0f) * 3.0f * 2.0f, 1e-2f);
        } else {
            CHECK_NEAR(p.vel.x, 10.0f, 1e-3f);
            CHECK_NEAR(p.vel.y, 5.0f * 3.0f * 2.0f, 1e-2f);
        }
    }
}

// Sprite sizes take the scale of joint x transform (its geometric mean), not the joint's alone.
CM_TEST(fxsim, make_input_size_scale_includes_the_transform) {
    ModelPreview m = two_joint_model();
    m.joints[1].localScale[0] = m.joints[1].localScale[4] = m.joints[1].localScale[8] = 2;
    ParticleEmitterCPU e;
    e.boneJoint = 1;
    e.hasTransform = true;
    e.transform[0] = 3; e.transform[5] = 3; e.transform[10] = 3;
    ParticleEmitterCPU bare;                  // no joint: the transform alone
    bare.hasTransform = true;
    bare.transform[0] = 8;
    ParticleEmitterCPU broken = bare;
    broken.transform[5] = std::numeric_limits<float>::quiet_NaN();
    m.emitters = {e, bare, broken};
    ParticleCloudCPU c;
    c.emitterIndices = {0, 1, 2};
    m.clouds = {c};
    const fxsim::SimInput in = fxsim::make_input(m);
    CHECK_NEAR(in.emitters[0].jointScale, 6.0f, 1e-4f);
    CHECK_NEAR(in.emitters[1].jointScale, 2.0f, 1e-4f);   // cbrt(8 x 1 x 1)
    CHECK_NEAR(in.emitters[2].jointScale, 1.0f, 1e-6f);   // not finite: sizes as stored
}

// Pins what the sim already did: each extent has its own rate per second, and
// a size never goes below 0. Upstream 2551388 reads the second size as an aspect unless it has
// a rate of its own; the client's rule is file flags 0x10 (Y = X), whatever the rates say.
CM_TEST(fxsim, each_extent_has_its_own_size_rate) {
    for (uint32_t flags : {0u, 0x10u}) {
        fxsim::SimInput in = steady(0.5f, 10.0f);
        ParticleEmitterCPU& e = in.emitters[0].e;
        e.flags = flags;
        e.scaleInitial[0][0] = e.scaleInitial[0][1] = 20;
        e.scaleInitial[1][0] = e.scaleInitial[1][1] = 7;
        e.scaleChange[0][0] = e.scaleChange[0][1] = -15;
        e.scaleChange[1][0] = e.scaleChange[1][1] = 5;
        fxsim::Sim s(in, 1);
        s.step(0.5f);                                    // spawns one
        for (int i = 0; i < 50; ++i) s.step(0.01f);      // age 0.5
        const fxsim::Particle& p = s.frame().particles.front();
        CHECK_NEAR(p.size[0], 20.0f - 15.0f * 0.5f, 0.02f);
        CHECK_NEAR(p.size[1], flags ? p.size[0] : 7.0f + 5.0f * 0.5f, 0.02f);
        for (int i = 0; i < 150; ++i) s.step(0.01f);     // age 2: X ran out at 1.33 s
        CHECK_NEAR(s.frame().particles.front().size[0], 0.0f, 1e-6f);
        CHECK_NEAR(s.frame().particles.front().size[1], flags ? 0.0f : 17.0f, 0.05f);
    }
}

// A clip hides and shows an emitter's bone: hidden it spawns nothing and what lives runs out;
// shown again it goes on, and a burst fires once more.
CM_TEST(fxsim, hidden_mid_run_stops_and_shown_again_goes_on) {
    fxsim::Sim sim(steady(0.1f, 0.5f), 7);
    const auto run = [&](int steps) { for (int i = 0; i < steps; ++i) sim.step(0.05f); };
    run(20);
    CHECK(!sim.frame().particles.empty());
    sim.set_hidden(0, true);
    run(20);
    CHECK(sim.frame().particles.empty());
    sim.set_hidden(0, false);
    run(20);
    CHECK(!sim.frame().particles.empty());

    fxsim::SimInput in = steady(0.1f, 0.5f);
    in.emitters[0].e.emitterFlags |= 0x8;
    fxsim::Sim burst(in, 7);
    const auto go = [&] { size_t most = 0; for (int i = 0; i < 30; ++i) { burst.step(0.05f); most = std::max(most, burst.frame().particles.size()); } return most; };
    CHECK(go() > 0);
    CHECK_EQ(go(), size_t{0});   // fired once
    burst.set_hidden(0, true);
    CHECK_EQ(go(), size_t{0});
    burst.set_hidden(0, false);
    CHECK(go() > 0);
    burst.set_hidden(9, true);   // no such emitter: nothing
}

// moving(): whether another step can change the picture. The view stops repainting when not.
CM_TEST(fxsim, moving_ends_when_nothing_lives_and_nothing_will_spawn) {
    const auto all = [](uint64_t) { return true; };
    const auto none = [](uint64_t) { return false; };
    fxsim::Sim sim(steady(0.1f, 0.5f), 7);
    CHECK(sim.moving(all));
    CHECK(!sim.moving(none));   // hidden, and nothing alive yet
    for (int i = 0; i < 10; ++i) sim.step(0.05f);
    CHECK(sim.moving(none));    // what lives runs out first

    fxsim::SimInput in = steady(0.1f, 0.5f);
    in.emitters[0].e.emitterFlags |= 0x8;
    fxsim::Sim burst(in, 7);
    CHECK(burst.moving(all));
    for (int i = 0; i < 30; ++i) burst.step(0.05f);
    CHECK(!burst.moving(all));  // fired and gone
    burst.set_hidden(0, true);
    CHECK(burst.moving(all));   // shown again it would fire again
    CHECK(!burst.moving(none));
    CHECK(!fxsim::Sim(steady(0.0f, 0.5f), 7).moving(all));
    CHECK(!fxsim::Sim(steady(0.1f, 0.5f, 0.0f), 7).moving(all));
}

namespace {

const float kIdentity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};

bool same_frames(const fxsim::Sim& a, const fxsim::Sim& b) {
    const auto& pa = a.frame().particles;
    const auto& pb = b.frame().particles;
    if (pa.size() != pb.size()) return false;
    for (size_t i = 0; i < pa.size(); ++i)
        if (pa[i].pos.x != pb[i].pos.x || pa[i].pos.y != pb[i].pos.y || pa[i].pos.z != pb[i].pos.z ||
            pa[i].vel.x != pb[i].vel.x || pa[i].age != pb[i].age || pa[i].size[0] != pb[i].size[0] ||
            pa[i].colour[3] != pb[i].colour[3] || pa[i].rotation != pb[i].rotation)
            return false;
    return true;
}

}  // namespace

// A clip moves an emitter's bone. What lives stays where it is; what spawns after
// set_joint starts at the bone's new place.
CM_TEST(fxsim, set_joint_moves_the_spawn_point_not_the_live_particles) {
    fxsim::SimInput in = steady(0.1f, 100.0f);
    in.emitters[0].origin = {1, 2, 3};
    fxsim::Sim s(in, 1);
    for (int i = 0; i < 10; ++i) s.step(0.05f);
    const size_t before = s.frame().particles.size();
    CHECK(before >= 4);
    for (const fxsim::Particle& p : s.frame().particles) CHECK_NEAR(p.pos.x, 1.0f, 1e-5f);
    s.set_joint(0, {50, 2, 3}, kIdentity);
    CHECK_NEAR(s.origin(0).x, 50.0f, 0.0f);
    CHECK_NEAR(s.input().emitters[0].origin.x, 1.0f, 0.0f);   // the input keeps the bind pose
    for (int i = 0; i < 10; ++i) s.step(0.05f);
    const auto& ps = s.frame().particles;
    CHECK(ps.size() > before);
    for (size_t i = 0; i < ps.size(); ++i) CHECK_NEAR(ps[i].pos.x, i < before ? 1.0f : 50.0f, 1e-5f);   // oldest first
    s.reset_joints();
    const size_t posed = ps.size();
    for (int i = 0; i < 4; ++i) s.step(0.05f);
    CHECK(ps.size() > posed);
    CHECK_NEAR(ps.back().pos.x, 1.0f, 1e-5f);
    s.set_joint(7, {0, 0, 0}, kIdentity);   // no such emitter: nothing
}

// The joint's turn and scale reach what spawns after it, sizes included, by the scale maths
// of make_input (fxsim::joint_scale).
CM_TEST(fxsim, set_joint_turns_and_scales_new_particles) {
    fxsim::SimInput in = steady(0.01f, 100.0f);
    ParticleEmitterCPU& e = in.emitters[0].e;
    e.velocity[0][0] = 1; e.velocity[0][1] = 1;   // +X
    e.velocity[3][0] = 5; e.velocity[3][1] = 5;
    e.scaleInitial[0][0] = e.scaleInitial[0][1] = 3;
    e.scaleInitial[1][0] = e.scaleInitial[1][1] = 3;
    fxsim::Sim s(in, 1);
    const float m[9] = {0, -2, 0, 2, 0, 0, 0, 0, 2};   // a quarter turn about Z, twice the size
    CHECK_NEAR(fxsim::joint_scale(m, e), 2.0f, 1e-5f);
    s.set_joint(0, {0, 0, 0}, m);
    s.step(0.01f);
    CHECK(!s.frame().particles.empty());
    const fxsim::Particle& p = s.frame().particles.front();
    CHECK_NEAR(p.vel.x, 0.0f, 1e-4f);
    CHECK_NEAR(p.vel.y, 10.0f, 1e-4f);
    CHECK_NEAR(p.size[0], 6.0f, 1e-4f);
    // Not finite: left as it was.
    const float bad[9] = {std::numeric_limits<float>::quiet_NaN(), 0, 0, 0, 1, 0, 0, 0, 1};
    s.set_joint(0, {std::numeric_limits<float>::infinity(), 0, 0}, bad);
    CHECK_NEAR(s.origin(0).x, 0.0f, 0.0f);
    s.step(0.01f);
    CHECK_NEAR(s.frame().particles.back().vel.y, 10.0f, 1e-4f);
}

// At rest nothing changes: a sim never posed, one set to its own bind joints every step, and one
// posed and put back before the first spawn give the same frames from the same input and seed.
CM_TEST(fxsim, set_joint_to_the_bind_pose_changes_nothing) {
    fxsim::SimInput in = steady(0.05f, 1.0f);
    ParticleEmitterCPU& e = in.emitters[0].e;
    e.spawnShape = 4;
    e.spawnRadius[0] = 1; e.spawnRadius[1] = 4;
    e.velocity[0][0] = -1; e.velocity[0][1] = 1;
    e.velocity[1][0] = -1; e.velocity[1][1] = 1;
    e.velocity[3][0] = 2; e.velocity[3][1] = 6;
    in.emitters[0].origin = {3, -2, 7};
    turned_and_stretched(in.emitters[0]);
    in.emitters[0].jointScale = fxsim::joint_scale(in.emitters[0].joint, e);
    in.emitters.push_back(in.emitters[0]);
    in.emitters[1].e.flags |= 0x4;
    fxsim::Sim plain(in, 5), same(in, 5), back(in, 5);
    back.set_joint(0, {9, 9, 9}, kIdentity);
    back.set_joint(1, {9, 9, 9}, kIdentity);
    back.reset_joints();
    for (int i = 0; i < 120; ++i) {
        for (size_t k = 0; k < 2; ++k) same.set_joint(k, in.emitters[k].origin, in.emitters[k].joint);
        plain.step(1.0f / 60.0f);
        same.step(1.0f / 60.0f);
        back.step(1.0f / 60.0f);
    }
    CHECK(plain.frame().particles.size() > 20);
    CHECK(same_frames(plain, same));
    CHECK(same_frames(plain, back));
}

// File flags 0x4: the particles are kept in the joint's space (the client draws them through the
// cloud matrix), so the live ones move, turn and stretch with the bone. Without the flag they stay.
CM_TEST(fxsim, flag_4_particles_follow_their_joint) {
    for (uint32_t flags : {0x4u, 0u}) {
        fxsim::SimInput in = steady(1.0f, 100.0f);
        ParticleEmitterCPU& e = in.emitters[0].e;
        e.flags = flags;
        e.spawnShape = 1;                           // a line along the joint's X
        e.spawnRadius[0] = 0; e.spawnRadius[1] = 4;
        e.velocity[0][0] = 1; e.velocity[0][1] = 1; // +X, 3 units/s
        e.velocity[3][0] = 3; e.velocity[3][1] = 3;
        in.emitters[0].origin = {10, 0, 0};
        fxsim::Sim s(in, 1);
        s.step(1.0f);                               // one particle, not moved yet
        CHECK_EQ(s.frame().particles.size(), size_t{1});
        const fx::Vec3 at = s.frame().particles[0].pos;
        const float local = at.x - 10.0f;           // its place on the line
        CHECK_NEAR(at.y, 0.0f, 1e-5f);
        const float m[9] = {0, -2, 0, 2, 0, 0, 0, 0, 2};   // X -> +Y, twice as long
        s.set_joint(0, {10, 100, 0}, m);
        CHECK_NEAR(s.frame().particles[0].pos.x, at.x, 0.0f);   // nothing moves before the step
        s.step(0.5f);
        const fxsim::Particle& p = s.frame().particles[0];
        if (flags) {
            CHECK_NEAR(p.pos.x, 10.0f, 1e-4f);
            CHECK_NEAR(p.pos.y, 100.0f + 2.0f * local + 6.0f * 0.5f, 1e-3f);   // moved, then half a second at 6 along Y
            CHECK_NEAR(p.vel.x, 0.0f, 1e-4f);
            CHECK_NEAR(p.vel.y, 6.0f, 1e-4f);
        } else {
            CHECK_NEAR(p.pos.x, at.x + 3.0f * 0.5f, 1e-4f);
            CHECK_NEAR(p.pos.y, 0.0f, 1e-5f);
            CHECK_NEAR(p.vel.x, 3.0f, 1e-5f);
        }
        // Back on the bind pose the flag-4 particle is back on its line.
        s.reset_joints();
        s.step(0.5f);
        if (flags) {
            CHECK_NEAR(s.frame().particles[0].pos.y, 0.0f, 1e-3f);
            CHECK_NEAR(s.frame().particles[0].pos.x, at.x + 3.0f, 1e-3f);
        }
    }
}

// A clip can scale a bone to nothing and back (54444, 2117486). Flag-4 particles are kept in the
// bone's space, so they collapse onto the bone and come back whole, not stuck in one point.
CM_TEST(fxsim, flag_4_particles_survive_a_joint_scaled_to_nothing) {
    fxsim::SimInput in = steady(1.0f, 100.0f);
    ParticleEmitterCPU& e = in.emitters[0].e;
    e.flags = 0x4;
    e.spawnShape = 1;
    e.spawnRadius[0] = 2; e.spawnRadius[1] = 4;     // on a line along the joint's X
    e.velocity[0][0] = 1; e.velocity[0][1] = 1;     // +X, 3 units/s
    e.velocity[3][0] = 3; e.velocity[3][1] = 3;
    in.emitters[0].origin = {10, 0, 0};
    fxsim::Sim s(in, 1), ref(in, 1);
    s.step(1.0f);
    ref.step(1.0f);
    CHECK_EQ(s.frame().particles.size(), size_t{1});
    const float zero[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0};
    s.set_joint(0, {10, 50, 0}, zero);
    s.step(0.25f);
    ref.step(0.25f);
    CHECK_NEAR(s.frame().particles[0].pos.x, 10.0f, 1e-5f);   // on the bone
    CHECK_NEAR(s.frame().particles[0].pos.y, 50.0f, 1e-5f);
    CHECK_NEAR(s.frame().particles[0].vel.x, 0.0f, 1e-6f);
    s.step(0.25f);                                              // still nothing, a second step
    ref.step(0.25f);
    s.reset_joints();
    s.step(0.25f);
    ref.step(0.25f);
    CHECK(same_frames(s, ref));   // exactly where a sim that never moved has it
    CHECK(std::fabs(s.frame().particles[0].pos.y - 50.0f) > 40.0f);   // off the posed bone again
    CHECK_NEAR(s.frame().particles[0].vel.x, 3.0f, 1e-5f);
    // Scaled to nothing from the start of a particle's life, then twice the size.
    const float twice[9] = {2, 0, 0, 0, 2, 0, 0, 0, 2};
    fxsim::Sim t(in, 1);
    t.set_joint(0, {10, 0, 0}, zero);
    t.step(1.0f);
    CHECK_NEAR(t.frame().particles[0].pos.x, 10.0f, 1e-5f);
    t.set_joint(0, {10, 0, 0}, twice);
    t.step(0.5f);
    ref = fxsim::Sim(in, 1);
    ref.step(1.0f);
    ref.step(0.5f);
    CHECK_NEAR(t.frame().particles[0].pos.x, 10.0f + 2.0f * (ref.frame().particles[0].pos.x - 10.0f), 1e-3f);
}

// The same bone flat at rest already: nothing to see until a clip opens it, then all of it.
CM_TEST(fxsim, flag_4_particles_open_up_from_a_joint_flat_at_rest) {
    fxsim::SimInput in = steady(1.0f, 100.0f);
    ParticleEmitterCPU& e = in.emitters[0].e;
    e.flags = 0x4;
    e.velocity[0][0] = 1; e.velocity[0][1] = 1;     // +X, 3 units/s, from the bone itself
    e.velocity[3][0] = 3; e.velocity[3][1] = 3;
    in.emitters[0].origin = {10, 0, 0};
    for (float& v : in.emitters[0].joint) v = 0;
    fxsim::Sim s(in, 1);
    s.step(1.0f);
    s.step(0.5f);
    CHECK_NEAR(s.frame().particles[0].pos.x, 10.0f, 1e-5f);
    const float twice[9] = {2, 0, 0, 0, 2, 0, 0, 0, 2};
    s.set_joint(0, {20, 0, 0}, twice);
    s.step(0.5f);
    CHECK_NEAR(s.frame().particles[0].pos.x, 20.0f + 2.0f * 3.0f * 1.0f, 1e-3f);   // 1 s of flight, twice as far
    s.reset_joints();
    s.step(0.5f);
    CHECK_NEAR(s.frame().particles[0].pos.x, 10.0f, 1e-5f);
}

// A cloud no view draws (its material only bends the picture behind it) does not keep the view
// painting.
CM_TEST(fxsim, moving_leaves_out_emitters_no_view_draws) {
    fxsim::SimInput in = steady(0.1f, 1.0f);
    const auto all = [](uint64_t) { return true; };
    fxsim::Sim seen(in, 1);
    CHECK(seen.moving(all));
    in.emitters[0].undrawn = true;
    fxsim::Sim haze(in, 1);
    CHECK(!haze.moving(all));
    for (int i = 0; i < 20; ++i) haze.step(0.05f);
    CHECK(!haze.frame().particles.empty());   // it runs all the same
    CHECK(!haze.moving(all));
    // make_input marks them from the material
    ModelPreview m;
    ParticleEmitterCPU pe;
    pe.spawnPeriod = 0.1f;
    pe.spawnProbability = 100;
    m.emitters = {pe, pe};
    ParticleCloudCPU plain, bends;
    plain.emitterIndices = {0};
    plain.materialIndex = 0;
    bends.emitterIndices = {1};
    bends.materialIndex = 1;
    m.clouds = {plain, bends};
    m.materials.resize(2);
    m.materials[1].sceneDistortion = true;
    const fxsim::SimInput made = fxsim::make_input(m);
    CHECK_EQ(made.emitters.size(), size_t{2});
    CHECK(!made.emitters[0].undrawn);
    CHECK(made.emitters[1].undrawn);
}

// A view maps each emitter to its bone once, by the bone's token.
CM_TEST(fxsim, emitter_bones_finds_each_emitters_bone_by_token) {
    ModelPreview m = two_joint_model();
    ParticleEmitterCPU own, viaCloud;
    own.boneJoint = 1;
    m.emitters = {own, viaCloud};
    ParticleCloudCPU c;
    c.boneJoint = 2;
    c.emitterIndices = {0, 1};
    m.clouds = {c};
    const fxsim::SimInput in = fxsim::make_input(m);
    const char* rig[] = {"fx", nullptr, "other", "hand"};   // another order, as an outside rig may have
    const std::vector<int> bones = fxsim::emitter_bones(in, 4, [&](size_t i) { return rig[i]; });
    CHECK_EQ(bones.size(), size_t{2});
    CHECK_EQ(bones[0], 3);
    CHECK_EQ(bones[1], 0);
    const std::vector<int> none = fxsim::emitter_bones(in, 1, [&](size_t) { return "other"; });
    CHECK_EQ(none[0], -1);
    fxsim::SimInput loose = steady(0.1f, 1.0f);   // on no bone
    CHECK_EQ(fxsim::emitter_bones(loose, 4, [&](size_t i) { return rig[i]; })[0], -1);
}

namespace {

/// A beam from the origin to (0, 0, 100) between two joints: struck ten times a second, a second long, no wobble.
ModelPreview beam_model() {
    ModelPreview m;
    m.materials.resize(1);
    ModelJoint a, b;
    a.name = "a";
    b.name = "b";
    b.pos[2] = b.localPos[2] = 100;
    m.joints = {a, b};
    LightningBoltCPU l;
    l.nodes.resize(2);
    l.nodes[0].joint = 0;
    l.nodes[0].children = {1};
    l.nodes[0].flags = 2;   // a start
    l.nodes[1].joint = 1;
    l.nodes[0].updatePos = l.nodes[1].updatePos = 1;
    for (int k = 0; k < 3; ++k) { l.colorBegin[k] = 0xffff0000; l.colorEnd[k] = 0xff0000ff; }   // red to blue
    l.colorFalloff[1] = 1;
    l.lifetime[0] = l.lifetime[1] = 1;
    l.thicknessRange[0] = l.thicknessRange[1] = 5;
    l.numSegments = 4;
    l.frequency = 10;
    l.probability = 100;
    l.groupMin = l.groupMax = 1;
    m.lightning = {l};
    return m;
}

std::vector<std::vector<fxsim::BoltCorner>> ribbons_of(const fxsim::Lightning& l, fx::Vec3 toEye = {1, 0, 0}) {
    std::vector<std::vector<fxsim::BoltCorner>> out;
    l.ribbons(toEye, [&](uint32_t, const std::vector<fxsim::BoltCorner>& c) { out.push_back(c); });
    return out;
}

}  // namespace

// A strike makes one ribbon along its nodes, as wide as it says and flat to the eye.
CM_TEST(fxsim, a_bolt_runs_from_node_to_node) {
    fxsim::Lightning l(beam_model(), 1);
    CHECK_FALSE(l.empty());
    l.step(0.1f);
    CHECK_EQ(l.live(), size_t{1});
    CHECK_EQ(l.segments(), size_t{4});
    const auto r = ribbons_of(l);
    CHECK_EQ(r.size(), size_t{1});
    if (r.size() != 1) return;
    CHECK_EQ(r[0].size(), size_t{24});
    float lo = 1e9f, hi = -1e9f;
    for (const auto& c : r[0]) {
        CHECK_NEAR(c.pos.x, 0, 1e-4f);
        CHECK_NEAR(std::fabs(c.pos.y), 5, 1e-3f);
        CHECK_NEAR(c.u, c.pos.z / 100, 1e-4f);
        lo = std::min(lo, c.pos.z);
        hi = std::max(hi, c.pos.z);
    }
    CHECK_NEAR(lo, 0, 1e-4f);
    CHECK_NEAR(hi, 100, 1e-3f);
    // It lives a second; ten a second keep about ten alive.
    for (int i = 0; i < 100; ++i) l.step(0.05f);
    CHECK(l.live() >= 9 && l.live() <= 11);
    // The same dice give the same bolts.
    fxsim::Lightning a(beam_model(), 3), b(beam_model(), 3);
    for (int i = 0; i < 30; ++i) { a.step(0.03f); b.step(0.03f); }
    CHECK_EQ(a.live(), b.live());
}

// The wobble stays off at 0; with a variance the middle leaves the line, and a new seed bends it anew.
CM_TEST(fxsim, a_bolt_bends_by_its_variance) {
    ModelPreview m = beam_model();
    m.lightning[0].variance = 10;
    m.lightning[0].noise = 1;
    m.lightning[0].numSegments = 16;
    m.lightning[0].fps = 0;
    m.lightning[0].frequency = 0.5f;
    m.lightning[0].lifetime[0] = m.lightning[0].lifetime[1] = 1.5f;
    const auto shape = [](const fxsim::Lightning& l) {
        std::vector<float> x;
        const auto r = ribbons_of(l);   // named: a loop over ribbons_of(l).at(0) would read it after it is gone
        for (const auto& c : r.at(0)) x.push_back(c.pos.x);
        return x;
    };
    const auto run = [&](float fps) {
        m.lightning[0].fps = fps;
        fxsim::Lightning l(m, 5);
        while (l.live() == 0) l.step(0.05f);
        const auto before = shape(l);
        l.step(0.2f);
        return std::pair(before, shape(l));
    };
    const auto still = run(0), quick = run(20);
    CHECK(*std::max_element(still.first.begin(), still.first.end()) - *std::min_element(still.first.begin(), still.first.end()) > 1);
    for (float x : still.first) CHECK(std::fabs(x) < 60);
    CHECK(still.first == still.second);
    CHECK(quick.first != quick.second);
}

// Colours go from begin to end over the life, back and forth with a period; the bytes are B, G, R, A.
CM_TEST(fxsim, a_bolt_changes_colour_over_its_life) {
    const float whole[2] = {0, 1};
    CHECK_NEAR(fxsim::bolt_colour_weight(0.25f, 1, whole), 0.25f, 1e-6f);
    CHECK_NEAR(fxsim::bolt_colour_weight(0.75f, 2, whole), 0.5f, 1e-6f);    // on the way back
    CHECK_NEAR(fxsim::bolt_colour_weight(0.75f, 0, whole), 0, 1e-6f);       // no period
    const float step[2] = {0.5f, 0.5f};
    CHECK_NEAR(fxsim::bolt_colour_weight(0.9f, 1, step), 0, 1e-6f);         // the client: 0 for an empty range
    ModelPreview m = beam_model();
    m.lightning[0].colorPeriod = 1;
    m.lightning[0].frequency = 0.5f;
    fxsim::Lightning l(m, 5);
    while (l.live() == 0) l.step(0.01f);
    CHECK_NEAR(ribbons_of(l).at(0)[0].colour[0], 1, 0.02f);
    l.step(0.5f);
    const auto c = ribbons_of(l).at(0)[0];
    CHECK_NEAR(c.colour[0], 0.5f, 0.02f);
    CHECK_NEAR(c.colour[2], 0.5f, 0.02f);
    CHECK_NEAR(c.colour[3], 1, 1e-5f);
}

// The nodes go with their bones (updatePos 1) or stay where the bolt struck (0); a hidden bone strikes no more.
CM_TEST(fxsim, bolts_follow_their_bones) {
    ModelPreview m = beam_model();
    m.lightning[0].boneJoint = 0;
    m.lightning[0].nodes[0].updatePos = 0;
    fxsim::Lightning l(m, 1);
    l.step(0.1f);
    std::vector<granny::PoseXform> w(2);
    for (auto& x : w) for (int k = 0; k < 9; ++k) x.lin[k] = k % 4 == 0 ? 1.0f : 0.0f;
    for (auto& x : w) x.pos[0] = x.pos[1] = x.pos[2] = 0;
    w[0].pos[1] = w[1].pos[1] = 200;
    w[1].pos[2] = 100;
    l.set_joints(w);
    const auto r = ribbons_of(l).at(0);
    CHECK(std::fabs(r[0].pos.y) < 10);
    CHECK_NEAR(r.back().pos.y, 200, 10);
    w[0].pos[0] = std::nanf("");
    l.set_joints(w);   // kept
    CHECK_EQ(ribbons_of(l).size(), size_t{1});
    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
    l.grow_box(lo, hi);
    CHECK_NEAR(lo[1], 195, 1e-3f);
    CHECK_NEAR(hi[2], 105, 1e-3f);
    l.set_hidden([](int j) { return j == 0; });
    for (int i = 0; i < 40; ++i) l.step(0.05f);
    CHECK_EQ(l.live(), size_t{0});
}

// Damaged files: a tree that loops or explodes, wild numbers, nothing to run along.
CM_TEST(fxsim, damaged_bolts_stay_small) {
    ModelPreview m = beam_model();
    LightningBoltCPU& b = m.lightning[0];
    b.nodes.resize(40);
    for (size_t i = 0; i < 40; ++i) {
        b.nodes[i].children.clear();
        for (uint16_t c = static_cast<uint16_t>(i + 1); c < 40; ++c) b.nodes[i].children.push_back(c);   // 2^38 paths
        b.nodes[i].children.push_back(60000);
    }
    b.nodes[39].children = {5};   // a loop
    b.groupMin = b.groupMax = 0xffffffffu;
    b.frequency = 1e9f;
    b.numSegments = 65535;
    fxsim::Lightning l(m, 1);
    for (int i = 0; i < 20; ++i) l.step(0.05f);
    CHECK(l.live() <= fxsim::Lightning::kMaxLive);
    for (const auto& r : ribbons_of(l)) CHECK(r.size() <= size_t{6} * fxsim::Lightning::kMaxPoints);
    m = beam_model();
    m.lightning[0].variance = std::nanf("");
    CHECK(fxsim::Lightning(m, 1).empty());
    m = beam_model();
    m.lightning[0].materialIndex = 9;
    CHECK(fxsim::Lightning(m, 1).empty());
    m = beam_model();
    m.lightning[0].flags = 0x40;   // once, when the effect starts
    CHECK(fxsim::Lightning(m, 1).empty());
    m = beam_model();
    m.lightning[0].nodes[0].flags = 0;   // no start
    CHECK(fxsim::Lightning(m, 1).empty());
    m = beam_model();
    m.lightning[0].nodes[1].flags = 1;   // the only way on is not used
    fxsim::Lightning cut(m, 1);
    cut.step(1);
    CHECK_EQ(cut.live(), size_t{0});
    m = beam_model();
    m.lightning[0].type = 7;       // no such path
    fxsim::Lightning none(m, 1);
    none.step(1);
    CHECK(ribbons_of(none).empty());
}
