/// @file
/// @brief Glass, water and heat haze in the Full view.
///
/// The game draws these materials by sampling a copy of the scene (AMAT texture role 36) and
/// tinting it, so most of them have no blending of their own and used to draw as solid grey.
/// What each one does is read off its own shader (extract/shader_recipe.h); the drawing is a
/// see-through blend, not a scene copy, so nothing bends the picture behind the glass.

#include "detail/state.h"

#include "castlemist/extract/shader_recipe.h"
#include "detail/shader_compile.h"
#include "detail/shaders.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <iterator>
#include <string>

namespace castlemist::render {

namespace {

using castlemist::extract::RecipeChannelUse;
using castlemist::extract::RecipeSampler;

constexpr uint32_t kBlendSrcAlpha = 0x6565;   // bgfx: SrcAlpha, InvSrcAlpha for colour and alpha

bool used_as(const RecipeChannelUse& c, const char* use) {
    return std::find(c.uses.begin(), c.uses.end(), use) != c.uses.end();
}

bool reaches_colour(const RecipeChannelUse& c) {
    return used_as(c, "lit") || used_as(c, "emission") || used_as(c, "unclassified");
}

/// The pixel shader constant @p name of @p m, or null when the file sets none.
const float* pixel_const(const GameMaterial& m, const char* name) {
    for (const GameShaderUniform& u : m.psUniforms)
        if (u.name == name)
            for (const GameConstOverride& c : m.psConsts)
                if (c.byteOff == u.byteOff) return c.value;
    return nullptr;
}

} // namespace

void init_glass_pipeline() {
    const std::string src = std::string(shaders::kModel) + shaders::kGlass;
    ComPtr<ID3DBlob> vsb, psb;
    if (FAILED(compile_shader(src, "VSGlass", "vs_5_0", &vsb)) || FAILED(compile_shader(src, "PSGlass", "ps_5_0", &psb)))
        return;
    const UINT uv = offsetof(GVertex, u), uv1 = offsetof(GVertex, uv1);
    D3D11_INPUT_ELEMENT_DESC il[12] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(GVertex, px), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(GVertex, nx), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"BLENDINDICES", 0, DXGI_FORMAT_R32G32B32A32_UINT, 0, 112, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"BLENDWEIGHT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 128, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    for (UINT i = 0; i < 8; ++i)
        il[4 + i] = {"TEXCOORD", i, DXGI_FORMAT_R32G32_FLOAT, 0, i ? uv1 + (i - 1) * 8 : uv, D3D11_INPUT_PER_VERTEX_DATA, 0};

    D3D11_BUFFER_DESC cbd{};
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    cbd.ByteWidth = sizeof(GlassCB);

    // target = what the surface adds + what is behind x how much passes.
    D3D11_BLEND_DESC bg{};
    auto& rt = bg.RenderTarget[0];
    rt.BlendEnable = TRUE;
    rt.SrcBlend = D3D11_BLEND_ONE;
    rt.DestBlend = D3D11_BLEND_SRC1_COLOR;
    rt.BlendOp = D3D11_BLEND_OP_ADD;
    rt.SrcBlendAlpha = D3D11_BLEND_ZERO;
    rt.DestBlendAlpha = D3D11_BLEND_ONE;
    rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    // A pane's colour can brighten what is behind it, to twice: behind x (o.add + o.through).
    D3D11_BLEND_DESC bp = bg;
    bp.RenderTarget[0].SrcBlend = D3D11_BLEND_DEST_COLOR;
    const D3D11_BLEND_DESC none{};   // write mask 0

    D3D11_DEPTH_STENCIL_DESC ds{};
    ds.DepthEnable = TRUE;
    ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    ds.DepthFunc = D3D11_COMPARISON_EQUAL;

    if (FAILED(g_dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &g_glassVs)) ||
        FAILED(g_dev->CreateInputLayout(il, UINT(std::size(il)), vsb->GetBufferPointer(), vsb->GetBufferSize(), &g_glassIl)) ||
        FAILED(g_dev->CreateBuffer(&cbd, nullptr, &g_glassCb)) || FAILED(g_dev->CreateBlendState(&bg, &g_blendGlass)) ||
        FAILED(g_dev->CreateBlendState(&bp, &g_blendPane)) ||
        FAILED(g_dev->CreateBlendState(&none, &g_blendNoColour)) || FAILED(g_dev->CreateDepthStencilState(&ds, &g_dssEqual)))
        return;
    g_dev->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &g_glassPs);
}

void release_glass_pipeline() {
    g_glassPs.Reset(); g_glassVs.Reset(); g_glassIl.Reset(); g_glassCb.Reset();
    g_blendGlass.Reset(); g_blendPane.Reset(); g_blendNoColour.Reset(); g_dssEqual.Reset();
}

GlassGPU build_glass(const GameMaterial& m, const ModelPreview& model) {
    GlassGPU out;
    if (!g_glassPs || !m.recipe || !m.recipe->decoded) return out;
    const auto& samplers = m.recipe->samplers;
    if (!castlemist::extract::samples_scene(*m.recipe)) return out;
    const uint32_t blend = uint32_t((m.renderState >> 12) & 0xffff);
    if (blend != 0 && blend != kBlendSrcAlpha) return out;

    const auto texture = [&](const RecipeSampler& s) -> const ModelTextureCPU* {
        for (const GameSamplerCPU& g : m.samplers)
            if (g.slot == s.slot && g.engineRole == 0 && g.gameTex >= 0 && g.gameTex < int(model.textures.size()))
                return &model.textures[size_t(g.gameTex)];
        return nullptr;
    };
    const auto uv_set = [](const RecipeSampler& s) {
        return s.uvSets.empty() ? 0u : uint32_t(std::clamp(s.uvSets.front(), 0, 7));
    };

    GlassCB& cb = out.cb;
    // The scene is drawn at 2 x modxcol, so 0.5 is clear. A blend can only darken: it stops at 1.
    if (const float* c = pixel_const(m, "modxcol"))
        for (int i = 0; i < 3; ++i) cb.tint[i] = c[i] * 2.0f;

    // Read from their shaders: these draw 2 x scene x a texture of their own (a soap bubble, a
    // frog's egg). Others add such a texture to the scene (1763423), so it is not told apart
    // by its uses; they go without it.
    // By position: gameMaterials runs parallel to materials, the file's own numbers can skip.
    const size_t at = static_cast<size_t>(&m - model.gameMaterials.data());
    const uint32_t file = at < model.materials.size() ? model.materials[at].materialFile : 0;
    const bool tints_scene = blend == 0 && (file == 50827 || file == 681502);

    const RecipeSampler* cover = nullptr;
    const RecipeSampler* mask = nullptr;
    for (const RecipeSampler& s : samplers) {
        if (s.textureIndex == 33) cb.shine = 1;   // the environment cube
        const ModelTextureCPU* tex = texture(s);
        if (!tex) continue;
        const auto& ch = s.channels;
        const bool colour = !ch[0].uses.empty() && !ch[1].uses.empty() && !ch[2].uses.empty() && !used_as(ch[0], "uvOffset");
        const bool covers = std::any_of(ch[3].curves.begin(), ch[3].curves.end(),
                                        [](const std::string& c) { return c.find("sat(2a)") != std::string::npos; });
        if (colour && covers) {
            cover = &s;
            out.cover = make_srv(tex->rgba, tex->width, tex->height);
        } else if (s.role == "glow" && colour) {
            out.glow = make_srv(tex->rgba, tex->width, tex->height);
            const float* fade = pixel_const(m, "glofade");
            cb.glow = fade ? fade[0] : 1.0f;
        } else if (colour && s.uvSets.empty() && !s.coordFromPosition) {
            // A dye: one texel of a colour strip, at the place `dyedot` names, tints the scene.
            if (const float* at = pixel_const(m, "dyedot"); at && tex->width > 0 && tex->height > 0) {
                const auto texel = [](float t, int n) { return std::clamp(int((t - std::floor(t)) * float(n)), 0, n - 1); };
                const size_t i = (size_t(texel(at[1], tex->height)) * size_t(tex->width) + size_t(texel(at[0], tex->width))) * 4;
                if (i + 3 < tex->rgba.size())
                    for (int k = 0; k < 3; ++k) cb.tint[k] *= 2.0f * float(tex->rgba[i + size_t(k)]) / 255.0f;
            }
        } else if (!mask && s.role != "ramp") {
            for (int k = 0; k < 4 && !mask; ++k)
                if (used_as(ch[size_t(k)], "opacity") && !used_as(ch[size_t(k)], "uvOffset")) {
                    mask = &s;
                    cb.maskSel[k] = 1;
                    out.mask = make_srv(tex->rgba, tex->width, tex->height);
                    // Its blue, where the shader mixes the tint into the scene by it (the scene is what the
                    // recipe leaves unclassified; a ripple strength feeds coordinates).
                    if (k == 0 && !colour && used_as(ch[2], "unclassified") && !used_as(ch[2], "uvOffset")) cb.maskTint = 1;
                }
        }
        const bool painted = !s.uvSets.empty() && !s.coordFromPosition && s.role != "ramp" && &s != cover && &s != mask &&
                             std::all_of(ch.begin(), ch.begin() + 3, reaches_colour);
        if (!painted) continue;
        if (tints_scene && !out.pane) {
            out.pane = make_srv(tex->rgba, tex->width, tex->height);
            cb.pane = 1;
            cb.paneUv = uv_set(s);
        } else if (s.role == "speccolor") {
            // Its colour is added in the light, by a formula not read: 607589's jade lost it all
            // as glass. The material stays as it draws without this.
            return GlassGPU{};
        }
    }
    if (out.cover) { cb.cover = 1; cb.coverUv = uv_set(*cover); }
    if (out.mask) cb.maskUv = uv_set(*mask);

    out.blended = blend != 0;
    out.depth = !(m.shaderPassFlags & 0x40);
    if (out.blended) {
        const auto opacity = [](const RecipeSampler& s) { return used_as(s.channels[3], "opacity") || used_as(s.channels[0], "opacity"); };
        if (out.mask) cb.opacity = float(GlassOpacity::Mask);
        else if (out.cover && used_as(cover->channels[3], "opacity")) cb.opacity = float(GlassOpacity::Cover);
        else if (std::any_of(samplers.begin(), samplers.end(), [&](const auto& s) { return s.textureIndex == 33 && opacity(s); }))
            cb.opacity = float(GlassOpacity::Rim);
    }
    if (const float* c = pixel_const(m, "envpow")) cb.shine *= c[0];
    const float* spec = pixel_const(m, "speccp");
    if (!spec) spec = pixel_const(m, "specpow");
    if (spec) {
        std::copy(spec, spec + 4, cb.spec);
    } else if (cb.shine > 0) {
        const float white[4] = {0.6f, 0.6f, 0.6f, 256.0f};
        std::copy(white, white + 4, cb.spec);
    }
    out.on = true;
    return out;
}

GlassGPU build_cube_window(const GameMaterial& m, const ModelPreview& model) {
    GlassGPU out;
    if (!g_glassPs || !m.recipe || !m.recipe->decoded || m.recipe->psNormHash != kCubeWindowShader) return out;
    for (const GameSamplerCPU& s : m.samplers) {
        if (s.isCube && s.cube) out.cube = make_cube(g_dev.Get(), *s.cube);
        else if (s.slot == 0 && s.gameTex >= 0 && s.gameTex < int(model.textures.size())) {
            const ModelTextureCPU& t = model.textures[size_t(s.gameTex)];
            out.cover = make_srv(t.rgba, t.width, t.height);
        }
    }
    if (!out.cube) return GlassGPU{};
    out.cb.opacity = float(GlassOpacity::Window);
    out.on = true;
    return out;
}

GlassGPU build_layer(const GameMaterial& m, const ModelPreview& model) {
    GlassGPU out;
    if (!g_glassPs || !m.recipe || !m.recipe->decoded) return out;
    GlassCB& cb = out.cb;
    const uint64_t shader = m.recipe->psNormHash;
    int top = 2, mask = -1, mod = -1;   // slots
    const char* light = nullptr;        // the constant its light is multiplied by
    switch (shader) {
    case kGlowShader: light = "glofade"; break;
    case kMaskedGlowShader: light = "glofade", mask = 4; break;
    case kDecalGlowShader: light = "glowcol", cb.layerBy[0] = 1, cb.layerBy[1] = -1, cb.layerBy[3] = 1; break;
    case kDecalShader: cb.layerBy[1] = 2; break;
    case kMaskedDecalShader: cb.layerBy[0] = 1, cb.layerBy[2] = -1, mask = 4, mod = 6; break;
    default: return out;
    }
    std::fill_n(cb.tint, 3, 0.0f);
    if (light)
        if (const float* c = pixel_const(m, light))
            for (int i = 0; i < 3; ++i) cb.tint[i] = shader == kDecalGlowShader ? c[i] : c[0];
    if (light && !cb.layerBy[0] && !cb.layerBy[1] && !cb.tint[0]) return out;   // its light is off
    for (const GameSamplerCPU& s : m.samplers) {
        if (s.engineRole || s.gameTex < 0 || s.gameTex >= int(model.textures.size())) continue;
        const ModelTextureCPU& t = model.textures[size_t(s.gameTex)];
        if (int(s.slot) == top) out.glow = make_srv(t.rgba, t.width, t.height);
        else if (int(s.slot) == mask) out.mask = make_srv(t.rgba, t.width, t.height);
        else if (int(s.slot) == mod) out.pane = make_srv(t.rgba, t.width, t.height);
    }
    if (!out.glow || (mask >= 0 && !out.mask)) return GlassGPU{};
    for (const RecipeSampler& s : m.recipe->samplers) {
        const uint32_t uv = s.uvSets.empty() ? 0 : uint32_t(std::clamp(s.uvSets.front(), 0, 7));
        if (s.slot == top) cb.coverUv = uv;
        else if (s.slot == mask) cb.maskUv = uv;
    }
    cb.cover = out.mask ? 1.0f : 0.0f;
    cb.pane = out.pane ? 1.0f : 0.0f;
    cb.opacity = float(GlassOpacity::Layer);
    out.on = true;
    return out;
}

GlassGPU build_gate(const GameMaterial& m, const ModelMaterialCPU& mat, const ModelPreview& model) {
    GlassGPU out;
    // Known by its shader: the name of a constant alone does not say what is done with it.
    if (!g_glassPs || !m.recipe || !m.recipe->decoded || m.recipe->psNormHash != kGateShader) return out;
    for (const GameSamplerCPU& s : m.samplers) {
        if (s.slot > 1 || s.engineRole || s.gameTex < 0 || s.gameTex >= int(model.textures.size())) continue;
        const ModelTextureCPU& t = model.textures[size_t(s.gameTex)];
        (s.slot == 0 ? out.cover : out.mask) = make_srv(t.rgba, t.width, t.height);
    }
    if (!out.cover || !out.mask) return out;
    out.cb.coverUv = 1;   // read off its vertex and pixel shader
    out.cb.maskUv = 0;
    out.cb.opacity = float(GlassOpacity::Gate);
    set_gate_colours(out.cb, mat, nullptr);
    out.on = out.blended = true;
    return out;
}

void set_gate_colours(GlassCB& cb, const ModelMaterialCPU& m, const LiveConstants* now) {
    if (cb.opacity != float(GlassOpacity::Gate)) return;
    if (const auto* c = material_constant(m, "colhi", now)) std::copy_n(c->data(), 3, cb.gateHi);
    if (const auto* c = material_constant(m, "collow", now)) std::copy_n(c->data(), 3, cb.gateLo);
    if (const auto* c = material_constant(m, "texmult", now)) cb.gateMult = (*c)[0];
}

namespace {

/// Its constants, textures and vertex shader.
void bind_glass(const GlassGPU& glass, Vec3 eye) {
    GlassCB cb = glass.cb;
    cb.eye[0] = eye.x; cb.eye[1] = eye.y; cb.eye[2] = eye.z;
    D3D11_MAPPED_SUBRESOURCE ms;
    if (SUCCEEDED(g_ctx->Map(g_glassCb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
        std::memcpy(ms.pData, &cb, sizeof cb);
        g_ctx->Unmap(g_glassCb.Get(), 0);
    }
    ID3D11Buffer* cbs[] = {g_glassCb.Get()};
    g_ctx->VSSetConstantBuffers(1, 1, cbs);
    g_ctx->PSSetConstantBuffers(1, 1, cbs);
    g_ctx->IASetInputLayout(g_glassIl.Get());
    g_ctx->VSSetShader(g_glassVs.Get(), nullptr, 0);
    ID3D11ShaderResourceView* srvs[7] = {glass.cover.Get(), nullptr, nullptr, glass.mask.Get(), glass.glow.Get(), glass.pane.Get(), glass.cube.Get()};
    g_ctx->PSSetShaderResources(0, 7, srvs);
}

void bind_full() {
    g_ctx->IASetInputLayout(g_il.Get());
    g_ctx->VSSetShader(g_vs.Get(), nullptr, 0);
    g_ctx->PSSetShader(g_ps.Get(), nullptr, 0);
}

} // namespace

void draw_layer(const SubMesh& s, const MaterialGPU& mat, Vec3 eye) {
    const float bf[4] = {0, 0, 0, 0};
    bind_glass(mat.layer, eye);
    g_ctx->PSSetShader(g_glassPs.Get(), nullptr, 0);
    g_ctx->OMSetBlendState(g_blendGlass.Get(), bf, 0xffffffff);
    g_ctx->OMSetDepthStencilState(g_dssEqual.Get(), 0);
    g_ctx->DrawIndexed(s.indexCount, s.indexStart, 0);
    g_ctx->OMSetDepthStencilState(g_dss.Get(), 0);
    g_ctx->OMSetBlendState(g_blendOpaque.Get(), bf, 0xffffffff);
    bind_full();
}

void draw_glass_depth(const SubMesh& s, const MaterialGPU& mat, Vec3 eye) {
    const float bf[4] = {0, 0, 0, 0};
    bind_glass(mat.glass, eye);
    g_ctx->RSSetState(g_rsSolid.Get());
    g_ctx->PSSetShader(nullptr, nullptr, 0);
    g_ctx->OMSetBlendState(g_blendNoColour.Get(), bf, 0xffffffff);
    g_ctx->OMSetDepthStencilState(g_dss.Get(), 0);
    g_ctx->DrawIndexed(s.indexCount, s.indexStart, 0);
    bind_full();
}

void draw_glass(const SubMesh& s, const MaterialGPU& mat, Vec3 eye) {
    const float bf[4] = {0, 0, 0, 0};
    bind_glass(mat.glass, eye);
    if (mat.glass.blended) {
        g_ctx->PSSetShader(g_glassPs.Get(), nullptr, 0);
        g_ctx->OMSetBlendState(g_blendGlass.Get(), bf, 0xffffffff);
        g_ctx->RSSetState(g_rsCullFront.Get());
        g_ctx->DrawIndexed(s.indexCount, s.indexStart, 0);
        g_ctx->RSSetState(g_rsCullBack.Get());
        g_ctx->DrawIndexed(s.indexCount, s.indexStart, 0);
    } else {
        // Its depth first, then the nearest surface alone: a closed bottle tints what is behind
        // it once, as in the game, not once per wall.
        g_ctx->RSSetState(g_rsSolid.Get());
        g_ctx->PSSetShader(nullptr, nullptr, 0);
        g_ctx->OMSetBlendState(g_blendNoColour.Get(), bf, 0xffffffff);
        g_ctx->OMSetDepthStencilState(g_dss.Get(), 0);
        g_ctx->DrawIndexed(s.indexCount, s.indexStart, 0);
        g_ctx->PSSetShader(g_glassPs.Get(), nullptr, 0);
        g_ctx->OMSetBlendState((mat.glass.pane ? g_blendPane : g_blendGlass).Get(), bf, 0xffffffff);
        g_ctx->OMSetDepthStencilState(g_dssEqual.Get(), 0);
        g_ctx->DrawIndexed(s.indexCount, s.indexStart, 0);
        g_ctx->OMSetDepthStencilState(g_dss.Get(), 0);
    }
    bind_full();
}

} // namespace castlemist::render
