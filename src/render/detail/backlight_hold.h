/// @file
/// @brief Which skin materials need their back light held down in the model views.
///
/// The game's skin shaders scale what they take from the reflection cube, and the back light, by
/// the material constant `blint` and by the green of a mask: the material's last texture, in
/// slot 3 or 4. The model views have no reflection cube, only a grey stand-in. When the mask is
/// a tiny solid white image it masks nothing, and a `blint` of 10 (17797) turned the whole
/// model white. Those materials get at most kHeldBlint. This is this program's choice for its
/// stand-in, not the client's rule; exports keep the stored value.
/// After upstream castlemist 2551388 (Ridwan Hidayatullah, MIT).
///
/// @warning Not a public header -- internal to `src/render/`.

#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

namespace castlemist::render {

inline constexpr float kHeldBlint = 1.0f;

/// True for an RGBA8 image of at most 4x4 pixels, all of them opaque white.
inline bool solid_white_mask(const std::vector<uint8_t>& rgba, int width, int height) {
    return width > 0 && height > 0 && width <= 4 && height <= 4 && rgba.size() >= size_t(width) * height * 4 &&
           std::all_of(rgba.begin(), rgba.end(), [](uint8_t v) { return v == 255; });
}

/// True for the pixel slots the skin shaders read that mask from.
inline bool backlight_mask_slot(int slot) { return slot == 3 || slot == 4; }

} // namespace castlemist::render
