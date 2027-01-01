/// @file
/// @brief One colour laid over the finished picture (world_curtain.h).

#include "world_curtain.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace castlemist::render {

using Microsoft::WRL::ComPtr;

namespace {
constexpr const char* kCurtain = R"(
cbuffer C : register(b0) { float4 color; };
float4 VSMain(uint id : SV_VertexID) : SV_Position {
    float2 t = float2((id << 1) & 2, id & 2);
    return float4(t * float2(2, -2) + float2(-1, 1), 0, 1);
}
float4 PSMain() : SV_Target { return color; }
)";
} // namespace

bool WorldCurtain::set(const std::array<float, 4>& color) {
    std::array<float, 4> c{};
    for (size_t k = 0; k < 4; ++k) c[k] = std::isfinite(color[k]) ? std::clamp(color[k], 0.0f, 1.0f) : 0.0f;
    if (c[3] == 0) c = {};
    if (c == color_) return false;
    color_ = c;
    return true;
}

void WorldCurtain::reset() {
    const std::array<float, 4> keep = color_;
    *this = WorldCurtain{};
    color_ = keep;
}

bool WorldCurtain::create(ID3D11Device* dev) {
    if (vs_ || failed_) return !failed_;
    failed_ = true;
    ComPtr<ID3DBlob> vs, ps, err;
    if (FAILED(D3DCompile(kCurtain, std::strlen(kCurtain), "world_curtain", nullptr, nullptr, "VSMain", "vs_5_0", 0, 0, &vs, &err)) ||
        FAILED(D3DCompile(kCurtain, std::strlen(kCurtain), "world_curtain", nullptr, nullptr, "PSMain", "ps_5_0", 0, 0, &ps, &err)) ||
        FAILED(dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &vs_)) ||
        FAILED(dev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &ps_)))
        return false;
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = 16;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    D3D11_BLEND_DESC bl{};
    auto& t = bl.RenderTarget[0];
    t.BlendEnable = TRUE;
    t.SrcBlend = D3D11_BLEND_SRC_ALPHA;
    t.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    t.SrcBlendAlpha = D3D11_BLEND_ZERO;
    t.DestBlendAlpha = D3D11_BLEND_ONE;
    t.BlendOp = t.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    const D3D11_DEPTH_STENCIL_DESC ds{};
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    if (FAILED(dev->CreateBuffer(&bd, nullptr, &cb_)) || FAILED(dev->CreateBlendState(&bl, &mix_)) ||
        FAILED(dev->CreateDepthStencilState(&ds, &noDepth_)) || FAILED(dev->CreateRasterizerState(&rd, &raster_)))
        return false;
    failed_ = false;
    return true;
}

void WorldCurtain::draw(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11RenderTargetView* target, int w, int h) {
    if (color_[3] == 0 || !dev || !target || !create(dev)) return;
    ctx->UpdateSubresource(cb_.Get(), 0, nullptr, color_.data(), 0, 0);
    ctx->OMSetRenderTargets(1, &target, nullptr);
    const D3D11_VIEWPORT vp{0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1};
    ctx->RSSetViewports(1, &vp);
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vs_.Get(), nullptr, 0);
    ctx->GSSetShader(nullptr, nullptr, 0);
    ctx->PSSetShader(ps_.Get(), nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, cb_.GetAddressOf());
    ctx->OMSetBlendState(mix_.Get(), nullptr, 0xffffffff);
    ctx->OMSetDepthStencilState(noDepth_.Get(), 0);
    ctx->RSSetState(raster_.Get());
    ctx->Draw(3, 0);
    ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
}

} // namespace castlemist::render
