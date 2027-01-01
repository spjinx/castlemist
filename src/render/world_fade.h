/// @file
/// @brief One picture over to the next: what stood on the map fades out while what stands there now fades in.
///
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include "castlemist/render/world_view.h"

#include <d3d11.h>
#include <wrl/client.h>

namespace castlemist::render {

/// @brief Keeps a copy of a finished picture and lays it over the next ones, thinner and thinner. A camera
///        that moves ends it: an old picture from another place would smear.
class WorldFade {
public:
    /// Copies @p picture, the view from @p cam, and begins at @p now. False: no copy, no fade.
    bool begin(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11RenderTargetView* picture, const WorldCamera& cam, double now);
    /// Lays the copy over @p target.
    void draw(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* target, int w, int h, const WorldCamera& cam, double now);
    bool on() const { return on_; }
    void stop() { on_ = false; }
    /// A new device: nothing made before is of use.
    void reset() { *this = WorldFade{}; }

    static constexpr double kSeconds = 0.5;   ///< as the game's props (gw2-engine-map-drawing.md, chapter 1)

private:
    bool create(ID3D11Device* dev);

    bool on_ = false, failed_ = false;
    double from_ = 0;
    WorldCamera cam_{};
    Microsoft::WRL::ComPtr<ID3D11Texture2D> tex_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> mix_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> noDepth_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> raster_;
};

} // namespace castlemist::render
