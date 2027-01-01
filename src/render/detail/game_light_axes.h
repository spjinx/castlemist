/// @file
/// @brief The client's light vectors in the space the Game 1:1 and Shader views draw in.
///
/// The client's rig (gw2bgfx_view.cpp kEngineUniforms, preview_rig.h) is in game axes: up is -Z.
/// The views' World turns the geometry to their own space: up is +Y and the camera looks along
/// +Z. The shaders take dot(N, light) with N turned by World, so the light has to be
/// turned the same way or it comes from below.
///
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include "castlemist/render/model_view.h"
#include "preview_rig.h"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace castlemist::render {

/// Game axes -> the views' space, one row per game axis (row vectors: v * M). A rotation: e_x stays,
/// e_y goes to +Z (away from the camera), e_z to -Y (down).
inline constexpr float kGameToView[3][3] = {{1, 0, 0}, {0, 0, 1}, {0, -1, 0}};

/// Whether the engine uniform @p name is a light with a direction. All of them point TOWARDS the
/// light: the shaders use saturate(dot(N, shSun)), saturate(dot(N, BacklightDirection)) and
/// normalize(V + BacklightDirection) as they are, and dot(float4(N, 1), shRed) for the ambient,
/// whose xyz therefore turns as a direction does.
inline bool is_light_vector(std::string_view name) {
    return name == "shRed" || name == "shGreen" || name == "shBlue" || name == "shSun" || name == "shSunData" ||
           name == "BacklightDirection";
}

/// @p game (xyz a direction, w kept) in the views' space.
inline void game_light_to_view(const float game[4], float out[4]) {
    for (int c = 0; c < 3; ++c)
        out[c] = game[0] * kGameToView[0][c] + game[1] * kGameToView[1][c] + game[2] * kGameToView[2][c];
    out[3] = game[3];
}

/// The back light of the game's portraits, in the picture's own axes (right, up, away): the client sets it
/// from the camera there, 30 degrees up and 40 to the back, where its other windows have it stand still.
inline constexpr float kPortraitBacklight[3] = {0.66341f, 0.5f, 0.55667f};

/// @p game in the views' space: as game_light_to_view(), or as @p portrait has the light stand.
inline void rig_light_to_view(const PortraitLight& portrait, bool back_light, const float game[4], float out[4]) {
    if (!portrait.on) return game_light_to_view(game, out);
    for (int c = 0; c < 3; ++c)
        out[c] = back_light ? kPortraitBacklight[c]
                            : game[0] * portrait.body[c] + game[1] * portrait.body[3 + c] + game[2] * portrait.body[6 + c];
    out[3] = game[3];
}

/// From the views' space to the material preview's (material_preview.cpp): its shapes stand up
/// along +Z with their front at -Y, so the picture's right is -X.
inline void view_light_to_shape(const float view[4], float out[4]) {
    const float x = view[0], y = view[1], z = view[2];
    out[0] = -x;
    out[1] = z;
    out[2] = y;
    out[3] = view[3];
}

/// How far the user has turned the whole rig, degrees; 0 and 0 is the game's own.
struct RigTurn {
    float turn = 0;     ///< about the vertical, -180..180; more: the light goes to the left
    float height = 0;   ///< -90..90; more: the key light goes up, over the model
    bool operator==(const RigTurn&) const = default;
};
inline RigTurn clamped(RigTurn t) {
    return {std::clamp(t.turn, -180.0f, 180.0f), std::clamp(t.height, -90.0f, 90.0f)};
}

/// Turns @p v (xyz a direction in the views' space, w kept): first by the height, in the upright
/// plane the key light is in, then about the vertical. Every light of the rig takes the same
/// turn, so they keep their places to each other.
inline void turn_light(RigTurn t, float v[4]) {
    if (t == RigTurn{}) return;   // not a bit of the game's own changes
    const float deg = 0.017453292f, az = kPreviewRig[0].azDeg * deg;
    const float kx = -std::cos(az), kz = -std::sin(az);   // level, towards the key light
    const float along = v[0] * kx + v[2] * kz, ch = std::cos(t.height * deg), sh = std::sin(t.height * deg);
    const float lean = along * ch - v[1] * sh - along;
    v[1] = v[1] * ch + along * sh;
    const float x = v[0] + kx * lean, z = v[2] + kz * lean;
    const float c = std::cos(t.turn * deg), s = std::sin(t.turn * deg);
    v[0] = x * c + z * s;
    v[2] = z * c - x * s;
}

}  // namespace castlemist::render
