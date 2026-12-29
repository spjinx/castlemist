/// @file
/// @brief The Materials look's colour layers: a material with more than one colour texture
///        (ModelMaterialCPU::colorLayers) drawn in one pass, all its textures at once.
///
/// The sum is the material's own shader's (extract/color_layers.h): layer over layer, in the
/// textures' stored numbers, before they are turned into light.
///
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include "castlemist/extract/model_types.h"
#include "world_materials.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace castlemist::render {

inline constexpr size_t kMaxColorLayers = 4;     ///< the bottom one included
inline constexpr size_t kMaxLayerTextures = 8;   ///< besides the material's diffuse
inline constexpr UINT kLayerTextureSlot = 8;     ///< t8..t15
inline constexpr UINT kLayerCBSlot = 3;          ///< b3
inline constexpr UINT kLayerUvStream = 3;        ///< vertex buffer slot of UV sets 2 and 3

/// The layer shader's constants (register b3).
struct LayerCB {
    uint32_t count[4] = {};                       ///< layers, textures besides the diffuse
    uint32_t uvSet[kMaxLayerTextures] = {};       ///< of each texture, 0..3
    float uvScale[kMaxLayerTextures] = {};        ///< times its UV
    float base[4] = {1, 0, 0, 0};                 ///< times the diffuse's UV
    float a[kMaxColorLayers][4] = {};             ///< texture (0 = the diffuse), weight scale, facing, takes the placement's colour
    float b[kMaxColorLayers][4] = {};             ///< fall 0, fall 1, weight factors, products
    uint32_t weight[kMaxColorLayers][4] = {};     ///< texture | channel << 8 | LayerCurve << 16
    float times[kMaxColorLayers][4] = {};         ///< texture, fade, texture, fade
    float color[kMaxColorLayers][4] = {};         ///< the material's own colour of the layer
};
static_assert(sizeof(LayerCB) % 16 == 0);

/// @brief One material's layers as they are drawn. A placement with its own textures shares `cb`.
struct PropLayers {
    std::vector<uint32_t> files;   ///< the textures besides the diffuse, in the shader's order
    std::vector<uint32_t> own;     ///< the model's own, drawn when a swapped one failed
    LayerCB data;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cb;
};

/// @brief @p mat's layers of @p m, or null: it has none, or more than one pass holds.
std::shared_ptr<PropLayers> prop_layers(const ModelPreview& m, const ModelMaterialCPU& mat);
/// @brief A layer of some material of @p m samples UV set 2 or 3.
bool layers_need_more_uvs(const ModelPreview& m);
/// @brief The views of @p l's textures as stored numbers; false while one is not ready.
bool layer_views(const PropLayers& l, const TextureCache& textures, ID3D11ShaderResourceView* out[kMaxLayerTextures]);

/// @brief Makes @p l's constant buffer from its data. False: not made.
bool upload_layers(ID3D11Device* dev, PropLayers& l);

/// @brief @p source (kPropMat, prop_skinned_source or foliage_source) with the layers drawn over its
///        diffuse, which it then samples as stored numbers. Empty when @p source lost a line it needs.
std::string layered_source(std::string source);

} // namespace castlemist::render
