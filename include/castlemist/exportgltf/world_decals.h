/// @file
/// @brief The world export's decals: the same projected meshes the map window draws
///        (world/decal_mesh.h), and one picture per look that glTF can show.
///
/// A decal's shader mixes a colour texture, a mask texture and constants, often on two UV sets. glTF has
/// one base colour with an alpha, so the export bakes colour x tint and the whole opacity into one image.
/// @ingroup exportgltf
#pragma once

#include "castlemist/exportgltf/gltf_export.h"
#include "castlemist/exportgltf/world_cell.h"
#include "castlemist/exportgltf/world_folder.h"
#include "castlemist/world/decal_mesh.h"

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

struct CappedTexture;

namespace castlemist::exportgltf {

/// @brief The longest side of a picture baked across the box (decal_picture_across).
constexpr int kDecalPictureMax = 1024;

/// @brief True when the colour and the mask use different UVs: the picture is then baked once across the
///        box (and is the decal's own); otherwise in the colour's own UVs (shared by every decal with that look).
bool decal_picture_across(const castlemist::world::DecalLook& l);

/// @brief Two decals with the same key have the same picture.
std::string decal_picture_key(const castlemist::world::MapDecal& d, const castlemist::world::DecalLook& l);

/// @brief The baked picture, RGBA8: rgb = colour x tint, a = the opacity. Empty when a texture is missing
///        or the look is a relief (it darkens and lightens what is under it, which glTF cannot).
struct DecalPicture { int width = 0, height = 0; std::vector<uint8_t> rgba; };
DecalPicture bake_decal_picture(const castlemist::world::MapDecal& d, const castlemist::world::DecalLook& l,
                                const CappedTexture* colour, const CappedTexture* mask, int maxSize);

/// @brief The mesh as a cell's: relative to its origin, lifted @p lift more units along the box's n, with
///        the UVs bake_decal_picture's image wants.
CellMesh decal_cell_mesh(const castlemist::world::MapDecal& d, const castlemist::world::DecalLook& l,
                         const castlemist::world::DecalMesh& m, const castlemist::world::Cell& c, float lift);

/// @brief The decals the export draws, in the map window's draw order, and how many others each lies on.
struct DecalOrder { uint32_t decal = 0; int over = 0; };
std::vector<DecalOrder> decal_draw_order(const castlemist::world::WorldScene& s);

/// @brief What the decal stage of a world folder export needs.
struct DecalStage {
    const castlemist::world::WorldScene& scene;
    const std::vector<castlemist::world::Cell>& cells;
    ModelSource& source;
    SharedImagePool& textures;    ///< textures/: the decals' own files
    SharedImagePool& generated;   ///< textures/gen/: the baked pictures
    int maxTextureSize = 0;
    std::function<void(size_t, const std::function<void(size_t)>&)> parallel;   ///< runs f(0..n-1), returns when done
    std::function<void(uint32_t, extract::MissingTextureReason)> missing;       ///< a texture that could not be written
};

/// @brief What it made. `nodes` and `index` are per cell, in draw order; `node` and `picture` per decal.
struct DecalExport {
    std::vector<std::vector<CellDecal>> nodes;
    std::vector<std::vector<size_t>> index;    ///< the scene's decal of each node
    std::vector<std::string> node, picture;    ///< glb node name; "textures/gen/..." ("" = not written)
    std::map<uint32_t, bool> textures;         ///< fileId -> written
    /// Left out: outside the kept cells; off until the game turns them on; set to print on nothing; a material
    /// or picture that cannot be read; bump-only; nothing in their box.
    size_t outside = 0, hidden = 0, noSurface = 0, unknown = 0, relief = 0, empty = 0;
    std::string summary;                       ///< one line for the report, "" with no decals
    bool texture_ok(uint32_t f) const { const auto it = textures.find(f); return it != textures.end() && it->second; }
};
DecalExport export_world_decals(const DecalStage& in);

} // namespace castlemist::exportgltf
