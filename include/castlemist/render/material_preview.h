/// @file
/// @brief Material thumbnails: a sphere, box or flat square drawn offscreen with a
///        material's own game shaders, for the Materials window's previews and
///        pickers and the shell's material viewer.

#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "castlemist/extract/model_types.h"
#include "castlemist/extract/preview_shape.h"

namespace castlemist::render {

/// @brief Draws @p shape (whole, whatever its turn) with @p mat's game shaders (VS, PS, textures,
///        constants and blend state) under the current lighting rig, through
///        the same post pass as Shader mode, into @p rgba (`size * size * 4`,
///        RGBA8, top row first).
///
/// @p background (RGB, 0..1) is what shows around the shape, and through a see-through one.
///
/// @p textures supplies the pixels GameSamplerCPU::gameTex indexes. Deferred
/// materials get a light buffer computed for the shape (SH ambient + sun),
/// as the light pre-pass would give them. Needs initialize() to have run;
/// false when the device is missing or @p mat has no usable shader. Uses the
/// model view's device and immediate context, so only the UI thread may call it.
bool render_material_preview(const GameMaterial& mat, const ModelPreview& textures, int size,
                             std::vector<uint8_t>& rgba,
                             extract::PreviewShape shape = extract::PreviewShape::Sphere,
                             std::array<float, 3> background = {0.17f, 0.18f, 0.20f});

} // namespace castlemist::render
