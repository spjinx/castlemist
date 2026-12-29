/// @file
/// @brief The looks a map's placements give a model: one more material per (material,
///        textures, shader values) that some placement asks for.
///
/// A placement can replace a model's textures (prp2 `blitTextures`) and set shader values
/// of single meshes (prp2 `constants`); world/prop_swaps.h lists the distinct sets. The
/// world export adds each changed material to the model's own list, after the model's, so
/// it goes through the same maps, blend and key code: a changed diffuse gets its own
/// packed map, and equal looks of two models share one key. The manifest names them:
/// `models[].looks[]` (which material stands in for which) and `instances[].look`.
/// @ingroup exportgltf
#pragma once

#include "castlemist/extract/model_types.h"
#include "castlemist/world/prop_swaps.h"

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "nlohmann/json.hpp"

namespace castlemist::exportgltf {

/// @brief What one placement draws instead of the model's own materials.
struct ModelLook {
    std::map<uint32_t, uint32_t> materials;                  ///< material -> the one drawn instead
    std::vector<std::pair<std::string, uint32_t>> meshes;    ///< mesh node name -> its material (wins over @ref materials)
    bool empty() const { return materials.empty() && meshes.empty(); }
    bool operator==(const ModelLook&) const = default;
};

struct ModelLooks {
    std::vector<ModelLook> looks;            ///< distinct, first-seen order; none is empty
    std::map<uint32_t, uint32_t> ofSet;      ///< PropSwaps::sets index -> looks index; a set that changes nothing has none
    std::vector<int> lookOf;                 ///< per ModelPreview::materials: the model's own material it changes, -1 = the model's own
};

/// @brief Adds the materials that the swap sets @p sets (indices into @p swaps.sets, all of
///        this model) need to @p m, with their textures (fileId only) in m.textures.
///
/// Only what a drawn mesh shows counts: a swap no texture's name matches, a texture
/// @p hasTexture says cannot be read, and a value the material already has or its shader does
/// not read change nothing. @p stem is the glTF's, for the mesh node names. Added materials are
/// named "<material>_look<n>", n from 1 per model.
ModelLooks add_model_looks(ModelPreview& m, const castlemist::world::PropSwaps& swaps, const std::vector<uint32_t>& sets,
                           const std::string& stem, const std::function<bool(uint32_t)>& hasTexture);

/// @brief `models[].looks`: [{materials: [[from, to], ...], meshes: [{node, material}, ...]}].
nlohmann::json model_looks_json(const ModelLooks& l);

} // namespace castlemist::exportgltf
