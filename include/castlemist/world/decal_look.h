/// @file
/// @brief What a map decal (`dcal`) looks like: which of its textures is the colour, what makes it
///        see-through, and how it blends, read from its material's own pixel shader.
///
/// The material (AMAT) lists its textures by position and its shader says what each one does
/// (extract/shader_recipe.h), so nothing here is a table of file ids. A material whose shader this
/// cannot turn into "a colour and an opacity" gets `ok = false` and a reason; it is left out, not guessed.
/// Rules and counts: docs/research/gw2-map-decals.md.
/// @ingroup world
#pragma once

#include "castlemist/native/gw2model.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace castlemist {
namespace extract { struct ShaderRecipe; }
}
struct Gw2Dat;

namespace castlemist::world {

using MapDecal = castlemist::model::Extractor::MapDecals::Decal;

/// @brief How a decal goes over what is under it.
enum class DecalBlend : uint8_t {
    Alpha,      ///< SrcAlpha / InvSrcAlpha
    Additive,   ///< SrcAlpha / One
    Cut,        ///< not blended: solid, with holes where the opacity is under a half
    Relief,     ///< a normal map as light and shade, DstColor / SrcColor (AMAT 157432)
};

/// @brief What the colour texture's alpha adds to the opacity.
enum class DecalAlpha : uint8_t {
    None,    ///< nothing: the mask alone
    Raw,     ///< a
    Twice,   ///< saturate(2 a): half is already solid, the upper half is shine
    Step,    ///< saturate(3 (step - 1 + saturate(2 a))) smoothed (uniform `stepfad`, AMAT 189893)
};

/// @brief How a decal moves its picture (flag 0x2 and the anim* numbers), all the time and in the same way for ever.
struct DecalMotion {
    bool colour = false, mask = false;           ///< which of its two pictures the material moves
    float slide[2] = {0, 0};                     ///< pictures a second
    float sizeU[2] = {1, 1}, sizeV[2] = {1, 1};  ///< it breathes about the second number, by how far the first is from it
    float sizeSpeed[2] = {0, 0};
    float turn = 0;                              ///< radians a second, about the picture's middle
    bool any() const { return colour || mask; }
    bool operator==(const DecalMotion&) const = default;
    /// @brief After @p seconds: u' = m[0] u + m[1] v + m[2], v' = m[3] u + m[4] v + m[5].
    void at(double seconds, float m[6]) const;
};

/// @brief One decal's look. Opacity = (alpha rule on the colour's alpha) x (mask's red) x fade.
struct DecalLook {
    bool ok = false;
    std::string why;                 ///< why not ok
    uint32_t colour = 0, mask = 0;   ///< texture fileIds; mask 0 = none
    uint8_t colourUv = 0, maskUv = 0;   ///< 0, 1 = the decal's UV0 / UV1; 2 = across the decal once
    DecalAlpha alpha = DecalAlpha::None;
    DecalBlend blend = DecalBlend::Alpha;
    bool lit = true;                 ///< false: the shader shows the colour as it is
    float tint[3] = {1, 1, 1};       ///< times the stored (sRGB) colour; the game doubles it, so up to 2
    float fade = 1, step = 1;
    DecalMotion motion;
    uint8_t sortOrder = 0;           ///< the AMAT header's `sortOrder`: lower is drawn first
};

/// @brief A decal that prints on a placed prop: indices into the scene's models, props and decals.
struct DecalOnProp { uint32_t model = 0, prop = 0, decal = 0; };

/// @brief The look of @p d from its material's recipe (the blended effect when there is one).
DecalLook decal_look(const MapDecal& d, const castlemist::extract::ShaderRecipe& recipe, uint64_t renderState,
                     uint8_t sortOrder);

/// @brief One look per decal, reading each material once. A dat I/O failure throws DatIoError.
std::vector<DecalLook> read_decal_looks(Gw2Dat& dat, const nlohmann::json& tpl, const std::vector<MapDecal>& decals);

} // namespace castlemist::world
