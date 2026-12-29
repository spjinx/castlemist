/// @file
/// @brief A placement's own textures: the distinct texture swap sets of a map's props
///        (prp2 `blitTextures`) and what each swaps on a model's materials.
///
/// A material texture with a `blitId` (ModelMaterialCPU::blitSlots) can be replaced per
/// placement: slot k of `blitTextures` replaces the texture whose blitId is
/// kPropBlitSlots[k]. Many maps reuse one rock in every terrain style this way.
/// @ingroup world
#pragma once

#include "castlemist/world/world_scene.h"

#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace castlemist::world {

/// @brief The blitId names in slot order: Gw2-64.exe's token table (file offset 0x2599fb0,
///        2026-11-11 build) lists these seven, `blitTextures` has seven entries.
inline constexpr const char* kPropBlitSlots[7] = {"propmata", "propmatb", "propmatc", "propmatd",
                                                  "proplod",  "propmate", "propmatf"};

/// @brief One placement's `blitTextures` (0 = keep the model's own).
using PropBlit = std::array<uint32_t, 8>;

/// @brief A material's swappable textures: (its own fileId, blitId name), as ModelMaterialCPU::blitSlots.
using BlitSlots = std::vector<std::pair<uint32_t, std::string>>;

/// @brief The file that stands in for @p fileId on a material with @p slots under @p blit;
///        @p fileId itself when no slot of it is swapped.
uint32_t swapped_texture(const BlitSlots& slots, uint32_t fileId, const PropBlit& blit);

/// @brief @p blit with every entry that changes nothing on @p slots set to 0 (no texture has
///        that name, or it names the texture the material already has). Pass the slots of
///        all of a model's materials, joined.
PropBlit effective_blit(const BlitSlots& slots, const PropBlit& blit);

/// @brief A placement's `color`, or 0 x 4 when it says nothing: the neutral 0x80 x 4, or 0 x 4
///        (not set).
std::array<uint8_t, 4> placed_color(const uint8_t stored[4]);

/// @brief The shaders' ModelColor (r, g, b, a; 0.5 is neutral, they double it) for a stored colour.
///        Byte order B, G, R, A is LIKELY (docs/research/gw2-map-overrides.md).
std::array<float, 4> model_color(const std::array<uint8_t, 4>& stored);

/// @brief One distinct set of changes some placements of a model carry: other textures,
///        other shader values (prp2 `constants`), a colour, parts its clip hides.
struct PropSwap {
    uint32_t model = 0;   ///< index into WorldScene::models
    PropBlit blit{};
    std::vector<PropConstant> constants;
    std::array<uint8_t, 4> color{};   ///< placed_color(): 0 x 4 = neutral
    uint64_t clip = 0;                ///< PropInstance::animSequence, for the parts it hides
    std::vector<int> hidden;          ///< the parts it hides (ModelMeshCPU::sourceIndex, ascending), known once the model is in
    auto operator<=>(const PropSwap&) const = default;
};

/// @brief The distinct (model, set) pairs of a scene's props.
struct PropSwaps {
    std::vector<PropSwap> sets;                  ///< first-seen order
    std::vector<int32_t> ofProp;                 ///< per WorldScene::props: index into sets, -1 = as the model is
    std::vector<std::vector<uint32_t>> ofModel;  ///< per WorldScene::models: its sets
};
PropSwaps prop_swaps(const WorldScene& s);

} // namespace castlemist::world
