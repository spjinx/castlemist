/// @file
/// @brief The map's baked sun shadow in WorldView (world_shadows.h).

#include "world_shadows.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "detail/math.h"
#include "world_camera.h"
#include "world_shadows_hlsl.h"

namespace castlemist::render {

using Microsoft::WRL::ComPtr;

namespace {

constexpr float kLeastVariance = 5e-6f, kBleedCut = 0.4f;   // the client's, in the box's depth
constexpr uint32_t kSmallSide = 2048;                       // the longest side of the averaged copy
constexpr size_t kBytesAFrame = 8u << 20;

struct ShadowsCB {
    float u[4], v[4], w[4], size[4], eye[4], copy[4];
};
static_assert(sizeof(ShadowsCB) == 96);

struct PassCB {
    float sun[4], sunColor[4];
    float eye[4], ray[4], rayX[4], rayY[4];   // as in world_lights_hlsl.h
    float nearDist, farDist, encode, pad;
};
static_assert(sizeof(PassCB) == 112);

constexpr const char* kPass = CM_WORLD_SHADOWS_HLSL R"(
cbuffer ShadowPass : register(b0) {
    float4 uSun; float4 uSunColor;
    float4 uEye; float4 uRay; float4 uRayX; float4 uRayY;
    float uNear; float uFar; float uEncode; float uPad;
};
Texture2D tNormal : register(t0);
Texture2D<float> tDepth : register(t1);
float4 VSMain(uint id : SV_VertexID) : SV_Position {
    float2 t = float2((id << 1) & 2, id & 2);
    return float4(t * float2(2, -2) + float2(-1, 1), 0, 1);
}
// The part of the sun that kLightAccum put in the light buffer and that does not get here.
float4 PSMain(float4 sv : SV_Position) : SV_Target {
    int3 at = int3(sv.xy, 0);
    float3 n = tNormal.Load(at).rgb * 2.0 - 1.0;
    float len = length(n);
    if (len < 0.1) discard;   // the sky
    float ndl = saturate(dot(float4(n / len, 1.0), uSun));
    if (ndl <= 0) discard;
    float depth = uNear * uFar / (uFar - tDepth.Load(at) * (uFar - uNear));
    float3 P = uEye.xyz + (uRay.xyz + sv.x * uRayX.xyz + sv.y * uRayY.xyz) * depth;
    return float4(uSunColor.rgb * ndl, pow(ndl, 8.0) * uSunColor.w) * uEncode * (1.0 - worldSun(P));
}
// The averaged copy: depth and depth squared over the pixels one of its own covers.
float2 PSSmall(float4 sv : SV_Position) : SV_Target {
    int k = (int)uNear;
    int2 from = int2(sv.xy) * k, last = int2(uFar, uEncode) - 1;
    float2 sum = 0;
    [loop] for (int y = 0; y < k; ++y)
        [loop] for (int x = 0; x < k; ++x) {
            float d = tShadowDepth.Load(int3(min(from + int2(x, y), last), 0));
            sum += float2(d, d * d);
        }
    return sum / (k * k);
}
)";

} // namespace

// ---- the test, on the CPU ----------------------------------------------------

float world_shadow_lit(const WorldShadowMap& map, const float p[3]) {
    if (!map.ok()) return 1;
    const float* m = map.world_to_shadow;
    float at[3];
    for (int k = 0; k < 3; ++k) at[k] = p[0] * m[k] + p[1] * m[4 + k] + p[2] * m[8 + k] + m[12 + k];
    const float u = at[0] * 0.5f + 0.5f, v = 0.5f - at[1] * 0.5f, d = at[2];
    if (!(u >= 0 && u <= 1 && v >= 0 && v <= 1)) return 1;
    const float tx = u * static_cast<float>(map.width) - 0.5f, ty = v * static_cast<float>(map.height) - 0.5f;
    const float bx = std::floor(tx), by = std::floor(ty), fx = tx - bx, fy = ty - by;
    const float wx[4] = {(1 - fx) / 4, (2 - fx) / 4, (1 + fx) / 4, fx / 4}, wy[4] = {(1 - fy) / 4, (2 - fy) / 4, (1 + fy) / 4, fy / 4};
    const auto depth = [&](int x, int y) {
        const auto cx = static_cast<size_t>(std::clamp(x, 0, static_cast<int>(map.width) - 1));
        const auto cy = static_cast<size_t>(std::clamp(y, 0, static_cast<int>(map.height) - 1));
        return static_cast<float>(map.depth[cy * map.width + cx]) / 65535.0f;
    };
    float mean = 0, var = 0;
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 4; ++i) mean += wx[i] * wy[j] * depth(static_cast<int>(bx) - 1 + i, static_cast<int>(by) - 1 + j);
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 4; ++i) {
            const float e = depth(static_cast<int>(bx) - 1 + i, static_cast<int>(by) - 1 + j) - mean;
            var += wx[i] * wy[j] * e * e;
        }
    if (d < mean) return 1;
    var = std::min(var + kLeastVariance, 1.0f);
    return std::clamp((var / (var + (mean - d) * (mean - d)) - kBleedCut) / (1 - kBleedCut), 0.0f, 1.0f);
}

float world_shadow_sun(float lit, float influence) {
    return influence >= 0 ? (1 - influence) * lit : 1 - (1 - lit) * (1 + influence);
}

// ---- the picture -------------------------------------------------------------

void WorldShadows::reset() {
    const bool on = on_;
    *this = WorldShadows{};
    on_ = on;
}

void WorldShadows::set(std::shared_ptr<const WorldShadowMap> map) {
    reset();
    if (!map || !map->ok()) return;
    map_ = std::move(map);
    width_ = map_->width;
    height_ = map_->height;
    const float* m = map_->world_to_shadow;
    for (int row = 0; row < 3; ++row)
        for (int k = 0; k < 4; ++k) rows_[row][k] = m[k * 4 + row];
    // One pixel of the picture in map units, along the picture's shorter step.
    const auto step = [&](int row, uint32_t pixels) {
        const float len = std::hypot(rows_[row][0], rows_[row][1], rows_[row][2]);
        return len > 0 ? 2.0f / (len * static_cast<float>(pixels)) : 1.0f;
    };
    unitsPerPixel_ = std::max(std::min(step(0, width_), step(1, height_)), 1e-3f);
}

bool WorldShadows::create(ID3D11Device* dev) {
    if (made_ == dev) return !failed_;
    made_ = dev;
    failed_ = true;
    if (width_ > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || height_ > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) return false;
    const auto compile = [&](const char* entry, const char* target, ComPtr<ID3DBlob>& out) {
        ComPtr<ID3DBlob> err;
        return SUCCEEDED(D3DCompile(kPass, std::strlen(kPass), "world_shadows", nullptr, nullptr, entry, target, 0, 0, &out, &err));
    };
    ComPtr<ID3DBlob> vs, ps, average;
    if (!compile("VSMain", "vs_5_0", vs) || !compile("PSMain", "ps_5_0", ps) || !compile("PSSmall", "ps_5_0", average) ||
        FAILED(dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &vs_)) ||
        FAILED(dev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &ps_)) ||
        FAILED(dev->CreatePixelShader(average->GetBufferPointer(), average->GetBufferSize(), nullptr, &psSmall_)))
        return false;
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.ByteWidth = sizeof(ShadowsCB);
    if (FAILED(dev->CreateBuffer(&bd, nullptr, &cb_))) return false;
    bd.ByteWidth = sizeof(PassCB);
    if (FAILED(dev->CreateBuffer(&bd, nullptr, &passCb_))) return false;
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(dev->CreateSamplerState(&sd, &sampler_))) return false;
    D3D11_BLEND_DESC bl{};
    auto& t = bl.RenderTarget[0];
    t.BlendEnable = TRUE;
    t.SrcBlend = t.DestBlend = t.SrcBlendAlpha = t.DestBlendAlpha = D3D11_BLEND_ONE;
    t.BlendOp = t.BlendOpAlpha = D3D11_BLEND_OP_REV_SUBTRACT;   // what is there, less the shader's
    t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(dev->CreateBlendState(&bl, &subtract_))) return false;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = width_;
    td.Height = height_;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R16_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(dev->CreateTexture2D(&td, nullptr, &tex_)) || FAILED(dev->CreateShaderResourceView(tex_.Get(), nullptr, &srv_)))
        return false;
    bytes_ = static_cast<size_t>(width_) * height_ * 2;
    failed_ = false;
    return true;
}

void WorldShadows::send(ID3D11DeviceContext* ctx, uint32_t rows) {
    const uint32_t end = std::min(height_, sent_ + std::max(rows, 1u));
    const D3D11_BOX box{0, sent_, 0, width_, end, 1};
    ctx->UpdateSubresource(tex_.Get(), 0, &box, map_->depth.data() + static_cast<size_t>(sent_) * width_, width_ * 2, 0);
    sent_ = end;
}

void WorldShadows::make_small(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    uint32_t k = 1;   // a power of two divides the picture evenly: its tiles are 64 wide
    while (std::max(width_, height_) / k > kSmallSide) k *= 2;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = std::max(width_ / k, 1u);
    td.Height = std::max(height_ / k, 1u);
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R32G32_FLOAT;
    td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    UINT can = 0;
    constexpr UINT need = D3D11_FORMAT_SUPPORT_SHADER_SAMPLE | D3D11_FORMAT_SUPPORT_MIP_AUTOGEN | D3D11_FORMAT_SUPPORT_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> t;
    ComPtr<ID3D11RenderTargetView> rtv;
    if (FAILED(dev->CheckFormatSupport(td.Format, &can)) || (can & need) != need || FAILED(dev->CreateTexture2D(&td, nullptr, &t)) ||
        FAILED(dev->CreateRenderTargetView(t.Get(), nullptr, &rtv)) || FAILED(dev->CreateShaderResourceView(t.Get(), nullptr, &smallSrv_)))
        return;   // the full picture alone
    PassCB c{};
    c.nearDist = static_cast<float>(k);
    c.farDist = static_cast<float>(width_);
    c.encode = static_cast<float>(height_);
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(ctx->Map(passCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return;
    std::memcpy(ms.pData, &c, sizeof c);
    ctx->Unmap(passCb_.Get(), 0);
    // The caller's target comes back afterwards.
    ID3D11RenderTargetView* target = nullptr;
    ID3D11DepthStencilView* dsv = nullptr;
    ctx->OMGetRenderTargets(1, &target, &dsv);
    D3D11_VIEWPORT was[1];
    UINT n = 1;
    ctx->RSGetViewports(&n, was);
    const D3D11_VIEWPORT vp{0, 0, static_cast<float>(td.Width), static_cast<float>(td.Height), 0, 1};
    ctx->RSSetViewports(1, &vp);
    ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
    ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vs_.Get(), nullptr, 0);
    ctx->PSSetShader(psSmall_.Get(), nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, passCb_.GetAddressOf());
    ctx->PSSetShaderResources(kWorldShadowsTexture, 1, srv_.GetAddressOf());
    ctx->RSSetState(nullptr);
    ctx->Draw(3, 0);
    ctx->OMSetRenderTargets(1, &target, dsv);
    if (n) ctx->RSSetViewports(1, was);
    if (target) target->Release();
    if (dsv) dsv->Release();
    ctx->GenerateMips(smallSrv_.Get());
    smallStep_ = static_cast<float>(k);
    bytes_ += static_cast<size_t>(td.Width) * td.Height * 8 * 4 / 3;
    small_ = true;
}

void WorldShadows::begin(const Frame& f) {
    shown_ = false;
    ID3D11ShaderResourceView* srv[2] = {nullptr, nullptr};
    ID3D11Buffer* cb = nullptr;
    if (on_ && map_ && create(f.dev)) {
        const size_t rows = kBytesAFrame / (static_cast<size_t>(width_) * 2);
        do send(f.ctx, static_cast<uint32_t>(rows));
        while (f.all && sent_ < height_);
        if (sent_ == height_) {
            make_small(f.dev, f.ctx);
            ready_ = true;
            map_.reset();
        }
    }
    if (on_ && f.lit && ready_) {
        ShadowsCB c{};
        for (int k = 0; k < 4; ++k) {
            c.u[k] = rows_[0][k] * 0.5f + (k == 3 ? 0.5f : 0.0f);
            c.v[k] = rows_[1][k] * -0.5f + (k == 3 ? 0.5f : 0.0f);
            c.w[k] = rows_[2][k];
        }
        c.size[0] = static_cast<float>(width_);
        c.size[1] = static_cast<float>(height_);
        c.size[2] = std::isfinite(f.influence) ? std::clamp(f.influence, -1.0f, 1.0f) : 0.0f;
        c.size[3] = 1;
        for (int k = 0; k < 3; ++k) c.eye[k] = f.cam->pos[k];
        c.eye[3] = 2 * std::tan(0.5f * f.cam->fovY) / static_cast<float>(std::max(1, f.h)) / unitsPerPixel_;
        c.copy[0] = small_ ? 1.0f : 0.0f;
        c.copy[1] = smallStep_;
        D3D11_MAPPED_SUBRESOURCE ms;
        if (SUCCEEDED(f.ctx->Map(cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
            std::memcpy(ms.pData, &c, sizeof c);
            f.ctx->Unmap(cb_.Get(), 0);
            srv[0] = srv_.Get();
            srv[1] = small_ ? smallSrv_.Get() : nullptr;
            cb = cb_.Get();
            f.ctx->PSSetSamplers(kWorldShadowsSampler, 1, sampler_.GetAddressOf());
            shown_ = true;
        }
    }
    f.ctx->PSSetShaderResources(kWorldShadowsTexture, 2, srv);
    f.ctx->PSSetConstantBuffers(kWorldShadowsSlot, 1, &cb);
}

void WorldShadows::unbind(ID3D11DeviceContext* ctx) {
    ID3D11ShaderResourceView* srv[2] = {};
    ID3D11Buffer* cb = nullptr;
    ctx->PSSetShaderResources(kWorldShadowsTexture, 2, srv);
    ctx->PSSetConstantBuffers(kWorldShadowsSlot, 1, &cb);
}

void WorldShadows::darken_light_buffer(ID3D11DeviceContext* ctx, const WorldCamera& cam, int w, int h, ID3D11RenderTargetView* target,
                                       ID3D11ShaderResourceView* normals, ID3D11ShaderResourceView* depth, const float sun[4],
                                       const float sunColor[4], float encode) {
    if (!shown_ || !target || !normals || !depth) return;
    PassCB c{};
    std::copy_n(sun, 4, c.sun);
    std::copy_n(sunColor, 4, c.sunColor);
    Vec3 fwd, right, up;
    world_camera_basis(cam, fwd, right, up);
    const float ty = std::tan(0.5f * cam.fovY), tx = ty * static_cast<float>(w) / static_cast<float>(std::max(1, h));
    const float r[3] = {right.x, right.y, right.z}, u[3] = {up.x, up.y, up.z}, d[3] = {fwd.x, fwd.y, fwd.z};
    for (int k = 0; k < 3; ++k) {
        c.eye[k] = cam.pos[k];
        c.ray[k] = d[k] - r[k] * tx + u[k] * ty;
        c.rayX[k] = r[k] * 2 * tx / static_cast<float>(std::max(1, w));
        c.rayY[k] = -u[k] * 2 * ty / static_cast<float>(std::max(1, h));
    }
    c.farDist = std::max(cam.farDist, 1.0f);
    c.nearDist = world_camera_near(cam.farDist);
    c.encode = encode;
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(ctx->Map(passCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return;
    std::memcpy(ms.pData, &c, sizeof c);
    ctx->Unmap(passCb_.Get(), 0);
    ctx->OMSetRenderTargets(1, &target, nullptr);   // the depth is read now
    ctx->OMSetBlendState(subtract_.Get(), nullptr, 0xffffffff);
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vs_.Get(), nullptr, 0);
    ctx->PSSetShader(ps_.Get(), nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, passCb_.GetAddressOf());
    ctx->PSSetSamplers(kWorldShadowsSampler, 1, sampler_.GetAddressOf());
    ID3D11ShaderResourceView* in[2] = {normals, depth};
    ctx->PSSetShaderResources(0, 2, in);
    ctx->Draw(3, 0);
    in[0] = in[1] = nullptr;
    ctx->PSSetShaderResources(0, 2, in);
    ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
}

} // namespace castlemist::render
