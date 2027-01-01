/// @file
/// @brief The particle effects of "Game 1:1" (gw2bgfx_effects.h).

#ifdef CASTLEMIST_HAVE_BGFX

#include "gw2bgfx_effects.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "castlemist/extract/model_types.h"
#include "castlemist/extract/shader_recipe.h"
#include "castlemist/render/plant_view.h"
#include "detail/particle_sprites.h"
#include "detail/shaders.h"
#include "gw2bgfx_own_shader.h"

namespace castlemist::gw2bgfxview {
namespace {

static_assert(sizeof(render::PartVtx) == 52);

bgfx::ProgramHandle program(const char* pixelEntry) {
    const char* const hlsl = render::shaders::kParticle;
    return own_program(own_shader(hlsl, "VSPart", true, {{"u_modelViewProj", bgfx::UniformType::Mat4, 0}},
                                  {0x0001, 0x0010, 0x0011, 0x0005, 0x0012}),   // Position, TexCoord0, TexCoord1, Color0, TexCoord2
                       own_shader(hlsl, pixelEntry, false, {{"u_particleSoft", bgfx::UniformType::Vec4, 64, 4}}));
}

template <class H> void drop(H& h) {
    if (bgfx::isValid(h)) bgfx::destroy(h);
    h = BGFX_INVALID_HANDLE;
}

} // namespace

bool Effects::make_programs() {
    if (programs_->tried) return bgfx::isValid(programs_->program);
    programs_->tried = true;
    programs_->program = program("PSPart");
    programs_->straight = program("PSPartStraight");
    programs_->sampler = bgfx::createUniform("s_particle", bgfx::UniformType::Sampler);
    programs_->depthSampler = bgfx::createUniform("s_particleDepth", bgfx::UniformType::Sampler);
    programs_->softEdge = bgfx::createUniform("u_particleSoft", bgfx::UniformType::Vec4, 4);
    programs_->layout.begin()
        .add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
        .add(bgfx::Attrib::TexCoord1, 2, bgfx::AttribType::Float)
        .add(bgfx::Attrib::Color0, 4, bgfx::AttribType::Float)
        .add(bgfx::Attrib::TexCoord2, 2, bgfx::AttribType::Float)
        .end();
    // The sprite of a material without a texture: white, fading out to its rim (device.cpp).
    constexpr int S = 64;
    const bgfx::Memory* px = bgfx::alloc(S * S * 4);
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x) {
            const float dx = (float(x) + 0.5f) / S * 2 - 1, dy = (float(y) + 0.5f) / S * 2 - 1;
            const float a = std::clamp(1.0f - std::sqrt(dx * dx + dy * dy), 0.0f, 1.0f);
            uint8_t* p = px->data + (y * S + x) * 4;
            p[0] = p[1] = p[2] = 255;
            p[3] = uint8_t(a * a * 255);
        }
    programs_->disc = bgfx::createTexture2D(S, S, false, 1, bgfx::TextureFormat::RGBA8, BGFX_SAMPLER_UVW_CLAMP, px);
    return bgfx::isValid(programs_->program);
}

bool Effects::set(const ModelPreview& model, size_t boneCount, const std::function<const char*(size_t)>& boneName) {
    clear();
    if (model.clouds.empty() || model.emitters.empty() || !make_programs()) return false;
    sim_ = std::make_unique<fxsim::Sim>(fxsim::make_input(model, fxsim::Bones::AtRest), 1u, false);
    sim_->set_luck(fxsim::Luck::UntilSeen);
    bones_ = fxsim::emitter_bones(sim_->input(), boneCount, boneName);
    for (const ParticleCloudCPU& c : sim_->input().clouds) read_material(model, c.materialIndex);
    return true;
}

bool Effects::set_materials(const ModelPreview& model, Effects& from) {
    clear();
    if (!from.make_programs()) return false;
    programs_ = from.programs_;
    for (const ParticleCloudCPU& c : model.clouds) read_material(model, c.materialIndex);
    for (const auto& bolt : model.lightning) read_material(model, bolt.materialIndex);
    if (model.clouds.empty() && model.lightning.empty()) read_material(model, 0);   // a picture alone: a footprint
    return true;
}

void Effects::read_material(const ModelPreview& model, uint32_t position) {
    const int index = static_cast<int>(position);
    if (materials_.count(index) || position >= model.materials.size()) return;   // a position, as a mesh's
    const ModelMaterialCPU& it = model.materials[position];
    Material m;
    if (it.diffuseTex >= 0 && it.diffuseTex < static_cast<int>(model.textures.size())) {
        const ModelTextureCPU& t = model.textures[static_cast<size_t>(it.diffuseTex)];
        if (t.width > 0 && t.height > 0 && t.width <= 0xffff && t.height <= 0xffff &&
            t.rgba.size() >= size_t(t.width) * size_t(t.height) * 4) {
            m.tex = bgfx::createTexture2D(uint16_t(t.width), uint16_t(t.height), true, 1, bgfx::TextureFormat::RGBA8);
            if (bgfx::isValid(m.tex)) uploadWithMips(m.tex, t);
        }
    }
    if (it.hasRenderState) {   // as build_materials (geometry.cpp) reads it
        m.blend = it.renderState & (BGFX_STATE_BLEND_MASK | BGFX_STATE_BLEND_EQUATION_MASK);
        m.straight = ((it.renderState >> 12) & 0xf) == 5;   // source factor SrcAlpha
        m.ink = render::sprite_ink(it);
        m.soft = it.softFade;
    }
    materials_[index] = m;
}

void Effects::clear() {
    sim_.reset();
    bones_.clear();
    posed_ = false;
    for (auto& kv : materials_) drop(kv.second.tex);
    materials_.clear();
}

void Effects::shutdown() {
    clear();
    drop(programs_->program);
    drop(programs_->straight);
    drop(programs_->sampler);
    drop(programs_->depthSampler);
    drop(programs_->softEdge);
    drop(programs_->disc);
    programs_->tried = false;
}

bool Effects::moving(const castlemist::extract::PartVisibility& parts) const {
    return sim_ && sim_->moving([&](uint64_t bone) { return parts.bone_visible(bone); });
}

void Effects::set_air(bool still) {
    if (!sim_) return;
    sim_->set_wind(render::effects_wind(sim_->frame().time));
    sim_->set_filled(still);
}

void Effects::step(float dt, const castlemist::extract::PartVisibility& parts,
                   const std::vector<castlemist::granny::PoseXform>* pose, fxsim::Came came, float over) {
    if (!sim_ || !(dt > 0.0f)) return;
    const std::vector<fxsim::EmitterIn>& emitters = sim_->input().emitters;
    for (size_t i = 0; i < emitters.size(); ++i) sim_->set_hidden(i, !parts.bone_visible(emitters[i].bone));
    if (pose) {
        for (size_t i = 0; i < bones_.size(); ++i) {
            const int b = bones_[i];
            if (b < 0 || static_cast<size_t>(b) >= pose->size()) continue;
            const castlemist::granny::PoseXform& w = (*pose)[static_cast<size_t>(b)];
            sim_->set_joint(i, {w.pos[0], w.pos[1], w.pos[2]}, w.lin);
        }
        posed_ = true;
    } else if (posed_) {
        sim_->reset_joints();
        posed_ = false;
    }
    sim_->step(dt, came, over);
}

bool Effects::reads_depth() const {
    if (!sim_ || !bgfx::isValid(programs_->depthSampler) || !bgfx::isValid(programs_->softEdge)) return false;
    const auto soft = [&](const ParticleCloudCPU& c) {
        const auto m = materials_.find(static_cast<int>(c.materialIndex));
        return m != materials_.end() && m->second.soft > 0 && m->second.ink.gain >= 0;
    };
    const std::vector<ParticleCloudCPU>& clouds = sim_->input().clouds;
    return !sim_->frame().particles.empty() && std::any_of(clouds.begin(), clouds.end(), soft);
}

size_t Effects::draw(bgfx::ViewId view, const float mv[16], const float mvp[16], const SceneDepth& behind) {
    if (!sim_ || sim_->frame().particles.empty()) return 0;
    // The camera's right and up in model space: the first two columns of the matrix.
    const auto axis = [&](int k) {
        const fx::Vec3 v{mv[k], mv[4 + k], mv[8 + k]};
        const float n = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
        return n > 1e-6f ? fx::Vec3{v.x / n, v.y / n, v.z / n} : fx::Vec3{};
    };
    return draw_sprites(view, mvp, behind,
                        render::build_sprites(sim_.get(), {}, axis(0), axis(1), [&](int i) { return ink(i); }, {}, render::kSpriteIntensity));
}

render::SpriteInk Effects::ink(int index) const {
    const auto it = materials_.find(index);
    return it == materials_.end() ? render::SpriteInk() : it->second.ink;
}

bool Effects::soft() const {
    return bgfx::isValid(programs_->depthSampler) && bgfx::isValid(programs_->softEdge) &&
           std::any_of(materials_.begin(), materials_.end(), [](const auto& m) { return m.second.soft > 0 && m.second.ink.gain >= 0; });
}

size_t Effects::draw_sprites(bgfx::ViewId view, const float mvp[16], const SceneDepth& behind, const render::SpriteSet& s) {
    const auto material = [&](int index) -> const Material* {
        const auto it = materials_.find(index);
        return it == materials_.end() ? nullptr : &it->second;
    };
    const uint32_t n = uint32_t(s.vtx.size());
    if (n == 0 || bgfx::getAvailTransientVertexBuffer(n, programs_->layout) < n) return 0;
    bgfx::TransientVertexBuffer vb;
    bgfx::allocTransientVertexBuffer(&vb, n, programs_->layout);
    std::memcpy(vb.data, s.vtx.data(), size_t(n) * sizeof(render::PartVtx));
    for (const render::SpriteSpan& span : s.spans) {
        if (span.count == 0) continue;
        const Material* m = material(span.material);
        const bool own = m && (m->blend & BGFX_STATE_BLEND_MASK) != 0;
        const bool straight = own && m->straight && bgfx::isValid(programs_->straight);
        // The view's matrices are identity: the whole product goes in as the model's.
        bgfx::setTransform(mvp);
        bgfx::setVertexBuffer(0, &vb, span.start, span.count);
        bgfx::setTexture(0, programs_->sampler, m && bgfx::isValid(m->tex) ? m->tex : programs_->disc);
        const float soft = m && bgfx::isValid(behind.tex) ? m->soft : 0.0f;
        const std::array<float, 16> edge = render::sprite_constants(span.rule, soft, behind.zn, behind.zf);
        bgfx::setUniform(programs_->softEdge, edge.data(), 4);
        if (soft > 0) bgfx::setTexture(1, programs_->depthSampler, behind.tex);
        // Behind the model it is hidden, in front it covers nothing: depth is read, not written.
        bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_DEPTH_TEST_LEQUAL |
                       (own ? m->blend : BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_ONE)));
        bgfx::submit(view, straight ? programs_->straight : programs_->program, 0, BGFX_DISCARD_ALL);
    }
    return n / 6;
}

} // namespace castlemist::gw2bgfxview

#endif // CASTLEMIST_HAVE_BGFX
