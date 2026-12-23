/// @file
/// @brief The game's dyes in the order the dye grids show them: the viewer's Dyes window
///        (dye_dialog.cpp) and the Armor sets window (shell_armor.cpp).

#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

#include "castlemist/format/content_map.h"
#include "castlemist/ripper/armor_preview.h"

namespace castlemist::ui {

/// Greys first (dark to light), then by hue in 15-degree bands, dark to light
/// within a band: neighbours in the grid look alike. Points into @p p.
inline std::vector<const cmap::PaletteColor*> dyes_by_colour(const cmap::Palette& p) {
    struct Key { int band; float light; const cmap::PaletteColor* c; };
    std::vector<Key> keys;
    for (const cmap::PaletteColor& c : p.colors) {
        const auto rgb = ripper::dye_swatch(p, c, 0);
        const float r = rgb[0] / 255.0f, g = rgb[1] / 255.0f, b = rgb[2] / 255.0f;
        const float mx = std::max({r, g, b}), mn = std::min({r, g, b}), l = (mx + mn) / 2;
        const float d = mx - mn;
        int band = -1;  // grey
        if (d > 0.06f) {
            float h = mx == r ? std::fmod((g - b) / d, 6.0f) : mx == g ? (b - r) / d + 2 : (r - g) / d + 4;
            h *= 60.0f;
            if (h < 0) h += 360.0f;
            band = static_cast<int>(h / 15.0f);
        }
        keys.push_back({band, l, &c});
    }
    std::stable_sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) {
        return a.band != b.band ? a.band < b.band : a.light < b.light;
    });
    std::vector<const cmap::PaletteColor*> out;
    for (const Key& k : keys) out.push_back(k.c);
    return out;
}

} // namespace castlemist::ui
