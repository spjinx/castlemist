/// @file
/// @brief Collision by kind of ground, and the walls you can not see (world_ground_look.h).

#include "world_ground_look.h"

#include "castlemist/render/world_view.h"
#include "detail/shader_compile.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <utility>

namespace castlemist::render {
namespace cw = castlemist::world;
using Microsoft::WRL::ComPtr;

namespace {

#define CM_GROUND_WORLD_CB R"(
cbuffer WorldCB : register(b0) {
    row_major float4x4 uViewProj;
    float3 uSunDir;     float uExposure;
    float3 uSunCol;     float uAoStrength;
    float3 uSkyCol;     float uFogStart;
    float3 uGroundCol;  float uFogEnd;
    float3 uFogCol;     float _pad0;
    float3 uCamPos;     float _pad1;
};
)"

/// The colours come out as in the legend on a face that looks up, and a little darker on the others, so that a
/// colour never looks like its neighbour. No haze worth a name: from far off the kinds must still show.
constexpr const char* kGround = CM_GROUND_WORLD_CB R"(
Buffer<uint> tKind : register(t0);
cbuffer Kinds : register(b1) { float4 uKind[256]; };   // rgb; w: 0 left out, 1 shown, 2 shown with stripes

struct VSIn {
    float3 pos : POSITION;
    float4 nao : NORMAL;
    float4 r0  : TEXCOORD0;
    float4 r1  : TEXCOORD1;
    float4 r2  : TEXCOORD2;
    float4 first : TEXCOORD3;   // x: the mesh's first triangle in tKind
};
struct VSOut {
    float4 pos : SV_POSITION;
    float3 nrm : NORMAL;
    float3 wp  : TEXCOORD0;
    nointerpolation uint first : TEXCOORD1;
};
VSOut VSMain(VSIn i) {
    float4 p = float4(i.pos, 1.0);
    VSOut o;
    o.wp  = float3(dot(p, i.r0), dot(p, i.r1), dot(p, i.r2));
    float3 n = i.nao.xyz * 2.0 - 1.0;
    o.nrm = float3(dot(n, i.r0.xyz), dot(n, i.r1.xyz), dot(n, i.r2.xyz));
    o.pos = mul(float4(o.wp, 1.0), uViewProj);
    o.first = (uint)(i.first.x + 0.5);
    return o;
}
float4 PSMain(VSOut i, uint tri : SV_PrimitiveID) : SV_Target {
    float4 kind = uKind[tKind[i.first + tri] & 255];
    float t = (i.wp.x + i.wp.y + i.wp.z) / 40.0;   // stripes 20 units wide
    float blur = fwidth(t);
    if (kind.w < 0.5) discard;
    float3 col = kind.rgb;
    if (kind.w > 1.5) {
        float s = smoothstep(0.25 - blur, 0.25 + blur, abs(frac(t) - 0.5)) * saturate(1.5 - blur * 2.0);
        col = lerp(col, dot(col, float3(0.3, 0.6, 0.1)) > 0.35 ? float3(0.05, 0.05, 0.07) : float3(1, 1, 1), s * 0.55);
    }
    float3 N = normalize(i.nrm);
    if (dot(N, uCamPos - i.wp) < 0) N = -N;   // whichever way the hull is wound
    float light = 0.70 + 0.22 * saturate(-N.z * 0.5 + 0.5) + 0.08 * saturate(dot(N, uSunDir));
    float f = saturate((distance(i.wp, uCamPos) - uFogStart) / max(1.0, uFogEnd - uFogStart));
    return float4(lerp(col * light, pow(saturate(uFogCol), 1.0 / 2.2), f * 0.25), 1.0);
}
)";

constexpr const char* kWall = CM_GROUND_WORLD_CB R"(
struct VSOut {
    float4 pos  : SV_POSITION;
    float3 edge : TEXCOORD0;
};
VSOut VSMain(float3 pos : POSITION, float3 edge : NORMAL) {
    VSOut o;
    o.pos = mul(float4(pos, 1.0), uViewProj);
    o.edge = edge;
    return o;
}
float4 PSMain(VSOut i) : SV_Target {
    float3 px = i.edge / max(fwidth(i.edge), 1e-6);   // pixels to each edge
    float e = 1.0 - saturate(min(px.x, min(px.y, px.z)) - 1.0);
    return float4(lerp(float3(0.10, 0.78, 0.95), float3(0.72, 0.98, 1.0), e), lerp(0.17, 0.95, e));
}
)";

bool make_shaders(ID3D11Device* dev, const char* src, const D3D11_INPUT_ELEMENT_DESC* el, UINT n, ComPtr<ID3D11VertexShader>& vs,
                  ComPtr<ID3D11PixelShader>& ps, ComPtr<ID3D11InputLayout>& il) {
    ComPtr<ID3DBlob> v, p;
    return SUCCEEDED(compile_shader(src, "VSMain", "vs_5_0", &v)) && SUCCEEDED(compile_shader(src, "PSMain", "ps_5_0", &p)) &&
           SUCCEEDED(dev->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &vs)) &&
           SUCCEEDED(dev->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &ps)) &&
           SUCCEEDED(dev->CreateInputLayout(el, n, v->GetBufferPointer(), v->GetBufferSize(), &il));
}

bool make_buffer(ID3D11Device* dev, const void* data, size_t bytes, UINT bind, ComPtr<ID3D11Buffer>& out) {
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.ByteWidth = static_cast<UINT>(bytes);
    bd.BindFlags = bind;
    D3D11_SUBRESOURCE_DATA sd{};
    sd.pSysMem = data;
    return SUCCEEDED(dev->CreateBuffer(&bd, &sd, &out));
}

} // namespace

// ------------------------------------------------------------------ by kind --

void GroundLook::take(const cw::Collision& c, cw::GroundTable t) {
    forget();
    table_ = std::move(t);
    for (const cw::CollisionMesh& m : c.meshes) {
        first_of_.push_back({static_cast<float>(kinds_.size()), 0, 0});   // whole numbers to 16 million
        const size_t nv = m.verts.size() / 3;
        for (size_t k = 0; k + 2 < m.indices.size(); k += 3) {
            if (m.indices[k] >= nv || m.indices[k + 1] >= nv || m.indices[k + 2] >= nv) continue;   // prepare_collision_mesh leaves it out
            kinds_.push_back(table_.of(cw::triangle_surface(m, k / 3)));
        }
    }
}

void GroundLook::forget() {
    clear();
    kinds_.clear();
    first_of_.clear();
    kindBuf_.Reset();
    kindSrv_.Reset();
    failed_ = false;
    changed_ = true;
}

void GroundLook::choose(bool on, int only) {
    changed_ |= only != only_;
    on_ = on;
    only_ = only;
}

bool GroundLook::ready(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    if (failed_ || (kinds_.empty() && !kindSrv_)) return false;
    failed_ = true;   // until all of it is there
    if (!vs_) {
        const D3D11_INPUT_ELEMENT_DESC el[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"NORMAL", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"TEXCOORD", 2, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"TEXCOORD", 3, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 48, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        };
        if (!make_shaders(dev, kGround, el, ARRAYSIZE(el), vs_, ps_, il_)) return false;
        D3D11_BUFFER_DESC bd{};
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.ByteWidth = 256 * 16;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(dev->CreateBuffer(&bd, nullptr, &palette_))) return false;
    }
    if (!kindSrv_) {
        if (!make_buffer(dev, kinds_.data(), kinds_.size(), D3D11_BIND_SHADER_RESOURCE, kindBuf_)) return false;
        D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
        sd.Format = DXGI_FORMAT_R8_UINT;
        sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
        sd.Buffer.NumElements = static_cast<UINT>(kinds_.size());
        if (FAILED(dev->CreateShaderResourceView(kindBuf_.Get(), &sd, &kindSrv_))) return false;
        kinds_ = {};
    }
    if (changed_) {
        float rows[256][4] = {};
        for (size_t k = 0; k < table_.kinds.size() && k < 256; ++k) {
            for (int c = 0; c < 3; ++c) rows[k][c] = static_cast<float>((table_.kinds[k].color >> (16 - 8 * c)) & 255) / 255.0f;
            rows[k][3] = only_ >= 0 && static_cast<size_t>(only_) != k ? 0.0f : table_.kinds[k].stands_out ? 2.0f : 1.0f;
        }
        ctx->UpdateSubresource(palette_.Get(), 0, nullptr, rows, 0, 0);
        changed_ = false;
    }
    failed_ = false;
    return true;
}

int GroundLook::cull(const std::vector<InstCPU>& insts, const std::vector<MeshGPU>& meshes, const WorldCamera& cam, float farD,
                     const float planes[6][4]) {
    clear();
    static constexpr float kNone[3] = {0, 0, 0};
    const int n = cull_into(insts, meshes, kNone, 1.0f, cam, farD, planes);
    for (Bucket& b : buckets_)
        if (b.meshIndex < first_of_.size()) b.tint = first_of_[b.meshIndex].data();
    return n;
}

int GroundLook::paint(ID3D11Device* dev, ID3D11DeviceContext* ctx, size_t& tris) {
    if (buckets_.empty()) return 0;
    ctx->PSSetConstantBuffers(1, 1, palette_.GetAddressOf());
    ctx->PSSetShaderResources(0, 1, kindSrv_.GetAddressOf());
    const int n = draw(dev, ctx, {il_.Get(), vs_.Get(), ps_.Get(), nullptr, nullptr, nullptr}, tris);
    ID3D11ShaderResourceView* none = nullptr;
    ctx->PSSetShaderResources(0, 1, &none);
    return n;
}

// ------------------------------------------------------------------ walls --

std::vector<WallVtx> unseen_wall_mesh(const cw::Collision& c) {
    constexpr float kFlat = 0.94f;   // faces that meet at less than 20 degrees have no edge between them
    std::vector<WallVtx> out;
    for (const cw::CollisionInstance& inst : c.instances) {
        if (!cw::is_unseen_wall(inst) || inst.mesh >= c.meshes.size()) continue;
        const cw::CollisionMesh& m = c.meshes[inst.mesh];
        const size_t nv = m.verts.size() / 3;
        std::map<std::array<float, 3>, uint32_t> same;   // corners at one place are one corner
        std::vector<uint32_t> at(nv);
        std::vector<std::array<float, 3>> pos(nv);
        const float* w = inst.world;
        for (size_t v = 0; v < nv; ++v) {
            const float* p = &m.verts[v * 3];
            at[v] = same.try_emplace({p[0], p[1], p[2]}, static_cast<uint32_t>(v)).first->second;
            for (size_t r = 0; r < 3; ++r) pos[v][r] = w[r] * p[0] + w[4 + r] * p[1] + w[8 + r] * p[2] + w[12 + r];
        }
        struct Tri { uint32_t v[3]; float n[3]; };
        std::vector<Tri> tris;
        for (size_t k = 0; k + 2 < m.indices.size(); k += 3) {
            const uint32_t* i = &m.indices[k];
            if (i[0] >= nv || i[1] >= nv || i[2] >= nv) continue;
            Tri t{{i[0], i[1], i[2]}, {}};
            float a[3], b[3];
            for (size_t r = 0; r < 3; ++r) {
                a[r] = pos[i[1]][r] - pos[i[0]][r];
                b[r] = pos[i[2]][r] - pos[i[0]][r];
            }
            for (size_t r = 0; r < 3; ++r) t.n[r] = a[(r + 1) % 3] * b[(r + 2) % 3] - a[(r + 2) % 3] * b[(r + 1) % 3];
            const float len = std::hypot(t.n[0], t.n[1], t.n[2]);
            if (!(len > 0) || !std::isfinite(len)) continue;
            for (float& n : t.n) n /= len;
            tris.push_back(t);
        }
        std::map<std::pair<uint32_t, uint32_t>, std::vector<uint32_t>> sides;   // edge -> the triangles on it
        const auto side = [&](const Tri& t, size_t k) {   // the edge opposite corner k
            const uint32_t a = at[t.v[(k + 1) % 3]], b = at[t.v[(k + 2) % 3]];
            return std::pair{std::min(a, b), std::max(a, b)};
        };
        for (uint32_t t = 0; t < tris.size(); ++t)
            for (size_t k = 0; k < 3; ++k) sides[side(tris[t], k)].push_back(t);
        for (uint32_t t = 0; t < tris.size(); ++t) {
            float inside[3] = {0, 0, 0};
            for (size_t k = 0; k < 3; ++k)
                for (const uint32_t o : sides[side(tris[t], k)]) {
                    const float* a = tris[t].n;
                    const float* b = tris[o].n;
                    if (o != t && std::fabs(a[0] * b[0] + a[1] * b[1] + a[2] * b[2]) > kFlat) inside[k] = 1;
                }
            for (size_t k = 0; k < 3; ++k) {
                WallVtx v;
                std::copy(pos[tris[t].v[k]].begin(), pos[tris[t].v[k]].end(), v.pos);
                for (size_t e = 0; e < 3; ++e) v.edge[e] = (e == k ? 1.0f : 0.0f) + inside[e];
                out.push_back(v);
            }
        }
    }
    return out;
}

int WallLook::paint(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11BlendState* blend, ID3D11DepthStencilState* noWrite, size_t& tris) {
    if (verts_.empty() || failed_) return 0;
    if (!vs_ || !vb_) {
        const D3D11_INPUT_ELEMENT_DESC el[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        };
        failed_ = (!vs_ && !make_shaders(dev, kWall, el, ARRAYSIZE(el), vs_, ps_, il_)) ||
                  !make_buffer(dev, verts_.data(), verts_.size() * sizeof(WallVtx), D3D11_BIND_VERTEX_BUFFER, vb_);
        if (failed_) return 0;
    }
    const UINT stride = sizeof(WallVtx), offset = 0;
    ctx->IASetInputLayout(il_.Get());
    ctx->IASetVertexBuffers(0, 1, vb_.GetAddressOf(), &stride, &offset);
    ctx->VSSetShader(vs_.Get(), nullptr, 0);
    ctx->PSSetShader(ps_.Get(), nullptr, 0);
    ctx->OMSetBlendState(blend, nullptr, 0xffffffff);
    ctx->OMSetDepthStencilState(noWrite, 0);
    ctx->Draw(static_cast<UINT>(verts_.size()), 0);
    tris += verts_.size() / 3;
    return 1;
}

} // namespace castlemist::render
