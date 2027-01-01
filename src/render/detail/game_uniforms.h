/// @file
/// @brief The device-free half of the game-shader (bgfx DXBC) material path:
///        the engine uniform values, the cbuffer fill, the blend and
///        input-layout descriptions.
///
/// Shared by the main renderer's Shader mode (game_material.cpp, which owns
/// the device globals in state.h) and WorldView's Shader shading
/// (world_game.cpp, its own device). Nothing here touches a device.
///
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include <d3d11.h>

#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "castlemist/extract/clip_material_anim.h"
#include "castlemist/extract/map_types.h"
#include "castlemist/extract/model_types.h"

namespace castlemist::render {

/// bgfx uniform name -> value (float4 blocks, matrices as 16 floats).
using GameVals = std::map<std::string, std::vector<float>>;

/// @brief `CharLightCurve`: what the character shaders make of a light level of 0, 0.5 and 1
///        (straight lines between, base colour times the result; AMAT 16082 PS 29).
///
/// The client's own start value, the curve that changes nothing: its graphics start-up sets
/// the global `chrltcr` to (0, 0.5, 1, 0) (Gw2-64.exe build of 2026-12-17, RVA 0xA6D424,
/// constant at 0x1C11E60). A map may set another through its character lighting (RVA 0xC71693;
/// (0.5, 0.65, 1) and (0.62, 0.76, 1) are its stock ones); all of them end at 1.
inline constexpr float kCharLightCurve[4] = {0.0f, 0.5f, 1.0f, 0.0f};

/// @brief `Time` at @p seconds, as the client fills it: the seconds in x, and sines of 1, 3 and 10 seconds in y, z, w.
///
/// Read in the client (docs/research/gw2-engine-uniform-values.md). The shaders scroll by x and pulse by the others: a
/// glow dims by (w + 1), which bare seconds hold at black. The seconds start again every 8 hours, as the client's; all
/// three sines go on over it.
inline std::vector<float> game_time(double seconds) {
    constexpr double turn = 6.283185307179586;
    const double s = std::fmod(seconds, 28800.0);
    return {static_cast<float>(s), static_cast<float>(std::sin(s * turn)), static_cast<float>(std::sin(s * turn / 3)),
            static_cast<float>(std::sin(s * turn / 10))};
}

/// @brief The engine uniforms that do not come from the light rig or the
///        camera: TexTransforms, LightBuffer, fxclr, AlphaRef, fog / shadow /
///        local-light switches (game_material.cpp documents each value).
///        @p lit is the GW2_LIGHT brightness knob (1 = neutral).
void game_base_uniforms(GameVals& vals, float lit);

/// @brief The map-scene light rig as the game's forward materials read it:
///        shSun / shSunData = @p sunToward normalised, shSunColor and the SH
///        ambient DC from calibrated_light(@p r), backlight off, SunColor 0,
///        SunDirection = -shSun (the travel direction).
void game_map_env_uniforms(GameVals& vals, const MapEnvRig& r, const float sunToward[3], float lit);

/// @brief The render-target write mask of an effect's shaderPassFlags.
UINT8 game_write_mask(uint32_t passFlags);
/// @brief The blend description of a bgfx state word's blend fields; false
///        (and @p out untouched) when the word has no blend bits.
bool game_blend_desc(uint64_t state, uint32_t passFlags, D3D11_BLEND_DESC& out);
/// @brief Blending off with the effect's own write mask.
D3D11_BLEND_DESC game_opaque_blend_desc(uint32_t passFlags);

/// @brief GVertex byte offset of a VS input semantic.
UINT game_sem_off(const char* semantic, UINT index);
/// @brief The input layout for GVertex (stride sizeof(GVertex)) read off the
///        VS input signature. @p names keeps the semantic strings the
///        descriptions point at alive. False when the DXBC cannot be reflected.
bool game_input_layout(const std::vector<uint8_t>& vsDXBC, std::vector<std::string>& names,
                       std::vector<D3D11_INPUT_ELEMENT_DESC>& out);

/// @brief Byte size of a material cbuffer: the largest live register, 16-byte aligned, at least 16.
UINT game_cb_size(const std::vector<GameShaderUniform>& u, uint32_t constBuf);
/// @brief Zeroes @p buf, writes every uniform found in @p vals at its offset,
///        then the material's own constants over them.
void game_fill_cb(std::vector<uint8_t>& buf, const std::vector<GameShaderUniform>& u, const GameVals& vals,
                  const std::vector<GameConstOverride>& consts);

/// @brief How many TexTransform pairs game_base_uniforms fills with identity
///        (TexTransform0A/B .. TexTransform7A/B). Newer material VS read five or more:
///        AMAT 3845942 (2026-12 weapons) reads TexTransform0..4, one per TEXCOORD0..4.
inline constexpr int kGameTexTransforms = 8;

/// @brief The constants that scroll a material's UV sets at @p seconds.
///
/// The game VS applies each pair as `u' = dot((u, v, 1, 1), TexTransform<n>A)`,
/// `v' = dot((u, v, 1, 1), TexTransform<n>B)` (read off AMAT 3845942's VS 3), so a
/// translation goes in .z. For the first animating @p tts entry of each uvIndex whose
/// TexTransform<uvIndex>A/B is in @p u, appends A = (1, 0, offU, 0) and
/// B = (0, 1, offV, 0), off = uv_scroll_offset(entry, seconds, 1 s). The unit and
/// sign are UNPROVEN (docs/research/gw2-world-materials.md §4), as in WorldView.
/// Pairs not written keep game_base_uniforms' identity.
/// @brief One scrolling TexTransform register: at time t the pair's .z (byte
///        @p byteOff + 8) is frac(rate * t / unit); axis 0 = the A (u) register,
///        1 = the B (v) register, whose identity is (1,0,_,0) / (0,1,_,0).
struct GameUvScroll {
    int byteOff = 0;
    int axis = 0;
    float rate = 0;
    int uvSet = -1;   ///< The n of TexTransform<n>.
    ModelTexTransformCPU motion;   ///< The whole entry (world/surface_rules.h tex_transform_rows).
};
/// @brief The scrolling registers of a cbuffer: for the first animating @p tts entry
///        of each uvIndex, its TexTransform<uvIndex>A/B if @p u declares them.
void game_uv_scrolls(const std::vector<GameShaderUniform>& u, const std::vector<ModelTexTransformCPU>& tts,
                     std::vector<GameUvScroll>& out);
/// @brief frac(rate * seconds / unitSeconds) in [0, 1), computed in double; 0 when unitSeconds <= 0.
float game_uv_scroll_offset(float rate, double seconds, float unitSeconds);

void game_tex_transform_consts(const std::vector<GameShaderUniform>& u, const std::vector<ModelTexTransformCPU>& tts,
                               double seconds, std::vector<GameConstOverride>& out);

/// @brief game_tex_transform_consts plus a clip's UV offsets (clip_material_anim.h).
///
/// For each UV set n whose TexTransform<n>A/B @p u declares: the static scroll's
/// offset (as above, wrapped to [0, 1)) plus @p clip's offset for n when the clip drives
/// it (not wrapped: the sampler's address mode decides what 1.0 means), written as
/// A = (1, 0, offU, 0), B = (0, 1, offV, 0). A set neither scrolls nor a clip drives is
/// not written. @p clip may be null: then exactly game_tex_transform_consts.
void game_uv_transform_consts(const std::vector<GameShaderUniform>& u, const std::vector<ModelTexTransformCPU>& tts,
                              double seconds, const castlemist::extract::ClipMaterialFrame* clip,
                              std::vector<GameConstOverride>& out);

/// @brief Where one clip-animated material constant lives in the cbuffers.
struct GameClipConstSlot {
    uint32_t token = 0;   ///< The constant's token32 name (ModelMatConstAnimCPU::constToken).
    int byteOff = 0;      ///< Its uniform's byte offset.
    bool pixel = false;   ///< In the pixel cbuffer (else the vertex one).
};
/// @brief The cbuffer slots of @p tokens: every material uniform of @p vsU / @p psU whose
///        name matches a token's decoded name (canonicalTokenName23, as game_shader.cpp binds
///        MatConstants; engine-filled uniforms are never a match). A token with no live
///        uniform has no slot.
void game_clip_const_slots(const std::vector<GameShaderUniform>& vsU, const std::vector<GameShaderUniform>& psU,
                           const std::vector<uint32_t>& tokens, std::vector<GameClipConstSlot>& out);
/// @brief Appends @p f's constants at their @p slots, after the material's own constants
///        so they win (game_fill_cb writes the list in order).
void game_clip_const_overrides(const std::vector<GameClipConstSlot>& slots, const castlemist::extract::ClipMaterialFrame& f,
                               std::vector<GameConstOverride>& vs, std::vector<GameConstOverride>& ps);

} // namespace castlemist::render
