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
#include <cstring>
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

} // namespace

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
