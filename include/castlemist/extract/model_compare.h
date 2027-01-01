/// @file
/// @brief What two models have in common: meshes, bones, clips and textures.
/// @ingroup extract
///
/// Meshes are matched by their shape (model_similar.h's MeshPrint: triangles, not UVs or
/// normals), bones and clips by name, textures by file id. Pure; tested in
/// tests/test_extract_compare_files.cpp.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "castlemist/extract/model_similar.h"

struct ModelPreview;

namespace castlemist::extract {

/// What the compare needs of a model.
struct ModelFacts {
    size_t meshes = 0, vertices = 0, triangles = 0, materials = 0;
    std::vector<MeshPrint> shapes;      ///< of its meshes, without far stand-ins
    std::vector<std::string> bones, clips;
    std::vector<uint32_t> textures;     ///< file ids, sorted, each once
};
/// @p shapes comes from the file's bytes (read_model_print()).
ModelFacts model_facts(const ModelPreview& m, std::vector<MeshPrint> shapes);

/// A thing one side has, or both.
struct SideItem {
    std::string name;
    uint32_t file_id = 0;   ///< a texture's
    bool left = false, right = false;
};

struct ModelCompare {
    std::vector<SideItem> clips, textures, bones;   ///< those of one side only first, then by name
    size_t shared_shapes = 0;    ///< meshes with the same shape on both sides
    size_t left_shapes = 0, right_shapes = 0;
    bool same_shapes = false, same_textures = false, same_bones = false, same_clips = false;
    bool same_counts = false;    ///< as many meshes, vertices and materials
};
ModelCompare compare_models(const ModelFacts& left, const ModelFacts& right);

/// "Same meshes, other textures and clips".
std::string model_words(const ModelCompare& c);

/// How many of @p items only one side has.
size_t one_sided(const std::vector<SideItem>& items);

} // namespace castlemist::extract
