/// @file
/// @brief A guild emblem on a piece of gear: for the game's shaders in the piece's own slot, and for every
///        other look and the exports as a thin picture over it. The piece and its dyes stay as they are.
///
/// The picture is a mesh of its own: the triangles whose UVs in the slot's set touch the emblem, a hair in
/// front of the cloth, on the same bones. docs/research/gw2-guild-emblems.md says how the game mixes it.
#pragma once

#include <cstdint>
#include <vector>

#include "castlemist/extract/model_types.h"

namespace castlemist::ripper {

/// A material of @p piece has the slot.
bool takes_emblem(const ModelPreview& piece);

/// Puts @p rgba (kEmblemSize wide and high, the alpha as stored) on @p piece, in the file's own mesh order:
/// the new meshes come last. False when it has no place for one.
bool wear_emblem(ModelPreview& piece, const std::vector<uint8_t>& rgba);

} // namespace castlemist::ripper
