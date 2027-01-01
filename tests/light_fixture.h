/// @file
/// @brief A software device, and a wall in front of the camera as the light passes see it: normals, depth and a target
///        to draw to. For the tests of the map's lights.

#pragma once

#include "test_framework.h"

#include "world_camera.h"

#include <d3d11.h>
#include <vector>
#include <wrl/client.h>

namespace light_fixture {

using Microsoft::WRL::ComPtr;

struct Device {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
};
inline Device warp() {
    Device d;
    D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &d.dev, nullptr, &d.ctx);
    if (!d.dev) SKIP_NO_DEVICE("no WARP device");
    return d;
}

constexpr int kW = 64, kH = 32;

/// Where pixel (@p x, @p y) of a wall @p depth ahead of @p cam and facing it is.
inline void wall_at(const castlemist::render::WorldCamera& cam, float depth, int x, int y, float p[3]) {
    float o[3], way[3];
    castlemist::render::world_camera_ray(cam, kW, kH, x, y, o, way);
    const float t = depth / (way[0] * cam.fwd[0] + way[1] * cam.fwd[1] + way[2] * cam.fwd[2]);
    for (int k = 0; k < 3; ++k) p[k] = o[k] + way[k] * t;
}

/// The wall fills the picture. @p gloss: what the normals' alpha holds. The target has rgba floats and starts at @p first.
struct Wall {
    const Device& d;
    ComPtr<ID3D11ShaderResourceView> normals, depth;
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11RenderTargetView> target;
    float planes[6][4];

    Wall(const Device& device, const castlemist::render::WorldCamera& cam, float away, float gloss, const float first[4]) : d(device) {
        const auto texture = [&](DXGI_FORMAT f, UINT bind, const void* px, UINT pitch) {
            D3D11_TEXTURE2D_DESC td{};
            td.Width = kW; td.Height = kH; td.MipLevels = td.ArraySize = 1;
            td.Format = f; td.SampleDesc.Count = 1; td.BindFlags = bind;
            const D3D11_SUBRESOURCE_DATA sd{px, pitch, 0};
            ComPtr<ID3D11Texture2D> t;
            CHECK(SUCCEEDED(d.dev->CreateTexture2D(&td, px ? &sd : nullptr, &t)));
            return t;
        };
        const float n = castlemist::render::world_camera_near(cam.farDist), z = cam.farDist / (cam.farDist - n) * (1 - n / away);
        std::vector<float> ns, zs(kW * kH, z);
        for (int i = 0; i < kW * kH; ++i) {
            for (int k = 0; k < 3; ++k) ns.push_back(-cam.fwd[k] * 0.5f + 0.5f);
            ns.push_back(gloss);
        }
        const auto nt = texture(DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, ns.data(), kW * 16);
        const auto zt = texture(DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE, zs.data(), kW * 4);
        tex = texture(DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET, nullptr, 0);
        CHECK(SUCCEEDED(d.dev->CreateShaderResourceView(nt.Get(), nullptr, &normals)));
        CHECK(SUCCEEDED(d.dev->CreateShaderResourceView(zt.Get(), nullptr, &depth)));
        CHECK(SUCCEEDED(d.dev->CreateRenderTargetView(tex.Get(), nullptr, &target)));
        d.ctx->ClearRenderTargetView(target.Get(), first);
        view();
        castlemist::render::frustum_planes(castlemist::render::world_camera_viewproj(cam, static_cast<float>(kW) / kH), planes);
    }
    void view() const {
        const D3D11_VIEWPORT vp{0, 0, kW, kH, 0, 1};
        d.ctx->RSSetViewports(1, &vp);
    }
    std::vector<float> pixels() const {
        D3D11_TEXTURE2D_DESC td{};
        tex->GetDesc(&td);
        td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> read;
        CHECK(SUCCEEDED(d.dev->CreateTexture2D(&td, nullptr, &read)));
        d.ctx->CopyResource(read.Get(), tex.Get());
        D3D11_MAPPED_SUBRESOURCE ms;
        CHECK(SUCCEEDED(d.ctx->Map(read.Get(), 0, D3D11_MAP_READ, 0, &ms)));
        std::vector<float> out;
        for (int y = 0; y < kH; ++y) {
            const float* row = reinterpret_cast<const float*>(static_cast<const char*>(ms.pData) + static_cast<size_t>(y) * ms.RowPitch);
            out.insert(out.end(), row, row + kW * 4);
        }
        d.ctx->Unmap(read.Get(), 0);
        return out;
    }
};

inline const float* pixel(const std::vector<float>& px, int x, int y) { return &px[static_cast<size_t>(y * kW + x) * 4]; }

} // namespace light_fixture
