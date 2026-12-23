/// @file
/// @brief The shapes a material is shown on when it is not shown on a model: a
///        sphere, a box and a flat square, with whole-texture UVs.
/// @ingroup extract
///
/// One geometry for the renderer's material preview (castlemist/render/material_preview.h)
/// and for the shell's plain-texture pictures (castlemist/ui/shell_material.h).
///
/// Every shape is centred on the origin, stands upright on +Z and fits in the unit
/// sphere, so a camera that frames the unit sphere shows all of it from any side. It is
/// built for this renderer's camera (screen right = up x forward): seen from outside,
/// u runs to the right and v runs down, so nothing on a texture reads backwards.

#pragma once

#include <array>

#include "castlemist/extract/model_types.h"

namespace castlemist::extract {

enum class PreviewShape {
    Sphere,  ///< poles on Z; the texture goes round once
    Box,     ///< six faces, each with the whole texture
    Flat,    ///< one square facing -Y, with the whole texture
};

/// The mesh of @p shape, with normals, tangents (along +u), bitangents (along +v) and
/// every UV set. materialIndex is 0.
ModelMeshCPU preview_shape_mesh(PreviewShape shape);

/// Where the ray from @p eye along @p dir first meets @p shape: true, and the outward
/// unit normal there in @p normal. False when it misses.
bool preview_shape_hit(PreviewShape shape, const std::array<float, 3>& eye, const std::array<float, 3>& dir,
                       std::array<float, 3>& normal);

} // namespace castlemist::extract
