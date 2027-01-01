/// @file
/// @brief Exports of one model leave out its far copies (extract/model_lod_view.h: the rough
///        copies the game draws at a distance). In a file they would lie on top of the real model.
///
/// A world export does not use this: it keeps them as the model's last level (world_lods.h).
/// @ingroup exportgltf
#pragma once

#include "castlemist/extract/model_types.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::exportgltf {

/// @brief One mesh, as far_copies_to_leave_out() sees it.
struct FarCopyMesh {
    uint32_t flags = 0;      ///< ModelMeshDataV66.flags
    bool drawable = false;   ///< it has triangles, and a material (an export skips it otherwise)
    bool cloth = false;      ///< a cloth piece: beside far copies alone it is not the model
};

/// @brief True for each mesh a single-model export leaves out: those the model view does not
///        draw at full detail (extract::lod_view_default_shown). None when the model has no
///        ordinary mesh: far copies alone are the model, and export whole.
std::vector<bool> far_copies_to_leave_out(const std::vector<FarCopyMesh>& meshes);

/// @brief How many far copies leave_out_far_copies() would take out of @p model.
size_t count_far_copies(const ModelPreview& model);

/// @brief What leave_out_far_copies() took out.
struct FarCopiesOut {
    size_t meshes = 0, materials = 0, textures = 0;
};

/// @brief Takes the far copies out of @p model, with every material and texture nothing else
///        uses then. Changes nothing (all zero) when there are none to leave out.
///
/// A mesh keeps its place in ModelPreview::meshes and only loses its triangles, so the others
/// keep their node names (mesh_node_name counts places). A texture keeps its place too and only
/// loses its pixels, which no export writes then. A material goes, the later ones move up, and
/// meshes, cloth, clouds, lightning and streaks follow. One that had no user before stays, as in
/// any other model.
FarCopiesOut leave_out_far_copies(ModelPreview& model);

/// @brief The line an export says about it: "2 far copies were left out. ..."; "" for none.
std::string far_copies_note(size_t meshes);

} // namespace castlemist::exportgltf
