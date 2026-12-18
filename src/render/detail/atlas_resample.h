/// @file
/// @brief The CPU half of the UI atlas bake (gw2bgfx_view.cpp's bake_model_atlas):
///        resampling a texture from a mesh's original UVs into its new atlas UVs,
///        dilating the chart padding, and putting the resampled normal map and the
///        exported tangent frame into glTF's convention together.
///
/// Nothing here touches bgfx, so it builds without external/bgfx and the tests
/// exercise exactly what the bake runs.
///
/// @warning Not a public header -- internal to `src/render/`.

#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "castlemist/extract/model_types.h"

namespace castlemist::render::atlas_bake {

/// @brief Bilinear-samples @p tex at normalized (@p u, @p v), wrapping both axes.
///
/// GW2 trim sheets tile far outside [0,1] by design (see bake_model_atlas's own
/// doc comment), and a normal map shares whatever addressing its diffuse uses.
void sample_wrap(const ModelTextureCPU& tex, float u, float v, uint8_t out[4]);

/// @brief Resamples @p src (indexed by each vertex's ORIGINAL uv0, @p srcUv) into
///        @p dst (dstW x dstH RGBA8, caller-zeroed).
///
/// Rasterizes every triangle in the NEW atlas UV space (@p dstUv, 0..1 mapped to
/// the dst texel grid) and, for each covered texel, barycentric-interpolates
/// srcUv there and bilinear-samples @p src. This is how the original normal map
/// survives the atlas rebake: there is no bgfx shader in this app that just
/// passes a texture through unlit (every DXBC blob here is a real, fully-lit GW2
/// material), so remapping it into the new UV layout has to happen on the CPU
/// instead of through a GPU pass like the diffuse bake. @p covered (same size as
/// dst, one byte/texel) is set for every texel this touches, so the caller can
/// dilate the chart padding afterward.
void raster_uv_transfer(const ModelTextureCPU& src, const std::vector<std::array<float, 2>>& dstUv,
                        const std::vector<std::array<float, 2>>& srcUv, const uint32_t* indices,
                        uint32_t indexCount, std::vector<uint8_t>& dst, std::vector<uint8_t>& covered,
                        int dstW, int dstH);

/// @brief Dilates @p dst's covered texels into their uncovered neighbours, a few
///        passes.
///
/// Fills the chart-padding border xatlas reserved (PackOptions::padding) so
/// bilinear filtering at a chart edge doesn't blend in the atlas's black clear
/// colour. A cheap nearest-neighbour push, not a real distance transform; good
/// enough for a couple of padding pixels.
void dilate(std::vector<uint8_t>& dst, std::vector<uint8_t>& covered, int w, int h, int iterations);

/// @brief Puts a resampled GW2 normal map and the frame exported with it into
///        glTF's +Y convention together.
///
/// Inverts green (255-G negates the encoded Y and leaves X and Z alone) and
/// negates the bitangent of every vertex in @p meshes, so the glTF writer's
/// TANGENT handedness, w = sign((N x T) . B), flips with it. An importer that
/// honours TANGENT then rebuilds x*T + (-y)*(-B) + z*N, the same normal the
/// plain export's unflipped map and original frame give, on any chart: the
/// frame is the source's, so how xatlas rotated or mirrored the chart does not
/// enter. Flipping only the pixels reversed the relief there. An importer that
/// ignores TANGENT (Blender's) sees only the flipped green, as before.
///
/// @param rgba   The atlas normal map, RGBA8, modified in place.
/// @param meshes The baked meshes that sample it, modified in place.
void flip_normal_green_with_bitangent(std::vector<uint8_t>& rgba, std::vector<ModelMeshCPU>& meshes);

} // namespace castlemist::render::atlas_bake
