#ifndef CASTLEMIST_RIPPER_DYE_H
#define CASTLEMIST_RIPPER_DYE_H

// GW2 dye color math and texture baking. dye_matrix() is the game's 4x4 color
// shift (brightness/contrast, then a hue/saturation/lightness rotation),
// applied to colors in BGR order; it reproduces /v2/colors' precomputed `rgb`
// from `base_rgb` exactly. See docs/research/gw2-armor-skins-and-dyes.md
// section 4.

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "castlemist/character/manifest.h"

namespace castlemist::ripper {

using ColorMatrix = std::array<std::array<double, 4>, 4>;

ColorMatrix dye_matrix(const character::DyeShift& shift);

/// Applies the matrix to one RGB color (truncated, clamped to 0..255).
std::array<uint8_t, 3> apply_dye(const ColorMatrix& m, std::array<uint8_t, 3> rgb);

/// Bakes up to four dye channels into an RGBA8 image in place: for each texel
/// and channel i with both a mask and a dye, `out = lerp(out, M_i(base), w)`
/// where `w` is the mask texel's luminance (masks decode to gray RGB) and
/// `base` is the undyed texel. `out` starts as `rest(base)` when a `rest`
/// matrix is given (what no mask covers: a character's skin colour), else as
/// `base`. Alpha is left untouched. Masks must be w*h RGBA8. @p cut, over all of it: what keeps `base`.
void bake_dyes(std::vector<uint8_t>& rgba, int w, int h, const std::array<const std::vector<uint8_t>*, 4>& masks,
               const std::array<std::optional<ColorMatrix>, 4>& dyes,
               const std::optional<ColorMatrix>& rest = std::nullopt, const std::vector<uint8_t>* cut = nullptr);

/// What a worn piece paints on skin that stays in view: its texture as authored through the cut mask, then its dyes
/// through theirs. Its alpha is how much of the skin each texel covers. Sizes as bake_dyes().
std::vector<uint8_t> paint_on_skin(const std::vector<uint8_t>& rgba, const std::array<const std::vector<uint8_t>*, 4>& masks,
                                   const std::array<std::optional<ColorMatrix>, 4>& dyes, const std::vector<uint8_t>* cut);

} // namespace castlemist::ripper

#endif // CASTLEMIST_RIPPER_DYE_H
