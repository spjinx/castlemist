/// @file
/// @brief WorldView's decal pass (world_decals_draw.h).

#include "world_decals_draw.h"
#include "world_lights_hlsl.h"
#include "world_shadows_hlsl.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <tuple>

namespace castlemist::render {
namespace cw = castlemist::world;
using Microsoft::WRL::ComPtr;

namespace {

/// Shades as kPropMat (world_view_shaders.h) does, so a decal is as bright as the ground it lies on.
constexpr const char* kDecal = CM_WORLD_SHADOWS_HLSL CM_WORLD_LIGHTS_HLSL R"(
cbuffer WorldCB : register(b0) {
    row_major float4x4 uViewProj;
    float3 uSunDir;     float uExposure;
    float3 uSunCol;     float uAoStrength;
    float3 uSkyCol;     float uFogStart;
    float3 uGroundCol;  float uFogEnd;
    float3 uFogCol;     float _pad0;
    float3 uCamPos;     float _pad1;
    float3 uAlbedo;     float _pad2;
    float3 uMatSunCol;  float _pad3;
    float3 uMatSkyCol;  float _pad4;
};
cbuffer DecalCB : register(b1) {
    int uBlend;   // DecalBlend: 0 alpha, 1 additive, 2 cut, 3 relief
    int uAlpha;   // DecalAlpha: 0 none, 1 raw, 2 twice, 3 step
    int uMasked;
    int uLit;
    float4 uMoveU;   // xyz: u' of (u, v, 1); w: 1 when the colour moves
    float4 uMoveV;   // xyz: v' of (u, v, 1); w: 1 when the mask moves
};
Texture2D tColour : register(t0);
Texture2D tMask   : register(t1);
SamplerState sWrap : register(s0);

struct VSIn {
    float3 pos : POSITION; float3 nrm : NORMAL;
    float2 uvc : TEXCOORD0; float2 uvm : TEXCOORD1;
    float3 tint : TEXCOORD2; float2 fade : TEXCOORD3;
};
struct VSOut {
    float4 pos : SV_POSITION; float3 nrm : NORMAL;
    float4 uv : TEXCOORD0; float4 tint : TEXCOORD1; float2 sd : TEXCOORD2; float3 wp : TEXCOORD3;
};
float2 moved(float2 uv, float on) {
    return on > 0 ? float2(dot(uMoveU.xyz, float3(uv, 1)), dot(uMoveV.xyz, float3(uv, 1))) : uv;
}
VSOut VSMain(VSIn i) {
    VSOut o;
    o.pos = mul(float4(i.pos, 1.0), uViewProj);
    o.nrm = i.nrm;
    o.wp = i.pos;
    o.uv = float4(moved(i.uvc, uMoveU.w), moved(i.uvm, uMoveV.w));
    o.tint = float4(i.tint, i.fade.x);
    o.sd = float2(i.fade.y, distance(i.pos, uCamPos));
    return o;
}
float4 PSMain(VSOut i) : SV_Target {
    float4 d = tColour.Sample(sWrap, i.uv.xy);
    float f = saturate((i.sd.y - uFogStart) / max(1.0, uFogEnd - uFogStart));
    if (uBlend == 3) {   // light along the bumps less light on the flat, half = no change
        float2 xy = d.rg * 2.0 - 1.0;
        float3 n = float3(xy, sqrt(max(0.0, 1.0 - dot(xy, xy))));
        return float4(lerp(saturate(dot(n, i.tint.rgb) - i.tint.b + 0.5), 0.5, f).xxx, 1.0);
    }
    float a = 1.0;
    if (uAlpha == 1) a = d.a;
    else if (uAlpha == 2) a = saturate(2.0 * d.a);
    else if (uAlpha == 3) { a = saturate(3.0 * (i.sd.x - 1.0 + saturate(2.0 * d.a))); a = a * a * (3.0 - 2.0 * a); }
    if (uMasked) a *= tMask.Sample(sWrap, i.uv.zw).r;
    a *= i.tint.a;
    if (uBlend == 2) { clip(a - 0.5); a = 1.0; }
    clip(a - 0.004);
    float3 col = d.rgb * i.tint.rgb;
    if (uLit) {
        float3 N = normalize(i.nrm);
        float3 hemi = lerp(uGroundCol, uMatSkyCol, saturate(-N.z * 0.5 + 0.5));   // up is -Z
        col *= max(hemi + uMatSunCol * worldSun(i.wp) * saturate(dot(N, uSunDir)) + worldLights(i.pos, N), 0.0) * uExposure;
    }
    col = uBlend == 1 ? col * (1.0 - f) : lerp(col, uFogCol, f);
    return float4(pow(saturate(col), 1.0 / 2.2), a);
}
)";

/// A full group's buffers are never made again: what a batch of models adds goes in the next one.
constexpr size_t kGroupVerts = 65536;

struct DecalCB { int blend, alpha, masked, lit; float moveU[4], moveV[4]; };

bool in_view(const float c[3], float r, const WorldDecals::Frame& f) {
    float d2 = 0;
    for (int k = 0; k < 3; ++k) d2 += (c[k] - f.camPos[k]) * (c[k] - f.camPos[k]);
    if (d2 > (f.farD + r) * (f.farD + r)) return false;
    for (int p = 0; p < 6; ++p)
        if (f.planes[p][0] * c[0] + f.planes[p][1] * c[1] + f.planes[p][2] * c[2] + f.planes[p][3] < -r) return false;
    return true;
}

} // namespace

std::vector<ShaderText> WorldDecals::shader_texts() {
    return {{kDecal, "VSMain", "vs_5_0"}, {kDecal, "PSMain", "ps_5_0"}};
}

bool WorldDecals::create(ID3D11Device* dev) {
    *this = WorldDecals{};
    ComPtr<ID3DBlob> vsb, psb;
    if (FAILED(compile_shader(kDecal, "VSMain", "vs_5_0", &vsb)) || FAILED(compile_shader(kDecal, "PSMain", "ps_5_0", &psb)))
        return false;
    const D3D11_INPUT_ELEMENT_DESC el[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(DecalVtx, pos), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(DecalVtx, nrm), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(DecalVtx, uvColour), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(DecalVtx, uvMask), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 2, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(DecalVtx, tint), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 3, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(DecalVtx, fade), D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    ComPtr<ID3D11VertexShader> vs;
    if (FAILED(dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &vs)) ||
        FAILED(dev->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &ps_)) ||
        FAILED(dev->CreateInputLayout(el, 6, vsb->GetBufferPointer(), vsb->GetBufferSize(), &il_)))
        return false;
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.ByteWidth = sizeof(DecalCB);
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(dev->CreateBuffer(&bd, nullptr, &cb_))) return false;
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    rd.DepthBias = -4;   // the client lifts a decal one unit; far away that is less than one depth step
    rd.SlopeScaledDepthBias = -1.0f;
    if (FAILED(dev->CreateRasterizerState(&rd, &rs_))) return false;
    D3D11_DEPTH_STENCIL_DESC dd{};
    dd.DepthEnable = TRUE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    dd.DepthFunc = D3D11_COMPARISON_LESS;
    if (FAILED(dev->CreateDepthStencilState(&dd, &dss_))) return false;
    const struct { cw::DecalBlend b; D3D11_BLEND src, dst; } modes[] = {
        {cw::DecalBlend::Alpha, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA},
        {cw::DecalBlend::Additive, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_ONE},
        {cw::DecalBlend::Relief, D3D11_BLEND_DEST_COLOR, D3D11_BLEND_SRC_COLOR},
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
        if (FAILED(dev->CreateBlendState(&bl, &blend_[static_cast<int>(m.b)]))) return false;
    }
    vs_ = vs;   // last: draw() asks for it
    return true;
}

void WorldDecals::set_world(const cw::WorldScene& s, const std::vector<DecalPart>& ground) {
    groups_.clear();
    looks_.clear();
    drawn_ = parts_ = 0;
    moving_ = false;
    const auto& ds = s.extras.decals.decals;
    if (s.extras.decalLooks.size() != ds.size()) return;
    for (size_t k = 0; k < ds.size(); ++k) looks_.push_back({ds[k].material, s.extras.decalLooks[k]});
    add(ground);
}

void WorldDecals::add(const std::vector<DecalPart>& parts) {
    for (const DecalPart& p : parts) {
        if (p.decal >= looks_.size() || p.idx.empty()) continue;
        const uint32_t material = looks_[p.decal].material;
        const cw::DecalLook& l = looks_[p.decal].look;
        const auto same = [&](const Group& g) {
            return g.verts.size() < kGroupVerts && g.motion == l.motion &&
                   std::tie(g.sortOrder, g.material, g.colour, g.mask, g.blend, g.alpha, g.lit) ==
                   std::tie(l.sortOrder, material, l.colour, l.mask, l.blend, l.alpha, l.lit);
        };
        auto g = std::find_if(groups_.begin(), groups_.end(), same);
        if (g == groups_.end()) {
            Group n;
            n.sortOrder = l.sortOrder;
            n.material = material;
            n.colour = l.colour;
            n.mask = l.mask;
            n.blend = l.blend;
            n.alpha = l.alpha;
            n.lit = l.lit;
            n.motion = l.motion;
            // By sort order, then material and textures: the same picture whatever order the models load in.
            const auto key = [](const Group& x) { return std::tie(x.sortOrder, x.material, x.colour, x.mask); };
            g = groups_.insert(std::upper_bound(groups_.begin(), groups_.end(), n,
                                                [&](const Group& a, const Group& b) { return key(a) < key(b); }),
                               std::move(n));
        }
        const uint32_t base = static_cast<uint32_t>(g->verts.size());
        Range r;
        r.first = static_cast<uint32_t>(g->idx.size());
        r.count = static_cast<uint32_t>(p.idx.size());
        r.terrain = p.terrain;
        r.prop = p.prop;
        float lo[3], hi[3];
        for (int k = 0; k < 3; ++k) lo[k] = hi[k] = p.verts[0].pos[k];
        for (const DecalVtx& v : p.verts)
            for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], v.pos[k]), hi[k] = std::max(hi[k], v.pos[k]);
        float d2 = 0;
        for (int k = 0; k < 3; ++k) {
            r.centre[k] = (lo[k] + hi[k]) * 0.5f;
            d2 += (hi[k] - lo[k]) * (hi[k] - lo[k]) * 0.25f;
        }
        r.radius = std::sqrt(d2);
        g->verts.insert(g->verts.end(), p.verts.begin(), p.verts.end());
        for (uint32_t i : p.idx) g->idx.push_back(base + i);
        g->ranges.push_back(r);
        g->dirty = true;
        ++parts_;
    }
}

std::vector<WorldDecals::Near> WorldDecals::near_textures(const float from[3], float reach) const {
    std::vector<Near> out;
    for (const Group& g : groups_) {
        float at = reach;
        for (const Range& r : g.ranges)
            at = std::min(at, std::max(0.0f, std::hypot(r.centre[0] - from[0], r.centre[1] - from[1], r.centre[2] - from[2]) - r.radius));
        if (at < reach) out.push_back({at, g.colour, g.mask});
    }
    return out;
}

int WorldDecals::draw(ID3D11Device* dev, ID3D11DeviceContext* ctx, const Frame& f, size_t& tris) {
    drawn_ = 0;
    moving_ = false;
    if (!vs_ || groups_.empty()) return 0;
    int calls = 0;
    for (Group& g : groups_) {
        ID3D11ShaderResourceView* srv[2] = {f.textures->srv(g.colour, g.blend != cw::DecalBlend::Relief),
                                            g.mask ? f.textures->srv(g.mask, false) : nullptr};
        if (!srv[0] || (g.mask && !srv[1])) continue;   // not in yet, or it failed
        bool bound = false;
        uint32_t first = 0, count = 0;
        const auto flush = [&] {
            if (!count) return;
            ctx->DrawIndexed(count, first, 0);
            ++calls;
            tris += count / 3;
            count = 0;
        };
        for (const Range& r : g.ranges) {
            if (f.there && r.prop < f.there->size() && !(*f.there)[r.prop]) continue;
            if (!(r.terrain ? f.terrain : f.props) || !in_view(r.centre, r.radius, f)) continue;
            if (!bound) {
                if (g.dirty) {
                    g.dirty = false;
                    D3D11_BUFFER_DESC bd{};
                    bd.Usage = D3D11_USAGE_IMMUTABLE;
                    bd.ByteWidth = static_cast<UINT>(g.verts.size() * sizeof(DecalVtx));
                    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
                    D3D11_SUBRESOURCE_DATA sd{g.verts.data(), 0, 0};
                    g.vb.Reset();
                    g.ib.Reset();
                    if (SUCCEEDED(dev->CreateBuffer(&bd, &sd, &g.vb))) {
                        bd.ByteWidth = static_cast<UINT>(g.idx.size() * sizeof(uint32_t));
                        bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
                        sd.pSysMem = g.idx.data();
                        dev->CreateBuffer(&bd, &sd, &g.ib);
                    }
                }
                if (!g.vb || !g.ib) break;
                if (!calls && !drawn_) {
                    ctx->IASetInputLayout(il_.Get());
                    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                    ctx->VSSetShader(vs_.Get(), nullptr, 0);
                    ctx->PSSetShader(ps_.Get(), nullptr, 0);
                    ID3D11Buffer* cbs[2] = {f.worldCb, cb_.Get()};
                    ctx->VSSetConstantBuffers(0, 2, cbs);
                    ctx->PSSetConstantBuffers(0, 2, cbs);
                    ctx->PSSetSamplers(0, 1, &f.wrap);
                    ctx->RSSetState(rs_.Get());
                    ctx->OMSetDepthStencilState(dss_.Get(), 0);
                }
                D3D11_MAPPED_SUBRESOURCE ms;
                if (FAILED(ctx->Map(cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) break;
                DecalCB c{static_cast<int>(g.blend), static_cast<int>(g.alpha), g.mask ? 1 : 0, g.lit ? 1 : 0, {}, {}};
                if (g.motion.any()) {
                    float to[6];
                    g.motion.at(f.clock, to);
                    std::copy_n(to, 3, c.moveU);
                    std::copy_n(to + 3, 3, c.moveV);
                    c.moveU[3] = g.motion.colour ? 1.0f : 0.0f;
                    c.moveV[3] = g.motion.mask ? 1.0f : 0.0f;
                    moving_ = true;
                }
                std::memcpy(ms.pData, &c, sizeof c);
                ctx->Unmap(cb_.Get(), 0);
                const UINT stride = sizeof(DecalVtx), zero = 0;
                ctx->IASetVertexBuffers(0, 1, g.vb.GetAddressOf(), &stride, &zero);
                ctx->IASetIndexBuffer(g.ib.Get(), DXGI_FORMAT_R32_UINT, 0);
                ctx->PSSetShaderResources(0, 2, srv);
                ctx->OMSetBlendState(blend_[static_cast<int>(g.blend)].Get(), nullptr, 0xffffffff);
                bound = true;
            }
            if (count && first + count != r.first) flush();
            if (!count) first = r.first;
            count += r.count;
            ++drawn_;
        }
        flush();
    }
    if (drawn_) {
        ID3D11ShaderResourceView* none[2] = {};
        ctx->PSSetShaderResources(0, 2, none);
        ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
        ctx->OMSetDepthStencilState(f.restoreDss, 0);
        ctx->RSSetState(f.restoreRs);
    }
    return calls;
}

} // namespace castlemist::render
