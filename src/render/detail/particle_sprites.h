/// @file
/// @brief The particle sim's frame as camera-facing sprites: what the Direct3D 11 view and
///        "Game 1:1" both draw. No device here.

#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

#include "castlemist/extract/model_types.h"
#include "castlemist/extract/sprite_law.h"
#include "castlemist/fxsim/sim.h"

namespace castlemist::render {

/// Both 3D views' moderation of the sprites, which mostly add up (GW2_FXINTENSITY changes the
/// Direct3D 11 view's).
inline constexpr float kSpriteIntensity = 0.55f;

/// One corner of a sprite. lu, lv: its place in the sprite, -1 .. 1 (shaders.h, kParticle). fade, solid: the
/// particle's alpha, and what its opacity is multiplied by, where a law is followed (SpriteSpan::rule).
struct PartVtx { float x, y, z, u, v, lu, lv, r, g, b, a, fade = 1, solid = 1; };

/// What the sprites of one material are drawn by.
struct SpriteInk {
    float gain = 1;             ///< x the colour; below 0 they are not drawn (a screen distortion)
    extract::SpriteLaw law;     ///< the game's own rule, where it is known: then not the gain
    SpriteInk(float g = 1) : gain(g) {}
    SpriteInk(float g, const extract::SpriteLaw& l) : gain(g), law(l) {}
};
/// The ink of a cloud's material.
SpriteInk sprite_ink(const ModelMaterialCPU& m);
/// Colours @p v by @p ink. @p colour: of the particle, with its alpha.
void ink_corner(PartVtx& v, const SpriteInk& ink, const float colour[4], float intensity);
/// What the pixel shader is told of a law. All 0 without one.
struct SpriteRule {
    float law = 0;              ///< its switches, and SpriteLaw::from behind the point
    float low[4] = {}, high[4] = {};   ///< SpriteLaw::pair, with the gain; edge in the last
    float power = 0;
    bool operator==(const SpriteRule&) const = default;
};
SpriteRule sprite_rule(const extract::SpriteLaw& law);
/// The shader's constants behind its matrix (kParticle). @p soft: over how many units it fades out before what is
/// behind it, 0: not; @p near_z, @p far_z of the depth buffer.
std::array<float, 16> sprite_constants(const SpriteRule& rule, float soft = 0, float near_z = 0, float far_z = 0);

/// The vertices of one material, -1 for the plain disc.
struct SpriteSpan {
    int material = -1;
    uint32_t start = 0, count = 0;
    SpriteRule rule;
};
struct SpriteSet {
    std::vector<PartVtx> vtx;   ///< two triangles a sprite
    std::vector<SpriteSpan> spans;
};

/// @param sim null: no particles.  @param lights drawn as soft discs.
/// @param right,up the camera's axes in model space, of length 1.
/// @param ink by material.
/// @param solo per emitter; drawn all when it is not of their number.
/// @param lightCap the widest radius a light's disc may have; 0: no limit.
/// @param turned what the placement's turn and the wind change, by emitter (fxsim::Sim::turned); null or empty: nothing.
SpriteSet build_sprites(const fxsim::Sim* sim, const std::vector<EffectLightCPU>& lights, fx::Vec3 right, fx::Vec3 up,
                        const std::function<SpriteInk(int)>& ink, const std::vector<bool>& solo, float intensity,
                        float lightCap = 0.0f, const std::vector<fxsim::Sim::Turned>* turned = nullptr);

} // namespace castlemist::render
