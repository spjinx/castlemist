/// @file
/// @brief The depth soft edges fade by: what the model views write for the game's shaders
///        (shaders.h PSDepth) and how Castlemist's own sprites read a depth buffer (kParticle).
///
/// Runs the real HLSL on a D3D11 device (hardware or WARP), one texel or pixel per case, and
/// compares with the game's own formula (docs/research/gw2-amat-draw-state.md, role 35).

#include "test_framework.h"

#include "detail/shaders.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

using Microsoft::WRL::ComPtr;
namespace shaders = castlemist::render::shaders;

constexpr float kNear = 0.5f, kFar = 900.0f, kBackground = 1.0e6f;

/// What the depth buffer holds of a surface @p view units away.
float buffer_of(float view) { return kFar / (kFar - kNear) * (1.0f - kNear / view); }
/// The pixel's own depth there, before the divide.
float clip_z(float view) { return kFar / (kFar - kNear) * (view - kNear); }

struct Gpu {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    Gpu() {
        for (D3D_DRIVER_TYPE t : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP})
            if (SUCCEEDED(D3D11CreateDevice(nullptr, t, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx))) return;
    }
    ComPtr<ID3DBlob> compile(const char* hlsl, const char* entry, const char* target) {
        ComPtr<ID3DBlob> code, err;
        CHECK(SUCCEEDED(D3DCompile(hlsl, std::strlen(hlsl), nullptr, nullptr, nullptr, entry, target, 0, 0, &code, &err)));
        return code;
    }
    /// A row of texels of @p channels floats, 1 or 4.
    ComPtr<ID3D11Texture2D> row(const std::vector<float>& v, UINT bind, UINT channels = 1, D3D11_USAGE usage = D3D11_USAGE_DEFAULT) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width = UINT(v.size()) / channels;
        d.Height = d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
        d.Format = channels == 4 ? DXGI_FORMAT_R32G32B32A32_FLOAT : DXGI_FORMAT_R32_FLOAT;
        d.Usage = usage;
        d.BindFlags = bind;
        d.CPUAccessFlags = usage == D3D11_USAGE_STAGING ? D3D11_CPU_ACCESS_READ : 0;
        const D3D11_SUBRESOURCE_DATA in{v.data(), UINT(v.size() * 4), 0};
        ComPtr<ID3D11Texture2D> t;
        CHECK(SUCCEEDED(dev->CreateTexture2D(&d, &in, &t)));
        return t;
    }
    ComPtr<ID3D11Buffer> buffer(const void* data, UINT bytes, UINT bind) {
        const D3D11_BUFFER_DESC d{bytes, D3D11_USAGE_DEFAULT, bind, 0, 0, 0};
        const D3D11_SUBRESOURCE_DATA in{data, 0, 0};
        ComPtr<ID3D11Buffer> b;
        CHECK(SUCCEEDED(dev->CreateBuffer(&d, &in, &b)));
        return b;
    }
    /// Draws @p vertices with what is bound into a row of @p width pixels: what it writes to @p channel.
    std::vector<float> draw(UINT width, UINT vertices, UINT channel) {
        const std::vector<float> zero(width * 4, 0.0f);
        const ComPtr<ID3D11Texture2D> to = row(zero, D3D11_BIND_RENDER_TARGET, 4), back = row(zero, 0, 4, D3D11_USAGE_STAGING);
        ComPtr<ID3D11RenderTargetView> rtv;
        CHECK(SUCCEEDED(dev->CreateRenderTargetView(to.Get(), nullptr, &rtv)));
        ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
        const float black[4] = {};
        ctx->ClearRenderTargetView(rtv.Get(), black);
        const D3D11_VIEWPORT vp{0, 0, float(width), 1, 0, 1};
        ctx->RSSetViewports(1, &vp);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->Draw(vertices, 0);
        ctx->CopyResource(back.Get(), to.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        CHECK(SUCCEEDED(ctx->Map(back.Get(), 0, D3D11_MAP_READ, 0, &m)));
        std::vector<float> out(width);
        for (UINT x = 0; x < width; ++x) out[x] = static_cast<const float*>(m.pData)[x * 4 + channel];
        ctx->Unmap(back.Get(), 0);
        return out;
    }
};

}  // namespace

// The game's shaders take texel * far - near for the distance behind them and subtract their own
// clip z: a surface against another reads 0, one some way before it that way, and one with
// nothing behind it is far from everything.
CM_TEST(scene_depth, texels_are_what_the_games_shaders_expect) {
    Gpu g;
    if (!g.dev) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    const std::vector<float> views = {kNear, 1.0f, 40.0f, 41.0f, 300.0f, 899.0f};
    std::vector<float> depths;
    for (float v : views) depths.push_back(buffer_of(v));
    depths.push_back(1.0f);   // the cleared background
    const ComPtr<ID3DBlob> vs = g.compile(shaders::kPost, "VSPost", "vs_5_0"), ps = g.compile(shaders::kPost, "PSDepth", "ps_5_0");
    if (!vs || !ps) return;
    ComPtr<ID3D11VertexShader> v;
    ComPtr<ID3D11PixelShader> p;
    CHECK(SUCCEEDED(g.dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &v)));
    CHECK(SUCCEEDED(g.dev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &p)));
    ComPtr<ID3D11ShaderResourceView> srv;
    CHECK(SUCCEEDED(g.dev->CreateShaderResourceView(g.row(depths, D3D11_BIND_SHADER_RESOURCE).Get(), nullptr, &srv)));
    const float cb[4] = {kNear, kFar, kBackground, 0};
    const ComPtr<ID3D11Buffer> b = g.buffer(cb, sizeof cb, D3D11_BIND_CONSTANT_BUFFER);
    g.ctx->VSSetShader(v.Get(), nullptr, 0);
    g.ctx->PSSetShader(p.Get(), nullptr, 0);
    g.ctx->PSSetShaderResources(0, 1, srv.GetAddressOf());
    g.ctx->PSSetConstantBuffers(0, 1, b.GetAddressOf());
    const std::vector<float> texel = g.draw(UINT(depths.size()), 3, 0);

    const auto behind = [&](size_t i) { return texel[i] * kFar - kNear; };
    CHECK(std::fabs(behind(0)) < 1e-3f);   // on the near plane
    for (size_t i = 0; i < views.size(); ++i) {
        const float gap = behind(i) - clip_z(views[i]);   // against itself
        std::printf("    at %g: texel %g, %g from itself\n", views[i], texel[i], gap);
        CHECK(std::fabs(gap) < 1e-3f + views[i] * 1e-3f);   // what a float depth of 32 bits leaves
    }
    CHECK(std::fabs(behind(3) - clip_z(40.0f) - 1.0f) < 0.02f);   // a sheet one unit before a wall
    CHECK(behind(6) - clip_z(kFar) > 1.0e8f);                     // the background
}

// A sprite some way before a wall: gone where it touches, half there half way through its soft
// edge, whole beyond it, before nothing and without a soft edge. A sprite's texture is white here.
CM_TEST(scene_depth, sprites_fade_out_before_a_wall) {
    Gpu g;
    if (!g.dev) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    const ComPtr<ID3DBlob> vs = g.compile(shaders::kParticle, "VSPart", "vs_5_0");
    if (!vs) return;
    ComPtr<ID3D11VertexShader> v;
    CHECK(SUCCEEDED(g.dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &v)));
    const D3D11_INPUT_ELEMENT_DESC il[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT, 0, 20, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 28, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 2, DXGI_FORMAT_R32G32_FLOAT, 0, 44, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    ComPtr<ID3D11InputLayout> layout;
    CHECK(SUCCEEDED(g.dev->CreateInputLayout(il, 5, vs->GetBufferPointer(), vs->GetBufferSize(), &layout)));
    ComPtr<ID3D11ShaderResourceView> white, wall;
    // Four channels: the alpha of a one-channel texture is 1 by the rules, but an NVIDIA driver
    // gives 0 once it has optimised the shader.
    CHECK(SUCCEEDED(g.dev->CreateShaderResourceView(g.row({1, 1, 1, 1}, D3D11_BIND_SHADER_RESOURCE, 4).Get(), nullptr, &white)));
    // The second pixel looks past the wall, which is 100 units away.
    CHECK(SUCCEEDED(g.dev->CreateShaderResourceView(g.row({buffer_of(100.0f), 1.0f}, D3D11_BIND_SHADER_RESOURCE).Get(), nullptr, &wall)));
    g.ctx->VSSetShader(v.Get(), nullptr, 0);
    g.ctx->IASetInputLayout(layout.Get());
    ID3D11ShaderResourceView* const srvs[] = {white.Get(), wall.Get()};
    g.ctx->PSSetShaderResources(0, 2, srvs);

    for (const char* entry : {"PSPart", "PSPartStraight"}) {
        const ComPtr<ID3DBlob> ps = g.compile(shaders::kParticle, entry, "ps_5_0");
        if (!ps) return;
        ComPtr<ID3D11PixelShader> p;
        CHECK(SUCCEEDED(g.dev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &p)));
        g.ctx->PSSetShader(p.Get(), nullptr, 0);
        const auto shows = [&](float at, float over) {   // before the wall, and past it
            const float a = kFar / (kFar - kNear);
            const float cb[32] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, a, 1, 0, 0, -kNear * a, 0, over, kNear, kFar, 0};
            const ComPtr<ID3D11Buffer> b = g.buffer(cb, sizeof cb, D3D11_BIND_CONSTANT_BUFFER);
            g.ctx->VSSetConstantBuffers(0, 1, b.GetAddressOf());
            g.ctx->PSSetConstantBuffers(0, 1, b.GetAddressOf());
            const float s = at * 4;   // one triangle over the whole target
            const float tri[3][13] = {{-at, -at, at, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1}, {-at, s, at, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1}, {s, -at, at, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1}};
            const ComPtr<ID3D11Buffer> vb = g.buffer(tri, sizeof tri, D3D11_BIND_VERTEX_BUFFER);
            const UINT stride = 52, off = 0;
            g.ctx->IASetVertexBuffers(0, 1, vb.GetAddressOf(), &stride, &off);
            return g.draw(2, 3, 3);
        };
        const auto near_to = [](float a, float b) {
            if (std::fabs(a - b) < 0.01f) return true;
            std::printf("    %g, not %g\n", a, b);
            return false;
        };
        std::printf("    %s: %.3f touching, %.3f half way, %.3f beyond\n", entry, shows(100.0f, 10.0f)[0], shows(95.0f, 10.0f)[0],
                    shows(89.0f, 10.0f)[0]);
        CHECK(near_to(shows(99.99f, 10.0f)[0], 0.0f));
        CHECK(near_to(shows(95.0f, 10.0f)[0], 0.5f));
        CHECK(near_to(shows(97.5f, 10.0f)[0], 0.15625f));   // smoothstep(0.25)
        CHECK(near_to(shows(89.0f, 10.0f)[0], 1.0f));
        CHECK(near_to(shows(95.0f, 0.0f)[0], 1.0f));    // no soft edge
        CHECK(near_to(shows(95.0f, 10.0f)[1], 1.0f));   // nothing behind
    }
}
