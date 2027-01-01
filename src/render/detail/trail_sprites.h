/// @file
/// @brief The footprints a character left (castlemist/extract/trail.h) as flat pictures on the ground, for both 3D views.
///
/// @warning Not a public header -- internal to `src/render/`.

#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

#include "castlemist/extract/trail.h"
#include "math.h"
#include "particle_sprites.h"

namespace castlemist::render {

/// In the character's space, with the materials of WornPrints::picture.
inline SpriteSet print_sprites(const std::vector<castlemist::extract::Trail::Print>& prints) {
    SpriteSet out;
    out.vtx.reserve(prints.size() * 6);
    for (const auto& p : prints) {
        const auto corner = [&](float side, float ahead) {
            PartVtx v{};
            v.x = p.at[0] + side * p.side[0] + ahead * p.ahead[0];
            v.y = p.at[1] + side * p.side[1] + ahead * p.ahead[1];
            v.z = p.at[2] + side * p.side[2] + ahead * p.ahead[2];
            v.u = (p.mirrored ? -side : side) * 0.5f + 0.5f;
            v.v = 0.5f - ahead * 0.5f;   // the toes are at the top of the picture
            v.r = v.g = v.b = 1;
            v.a = p.strength;
            return v;
        };
        const PartVtx a = corner(-1, 1), b = corner(1, 1), c = corner(1, -1), d = corner(-1, -1);
        if (out.spans.empty() || out.spans.back().material != p.material) out.spans.push_back({p.material, static_cast<uint32_t>(out.vtx.size()), 0, {}});
        for (const PartVtx& v : {a, b, c, a, c, d}) out.vtx.push_back(v);
        out.spans.back().count += 6;
    }
    return out;
}

/// Takes away what of the sprites is under the ground, which hides it in the game: sand that falls back.
/// @param drift  how far the sprites are moved before they are drawn
inline void hide_below_ground(SpriteSet& sprites, const castlemist::extract::SlopedGround& ground, const std::array<float, 3>& drift) {
    for (size_t i = 0; i + 6 <= sprites.vtx.size(); i += 6) {
        float top = -1e9f, bottom = 1e9f;   // over the ground
        for (size_t k = i; k < i + 6; ++k) {
            const PartVtx& v = sprites.vtx[k];
            const float x = v.x + drift[0], y = v.y + drift[1], over = -(v.z + drift[2]) - (ground.on ? ground.height(x, y) : 0.0f);
            top = std::max(top, over);
            bottom = std::min(bottom, over);
        }
        if (bottom >= 0 || top - bottom < 1) continue;   // or it lies flat on it
        const float shows = std::clamp(2 * top / (top - bottom), 0.0f, 1.0f);   // all while its middle is over it
        for (size_t k = i; k < i + 6; ++k) sprites.vtx[k].a *= shows;
    }
}

/// Weaker sprites, @p strength 0 to 1: of an effect that fades.
inline void weaken(SpriteSet& sprites, float strength) {
    for (PartVtx& v : sprites.vtx) v.a *= strength;
}

/// The ground, for PSDepth (shaders.h) to lay into the scene's depth. False when it is seen from below or on edge.
/// @param mvp  of the character
inline bool ground_in_depth(const castlemist::extract::SlopedGround& ground, const Mat4& mvp, float out[4]) {
    const castlemist::extract::GroundAt at = ground.on ? ground.at(0, 0) : castlemist::extract::GroundAt{};
    const Mat4 back = inverse(mvp);
    float q[4];   // the plane n * p = 0 in the picture's space
    for (int i = 0; i < 4; ++i) q[i] = back.m[i * 4] * at.normal[0] + back.m[i * 4 + 1] * at.normal[1] + back.m[i * 4 + 2] * at.normal[2];
    if (std::fabs(back.m[11]) < 1e-12f || std::fabs(q[2]) < 1e-12f || q[2] / back.m[11] <= 0) return false;   // row 2: the eye
    out[0] = -q[0] / q[2];
    out[1] = -q[1] / q[2];
    out[2] = -q[3] / q[2];
    out[3] = 1;
    return true;
}

} // namespace castlemist::render
