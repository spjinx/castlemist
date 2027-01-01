/// @file
/// @brief The textures a model draws with in all the 3D looks, for a view that is handed its textures
///        apart: the skill preview and the walker's body in the Map window.
///
/// @warning Not a public header -- internal to `src/ui/`.
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "castlemist/extract/model_types.h"

namespace castlemist::ui {

using ModelTextures = std::vector<std::shared_ptr<const CappedTexture>>;

/// Numbers for textures made here, past every file: a skill preview's from here on, a map's bodies' from the second,
/// its creatures' on paths from the third.
inline constexpr uint32_t kOwnTexture = 0xE0000000, kOwnBodyTexture = 0xE8000000, kOwnPathTexture = 0xEC000000;

/// Every texture a model draws with, in all the looks.
std::vector<uint32_t> model_texture_files(const ModelPreview& m);
/// The pictures a model brings itself (a character's painted skin), as textures with numbers from @p next on, at most
/// @p most wide. The model's own are let go.
ModelTextures own_model_textures(ModelPreview& m, uint32_t& next, int most);

}   // namespace castlemist::ui
