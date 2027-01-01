/// @file
/// @brief The material preview on each shape (castlemist/render/material_preview.h), drawn
///        offscreen with a small shader of the game's form. Only a machine with no D3D11
///        device (hardware or WARP) skips.

#include "test_framework.h"

#include "castlemist/render/material_preview.h"
#include "castlemist/render/model_renderer.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <windows.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <vector>

namespace r = castlemist::render;
using castlemist::extract::PreviewShape;

namespace {

std::vector<uint8_t> compiled(const char* src, const char* target) {
    ID3DBlob* b = nullptr;
    std::vector<uint8_t> out;
    if (SUCCEEDED(D3DCompile(src, std::strlen(src), "preview", nullptr, nullptr, "main", target, 0, 0, &b, nullptr))) {
        const auto* p = static_cast<const uint8_t*>(b->GetBufferPointer());
        out.assign(p, p + b->GetBufferSize());
    }
    if (b) b->Release();
    return out;
}

// Red shows u, green v, blue is full wherever the shape is.
GameMaterial uv_material() {
    GameMaterial g;
    g.ok = true;
    g.vsDXBC = compiled(R"(
cbuffer C : register(b0) { column_major float4x4 WorldViewProjection; };
struct VI { float3 pos : POSITION; float2 uv : TEXCOORD0; };
struct VO { float2 uv : TEXCOORD0; float4 pos : SV_POSITION; };
VO main(VI i) { VO o; o.pos = mul(float4(i.pos, 1), WorldViewProjection); o.uv = i.uv; return o; })", "vs_5_0");
    g.psDXBC = compiled(R"(
struct PI { float2 uv : TEXCOORD0; float4 pos : SV_POSITION; };
float4 main(PI i) : SV_Target { return float4(i.uv, 1, 1); })", "ps_5_0");
    g.vsUniforms = {{"WorldViewProjection", 4, 0, 0, 4}};
    g.vsConstBuf = 64;
    return g;
}

/// A hidden window with the view on it; skips on a machine that can draw nothing.
struct View {
    HWND wnd = nullptr;
    View() {
        WNDCLASSA wc{};
        wc.lpfnWndProc = DefWindowProcA;
        wc.hInstance = GetModuleHandleA(nullptr);
        wc.lpszClassName = "cm_test_material_preview";
        RegisterClassA(&wc);
        bool device = false;
        for (D3D_DRIVER_TYPE t : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
            ID3D11Device* dev = nullptr;
            if (!device && SUCCEEDED(D3D11CreateDevice(nullptr, t, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, nullptr))) {
                dev->Release();
                device = true;
            }
        }
        if (!device) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
        wnd = CreateWindowExA(0, wc.lpszClassName, "material preview test", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, wc.hInstance, nullptr);
        CHECK(r::initialize(wnd));
    }
    ~View() {
        r::shutdown();
        if (wnd) DestroyWindow(wnd);
    }
};

/// The colour in the middle of the sphere @p mat is drawn on.
std::array<int, 3> middle(const GameMaterial& mat) {
    std::vector<uint8_t> px;
    CHECK(r::render_material_preview(mat, {}, 64, px));
    const size_t at = (32 * 64 + 32) * 4;
    if (px.size() < at + 4) return {-1, -1, -1};
    return {px[at], px[at + 1], px[at + 2]};
}

/// A "DDS " cubemap, one texel a face, every face of one colour.
std::vector<uint8_t> small_cube(uint8_t red, uint8_t green, uint8_t blue) {
    std::vector<uint8_t> b(128, 0);
    const auto put = [&](size_t at, uint32_t v) { std::memcpy(&b[at], &v, 4); };
    std::memcpy(b.data(), "DDS ", 4);
    put(4, 124), put(8, 0x1007), put(12, 1), put(16, 1), put(28, 1);
    put(76, 32), put(80, 0x41), put(88, 32), put(92, 0xff0000), put(96, 0xff00), put(100, 0xff), put(104, 0xff000000);
    put(108, 0x1008), put(112, 0xfe00);
    for (int face = 0; face < 6; ++face) b.insert(b.end(), {blue, green, red, 255});
    return b;
}

} // namespace

// Sunrise's blade is nothing but a cubemap of its own: with a flat picture in its place it drew black.
CM_TEST(material_preview, a_cube_slot_gets_a_cube) {
    GameMaterial g = uv_material();
    g.psDXBC = compiled(R"(
TextureCube sky : register(t1); SamplerState smp : register(s1);
struct PI { float2 uv : TEXCOORD0; float4 pos : SV_POSITION; };
float4 main(PI i) : SV_Target { return float4(sky.Sample(smp, float3(i.uv, 1)).rgb, 1); })", "ps_5_0");
    GameSamplerCPU s;
    s.slot = 1;
    s.global = 1;   // no picture that the flat reader knows
    s.fileId = 5;
    s.isCube = true;
    s.cube = std::make_shared<const std::vector<uint8_t>>(small_cube(200, 100, 50));
    g.samplers = {s};
    View view;
    const std::array<int, 3> own = middle(g);
    CHECK(std::abs(own[0] - 200) <= 2 && std::abs(own[1] - 100) <= 2 && std::abs(own[2] - 50) <= 2);
    // A file that is no cubemap, or a broken one: grey, never black.
    for (const auto& cube : {std::shared_ptr<const std::vector<uint8_t>>{}, std::make_shared<const std::vector<uint8_t>>(140, uint8_t{7})}) {
        g.samplers[0].cube = cube;
        const std::array<int, 3> grey = middle(g);
        CHECK(grey[0] > 40 && grey[0] == grey[1] && grey[1] == grey[2]);
    }
}

// Leaves and some weapons multiply by twice the model's own colour, which the engine hands over.
CM_TEST(material_preview, a_model_without_a_colour_of_its_own_is_not_black) {
    GameMaterial g = uv_material();
    g.psDXBC = compiled(R"(
cbuffer C : register(b0) { float4 ModelColor; };
struct PI { float2 uv : TEXCOORD0; float4 pos : SV_POSITION; };
float4 main(PI i) : SV_Target { return float4(float3(0.8, 0.4, 0.2) * ModelColor.rgb * 2, ModelColor.a * 2); })", "ps_5_0");
    g.psUniforms = {{"ModelColor", 2, 1, 0, 1}};
    g.psConstBuf = 16;
    View view;
    const std::array<int, 3> c = middle(g);
    CHECK(std::abs(c[0] - 204) <= 2 && std::abs(c[1] - 102) <= 2 && std::abs(c[2] - 51) <= 2);
}

CM_TEST(material_preview, each_shape_is_whole_centred_and_unmirrored) {
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "cm_test_material_preview";
    RegisterClassA(&wc);
    HWND wnd = CreateWindowExA(0, wc.lpszClassName, "material preview test", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr,
                               wc.hInstance, nullptr);
    bool device = false;
    for (D3D_DRIVER_TYPE t : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
        ID3D11Device* dev = nullptr;
        if (!device && SUCCEEDED(D3D11CreateDevice(nullptr, t, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, nullptr))) {
            dev->Release();
            device = true;
        }
    }
    if (!device) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    const GameMaterial mat = uv_material();
    CHECK(!mat.vsDXBC.empty() && !mat.psDXBC.empty());
    std::vector<uint8_t> px;
    CHECK_FALSE(r::render_material_preview(mat, {}, 64, px));   // before initialize()
    CHECK(r::initialize(wnd));
    constexpr int kSize = 128;
    std::vector<uint8_t> sphere;
    for (const PreviewShape shape : {PreviewShape::Sphere, PreviewShape::Box, PreviewShape::Flat, PreviewShape::Sphere}) {
        CHECK(r::render_material_preview(mat, {}, kSize, px, shape));
        CHECK_EQ(px.size(), size_t(kSize) * kSize * 4);
        const int back = px[2];   // blue of a corner: the background
        auto inside = [&](int x, int y) { return px[(static_cast<size_t>(y) * kSize + x) * 4 + 2] > back + 60; };
        auto at = [&](int x, int y, int c) { return int(px[(static_cast<size_t>(y) * kSize + x) * 4 + c]); };
        int x0 = kSize, x1 = -1, y0 = kSize, y1 = -1;
        for (int y = 0; y < kSize; ++y)
            for (int x = 0; x < kSize; ++x)
                if (inside(x, y)) {
                    x0 = std::min(x0, x); x1 = std::max(x1, x);
                    y0 = std::min(y0, y); y1 = std::max(y1, y);
                }
        std::printf("  shape %d: x %d..%d, y %d..%d of %d\n", static_cast<int>(shape), x0, x1, y0, y1, kSize);
        CHECK(x0 >= 0 && x1 < kSize && y0 >= 0 && y1 < kSize);
        CHECK(!inside(0, 0) && !inside(kSize - 1, 0) && !inside(0, kSize - 1) && !inside(kSize - 1, kSize - 1));
        CHECK(std::max(x1 - x0, y1 - y0) > kSize * 6 / 10);   // it fills the picture
        CHECK(std::abs(x0 + x1 - (kSize - 1)) <= kSize / 6);
        CHECK(std::abs(y0 + y1 - (kSize - 1)) <= kSize / 6);
        CHECK(inside(kSize / 2, kSize / 2));
        if (shape == PreviewShape::Box) {
            for (int k = 0; k < kSize; ++k) CHECK(!inside(k, 0) && !inside(k, kSize - 1) && !inside(0, k) && !inside(kSize - 1, k));
            continue;
        }
        // u to the right, v down, a little either side of the middle (off the sphere's seam).
        const int m = kSize / 2, d = 6;
        CHECK(at(m, m + d, 1) > at(m, m - d, 1));
        if (shape == PreviewShape::Flat) {
            CHECK(at(m + 30, m, 0) > at(m - 30, m, 0) + 20);
            CHECK(std::abs(x0 + x1 - (kSize - 1)) <= 2 && std::abs(y0 + y1 - (kSize - 1)) <= 2);
        } else {
            int right = 0, left = 0;
            for (int x = m - 20; x < m + 20; ++x) (at(x + 1, m, 0) > at(x, m, 0) ? right : left) += at(x + 1, m, 0) != at(x, m, 0);
            CHECK(right > left);
            if (sphere.empty()) sphere = px;
            else CHECK(px == sphere);   // the same picture again after the other shapes
        }
    }
    // Around the shape is the colour the caller gives.
    CHECK(r::render_material_preview(mat, {}, kSize, px, PreviewShape::Sphere, {0.2f, 0.4f, 0.6f}));
    CHECK(std::abs(px[0] - 51) <= 1 && std::abs(px[1] - 102) <= 1 && std::abs(px[2] - 153) <= 1);
    r::shutdown();
    DestroyWindow(wnd);
}
