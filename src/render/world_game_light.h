/// @file
/// @brief The game shaders' light buffer as the game fills it: with the shadow in corners, the lift of dark places, the
///        shine from each surface's gloss and the shadows where things touch (docs/research/gw2-engine-last-picture.md).
///
/// It stands where light_prepass's second half and WorldShadows::darken_light_buffer stand without these steps, and gives
/// the same light when all of them are off.
///
/// @warning Not a public header -- internal to `src/render/` (and its tests).

#pragma once

#include <cstdint>
#include <vector>

#include "castlemist/render/world_view.h"

#include "detail/game_uniforms.h"
#include "detail/shader_compile.h"
#include "world_picture_numbers.h"
#include "world_screen_pass.h"

namespace castlemist::render {

class WorldLiveShadows;

class WorldGameLight {
public:
    static std::vector<ShaderText> shader_texts();
    /// Gives up every Direct3D object (a new device).
    void reset() { *this = WorldGameLight{}; }

    struct Frame {
        ID3D11Device* dev = nullptr;
        ID3D11DeviceContext* ctx = nullptr;
        const WorldCamera* cam = nullptr;
        int w = 1, h = 1;
        ID3D11RenderTargetView* target = nullptr;       ///< the light buffer
        ID3D11ShaderResourceView* normals = nullptr;    ///< world normals, with kStepShine the gloss (of 128) in the alpha
        ID3D11ShaderResourceView* depth = nullptr;
        const GameVals* vals = nullptr;                 ///< the hour's light
        float encode = 1;                               ///< WorldGamePass::light_encode
        uint32_t steps = 0;                             ///< PictureStep bits
        const WorldLiveShadows* live = nullptr;         ///< the sun's live shadows, when they are bound
        CornerNumbers corners;
    };
    /// Whether the device can do it at that size; what it needs is made here.
    bool ready(ID3D11Device* dev, int w, int h);
    /// Fills the light buffer. The map's baked shadow must be bound (WorldShadows::begin); its sampler is set again.
    /// @return the draw calls; leaves no target bound.
    int draw(const Frame& f);
    /// What the last draw() left of the light in corners (x; y: distance over the far plane), at half size. Null without.
    ID3D11ShaderResourceView* corners() const { return drawn_ ? half_[0].srv.Get() : nullptr; }

private:
    ID3D11Device* made_ = nullptr;
    bool failed_ = false, drawn_ = false;
    DXGI_FORMAT cornerFormat_ = DXGI_FORMAT_R32G32_FLOAT;
    ScreenPass pass_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> psCorners_, psBlur_, psLight_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> shadow_;
    ScreenTarget half_[2];
};

} // namespace castlemist::render
