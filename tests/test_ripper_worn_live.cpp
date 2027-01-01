/// @file
/// @brief What of worn armor lives, without the game file (castlemist/ripper/worn_live.h): whose file moves a piece, which
///        bones are its own, and how its clips follow the body it is put on.

#include "test_framework.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/ripper/worn_live.h"

using namespace castlemist::ripper;
namespace ex = castlemist::extract;
namespace gr = castlemist::granny;

namespace {

ModelJoint joint(const char* name, int parent, float x) {
    ModelJoint j;
    j.name = name;
    j.parent = parent;
    j.localPos[0] = x;
    return j;
}

gr::Track slide(const char* bone, float from, float to) {
    gr::Track t;
    t.name = bone;
    t.pos.fmt = gr::F_K32fC32f;
    t.pos.dim = 3;
    t.pos.degree = 1;
    t.pos.knots = {0, 1};
    t.pos.controls = {from, 0, 0, to, 0, 0};
    return t;
}

ex::WornMotion tail() {
    ex::WornMotion m;
    m.bones = {"tail1"};
    gr::Anim a;
    a.duration = 1;
    a.tracks = {slide("tail1", 2, 4)};
    m.clips = {a};
    m.tokens = {1};
    return m;
}

float at(const gr::Curve& c, float t) {
    float v[3] = {};
    gr::sample(c, t, v, 3);
    return v[0];
}

}  // namespace

CM_TEST(ripper_worn_live, whose_file_moves_a_piece) {
    castlemist::composite::CompositeRace own, other;
    own.anim_overrides = {{5, 100}, {6, 0}};
    other.anim_overrides = {{5, 200}, {6, 300}};
    CHECK_EQ(role_file(own, &other, 5), 100u);
    CHECK_EQ(role_file(own, &other, 6), 300u);
    CHECK_EQ(role_file(own, nullptr, 6), 0u);
    CHECK_EQ(role_file(own, &other, 0), 0u);
}

CM_TEST(ripper_worn_live, the_bones_a_piece_brings) {
    CHECK(own_bones({"root", "tail1", "hip", "tail2", "tail1"}, {"root", "hip"}) == (std::vector<std::string>{"tail1", "tail2"}));
}

CM_TEST(ripper_worn_live, a_clip_follows_the_place_a_bone_gets) {
    const std::vector<ModelJoint> piece{joint("hip", -1, 0), joint("tail1", 0, 2)};
    ex::WornMotion same = tail();
    CHECK_EQ(fit_motion(same, piece, piece), size_t(0));
    CHECK_EQ(same.clips[0].tracks[0].pos.controls.size(), size_t(6));
    ex::WornMotion moved = tail();
    CHECK_EQ(fit_motion(moved, piece, {joint("root", -1, 0), joint("hip", 0, 0), joint("tail1", 1, 5)}), size_t(1));
    const gr::Track& t = moved.clips[0].tracks[0];
    CHECK_NEAR(at(t.pos, 0), 5, 1e-4);
    CHECK_NEAR(at(t.pos, 1), 7, 1e-4);
    float turn[4] = {};
    gr::sample(t.ori, 0.5f, turn, 4);
    CHECK_NEAR(turn[3], 1, 1e-4);
}

CM_TEST(ripper_worn_live, its_clips_go_through_the_body_type_and_come_back) {
    ModelPreview m;
    m.animClips.resize(1);
    m.animClips[0].name = "walk";
    ex::WornLive live;
    live.motions = {tail()};
    {
        const ClipsAlong along(m, &live);
        CHECK_EQ(m.animClips.size(), size_t(2));
        m.animClips[1].tracks[0].pos.controls[0] = 9;
        m.animClips[1].tracks.push_back(slide("hip", 0, 0));   // what holds a body bone in place
    }
    CHECK_EQ(m.animClips.size(), size_t(1));
    CHECK_EQ(live.motions[0].clips[0].tracks.size(), size_t(1));
    CHECK_NEAR(live.motions[0].clips[0].tracks[0].pos.controls[0], 9, 1e-6);
    const ClipsAlong none(m, nullptr);
    CHECK_EQ(m.animClips.size(), size_t(1));
}

namespace {

/// One emitter with a red sprite, and a mask that gives its picture to dye channel @p channel.
ModelPreview red_sparks(size_t channel) {
    ModelPreview m;
    m.textures.resize(2);
    for (ModelTextureCPU& t : m.textures) {
        t.width = t.height = 2;
        t.rgba.assign(16, 0);
    }
    for (size_t p = 0; p < 4; ++p) {
        for (size_t c = 0; c < 4; ++c) m.textures[0].rgba[p * 4 + c] = 255;
        m.textures[1].rgba[p * 4 + channel] = 255;
    }
    ModelMaterialCPU& mat = m.materials.emplace_back();
    mat.diffuseTex = 0;
    ModelMaterialCPU::ExtraTexture mask;
    mask.texIndex = 1;
    mask.role = "dyemask";
    mat.extraTextures.push_back(mask);
    m.clouds.emplace_back().emitterIndices = {0};
    ParticleEmitterCPU& e = m.emitters.emplace_back();
    for (float* c : {e.colorBegin[0], e.colorBegin[1], e.colorEnd[0], e.colorEnd[1]}) c[0] = 1, c[1] = c[2] = 0.25f, c[3] = 0.5f;
    return m;
}

/// Channel @p channel turns every colour into @p rgb.
ShaderUniforms paint(size_t channel, std::array<float, 3> rgb) {
    ShaderUniforms u = manifest_dye_uniforms({});
    for (size_t row = 0; row < 3; ++row) u[kDyeUniforms[channel][row]] = {0, 0, 0, rgb[row]};
    return u;
}

}  // namespace

CM_TEST(ripper_worn_live, an_effect_takes_the_dye_of_its_channel) {
    for (size_t channel = 0; channel < 4; ++channel) {
        const ModelPreview m = red_sparks(channel);
        CHECK(takes_dyes(m));
        const ModelPreview plain = dyed_effect(m, manifest_dye_uniforms({}));
        CHECK_NEAR(plain.emitters[0].colorBegin[0][0], 1, 1e-6);
        CHECK_NEAR(plain.emitters[0].colorBegin[0][1], 0.25, 1e-6);
        const ModelPreview blue = dyed_effect(m, paint(channel, {0.1f, 0.2f, 0.9f}));
        for (const float* c : {blue.emitters[0].colorBegin[1], blue.emitters[0].colorEnd[0]}) {
            CHECK_NEAR(c[0], 0.1, 1e-6);
            CHECK_NEAR(c[2], 0.9, 1e-6);
            CHECK_NEAR(c[3], 0.5, 1e-6);
        }
        const ModelPreview other = dyed_effect(m, paint((channel + 1) % 4, {0.1f, 0.2f, 0.9f}));   // a channel its mask has none of
        CHECK_NEAR(other.emitters[0].colorBegin[0][0], 1, 1e-6);
    }
    ModelPreview m = red_sparks(0);
    m.materials[0].namedConstantVectors = {{"startcl", {0, 1, 0, 1}}, {"endcl", {0, 0, 0, 1}}};   // its own colours, not the sprites'
    CHECK_NEAR(dyed_effect(m, manifest_dye_uniforms({})).emitters[0].colorBegin[0][1], 0.5, 1e-6);
    m.materials[0].extraTextures.clear();
    CHECK_FALSE(takes_dyes(m));
    CHECK(dyes_key(paint(0, {1, 0, 0})) != dyes_key(paint(0, {0, 1, 0})));
    CHECK(dyes_key(paint(0, {1, 0, 0})) == dyes_key(paint(0, {1, 0, 0})));
}

CM_TEST(ripper_worn_live, a_glow_from_a_colour) {
    const auto g = glow_value(0xff804020);
    CHECK_NEAR(g[0], 128 / 255.0, 1e-5);
    CHECK_NEAR(g[1], 64 / 255.0, 1e-5);
    CHECK_NEAR(g[2], 32 / 255.0, 1e-5);
    CHECK_NEAR(g[3], 1, 1e-5);
}
