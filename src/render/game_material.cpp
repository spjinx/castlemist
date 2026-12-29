/// @file
/// @brief Building D3D pipeline objects out of the game's own bgfx (DXBC) material shaders.

#include "detail/state.h"

#include "detail/backlight_hold.h"
#include "detail/game_light_axes.h"
#include "detail/game_uniforms.h"
#include "castlemist/extract/material_edit.h"
#include "castlemist/native/gw2model.hpp"

#include "detail/light_calib.h"
#include "detail/preview_rig.h"
#include "world_materials.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <d3d11shader.h>
#include <d3dcompiler.h>
#include <map>
#include <string>

namespace castlemist::render {

static const D3D11_BLEND kBgfxBlendFactor[14][2] = {
    { D3D11_BLEND(0),               D3D11_BLEND(0)               }, // 0 ignored
    { D3D11_BLEND_ZERO,             D3D11_BLEND_ZERO             }, // 1 ZERO
    { D3D11_BLEND_ONE,              D3D11_BLEND_ONE              }, // 2 ONE
    { D3D11_BLEND_SRC_COLOR,        D3D11_BLEND_SRC_ALPHA        }, // 3 SRC_COLOR
    { D3D11_BLEND_INV_SRC_COLOR,    D3D11_BLEND_INV_SRC_ALPHA    }, // 4 INV_SRC_COLOR
    { D3D11_BLEND_SRC_ALPHA,        D3D11_BLEND_SRC_ALPHA        }, // 5 SRC_ALPHA
    { D3D11_BLEND_INV_SRC_ALPHA,    D3D11_BLEND_INV_SRC_ALPHA    }, // 6 INV_SRC_ALPHA
    { D3D11_BLEND_DEST_ALPHA,       D3D11_BLEND_DEST_ALPHA       }, // 7 DST_ALPHA
    { D3D11_BLEND_INV_DEST_ALPHA,   D3D11_BLEND_INV_DEST_ALPHA   }, // 8 INV_DST_ALPHA
    { D3D11_BLEND_DEST_COLOR,       D3D11_BLEND_DEST_ALPHA       }, // 9 DST_COLOR
    { D3D11_BLEND_INV_DEST_COLOR,   D3D11_BLEND_INV_DEST_ALPHA   }, // a INV_DST_COLOR
    { D3D11_BLEND_SRC_ALPHA_SAT,    D3D11_BLEND_ONE              }, // b SRC_ALPHA_SAT
    { D3D11_BLEND_BLEND_FACTOR,     D3D11_BLEND_BLEND_FACTOR     }, // c FACTOR
    { D3D11_BLEND_INV_BLEND_FACTOR, D3D11_BLEND_INV_BLEND_FACTOR }, // d INV_FACTOR
};
// bgfx blend equation table (s_blendEquation).
static const D3D11_BLEND_OP kBgfxBlendEquation[5] = {
    D3D11_BLEND_OP_ADD, D3D11_BLEND_OP_SUBTRACT, D3D11_BLEND_OP_REV_SUBTRACT,
    D3D11_BLEND_OP_MIN, D3D11_BLEND_OP_MAX,
};
D3D11_BLEND bgfx_blend(uint32_t v, int col = 0) {
    return (v < 14) ? kBgfxBlendFactor[v][col & 1] : D3D11_BLEND_ONE;
}

// Decodes a bgfx 64-bit render-state word's blend fields into a real D3D11
// blend state (BGFX_STATE_BLEND_SHIFT=12, EQUATION_SHIFT=28,
// ALPHA_TO_COVERAGE=bit35 -- same layout bgfx's D3D11 renderer uses). Returns
// null when the word has no blend bits set (opaque / unknown). Shared by the
// game-shader material path (build_game_materials) and the reconstruction
// material path (build below) so BOTH draw transparent materials with the
// material's own real blend function instead of a single hardcoded
// SrcAlpha/InvSrcAlpha guess.
// Render-target write mask, built exactly as the engine builds it from an effect's
// shaderPassFlags (Gw2-64 sub_140AAFDB0, BgfxDraw.cpp):
//
//     if (flags & 0x0004)  mask = 0                 // depth-only pass
//     else                 mask = (flags & 0x0008 ? 0 : RGB)
//                               | (flags & 0x4000 ? 0 : A)
//
// bgfx then hands `state & 0xF` straight to D3D11 as RenderTargetWriteMask
// (sub_140B744E0 masks the state with 0xFFFFFF00F and does
// `LOBYTE(desc.RenderTargetWriteMask) = state & 0xF`), and the bit order matches
// D3D11_COLOR_WRITE_ENABLE_* one-for-one.
//
// This replaces the old hardcoded "blended draws get mask 7, everything else 15".
// The observation behind that was right -- in the capture every blended draw does
// use mask 7, because the target's alpha is a submodel/stencil id the opaque pass
// owns -- but the cause is the 0x4000 flag on those effects, not the fact that
// they blend. Reading it off the flag also covers the opaque effects that mask
// alpha and the (rare) blended ones that do not.
UINT8 game_write_mask(uint32_t passFlags) {
    if (passFlags & 0x0004u) return 0;
    UINT8 m = 0;
    if (!(passFlags & 0x0008u))
        m |= D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
    if (!(passFlags & 0x4000u)) m |= D3D11_COLOR_WRITE_ENABLE_ALPHA;
    return m;
}

// Blending DISABLED, write mask from the effect's own shaderPassFlags. This is the
// opaque counterpart of make_blend_state_from_bgfx: the game's material pass does
// not use one shared all-channel opaque state, it masks per effect (a real frame
// shows One/Zero at mask 15, 7 and 8 side by side). Binding mask 15 for everything
// let a shader that writes no meaningful alpha -- most of them write a StencilId
// there -- stamp that value over the target's alpha channel.
D3D11_BLEND_DESC game_opaque_blend_desc(uint32_t passFlags) {
    D3D11_BLEND_DESC bd{};
    bd.RenderTarget[0].BlendEnable = FALSE;
    bd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlend = D3D11_BLEND_ZERO;
    bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
    bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].RenderTargetWriteMask = game_write_mask(passFlags);
    return bd;
}

ComPtr<ID3D11BlendState> make_opaque_blend_state(uint32_t passFlags) {
    ComPtr<ID3D11BlendState> out;
    if (!g_dev) return out;
    const D3D11_BLEND_DESC bd = game_opaque_blend_desc(passFlags);
    g_dev->CreateBlendState(&bd, &out);
    return out;
}

bool game_blend_desc(uint64_t st, uint32_t passFlags, D3D11_BLEND_DESC& out) {
    uint32_t blend = (uint32_t)((st >> 12) & 0xffff);
    if (blend == 0) return false;
    uint32_t equ = (uint32_t)((st >> 28) & 0x3f);
    uint32_t srcRGB = blend & 0xf, dstRGB = (blend >> 4) & 0xf, srcA = (blend >> 8) & 0xf, dstA = (blend >> 12) & 0xf;
    uint32_t equRGB = equ & 0x7, equA = (equ >> 3) & 0x7;
    D3D11_BLEND_DESC bd{};
    bd.AlphaToCoverageEnable = (st & 0x0000000800000000ull) != 0; // BGFX_STATE_BLEND_ALPHA_TO_COVERAGE
    bd.RenderTarget[0].BlendEnable = TRUE;
    bd.RenderTarget[0].SrcBlend = bgfx_blend(srcRGB, 0);
    bd.RenderTarget[0].DestBlend = bgfx_blend(dstRGB, 0);
    bd.RenderTarget[0].BlendOp = kBgfxBlendEquation[equRGB < 5 ? equRGB : 0];
    bd.RenderTarget[0].SrcBlendAlpha = bgfx_blend(srcA ? srcA : 2, 1);
    bd.RenderTarget[0].DestBlendAlpha = bgfx_blend(dstA ? dstA : 1, 1);
    bd.RenderTarget[0].BlendOpAlpha = kBgfxBlendEquation[equA < 5 ? equA : 0];
    bd.RenderTarget[0].RenderTargetWriteMask = game_write_mask(passFlags);
    out = bd;
    return true;
}

ComPtr<ID3D11BlendState> make_blend_state_from_bgfx(uint64_t st, uint32_t passFlags) {
    ComPtr<ID3D11BlendState> out;
    if (!g_dev) return out;
    D3D11_BLEND_DESC bd;
    if (!game_blend_desc(st, passFlags, bd)) return out;
    g_dev->CreateBlendState(&bd, &out);
    return out;
}

// Size a cbuffer to the largest register the shader actually reads (bgfx's
// constBufSize can be smaller than the DXBC's CB0 declaration).
UINT game_cb_size(const std::vector<GameShaderUniform>& u, uint32_t constBuf) {
    UINT need = constBuf;
    for (const auto& x : u) {
        if (x.type == 0) continue;
        UINT end = (UINT)x.byteOff + (UINT)x.vec4s * 16;
        if (end > need) need = end;
    }
    UINT sz = (need + 15) & ~15u;
    return sz < 16 ? 16 : sz;
}
void game_fill_cb(std::vector<uint8_t>& buf, const std::vector<GameShaderUniform>& u,
                  const std::map<std::string, std::vector<float>>& vals,
                  const std::vector<GameConstOverride>& consts) {
    std::fill(buf.begin(), buf.end(), (uint8_t)0);
    for (const auto& x : u) {
        if (x.type == 0) continue;
        auto it = vals.find(x.name);
        if (it == vals.end()) continue;
        size_t n = std::min((size_t)x.vec4s * 16, it->second.size() * 4);
        if ((size_t)x.byteOff + n <= buf.size()) std::memcpy(buf.data() + x.byteOff, it->second.data(), n);
    }
    // Per-material MatConstants overwrite the shared fill at their exact offsets
    // (glow/spec/scroll/tint/etc.) -- these are what make effect materials look right.
    for (const auto& c : consts) {
        if ((size_t)c.byteOff + sizeof(c.value) <= buf.size())
            std::memcpy(buf.data() + c.byteOff, c.value, sizeof(c.value));
    }
}
ComPtr<ID3D11Buffer> game_build_cb(const std::vector<GameShaderUniform>& u, uint32_t constBuf,
                                   const std::map<std::string, std::vector<float>>& vals,
                                   const std::vector<GameConstOverride>& consts) {
    UINT sz = game_cb_size(u, constBuf);
    std::vector<uint8_t> buf(sz, 0);
    game_fill_cb(buf, u, vals, consts);
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE; bd.ByteWidth = sz;
    D3D11_SUBRESOURCE_DATA sd{}; sd.pSysMem = buf.data();
    ComPtr<ID3D11Buffer> b;
    g_dev->CreateBuffer(&bd, &sd, &b);
    return b;
}
void game_update_cb(ID3D11Buffer* b, const std::vector<GameShaderUniform>& u, uint32_t constBuf,
                    const std::map<std::string, std::vector<float>>& vals,
                    const std::vector<GameConstOverride>& consts) {
    if (!b) return;
    UINT sz = game_cb_size(u, constBuf);
    std::vector<uint8_t> buf(sz, 0);
    game_fill_cb(buf, u, vals, consts);
    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(g_ctx->Map(b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        std::memcpy(m.pData, buf.data(), sz);
        g_ctx->Unmap(b, 0);
    }
}

void game_uv_scrolls(const std::vector<GameShaderUniform>& u, const std::vector<ModelTexTransformCPU>& tts,
                     std::vector<GameUvScroll>& out) {
    auto find = [&](const std::string& name) -> const GameShaderUniform* {
        for (const auto& x : u)
            if (x.type != 0 && x.name == name) return &x;
        return nullptr;
    };
    uint32_t done = 0;  // uvIndex bits already written: the first animating entry per set wins
    for (const ModelTexTransformCPU& t : tts) {
        if (t.uvIndex >= kGameTexTransforms || (done >> t.uvIndex & 1u) || !tex_transform_animates(t)) continue;
        const std::string k = "TexTransform" + std::to_string(t.uvIndex);
        const GameShaderUniform* a = find(k + "A");
        const GameShaderUniform* b = find(k + "B");
        if (!a && !b) continue;
        done |= 1u << t.uvIndex;
        if (a) out.push_back({a->byteOff, 0, t.scroll[0], t.uvIndex});
        if (b) out.push_back({b->byteOff, 1, t.scroll[1], t.uvIndex});
    }
}

float game_uv_scroll_offset(float rate, double seconds, float unitSeconds) {
    ModelTexTransformCPU t;
    t.scroll[0] = rate;
    float off[2];
    uv_scroll_offset(t, seconds, unitSeconds, off);
    return off[0];
}

void game_tex_transform_consts(const std::vector<GameShaderUniform>& u, const std::vector<ModelTexTransformCPU>& tts,
                               double seconds, std::vector<GameConstOverride>& out) {
    game_uv_transform_consts(u, tts, seconds, nullptr, out);
}

void game_uv_transform_consts(const std::vector<GameShaderUniform>& u, const std::vector<ModelTexTransformCPU>& tts,
                              double seconds, const castlemist::extract::ClipMaterialFrame* clip,
                              std::vector<GameConstOverride>& out) {
    // Per UV set: the static scroll's wrapped offset per axis, and whether the set has one.
    float off[kGameTexTransforms][2] = {};
    uint32_t written = 0;
    std::vector<GameUvScroll> s;
    game_uv_scrolls(u, tts, s);
    for (const GameUvScroll& x : s) {
        if (x.uvSet < 0 || x.uvSet >= kGameTexTransforms) continue;
        off[x.uvSet][x.axis] = game_uv_scroll_offset(x.rate, seconds, 1.0f);
        written |= 1u << x.uvSet;
    }
    if (clip)
        for (int n = 0; n < kGameTexTransforms && n < castlemist::extract::kClipUvSets; ++n) {
            if (!(clip->uvDriven >> n & 1u)) continue;
            off[n][0] += clip->uvOffset[n][0];
            off[n][1] += clip->uvOffset[n][1];
            written |= 1u << n;
        }
    for (int n = 0; n < kGameTexTransforms; ++n) {
        if (!(written >> n & 1u)) continue;
        const std::string k = "TexTransform" + std::to_string(n);
        for (const auto& x : u) {
            if (x.type == 0) continue;
            if (x.name == k + "A") out.push_back({x.byteOff, {1, 0, off[n][0], 0}});
            else if (x.name == k + "B") out.push_back({x.byteOff, {0, 1, off[n][1], 0}});
        }
    }
}

void game_clip_const_slots(const std::vector<GameShaderUniform>& vsU, const std::vector<GameShaderUniform>& psU,
                           const std::vector<uint32_t>& tokens, std::vector<GameClipConstSlot>& out) {
    for (uint32_t t : tokens) {
        const std::string name = castlemist::model::decodeToken23(t);
        if (name.empty()) continue;
        for (int stage = 0; stage < 2; ++stage)
            for (const auto& x : stage ? psU : vsU) {
                if (x.type == 0 || castlemist::extract::is_engine_uniform(x.name)) continue;
                if (castlemist::model::canonicalTokenName23(x.name) != name) continue;
                out.push_back({t, x.byteOff, stage == 1});
                break;   // the first live uniform of that name, as game_shader.cpp's bind_consts
            }
    }
}

void game_clip_const_overrides(const std::vector<GameClipConstSlot>& slots, const castlemist::extract::ClipMaterialFrame& f,
                               std::vector<GameConstOverride>& vs, std::vector<GameConstOverride>& ps) {
    for (const auto& c : f.consts)
        for (const GameClipConstSlot& sl : slots) {
            if (sl.token != c.token) continue;
            GameConstOverride o;
            o.byteOff = sl.byteOff;
            for (int q = 0; q < 4; ++q) o.value[q] = c.value[q];
            (sl.pixel ? ps : vs).push_back(o);
        }
}

bool game_mat_scrolls(const GameMatGPU& g) {
    std::vector<GameConstOverride> probe;
    game_tex_transform_consts(g.vsU, g.texTransforms, 0.0, probe);
    game_tex_transform_consts(g.psU, g.texTransforms, 0.0, probe);
    return !probe.empty();
}

void game_update_mat_cbs(GameMatGPU& g, const std::map<std::string, std::vector<float>>& vals, double seconds,
                         const castlemist::extract::ClipMaterialFrame* clip) {
    if (clip && clip->empty()) clip = nullptr;
    if (g.texTransforms.empty() && !clip) {
        game_update_cb(g.vcb.Get(), g.vsU, g.vsCB, vals, g.vsConsts);
        game_update_cb(g.pcb.Get(), g.psU, g.psCB, vals, g.psConsts);
        return;
    }
    g.vsFrame = g.vsConsts;
    game_uv_transform_consts(g.vsU, g.texTransforms, seconds, clip, g.vsFrame);
    g.psFrame = g.psConsts;
    game_uv_transform_consts(g.psU, g.texTransforms, seconds, clip, g.psFrame);
    // The clip's constants last, so they win over the material's own (and a live edit's).
    if (clip) game_clip_const_overrides(g.clipConstSlots, *clip, g.vsFrame, g.psFrame);
    game_update_cb(g.vcb.Get(), g.vsU, g.vsCB, vals, g.vsFrame);
    game_update_cb(g.pcb.Get(), g.psU, g.psCB, vals, g.psFrame);
}
// GVertex byte offset for a VS input semantic. GVertex now carries all 8 UV sets
// (UV0 at 48, UV1..7 at 56 in 8-byte steps) so multi-UV game materials sample the
// correct detail/decal channels (matches gw2gsviewer's castlemist::model::Vertex layout).
UINT game_sem_off(const char* s, UINT idx) {
    if (!std::strcmp(s, "POSITION")) return 0;
    if (!std::strcmp(s, "NORMAL")) return 12;
    if (!std::strcmp(s, "TANGENT")) return 24;
    if (!std::strcmp(s, "BINORMAL") || !std::strcmp(s, "BITANGENT")) return 36;
    if (!std::strcmp(s, "TEXCOORD")) return 48 + 8 * (idx > 7 ? 7 : idx);
    if (!std::strcmp(s, "BLENDINDICES")) return 112;
    if (!std::strcmp(s, "BLENDWEIGHT")) return 128;
    if (!std::strcmp(s, "COLOR")) return offsetof(GVertex, col);
    return 0;
}

bool game_input_layout(const std::vector<uint8_t>& vsDXBC, std::vector<std::string>& sem,
                       std::vector<D3D11_INPUT_ELEMENT_DESC>& il) {
    sem.clear();
    il.clear();
    ComPtr<ID3D11ShaderReflection> refl;
    if (vsDXBC.empty() || FAILED(D3DReflect(vsDXBC.data(), vsDXBC.size(), IID_ID3D11ShaderReflection,
                                            reinterpret_cast<void**>(refl.GetAddressOf()))))
        return false;
    D3D11_SHADER_DESC sdesc{};
    refl->GetDesc(&sdesc);
    sem.resize(sdesc.InputParameters);   // sized once: the descriptions point into it
    for (UINT i = 0; i < sdesc.InputParameters; i++) {
        D3D11_SIGNATURE_PARAMETER_DESC pd{};
        refl->GetInputParameterDesc(i, &pd);
        sem[i] = pd.SemanticName ? pd.SemanticName : "";
    }
    for (UINT i = 0; i < sdesc.InputParameters; i++) {
        D3D11_SIGNATURE_PARAMETER_DESC pd{};
        refl->GetInputParameterDesc(i, &pd);
        D3D11_INPUT_ELEMENT_DESC e{};
        e.SemanticName = sem[i].c_str();
        e.SemanticIndex = pd.SemanticIndex;
        e.Format = (pd.Mask <= 3) ? DXGI_FORMAT_R32G32_FLOAT : DXGI_FORMAT_R32G32B32_FLOAT;
        // The skinned feed (VS variant 1): GVertex keeps four uint32 bone indices
        // and four float weights, and the game's skinned VS reads all four of each
        // (BLENDINDICES as uint4, PROVEN from AMAT 75863's VS 9; map-game-look-plan.md §8).
        if (sem[i] == "BLENDINDICES" || sem[i] == "BLENDWEIGHT")
            e.Format = pd.ComponentType == D3D_REGISTER_COMPONENT_UINT32 ? DXGI_FORMAT_R32G32B32A32_UINT
                       : pd.ComponentType == D3D_REGISTER_COMPONENT_SINT32 ? DXGI_FORMAT_R32G32B32A32_SINT
                                                                            : DXGI_FORMAT_R32G32B32A32_FLOAT;
        // Four bytes, in the file's own order (B, G, R, A) as Game 1:1 uploads them; GVertex
        // holds them as R, G, B, A.
        if (sem[i] == "COLOR") e.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        e.AlignedByteOffset = game_sem_off(sem[i].c_str(), pd.SemanticIndex);
        e.InputSlotClass = D3D11_INPUT_PER_VERTEX_DATA;
        il.push_back(e);
    }
    return true;
}


// A tool preview's own light (g_ambient, g_sun_scale): the SH ambient and the sun
// colour scaled. 1 and 1 (the main view's) change nothing.
static void scale_preview_light(GameVals& vals) {
    const float amb = std::clamp(g_ambient, 0.0f, 3.0f), sun = std::clamp(g_sun_scale, 0.0f, 4.0f);
    if (amb == 1.0f && sun == 1.0f) return;
    for (const char* n : {"shRed", "shGreen", "shBlue"})
        if (auto it = vals.find(n); it != vals.end())
            for (float& v : it->second) v *= amb;
    if (auto it = vals.find("shSunColor"); it != vals.end())
        for (size_t k = 0; k < 3 && k < it->second.size(); ++k) it->second[k] *= sun;
}

bool preview_rig_lights() { return g_preview_rig && !g_env_rig_active && !g_scene_mode; }

void apply_env_uniforms() {
    auto put = [&](const char* n, std::initializer_list<float> f) { g_game_vals[n] = std::vector<float>(f); };
    auto put4 = [&](const char* n, const float* f) { g_game_vals[n] = std::vector<float>(f, f + 4); };
    float lit = 1.0f;
    if (const char* e = std::getenv("GW2_LIGHT")) { double v = std::atof(e); if (v > 0.01) lit = static_cast<float>(v); }
    const MapEnvRig& r = g_env_rig;

    // --- Single model / skin with no map env rig: use GW2's OWN preview lighting.
    //
    // This is the case the game itself special-cases. Its Equipment Preview and
    // paper-doll widgets do not light the character from the map at all -- they
    // build a private scene and a fixed 8-light studio rig baked into the .exe
    // (detail/preview_rig.h), then override the backlight globals on top. Feeding
    // those exact values here means a skin in castlemist is lit by the same numbers
    // the client sends its own preview window, verified against a capture rather
    // than dialled in by eye.
    //
    // The rig is in game axes (up is -Z). World here holds the home view's turn too, which
    // stands the model up in the camera's space (up is +Y), so the lights are turned the same way.
    if (preview_rig_lights()) {
        PreviewRigUniforms u = eval_preview_rig(lit);
        for (float* v : {u.shRed, u.shGreen, u.shBlue, u.shSun, u.shSunData, u.backlightDir}) {
            const float game[4] = {v[0], v[1], v[2], v[3]};
            game_light_to_view(game, v);
            if (!g_light_follow) turn_light(g_rig_turn, v);
        }
        // Headlight: same override as the map path -- swing the key light to a
        // camera-relative direction so an orbited model keeps its front lit. The SH
        // ambient (fills/rims/bounce) stays as the rig built it.
        if (g_light_follow) {
            Vec3 t = headlight_toward();
            u.shSun[0] = t.x; u.shSun[1] = t.y; u.shSun[2] = t.z;
            u.shSunData[0] = t.x; u.shSunData[1] = t.y; u.shSunData[2] = t.z;
        }
        put4("shRed", u.shRed); put4("shGreen", u.shGreen); put4("shBlue", u.shBlue);
        put4("shSun", u.shSun); put4("shSunColor", u.shSunColor); put4("shSunData", u.shSunData);
        put4("BacklightColor", u.backlightColor);
        put4("BacklightDirection", u.backlightDir);
        put("SunColor", {0, 0, 0, 0});
        put("SunDirection", {-u.shSun[0], -u.shSun[1], -u.shSun[2], 0}); // travel dir
        scale_preview_light(g_game_vals);
        return;
    }

    // --- Map scene (or preview rig disabled): drive the rig from the env chunk
    // (game_map_env_uniforms). ---
    float sd[3] = {r.sunDir[0], r.sunDir[1], r.sunDir[2]};
    // Single-model view with the headlight on: the game SH sun follows the camera
    // too (angle from the "light angle" slider), so a skin in Shader mode stays
    // lit from the front. Map scenes keep their real env sun.
    if (g_light_follow && !g_scene_mode) { Vec3 t = headlight_toward(); sd[0] = t.x; sd[1] = t.y; sd[2] = t.z; }
    game_map_env_uniforms(g_game_vals, r, sd, lit);
    if (!g_scene_mode) scale_preview_light(g_game_vals);
}

// The map-scene rig as the forward materials read it (detail/game_uniforms.h).
void game_map_env_uniforms(GameVals& vals, const MapEnvRig& r, const float sunToward[3], float lit) {
    auto put = [&](const char* n, std::initializer_list<float> f) { vals[n] = std::vector<float>(f); };
    // The backlight pair has no MapEnvRig field yet (the mapc `env` chunk does carry
    // backlightColor/backlightIntensity -- see docs/research/gw2-map-lighting.md --
    // we just don't parse them), so write an explicit zero rather than leave the
    // cbuffer slot to chance. Zero = no backlight, which is the safe neutral.
    put("BacklightColor", {0, 0, 0, 0});
    put("BacklightDirection", {0, 0, 1, 0});

    float sd[3] = {sunToward[0], sunToward[1], sunToward[2]};
    { float l = std::sqrt(sd[0]*sd[0] + sd[1]*sd[1] + sd[2]*sd[2]); if (l > 1e-6f) { sd[0]/=l; sd[1]/=l; sd[2]/=l; } }
    put("shSun", {sd[0], sd[1], sd[2], 0});
    put("shSunData", {sd[0], sd[1], sd[2], 0});
    // Calibrated against the REAL light buffer, not by eye. Decoding the game's own
    // buffer (sample1 RT 6826, x4) gives this distribution over the frame:
    //     p1 0.32   p10 0.49   p25 0.78   p50 0.98   p90 1.06   max 1.28
    // Two things to match: a fully lit surface sits near 1.0-1.28, and -- easy to
    // miss -- the buffer NEVER drops below ~0.32, so shadowed sides stay well off
    // black.
    //
    // These are the same numbers the forward materials want. GW2's deferred light
    // pass and its forward material shaders run the SAME model off the SAME rig:
    //     colour = dot(float4(N,1), sh{Red,Green,Blue})            // SH ambient
    //            + saturate(dot(float4(N,1), shSun)) * shSunColor  // sun
    // (deferred: sample1 ps 8641 cb0[50..54]; forward: AMAT 135429 ps 4 cb0[1..6]),
    // so one calibration serves both.
    //
    // Solved for the measured targets rather than dialled in: with
    // luminance(sunColor) = 0.92 and luminance(fillColor) = 0.66,
    //     ambient DC  0.32 / 0.66 = 0.49  -> shadow side lands on the measured p1
    //     sun         0.75 / 0.92 = 0.82  -> 0.32 + 0.75 = 1.07, the measured p90
    // The previous 0.62 sun / 0.12 ambient gave ~0.68 lit and ~0.08 shadow: about
    // 4x too dark in shadow. That was survivable only because a 1.9x post exposure
    // and 1.18 gamma sat on top of it; both are gone now (they were compensating for
    // the unlit normal-prepass shader being drawn), so the rig has to be right here.
    // (kCalibSunLum = 0.919, kCalibFillLum = 0.656: the default sun / fill
    // luminances; detail/light_calib.h, shared with WorldView's textured shaders.)
    // Those two are the DEFAULT rig's luminances, so they did not move when
    // parseMapEnv's R/B swap was fixed (final review I1). A map's own rig did:
    // its colours now arrive R, G, B instead of B, G, R, so a warm sun gains
    // luminance (red weighs 0.2126, blue 0.0722) and a cool fill loses some.
    // The measured targets above came from the game's light buffer, not from
    // castlemist's reading of the rig, so the calibration itself stands.
    float sunC[3], amb[3];
    calibrated_light(r.sunColor, r.sunIntensity, r.fillColor, r.fillIntensity, lit, sunC, amb);
    put("shSunColor", {sunC[0], sunC[1], sunC[2], 1});
    // SH-ambient DC from the intensity-weighted fill/sky colour, plus a modest
    // up-facing sky gradient (.y). The floor is the measured p1 (~0.32 luminance),
    // so shadow sides keep material detail exactly as the game's buffer does.
    float aR = amb[0], aG = amb[1], aB = amb[2];
    const float gy = 0.30f;                              // share of ambient added to the .y (sky) term
    put("shRed",   {0, aR*gy, 0, aR});
    put("shGreen", {0, aG*gy, 0, aG});
    put("shBlue",  {0, aB*gy, 0, aB});
    put("SunColor", {0, 0, 0, 0});
    put("SunDirection", {-sd[0], -sd[1], -sd[2], 0}); // travel direction = -toward-light
}

// The engine uniforms that are neither rig nor camera (detail/game_uniforms.h).
void game_base_uniforms(GameVals& vals, float lit) {
    auto put = [&](const char* n, std::initializer_list<float> f) { vals[n] = std::vector<float>(f); };
    // Identity for every UV set a VS may transform. Only 0 and 1 used to be filled, so a
    // VS reading TexTransform2..4 (AMAT 3845942) got zeros and every texture on those UV
    // sets sampled the single texel at (0, 0).
    for (int n = 0; n < kGameTexTransforms; ++n) {
        const std::string k = "TexTransform" + std::to_string(n);
        put((k + "A").c_str(), {1, 0, 0, 0});
        put((k + "B").c_str(), {0, 1, 0, 0});
    }
    // `LightBuffer` is NOT a scalar -- it is the engine's shared range-compression
    // constant VECTOR, and each lane means something different. Measured identical in
    // every material cbuffer of the capture (sample1 eid 1650 cb0[0], and the light
    // pass's own cb0[0] at eid 1599):
    //
    //     .x = 0.25   light-buffer ENCODE  (the light pass ends `mul o0, light, .x`)
    //     .y = 4.0    light-buffer DECODE  (materials do `light * .y`)
    //     .z = 1/128  reciprocal of .w
    //     .w = 128    SPECULAR POWER scale (`pow(NdotH, gloss * .w)`)
    //
    // This used to broadcast 0.8 into all four lanes, which silently wrecked the two
    // lanes that are not the decode: every shader computing specular got an exponent
    // of gloss*0.8 instead of gloss*128, turning a tight highlight into a wash across
    // the whole surface.
    //
    // Only the DECODE is ours to change: our light buffer is stored display-referred
    // rather than pre-divided by 4 (see kLightBufferDecode in state.h), so the
    // matching decode is 1.0 and `buffer * decode` lands on the same physical light
    // as the game's 0.245 * 4.0. The other three lanes are the game's own values.
    put("LightBuffer", {kLightBufferEncode * 0.25f, kLightBufferDecode * lit, 1.0f / 128.0f, 128.0f});
    // Character shaders pass the light through this curve: left unset they draw black.
    put("CharLightCurve", {kCharLightCurve[0], kCharLightCurve[1], kCharLightCurve[2], kCharLightCurve[3]});
    put("fxclr", {1, 1, 1, 1});                        // stipple-fade visibility (0 = discards all)
    put("StippleDensity", {0, 0, 0, 0}); put("StencilId", {0, 0, 0, 0});
    // Paired with ScreenDims in the deferred light-buffer fetch:
    //     uv = (screenPos.xy + TexelOffset.x) * ScreenDims.xy
    // Zero is correct on D3D11, where pixel centres already sit at the half-texel;
    // this is the D3D9-era half-pixel fixup. Set explicitly so the value is a
    // decision rather than an unwritten cbuffer slot that happens to be zero.
    put("TexelOffset", {0, 0, 0, 0});
    put("AmbientColor", {0, 0, 0, 0}); put("fadedif", {1, 1, 1, 1});
    // Alpha-test reference. Measured from a real frame: the material cbuffer holds
    // 0.25 here, and every cutout shader discards where diffuse alpha < 0.25 (they
    // spell it `saturate(2a) < 0.5`). Leaving this at 0 disabled the cutout in the
    // game shaders that read AlphaRef instead of hardcoding the constant, which drew
    // masked geometry (foliage, grates, hair) as solid quads.
    put("AlphaRef", {0.25f, 0.25f, 0.25f, 0.25f});
    put("FogColorNearMinusFar", {0, 0, 0, 0}); put("FogColorFar", {0, 0, 0, 0}); put("FogColorHeight", {0, 0, 0, 0});
    put("FogDepthCue", {0, 0, 0, 0}); put("FogParam0", {0, 0, 0, 0});
    put("WorldToShadowA", {0, 0, 0, 0}); put("WorldToShadowB", {0, 0, 0, 0}); put("WorldToShadowC", {0, 0, 0, 0});
    // Shadowing, explicitly disabled rather than left to chance. The lit material
    // shaders sample the shadow map at gSs15 (bound to solid WHITE by
    // build_one_game_mat) and then fade the result with WorldToShadowD:
    //     shadow = saturate(v7.w * WorldToShadowD.x + WorldToShadowD.y)
    // blended toward the sampled value. With a white map and D = 0 the whole chain
    // collapses to shadow = 1.0 (fully lit) -- traced through the real shader,
    // AMAT 135429 ps 4 instructions 8..30. That is the right offline answer: we
    // have no shadow-caster render, so nothing should be in shadow.
    put("WorldToShadowD", {0, 0, 0, 0});
    // No local lights. GW2's forward materials loop over LightCount point/spot
    // lights supplied per object by the engine; offline there are none, so the model
    // is lit by the global environment rig alone (SH ambient + sun), which is what
    // "lit like the game" means for a map's daylight.
    put("LightCount", {0, 0, 0, 0});
    put("LightPointAndSpotData", {0, 0, 0, 0});
}

void setup_game_uniforms() {
    if (g_game_uniforms_ready) return;
    // Overall brightness knob (env GW2_LIGHT, default 1.0).
    float lit = 1.0f;
    if (const char* e = std::getenv("GW2_LIGHT")) { double v = std::atof(e); if (v > 0.01) lit = static_cast<float>(v); }
    game_base_uniforms(g_game_vals, lit);
    apply_env_uniforms();   // sun + SH ambient from the active environment rig
    g_game_uniforms_ready = true;
}

// rig.sunDir is toward the sun (MapEnvRig); a caller holding env data
// (MapEnvLight::sunDir, the light-travel direction) negates it first.
void set_environment_rig(const MapEnvRig& rig) {
    if (rig.present) { g_env_rig = rig; g_env_rig_active = true; }
    else { g_env_rig = MapEnvRig{}; g_env_rig_active = false; }
    if (g_game_uniforms_ready) apply_env_uniforms();   // live update if already set up
}
void clear_environment_rig() {
    g_env_rig = MapEnvRig{}; g_env_rig_active = false;
    if (g_game_uniforms_ready) apply_env_uniforms();
}
bool environment_rig_active() { return g_env_rig_active; }
bool has_scrolling_materials() {
    if (g_mode != RenderMode::GameShader) return false;
    // The surface's owner, as render() picks it (g_scene_mode && g_scene_shown).
    return (g_scene_mode && g_scene_shown) ? g_scene_game_scrolls : (g_game_any_ok && g_game_scrolls);
}

namespace {

int blint_offset(const std::vector<GameShaderUniform>& us) {
    for (const auto& u : us)
        if (u.name == "blint") return u.byteOff;
    return -1;
}

// The material's `blint` when nothing masks its back light (detail/backlight_hold.h), else 0.
float unmasked_blint(const GameMaterial& c, const ModelPreview& model) {
    const int at = blint_offset(c.psUniforms);
    if (at < 0 || std::none_of(c.psUniforms.begin(), c.psUniforms.end(),
                               [](const auto& u) { return u.name == "BacklightColor"; }))
        return 0.0f;
    const GameSamplerCPU* last = nullptr;   // the material's own texture in the highest slot
    for (const auto& s : c.samplers)
        if (s.engineRole == 0 && (!last || s.slot > last->slot)) last = &s;
    if (!last || !backlight_mask_slot(last->slot) || last->gameTex < 0 ||
        last->gameTex >= static_cast<int>(model.textures.size()))
        return 0.0f;
    const ModelTextureCPU& t = model.textures[last->gameTex];
    if (!solid_white_mask(t.rgba, t.width, t.height)) return 0.0f;
    for (const auto& k : c.psConsts)
        if (k.byteOff == at) return k.value[0];
    return 0.0f;
}

// Holds that value down; one the Material editor set instead stays as set.
void hold_blint(GameMatGPU& g) {
    if (g.heldBlint <= kHeldBlint) return;
    const int at = blint_offset(g.psU);
    for (auto& k : g.psConsts)
        if (k.byteOff == at && k.value[0] == g.heldBlint) k.value[0] = kHeldBlint;
}

} // namespace

// Builds ONE GameMatGPU from a GameMaterial (game DXBC VS+PS, input layout from
// the VS reflection, DYNAMIC cbuffers, one SRV per PS sampler slot). Shared by the
// single-model path (build_game_materials) and the map-scene path
// (build_scene_game_materials) so both extract identically. `albLumSum/albWSum`,
// when non-null, accumulate diffuse-albedo luminance for the single-model auto-
// exposure (the scene path passes null -- it uses the shared exposure). Returns

bool build_one_game_mat(const GameMaterial& c, const ModelPreview& model, GameMatGPU& g,
                        double* albLumSum, double* albWSum,
                        std::vector<ComPtr<ID3D11ShaderResourceView>>* uploaded) {
    if (!c.ok || c.vsDXBC.empty() || c.psDXBC.empty()) return false;
    if (FAILED(g_dev->CreateVertexShader(c.vsDXBC.data(), c.vsDXBC.size(), nullptr, &g.vs))) return false;
    if (FAILED(g_dev->CreatePixelShader(c.psDXBC.data(), c.psDXBC.size(), nullptr, &g.ps))) return false;

    // Input layout from the VS input signature (bgfx keeps the ISGN chunk).
    std::vector<std::string> sem;
    std::vector<D3D11_INPUT_ELEMENT_DESC> il;
    if (!game_input_layout(c.vsDXBC, sem, il)) return false;
    if (FAILED(g_dev->CreateInputLayout(il.data(), static_cast<UINT>(il.size()), c.vsDXBC.data(), c.vsDXBC.size(),
                                        &g.layout)))
        return false;

    g.vsU = c.vsUniforms; g.psU = c.psUniforms; g.vsCB = c.vsConstBuf; g.psCB = c.psConstBuf;
    g.vsConsts = c.vsConsts; g.psConsts = c.psConsts;
    g.texTransforms.clear();
    g.clipPlan = castlemist::extract::ClipMaterialPlan{};
    g.clipConstSlots.clear();
    g.clipAnimated = false;
    g.clipFrame.clear();
    g.clipFrameClip = -2;
    for (const auto& m : model.materials)
        if (m.index == c.index) {
            g.texTransforms = m.texTransforms;
            // What the model's clips animate on this material (clip_material_anim.h), resolved
            // once here: the rest frame, which clip entries reach which target, and the cbuffer
            // slots of its animated constants. render_game_copy then only samples the selected
            // clip's own entries, and only when the playhead moves.
            if (castlemist::extract::material_has_clip_anims(model.animClipUvs, model.animClipConsts, m.materialId,
                                                             m.uvAnimBindings)) {
                g.clipPlan = castlemist::extract::build_clip_material_plan(
                    model.animClipUvs, model.animClipConsts,
                    castlemist::extract::rest_clip_index(model.animClips), m.materialId, m.uvAnimBindings);
                g.clipAnimated = g.clipPlan.animated();
            }
            std::vector<uint32_t> tokens;
            for (const auto& k : g.clipPlan.rest.consts) tokens.push_back(k.token);
            game_clip_const_slots(c.vsUniforms, c.psUniforms, tokens, g.clipConstSlots);
            break;
        }
    g.heldBlint = unmasked_blint(c, model);
    hold_blint(g);
    g.vcb =game_build_cb(g.vsU, g.vsCB, g_game_vals, g.vsConsts);
    g.pcb = game_build_cb(g.psU, g.psCB, g_game_vals, g.psConsts);

    for (const auto& s : c.samplers) {
        if (s.slot < 0 || s.slot >= 16) continue;
        if (s.global == 2) g.srv[s.slot] = make_solid_cube(64);
        else if (s.global == 3) g.srv[s.slot] = make_solid(255, 255, 255, 255); // shadow map: unshadowed
        else if (s.global == 4) g.srv[s.slot] = make_solid_float(kFarSceneDepth); // nothing behind the model
        // Light-buffer / other global engine textures: a dark-grey stand-in
        // (not white) so deferred albedo*lightBuffer terms don't blow out to a
        // flat "lamp". Tunable via GW2_GLOBALLIT (0..255, default 110).
        else if (s.global == 1) {
            int lv = 110;
            if (const char* e = std::getenv("GW2_GLOBALLIT")) { int v = std::atoi(e); if (v >= 0 && v <= 255) lv = v; }
            g.srv[s.slot] = make_solid(static_cast<uint8_t>(lv), static_cast<uint8_t>(lv), static_cast<uint8_t>(lv), 255);
            // Role 36 is the scene behind the surface, any other the deferred light buffer (gSs14).
            (s.engineRole == 36 ? g.sceneSlots : g.lightSlots) |= static_cast<uint16_t>(1u << s.slot);
        }
        else if (s.gameTex >= 0 && s.gameTex < static_cast<int>(model.textures.size())) {
            const auto& t = model.textures[s.gameTex];
            // One upload per texture when the caller keeps them (a character's materials share its atlas).
            ComPtr<ID3D11ShaderResourceView> srv;
            if (uploaded) srv = (*uploaded)[static_cast<size_t>(s.gameTex)];
            if (!srv) srv = make_srv(t.rgba, t.width, t.height);
            if (uploaded) (*uploaded)[static_cast<size_t>(s.gameTex)] = srv;
            g.srv[s.slot] = srv;
            // Whether the prepass alpha-tests ss0 is decided by the GAME'S OWN prepass
            // shader (c.prepassTextureCutout), not by looking at the texture. The alpha
            // histogram cannot tell a coverage mask from a gloss map -- both are
            // mostly-low and near-binary -- and treating a gloss map as coverage makes
            // the prepass discard most of the surface, so the light buffer ends up
            // full of holes and the material renders with torn, see-through patches
            // (fileId 3772446: 81% of its albedo alpha sits below the threshold and is
            // fed to `pow` as a specular exponent, not tested).
            // Only a prepass that discards based on a material texture is a cutout:
            // c.prepassCutout is also true for the screen-door stipple fade most
            // world prepasses carry, which discards nothing at full fade. Using it
            // alpha-tested the gloss in the guild tavern's walls (MODL 2602147,
            // ps 38), so they dropped out of the light buffer and lit black or
            // picked up the lighting of the beams behind them.
            // t.hasCutout still gates the RECONSTRUCTION shader, which has no game
            // shader to consult.
            if (s.slot == 0) g.cutout = c.prepassTextureCutout;
            // Sample the diffuse (slot 0) albedo for auto-exposure (subsampled,
            // alpha-weighted). Only slot 0 = the base colour drives brightness.
            if (albLumSum && albWSum && s.slot == 0 && t.width > 0 && t.height > 0 &&
                t.rgba.size() >= (size_t)t.width * t.height * 4) {
                size_t n = (size_t)t.width * t.height;
                size_t step = std::max<size_t>(1, n / 4096); // cap ~4k samples/tex
                for (size_t p = 0; p < n; p += step) {
                    const uint8_t* px = &t.rgba[p * 4];
                    double a = px[3] / 255.0;
                    double lum = (0.299 * px[0] + 0.587 * px[1] + 0.114 * px[2]) / 255.0;
                    *albLumSum += lum * a;
                    *albWSum += a;
                }
            }
        }
    }

    // Decode the bgfx 64-bit state word exactly as bgfx's D3D11 renderer does.
    // GW2's AMAT renderState is a PARTIAL (blend-focused) word -- WRITE/DEPTH/CULL
    // bits are left clear because the engine builds those separately at submit
    // (sub_140AB3E10 for depth/cull, shaderPassFlags for the write mask) and ORs the
    // effect's word on top. So: blend fields from the word, everything else from the
    // flags. BGFX_STATE_BLEND_SHIFT=12, EQUATION_SHIFT=28, ALPHA_TO_COVERAGE=bit35.
    uint64_t st = c.renderState;
    g.renderState = st;
    g.passFlags = c.shaderPassFlags;
    // shaderPassFlags 0x40 = "depth write off" -- the engine's actual translucency
    // marker (sub_140AB3E10 clears its WRITE_Z bit on it). AMAT 57224's glass
    // effects carry it; AMAT 511755's alpha-blended eff13 does not, so that one
    // still writes depth like the cutout material it is.
    g.depthWrite = (c.shaderPassFlags & 0x0040u) == 0;
    g.blend = make_blend_state_from_bgfx(st, c.shaderPassFlags);
    g.opaqueBlend = make_opaque_blend_state(c.shaderPassFlags);
    g.ok = true;
    return true;
}

// Builds a GameMatGPU per material from ModelPreview::gameMaterials: creates the
// game's VS+PS from the DXBC blobs, an input layout from the VS reflection, the
// DYNAMIC cbuffers, and one SRV per PS sampler slot. Mirrors gw2gsviewer's
// build_material (minus the debug prints). Reuses the model's g_vb/g_ib.
void build_game_materials(const ModelPreview& model, std::vector<ComPtr<ID3D11ShaderResourceView>> uploaded) {
    g_game_mats.clear();
    g_game_any_ok = false;
    g_game_scrolls = false;
    if (!g_dev || model.gameMaterials.empty()) return;
    setup_game_uniforms();

    // By position, as build_materials: gameMaterials runs parallel to materials.
    g_game_mats.resize(model.gameMaterials.size());

    // Auto-exposure accumulator: mean luminance of the DIFFUSE (slot 0) textures,
    // alpha-weighted (transparent texels don't count). GW2 uses histogram auto-
    // exposure; we approximate it from albedo so a pale/white model (e.g. fileId
    // 1925381) doesn't blow out to a glaring white under the fixed exposure that's
    // tuned for dark models. See the exposure calc after the material loop.
    double albLumSum = 0.0, albWSum = 0.0;
    uploaded.resize(model.textures.size());

    for (const auto& c : model.gameMaterials) {
        GameMatGPU g;
        if (!build_one_game_mat(c, model, g, &albLumSum, &albWSum, &uploaded)) continue;
        prepare_debug_shaders(c, g);
        g.index = c.index;
        g_game_scrolls = g_game_scrolls || game_mat_scrolls(g);
        g_game_mats[static_cast<size_t>(&c - model.gameMaterials.data())] = std::move(g);
        g_game_any_ok = true;
    }

    // Albedo-adaptive exposure, OFF by default now.
    //
    // This existed to stop a pale model glaring under the fixed 1.9x post exposure,
    // which itself existed because materials were being drawn with their deferred
    // normal-prepass shader (unlit, hence dark) instead of the real forward-lit one.
    // With the correct shader selected the material computes its own exposure-correct
    // result and second-guessing it from mean albedo just makes brightness depend on
    // which model is loaded -- something the game never does. Opt back in with
    // GW2_AUTOEXP=1 for eyeballing.
    bool autoOn = false;
    if (const char* e = std::getenv("GW2_AUTOEXP")) autoOn = std::atoi(e) != 0;
    if (autoOn && !g_post_exp_env && albWSum > 1.0) {
        float albLum = static_cast<float>(albLumSum / albWSum); // ~[0,1]
        const float knee = 0.30f;
        float exp = kPostExpMax;
        if (albLum > knee) exp = kPostExpMax * std::pow(knee / albLum, 1.7f);
        g_post_exp = std::clamp(exp, 0.6f, kPostExpMax);
        if (std::getenv("GW2_EXPDBG"))
            std::fprintf(stderr, "[autoexp] meanAlbedo=%.3f -> exposure=%.3f\n", albLum, g_post_exp);
    } else if (!g_post_exp_env) {
        g_post_exp = kPostExpMax;
    }
}


bool set_game_material_constants(const GameMaterial& mat) {
    for (GameMatGPU& g : g_game_mats) {
        if (!g.ok || g.index != mat.index) continue;
        g.vsConsts = mat.vsConsts;
        g.psConsts = mat.psConsts;
        hold_blint(g);
        return true;
    }
    return false;
}

void build_scene_game_materials(const std::vector<ModelPreview>& models) {
    if (!g_dev) return;
    setup_game_uniforms();
    size_t n = std::min(models.size(), g_scene_models.size());
    for (size_t i = 0; i < n; ++i) {
        SceneModelGPU& sm = g_scene_models[i];
        sm.gameTried = true;
        if (sm.gameOk) continue;
        const ModelPreview& mp = models[i];
        if (mp.gameMaterials.empty()) continue;
        sm.gameMats.clear();
        sm.gameMats.resize(mp.gameMaterials.size());   // by position, as build_game_materials
        for (const auto& c : mp.gameMaterials) {
            GameMatGPU g;
            if (!build_one_game_mat(c, mp, g, nullptr, nullptr)) continue;
            g_scene_game_scrolls = g_scene_game_scrolls || game_mat_scrolls(g);
            sm.gameMats[static_cast<size_t>(&c - mp.gameMaterials.data())] = std::move(g);
            sm.gameOk = true;
        }
    }
}
// True once at least one scene model has usable game materials.

} // namespace castlemist::render
