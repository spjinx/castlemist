/// @file
/// @brief One picture over to the next (world_fade.h).

#include "world_fade.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cstring>

namespace castlemist::render {

using Microsoft::WRL::ComPtr;

namespace {

constexpr const char* kFade = R"(
Texture2D<float4> tOld : register(t0);
float4 VSMain(uint id : SV_VertexID) : SV_Position {
    float2 t = float2((id << 1) & 2, id & 2);
    return float4(t * float2(2, -2) + float2(-1, 1), 0, 1);
}
float4 PSMain(float4 sv : SV_Position) : SV_Target { return tOld.Load(int3(sv.xy, 0)); }
)";

bool same_view(const WorldCamera& a, const WorldCamera& b) {
    return std::memcmp(a.pos, b.pos, sizeof a.pos) == 0 && std::memcmp(a.fwd, b.fwd, sizeof a.fwd) == 0 &&
           std::memcmp(a.up, b.up, sizeof a.up) == 0;
}

} // namespace

bool WorldFade::create(ID3D11Device* dev) {
    if (vs_ || failed_) return !failed_;
    failed_ = true;
    ComPtr<ID3DBlob> vs, ps, err;
    if (FAILED(D3DCompile(kFade, std::strlen(kFade), "world_fade", nullptr, nullptr, "VSMain", "vs_5_0", 0, 0, &vs, &err)) ||
        FAILED(D3DCompile(kFade, std::strlen(kFade), "world_fade", nullptr, nullptr, "PSMain", "ps_5_0", 0, 0, &ps, &err)) ||
        FAILED(dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &vs_)) ||
        FAILED(dev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &ps_)))
        return false;
    D3D11_BLEND_DESC bl{};
    auto& t = bl.RenderTarget[0];
    t.BlendEnable = TRUE;
    t.SrcBlend = t.SrcBlendAlpha = D3D11_BLEND_BLEND_FACTOR;
    t.DestBlend = t.DestBlendAlpha = D3D11_BLEND_INV_BLEND_FACTOR;
    t.BlendOp = t.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    D3D11_DEPTH_STENCIL_DESC ds{};
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    if (FAILED(dev->CreateBlendState(&bl, &mix_)) || FAILED(dev->CreateDepthStencilState(&ds, &noDepth_)) ||
        FAILED(dev->CreateRasterizerState(&rd, &raster_)))
        return false;
    failed_ = false;
    return true;
}

bool WorldFade::begin(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11RenderTargetView* picture, const WorldCamera& cam, double now) {
    on_ = false;
    if (!picture || !create(dev)) return false;
    ComPtr<ID3D11Resource> res;
    ComPtr<ID3D11Texture2D> from;
    picture->GetResource(&res);
    if (FAILED(res.As(&from))) return false;
    D3D11_TEXTURE2D_DESC td{}, had{};
    from->GetDesc(&td);
    if (tex_) tex_->GetDesc(&had);
    if (!tex_ || had.Width != td.Width || had.Height != td.Height || had.Format != td.Format) {
        srv_.Reset();
        tex_.Reset();
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        td.CPUAccessFlags = td.MiscFlags = 0;
        if (FAILED(dev->CreateTexture2D(&td, nullptr, &tex_)) || FAILED(dev->CreateShaderResourceView(tex_.Get(), nullptr, &srv_))) return false;
    }
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
    ctx->CopyResource(tex_.Get(), from.Get());
    cam_ = cam;
    from_ = now;
    return on_ = true;
}

void WorldFade::draw(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* target, int w, int h, const WorldCamera& cam, double now) {
    if (!on_) return;
    const float left = 1.0f - static_cast<float>((now - from_) / kSeconds);
    D3D11_TEXTURE2D_DESC td{};
    if (tex_) tex_->GetDesc(&td);
    if (!(left > 0) || !same_view(cam, cam_) || static_cast<int>(td.Width) != w || static_cast<int>(td.Height) != h) {
        stop();
        return;
    }
    const float part = std::min(left, 1.0f), factor[4] = {part, part, part, part};
    ctx->OMSetRenderTargets(1, &target, nullptr);
    const D3D11_VIEWPORT vp{0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1};
    ctx->RSSetViewports(1, &vp);
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vs_.Get(), nullptr, 0);
    ctx->PSSetShader(ps_.Get(), nullptr, 0);
    ctx->PSSetShaderResources(0, 1, srv_.GetAddressOf());
    ctx->OMSetBlendState(mix_.Get(), factor, 0xffffffff);
    ctx->OMSetDepthStencilState(noDepth_.Get(), 0);
    ctx->RSSetState(raster_.Get());
    ctx->Draw(3, 0);
    ID3D11ShaderResourceView* none = nullptr;
    ctx->PSSetShaderResources(0, 1, &none);
    ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
}

} // namespace castlemist::render
