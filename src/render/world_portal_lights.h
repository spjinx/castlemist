/// @file
/// @brief The portal lights of a map (`lght` portalLights): panes in doorways and windows that make what is behind them
///        brighter seen from the dark side, and darker seen from the bright one.
///
/// How the game does it: docs/research/gw2-map-lighting.md, "Portal lights".
///
/// @warning Not a public header -- internal to `src/render/` (and its tests).

#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <vector>

#include "castlemist/native/gw2model.hpp"
#include "castlemist/render/world_view.h"

namespace castlemist::render {

using MapPortalLight = castlemist::model::Extractor::MapPortalLight;

/// @brief One corner of a pane's triangle.
struct PortalVtx {
    float pos[3], nrm[3];
    float fade[2];   ///< full this far from the camera, and with this much room behind the pane
    float side[2];   ///< seen from its front, from its back: half how many times as bright, at 0.5 nothing
};

/// @brief The panes of @p lights as triangles, between the night's numbers (@p day 0) and the day's (1). Damaged ones are
///        left out.
std::vector<PortalVtx> portal_panes(const std::vector<MapPortalLight>& lights, float day);

/// @brief What is @p behind the pane at @p p this far (view depth), times this: the shader's result without fog, for tests.
float portal_light_at(const PortalVtx& v, const float eye[3], const float ahead[3], float behind);

class WorldPortalLights {
public:
    void set(const std::vector<MapPortalLight>& lights);
    struct Frame {
        ID3D11Device* dev = nullptr;
        ID3D11DeviceContext* ctx = nullptr;
        const WorldCamera* cam = nullptr;
        int w = 1, h = 1;
        float day = 1;                                 ///< world_day_weight
        float fogStart = 0, fogEnd = 0;
        ID3D11RenderTargetView* target = nullptr;      ///< the picture so far
        ID3D11ShaderResourceView* depth = nullptr;
    };
    /// @brief Draws the panes over the picture. Leaves no render target bound when it drew. @return the draw calls.
    int draw(const Frame& f);
    int known() const { return static_cast<int>(lights_.size()); }

private:
    bool create(ID3D11Device* dev);
    std::vector<MapPortalLight> lights_;
    UINT count_ = 0;
    float day_ = -1;           ///< what vb_ is for

    ID3D11Device* made_ = nullptr;
    bool failed_ = false;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cb_, vb_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> il_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> twice_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> raster_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> noDepth_;
};

} // namespace castlemist::render
