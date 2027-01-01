/// @file
/// @brief The numbers of the game's last picture steps in the Map window: the shadow in corners, the lift of dark places
///        and the light adjustment, mixed from the map's env blocks (docs/research/gw2-engine-last-picture.md). No Direct3D.
///
/// @warning Not a public header -- internal to `src/render/` (and its tests).

#pragma once

#include <vector>

#include "castlemist/native/gw2model.hpp"
#include "castlemist/render/world_prep.h"

#include "world_filter.h"

namespace castlemist::render {

/// @brief How strongly corners darken and dark places are lifted (`ssaoAmount` and its three companions).
struct CornerNumbers {
    float amount = 3;        ///< how much a hidden place loses of the light from all around, 0 to 5
    float brighten = 0.2f;   ///< how far that light goes towards its square root, 0 to 1
    float contrast = 1;      ///< 0.5 to 1.5
    float sunScale = 0.5f;   ///< how much of the loss the sun takes too, 0 to 1
};
/// @brief The corner numbers of @p sky where the blocks @p parts count. A block that stores none has the game's own.
CornerNumbers mix_corners(const castlemist::model::Extractor::MapSky& sky, const std::vector<EnvPart>& parts, float day, bool underWater);

using EyeNumbers = castlemist::model::Extractor::MapEnvEye;
/// @brief The light adjustment's numbers of @p sky where the blocks @p parts count.
EyeNumbers mix_eye(const castlemist::model::Extractor::MapSky& sky, const std::vector<EnvPart>& parts);

/// @brief The brightness the eye is used to, @p dt seconds after it was used to @p memory and with a picture of brightness
///        @p seen. Below 0 (nothing yet) and after 10 seconds without a picture it is @p seen at once.
float eye_after(float memory, float seen, const EyeNumbers& n, double dt);
/// @brief How much the picture is treated as dark, as it is, and as bright.
struct EyeShares {
    float dark = 0, plain = 1, bright = 0;
};
EyeShares eye_shares(float memory, const EyeNumbers& n);
/// @brief What becomes of brightness @p y (linear, 0 to 1) with those shares.
float eye_brightness(float y, const EyeShares& s, const EyeNumbers& n);

/// @brief The steps a choice has, less those @p off names (PictureStep bits).
uint32_t picture_steps(PictureLook look, uint32_t off);

} // namespace castlemist::render
