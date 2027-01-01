/// @file
/// @brief A picture on the ground under the model on show: a capture point's ring.

#include "detail/state.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>

namespace castlemist::render {

void set_ground_picture(int side, std::vector<uint8_t> rgba) {
    g_ground_picture = {};
    if (!g_has_model || side <= 0 || rgba.size() != size_t(side) * size_t(side) * 4) return;
    g_ground_picture.srv = make_srv(rgba, side, side);
    g_ground_picture.side = side;
    g_ground_picture.rgba = std::move(rgba);
}

bool has_ground_picture() { return g_ground_picture.srv != nullptr; }

void draw_ground_picture(const Mat4& mvp) {
    if (!g_ground_picture.srv || !g_partVs || !g_partPsStraight || !g_partCb || !g_rtv) return;
    // The files have no size for it: it fills the ball the camera looks at, where the ground cuts it.
    const float half = std::sqrt(std::max(g_radius * g_radius - g_center.z * g_center.z, 0.36f * g_radius * g_radius));
    const auto corner = [&](float x, float y) {   // up is -Z; a model looks along -Y, its left at +X
        return PartVtx{x * half, y * half, 0, 0.5f + 0.5f * x, 0.5f - 0.5f * y, 0, 0, 1, 1, 1, 1};
    };
    const PartVtx v[] = {corner(-1, -1), corner(1, -1), corner(1, 1), corner(-1, -1), corner(1, 1), corner(-1, 1)};
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = sizeof v;
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA from{v, 0, 0};
    ComPtr<ID3D11Buffer> vb;
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(g_dev->CreateBuffer(&bd, &from, &vb)) || FAILED(g_ctx->Map(g_partCb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return;
    std::memset(ms.pData, 0, 80);   // no soft edge
    std::memcpy(ms.pData, mvp.m, 64);
    g_ctx->Unmap(g_partCb.Get(), 0);

    const float bf[4] = {};
    const UINT stride = sizeof(PartVtx), off = 0;
    const D3D11_VIEWPORT vp{0, 0, float(g_w), float(g_h), 0, 1};
    g_ctx->OMSetRenderTargets(1, g_rtv.GetAddressOf(), g_dsv.Get());
    g_ctx->RSSetViewports(1, &vp);
    g_ctx->OMSetBlendState(g_blendAlpha.Get(), bf, 0xffffffff);
    g_ctx->OMSetDepthStencilState(g_dssNoWrite.Get(), 0);
    g_ctx->RSSetState(g_rsSolid.Get());
    g_ctx->IASetInputLayout(g_partIl.Get());
    g_ctx->IASetVertexBuffers(0, 1, vb.GetAddressOf(), &stride, &off);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_ctx->VSSetShader(g_partVs.Get(), nullptr, 0);
    g_ctx->PSSetShader(g_partPsStraight.Get(), nullptr, 0);
    g_ctx->VSSetConstantBuffers(0, 1, g_partCb.GetAddressOf());
    g_ctx->PSSetConstantBuffers(0, 1, g_partCb.GetAddressOf());
    g_ctx->PSSetShaderResources(0, 1, g_ground_picture.srv.GetAddressOf());
    g_ctx->PSSetSamplers(0, 1, g_samp.GetAddressOf());
    g_ctx->Draw(static_cast<UINT>(std::size(v)), 0);
    g_ctx->OMSetDepthStencilState(g_dss.Get(), 0);
    g_ctx->OMSetBlendState(g_blendOpaque.Get(), bf, 0xffffffff);
}

} // namespace castlemist::render
