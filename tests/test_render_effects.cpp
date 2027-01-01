/// @file
/// @brief Tests for the preview's particle hooks: a new capture is a new generation, a restart is not.

#include "test_framework.h"

#include "castlemist/render/model_renderer.h"
#include "detail/effect_alpha.h"
#include "detail/particle_sprites.h"
#include "detail/state.h"
#include "detail/trail_sprites.h"
#include "world_fx.h"

#include "castlemist/extract/shader_recipe.h"

#include <memory>

using namespace castlemist::render;

namespace {

ModelPreview one_emitter() {
    ModelPreview m;
    ParticleEmitterCPU e;
    e.spawnPeriod = 0.1f;
    e.spawnProbability = 100;
    m.emitters = {e};
    ParticleCloudCPU c;
    c.emitterIndices = {0};
    m.clouds = {c};
    return m;
}

}  // namespace

// Review fix: the browser keyed its inspector on the sim's address, which the heap can hand to the
// next model's sim; it keys on this counter instead.
CM_TEST(render, effect_generation_counts_captures_not_restarts) {
    const ModelPreview m = one_emitter();
    capture_effects(m);
    const uint64_t g1 = effect_generation();
    capture_effects(m);   // the same-shaped model again: still a new capture
    const uint64_t g2 = effect_generation();
    CHECK(g2 > g1);
    restart_effects(7);
    set_effect_time(1.0f);
    CHECK_EQ(effect_generation(), g2);
    clear_effects();
}

// The warclaw 3376226: two of its clouds are on AMAT 2329257, a shader that reads the scene behind
// it and takes the vertex colour as its parameters. Drawn as coloured sprites they were a red disc
// as wide as the model. A material's gain below 0 leaves its sprites out; the others stay.
CM_TEST(render, a_scene_distortion_material_draws_no_sprites) {
    ModelPreview m = one_emitter();
    m.emitters.push_back(m.emitters[0]);
    m.clouds[0].materialIndex = 3;
    ParticleCloudCPU other;
    other.emitterIndices = {1};
    other.materialIndex = 5;
    m.clouds.push_back(other);
    castlemist::fxsim::Sim sim(castlemist::fxsim::make_input(m), 1, false);
    for (int i = 0; i < 30; ++i) sim.step(1.0f / 60.0f);
    CHECK(!sim.frame().particles.empty());
    const auto all = build_sprites(&sim, {}, {1, 0, 0}, {0, 1, 0}, [](int) { return 1.0f; }, {}, 1.0f);
    const auto some = build_sprites(&sim, {}, {1, 0, 0}, {0, 1, 0}, [](int mat) { return mat == 3 ? -1.0f : 1.0f; }, {}, 1.0f);
    CHECK_EQ(all.spans.size(), size_t(2));
    CHECK_EQ(some.spans.size(), size_t(1));
    CHECK_EQ(some.spans[0].material, 5);
    CHECK(some.vtx.size() < all.vtx.size());
    for (const SpriteSpan& span : all.spans)
        if (span.material == 5) CHECK_EQ(size_t(span.count), some.vtx.size());
}

// Colours that go from (0, 0, 1) to (1, 0, 1) look like a surface that bends the scene. The dust of a mount has them, too:
// its shader picks one of two browns by the red.
CM_TEST(render, dust_with_the_colours_of_a_bent_surface_is_drawn) {
    ModelPreview m = one_emitter();
    ParticleEmitterCPU& e = m.emitters[0];
    for (int k = 0; k < 2; ++k) {
        e.colorBegin[k][0] = e.colorBegin[k][1] = 0, e.colorBegin[k][2] = 1;
        e.colorEnd[k][0] = e.colorEnd[k][2] = 1, e.colorEnd[k][1] = 0;
    }
    castlemist::fxsim::Sim sim(castlemist::fxsim::make_input(m), 1, false);
    for (int i = 0; i < 30; ++i) sim.step(1.0f / 60.0f);
    SpriteInk ink;
    const auto drawn = [&] { return build_sprites(&sim, {}, {1, 0, 0}, {0, 1, 0}, [&](int) { return ink; }, {}, 1.0f).vtx.size(); };
    CHECK_EQ(drawn(), size_t(0));
    ink.law.known = true;
    CHECK(drawn() > 0);
}

// A chunk of dirt has a material that mixes with nothing: solid where its picture is, no glow.
CM_TEST(render, a_sprite_that_mixes_with_nothing_is_no_glow) {
    ModelPreview m;
    m.materials.resize(2);
    for (auto& mat : m.materials) mat.hasRenderState = true;
    m.materials[1].renderState = 0x6262000;
    const auto made = fx_materials(m);
    CHECK(made[0].straight);
    CHECK_EQ(made[0].renderState, uint64_t(0x6565) << 12);
    CHECK(!made[1].straight);
    CHECK_EQ(made[1].renderState, uint64_t(0x6262000));
}

CM_TEST(render, samples_scene_is_the_colour_of_texture_role_36) {
    castlemist::extract::ShaderRecipe r;
    castlemist::extract::RecipeSampler s;
    s.textureIndex = 35;   // the scene depth: soft particles read it, that is no distortion
    r.samplers.push_back(s);
    CHECK(!castlemist::extract::samples_scene(r));
    s.textureIndex = 36;
    s.channels[3].uses = {"discard"};   // read for its alpha alone (a volume's stencil id): not see-through
    r.samplers.push_back(s);
    CHECK(!castlemist::extract::samples_scene(r));
    r.samplers.back().channels[0].uses = {"opacity"};   // 3790448's stripe: red as an opacity, no colour
    r.samplers.back().channels[1].uses = {"uvOffset"};
    CHECK(!castlemist::extract::samples_scene(r));
    r.samplers.back().channels[1].uses = {"emission"};   // its colour is drawn
    CHECK(castlemist::extract::samples_scene(r));
}

// The effect pass's alpha: the brightness guess unless the material's own shader was read and
// takes its opacity from the diffuse alpha (the warclaw's flames: premultiplied, no lighting).
CM_TEST(render, effect_alpha_follows_the_materials_shader) {
    ModelMaterialCPU m;
    CHECK_EQ(effect_alpha_mode(m), 1.0f);   // no shader read
    auto r = std::make_shared<castlemist::extract::ShaderRecipe>();
    r->decoded = true;
    r->alpha.diffuseAlpha = "unused";
    r->alpha.output = "premultiplied";
    m.recipe = r;
    CHECK_EQ(effect_alpha_mode(m), 1.0f);   // the door 499261's energy planes (AMAT 45571)
    r->alpha.diffuseAlpha = "opacityAndGlow";
    CHECK_EQ(effect_alpha_mode(m), 5.0f);   // AMAT 2329258
    r->lighting.lit = true;
    CHECK_EQ(effect_alpha_mode(m), 3.0f);
    r->alpha.output = "opacity";
    r->alpha.diffuseAlpha = "opacity";
    CHECK_EQ(effect_alpha_mode(m), 2.0f);
    r->lighting.lit = false;
    CHECK_EQ(effect_alpha_mode(m), 4.0f);
    r->decoded = false;
    CHECK_EQ(effect_alpha_mode(m), 1.0f);
    m.materialFile = 1709900;   // holographic trims: gold came out nearly white
    CHECK_EQ(effect_alpha_mode(m), 4.0f);
}

namespace {

SpriteSet upright_sprite(float low, float high) {   // units over the ground
    SpriteSet s;
    for (const float over : {low, high, low, high, high, low}) {
        PartVtx v{};
        v.x = 40;
        v.z = -over;
        v.a = 1;
        s.vtx.push_back(v);
    }
    return s;
}

}  // namespace

// Dust falls back to the ground, which hides it in the game. Here nobody draws that ground.
CM_TEST(render, what_falls_under_the_ground_goes) {
    const auto shows = [](SpriteSet s, const castlemist::extract::SlopedGround& ground, float down) {
        hide_below_ground(s, ground, {0, 0, down});
        for (const PartVtx& v : s.vtx) CHECK_EQ(v.a, s.vtx[0].a);
        return s.vtx[0].a;
    };
    const castlemist::extract::SlopedGround flat;
    CHECK_EQ(shows(upright_sprite(2, 8), flat, 0), 1.0f);
    CHECK_EQ(shows(upright_sprite(-4, 4), flat, 0), 1.0f);    // half of it is over the ground
    CHECK(std::abs(shows(upright_sprite(-6, 2), flat, 0) - 0.5f) < 1e-4f);
    CHECK_EQ(shows(upright_sprite(-9, -1), flat, 0), 0.0f);
    CHECK_EQ(shows(upright_sprite(2, 8), flat, 20), 0.0f);    // drawn lower than it stands
    CHECK_EQ(shows(upright_sprite(-0.2f, 0), flat, 0), 1.0f); // it lies on it
    castlemist::extract::SlopedGround hill;
    hill.on = true;
    hill.slope = 30;
    hill.turn = 90;   // to the left, where x is larger
    CHECK_EQ(shows(upright_sprite(2, 8), hill, 0), 0.0f);
}

// The ground nobody draws, laid into the scene's depth: at every place of the picture as deep as it would be there.
CM_TEST(render, the_ground_in_the_depth) {
    castlemist::extract::SlopedGround hill;
    hill.on = true;
    hill.slope = 20;
    hill.turn = 30;
    const Mat4 proj = perspective(1.0f, 0.75f, 5, 900);
    for (const castlemist::extract::SlopedGround& ground : {castlemist::extract::SlopedGround{}, hill}) {
        const Mat4 mvp = mul(lookAt({60, -150, -90}, {0, 0, -30}, {0, 0, -1}), proj);
        float g[4];
        CHECK(ground_in_depth(ground, mvp, g));
        CHECK_EQ(g[3], 1.0f);
        for (const auto& [x, y] : {std::pair{0.0f, 0.0f}, {20.0f, -30.0f}, {-50.0f, 40.0f}}) {
            const float p[4] = {x, y, ground.on ? -ground.height(x, y) : 0, 1};
            float c[4]{};
            for (int k = 0; k < 4; ++k)
                for (int i = 0; i < 4; ++i) c[k] += p[i] * mvp.m[i * 4 + k];
            CHECK(std::abs((c[0] * g[0] + c[1] * g[1]) / c[3] + g[2] - c[2] / c[3]) < 1e-4f);
        }
        CHECK_FALSE(ground_in_depth(ground, mul(lookAt({60, -150, 90}, {0, 0, -30}, {0, 0, -1}), proj), g));   // from below
    }
}
