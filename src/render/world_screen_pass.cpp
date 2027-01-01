/// @file
/// @brief The full-screen passes' shared half (world_screen_pass.h).

#include "world_screen_pass.h"

#include <algorithm>
#include <cstring>

#include "detail/shader_compile.h"

namespace castlemist::render {

using Microsoft::WRL::ComPtr;

bool ScreenTarget::fit(ID3D11Device* dev, int width, int height, DXGI_FORMAT format) {
    width = std::max(1, width);
    height = std::max(1, height);
    D3D11_TEXTURE2D_DESC td{};
    if (tex) tex->GetDesc(&td);
    if (srv && w == width && h == height && td.Format == format) return true;
    *this = {};
    td = {};
    td.Width = static_cast<UINT>(width);
    td.Height = static_cast<UINT>(height);
    td.MipLevels = td.ArraySize = 1;
    td.Format = format;
    td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    if (FAILED(dev->CreateTexture2D(&td, nullptr, &tex)) || FAILED(dev->CreateRenderTargetView(tex.Get(), nullptr, &rtv)) ||
        FAILED(dev->CreateShaderResourceView(tex.Get(), nullptr, &srv))) {
        *this = {};
        return false;
    }
    w = width;
    h = height;
    return true;
}

bool ScreenPass::pixel(ID3D11Device* dev, const char* source, const char* entry, ComPtr<ID3D11PixelShader>& to) const {
    ComPtr<ID3DBlob> b;
    return SUCCEEDED(compile_shader(source, entry, "ps_5_0", &b)) &&
           SUCCEEDED(dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &to));
}

bool ScreenPass::create(ID3D11Device* dev, const char* source, UINT cbBytes) {
    *this = {};
    ComPtr<ID3DBlob> b;
    if (FAILED(compile_shader(source, "VSScreen", "vs_5_0", &b)) ||
        FAILED(dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &vs_)))
        return false;
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.ByteWidth = cbBytes_ = cbBytes;
    if (FAILED(dev->CreateBuffer(&bd, nullptr, &cb_))) return false;
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    D3D11_BLEND_DESC bl{};
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
    const D3D11_DEPTH_STENCIL_DESC dd{};
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    return SUCCEEDED(dev->CreateSamplerState(&sd, &clamp_)) && SUCCEEDED(dev->CreateBlendState(&bl, &rgbOnly_)) &&
           SUCCEEDED(dev->CreateDepthStencilState(&dd, &noDepth_)) && SUCCEEDED(dev->CreateRasterizerState(&rd, &raster_));
}

void ScreenPass::begin(ID3D11DeviceContext* ctx, bool rgbOnly) const {
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vs_.Get(), nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, cb_.GetAddressOf());
    ctx->PSSetSamplers(0, 1, clamp_.GetAddressOf());
    ctx->OMSetDepthStencilState(noDepth_.Get(), 0);
    ctx->OMSetBlendState(rgbOnly ? rgbOnly_.Get() : nullptr, nullptr, 0xffffffff);
    ctx->RSSetState(raster_.Get());
}

void ScreenPass::draw(ID3D11DeviceContext* ctx, ID3D11PixelShader* ps, const ScreenTarget& to,
                      std::initializer_list<ID3D11ShaderResourceView*> in, const void* constants) const {
    draw(ctx, ps, to.rtv.Get(), to.w, to.h, in, constants);
}

void ScreenPass::draw(ID3D11DeviceContext* ctx, ID3D11PixelShader* ps, ID3D11RenderTargetView* to, int w, int h,
                      std::initializer_list<ID3D11ShaderResourceView*> in, const void* constants) const {
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(ctx->Map(cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return;
    std::memcpy(ms.pData, constants, cbBytes_);
    ctx->Unmap(cb_.Get(), 0);
    ID3D11ShaderResourceView* t[kInputs] = {};
    ctx->PSSetShaderResources(0, kInputs, t);
    ctx->OMSetRenderTargets(1, &to, nullptr);
    std::copy_n(in.begin(), std::min<size_t>(in.size(), kInputs), t);
    ctx->PSSetShaderResources(0, kInputs, t);
    const D3D11_VIEWPORT vp{0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1};
    ctx->RSSetViewports(1, &vp);
    ctx->PSSetShader(ps, nullptr, 0);
    ctx->Draw(3, 0);
}

void ScreenPass::end(ID3D11DeviceContext* ctx) const {
    ID3D11ShaderResourceView* none[kInputs] = {};
    ctx->PSSetShaderResources(0, kInputs, none);
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
    ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
}

} // namespace castlemist::render
