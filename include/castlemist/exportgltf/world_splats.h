/// @file
/// @brief export_terrain_splats: a map's terrain painting as tiling ground layers
///        plus per-tile blend weights (2026-11-18), for terrain shaders that
///        blend tiling layers themselves (MicroSplat) instead of using the baked
///        per-tile albedo.
/// @ingroup exportgltf
#pragma once

#include "castlemist/exportgltf/world_folder.h"
#include "castlemist/world/world_scene.h"

#include <string>
#include <vector>

namespace castlemist::exportgltf {

struct TerrainSplatOptions {
    int texelsPerChunk = 128;     ///< weight texels per chunk; a tile is tileChunks * this (512 at the default)
    int tileChunks = 4;           ///< chunks per tile side: the unityTerrain tiles' (world_unity_terrain.cpp)
    int maxTextureSize = 1024;    ///< cap of the layer textures written
    float groundRepeats = 8.0f;   ///< reported, for a chunk that stores no repeat (world/terrain_blend.h kGroundRepeatsPerChunk)
    int threads = 0;              ///< unused for now (the work is one pass over the chunks)
};

struct TerrainSplatReport {
    bool ok = false;
    std::string error;
    int layers = 0, tiles = 0, weightImages = 0;
    std::vector<std::string> warnings;
};

/// @brief Writes into @p dirUtf8 (created):
///   layers.json                       the format, the layers, the tiles (see the file's "format" block)
///   layer_<fileId>_color.png          the ground colour texture, RGB
///   layer_<fileId>_height.png         its alpha, 8-bit grey: GW2's blend height (the shader biases a
///                                     layer's weight by alpha + 0.01)
///   layer_<fileId>_normal.png         the paired normal map as stored (RGBA; alpha = specular), when bound
///   splat_<tile>_L<index>.png         8-bit grey weight of layer <index> on that tile, only when non-zero
///
/// The weights are the PAINTED ones: the chunk's picker ("blend") page channels
/// (R colord, G colorc, B colorb, A color), absent slots zeroed, normalised to
/// sum 1 per texel. They are taken BEFORE the per-texel height bias and before
/// the modx brightness / saturation page (terrain_blend's later steps), which
/// depend on the tiling texture and are a shader's job.
/// Weight images: row 0 is the SOUTH edge (the .r16 heights' convention),
/// column 0 the west edge.
TerrainSplatReport export_terrain_splats(const castlemist::world::WorldScene& scene, ModelSource& src,
                                         const std::string& dirUtf8, const TerrainSplatOptions& opts = {});

} // namespace castlemist::exportgltf
