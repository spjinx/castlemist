/// @file
/// @brief A map's baked sun shadow as WorldView draws it (WorldView::set_shadow_map): the depth picture seen from the
///        sun, and the client's own shadow test on the CPU, for tests and measurements.
///
/// How the game uses the picture: docs/research/gw2-map-shadows.md, "How the client draws it".

#pragma once

#include <cstdint>
#include <vector>

namespace castlemist::render {

struct WorldShadowMap {
    uint32_t width = 0, height = 0;
    std::vector<uint16_t> depth;   ///< width * height, top row first: 0 at the sun's end of the box, 65535 at the far end
    /// `worldToShadow` as stored: (x, y, z, 1) as a row vector times it gives (u, v, depth, 1), u and v in -1..1.
    float world_to_shadow[16] = {};

    bool ok() const { return width > 0 && height > 0 && depth.size() == static_cast<size_t>(width) * height; }
};

/// @brief How much sun reaches the map-space point @p p: 1 all, 0 none; 1 outside the picture. The client's test:
///        depth and depth squared averaged over 3 x 3 pixels (1 2 1) and between pixels, then the chance that the
///        point lies in front, with the lowest 40 % cut off.
float world_shadow_lit(const WorldShadowMap& map, const float p[3]);

/// @brief What is left of the sun where @p lit of it comes through, on a map whose light has shadow strength
///        @p influence (its env `shadowInfluence`): below 0 the shadows are weaker, above 0 the sun is weaker
///        everywhere.
float world_shadow_sun(float lit, float influence);

} // namespace castlemist::render
