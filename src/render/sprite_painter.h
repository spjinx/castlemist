/// @file
/// @brief Draws camera-facing sprites (detail/particle_sprites.h) with the textures and blends of a model's
///        materials, over a picture that has its depth: the particles of the map's props and of a skill.
///
/// @warning Not a public header -- internal to `src/render/`.

#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

#include "detail/math.h"
#include "detail/particle_sprites.h"

namespace castlemist::render {

class TextureCache;

/// @brief How a cloud's material draws.
struct FxMaterial {
    uint32_t texture = 0;              ///< fileId, 0: the soft disc
    SpriteInk ink;                     ///< build_sprites
    bool straight = false;             ///< its blend multiplies by the alpha itself
    bool hasRenderState = false;
    uint64_t renderState = 0;
    float soft = 0;                    ///< over how many units it fades out before what is behind it; 0: not
};

/// @brief Vertices of one material, null for the plain disc.
struct FxSpan {
    const FxMaterial* material = nullptr;
    uint32_t start = 0, count = 0;
    SpriteRule rule;                   ///< SpriteSpan::rule
};

class SpritePainter {
public:
    /// Forgets the device's objects.
    void reset() { made_ = nullptr; }
    /// The shaders and states on @p dev, made at the first call. False when it refuses one.
    bool ready(ID3D11Device* dev);

    struct Target {
        ID3D11Device* dev = nullptr;
        ID3D11DeviceContext* ctx = nullptr;
        const TextureCache* textures = nullptr;
        ID3D11SamplerState* sampler = nullptr;      ///< null: smooth and tiling
        ID3D11DepthStencilState* depth = nullptr;   ///< tested, not written
        ID3D11RasterizerState* raster = nullptr;
        Mat4 viewProj = identity();
        /// The depth buffer to read, the size of the picture: the sprites fade out before what is behind them. It must not be
        /// bound as such then, and it takes the place of the test. Null: a hard edge, by `depth`.
        ID3D11ShaderResourceView* behind = nullptr;
        float nearZ = 0, farZ = 0;                  ///< its planes
    };
    /// @brief Draws @p spans of @p vtx in their order, after ready(). @return the draw calls.
    int draw(const Target& f, const std::vector<PartVtx>& vtx, const std::vector<FxSpan>& spans);

private:
    ID3D11BlendState* blend_of(ID3D11Device* dev, const FxMaterial* m);

    ID3D11Device* made_ = nullptr;     ///< the device they are of
    bool failed_ = false;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_, psStraight_, psSoft_, psSoftStraight_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> il_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cb_, vb_;
    size_t vbCap_ = 0;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> wrap_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> add_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> disc_;
    std::map<uint64_t, Microsoft::WRL::ComPtr<ID3D11BlendState>> blends_;   ///< by render state
};

} // namespace castlemist::render
