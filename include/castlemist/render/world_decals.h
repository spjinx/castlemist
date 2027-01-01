/// @file
/// @brief The map window's decals: the pieces of each decal's picture, made off the UI thread, and the
///        textures they need. No Direct3D here (the draw is src/render/world_decals_draw.h).
/// @ingroup render
#pragma once

#include "castlemist/world/world_scene.h"

#include <cstdint>
#include <vector>

struct ModelPreview;   // castlemist/extract/model_types.h

namespace castlemist::render {

/// @brief One vertex of a decal, map space.
struct DecalVtx {
    float pos[3], nrm[3];
    float uvColour[2], uvMask[2];
    float tint[3];   ///< linear; a Relief decal: the direction to the sun along the picture's u, v and out of it
    float fade, step;
};

/// @brief The part of one decal that lies on the terrain or on one model's props.
struct DecalPart {
    uint32_t decal = 0;       ///< index in the scene's decals
    bool terrain = false;
    uint32_t prop = UINT32_MAX;   ///< index in the scene's props of the one it lies on
    std::vector<DecalVtx> verts;
    std::vector<uint32_t> idx;
};

/// @brief The parts on the terrain, one per drawn decal that has any.
std::vector<DecalPart> terrain_decal_parts(const castlemist::world::WorldScene& s);

/// @brief The parts on the props of scene model @p model, one per decal and prop (extras.decalProps).
std::vector<DecalPart> model_decal_parts(const castlemist::world::WorldScene& s, uint32_t model, const ModelPreview& m);

/// @brief The colour and mask fileIds of the drawn decals, once each, in decal order.
std::vector<uint32_t> decal_texture_ids(const castlemist::world::WorldScene& s);

} // namespace castlemist::render
