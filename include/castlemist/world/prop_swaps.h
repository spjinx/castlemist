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

/// @brief One distinct set of changes some placements of a model carry: other textures,
///        other shader values (prp2 `constants`), or both.
struct PropSwap {
    uint32_t model = 0;   ///< index into WorldScene::models
    PropBlit blit{};
    std::vector<PropConstant> constants;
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
