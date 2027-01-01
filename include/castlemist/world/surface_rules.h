/// @file
/// @brief Pure surface rules shared by the map view (render) and the glTF
///        exporter: dark-decal coverage, texture-transform scroll, water colour
///        and depth mix. Moved verbatim from render/world_materials.
/// @ingroup world
#pragma once

#include "castlemist/extract/model_types.h"

#include <cstdint>
#include <vector>

namespace castlemist::world {

/// @brief True when every texel of @p rgba (RGBA8) that survives the clip
///        (alpha >= 64) is black (each channel <= 16), and at least one
///        survives: a darkening decal's coverage mask, not a colour.
bool dark_coverage(const std::vector<uint8_t>& rgba);

/// @brief True when @p t is a plain scroll: columns == rows == count == 1,
///        scrollFreq == scale == scaleFreq == (0, 0), rotate == rotate2 == 0
///        (nearly every entry, note section 4). The exports carry only these;
///        the views move the rest too (tex_transform_moves).
bool tex_transform_animates(const ModelTexTransformCPU& t);

/// @brief True when the game moves the UV set of @p t at all: a frame rate, a scroll, a scale or a turn
///        (gw2-proofs-maps.md section 3).
bool tex_transform_moves(const ModelTexTransformCPU& t);

/// @brief The two rows of @p t's UV matrix @p seconds after its model came up, as the game's program
///        works them out: u' = m[0] u + m[1] v + m[2], v' = m[3] u + m[4] v + m[5]. A picture book of
///        columns x rows frames at fps, a scroll in texture lengths a second (or a swing: scroll x
///        sin(scrollFreq t)), a scale and a turn about the texture's middle; flag 4 reads scaleFreq and
///        scrollFreq as the ranges of the width and the height instead. The random first frame of
///        flag 1 is not drawn. A steady scroll is wrapped to [0, 1) where nothing turns.
void tex_transform_rows(const ModelTexTransformCPU& t, double seconds, float m[6]);

/// @brief The map view's flat water, drawn when the map has a plane but no env
///        water preset (sub-project 2): linear RGB tint and alpha, castlemist's choice.
inline constexpr float kFlatWaterTint[3] = {0.30f, 0.55f, 0.85f};
/// @brief The flat water's alpha, also the preset water's base alpha (castlemist's choice).
inline constexpr float kFlatWaterAlpha = 0.45f;

/// @brief A water preset's stored colour as 0..1: bytes 2, 1, 0 as R, G, B divided by
///        255, the env light / haze order (2026-10-25; the water import is not traced,
///        docs/research/gw2-world-materials.md section 6). Byte 3 is ignored.
void water_colour(const uint8_t stored[4], float rgb[3]);

/// @brief How deep the water is, 0 shallow .. 1 deep: saturate((terrainZ -
///        planeZ) / depthAttenuation) (up is -Z); 0 when depthAttenuation <= 0
///        or not finite.
float water_depth_mix(float terrainZ, float planeZ, float depthAttenuation);

} // namespace castlemist::world
