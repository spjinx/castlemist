/// @file
/// @brief The particle sim's frame as camera-facing sprites: what the Direct3D 11 view and
///        "Game 1:1" both draw. No device here.

#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include "castlemist/fxsim/sim.h"

namespace castlemist::render {

/// Both 3D views' moderation of the sprites, which mostly add up (GW2_FXINTENSITY changes the
/// Direct3D 11 view's).
inline constexpr float kSpriteIntensity = 0.55f;

/// One corner of a sprite. lu, lv: its place in the sprite, -1 .. 1 (shaders.h, kParticle).
struct PartVtx { float x, y, z, u, v, lu, lv, r, g, b, a; };

/// The vertices of one material, -1 for the plain disc.
struct SpriteSpan {
    int material = -1;
    uint32_t start = 0, count = 0;
};
struct SpriteSet {
    std::vector<PartVtx> vtx;   ///< two triangles a sprite
    std::vector<SpriteSpan> spans;
};

/// @param sim null: no particles.  @param lights drawn as soft discs.
/// @param right,up the camera's axes in model space, of length 1.
/// @param gain by material: what its colour is multiplied by; below 0, the material's sprites
///        are not drawn (a screen distortion, ModelMaterialCPU::sceneDistortion).
/// @param solo per emitter; drawn all when it is not of their number.
/// @param lightCap the widest radius a light's disc may have; 0: no limit.
SpriteSet build_sprites(const fxsim::Sim* sim, const std::vector<EffectLightCPU>& lights, fx::Vec3 right, fx::Vec3 up,
                        const std::function<float(int)>& gain, const std::vector<bool>& solo, float intensity,
                        float lightCap = 0.0f);

} // namespace castlemist::render
