/// @file
/// @brief A model's authored cloth (ModelPreview::clothPieces) as ordinary meshes in the shape the
///        file stores: the one place that makes them, for the model view, Game 1:1, the maps and
///        every export.
///
/// The client draws every cloth piece: a cape, hair fronds, a curtain. None of them is a coarse
/// stand-in for a mesh (docs/research/gw2-cloth-system.md, the 2026-12-29 census), and 700 models
/// have no other geometry at all.

#pragma once

#include <cstddef>
#include <vector>

#include "castlemist/extract/model_types.h"

namespace castlemist::model {
struct ClothPiece;
}

namespace castlemist::extract {

/// The part number (ModelMeshCPU::sourceIndex) of cloth piece k is kClothPart + k: past every mesh
/// number, and the same in every view of the file.
inline constexpr int kClothPart = 1 << 16;

/// @brief True for a mesh cloth_mesh() made.
inline bool is_cloth_mesh(const ModelMeshCPU& m) { return m.sourceIndex >= kClothPart; }

/// @brief The file's piece as a ClothPieceCPU. @p bones: per entry of ClothPiece::boneBindings, the
///        bone its vertices then name; -1 = not found, and the piece keeps no weights, for a vertex
///        hung on a bone we cannot find would follow the wrong one. materialIndex stays the file's own
///        number and materialToken 0: the caller knows the materials.
ClothPieceCPU cloth_piece(const castlemist::model::ClothPiece& from, const std::vector<int>& bones);

/// @brief Piece number @p k at rest, as a mesh named "cloth": skinned when the piece has the file's
///        weights, its normals on the side its triangles face (many pieces store them the other way).
///        No vertices when the piece has nothing to draw.
ModelMeshCPU cloth_mesh(const ClothPieceCPU& piece, size_t k);

/// @brief Appends the pieces of @p m that are not among its meshes yet. @return how many.
int append_rest_cloth(ModelPreview& m);

} // namespace castlemist::extract
