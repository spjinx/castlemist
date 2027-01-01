/// @file
/// @brief The actors of a cinematic with Castlemist's own shaders (actor_layer.h).

#include "actor_layer.h"

#include "castlemist/exportgltf/blend_mode.h"

#include "detail/shader_compile.h"
#include "world_view_shaders.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <string>

namespace castlemist::render {

using Microsoft::WRL::ComPtr;

namespace {

constexpr float kPlainTint[3] = {0.78f, 0.76f, 0.72f};

struct MatCB {
    float uvOffset[2]; float uvSet; float alphaMode;
    float textured; float tint[3];
    float uvTurn[4] = {1, 0, 0, 1};   ///< the 2 x 2 of tex_transform_rows, by rows
};
static_assert(sizeof(MatCB) == kMatCBBytes);
struct SkinCB {
    uint32_t base, count, pad[2];
};
static_assert(sizeof(SkinCB) == kSkinCBBytes);
struct InstVtx {
    float r0[4], r1[4], r2[4], tint[4];
};

/// The skinned shaders with an opacity: i.tint.a scales what the material leaves on screen.
constexpr const char* kFade = R"(
float4 PSActor(VSOut i) : SV_Target {
    float4 c = PSMain(i);
    float o = i.tint.a;
    if (uAlphaMode >= 6) { float n = (uAlphaMode == 7) ? 0.5 : 1.0; return float4(lerp(n.xxx, c.rgb, o), 1.0); }
    if (uAlphaMode == 4 || uAlphaMode == 5) c.rgb *= o;
    c.a *= o;
    return c;
}
float4 PSActorAo(VSOut i) : SV_Target {
    float4 c = PSAo(i);
    return float4(c.rgb, i.tint.a);
}
/// Only the color given, but not in the holes of a cut-out surface.
float4 PSGlow(VSOut i) : SV_Target {
    if (uAlphaMode > 0) { float4 c = PSMain(i); if (c.a < 0) return c; }
    return i.tint;
}
)";

/// A plain floor with a grid, fading out far away.
constexpr const char* kFloor = CM_LIVE_SHADOWS_HLSL R"(
cbuffer FloorCB : register(b0) {
    row_major float4x4 uViewProj;
    float3 uAt; float uCell;
    float3 uCam; float uReach;
};
struct VSOut { float4 pos : SV_POSITION; float2 xy : TEXCOORD0; float3 wp : TEXCOORD1; };
VSOut VSMain(uint id : SV_VertexID) {
    float2 q = float2((id == 1 || id == 3 || id == 5) ? 1 : -1, (id == 2 || id == 4 || id == 5) ? 1 : -1);
    VSOut o;
    o.wp = float3(uCam.xy + q * uReach, uAt.z);
    o.xy = (o.wp.xy - uAt.xy) / uCell;
    o.pos = mul(float4(o.wp, 1.0), uViewProj);
    return o;
}
float grid(float2 p) {
    float2 w = max(fwidth(p), 1e-5);
    float2 d = abs(frac(p - 0.5) - 0.5) / w;
    return (1.0 - saturate(min(d.x, d.y) - 0.3)) * saturate(1.0 - max(w.x, w.y) * 2.0);
}
float4 PSMain(VSOut i) : SV_Target {
    float line_ = max(grid(i.xy) * 0.5, grid(i.xy / 10.0));
    float3 c = lerp(float3(0.155, 0.165, 0.19), float3(0.33, 0.35, 0.40), line_);
    float fade = saturate(1.0 - distance(i.wp, uCam) / uReach * 1.25);
    float2 sun = liveSun(i.wp);   // 1 without live shadows
    return float4(c * lerp(0.5, 1.0, sun.x + sun.y), fade);
}
)";
struct FloorCB {
    Mat4 viewProj;
    float at[3]; float cell;
    float cam[3]; float reach;
};

bool blended(WorldAlpha a) { return a != WorldAlpha::Opaque && a != WorldAlpha::Clip && a != WorldAlpha::Unmapped; }

/// The state word multiplies twice what is there (DstColor / SrcColor).
bool relief(const ModelMaterialCPU& m) {
    namespace eg = castlemist::exportgltf;
    return m.blendWord && eg::decode_blend(*m.blendWord, true, false, false).preset == eg::BlendPreset::Multiplicative2x;
}

bool constant(ID3D11Device* dev, UINT bytes, ComPtr<ID3D11Buffer>& b) {
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.ByteWidth = bytes;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    return SUCCEEDED(dev->CreateBuffer(&bd, nullptr, &b));
}
void write(ID3D11DeviceContext* ctx, ID3D11Buffer* b, const void* data, size_t bytes) {
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(ctx->Map(b, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return;
    std::memcpy(ms.pData, data, bytes);
    ctx->Unmap(b, 0);
}
bool pixel(ID3D11Device* dev, const std::string& src, const char* entry, ComPtr<ID3D11PixelShader>& ps) {
    ComPtr<ID3DBlob> b;
    return SUCCEEDED(compile_shader(src, entry, "ps_5_0", &b)) &&
           SUCCEEDED(dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &ps));
}

} // namespace

void take_materials(MeshGPU& mesh, const ModelPreview& m, const std::vector<uint8_t>& tinted) {
    const std::vector<PropMaterial> pms = prop_materials(m);
    mesh.materials.resize(pms.size());
    for (size_t k = 0; k < pms.size(); ++k) {
        mesh.materials[k].m = pms[k];
        mesh.materials[k].blends = word_blends(m.materials[k]);
        // Light and shade on what is behind it, out of a normal map (AMAT 157432). Drawn as a
        // colour it is a solid blue ground, so it is left out.
        if (relief(m.materials[k])) mesh.materials[k].m.textured = false;
        mesh.materials[k].takesTint = k < tinted.size() && tinted[k];
        for (int f = 0; f < 8; ++f)
            mesh.materials[k].alphaBy[f] = world_alpha_mode(m.materials[k], (f & 1) != 0, (f & 2) != 0, (f & 4) != 0);
    }
}

bool make_alpha_blends(ID3D11Device* dev, ComPtr<ID3D11BlendState> (&out)[static_cast<int>(WorldAlpha::Count)]) {
    // WorldView's colour factors.
    const struct { WorldAlpha a; D3D11_BLEND src, dst; } modes[] = {
        {WorldAlpha::Blend, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA},
        {WorldAlpha::Additive, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_ONE},
        {WorldAlpha::AdditiveOne, D3D11_BLEND_ONE, D3D11_BLEND_ONE},
        {WorldAlpha::Premultiplied, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA},
        {WorldAlpha::Multiply, D3D11_BLEND_DEST_COLOR, D3D11_BLEND_ZERO},
        {WorldAlpha::Multiply2x, D3D11_BLEND_DEST_COLOR, D3D11_BLEND_SRC_COLOR},
    };
    for (const auto& m : modes) {
        D3D11_BLEND_DESC bl{};
        auto& t = bl.RenderTarget[0];
        t.BlendEnable = TRUE;
        t.SrcBlend = m.src;
        t.DestBlend = m.dst;
        t.BlendOp = t.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        t.SrcBlendAlpha = D3D11_BLEND_ZERO;
        t.DestBlendAlpha = D3D11_BLEND_ONE;
        t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (FAILED(dev->CreateBlendState(&bl, &out[static_cast<int>(m.a)]))) return false;
    }
    return true;
}

std::vector<ShaderText> ActorLayer::shader_texts() {
    const std::string skinned = world_shaders::prop_skinned_source() + kFade;
    return {{skinned, "VSMain", "vs_5_0"},    {skinned, "PSActor", "ps_5_0"}, {skinned, "PSActorAo", "ps_5_0"},
            {skinned, "PSGlow", "ps_5_0"},    {kFloor, "VSMain", "vs_5_0"},   {kFloor, "PSMain", "ps_5_0"}};
}

bool ActorLayer::create(ID3D11Device* dev) {
    using namespace world_shaders;
    constexpr auto V = D3D11_INPUT_PER_VERTEX_DATA;
    constexpr auto I = D3D11_INPUT_PER_INSTANCE_DATA;
    std::vector<D3D11_INPUT_ELEMENT_DESC> el{{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, V, 0},
                                             {"NORMAL", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 12, V, 0}};
    for (UINT k = 0; k < 4; ++k) el.push_back({"TEXCOORD", k, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16 * k, I, 1});
    el.push_back({"TEXCOORD", 4, DXGI_FORMAT_R32G32_FLOAT, 0, 16, V, 0});
    el.push_back({"TEXCOORD", 5, DXGI_FORMAT_R32G32_FLOAT, 0, 24, V, 0});
    el.push_back({"BLENDINDICES", 0, kSkinBoneFormat, 2, offsetof(SkinVtx, bone), V, 0});
    el.push_back({"BLENDWEIGHT", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 2, offsetof(SkinVtx, weight), V, 0});
    const std::string skinned = prop_skinned_source() + kFade;
    ComPtr<ID3DBlob> v, fv;
    if (FAILED(compile_shader(skinned, "VSMain", "vs_5_0", &v)) || FAILED(compile_shader(kFloor, "VSMain", "vs_5_0", &fv)) ||
        FAILED(dev->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &vs_)) ||
        FAILED(dev->CreateInputLayout(el.data(), static_cast<UINT>(el.size()), v->GetBufferPointer(), v->GetBufferSize(), &il_)) ||
        FAILED(dev->CreateVertexShader(fv->GetBufferPointer(), fv->GetBufferSize(), nullptr, &floorVs_)) ||
        !pixel(dev, skinned, "PSActor", ps_) || !pixel(dev, skinned, "PSActorAo", plainPs_) || !pixel(dev, skinned, "PSGlow", glowPs_) ||
        !pixel(dev, kFloor, "PSMain", floorPs_))
        return false;
    if (!constant(dev, kMatCBBytes, cbMat_) || !constant(dev, kSkinCBBytes, cbSkin_) || !constant(dev, sizeof(FloorCB), cbFloor_))
        return false;
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.ByteWidth = sizeof(InstVtx);
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(dev->CreateBuffer(&bd, nullptr, &inst_))) return false;
    const SkinVtx none{};
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.ByteWidth = sizeof none;
    bd.CPUAccessFlags = 0;
    const D3D11_SUBRESOURCE_DATA sd{&none, 0, 0};
    if (FAILED(dev->CreateBuffer(&bd, &sd, &noSkin_))) return false;

    D3D11_SAMPLER_DESC sm{};
    sm.Filter = D3D11_FILTER_ANISOTROPIC;
    sm.MaxAnisotropy = 8;
    sm.AddressU = sm.AddressV = sm.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sm.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sm.MaxLOD = D3D11_FLOAT32_MAX;
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    rd.MultisampleEnable = TRUE;
    D3D11_DEPTH_STENCIL_DESC dd{};
    dd.DepthEnable = TRUE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dd.DepthFunc = D3D11_COMPARISON_LESS;
    // A hair before the surface it lies on, whose picture may come from other shaders.
    D3D11_RASTERIZER_DESC over = rd;
    over.DepthBias = -64;
    over.SlopeScaledDepthBias = -1.0f;
    if (FAILED(dev->CreateRasterizerState(&over, &overRs_))) return false;
    if (FAILED(dev->CreateSamplerState(&sm, &wrap_)) || FAILED(dev->CreateRasterizerState(&rd, &rs_)) ||
        FAILED(dev->CreateDepthStencilState(&dd, &dss_)))
        return false;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    return SUCCEEDED(dev->CreateDepthStencilState(&dd, &dssRead_)) && make_alpha_blends(dev, blend_);
}

int ActorLayer::add(ID3D11Device* dev, const ModelPreview& model, const PreparedModel& prep) {
    Mesh a;
    if (!upload_mesh(dev, prep, a.gpu)) return -1;
    take_materials(a.gpu, model);
    a.bones = static_cast<UINT>(model.joints.size());
    meshes_.push_back(std::move(a));
    return static_cast<int>(meshes_.size()) - 1;
}

bool ActorLayer::palette(const Frame& f, const std::vector<float>& pal) {
    const UINT bones = static_cast<UINT>(pal.size() / 16);
    if (!bones) return true;
    if (!pal_ || palCap_ < bones) {
        const UINT cap = std::max<UINT>(bones * 2, 512);
        D3D11_BUFFER_DESC bd{};
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.ByteWidth = cap * 64;
        bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bd.StructureByteStride = 64;
        D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
        vd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
        vd.Buffer.NumElements = cap;
        pal_.Reset();
        palSrv_.Reset();
        palCap_ = 0;
        if (FAILED(f.dev->CreateBuffer(&bd, nullptr, &pal_)) || FAILED(f.dev->CreateShaderResourceView(pal_.Get(), &vd, &palSrv_)))
            return false;
        palCap_ = cap;
    }
    write(f.ctx, pal_.Get(), pal.data(), static_cast<size_t>(bones) * 64);
    return true;
}

/// The mesh of @p a in its place and pose, ready to draw. Null when there is nothing of it.
const ActorLayer::Mesh* ActorLayer::bind(const Frame& f, const CineActorDraw& a, const float (&tint)[4]) {
    if (!has(a.model) || !finite16(a.world.data())) return nullptr;
    const Mesh& am = meshes_[static_cast<size_t>(a.model)];
    const MeshGPU& m = am.gpu;
    if (m.subRanges.empty()) return nullptr;
    ID3D11DeviceContext* ctx = f.ctx;
    const Mat4 W = colmajor_to_rowvec(a.world.data());
    InstVtx in{};
    float* cols[3] = {in.r0, in.r1, in.r2};
    for (int c = 0; c < 3; ++c)
        for (int r = 0; r < 4; ++r) cols[c][r] = W.m[r * 4 + c];
    std::memcpy(in.tint, tint, sizeof in.tint);
    write(ctx, inst_.Get(), &in, sizeof in);
    const bool posed = m.vbSkin && am.bones && a.palette.size() / 16 >= am.bones && palette(f, a.palette);
    const SkinCB sk{0, posed ? am.bones : 0, {0, 0}};
    write(ctx, cbSkin_.Get(), &sk, sizeof sk);
    ID3D11Buffer* cbs[3] = {f.world, cbMat_.Get(), cbSkin_.Get()};
    ctx->VSSetConstantBuffers(0, 3, cbs);
    ctx->PSSetConstantBuffers(0, 2, cbs);
    ctx->PSSetSamplers(0, 1, wrap_.GetAddressOf());
    ctx->RSSetState(rs_.Get());
    ctx->VSSetShaderResources(1, 1, palSrv_.GetAddressOf());
    ID3D11Buffer* vbs[] = {m.vb.Get(), inst_.Get(), posed ? m.vbSkin.Get() : noSkin_.Get()};
    const UINT strides[] = {m.stride, sizeof(InstVtx), posed ? UINT(sizeof(SkinVtx)) : 0u}, offsets[] = {0, 0, 0};
    ctx->IASetVertexBuffers(0, 3, vbs, strides, offsets);
    ctx->IASetIndexBuffer(m.ib.Get(), DXGI_FORMAT_R32_UINT, 0);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->IASetInputLayout(il_.Get());
    ctx->VSSetShader(vs_.Get(), nullptr, 0);
    return &am;
}

void ActorLayer::draw_glow(const Frame& f, const CineActorDraw& a) {
    if (a.glow.way == ActorGlow::Way::None || f.plain || a.opacity <= 0.0f) return;
    const float tint[4] = {a.glow.color[0], a.glow.color[1], a.glow.color[2], a.glow.color[3]};
    const Mesh* am = bind(f, a, tint);
    if (!am) return;
    ID3D11DeviceContext* ctx = f.ctx;
    const WorldAlpha how = a.glow.way == ActorGlow::Way::Add ? WorldAlpha::AdditiveOne : a.glow.way == ActorGlow::Way::Blend ? WorldAlpha::Blend : WorldAlpha::Multiply2x;
    ctx->RSSetState(overRs_.Get());
    ctx->OMSetBlendState(blend_[static_cast<int>(how)].Get(), nullptr, 0xffffffff);
    ctx->OMSetDepthStencilState(dss_.Get(), 0);   // its depth stays, so two layers on each other count once
    ctx->PSSetShader(glowPs_.Get(), nullptr, 0);
    for (const SubRange& r : am->gpu.subRanges[0]) {
        const PropMatGPU* pm = r.material < am->gpu.materials.size() ? &am->gpu.materials[r.material] : nullptr;
        if (a.hides(r.mesh) || (pm && (pm->blends || !pm->m.textured))) continue;
        ID3D11ShaderResourceView* srv = pm ? f.textures->srv(pm->m.diffuseFileId, f.mat->srgbColourTextures) : nullptr;
        const WorldAlpha mode = srv ? pm->alphaBy[prop_alpha_index(f.textures->info(pm->m.diffuseFileId))] : WorldAlpha::Opaque;
        if (blended(mode)) continue;
        MatCB c{};
        c.textured = 1;
        c.tint[0] = c.tint[1] = c.tint[2] = 1;
        if (mode == WorldAlpha::Clip) c.uvSet = static_cast<float>(pm->m.uvSet), c.alphaMode = static_cast<float>(mode);
        write(ctx, cbMat_.Get(), &c, sizeof c);
        ctx->PSSetShaderResources(0, 1, &srv);
        ctx->DrawIndexedInstanced(r.count, 1, r.first, 0, 0);
    }
    ID3D11ShaderResourceView* none = nullptr;
    ctx->PSSetShaderResources(0, 1, &none);
    ctx->VSSetShaderResources(1, 1, &none);
}

void ActorLayer::draw(const Frame& f, const CineActorDraw& a, int pass) {
    const float tint[4] = {kPlainTint[0], kPlainTint[1], kPlainTint[2], std::clamp(a.opacity, 0.0f, 1.0f)};
    const Mesh* am = bind(f, a, tint);
    if (!am) return;
    const MeshGPU& m = am->gpu;
    const bool fading = a.fading();
    ID3D11DeviceContext* ctx = f.ctx;
    for (const SubRange& r : m.subRanges[0]) {
        if (a.hides(r.mesh)) continue;
        ID3D11ShaderResourceView* srv = nullptr;
        WorldAlpha mode = WorldAlpha::Opaque;
        const PropMatGPU* pm = r.material < m.materials.size() ? &m.materials[r.material] : nullptr;
        if (pm && pm->m.textured && !f.plain) {
            srv = f.textures->srv(pm->m.diffuseFileId, f.mat->srgbColourTextures);
            if (srv) mode = pm->alphaBy[prop_alpha_index(f.textures->info(pm->m.diffuseFileId))];
            if (mode == WorldAlpha::Unmapped) srv = nullptr, mode = WorldAlpha::Opaque;
        }
        // A glow or an effect, not a surface: plain, it would be a grey sheet before the rest.
        if (pm && pm->blends && (f.plain || !pm->m.textured)) continue;
        const bool through = blended(mode) || fading;
        if (through != (pass == 2)) continue;
        MatCB c{};
        c.textured = 1;
        c.tint[0] = c.tint[1] = c.tint[2] = 1;
        if (srv) {
            c.uvSet = static_cast<float>(pm->m.uvSet);
            c.alphaMode = static_cast<float>(mode);
            if (pm->m.scroll >= 0) {
                float rows[6];
                tex_transform_rows(pm->m.motion, f.time / static_cast<double>(f.mat->uvScrollUnitSeconds), rows);
                c.uvTurn[0] = rows[0], c.uvTurn[1] = rows[1], c.uvTurn[2] = rows[3], c.uvTurn[3] = rows[4];
                c.uvOffset[0] = rows[2], c.uvOffset[1] = rows[5];
            }
        }
        write(ctx, cbMat_.Get(), &c, sizeof c);
        ctx->PSSetShader(srv ? ps_.Get() : plainPs_.Get(), nullptr, 0);
        ctx->PSSetShaderResources(0, 1, &srv);
        // A cut-out or solid surface that fades mixes as plain see-through.
        ID3D11BlendState* b = blended(mode) ? blend_[static_cast<int>(mode)].Get()
                              : fading      ? blend_[static_cast<int>(WorldAlpha::Blend)].Get()
                                            : nullptr;
        ctx->OMSetBlendState(b, nullptr, 0xffffffff);
        // A fading solid body still hides its own far side.
        ctx->OMSetDepthStencilState(blended(mode) ? dssRead_.Get() : dss_.Get(), 0);
        ctx->DrawIndexedInstanced(r.count, 1, r.first, 0, 0);
    }
    ID3D11ShaderResourceView* none = nullptr;
    ctx->PSSetShaderResources(0, 1, &none);
    ctx->VSSetShaderResources(1, 1, &none);
}

void ActorLayer::draw_floor(ID3D11DeviceContext* ctx, const Mat4& viewProj, const float cam[3], float reach,
                            const std::array<float, 3>& at, float cell) {
    FloorCB c{};
    c.viewProj = viewProj;
    std::memcpy(c.at, at.data(), sizeof c.at);
    c.cell = std::max(cell, 1e-3f);
    std::memcpy(c.cam, cam, sizeof c.cam);
    c.reach = reach;
    write(ctx, cbFloor_.Get(), &c, sizeof c);
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(floorVs_.Get(), nullptr, 0);
    ctx->PSSetShader(floorPs_.Get(), nullptr, 0);
    ctx->VSSetConstantBuffers(0, 1, cbFloor_.GetAddressOf());
    ctx->PSSetConstantBuffers(0, 1, cbFloor_.GetAddressOf());
    ctx->RSSetState(rs_.Get());
    ctx->OMSetBlendState(blend_[static_cast<int>(WorldAlpha::Blend)].Get(), nullptr, 0xffffffff);
    ctx->OMSetDepthStencilState(dssRead_.Get(), 0);
    ctx->Draw(6, 0);
}

} // namespace castlemist::render
