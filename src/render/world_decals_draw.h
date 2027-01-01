/// @file
/// @brief WorldView's decal pass: the parts grouped by material into one buffer each, culled by part.
///
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include "castlemist/render/world_decals.h"

#include "detail/shader_compile.h"
#include "world_materials.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace castlemist::render {

class WorldDecals {
public:
    /// The shaders and states; false when one cannot be made (no decals then, nothing else suffers).
    bool create(ID3D11Device* dev);
    /// The shaders create() takes, for compile_ahead().
    static std::vector<ShaderText> shader_texts();
    /// Drops the last map and takes @p s's terrain parts.
    void set_world(const castlemist::world::WorldScene& s, const std::vector<DecalPart>& ground);
    void add(const std::vector<DecalPart>& parts);

    struct Frame {
        ID3D11Buffer* worldCb;            ///< WorldCB (b0)
        ID3D11SamplerState* wrap;
        ID3D11RasterizerState* restoreRs;
        ID3D11DepthStencilState* restoreDss;
        const TextureCache* textures;
        const float (*planes)[4];         ///< frustum_planes, 6
        const float* camPos;
        float farD;
        bool terrain, props;              ///< which layers are shown
        double clock = 0;                 ///< the map's own time, for pictures that move
        const std::vector<uint8_t>* there = nullptr;   ///< per prop of the scene: 0 = it is not on the map now; empty: all are
    };
    /// Draws the parts in view whose textures are ready: tested against the depth, not written, over the
    /// opaque scene. Leaves the blend, depth and raster state as it found them. Returns the draw calls.
    int draw(ID3D11Device* dev, ID3D11DeviceContext* ctx, const Frame& f, size_t& tris);

    /// The colour and mask textures of each group with a part within @p reach of @p from, and how near it is.
    struct Near { float at = 0; uint32_t colour = 0, mask = 0; };
    std::vector<Near> near_textures(const float from[3], float reach) const;

    int parts_drawn() const { return drawn_; }     ///< last draw()
    bool moving() const { return moving_; }        ///< last draw(): one of them moves its picture
    int parts() const { return parts_; }

private:
    struct Range { uint32_t first = 0, count = 0; float centre[3] = {}, radius = 0; bool terrain = false; uint32_t prop = UINT32_MAX; };
    /// One material: the decals that share textures and rules, in draw order.
    struct Group {
        uint8_t sortOrder = 0;
        uint32_t material = 0, colour = 0, mask = 0;
        castlemist::world::DecalBlend blend{};
        castlemist::world::DecalAlpha alpha{};
        castlemist::world::DecalMotion motion;
        bool lit = true, dirty = false;
        std::vector<DecalVtx> verts;
        std::vector<uint32_t> idx;
        std::vector<Range> ranges;
        Microsoft::WRL::ComPtr<ID3D11Buffer> vb, ib;
    };
    struct Key { uint32_t material = 0; castlemist::world::DecalLook look; };

    std::vector<Key> looks_;      ///< per scene decal
    std::vector<Group> groups_;   ///< by sort order, then the order they came in
    int drawn_ = 0, parts_ = 0;
    bool moving_ = false;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> il_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cb_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> rs_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> dss_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> blend_[4];   ///< by DecalBlend; null = solid
};

} // namespace castlemist::render
