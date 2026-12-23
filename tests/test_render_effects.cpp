/// @file
/// @brief Tests for the preview's particle hooks: a new capture is a new generation, a restart is not.

#include "test_framework.h"

#include "castlemist/render/model_renderer.h"
#include "detail/effect_alpha.h"
#include "detail/particle_sprites.h"
#include "detail/state.h"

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
