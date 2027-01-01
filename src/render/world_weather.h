/// @file
/// @brief A map's own particles in WorldView: rain, snow, ground mist, dust, glowbugs. The environment's particle fields.
///
/// A field is one tile of particles that the vertex shader wraps around the camera, so rain falls wherever it looks
/// (docs/research/gw2-particle-fields.md; the client's three vertex shaders are carried over). The map has a list of them
/// and each of its zones can have its own, which counts as much as the zone does where the camera is. Some belong under
/// the water (bubbles, algae), the others above it.
///
/// @warning Not a public header -- internal to `src/render/` (and its tests).

#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <cstdint>
#include <map>
#include <vector>

#include "castlemist/native/gw2model.hpp"
#include "castlemist/render/world_view.h"

#include "world_filter.h"

namespace castlemist::render {

class TextureCache;

using MapField = castlemist::model::Extractor::MapParticleField;

/// @brief Whether @p f can be drawn: by day, by night or under water, with particles and a texture, and of a kind the
///        reading covers.
bool weather_field_ok(const MapField& f);

/// @brief One particle of a field's tile.
struct FieldParticle {
    float pos[3], seed;                ///< 0 .. 1 in the tile; the dice for its speed and place in its cycle
    float opacity, sizeX, sizeY, angle, spin, frame;
};

/// @brief The tile of @p f (0x140ca47a0; the dice are ours). At most 20,000 particles.
std::vector<FieldParticle> field_tile(const MapField& f);

/// @brief A field's visibility (0x140ca5de0) at day weight @p day: above the water flag 0x2 shows it by day, 0x4 by night;
///        with the camera @p under_water only flag 0x8 does. It fades out within 10 units of height 0, but not with flag
///        0x10 (a layer at a fixed height).
float field_visibility(uint32_t flags, float day, float camera_z, bool under_water);

/// @brief The zone whose block lies over zone @p z at day weight @p day, or -1. A zone names a second block (bindTarget)
///        that the game lays over it while something is going on there: a storm, a battle. Nothing in the files says when,
///        so only those are known here that pictures of the game show to come with the night.
int laid_over(const castlemist::model::Extractor::MapSky& sky, const castlemist::model::Extractor::MapEnvZone& z, float day);

/// @brief One list of fields and the most any field of it shows at a place.
struct FieldShare {
    int zone = -1;     ///< index into MapSky::zones, -1: the map's own list
    float share = 0;
};
/// @brief The lists that count where the env blocks @p parts of @p sky do (env_parts): those of its zones there, and the
///        map's own for what the zones with a list leave (0x140c4fde0).
std::vector<FieldShare> field_shares(const castlemist::model::Extractor::MapSky& sky, const std::vector<EnvPart>& parts, float day);

class WorldWeather {
public:
    void reset();
    /// @brief Takes the lists of @p sky, which the frames' `parts` must be of.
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
        const castlemist::model::Extractor::MapSky* sky = nullptr;   ///< the one given to set, and the blocks of it that
        const std::vector<EnvPart>* parts = nullptr;                 ///< count at the camera
        float day = 1;   ///< the day weight: 1 by day, 0 at night, between them at dusk
        bool underWater = false;                     ///< the camera is
    };
    /// @brief Draws the fields over the frame. @return the draw calls.
    int draw(const Frame& f);

private:
    bool create(ID3D11Device* dev);
    struct Field {
        MapField f;
        int zone = -1;                               ///< whose list, as FieldShare::zone
        Microsoft::WRL::ComPtr<ID3D11Buffer> vb;     ///< made when it first shows
        uint32_t count = 0;
    };
    static bool fill(ID3D11Device* dev, Field& f);   ///< its tile, once
    std::vector<Field> fields_;
    std::map<int, std::vector<castlemist::model::Extractor::MapParticleFieldCutout>> cuts_;   ///< by list
    int shown_ = 0;
    ID3D11Device* made_ = nullptr;
    bool failed_ = false;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> il_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cb_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> add_, over_, darken_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> noDepth_;
};

}  // namespace castlemist::render
