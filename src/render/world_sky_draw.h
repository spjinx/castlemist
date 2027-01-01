/// @file
/// @brief Draws what world_sky_live.h works out: the moving cards and clouds
///        right after the sky's picture, and the lens flares after the scene.
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include "castlemist/render/world_sky_live.h"
#include "castlemist/render/world_view.h"

namespace castlemist::render {

class WorldSkyDraw {
public:
    /// @brief Takes the map's moving sky (null: none) and uploads its textures.
    void set(ID3D11Device* dev, ID3D11DeviceContext* ctx, std::shared_ptr<const WorldSkyLive> live);
    /// @brief Whether sky mode @p mode has layers of its own / changes with the clock; @p flareMode: the hour of the flares.
    bool live(int mode) const;
    bool runs(int mode, int flareMode, const SkyPlace* here) const;
    /// @brief What its textures take on the card.
    size_t bytes() const { return bytes_; }

    struct Frame {
        ID3D11Device* dev = nullptr;
        ID3D11DeviceContext* ctx = nullptr;
        ID3D11RasterizerState* raster = nullptr;
        ID3D11DepthStencilState* noDepth = nullptr;
        const WorldCamera* cam = nullptr;
        float aspect = 1;
        int mode = 0;       ///< the sky mode shown
        double clock = 0;
        float ground = 0;   ///< how high most of the land is (WorldSkyLive::layers)
        const SkyPlace* here = nullptr;   ///< the sky at the camera; null: the map's
    };
    /// @brief The cards and clouds over the picture just drawn. @return the draw calls.
    int draw_layers(const Frame& f);
    /// @brief The sun cards light rays start from (SkyLayer::marked), also those the sky's picture has in it already.
    std::vector<SkyLayer> marked(const Frame& f) const;
    /// @brief Writes 1 into the bound target where one of @p cards is bright (its colour times its alpha at least 0.6, as
    ///        the client asks) and @p depth has nothing before it. @return the draw calls.
    int draw_marks(const Frame& f, const std::vector<SkyLayer>& cards, ID3D11ShaderResourceView* depth);
    /// @brief Where @p card's middle is on the screen, 0..1 from the top left. False behind the camera.
    static bool on_screen(const Frame& f, const SkyLayer& card, float at[2]);
    /// @brief The lens flares over the finished scene; @p depth is its depth buffer, not bound as the
    ///        target's. A flare is as bright as the part of its light that nothing hides. @return the draw calls.
    int draw_flares(const Frame& f, ID3D11ShaderResourceView* depth);

private:
    bool create(ID3D11Device* dev);
    ID3D11ShaderResourceView* srv(uint32_t id) const;

    std::shared_ptr<const WorldSkyLive> live_;
    std::unordered_map<uint32_t, Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>> tex_;
    size_t bytes_ = 0;
    ID3D11Device* made_ = nullptr;
    bool failed_ = false;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_, flareVs_;
    std::array<Microsoft::WRL::ComPtr<ID3D11PixelShader>, static_cast<size_t>(SkyLayerKind::Count)> ps_;
    std::array<Microsoft::WRL::ComPtr<ID3D11PixelShader>, static_cast<size_t>(SkyLayerKind::Count)> markPs_;   ///< made when one is needed
    Microsoft::WRL::ComPtr<ID3D11PixelShader> flarePs_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cb_, flareCb_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> wrap_, clamp_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> over_, add_;
};

} // namespace castlemist::render
