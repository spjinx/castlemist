/// @file
/// @brief A map's rain and snow in WorldView: the environment's particle fields that are named so.
///
/// A field is one tile of particles that the vertex shader wraps around the camera, so rain falls wherever it looks
/// (docs/research/gw2-particle-fields.md; the client's three vertex shaders are carried over). Only fields whose name says
/// rain, snow, hail, sleet or blizzard are shown: the others are bubbles, dust, glowbugs and fogs of single places.
///
/// @warning Not a public header -- internal to `src/render/` (and its tests).

#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>
#include <vector>

#include "castlemist/native/gw2model.hpp"
#include "castlemist/render/world_view.h"

namespace castlemist::render {

class TextureCache;

using MapField = castlemist::model::Extractor::MapParticleField;

/// @brief Whether field name @p name says rain or snow ("Rainbow" and "Drain" do not).
bool is_weather_name(const std::string& name);

/// @brief Whether @p f is drawn: named so, with particles and a texture, and of a kind the reading covers.
bool weather_field_ok(const MapField& f);

/// @brief One particle of a field's tile.
struct FieldParticle {
    float pos[3], seed;                ///< 0 .. 1 in the tile; the dice for its speed and place in its cycle
    float opacity, sizeX, sizeY, angle, spin, frame;
};

/// @brief The tile of @p f (0x140ca47a0; the dice are ours). At most 20,000 particles.
std::vector<FieldParticle> field_tile(const MapField& f);

/// @brief A field's visibility with the camera above the water (0x140ca5de0): flag 0x2 shows it by day, 0x4 by
///        night, neither: only under water, so never here. It fades out within 10 units of height 0.
float field_visibility(uint32_t flags, bool night, float camera_z);

class WorldWeather {
public:
    void reset();
    void set(const castlemist::model::Extractor::MapSky& sky);
    int known() const { return static_cast<int>(fields_.size()); }
    int shown() const { return shown_; }

    struct Frame {
        ID3D11Device* dev = nullptr;
        ID3D11DeviceContext* ctx = nullptr;
        const TextureCache* textures = nullptr;
        ID3D11SamplerState* sampler = nullptr;
        ID3D11RasterizerState* raster = nullptr;
        ID3D11ShaderResourceView* depth = nullptr;   ///< the scene's; not bound as the target's while drawing
        const WorldCamera* cam = nullptr;
        const float* viewProj = nullptr;             ///< 16, row-vector
        float nearDist = 1, farDist = 1;
        double clock = 0;
        bool night = false;
    };
    /// @brief Draws the fields over the frame. @return the draw calls.
    int draw(const Frame& f);

private:
    bool create(ID3D11Device* dev);
    struct Field {
        MapField f;
        Microsoft::WRL::ComPtr<ID3D11Buffer> vb;
        uint32_t count = 0;
    };
    std::vector<Field> fields_;
    std::vector<castlemist::model::Extractor::MapParticleFieldCutout> cuts_;
    int shown_ = 0;
    ID3D11Device* made_ = nullptr;
    bool failed_ = false;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> il_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cb_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> add_, over_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> noDepth_;
};

}  // namespace castlemist::render
