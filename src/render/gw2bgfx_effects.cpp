/// @file
/// @brief The particle effects of "Game 1:1" (gw2bgfx_effects.h).

#ifdef CASTLEMIST_HAVE_BGFX

#include "gw2bgfx_effects.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include <d3dcompiler.h>
#include <wrl/client.h>

#include "castlemist/extract/model_types.h"
#include "detail/particle_sprites.h"
#include "detail/shaders.h"

namespace castlemist::gw2bgfxview {
namespace {

static_assert(sizeof(render::PartVtx) == 44);

/// @p entry of shaders::kParticle in the container bgfx::createShader reads (version 6:
/// ShaderD3D11::create in bgfx's renderer_d3d11.cpp). The one constant is the matrix at the
/// start of b0, by the name bgfx fills itself.
bgfx::ShaderHandle compile(const char* entry, const char* target, bool vertex) {
    const char* src = render::shaders::kParticle;
    Microsoft::WRL::ComPtr<ID3DBlob> code, err;
    if (FAILED(D3DCompile(src, std::strlen(src), nullptr, nullptr, nullptr, entry, target, 0, 0, &code, &err))) {
        std::fprintf(stderr, "[gw2bgfx] %s: %s\n", entry, err ? static_cast<const char*>(err->GetBufferPointer()) : "no compiler output");
        return BGFX_INVALID_HANDLE;
    }
    std::string out;
    const auto put = [&](auto v) { out.append(reinterpret_cast<const char*>(&v), sizeof v); };
    out += vertex ? "VSH" : "FSH";
    out += '\x06';
    put(uint32_t(0x4650544c));   // the varyings' hash, in and out: only has to match its partner's
    put(uint32_t(0x4650544c));
    put(uint16_t(vertex ? 1 : 0));
    if (vertex) {
        const std::string name = "u_modelViewProj";
        put(uint8_t(name.size()));
        out += name;
        put(uint8_t(bgfx::UniformType::Mat4));
        put(uint8_t(1));
        put(uint16_t(0));   // register: byte offset 0 of the constant buffer
        put(uint16_t(4));   // vec4s
    }
    put(uint32_t(code->GetBufferSize()));
    out.append(static_cast<const char*>(code->GetBufferPointer()), code->GetBufferSize());
    put(uint8_t(0));
    if (vertex) {
        put(uint8_t(4));
        for (const uint16_t id : {0x0001, 0x0010, 0x0011, 0x0005}) put(id);   // Position, TexCoord0, TexCoord1, Color0
    } else {
        put(uint8_t(0));
    }
    put(uint16_t(vertex ? 64 : 0));   // the constant buffer's bytes
    return bgfx::createShader(bgfx::copy(out.data(), uint32_t(out.size())));
}

bgfx::ProgramHandle program(const char* pixelEntry) {
    const bgfx::ShaderHandle vs = compile("VSPart", "vs_5_0", true), ps = compile(pixelEntry, "ps_5_0", false);
    bgfx::ProgramHandle p = BGFX_INVALID_HANDLE;
    if (bgfx::isValid(vs) && bgfx::isValid(ps)) p = bgfx::createProgram(vs, ps, false);
    if (bgfx::isValid(vs)) bgfx::destroy(vs);
    if (bgfx::isValid(ps)) bgfx::destroy(ps);
    return p;
}

template <class H> void drop(H& h) {
    if (bgfx::isValid(h)) bgfx::destroy(h);
    h = BGFX_INVALID_HANDLE;
}

} // namespace

bool Effects::make_programs() {
    if (tried_) return bgfx::isValid(program_);
    tried_ = true;
    program_ = program("PSPart");
    straight_ = program("PSPartStraight");
    sampler_ = bgfx::createUniform("s_particle", bgfx::UniformType::Sampler);
    layout_.begin()
        .add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
        .add(bgfx::Attrib::TexCoord1, 2, bgfx::AttribType::Float)
        .add(bgfx::Attrib::Color0, 4, bgfx::AttribType::Float)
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
    disc_ = bgfx::createTexture2D(S, S, false, 1, bgfx::TextureFormat::RGBA8, BGFX_SAMPLER_UVW_CLAMP, px);
    return bgfx::isValid(program_);
}

bool Effects::set(const ModelPreview& model, size_t boneCount, const std::function<const char*(size_t)>& boneName) {
    clear();
    if (model.clouds.empty() || model.emitters.empty() || !make_programs()) return false;
    sim_ = std::make_unique<fxsim::Sim>(fxsim::make_input(model, fxsim::Bones::AtRest), 1u, false);
    bones_ = fxsim::emitter_bones(sim_->input(), boneCount, boneName);
    for (const ParticleCloudCPU& c : sim_->input().clouds) {
        const int index = static_cast<int>(c.materialIndex);
        if (materials_.count(index)) continue;
        if (c.materialIndex >= model.materials.size()) continue;   // a position, as a mesh's
        const ModelMaterialCPU* const it = &model.materials[c.materialIndex];
        Material m;
        if (it->diffuseTex >= 0 && it->diffuseTex < static_cast<int>(model.textures.size())) {
            const ModelTextureCPU& t = model.textures[static_cast<size_t>(it->diffuseTex)];
            if (t.width > 0 && t.height > 0 && t.width <= 0xffff && t.height <= 0xffff &&
                t.rgba.size() >= size_t(t.width) * size_t(t.height) * 4) {
                m.tex = bgfx::createTexture2D(uint16_t(t.width), uint16_t(t.height), true, 1, bgfx::TextureFormat::RGBA8);
                if (bgfx::isValid(m.tex)) uploadWithMips(m.tex, t);
            }
        }
        if (it->hasRenderState) {   // as build_materials (geometry.cpp) reads it
            m.blend = it->renderState & (BGFX_STATE_BLEND_MASK | BGFX_STATE_BLEND_EQUATION_MASK);
            m.straight = ((it->renderState >> 12) & 0xf) == 5;   // source factor SrcAlpha
            m.gain = it->sceneDistortion ? -1.0f : it->colourTimesTwo ? 2.0f : 1.0f;   // -1: not drawn
        }
        materials_[index] = m;
    }
    return true;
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
    drop(program_);
    drop(straight_);
    drop(sampler_);
    drop(disc_);
    tried_ = false;
}

bool Effects::moving(const castlemist::extract::PartVisibility& parts) const {
    return sim_ && sim_->moving([&](uint64_t bone) { return parts.bone_visible(bone); });
}

void Effects::step(float dt, const castlemist::extract::PartVisibility& parts,
                   const std::vector<castlemist::granny::PoseXform>* pose) {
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
    sim_->step(dt);
}

size_t Effects::draw(bgfx::ViewId view, const float mv[16], const float mvp[16]) {
    if (!sim_ || sim_->frame().particles.empty()) return 0;
    // The camera's right and up in model space: the first two columns of the matrix.
    const auto axis = [&](int k) {
        const fx::Vec3 v{mv[k], mv[4 + k], mv[8 + k]};
        const float n = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
        return n > 1e-6f ? fx::Vec3{v.x / n, v.y / n, v.z / n} : fx::Vec3{};
    };
    const auto material = [&](int index) -> const Material* {
        const auto it = materials_.find(index);
        return it == materials_.end() ? nullptr : &it->second;
    };
    const render::SpriteSet s = render::build_sprites(
        sim_.get(), {}, axis(0), axis(1), [&](int i) { const Material* m = material(i); return m ? m->gain : 1.0f; }, {}, render::kSpriteIntensity);
    const uint32_t n = uint32_t(s.vtx.size());
    if (n == 0 || bgfx::getAvailTransientVertexBuffer(n, layout_) < n) return 0;
    bgfx::TransientVertexBuffer vb;
    bgfx::allocTransientVertexBuffer(&vb, n, layout_);
    std::memcpy(vb.data, s.vtx.data(), size_t(n) * sizeof(render::PartVtx));
    for (const render::SpriteSpan& span : s.spans) {
        if (span.count == 0) continue;
        const Material* m = material(span.material);
        const bool own = m && (m->blend & BGFX_STATE_BLEND_MASK) != 0;
        const bool straight = own && m->straight && bgfx::isValid(straight_);
        // The view's matrices are identity: the whole product goes in as the model's.
        bgfx::setTransform(mvp);
        bgfx::setVertexBuffer(0, &vb, span.start, span.count);
        bgfx::setTexture(0, sampler_, m && bgfx::isValid(m->tex) ? m->tex : disc_);
        // Behind the model it is hidden, in front it covers nothing: depth is read, not written.
        bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_DEPTH_TEST_LEQUAL |
                       (own ? m->blend : BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_ONE)));
        bgfx::submit(view, straight ? straight_ : program_, 0, BGFX_DISCARD_ALL);
    }
    return n / 6;
}

} // namespace castlemist::gw2bgfxview

#endif // CASTLEMIST_HAVE_BGFX
