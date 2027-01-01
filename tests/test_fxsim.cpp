/// @file
/// @brief Tests for the fxsim layer: the reference particle sim over a ModelPreview.

#include "test_framework.h"

#include "castlemist/fxsim/lightning.h"
#include "castlemist/fxsim/streak.h"
#include "castlemist/fxsim/sim.h"
#include "castlemist/fxsim/stats.h"
#include "castlemist/fxsim/features.h"
#include "castlemist/native/gw2model_types.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <set>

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
CM_TEST(fxsim, emitters_of_one_time_of_day) {
    CHECK(fxsim::emits_at(0x400, 1) && fxsim::emits_at(0x400, 0.5f) && !fxsim::emits_at(0x400, 0));     // not at night
    CHECK(!fxsim::emits_at(0x800, 1) && !fxsim::emits_at(0x800, 0.5f) && fxsim::emits_at(0x800, 0));    // only at night
    for (const uint32_t always : {0u, 0xC00u, 0x3FFu, 0xC08u})
        for (const float day : {0.0f, 0.5f, 1.0f}) CHECK(fxsim::emits_at(always, day));
    CHECK(fxsim::emits_at(0x808, 0) && !fxsim::emits_at(0x808, 1));                              // other flags do not count
}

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
    CHECK_NEAR(p.uv[1], 0.75f, 1e-5f);
    CHECK_NEAR(p.uv[2], 0.75f, 1e-5f);
    CHECK_NEAR(p.uv[3], 1.0f, 1e-5f);
}

// The file counts a sprite's v from the bottom of the picture: a cell at 0.5..0.75 is the second
// quarter from the top (one weapon's sparks showed a piece of the streaks below their star).
CM_TEST(fxsim, a_sprites_cell_is_counted_from_the_bottom) {
    fxsim::SimInput in = steady(10.0f, 5.0f);
    auto& e = in.emitters[0].e;
    e.texCoordRect[0] = 0; e.texCoordRect[1] = 0.5f; e.texCoordRect[2] = 0.25f; e.texCoordRect[3] = 0.75f;
    float uv[4];
    fxsim::sprite_cell(e, 0, uv);
    CHECK_NEAR(uv[0], 0.0f, 1e-5f);
    CHECK_NEAR(uv[1], 0.25f, 1e-5f);
    CHECK_NEAR(uv[2], 0.25f, 1e-5f);
    CHECK_NEAR(uv[3], 0.5f, 1e-5f);
    e.texCoordRect[2] = 0; e.texCoordRect[3] = 0;   // no cell: the whole picture
    fxsim::sprite_cell(e, 0, uv);
    CHECK_NEAR(uv[1], 0.0f, 1e-5f);
    CHECK_NEAR(uv[3], 1.0f, 1e-5f);
}

// A flipbook with no speed keeps one frame for the whole life; file flag 0x800 draws which one.
CM_TEST(fxsim, a_flipbook_without_a_speed_stands) {
    fxsim::SimInput in = steady(0.05f, 1.0f);
    auto& e = in.emitters[0].e;
    e.flipbook.present = true; e.flipbook.columns = 2; e.flipbook.rows = 2; e.flipbook.count = 4; e.flipbook.fps = 0;
    const auto frames = [&](uint32_t flags) {
        in.emitters[0].e.flags = flags;
        fxsim::Sim s(in, 1);
        std::set<int> seen;
        for (int i = 0; i < 90; ++i) {
            s.step(0.01f);
            for (const fxsim::Particle& p : s.frame().particles) {
                seen.insert(p.frame);
                CHECK_EQ(p.frame, fxsim::sprite_frame(in.emitters[0].e, 0, p.firstFrame));
            }
        }
        return seen;
    };
    CHECK_EQ(frames(0).size(), size_t{1});
    CHECK(frames(0x800).size() > 1);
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
// parent chain; the scale factor is the length of the matrix's first row.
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
    CHECK_NEAR(in.emitters[0].jointScale, 2.0f, 1e-5f);             // the first row: (0, -2, 0)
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

// A cloud pulls along the axes of the world, however the emitter's joint is turned, and as hard as the emitter's matrix is
// large: by the length of its first row, not of its first axis. The same with file flags 0x4 as without.
CM_TEST(fxsim, a_cloud_pulls_along_the_axes_of_the_world) {
    for (const uint32_t flags : {0u, 0x4u}) {
        fxsim::SimInput in = steady(0.01f, 100.0f);
        in.emitters[0].e.flags = flags;
        in.clouds[0].velocity[0] = 7, in.clouds[0].velocity[2] = -40;
        in.clouds[0].acceleration[2] = -10;
        const auto first = [&] {
            fxsim::Sim s(in, 1);
            s.step(0.01f);
            return s.frame().particles.front();
        };
        turned_and_stretched(in.emitters[0]);   // the first axis is 2 long, the first row 1
        fxsim::Particle p = first();
        CHECK_NEAR(p.vel.x, 7.0f, 1e-3f);
        CHECK_NEAR(p.vel.y, 0.0f, 1e-3f);
        CHECK_NEAR(p.vel.z, -40.0f, 1e-3f);
        CHECK_NEAR(p.accel.z, -10.0f, 1e-3f);
        for (float& v : in.emitters[0].joint) v *= 3;   // the emitter larger: the pull too
        p = first();
        CHECK_NEAR(p.vel.x, 21.0f, 1e-3f);
        CHECK_NEAR(p.vel.z, -120.0f, 1e-3f);
        CHECK_NEAR(p.accel.z, -30.0f, 1e-3f);
        in.emitters[0].e.hasTransform = true;    // its own transform counts as the joint does
        for (int k : {0, 5, 10}) in.emitters[0].e.transform[k] = 0.5f;
        p = first();
        CHECK_NEAR(p.vel.z, -60.0f, 1e-3f);
        CHECK_NEAR(p.accel.z, -15.0f, 1e-3f);
        in.emitters[0].e.flags |= 0x2;           // left out by the cloud
        p = first();
        CHECK_NEAR(p.vel.x, 0.0f, 1e-6f);
        CHECK_NEAR(p.accel.z, 0.0f, 1e-6f);
    }
}

// A clip turns the bone: what is born then is pulled along the world too. Under file flags 0x4 a live particle turns with
// the bone, and its pull with it; without the flag it goes on as it was.
CM_TEST(fxsim, a_bone_that_turns_takes_the_pull_of_the_living_along) {
    for (const uint32_t flags : {0u, 0x4u}) {
        fxsim::SimInput in = steady(1.0f, 100.0f);
        in.emitters[0].e.flags = flags;
        in.clouds[0].velocity[0] = 8;
        in.clouds[0].drag = 0.5f;
        fxsim::Sim s(in, 1);
        s.step(1.0f);
        const float m[9] = {0, -2, 0, 2, 0, 0, 0, 0, 2};   // X -> +Y, twice as large
        s.set_joint(0, {0, 0, 0}, m);
        s.step(1.0f);
        CHECK_EQ(s.frame().particles.size(), size_t{2});
        const fxsim::Particle &old = s.frame().particles[0], &young = s.frame().particles[1];
        CHECK_NEAR(old.vel.x, flags ? 0.0f : 4.0f, 1e-3f);
        CHECK_NEAR(old.vel.y, flags ? 8.0f : 0.0f, 1e-3f);
        CHECK_NEAR(young.vel.x, 16.0f, 1e-3f);
        CHECK_NEAR(young.vel.y, 0.0f, 1e-3f);
    }
}

// Placements share one run. What each shows is what a run of its own shows whose joints are where they are in the world.
CM_TEST(fxsim, a_turned_placement_is_pulled_along_the_world) {
    const float turn[9] = {0, 0, 3, 0, 3, 0, -3, 0, 0};   // lies on its side, three times as large
    for (const uint32_t flags : {0u, 0x4u}) {
        fxsim::SimInput in = steady(0.05f, 2.0f);
        ParticleEmitterCPU& e = in.emitters[0].e;
        e.flags = flags;
        e.spawnShape = 4;
        e.spawnRadius[0] = 1, e.spawnRadius[1] = 5;
        e.velocity[0][0] = -1, e.velocity[0][1] = 1;
        e.velocity[3][0] = 3, e.velocity[3][1] = 6;
        e.drag = 0.4f;
        e.hasTransform = true;
        e.transform[3] = 2;
        in.clouds[0].velocity[1] = 6, in.clouds[0].velocity[2] = -20;
        in.clouds[0].acceleration[2] = 9;
        in.clouds[0].drag = 0.3f;
        in.emitters[0].origin = {1, 2, 3};
        turned_and_stretched(in.emitters[0]);
        fxsim::Sim shared(in, 5), own(in, 5);
        const auto to = [&](fx::Vec3 v) {
            return fx::Vec3{turn[0] * v.x + turn[1] * v.y + turn[2] * v.z, turn[3] * v.x + turn[4] * v.y + turn[5] * v.z,
                            turn[6] * v.x + turn[7] * v.y + turn[8] * v.z};
        };
        float joint[9];
        for (int c = 0; c < 3; ++c) {
            const float* j = in.emitters[0].joint;
            const fx::Vec3 v = to({j[c], j[3 + c], j[6 + c]});
            joint[c] = v.x, joint[3 + c] = v.y, joint[6 + c] = v.z;
        }
        own.set_joint(0, to({1, 2, 3}), joint);
        run(shared, 3.0f, 1.0f / 30.0f), run(own, 3.0f, 1.0f / 30.0f);
        const auto turned = shared.turned(turn);
        CHECK_EQ(turned.size(), size_t{1});
        const auto& seen = shared.frame().particles;
        const auto& want = own.frame().particles;
        CHECK(want.size() > 20);
        CHECK_EQ(seen.size(), want.size());
        float moved = 0;
        for (size_t i = 0; i < seen.size() && i < want.size() && turned.size() == 1; ++i) {
            const fx::Vec3 there = turned[0].pos(seen[i]), p = to(there), v = to(turned[0].vel(seen[i]));
            CHECK_NEAR(p.x, want[i].pos.x, 2e-2f);
            CHECK_NEAR(p.y, want[i].pos.y, 2e-2f);
            CHECK_NEAR(p.z, want[i].pos.z, 2e-2f);
            CHECK_NEAR(v.x, want[i].vel.x, 2e-2f);
            CHECK_NEAR(v.z, want[i].vel.z, 2e-2f);
            moved = std::max(moved, std::fabs(there.z - seen[i].pos.z));
        }
        CHECK(moved > 5.0f);
        // Only turned about the axis it is pulled along, and larger: nothing to add. Flat: no way back.
        in.clouds[0].velocity[1] = 0;
        std::copy_n(std::array<float, 9>{1, 0, 0, 0, 1, 0, 0, 0, 1}.data(), 9, in.emitters[0].joint);
        fxsim::Sim up(in, 5);
        run(up, 1.0f, 1.0f / 30.0f);
        const float yaw[9] = {0, -4, 0, 4, 0, 0, 0, 0, 4};
        CHECK(up.turned(yaw).empty());
        const float flat[9] = {1, 0, 0, 0, 1, 0, 0, 0, 0};
        CHECK(up.turned(flat).empty());
    }
}

// File flags 0x2: they do not go with the cloud, in either space. Without the flag they do.
CM_TEST(fxsim, flag_2_leaves_out_the_clouds_drift) {
    for (const uint32_t flags : {0u, 0x2u, 0x4u, 0x6u}) {
        fxsim::SimInput in = steady(0.01f, 100.0f);
        in.clouds[0].velocity[2] = 5;
        in.clouds[0].acceleration[2] = 75;
        in.emitters[0].e.flags = flags;
        in.emitters[0].e.velocity[3][0] = in.emitters[0].e.velocity[3][1] = 3;   // its own stays
        in.emitters[0].e.velocity[0][0] = in.emitters[0].e.velocity[0][1] = 1;
        fxsim::Sim s(in, 1);
        s.step(0.01f);
        const fxsim::Particle& p = s.frame().particles.front();
        const bool with = !(flags & 0x2);
        CHECK_NEAR(p.vel.z, with ? 5.0f : 0.0f, 1e-4f);
        CHECK_NEAR(p.accel.z, with ? 75.0f : 0.0f, 1e-4f);
        CHECK_NEAR(p.vel.x, 3.0f, 1e-4f);
    }
}

// Sprite sizes and their rates grow with the joint's scale; file flags 0x4 keeps them as stored, and so does an emitted mesh.
CM_TEST(fxsim, sizes_grow_with_the_joint_scale_unless_flag_4) {
    for (int kind : {0, 1, 2}) {
        const bool flags = kind != 0;
        fxsim::SimInput in = steady(0.5f, 10.0f);
        ParticleEmitterCPU& e = in.emitters[0].e;
        e.flags = kind == 1 ? 0x4 : 0;
        e.hasMesh = kind == 2;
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

// The size goes by the first row of the emitter's matrix, the X of its space in the world, however it is stretched.
CM_TEST(fxsim, an_uneven_stretch_sizes_by_its_first_row) {
    fxsim::SimInput in = steady(0.01f, 10.0f);
    ParticleEmitterCPU& e = in.emitters[0].e;
    for (auto& s : e.scaleInitial) s[0] = s[1] = 1;
    const auto size = [&](const float (&m)[9]) {
        fxsim::Sim s(in, 1);
        s.set_joint(0, {0, 0, 0}, m);
        s.step(0.01f);
        return s.frame().particles.front().size[0];
    };
    CHECK_NEAR(size({5, 0, 0, 0, 1, 0, 0, 0, 1}), 5.0f, 1e-5f);
    CHECK_NEAR(size({1, 0, 0, 0, 5, 0, 0, 0, 1}), 1.0f, 1e-5f);
    CHECK_NEAR(size({0, -5, 0, 1, 0, 0, 0, 0, 1}), 5.0f, 1e-5f);   // its long Y lies along X
    CHECK_NEAR(size({0, -1, 0, 5, 0, 0, 0, 0, 1}), 1.0f, 1e-5f);   // its long X lies along Y
    CHECK_NEAR(size({3, 4, 0, 0, 1, 0, 0, 0, 1}), 5.0f, 1e-5f);
    CHECK_NEAR(size({0, 0, 0, 0, 1, 0, 0, 0, 1}), 0.0f, 0.0f);
}

// A turned placement of a shared run: its sprites are as large as those of a run of its own. An even stretch and file flags
// 0x4 leave nothing to change.
CM_TEST(fxsim, a_turned_placement_has_the_size_of_its_own_run) {
    const float turn[9] = {0, 0, 3, 0, 3, 0, -3, 0, 0};   // lies on its side, three times as large
    for (int kind : {0, 1, 2}) {
        fxsim::SimInput in = steady(0.05f, 2.0f);
        for (auto& s : in.emitters[0].e.scaleInitial) s[0] = 1, s[1] = 2;
        in.emitters[0].e.flags = kind == 1 ? 0x4 : 0;
        const float long_x[9] = {4, 0, 0, 0, 1, 0, 0, 0, 1}, even[9] = {2, 0, 0, 0, 2, 0, 0, 0, 2};
        std::copy_n(kind == 2 ? even : long_x, 9, in.emitters[0].joint);
        in.emitters[0].jointScale = fxsim::joint_scale(in.emitters[0].joint, in.emitters[0].e);
        fxsim::Sim shared(in, 5), own(in, 5);
        float joint[9];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) {
                joint[r * 3 + c] = 0;
                for (int k = 0; k < 3; ++k) joint[r * 3 + c] += turn[r * 3 + k] * in.emitters[0].joint[k * 3 + c];
            }
        own.set_joint(0, {0, 0, 0}, joint);
        run(shared, 1.0f, 1.0f / 30.0f), run(own, 1.0f, 1.0f / 30.0f);
        const auto turned = shared.turned(turn);
        CHECK_EQ(turned.size(), size_t{kind == 0});
        const float by = turned.empty() ? 1.0f : turned[0].size;
        CHECK_EQ(own.frame().particles.size(), shared.frame().particles.size());
        for (size_t i = 0; i < own.frame().particles.size(); ++i) {
            const float seen = shared.frame().particles[i].size[0] * by * 3;   // the placement makes it three times as large
            CHECK_NEAR(seen, own.frame().particles[i].size[0] * (kind == 1 ? 3.0f : 1.0f), 1e-3f);
        }
    }
}

// ---- the emitter's own speed ----

namespace {
/// An emitter that gives its particles @p share of its speed, and nothing else moves them.
fxsim::SimInput giving(float share, uint32_t flags = 0, float period = 0.02f) {
    fxsim::SimInput in = steady(period, 1.0f);
    in.emitters[0].e.flags = flags;
    in.emitters[0].e.extra.velocityInherit[0] = in.emitters[0].e.extra.velocityInherit[1] = share;
    return in;
}
float speed_of(fx::Vec3 v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }
fx::Vec3 mean_speed(const fxsim::Sim& s) {
    fx::Vec3 v;
    const auto& ps = s.frame().particles;
    for (const auto& p : ps) v.x += p.vel.x / float(ps.size()), v.y += p.vel.y / float(ps.size()), v.z += p.vel.z / float(ps.size());
    return v;
}
float fastest(const fxsim::Sim& s) {
    float most = 0;
    for (const auto& p : s.frame().particles) most = std::max(most, speed_of(p.vel));
    return most;
}
} // namespace

// A new particle goes on with its share of the emitter's speed, along the world, whatever way the bone is turned and however
// large it is, in either space.
CM_TEST(fxsim, new_particles_take_a_share_of_the_emitters_speed) {
    for (const uint32_t flags : {0u, 0x4u}) {
        fxsim::Sim s(giving(0.5f, flags), 1);
        const float m[9] = {0, -2, 0, 6, 0, 0, 0, 0, 2};
        for (int i = 0; i <= 30; ++i) {
            s.set_joint(0, {200.0f * float(i) / 60, 0, -60.0f * float(i) / 60}, m);
            s.step(1.0f / 60);
        }
        const fx::Vec3 v = s.frame().particles.back().vel;
        CHECK_NEAR(v.x, 100.0f, 0.05f);
        CHECK_NEAR(v.y, 0.0f, 0.05f);
        CHECK_NEAR(v.z, -30.0f, 0.05f);
        // It stands again: so do the new ones.
        s.step(1.0f / 60), s.step(1.0f / 60);
        CHECK_NEAR(speed_of(s.frame().particles.back().vel), 0.0f, 1e-3f);
    }
    fxsim::Sim none(giving(0), 1);
    for (int i = 0; i <= 30; ++i) none.set_joint(0, {float(i), 0, 0}, kIdentity), none.step(1.0f / 60);
    CHECK_NEAR(fastest(none), 0.0f, 0.0f);
}

// What hangs off a bone that turns goes with it: the speed is the emitter's place, not the bone's.
CM_TEST(fxsim, the_emitters_own_place_counts_for_its_speed) {
    fxsim::SimInput in = giving(1);
    in.emitters[0].e.hasTransform = true;
    in.emitters[0].e.transform[3] = 50;
    fxsim::Sim s(in, 1);
    for (int i = 0; i <= 60; ++i) {
        const float a = 2.0f * float(i) / 60, c = std::cos(a), n = std::sin(a);   // two radians a second
        const float m[9] = {c, -n, 0, n, c, 0, 0, 0, 1};
        s.set_joint(0, {7, 8, 9}, m);
        s.step(1.0f / 60);
    }
    CHECK_NEAR(speed_of(s.frame().particles.back().vel), 100.0f, 0.5f);
}

// The share lies between the file's two numbers, and one group has one.
CM_TEST(fxsim, a_group_shares_one_share) {
    fxsim::SimInput in = giving(0, 0, 0.05f);
    in.emitters[0].e.extra.velocityInherit[0] = 0.2f, in.emitters[0].e.extra.velocityInherit[1] = 0.8f;
    in.emitters[0].e.spawnGroupSize[0] = in.emitters[0].e.spawnGroupSize[1] = 4;
    fxsim::Sim s(in, 3);
    for (int i = 0; i <= 60; ++i) s.set_joint(0, {5.0f * float(i), 0, 0}, kIdentity), s.step(1.0f / 60);
    const auto& ps = s.frame().particles;
    float low = 1e9f, high = 0;
    for (size_t i = 8; i + 3 < ps.size(); i += 4) {
        for (size_t k = 1; k < 4; ++k) CHECK_NEAR(ps[i + k].vel.x, ps[i].vel.x, 1e-4f);
        low = std::min(low, ps[i].vel.x), high = std::max(high, ps[i].vel.x);
    }
    CHECK(low >= 0.2f * 300 - 0.1f && high <= 0.8f * 300 + 0.1f && high > low + 30);
}

// The ground passes under a body that walks in place: it goes on over it, and what is let go stays with the ground.
CM_TEST(fxsim, a_body_that_walks_in_place_has_the_speed_of_its_way) {
    fxsim::Sim s(giving(0.5f), 1);
    for (int i = 0; i < 40; ++i) s.drift({0, 4, 0}), s.step(1.0f / 60);
    CHECK_NEAR(s.frame().particles.back().vel.y, -0.5f * 240, 0.05f);
}

// Where it was put, it did not go: nothing flies off. Not in the first step, not when a body is set down elsewhere, not when a
// clip begins anew (it goes on as before), and not on a jump nobody told of.
CM_TEST(fxsim, an_emitter_that_jumps_throws_nothing) {
    const auto go = [](fxsim::Sim& s, float x, fxsim::Came came = fxsim::Came::Moving) {
        s.set_joint(0, {x, 0, 0}, kIdentity);
        s.step(1.0f / 60, came);
    };
    fxsim::Sim first(giving(1, 0, 0.001f), 1);
    go(first, 700);
    CHECK_NEAR(fastest(first), 0.0f, 0.0f);

    fxsim::Sim put(giving(1), 1);
    for (int i = 0; i < 30; ++i) go(put, float(i));
    go(put, 400, fxsim::Came::Put);
    for (int i = 0; i < 30; ++i) go(put, 400 + float(i));
    CHECK_NEAR(fastest(put), 60.0f, 0.05f);

    fxsim::Sim again(giving(1), 1);   // one unit a step, back to the start after thirty
    for (int i = 0; i < 120; ++i) go(again, float(i % 30), i && i % 30 == 0 ? fxsim::Came::Again : fxsim::Came::Moving);
    CHECK_NEAR(fastest(again), 60.0f, 0.05f);
    CHECK_NEAR(again.frame().particles.back().vel.x, 60.0f, 0.05f);

    for (const float far_off : {90.0f, 5000.0f}) {   // inside a clip
        fxsim::Sim jump(giving(1), 1);
        for (int i = 0; i < 90; ++i) go(jump, float(i) + (i >= 45 ? far_off : 0));
        CHECK(fastest(jump) < 60.1f);
    }
}

// The same way in the same time at any picture rate gives the same speed, along a line and in a circle; a long frame that is
// not caught up does not make it faster.
CM_TEST(fxsim, the_speed_given_on_does_not_go_by_the_picture_rate) {
    std::vector<float> line, circle;
    for (const int rate : {30, 60, 144}) {
        fxsim::Sim a(giving(0.5f), 1), b(giving(0.5f), 1);
        const float dt = 1.0f / float(rate);
        for (int i = 0; i <= 2 * rate; ++i) {
            const float t = float(i) * dt;
            a.set_joint(0, {240 * t, 0, 0}, kIdentity), a.step(dt);
            b.set_joint(0, {40 * std::cos(5 * t), 40 * std::sin(5 * t), 0}, kIdentity), b.step(dt);
        }
        line.push_back(mean_speed(a).x);
        float mean = 0;
        for (const auto& p : b.frame().particles) mean += speed_of(p.vel) / float(b.frame().particles.size());
        circle.push_back(mean);
    }
    for (const float v : line) CHECK_NEAR(v, 120.0f, 0.1f);
    for (const float v : circle) CHECK_NEAR(v, 100.0f, 0.7f);
    fxsim::Sim slow(giving(0.5f), 1);
    for (int i = 0; i < 40; ++i) slow.set_joint(0, {240 * 0.1f * float(i), 0, 0}, kIdentity), slow.step(0.05f, fxsim::Came::Moving, 0.1f);
    CHECK_NEAR(slow.frame().particles.back().vel.x, 120.0f, 0.1f);
}

// ---- more and fewer particles in the wind and with speed ----

namespace {
/// An emitter with @p flags that makes @p e0 times its particles at a speed of @p s0, @p e1 times at @p s1.
fxsim::SimInput fed(uint32_t flags, float s0, float s1, float e0, float e1, float period = 0.01f) {
    fxsim::SimInput in = steady(period, 1000);
    ParticleEmitterCPU& e = in.emitters[0].e;
    e.emitterFlags = flags;
    e.spawnWindSpeed[0] = s0, e.spawnWindSpeed[1] = s1, e.spawnWindEmit[0] = e0, e.spawnWindEmit[1] = e1;
    return in;
}
/// What it makes in @p seconds in a wind of @p wind while it goes at @p speed.
size_t made(const fxsim::SimInput& in, float wind, float speed, float seconds = 2, int rate = 60) {
    fxsim::Sim s(in, 1, false);
    s.set_wind({wind, 0, 0});
    const int n = static_cast<int>(std::lround(seconds * float(rate)));
    s.step(2e-3f);
    for (int i = 1; i <= n; ++i) s.set_joint(0, {speed * float(i) / float(rate), 0, 0}, kIdentity), s.step(1.0f / float(rate));
    return s.frame().particles.size();
}
bool about(size_t n, float want) { return std::fabs(float(n) - want) <= 2 + 0.01f * want; }
} // namespace

CM_TEST(fxsim, the_factor_goes_from_one_speed_to_the_other) {
    ParticleEmitterCPU e = fed(fxsim::kWindFed, 100, 300, 0.5f, 2.5f).emitters[0].e;
    CHECK_NEAR(fxsim::spawn_factor(e, 0), 0.5f, 1e-6f);      // held below
    CHECK_NEAR(fxsim::spawn_factor(e, 100), 0.5f, 1e-6f);
    CHECK_NEAR(fxsim::spawn_factor(e, 200), 1.5f, 1e-6f);
    CHECK_NEAR(fxsim::spawn_factor(e, 300), 2.5f, 1e-6f);
    CHECK_NEAR(fxsim::spawn_factor(e, 9000), 2.5f, 1e-6f);   // and above
    std::swap(e.spawnWindSpeed[0], e.spawnWindSpeed[1]);     // the pairs may run the other way
    CHECK_NEAR(fxsim::spawn_factor(e, 9000), 0.5f, 1e-6f);
    e.spawnWindSpeed[0] = e.spawnWindSpeed[1] = 200;         // a step
    CHECK_NEAR(fxsim::spawn_factor(e, 200), 0.5f, 1e-6f);
    CHECK_NEAR(fxsim::spawn_factor(e, 200.5f), 2.5f, 1e-6f);
    e.spawnWindEmit[0] = -1, e.spawnWindEmit[1] = std::numeric_limits<float>::quiet_NaN();
    CHECK_EQ(fxsim::spawn_factor(e, 0), 0.0f);
    CHECK_EQ(fxsim::spawn_factor(e, 300), 0.0f);
}

// 100 a second as the file has it. Each flag listens to its own speed only, both together to the sum.
CM_TEST(fxsim, wind_and_speed_change_how_many_come) {
    const fxsim::SimInput wind = fed(fxsim::kWindFed, 0, 200, 0, 2), own = fed(fxsim::kSpeedFed, 0, 200, 0, 2),
                          both = fed(fxsim::kWindFed | fxsim::kSpeedFed, 0, 200, 0, 2), none = fed(0, 0, 200, 0, 2);
    CHECK_EQ(made(wind, 0, 150), size_t(0));
    CHECK(about(made(wind, 100, 0), 200));
    CHECK(about(made(wind, 900, 0), 400));
    CHECK_EQ(made(own, 150, 0), size_t(0));
    CHECK(about(made(own, 0, 100), 200));
    CHECK(about(made(own, 0, 900), 400));
    CHECK(about(made(both, 50, 100), 300));
    CHECK(about(made(both, 0, 0), 0));
    CHECK(about(made(none, 100, 100), 200));   // without a flag the numbers mean nothing
    // One that shows only at rest.
    CHECK(about(made(fed(fxsim::kSpeedFed, 0, 50, 1, 0), 0, 0), 200));
    CHECK(made(fed(fxsim::kSpeedFed, 0, 50, 1, 0), 0, 60) <= 1);
}

// The size of a group stays; and it is no chance: they come evenly.
CM_TEST(fxsim, the_rate_changes_not_the_group) {
    fxsim::SimInput in = fed(fxsim::kWindFed, 0, 100, 0, 0.5f, 0.1f);
    in.emitters[0].e.spawnGroupSize[0] = in.emitters[0].e.spawnGroupSize[1] = 6;
    fxsim::Sim s(in, 1, false);
    s.set_wind({100, 0, 0});
    std::vector<int> at;
    for (int i = 0; i < 120; ++i) {
        const size_t before = s.frame().particles.size();
        s.step(1.0f / 60);
        const size_t more = s.frame().particles.size() - before;
        CHECK(more == 0 || more == 6);
        if (more) at.push_back(i);
    }
    CHECK(at.size() == 9 || at.size() == 10);
    for (size_t i = 1; i < at.size(); ++i) CHECK(at[i] - at[i - 1] >= 11 && at[i] - at[i - 1] <= 13);
}

CM_TEST(fxsim, a_burst_waits_for_the_wind) {
    fxsim::SimInput in = fed(fxsim::kWindFed | 0x8, 100, 200, 0, 5);
    in.emitters[0].e.spawnGroupSize[0] = in.emitters[0].e.spawnGroupSize[1] = 7;
    fxsim::Sim s(in, 1, false);
    s.set_wind({50, 0, 0});
    run(s, 0.5f, 1.0f / 60);
    CHECK(s.frame().particles.empty() && s.moving([](uint64_t) { return true; }));
    s.set_wind({180, 0, 0});
    run(s, 0.5f, 1.0f / 60);
    CHECK_EQ(s.frame().particles.size(), size_t(7));   // once, and as many as the file says
}

CM_TEST(fxsim, the_number_does_not_go_by_the_picture_rate) {
    for (const int rate : {30, 60, 144}) {
        CHECK(about(made(fed(fxsim::kWindFed, 50, 250, 0.2f, 3), 170, 0, 2, rate), 376));
        CHECK(about(made(fed(fxsim::kSpeedFed, 50, 250, 0, 3), 0, 170, 2, rate), 360));
    }
}

// Put elsewhere, or a clip that begins anew: nothing comes for the way it did not go.
CM_TEST(fxsim, a_jump_is_no_speed) {
    for (const fxsim::Came came : {fxsim::Came::Put, fxsim::Came::Again}) {
        fxsim::Sim s(fed(fxsim::kSpeedFed, 0, 10000, 0, 1000), 1, false);
        s.set_wind({0, 0, 0});
        for (int i = 0; i < 20; ++i) s.step(1.0f / 60);
        s.set_joint(0, {900, 0, 0}, kIdentity);
        s.step(1.0f / 60, came);
        for (int i = 0; i < 20; ++i) s.step(1.0f / 60);
        CHECK(s.frame().particles.empty());
    }
    // A walk in place counts as a way.
    fxsim::Sim walk(fed(fxsim::kSpeedFed, 0, 200, 0, 2), 1, false);
    walk.set_wind({0, 0, 0});
    for (int i = 0; i < 60; ++i) walk.drift({0, 100.0f / 60, 0}), walk.step(1.0f / 60);
    CHECK(about(walk.frame().particles.size(), 100));
}

// Nobody told it of a wind: the rate in the file, as the exports have it. And an emitter without the flags never notices.
CM_TEST(fxsim, others_keep_their_rate_and_their_dice) {
    fxsim::Sim plain(steady(0.01f, 1000), 5), told(steady(0.01f, 1000), 5), file(fed(fxsim::kWindFed | fxsim::kSpeedFed, 0, 1, 0, 9), 5);
    told.set_wind({700, 0, 0}), told.set_filled(true);
    for (int i = 0; i < 90; ++i)
        for (auto* s : {&plain, &told, &file}) s->set_joint(0, {float(i), 0, 0}, kIdentity), s->step(1.0f / 60);
    CHECK(same_frames(plain, told));
    CHECK(same_frames(plain, file));
    CHECK(!plain.frame().particles.empty());
    const auto says = [](const fxsim::Sim& s) {
        const auto all = s.approximations();
        return std::any_of(all.begin(), all.end(), [](const std::string& a) { return a.find("run at the rate in the file") != std::string::npos; });
    };
    CHECK(says(file) && !says(plain) && !says(told));
}

CM_TEST(fxsim, a_storm_stays_under_the_cap) {
    fxsim::Sim s(fed(fxsim::kWindFed, 0, 100, 0, 1000, 0.001f), 1, false);
    s.set_wind({1e9f, 0, 0});
    for (int i = 0; i < 20; ++i) s.step(1.0f / 30);
    CHECK_EQ(s.frame().particles.size(), size_t(0));   // no such wind
    s.set_wind({5000, 0, 0});
    for (int i = 0; i < 20; ++i) s.step(1.0f / 30);
    CHECK_EQ(s.frame().particles.size(), fxsim::kMaxParticles);
    CHECK(s.dropped() > 0);
}

// A model on its own is not left empty for want of wind; one emitter that shows by itself is enough to leave it as it is.
CM_TEST(fxsim, a_preview_is_not_left_empty) {
    fxsim::SimInput in = fed(fxsim::kSpeedFed, 0, 100, 0, 1);
    fxsim::Sim s(in, 1, false);
    const auto any = [](uint64_t) { return true; };
    s.set_wind({0, 0, 0});
    run(s, 1, 1.0f / 60);
    CHECK(s.frame().particles.empty() && !s.filled() && !s.moving(any));   // as in the game
    s.set_filled(true);
    run(s, 1, 1.0f / 60);
    CHECK(s.filled() && about(s.frame().particles.size(), 100) && s.moving(any));
    s.set_filled(false);   // a clip plays
    const size_t n = s.frame().particles.size();
    run(s, 1, 1.0f / 60);
    CHECK_EQ(s.frame().particles.size(), n);
    fxsim::EmitterIn other = steady(0.1f, 1).emitters[0];
    in.emitters.push_back(other);
    fxsim::Sim two(in, 1, false);
    two.set_wind({0, 0, 0}), two.set_filled(true);
    run(two, 1, 1.0f / 60);
    CHECK(!two.filled());
    for (const auto& p : two.frame().particles) CHECK_EQ(int(p.emitter), 1);
    in.emitters[1].hidden = true;   // one that does not show is no help
    fxsim::Sim hid(in, 1, false);
    hid.set_wind({0, 0, 0}), hid.set_filled(true);
    run(hid, 1, 1.0f / 60);
    CHECK(hid.filled() && !hid.frame().particles.empty());
    // Wound to a moment, it is as it was there.
    fxsim::Sim there(in, 1, false);
    there.set_wind({0, 0, 0}), there.set_filled(true);
    fxsim::seek(there, in, 1, 1.0f / 60, 1);
    CHECK_EQ(there.frame().particles.size(), hid.frame().particles.size());
}

// ---- the wind carries what flies ----

namespace {
/// One emitter that the wind pushes @p share of 255 as hard as it is fast; @p flags of the file.
fxsim::SimInput windy(int share, uint32_t flags = 0, float drag = 0) {
    fxsim::SimInput in = steady(0.05f, 100);
    in.emitters[0].e.windInfluence = static_cast<uint8_t>(share);
    in.emitters[0].e.flags |= flags;
    in.emitters[0].e.drag = drag;
    return in;
}
/// Where the oldest particle of @p s is, as placement @p world (row-major) of the run shows it on the map.
fx::Vec3 on_map(const fxsim::Sim& s, const float world[9]) {
    const fxsim::Particle& p = s.frame().particles.front();
    const auto turned = s.turned(world);
    const fx::Vec3 a = p.emitter < turned.size() ? turned[p.emitter].pos(p) : p.pos;
    return {world[0] * a.x + world[1] * a.y + world[2] * a.z, world[3] * a.x + world[4] * a.y + world[5] * a.z,
            world[6] * a.x + world[7] * a.y + world[8] * a.z};
}
float apart(fx::Vec3 a, fx::Vec3 b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); }
} // namespace

// It is a push, not a speed to reach. What the wind's direction has along the particle's own way is taken off.
CM_TEST(fxsim, the_push_of_the_wind) {
    const fx::Vec3 way{0.6f, 0.8f, 0};
    const auto is = [](fx::Vec3 a, fx::Vec3 b) { return apart(a, b) < 1e-4f; };
    CHECK(is(fxsim::wind_pull(way, 50, {}), {30, 40, 0}));                  // one that stands: all of it
    CHECK(is(fxsim::wind_pull(way, 50, {0, 0, 7}), {30, 40, 0}));           // one that goes across it too
    CHECK(is(fxsim::wind_pull(way, 50, {6, 8, 0}), {29.4f, 39.2f, 0}));     // along it: one less
    CHECK(is(fxsim::wind_pull(way, 50, {6000, 8000, 0}), {29.4f, 39.2f, 0}));   // however fast it is
    CHECK(is(fxsim::wind_pull(way, 50, {-6, -8, 0}), {29.4f, 39.2f, 0}));
    CHECK(is(fxsim::wind_pull(way, 0.9f, {6, 8, 0}), {}));                  // too weak to outdo that
    CHECK(is(fxsim::wind_pull(way, 0.9f, {8, -6, 0}), {0.54f, 0.72f, 0}));
}

CM_TEST(fxsim, the_wind_carries_particles_by_their_share) {
    const auto gone = [](const fxsim::SimInput& in, fx::Vec3 wind) {
        fxsim::Sim still(in, 3, false), blown(in, 3, false);
        still.set_wind({}), blown.set_wind(wind);
        run(still, 1.05f, 1.0f / 60), run(blown, 1.05f, 1.0f / 60);
        const fx::Vec3 a = still.frame().particles.front().pos, b = blown.frame().particles.front().pos;
        return fx::Vec3{b.x - a.x, b.y - a.y, b.z - a.z};
    };
    CHECK(apart(gone(windy(255), {0, 200, 0}), {0, 100, 0}) < 2.5f);   // half of 200 in the first second
    CHECK(apart(gone(windy(51), {0, 200, 0}), {0, 20, 0}) < 1.5f);
    CHECK(gone(windy(255, 0, 2), {0, 200, 0}).y < 65);                 // drag holds it back
    CHECK_NEAR(gone(windy(255), {0, 120, 160}).z, 80.0f, 2.5f);
    CHECK_EQ(gone(windy(255, fxsim::kLevelWind), {0, 120, 160}).z, 0.0f);   // it may not lift some
    CHECK_NEAR(gone(windy(255, fxsim::kLevelWind), {0, 120, 160}).y, 60.0f, 2.5f);
}

// The rest stays to the bit, whatever blows. And no wind told: nothing blows, as the exports have it.
CM_TEST(fxsim, without_a_share_nothing_is_carried) {
    for (const bool shared : {false, true}) {
        fxsim::Sim still(windy(0), 5), blown(windy(0), 5), untold(windy(255), 5), calm(windy(255), 5);
        blown.set_shared(shared), calm.set_shared(shared);
        blown.set_wind({300, -200, 90}), calm.set_wind({});
        for (int i = 0; i < 90; ++i)
            for (auto* s : {&still, &blown, &untold, &calm}) s->step(1.0f / 60);
        CHECK(!still.frame().particles.empty());
        CHECK(same_frames(still, blown));
        CHECK(same_frames(still, untold));
        CHECK(same_frames(still, calm));
        CHECK(blown.turned(kIdentity).empty() && !blown.blown().any());
    }
}

// Particles that are kept in their bone's space, on one that is turned and stretched, go with the wind of the world.
CM_TEST(fxsim, the_wind_blows_the_same_on_a_turned_bone) {
    const float turn[9] = {0, -3, 0, 3, 0, 0, 0, 0, 3};
    for (const uint32_t flags : {0u, 0x4u}) {
        fxsim::Sim still(windy(255, flags), 3, false), blown(windy(255, flags), 3, false);
        still.set_wind({}), blown.set_wind({200, 0, 0});
        for (auto* s : {&still, &blown}) s->set_joint(0, {10, 20, 30}, turn), run(*s, 1.05f, 1.0f / 60);
        const fx::Vec3 a = still.frame().particles.front().pos, b = blown.frame().particles.front().pos;
        CHECK(apart({b.x - a.x, b.y - a.y, b.z - a.z}, {100, 0, 0}) < 3);
    }
}

CM_TEST(fxsim, some_age_faster_in_the_wind) {
    fxsim::SimInput in = windy(0, fxsim::kAgesInWind);
    ParticleEmitterCPU& e = in.emitters[0].e;
    e.lifetime[0] = e.lifetime[1] = 2;
    e.scaleInitial[0][0] = e.scaleInitial[0][1] = 1, e.scaleChange[0][0] = e.scaleChange[0][1] = 10;
    e.scaleCurve = {{0.0f, 1.0f}, {1.0f, 1.0f}};
    fxsim::Sim still(in, 1, false), blown(in, 1, false);
    still.set_wind({}), blown.set_wind({0, 1000, 0});
    run(still, 0.5f, 1.0f / 60), run(blown, 0.5f, 1.0f / 60);
    const auto &a = still.frame().particles.front(), &b = blown.frame().particles.front();
    CHECK_NEAR(b.age, 2 * a.age, 1e-3f);
    CHECK_EQ(a.size[0], b.size[0]);   // they grow by the clock
    run(still, 3.5f, 1.0f / 60), run(blown, 3.5f, 1.0f / 60);
    CHECK_NEAR(float(blown.frame().particles.size()), float(still.frame().particles.size()) / 2, 1.5f);
}

CM_TEST(fxsim, the_push_does_not_go_by_the_picture_rate) {
    for (const uint32_t flags : {0u, 0x4u})
        for (const bool shared : {false, true}) {
            std::vector<float> way;
            for (const int rate : {30, 60, 144}) {
                fxsim::SimInput in = windy(128, flags, 1);
                in.emitters[0].e.lifetime[0] = in.emitters[0].e.lifetime[1] = 1.5f;
                fxsim::Sim s(in, 1, false);
                s.set_shared(shared);
                s.set_wind({0, 300, 0});
                float sum = 0;
                size_t n = 0;
                for (int i = 0; i < 6 * rate; ++i) {
                    s.step(1.0f / float(rate));
                    if (i < 2 * rate) continue;
                    const auto turned = s.turned(kIdentity);
                    for (const auto& p : s.frame().particles) sum += turned.empty() ? p.pos.y : turned[0].pos(p).y, ++n;
                }
                way.push_back(sum / float(n));
            }
            CHECK(way[1] > 40);
            CHECK_NEAR(way[0], way[1], 0.04f * way[1]);
            CHECK_NEAR(way[2], way[1], 0.04f * way[1]);
        }
}

// Placements that stand turned differently and in other sizes share one run: the wind of the map blows one way for all.
CM_TEST(fxsim, the_wind_blows_one_way_for_all_placements) {
    const float turns[4][9] = {{1, 0, 0, 0, 1, 0, 0, 0, 1}, {0, -1, 0, 1, 0, 0, 0, 0, 1}, {0, 0, 2, 0, 2, 0, -2, 0, 0}, {-0.5f, 0, 0, 0, -0.5f, 0, 0, 0, 0.5f}};
    const fx::Vec3 wind{160, 0, 120};
    for (const uint32_t flags : {0u, 0x4u, fxsim::kLevelWind, 0x4u | fxsim::kLevelWind}) {
        fxsim::Sim still(windy(255, flags), 3, false), blown(windy(255, flags), 3, false), own(windy(255, flags), 3, false);
        for (auto* s : {&still, &blown}) s->set_shared(true);
        still.set_wind({}), blown.set_wind(wind), own.set_wind(wind);
        for (auto* s : {&still, &blown, &own}) run(*s, 1.05f, 1.0f / 60);
        for (const auto& t : turns) {
            const fx::Vec3 a = on_map(still, t), b = on_map(blown, t), way{b.x - a.x, b.y - a.y, b.z - a.z};
            fx::Vec3 want{80, 0, 60};
            if (flags == fxsim::kLevelWind) want.z = 0;                                                 // the world's upright
            if (flags == (0x4u | fxsim::kLevelWind)) t[2] != 0 ? want.x = 0 : want.z = 0;               // the bone's own
            CHECK(apart(way, want) < 2.5f);
        }
        CHECK(apart(on_map(blown, turns[0]), own.frame().particles.front().pos) < 1e-2f);   // as a run of its own
        const auto& box = blown.blown();
        CHECK(box.any() && box.lo.x == 0);
        for (const auto& p : blown.frame().particles) CHECK(p.blown.x <= box.hi.x && p.blown.z <= box.hi.z);
        blown.calm();
        CHECK(apart(on_map(blown, turns[1]), on_map(still, turns[1])) < 1e-4f);
    }
}

// ---- the chance of a burst ----

CM_TEST(fxsim, a_burst_goes_by_its_chance) {
    using fxsim::Luck;
    const auto burst = [](float chance) {
        fxsim::SimInput in = fed(0x8, 0, 0, 1, 1);
        in.emitters[0].e.spawnProbability = chance;
        in.emitters[0].e.spawnGroupSize[0] = in.emitters[0].e.spawnGroupSize[1] = 3;
        return in;
    };
    const auto fires = [&](float chance, Luck luck, int steps) {
        int n = 0;
        for (uint32_t seed = 1; seed <= 1000; ++seed) {
            fxsim::Sim s(burst(chance), 1, false);
            s.set_luck(luck, seed);
            for (int i = 0; i < steps; ++i) s.step(1.0f / 60);
            n += !s.frame().particles.empty();
        }
        return n;
    };
    CHECK_EQ(fires(25, Luck::Sure, 1), 1000);
    CHECK_NEAR(float(fires(25, Luck::Dice, 60)), 250.0f, 45.0f);   // one throw, however long it runs
    CHECK_EQ(fires(100, Luck::Dice, 1), 1000);
    CHECK_EQ(fires(0, Luck::Dice, 9), 0);
    CHECK_EQ(fires(0, Luck::UntilSeen, 9), 0);
    CHECK_NEAR(float(fires(25, Luck::UntilSeen, 1)), 250.0f, 45.0f);
    CHECK_EQ(fires(25, Luck::UntilSeen, 60), 1000);                // a preview is not left empty
    const auto any = [](uint64_t) { return true; };
    fxsim::Sim never(burst(0), 1, false), sure(burst(0), 1, false);
    never.set_luck(Luck::UntilSeen);
    CHECK(!never.moving(any) && sure.moving(any));
    // Each time its bone shows there is another throw. The same seed throws the same, also after a jump in time.
    fxsim::Sim s(burst(50), 1, false);
    s.set_luck(Luck::Dice, 7);
    std::vector<bool> came;
    for (int k = 0; k < 40; ++k) {
        const size_t before = s.frame().particles.size();
        s.set_hidden(0, true), s.step(1.0f / 60), s.set_hidden(0, false), s.step(1.0f / 60);
        came.push_back(s.frame().particles.size() > before);
    }
    const auto many = std::count(came.begin(), came.end(), true);
    CHECK(many > 8 && many < 32);
    fxsim::Sim there(burst(50), 1, false), then(burst(50), 1, false);
    there.set_luck(Luck::Dice, 3), then.set_luck(Luck::Dice, 3);
    then.step(0.5f);
    for (int i = 0; i < 3; ++i) fxsim::seek(there, burst(50), 1, 0.5f, 0.5f);
    CHECK_EQ(there.frame().particles.size(), then.frame().particles.size());
}

// Something else shows, or will: the burst that missed is left out, as in the game. The others keep their dice.
CM_TEST(fxsim, a_missed_burst_leaves_the_rest_alone) {
    fxsim::SimInput in = steady(0.5f, 10);
    in.emitters.push_back(in.emitters[0]);
    in.emitters[0].e.emitterFlags = 0x8;
    in.emitters[0].e.spawnProbability = 1e-4f;
    fxsim::Sim sure(in, 4, false), until(in, 4, false);
    until.set_luck(fxsim::Luck::UntilSeen, 2);
    run(sure, 2, 1.0f / 60), run(until, 2, 1.0f / 60);
    std::vector<fxsim::Particle> a, b = until.frame().particles;
    for (const auto& p : sure.frame().particles) if (p.emitter == 1) a.push_back(p);
    CHECK(a.size() < sure.frame().particles.size() && !a.empty());
    CHECK_EQ(a.size(), b.size());
    for (size_t i = 0; i < std::min(a.size(), b.size()); ++i) CHECK(b[i].emitter == 1 && a[i].pos.x == b[i].pos.x && a[i].age == b[i].age);
}

// A placement half as large goes half as far in the world for the same way in the model.
CM_TEST(fxsim, own_speed_is_that_in_the_world) {
    for (const float size : {0.5f, 1.0f, 2.0f}) {
        fxsim::Sim s(fed(fxsim::kSpeedFed, 0, 400, 0, 4), 1, false);
        s.set_wind({}), s.set_size(size);
        for (int i = 0; i <= 60; ++i) s.set_joint(0, {100 * float(i) / 60, 0, 0}, kIdentity), s.step(1.0f / 60);
        CHECK_NEAR(s.rate(0), size, 1e-2f);
    }
}

// An emitter that stands draws no number for it: its particles are those it always had.
CM_TEST(fxsim, a_resting_emitter_keeps_its_random_sequence) {
    fxsim::SimInput with = giving(0.5f), without = giving(0);
    for (auto* in : {&with, &without}) in->emitters[0].e.spawnShape = 4, in->emitters[0].e.spawnRadius[1] = 5;
    fxsim::Sim a(with, 7), b(without, 7);
    run(a, 1.0f, 1.0f / 30.0f), run(b, 1.0f, 1.0f / 30.0f);
    CHECK(same_frames(a, b));
}

// What a playhead says about how the bones came to where they are.
CM_TEST(fxsim, a_clips_playhead_tells_how_the_bones_came) {
    using fxsim::Came;
    fxsim::ClipWay way;
    CHECK(way.at(1, 0.5, 0.02) == Came::Put);         // the first
    CHECK(way.at(1, 0.52, 0.02) == Came::Moving);
    CHECK(way.at(1, 0.52, 0) == Came::Moving);        // stopped: it stands
    CHECK(way.at(1, 0.3, 0) == Came::Put);            // wound back
    CHECK(way.at(1, 0.33, 0) == Came::Put);           // stepped by hand
    CHECK(way.at(1, 0.35, 0.02) == Came::Moving);
    CHECK(way.at(1, 0.01, 0.02) == Came::Again);      // round again
    CHECK(way.at(2, 0.01, 0.02) == Came::Again);      // another clip
    CHECK(way.at(2, 0.9, 0.02) == Came::Put);         // dragged while it plays
    CHECK(way.at(2, 1.9, 1.0) == Came::Put);          // nobody looked for a second
    CHECK(way.at(2, 1.8, -0.1) == Came::Put);         // the clock went back
    way.reset();
    CHECK(way.at(2, 1.8, 0.02) == Came::Put);
    CHECK(way.at(-1, 0, 0.02) == Came::Again);        // no clip any more
    CHECK(way.at(-1, 0, 0) == Came::Moving);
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

// File flags 0x4 keeps the emitter's own transform (both are in the client's matrix, 0x140acc3f0). A ball of radius 23, moved 500 along X by the transform, on a joint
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

// Sprite sizes take the scale of joint x transform (its first row), not the joint's alone.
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
    CHECK_NEAR(in.emitters[1].jointScale, 8.0f, 1e-4f);   // 8 x 1 x 1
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

// A beam's end that is put on a point of another body goes there, and only that end.
CM_TEST(fxsim, a_bolt_reaches_a_point_of_another_body) {
    ModelPreview m = beam_model();
    m.lightning[0].system = 9;
    m.lightning[0].nodes[0].bone = 11, m.lightning[0].nodes[1].bone = 12;
    fxsim::Lightning l(m, 1);
    CHECK_FALSE(l.tie(8, 12, 0));   // another system
    CHECK_FALSE(l.tie(9, 13, 0));   // no such node
    CHECK(l.tie(9, 12, 0));
    castlemist::granny::PoseXform there{};
    there.pos[0] = 300, there.lin[0] = there.lin[4] = there.lin[8] = 1;
    l.set_tied(0, there);
    l.step(0.1f);
    const auto r = ribbons_of(l, {0, 1, 0});
    CHECK_EQ(r.size(), size_t{1});
    float far_out = 0, high = 0;
    for (const auto& c : r.at(0)) far_out = std::max(far_out, c.pos.x), high = std::max(high, std::fabs(c.pos.z));
    CHECK_NEAR(far_out, 300, 1e-2f);
    CHECK(high < 6);   // no more than its width
}

// Of two bolts whose nodes have one name only the first goes, and of two systems of one name only the first counts.
CM_TEST(fxsim, only_the_first_node_of_a_name_is_tied) {
    ModelPreview m = beam_model();
    m.lightning[0].system = 9;
    m.lightning[0].nodes[0].bone = 11, m.lightning[0].nodes[1].bone = 12;
    LightningBoltCPU other = m.lightning[0];
    other.system = 10;
    LightningBoltCPU again = m.lightning[0];
    again.nodes[1].bone = 13;
    m.lightning = {m.lightning[0], m.lightning[0], other, again};
    fxsim::Lightning l(m, 1, true);
    CHECK_FALSE(l.tie(9, 13, 0));
    CHECK(l.tie(9, 12, 0));
    castlemist::granny::PoseXform there{};
    there.pos[0] = 300, there.lin[0] = there.lin[4] = there.lin[8] = 1;
    l.set_tied(0, there);
    l.step(0.01f);   // one strike of each
    int reach = 0;
    const auto r = ribbons_of(l, {0, 1, 0});
    CHECK_EQ(r.size(), size_t{4});
    for (const auto& band : r) reach += std::ranges::any_of(band, [](const auto& c) { return c.pos.x > 299; });
    CHECK_EQ(reach, 1);
}

namespace {
/// Two anchors 10 apart, a band every 5 units, points that live half a second.
ModelPreview streak_model() {
    ModelPreview m;
    m.materials.resize(1);
    ModelJoint a, b;
    a.name = "a";
    b.name = "b";
    m.joints = {a, b};
    StreakAnchorCPU x;
    x.lifetime = 0.5f;
    x.falloff = 1;
    x.colorStart = x.colorEnd = 0xffff0000;   // red
    x.boneJoint = 0, x.bone = 1;
    StreakAnchorCPU y = x;
    y.boneJoint = 1, y.bone = 2, y.texV = 1;
    m.streakAnchors = {x, y};
    StreakCPU s;
    s.anchorIndices = {0, 1};
    s.spawnDist = 5, s.texScale = 100;
    s.bone = 3;
    m.streaks = {s};
    return m;
}
std::vector<fxsim::BoltCorner> band_of(const fxsim::Streaks& s) {
    std::vector<fxsim::BoltCorner> out;
    s.ribbons({0, -1, 0}, [&](uint32_t, const std::vector<fxsim::BoltCorner>& c) { out.insert(out.end(), c.begin(), c.end()); });
    return out;
}
}  // namespace

// A streak is the band its two points have swept, as wide as they are apart. It dies out when they rest.
CM_TEST(fxsim, a_streak_lies_where_its_points_went) {
    fxsim::Streaks s(streak_model());
    CHECK_FALSE(s.empty());
    std::vector<castlemist::granny::PoseXform> at(2);
    at[1].pos[2] = 10;
    const auto place = [](float x) { return std::array<float, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, 0, 0, 1}; };
    s.set_joints(at, place(0));
    s.step(0.01f);
    CHECK(band_of(s).empty());   // nothing has moved yet
    for (int i = 1; i <= 20; ++i) s.set_joints(at, place(float(i) * 5)), s.step(0.01f);
    const auto band = band_of(s);
    CHECK(band.size() >= 6 * 15);
    float lo = 1e9f, hi = -1e9f, seen = 0;
    for (const auto& c : band) {
        lo = std::min(lo, c.pos.x), hi = std::max(hi, c.pos.x);
        seen = std::max(seen, c.colour[3]);
        CHECK(std::fabs(c.pos.z) < 1e-3f || std::fabs(c.pos.z - 10) < 1e-3f);   // on one of the two points' ways
        CHECK_NEAR(c.v, c.pos.z / 10, 1e-4f);
        CHECK_NEAR(c.colour[0], 1.f, 1e-4f);
    }
    CHECK(lo < 10);
    CHECK_NEAR(hi, 100, 0.1f);
    CHECK(seen > 0.5f && seen <= 1);
    for (int i = 0; i < 60; ++i) s.step(0.01f);   // the points rest
    CHECK(band_of(s).empty());
    // A hidden one leaves nothing.
    fxsim::Streaks none(streak_model());
    none.set_hidden([](uint64_t bone) { return bone == 3; });
    for (int i = 0; i <= 20; ++i) none.set_joints(at, place(float(i) * 5)), none.step(0.01f);
    CHECK(band_of(none).empty());
    ModelPreview one = streak_model();
    one.streaks[0].anchorIndices = {0};
    CHECK(fxsim::Streaks(one).empty());
}

// The ground passes under a body that moves in place: what its effects left behind goes along with it, what belongs
// to the bone stays there.
CM_TEST(fxsim, what_is_left_behind_goes_with_the_ground) {
    for (const uint32_t flags : {0u, 0x4u}) {
        fxsim::SimInput in = steady(0.1f, 1.0f);
        in.emitters[0].e.flags |= flags;
        fxsim::Sim a(in, 1), b(in, 1);
        run(a, 0.5f, 0.05f), run(b, 0.5f, 0.05f);
        a.drift({3, -4, 0});
        CHECK(!a.frame().particles.empty());
        CHECK_EQ(a.frame().particles.size(), b.frame().particles.size());
        for (size_t i = 0; i < a.frame().particles.size(); ++i) {
            const auto &p = a.frame().particles[i], &q = b.frame().particles[i];
            CHECK_NEAR(p.pos.x - q.pos.x, flags ? 0.f : 3.f, 1e-4f);
            CHECK_NEAR(p.pos.y - q.pos.y, flags ? 0.f : -4.f, 1e-4f);
        }
    }
    // Ten steps of a walk: the trail lies along the way, the newest at the hand.
    fxsim::Sim s(steady(0.05f, 1.0f), 1);
    for (int i = 0; i < 10; ++i) s.step(0.05f), s.drift({0, 5, 0});
    float far_off = 0;
    for (const auto& p : s.frame().particles) far_off = std::max(far_off, p.pos.y);
    CHECK(far_off > 35);
}

// Points that hold still over a ground that passes sweep a band, as if they went over ground that stands.
CM_TEST(fxsim, a_streak_lies_along_the_way_of_a_walk) {
    fxsim::Streaks s(streak_model());
    std::vector<castlemist::granny::PoseXform> at(2);
    at[1].pos[2] = 10;
    const std::array<float, 16> here{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    s.set_joints(at, here);
    s.step(0.01f);
    for (int i = 0; i < 20; ++i) s.drift({-5, 0, 0}), s.set_joints(at, here), s.step(0.01f);
    const auto band = band_of(s);
    CHECK(band.size() >= 6 * 15);
    float lo = 1e9f, hi = -1e9f;
    for (const auto& c : band) lo = std::min(lo, c.pos.x), hi = std::max(hi, c.pos.x);
    CHECK(lo < -90);
    CHECK_NEAR(hi, 0, 0.1f);
}
