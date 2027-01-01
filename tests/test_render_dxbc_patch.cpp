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
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace patch = castlemist::render::dxbc_patch;
namespace dxbc = castlemist::dxbc;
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

namespace {

// The shape of a game vertex shader: matrices, a tint, a scrolled UV set, a clamp with a branch-free select.
const char* kPlantVs = R"(
cbuffer C : register(b0) { row_major float4x4 world; row_major float4x4 wvp; float4 tint; float4 scroll[3]; };
struct O { float4 pos : SV_Position; float4 col : TEXCOORD0; };
O main(float3 p : POSITION, float3 n : NORMAL, float2 uv : TEXCOORD0) {
    O o;
    o.pos = mul(float4(p, 1), wvp);
    float3 wn = normalize(mul(n, (float3x3)world));
    float2 t = float2(dot(float4(uv, 0, 1), scroll[0]), dot(float4(uv, 0, 1), scroll[1]));
    o.col = float4(saturate(-wn.z * tint.rgb + (t.x > 0.5 ? scroll[2].xyz : -scroll[2].xyz)), t.y);
    return o;
})";
struct PlantC { float world[16], wvp[16], tint[4], scroll[3][4]; };
constexpr uint32_t kPlantVec4s = 10;   // a copy's own: all but the last two rows of the scroll
std::vector<std::pair<uint32_t, uint32_t>> plant_own() {
    std::vector<std::pair<uint32_t, uint32_t>> v;
    for (uint32_t k = 0; k < kPlantVec4s; ++k) v.emplace_back(k, kPlantVec4s - 1 - k);   // any order will do
    return v;
}

PlantC plant(int i, float shift) {
    PlantC c{};
    const float a = 0.37f * static_cast<float>(i), s = 0.05f + 0.013f * static_cast<float>(i % 7);
    const float ca = std::cos(a) * s, sa = std::sin(a) * s;
    const float w[16] = {ca, sa, 0, 0, -sa, ca, 0, 0, 0, 0, s, 0, -0.9f + 0.11f * static_cast<float>(i % 17), -0.9f + 0.13f * static_cast<float>(i / 17), 0.5f, 1};
    std::memcpy(c.world, w, sizeof w);
    std::memcpy(c.wvp, w, sizeof w);
    c.wvp[12] += shift;
    for (int k = 0; k < 4; ++k) c.tint[k] = 0.3f + 0.1f * static_cast<float>((i + k) % 7);
    c.scroll[0][0] = c.scroll[1][1] = 1;
    c.scroll[0][3] = 0.01f * static_cast<float>(i);
    for (int k = 0; k < 3; ++k) c.scroll[2][k] = 0.05f * static_cast<float>(k + 1);
    return c;
}

/// @p n plants on a 256 x 256 target: one draw each with @p vs, or (@p copies > 0) that many a draw.
std::vector<uint8_t> draw_plants(const std::vector<uint8_t>& vs, int n, uint32_t copies, float shift = 0) {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    CHECK(SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx)));
    ComPtr<ID3D11VertexShader> vsh;
    ComPtr<ID3D11PixelShader> psh;
    ComPtr<ID3D11InputLayout> il;
    const std::vector<uint8_t> ps = compile("float4 main(float4 p : SV_Position, float4 c : TEXCOORD0) : SV_Target { return c; }", "ps_5_0");
    const D3D11_INPUT_ELEMENT_DESC el[] = {{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                           {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                           {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    CHECK(SUCCEEDED(dev->CreateVertexShader(vs.data(), vs.size(), nullptr, &vsh)));
    CHECK(SUCCEEDED(dev->CreatePixelShader(ps.data(), ps.size(), nullptr, &psh)));
    CHECK(SUCCEEDED(dev->CreateInputLayout(el, 3, vs.data(), vs.size(), &il)));
    const float verts[3][8] = {{-1, -1, 0, 0, 0, -1, 0, 1}, {0, 1, 0, 0.3f, 0, -1, 0.5f, 0}, {1, -1, 0, 0, 0.4f, -1, 1, 1}};
    D3D11_BUFFER_DESC bd{sizeof verts, D3D11_USAGE_DEFAULT, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0};
    const D3D11_SUBRESOURCE_DATA vi{verts, 0, 0};
    ComPtr<ID3D11Buffer> vb, cb, own;
    CHECK(SUCCEEDED(dev->CreateBuffer(&bd, &vi, &vb)));
    bd = {65536, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
    CHECK(SUCCEEDED(dev->CreateBuffer(&bd, nullptr, &cb)));
    CHECK(SUCCEEDED(dev->CreateBuffer(&bd, nullptr, &own)));
    D3D11_TEXTURE2D_DESC td{256, 256, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
    ComPtr<ID3D11Texture2D> target, back;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11RasterizerState> rs;
    CHECK(SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &target)));
    CHECK(SUCCEEDED(dev->CreateRenderTargetView(target.Get(), nullptr, &rtv)));
    td.BindFlags = 0;
    td.Usage = D3D11_USAGE_STAGING;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    CHECK(SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &back)));
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    CHECK(SUCCEEDED(dev->CreateRasterizerState(&rd, &rs)));
    const float clear[4] = {0, 0, 0, 0};
    const D3D11_VIEWPORT vp{0, 0, 256, 256, 0, 1};
    const UINT stride = 32, offset = 0;
    ctx->ClearRenderTargetView(rtv.Get(), clear);
    ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
    ctx->RSSetViewports(1, &vp);
    ctx->RSSetState(rs.Get());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->IASetInputLayout(il.Get());
    ctx->IASetVertexBuffers(0, 1, vb.GetAddressOf(), &stride, &offset);
    ctx->VSSetShader(vsh.Get(), nullptr, 0);
    ctx->PSSetShader(psh.Get(), nullptr, 0);
    ctx->VSSetConstantBuffers(0, 1, cb.GetAddressOf());
    ctx->VSSetConstantBuffers(patch::kCopiesRegister, 1, own.GetAddressOf());
    const int step = copies ? static_cast<int>(copies) : 1;
    for (int i = 0; i < n; i += step) {
        const int m = std::min(step, n - i);
        D3D11_MAPPED_SUBRESOURCE ms{};
        CHECK(SUCCEEDED(ctx->Map(cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms)));
        PlantC first = plant(i, shift);
        if (copies) std::memset(&first, 0x7F, kPlantVec4s * 16);   // nobody may read these here
        std::memcpy(ms.pData, &first, sizeof first);
        ctx->Unmap(cb.Get(), 0);
        if (copies) {
            CHECK(SUCCEEDED(ctx->Map(own.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms)));
            for (int k = 0; k < m; ++k) {
                const PlantC c = plant(i + k, shift);
                for (const auto& [reg, place] : plant_own())
                    std::memcpy(static_cast<uint8_t*>(ms.pData) + (static_cast<uint32_t>(k) * kPlantVec4s + place) * 16, reinterpret_cast<const uint8_t*>(&c) + reg * 16, 16);
            }
            ctx->Unmap(own.Get(), 0);
        }
        if (copies) ctx->DrawInstanced(3, static_cast<UINT>(m), 0, 0);
        else ctx->Draw(3, 0);
    }
    ctx->CopyResource(back.Get(), target.Get());
    D3D11_MAPPED_SUBRESOURCE m{};
    CHECK(SUCCEEDED(ctx->Map(back.Get(), 0, D3D11_MAP_READ, 0, &m)));
    std::vector<uint8_t> out(256 * 256 * 4);
    for (size_t y = 0; y < 256; ++y) std::memcpy(&out[y * 1024], static_cast<const uint8_t*>(m.pData) + y * m.RowPitch, 1024);
    ctx->Unmap(back.Get(), 0);
    return out;
}

}  // namespace

// The edited shader draws many plants in one call, pixel for pixel what one call each draws.
CM_TEST(dxbc_patch, instances_draw_the_same_picture) {
    const std::vector<uint8_t> own = compile(kPlantVs, "vs_5_0"), many = patch::with_instances(own, plant_own(), kPlantVec4s);
    CHECK(!many.empty());
    if (many.empty()) return;
    const uint32_t copies = patch::instances_per_draw(kPlantVec4s);
    CHECK_EQ(copies, 4096u / kPlantVec4s);
    const int n = static_cast<int>(copies) + 60;   // two calls
    const std::vector<uint8_t> one = draw_plants(own, n, 0), all = draw_plants(many, n, copies);
    CHECK(one == all);
    CHECK(std::count_if(one.begin(), one.end(), [](uint8_t b) { return b != 0; }) > 20000);
    CHECK(one != draw_plants(own, n, 0, 0.02f));   // the picture does depend on the constants
}

// A skinned shader of the game unpacks its normal from bytes, last one first; edited it takes the floats as they are.
CM_TEST(dxbc_patch, float_frame_reads_the_normal_as_it_is) {
    const char* const packed = R"(
cbuffer C : register(b0) { float4 bones[8]; };
struct V { float3 p : POSITION; float3 n : NORMAL; float3 t : TANGENT; uint4 b : BLENDINDICES; };
struct O { float3 n : TEXCOORD0; float3 t : TEXCOORD1; float4 p : SV_Position; };
float3 turn(float3 v, uint b) { return float3(dot(v, bones[b].xyz), dot(v, bones[b + 1].xyz), dot(v, bones[b + 2].xyz)); }
O main(V v) { O o; o.n = turn(v.n.zyx * 2 - 1, v.b.x); o.t = turn(v.t.zyx * 2 - 1, v.b.x); o.p = float4(v.p, 1); return o; })";
    const std::vector<uint8_t> own = compile(packed, "vs_5_0"), edited = patch::with_float_frame(own);
    CHECK_EQ(edited.size(), own.size());
    if (edited.size() != own.size()) return;
    uint32_t h[4];
    patch::container_hash(edited.data(), edited.size(), h);
    CHECK(std::memcmp(h, edited.data() + 4, 16) == 0);
    int reads = 0;
    for (const auto& c : dxbc::decode(edited).code)
        if (c.opcode == dxbc::kMad && c.ops.size() == 4 && c.ops[1].type == dxbc::kOpInput) {
            ++reads;
            int want = 0;
            for (int k = 0; k < 4; ++k) {
                if (!(c.ops[0].mask >> k & 1)) continue;
                CHECK_EQ(int(c.ops[1].swz[static_cast<size_t>(k)]), want++);
                CHECK_EQ(c.ops[2].immf(k), 1.0f);
                CHECK_EQ(c.ops[3].immf(k), 0.0f);
            }
        }
    CHECK_EQ(reads, 2);
    // One that reads floats already, or its normal in two ways, stays as it is; so does what is no such shader.
    CHECK(patch::with_float_frame(edited).empty());
    CHECK(patch::with_float_frame(compile(R"(
float4 main(float3 p : POSITION, float3 n : NORMAL) : SV_Position { return float4(p + n.zyx * 2 - 1, n.y); })", "vs_5_0")).empty());
    CHECK(patch::with_float_frame(compile(kGameLike, "ps_5_0")).empty());
    CHECK(patch::with_float_frame({}).empty());
}

CM_TEST(dxbc_patch, instances_refuse_what_they_cannot_hold) {
    const std::vector<uint8_t> own = compile(kPlantVs, "vs_5_0");
    CHECK(patch::with_instances(own, plant_own(), kPlantVec4s - 1).empty());   // a value past the end of a copy
    CHECK(patch::with_instances(own, plant_own(), 2049).empty());              // not two copies in a buffer
    CHECK(patch::with_instances({}, {}, 16).empty());
    CHECK(patch::with_instances(compile(kGameLike, "ps_5_0"), {}, 16).empty());
    CHECK(patch::with_instances(compile(R"(
cbuffer C : register(b0) { float4 v[16]; };
float4 main(float3 p : POSITION, uint i : BLENDINDICES) : SV_Position { return float4(p, 1) * v[i]; })", "vs_5_0"), {{0, 0}}, 16).empty());
    CHECK(patch::with_instances(compile(R"(
cbuffer C : register(b0) { float4 v; };
cbuffer D : register(b1) { float4 w; };
float4 main(float3 p : POSITION) : SV_Position { return float4(p, 1) * v + w; })", "vs_5_0"), {{0, 0}}, 16).empty());
    CHECK(patch::with_instances(compile(R"(
cbuffer C : register(b0) { float4 v; };
float4 main(float3 p : POSITION, uint i : SV_InstanceID) : SV_Position { return float4(p, i) * v + p.x * v.yzwx; })", "vs_5_0"), {{0, 0}}, 16).empty());
}
