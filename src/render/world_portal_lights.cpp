/// @file
/// @brief The portal lights of a map (world_portal_lights.h).

#include "world_portal_lights.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>

#include "detail/shader_compile.h"
#include "world_camera.h"

namespace castlemist::render {

using Microsoft::WRL::ComPtr;

namespace {

constexpr float kDarkest = 0.025f;   ///< the game goes no lower
constexpr size_t kMostCorners = 64, kMostPanes = 20000;

struct PortalCB {
    Mat4 viewProj;
    float eye[4];      ///< w: near
    float ahead[4];    ///< the way the camera looks; w: far
    float fog[4];      ///< start, end
};

constexpr const char* kPortal = R"(
cbuffer PortalCB : register(b0) { row_major float4x4 uViewProj; float4 uEye; float4 uAhead; float4 uFog; };
Texture2D<float> tDepth : register(t0);
struct V {
    float4 pos : SV_Position; float3 at : TEXCOORD0; nointerpolation float3 n : TEXCOORD1;
    nointerpolation float4 how : TEXCOORD2;
};
V VSMain(float3 pos : POSITION, float3 n : NORMAL, float4 how : TEXCOORD0) {
    V o;
    o.pos = mul(float4(pos, 1), uViewProj);
    o.at = pos;
    o.n = n;
    o.how = how;
    return o;
}
float eased(float x) { x = saturate(x); return x * x * (3 - 2 * x); }
float4 PSMain(V i) : SV_Target {
    float3 to = i.at - uEye.xyz;
    float away = length(to);
    float behind = uEye.w * uAhead.w / (uAhead.w - tDepth.Load(int3(i.pos.xy, 0)) * (uAhead.w - uEye.w));
    float k = eased(away / i.how.x) * eased((behind - dot(to, uAhead.xyz)) / i.how.y);
    k *= 1 - saturate(1.4 * (away - uFog.x) / max(1.0, uFog.y - uFog.x));
    return float4((0.5 + k * ((dot(i.n, to) < 0 ? i.how.z : i.how.w) - 0.5)).xxx, 1);
}
)";

} // namespace

std::vector<PortalVtx> portal_panes(const std::vector<MapPortalLight>& lights, float day) {
    std::vector<PortalVtx> out;
    size_t panes = 0;
    for (const MapPortalLight& l : lights) {
        const size_t n = l.points.size() / 3;
        if (n < 3 || n > kMostCorners || l.data.empty() || ++panes > kMostPanes) continue;
        const auto &a = l.data[0], &b = l.data[std::min<size_t>(1, l.data.size() - 1)];   // by day, by night
        const auto mix = [day](float byDay, float night) { return night + (byDay - night) * std::clamp(day, 0.0f, 1.0f); };
        PortalVtx v{};
        v.fade[0] = std::max(mix(a.fadeCamera, b.fadeCamera), 1e-3f);
        v.fade[1] = std::max(mix(a.fadeLight, b.fadeLight), 1e-3f);
        v.side[0] = std::max(mix(a.lighten, b.lighten), kDarkest);
        v.side[1] = std::max(mix(a.darken, b.darken), kDarkest);
        bool sound = std::isfinite(v.fade[0]) && std::isfinite(v.fade[1]) && std::isfinite(v.side[0]) && std::isfinite(v.side[1]);
        for (const float p : l.points) sound &= std::isfinite(p) && std::fabs(p) < 1e7f;
        // The pane's own normal, over all its corners.
        const float* const p = l.points.data();
        double sum[3] = {};
        for (size_t i = 0; i < n; ++i) {
            const float *q = p + 3 * i, *r = p + 3 * ((i + 1) % n);
            for (int k = 0; k < 3; ++k) {
                const int u = (k + 1) % 3, w = (k + 2) % 3;
                sum[k] -= (static_cast<double>(q[u]) - p[u]) * (static_cast<double>(r[w]) - p[w]) - (static_cast<double>(q[w]) - p[w]) * (static_cast<double>(r[u]) - p[u]);
            }
        }
        const double len = std::sqrt(sum[0] * sum[0] + sum[1] * sum[1] + sum[2] * sum[2]);
        if (!sound || !(len > 1e-3)) continue;
        for (int k = 0; k < 3; ++k) v.nrm[k] = static_cast<float>(sum[k] / len);
        for (size_t i = 1; i + 1 < n; ++i)
            for (const size_t c : {size_t{0}, i, i + 1}) {
                std::copy_n(p + 3 * c, 3, v.pos);
                out.push_back(v);
            }
    }
    return out;
}

float portal_light_at(const PortalVtx& v, const float eye[3], const float ahead[3], float behind) {
    const auto eased = [](float x) { x = std::clamp(x, 0.0f, 1.0f); return x * x * (3 - 2 * x); };
    float away2 = 0, deep = 0, facing = 0;
    for (int k = 0; k < 3; ++k) {
        const float to = v.pos[k] - eye[k];
        away2 += to * to;
        deep += to * ahead[k];
        facing += to * v.nrm[k];
    }
    const float k = eased(std::sqrt(away2) / v.fade[0]) * eased((behind - deep) / v.fade[1]);
    return 2 * std::clamp(0.5f + k * ((facing < 0 ? v.side[0] : v.side[1]) - 0.5f), 0.0f, 1.0f);
}

void WorldPortalLights::set(const std::vector<MapPortalLight>& lights) {
    lights_ = lights;
    vb_.Reset();
    day_ = -1;
    count_ = 0;
    made_ = nullptr;   // the device can be another one
}

bool WorldPortalLights::create(ID3D11Device* dev) {
    if (made_ == dev) return !failed_;
    made_ = dev;
    failed_ = true;
    vb_.Reset();
    day_ = -1;
    ComPtr<ID3DBlob> vs, ps;
    const D3D11_INPUT_ELEMENT_DESC el[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(PortalVtx, pos), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(PortalVtx, nrm), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(PortalVtx, fade), D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    if (FAILED(compile_shader(kPortal, "VSMain", "vs_5_0", &vs)) || FAILED(compile_shader(kPortal, "PSMain", "ps_5_0", &ps)) ||
        FAILED(dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, vs_.ReleaseAndGetAddressOf())) ||
        FAILED(dev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, ps_.ReleaseAndGetAddressOf())) ||
        FAILED(dev->CreateInputLayout(el, 3, vs->GetBufferPointer(), vs->GetBufferSize(), il_.ReleaseAndGetAddressOf())))
        return false;
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.ByteWidth = sizeof(PortalCB);
    if (FAILED(dev->CreateBuffer(&bd, nullptr, cb_.ReleaseAndGetAddressOf()))) return false;
    D3D11_BLEND_DESC bl{};
    auto& t = bl.RenderTarget[0];   // what is there times twice the shader's number
    t.BlendEnable = TRUE;
    t.SrcBlend = D3D11_BLEND_DEST_COLOR;
    t.DestBlend = D3D11_BLEND_SRC_COLOR;
    t.SrcBlendAlpha = D3D11_BLEND_ZERO;
    t.DestBlendAlpha = D3D11_BLEND_ONE;
    t.BlendOp = t.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(dev->CreateBlendState(&bl, twice_.ReleaseAndGetAddressOf()))) return false;
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    if (FAILED(dev->CreateRasterizerState(&rd, raster_.ReleaseAndGetAddressOf()))) return false;
    D3D11_DEPTH_STENCIL_DESC dd{};
    if (FAILED(dev->CreateDepthStencilState(&dd, noDepth_.ReleaseAndGetAddressOf()))) return false;
    failed_ = false;
    return true;
}

int WorldPortalLights::draw(const Frame& f) {
    if (lights_.empty() || !f.target || !f.depth || !create(f.dev)) return 0;
    if (day_ != f.day) {
        day_ = f.day;
        vb_.Reset();
        const std::vector<PortalVtx> v = portal_panes(lights_, f.day);
        count_ = static_cast<UINT>(v.size());
        if (count_) {
            D3D11_BUFFER_DESC bd{};
            bd.Usage = D3D11_USAGE_IMMUTABLE;
            bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            bd.ByteWidth = static_cast<UINT>(v.size() * sizeof(PortalVtx));
            const D3D11_SUBRESOURCE_DATA sd{v.data(), 0, 0};
            if (FAILED(f.dev->CreateBuffer(&bd, &sd, &vb_))) count_ = 0;
        }
    }
    if (!count_) return 0;
    Vec3 fwd, right, up;
    world_camera_basis(*f.cam, fwd, right, up);
    PortalCB c{};
    c.viewProj = world_camera_viewproj(*f.cam, static_cast<float>(f.w) / static_cast<float>(std::max(1, f.h)));
    std::copy_n(f.cam->pos, 3, c.eye);
    c.eye[3] = world_camera_near(f.cam->farDist);
    c.ahead[0] = fwd.x; c.ahead[1] = fwd.y; c.ahead[2] = fwd.z;
    c.ahead[3] = std::max(f.cam->farDist, 1.0f);
    c.fog[0] = f.fogStart; c.fog[1] = f.fogEnd;
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(f.ctx->Map(cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return 0;
    std::memcpy(ms.pData, &c, sizeof c);
    f.ctx->Unmap(cb_.Get(), 0);
    ComPtr<ID3D11RasterizerState> was;
    ComPtr<ID3D11DepthStencilState> wasDepth;
    UINT ref = 0;
    f.ctx->RSGetState(&was);
    f.ctx->OMGetDepthStencilState(&wasDepth, &ref);
    f.ctx->OMSetRenderTargets(1, &f.target, nullptr);   // the depth is read now
    f.ctx->OMSetBlendState(twice_.Get(), nullptr, 0xffffffff);
    f.ctx->OMSetDepthStencilState(noDepth_.Get(), 0);
    f.ctx->RSSetState(raster_.Get());
    f.ctx->IASetInputLayout(il_.Get());
    f.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    const UINT stride = sizeof(PortalVtx), zero = 0;
    f.ctx->IASetVertexBuffers(0, 1, vb_.GetAddressOf(), &stride, &zero);
    f.ctx->VSSetShader(vs_.Get(), nullptr, 0);
    f.ctx->PSSetShader(ps_.Get(), nullptr, 0);
    f.ctx->VSSetConstantBuffers(0, 1, cb_.GetAddressOf());
    f.ctx->PSSetConstantBuffers(0, 1, cb_.GetAddressOf());
    f.ctx->PSSetShaderResources(0, 1, &f.depth);
    f.ctx->Draw(count_, 0);
    ID3D11ShaderResourceView* none = nullptr;
    f.ctx->PSSetShaderResources(0, 1, &none);
    f.ctx->OMSetRenderTargets(0, nullptr, nullptr);
    f.ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    f.ctx->OMSetDepthStencilState(wasDepth.Get(), ref);
    f.ctx->RSSetState(was.Get());
    return 1;
}

} // namespace castlemist::render
