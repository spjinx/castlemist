/// @file
/// @brief The Shader view's small edits of a game pixel shader (src/render/dxbc_patch.h): the
///        movable alpha cutoff and the normal-map output, drawn on D3D's software device with
///        D3DCompile'd stand-ins for a game shader. No test opens Gw2.dat.

#include "test_framework.h"

#include "dxbc_patch.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace patch = castlemist::render::dxbc_patch;
using Microsoft::WRL::ComPtr;

namespace {

std::vector<uint8_t> compile(const char* src, const char* target) {
    ComPtr<ID3DBlob> b, err;
    if (FAILED(D3DCompile(src, std::strlen(src), nullptr, nullptr, nullptr, "main", target, 0, 0, &b, &err)))
        ::castlemist::test::fail(__FILE__, __LINE__, err ? static_cast<const char*>(err->GetBufferPointer()) : "no compile");
    const auto* p = static_cast<const uint8_t*>(b->GetBufferPointer());
    return {p, p + b->GetBufferSize()};
}

// The shape of a game shader's cutout: a colour map with an alpha test, a normal map, a light.
const char* kGameLike = R"(
cbuffer C : register(b0) { float4 light; };
Texture2D colour : register(t0); Texture2D normal : register(t1);
SamplerState s0 : register(s0); SamplerState s1 : register(s1);
float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    float4 c = colour.Sample(s0, uv);
    if (c.a < 0.25) discard;
    float3 n = normal.Sample(s1, uv).xyz * 2 - 1;
    return float4(c.rgb * saturate(dot(n, light.xyz)), light.w);
})";

using Pixel = std::array<uint8_t, 4>;

/// Draws @p ps over a 4 x 1 target: t0 has the alphas 0, 0.2, 0.4 and 1, t1 the colour
/// (200, 100, 250). A discarded pixel keeps the clear colour (9, 9, 9, 9). @p cutoff goes to b13.
std::array<Pixel, 4> draw(const std::vector<uint8_t>& ps, float cutoff) {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    CHECK(SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev,
                                      nullptr, &ctx)));
    const auto texture = [&](const std::array<Pixel, 4>& px) {
        D3D11_TEXTURE2D_DESC d{4, 1, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 0};
        const D3D11_SUBRESOURCE_DATA init{px.data(), 16, 0};
        ComPtr<ID3D11Texture2D> t;
        ComPtr<ID3D11ShaderResourceView> v;
        CHECK(SUCCEEDED(dev->CreateTexture2D(&d, &init, &t)));
        CHECK(SUCCEEDED(dev->CreateShaderResourceView(t.Get(), nullptr, &v)));
        return v;
    };
    const auto constants = [&](float x, float w) {
        const float v[4] = {x, x, x, w};
        const D3D11_BUFFER_DESC d{16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
        const D3D11_SUBRESOURCE_DATA init{v, 0, 0};
        ComPtr<ID3D11Buffer> b;
        CHECK(SUCCEEDED(dev->CreateBuffer(&d, &init, &b)));
        return b;
    };
    const auto colour = texture({Pixel{255, 255, 255, 0}, {255, 255, 255, 51}, {255, 255, 255, 102}, {255, 255, 255, 255}});
    const auto normal = texture({Pixel{200, 100, 250, 7}, {200, 100, 250, 7}, {200, 100, 250, 7}, {200, 100, 250, 7}});
    const auto light = constants(1.0f, 1.0f), cut = constants(cutoff, 0.0f);

    ComPtr<ID3D11VertexShader> vsh;
    ComPtr<ID3D11PixelShader> psh;
    const std::vector<uint8_t> vs = compile(R"(
void main(uint i : SV_VertexID, out float4 pos : SV_Position, out float2 uv : TEXCOORD0) {
    uv = float2(i == 1 ? 2 : 0, i == 2 ? 2 : 0); pos = float4(uv.x * 2 - 1, 1 - uv.y * 2, 0, 1);
})", "vs_5_0");
    CHECK(SUCCEEDED(dev->CreateVertexShader(vs.data(), vs.size(), nullptr, &vsh)));
    CHECK(SUCCEEDED(dev->CreatePixelShader(ps.data(), ps.size(), nullptr, &psh)));

    D3D11_TEXTURE2D_DESC td{4, 1, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
    ComPtr<ID3D11Texture2D> target, back;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11SamplerState> point;
    CHECK(SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &target)));
    CHECK(SUCCEEDED(dev->CreateRenderTargetView(target.Get(), nullptr, &rtv)));
    td.BindFlags = 0;
    td.Usage = D3D11_USAGE_STAGING;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    CHECK(SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &back)));
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    CHECK(SUCCEEDED(dev->CreateSamplerState(&sd, &point)));

    const float clear[4] = {9 / 255.0f, 9 / 255.0f, 9 / 255.0f, 9 / 255.0f};
    const D3D11_VIEWPORT vp{0, 0, 4, 1, 0, 1};
    ID3D11ShaderResourceView* srvs[] = {colour.Get(), normal.Get()};
    ID3D11SamplerState* samplers[] = {point.Get(), point.Get()};
    ctx->ClearRenderTargetView(rtv.Get(), clear);
    ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
    ctx->RSSetViewports(1, &vp);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vsh.Get(), nullptr, 0);
    ctx->PSSetShader(psh.Get(), nullptr, 0);
    ctx->PSSetShaderResources(0, 2, srvs);
    ctx->PSSetSamplers(0, 2, samplers);
    ctx->PSSetConstantBuffers(0, 1, light.GetAddressOf());
    ctx->PSSetConstantBuffers(patch::kCutoffRegister, 1, cut.GetAddressOf());
    ctx->Draw(3, 0);
    ctx->CopyResource(back.Get(), target.Get());
    D3D11_MAPPED_SUBRESOURCE m{};
    CHECK(SUCCEEDED(ctx->Map(back.Get(), 0, D3D11_MAP_READ, 0, &m)));
    std::array<Pixel, 4> out;
    std::memcpy(out.data(), m.pData, 16);
    ctx->Unmap(back.Get(), 0);
    return out;
}

constexpr Pixel kCleared = {9, 9, 9, 9};

/// Which of the four pixels were drawn: "0011" when the first two were cut away.
std::string drawn(const std::array<Pixel, 4>& px) {
    std::string s;
    for (const Pixel& p : px) s += p == kCleared ? '0' : '1';
    return s;
}

}  // namespace

// The runtime refuses a shader whose container hash is wrong: it must be the compiler's.
CM_TEST(dxbc_patch, hash_is_the_compilers) {
    for (const char* target : {"ps_4_0", "ps_5_0"}) {
        const std::vector<uint8_t> b = compile(kGameLike, target);
        uint32_t h[4];
        patch::container_hash(b.data(), b.size(), h);
        CHECK(std::memcmp(h, b.data() + 4, 16) == 0);
    }
}

// The moved cutoff cuts at the number it is given, and what stays is the shader's own colour.
CM_TEST(dxbc_patch, cutoff_moves_the_alpha_test_only) {
    const std::vector<uint8_t> own = compile(kGameLike, "ps_5_0");
    const std::vector<uint8_t> moved = patch::with_cutoff(own, {0, 0, 3});
    CHECK_FALSE(moved.empty());
    const auto before = draw(own, 0.0f);
    CHECK_EQ(drawn(before), std::string("0011"));
    CHECK_EQ(drawn(draw(moved, 0.0f)), std::string("1111"));
    CHECK_EQ(drawn(draw(moved, 0.1f)), std::string("0111"));
    CHECK_EQ(drawn(draw(moved, 0.6f)), std::string("0001"));
    CHECK(draw(moved, 0.25f) == before);
}

// Asked for a test the shader does not have, nothing is edited.
CM_TEST(dxbc_patch, cutoff_refuses_what_it_does_not_find) {
    const std::vector<uint8_t> own = compile(kGameLike, "ps_5_0");
    CHECK(patch::with_cutoff(own, {1, 0, 3}).empty());    // no second discard
    CHECK(patch::with_cutoff(own, {0, 1, 3}).empty());    // it reads t0, not t1
    CHECK(patch::with_cutoff(own, {0, 0, 1}).empty());    // it reads alpha, not green
    CHECK(patch::with_cutoff({1, 2, 3}, {0, 0, 3}).empty());
}

// A test whose sample does not always run is left alone: moved there, it would not always cut.
CM_TEST(dxbc_patch, cutoff_refuses_a_sample_in_a_branch_or_a_loop) {
    const std::vector<uint8_t> branch = compile(R"(
cbuffer C : register(b0) { float4 light; };
Texture2D colour : register(t0); SamplerState s0 : register(s0);
float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    float a = 1;
    [branch] if (light.x > 0.5) a = colour.SampleLevel(s0, uv, 0).a;
    if (a < 0.25) discard;
    return float4(a, a, a, 1);
})", "ps_5_0");
    CHECK(patch::with_cutoff(branch, {0, 0, 3}).empty());
    const std::vector<uint8_t> loop = compile(R"(
cbuffer C : register(b0) { float4 light; };
Texture2D colour : register(t0); SamplerState s0 : register(s0);
float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    float4 c = colour.SampleLevel(s0, uv, 0);
    [loop] for (int i = 0; i < (int)light.y; ++i) c.a *= light.z;
    if (c.a < 0.25) discard;
    return c;
})", "ps_5_0");
    CHECK(patch::with_cutoff(loop, {0, 0, 3}).empty());
}

// The normal view shows the normal map's own texel, with the shader's cutout, and grey for a
// shader that reads none.
CM_TEST(dxbc_patch, sample_output_shows_the_normal_map) {
    const std::vector<uint8_t> own = compile(kGameLike, "ps_5_0");
    const auto map = draw(patch::with_sample_output(own, 1), 0.0f);
    CHECK_EQ(drawn(map), std::string("0011"));
    CHECK(map[3] == (Pixel{200, 100, 250, 255}));
    const auto none = draw(patch::with_sample_output(own, -1), 0.0f);
    CHECK_EQ(drawn(none), std::string("0011"));
    CHECK_EQ(static_cast<int>(none[3][0]), 89);
    CHECK(none[3][0] == none[3][1] && none[3][1] == none[3][2]);
    CHECK(none[3][3] < 200);   // told apart from a texel by its alpha
    // Both edits together: the cutoff moved, the normal map shown.
    const auto both = draw(patch::with_sample_output(patch::with_cutoff(own, {0, 0, 3}), 1), 0.6f);
    CHECK_EQ(drawn(both), std::string("0001"));
    CHECK(both[3] == map[3]);
}
