/// @file
/// @brief One colour laid over the finished picture: how a flight fades from and to white or black.
///
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <array>

namespace castlemist::render {

class WorldCurtain {
public:
    /// Red, green, blue and how much of it (0: none), 0..1. True: it changed.
    bool set(const std::array<float, 4>& color);
    /// Lays it over @p target.
    void draw(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11RenderTargetView* target, int w, int h);
    /// A new device: nothing made before is of use. The colour stays.
    void reset();

private:
    bool create(ID3D11Device* dev);

    std::array<float, 4> color_{};
    bool failed_ = false;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cb_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> mix_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> noDepth_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> raster_;
};

} // namespace castlemist::render
