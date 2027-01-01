/// @file
/// @brief The game's terrain texture blend and the chunk UV rules (pure CPU).
/// @ingroup world
#pragma once

#include "castlemist/world/world_scene.h"

namespace castlemist::world {

/// @brief Ground repeats per chunk where a chunk stores none (an old file version, a
///        hand-built scene, an export written before the number was stored). The game
///        reads the number per chunk (ground_repeats); 8 is what 97% of chunks store.
inline constexpr float kGroundRepeatsPerChunk = 8.0f;

/// @brief One texture sample, linear 0..1, as decoded.
struct BlendTexel { float rgba[4]; };

/// @brief Inputs of the terrain blend (note §1.2).
struct TerrainBlendInput {
    BlendTexel picker, modx;                      ///< page samples at the chunk's page UV
    BlendTexel ground[4];                         ///< color, colorb, colorc, colord at the ground UV
    bool present[4] = {true, true, true, true};   ///< false: that slot binds no texture (fileId 0)
};

/// @brief The lo-res PS 48 blend, note §1.2, no clamp. Picker R weights
///        ground[3] (colord), G ground[2] (colorc), B ground[1] (colorb), A
///        ground[0] (color). Ground alpha biases the weight (h = a + 0.01).
///        An absent slot gets weight 0 (castlemist rule); if every weight is
///        then 0, the note's 1/255 goes to color, or to the first present slot.
///        Then modx.g saturation and modx.r brightness.
/// @param weightsOut weight of ground[i], summing to 1.
void terrain_blend(const TerrainBlendInput&, float albedoOut[3], float weightsOut[4]);

/// @brief Page UV = pickerOffset + pickerScale * (s, t); s from the west edge,
///        t from the north edge, both in [0,1]. No edge inset. The game does inset
///        the page UV (each chunk's cell scaled by 127/128 and moved in by 1/1024,
///        note §1.6, read in the program); that is not applied here yet.
void page_uv(const TerrainMaterial&, float s, float t, float uv[2]);

/// @brief Ground UV = (s, t) * repeats - frac(repeats / 2) (note §1.6). The game writes
///        (s, t) * repeats - repeats / 2, the pattern centred on the chunk; with wrap
///        addressing only the fraction of repeats / 2 shows, so an even count (2, 4, 8) is
///        not moved and 1 is moved by half a texture. repeats 0 gives one fixed point: the
///        chunk is drawn with a single texel of the texture.
void ground_uv(float s, float t, float repeats, float uv[2]);

/// @brief How far the chunk's own movement (`uvData`) has carried its third UV set at @p seconds,
///        wrapped into 0..1: frac(translation * seconds), as the game does it for flowing lava, mud
///        and rivers (docs/research/gw2-proofs-maps.md §2). 0 for a chunk without `uvData`. The
///        scale and turn a few chunks add are not applied.
void ground_scroll(const TerrainMaterial& m, double seconds, float out[2]);

/// @brief Whether colour slot 0 of the chunk moves: it has `uvData` and draws slot 0 with the third set.
bool ground_moves(const TerrainMaterial& m);

/// @brief The shift ground_uv subtracts: frac(repeats / 2); 0 for a non-finite or negative count.
float ground_uv_shift(float repeats);

/// @brief Repeats per chunk of vertex UV set @p uvSet (1 or 2): the chunk's stored
///        `tiling[uvSet]`, or @p fallback when the chunk stores no per-set tiling.
float ground_repeats_of_set(const TerrainMaterial&, int uvSet, float fallback = kGroundRepeatsPerChunk);

/// @brief Repeats per chunk of colour slot @p slot (0-3) and its normal map: those of the
///        UV set the chunk's shader draws that slot with (TerrainMaterial::groundUvSet).
float ground_repeats(const TerrainMaterial&, int slot, float fallback = kGroundRepeatsPerChunk);

/// @brief The UV set (1 or 2) a terrain shader (the lo-res AMAT's file id) draws its first
///        ground texture (`color` and `normal`) with. 2 for the five shaders whose pixel
///        shader samples slots 0 and 6 at TEXCOORD2 (read off the DXBC of all 27 terrain
///        shaders, 2026-12-22: 184991, 197591, 293481, 1151160, 1840602); every other slot
///        of every shader is on set 1.
int terrain_slot0_uv_set(uint32_t amatFileId);

/// @brief Whether @p amatFileId is one of the 27 terrain shaders whose UV sets were read (2026-12-22).
///        Any other shader gets terrain_slot0_uv_set's default (set 1) and one warning per map.
bool terrain_shader_known(uint32_t amatFileId);

} // namespace castlemist::world
