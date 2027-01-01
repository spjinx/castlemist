#ifndef CASTLEMIST_RIPPER_INTERNAL_H
#define CASTLEMIST_RIPPER_INTERNAL_H

// Building blocks shared by piece export and character assembly.

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "castlemist/character/manifest.h"
#include "castlemist/extract/mirror.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/format/composite.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/ripper/dye.h"

namespace castlemist::ripper::detail {

/// The meshLabel of a cloth mesh whose bones are a guess (see add_cloth_meshes).
inline constexpr const char* kGuessedCloth = "cloth:guessed";

/// The model's cloth pieces (hair fronds, cape tails) as ordinary meshes named "cloth", in their
/// rest shape, on the file's own bone weights. A piece without
/// usable weights puts each vertex on the bones of the nearest skinned one and is labelled
/// kGuessedCloth.
void add_cloth_meshes(ModelPreview& m);

/// How many of the model's cloth meshes are on guessed bones.
size_t guessed_cloth(const ModelPreview& m);

/// The one warning line for a part with `pieces` such meshes.
std::string guessed_cloth_warning(const std::string& part, size_t pieces);

/// A model by fileId through the extract layer (external skeleton resolved), its cloth as meshes.
/// @p shapes: with the file's own blend shapes (face_morphs.h turns them into slider keys).
/// @p surfaces: with its see-through surfaces (extract/see_through.h), until @p stop.
std::optional<ModelPreview> load_model(Gw2Dat& dat, uint32_t file_id, bool surfaces = true, const std::function<bool()>& stop = {},
                                       bool shapes = false);

/// Before meshes @p remapped have UV set 0 moved from the atlas to @p rect: their see-through surfaces
/// (extract/see_through.h) are cut to it, exactly theirs. A material other meshes draw too is copied first.
void cut_surfaces(ModelPreview& model, const std::vector<size_t>& remapped, const composite::BlitRect& rect);

/// The piece's model through `load`: piece_model_file()'s, else the first other listed file
/// that loads with meshes. `file` is the one taken, or the first tried when none loads.
std::optional<ModelPreview> load_piece_model(const character::ManifestPiece& piece, const std::string& race_key,
                                             uint32_t& file,
                                             const std::function<std::optional<ModelPreview>(uint32_t)>& load);

ImageRgba to_image(const ModelTextureCPU& t);

/// Appends a baked texture to the model; returns its index.
int add_texture(ModelPreview& m, const ImageRgba& im, uint32_t file_id, bool is_normal);

/// Gives a `dyedot` material (trims, spikes, glowing parts) its colour: a copy of
/// its own detail texture, dyed with the atlas colour at its swatch points,
/// becomes its diffuse. False when `mat` is not one, or nothing says where.
bool bake_dyedot(ModelPreview& model, ModelMaterialCPU& mat, const ModelTextureCPU& atlas);

/// A composite entry's textures, dyes baked in (dye slot i -> mask i).
struct BakedTextures {
    ModelTextureCPU base;
    std::optional<ModelTextureCPU> normal;
    int dyed = 0, undyed = 0;
    float scale = 2.0f;         // atlas pixels per base texel (2 = reduced copy, 1 = full-resolution copy)
    float normal_scale = 2.0f;  // the same for the normal map
    /// Armor that lets the skin show (skin_flags): what it paints on that skin, its alpha saying how much. None: nothing.
    std::optional<ImageRgba> on_skin;
    ImageRgba painted;          // white where the base has paint before any dye, else clear: for place_texture()
};
// `rest`: the colour for texels no dye mask covers (a character's skin colour
// on the bare body, face, ears and scalp); none leaves them as authored. With one, the part's cut mask puts its own
// texture back over all of it: claws, lips, palms, teeth and eyes have no skin colour.
std::optional<BakedTextures> bake_part(Gw2Dat& dat, const composite::CompositeFileData& fd,
                                       const std::vector<character::ManifestDye>& dyes,
                                       const std::optional<ColorMatrix>& rest = std::nullopt,
                                       bool preview = false);  // reduced textures, no normal map (thumbnails)

/// @p dyes as the piece takes them: where its first channel is the skin's (composite::kSkinColorChannel), that one
/// has the character's skin colour (@p skin; none = as the texture is authored), whatever dye was on it.
std::vector<character::ManifestDye> piece_dyes(const composite::CompositeFileData& fd, std::vector<character::ManifestDye> dyes,
                                               const std::optional<character::DyeShift>& skin);

using castlemist::extract::mirror_x;  // extract/mirror.h

/// The mesh's material is the body skin ("Skin", "SylvariSkin1", ...).
bool is_skin_mesh(const ModelPreview& m, const ModelMeshCPU& mesh);

/// Whether the AMAT file draws with a hair shader that reads its `normal` texture as the direction the strands run
/// in, not as a normal map. Its pixel shader decodes n = (2r-1, 2g-1, sqrt(1-x^2-y^2)), takes n itself as the strand
/// of the highlight (pow(sqrt(1 - dot(n, h)^2), 128)) and lights the surface by cross(cross(n, z), n). A flat map has
/// no such direction: 128, 128 is a tilt of 0.3 degrees, the same way everywhere, so the light comes along the
/// surface and jumps where the UVs turn. These four are all there are in the playable races' hair and beards (445
/// styles of hair, 231 with one of them; 2026-12-29).
bool strand_map_material(uint32_t amat);

/// Marks (value 1) every atlas pixel (w x h) the meshes' UV triangles cover,
/// UVs wrapped; skin meshes (sampling the body's region) skipped unless asked for,
/// and meshes on a texture of their own (own_texture) when `skip_own_textured`.
std::vector<uint8_t> uv_coverage(const ModelPreview& m, int w, int h, bool skin_meshes, bool skip_own_textured = false);

/// A mesh drawn with a texture of its own rather than the character atlas (its
/// material has a diffuseTex and no empty `diffuse` slot, or is_dyedot): its UVs are not the atlas's.
bool own_texture(const ModelPreview& m, const ModelMeshCPU& mesh);

/// A `dyedot` material (spikes, emblems, flames, trims): coloured by swatch points of the
/// atlas, drawn with a detail texture of its own on its own UVs.
bool is_dyedot(const ModelMaterialCPU& mat);

/// Marks (1) in a `side` x `side` atlas the texels a dyedot material reads its colours from
/// (bake_dyedot's 3x3 around each dot).
void mark_dyedots(const ModelMaterialCPU& mat, int side, std::vector<uint8_t>& texels);

/// Where a part's texture starts in the atlas. Usually at its rects' corner;
/// a texture laid out for a larger block (Baggy Cargo Pants: 512 wide for rects
/// from x 640) starts further back. Picks, among the corner, the corner moved
/// back inside the atlas, and the atlas origin, the placement whose painted
/// texels cover clearly more of what the piece samples (`coverage`, from
/// uv_coverage); the corner when none does.
void place_texture(AtlasRegion& region, const ImageRgba& tex, float scale, const std::vector<uint8_t>& coverage);

/// The mesh's UVs wrapped into [0,1] (mirrored halves sit at u-1).
std::vector<std::pair<float, float>> wrapped_uvs(const ModelMeshCPU& mesh);

} // namespace castlemist::ripper::detail

#endif // CASTLEMIST_RIPPER_INTERNAL_H
