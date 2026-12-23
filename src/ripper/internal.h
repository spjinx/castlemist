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
#include "castlemist/extract/model_types.h"
#include "castlemist/format/composite.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/ripper/dye.h"

namespace castlemist::ripper::detail {

/// The meshLabel of a cloth mesh whose bones are a guess (see add_cloth_meshes).
inline constexpr const char* kGuessedCloth = "cloth:guessed";

/// The model's cloth pieces (hair fronds, cape tails) as ordinary meshes named "cloth", in their
/// rest shape, on the file's own bone weights; normals turned to face out. A piece without
/// usable weights puts each vertex on the bones of the nearest skinned one and is labelled
/// kGuessedCloth.
void add_cloth_meshes(ModelPreview& m);

/// How many of the model's cloth meshes are on guessed bones.
size_t guessed_cloth(const ModelPreview& m);

/// The one warning line for a part with `pieces` such meshes.
std::string guessed_cloth_warning(const std::string& part, size_t pieces);

/// A model by fileId through the extract layer (external skeleton resolved), its cloth as meshes.
std::optional<ModelPreview> load_model(Gw2Dat& dat, uint32_t file_id);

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
    ImageRgba painted;          // white where the base has paint before any dye, else clear: for place_texture()
};
// `rest`: the colour for texels no dye mask covers (a character's skin colour
// on the bare body, face, ears and scalp); none leaves them as authored.
std::optional<BakedTextures> bake_part(Gw2Dat& dat, const composite::CompositeFileData& fd,
                                       const std::vector<character::ManifestDye>& dyes,
                                       const std::optional<ColorMatrix>& rest = std::nullopt,
                                       bool preview = false);  // reduced textures, no normal map (thumbnails)

/// The mesh's material is the body skin ("Skin", "SylvariSkin1", ...).
// GW2 model space is left-handed (Z down, X/Y east/north); glTF is
// right-handed, so a rotation alone exports a mirror image ("Left" bones on the
// character's right). Reflects X in place: vertices, normals, tangent frames,
// blend-shape deltas, triangle winding, and the skeleton's bind data (S*M*S).
// Animation clips are dropped (not mirrored).
void mirror_x(ModelPreview& model);

// The same reflection for animation clips: every track's local position (x),
// rotation (x,y,z,w -> x,-y,-z,w) and scale/shear (S*M*S), matching what
// mirror_x does to the joints. Curves of an unexpected width are left as they are.
void mirror_x(std::vector<castlemist::granny::Anim>& clips);

bool is_skin_mesh(const ModelPreview& m, const ModelMeshCPU& mesh);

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

/// The undergarments' dyes: every channel Dye Remover (colour 1) on cloth,
/// the colour the game shows on a channel nobody dyed.
std::vector<character::ManifestDye> undergarment_dyes();

/// The mesh's UVs wrapped into [0,1] (mirrored halves sit at u-1).
std::vector<std::pair<float, float>> wrapped_uvs(const ModelMeshCPU& mesh);

} // namespace castlemist::ripper::detail

#endif // CASTLEMIST_RIPPER_INTERNAL_H
