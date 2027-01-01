#ifndef CASTLEMIST_RIPPER_ARMOR_PREVIEW_H
#define CASTLEMIST_RIPPER_ARMOR_PREVIEW_H

// Character armor leaves its materials' `diffuse` and `normal` slots empty
// (fileId 0): the game fills them at runtime with the character's composited
// 1024x1024 armor atlas, so a lone armor model previews flat white wherever it
// samples that atlas. This rebuilds the piece's share of the atlas -- its
// Composite base texture with dyes baked in, blitted into its blit rect, and
// its normal map likewise -- so a model viewer can show the armor as the game
// paints it.

#include <array>
#include <cstdint>
#include <optional>
#include <set>
#include <vector>

#include "castlemist/character/manifest.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/format/composite.h"
#include "castlemist/format/content_map.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ripper/dye.h"

namespace castlemist::ripper {

/// The stand-in for the runtime atlas, ready to bind where a material's
/// `diffuse` / `normal` slot names fileId 0. Laid out as the full atlas when the
/// piece sits in blit rects (its UVs address the atlas directly); the piece's
/// own texture when it is self-textured.
struct ArmorPreviewTextures {
    ModelTextureCPU diffuse;
    std::optional<ModelTextureCPU> normal;
    int dyed_channels = 0;
    std::array<bool, 4> channels{};  // which dye channels the piece has a mask for
    /// The atlas rects (x0, y0, x1, y1, atlas pixels) that are the piece's own when
    /// it sits in the atlas; empty when it is self-textured. What a caller that
    /// composites several parts into one atlas copies of each.
    std::vector<std::array<uint32_t, 4>> rects;
    bool by_slots = false;             ///< `rects` are the piece's slots (piece_regions), not a guess by its UVs
    std::array<uint32_t, 2> anchor{};  ///< the atlas pixel the piece's texture starts at
    /// build_part_preview() of a worn piece: what it paints on the skin: over what is there by its alpha inside
    /// `skin_rects`, and where it is solid (kSolidAlpha) inside `solid_rects`. On the face only what the piece's own meshes read: a character's face stays bare (assemble.cpp).
    std::optional<ModelTextureCPU> skin_layer;
    std::vector<std::array<uint32_t, 4>> skin_rects, solid_rects;
};

/// The dye materials, in the order a colour stores its shifts (and the API's).
inline constexpr const char* kDyeMaterials[4] = {"cloth", "leather", "metal", "fur"};
constexpr uint32_t kDyeRemover = 1;

/// One dye channel's colour: a dye (API colour id) and the material the
/// channel's shift is taken for. The piece decides the material in game: the
/// Composite's dye flags hold it, two bits a channel ((dye_flags >> 2 * channel) & 3
/// = cloth, leather, metal, fur; armor::piece_dye_flags). A caller without the
/// piece's flags picks it alongside the dye.
struct DyeChoice {
    uint32_t color_id = kDyeRemover;
    int material = 0;  // index into kDyeMaterials
};

/// The palette that lists every dye (content-map uid 82, 643 colours), or
/// nullptr while the content map isn't loaded.
const cmap::Palette* dye_palette();

/// What a dye looks like on @p material: its shift applied to the dye
/// palette's base colour.
std::array<uint8_t, 3> dye_swatch(const cmap::Palette& palette, const cmap::PaletteColor& color, int material);

/// Channel choices as the dyes build_armor_preview() bakes. A dye the content
/// map doesn't know (or no map) falls back to Dye Remover's cloth shift.
std::vector<character::ManifestDye> preview_dyes(const std::array<DyeChoice, 4>& choices);

/// The dyes a lone armor piece previews in: Dye Remover on every channel,
/// the colour the game shows on a channel nobody dyed.
std::vector<character::ManifestDye> default_preview_dyes();

/// The model's cloth (a cape, hair fronds, skirt flaps) as meshes in its rest shape, on the
/// bones of the nearest skinned vertex, as every export carries it. On the bone:Head joint
/// when the model skins nothing. Empty for a model without cloth.
std::vector<ModelMeshCPU> cloth_meshes(const ModelPreview& model);

/// The AMAT files of the materials that draw @p body, one of the race's bare body parts: its skin's.
std::set<uint32_t> skin_material_files(const ModelPreview& body);

/// Whether @p mesh of a hair style is the scalp under the strands, which stays under a helm: it
/// draws with the body's skin material (@p skin_files) and reads the atlas where the face is
/// (@p face: slot_rects(set, kFaceSlot)). Its name says nothing (half have none), and the material
/// alone not enough: a charr's mane is fur, drawn as its skin is.
bool is_scalp_mesh(const ModelPreview& hair, const ModelMeshCPU& mesh, const std::set<uint32_t>& skin_files,
                   const std::vector<composite::BlitRect>& face);

/// Builds the atlas stand-in for the model at archive row @p mft_index when it
/// is a Composite armor mesh (any race/gender, base or overlap mesh); nullopt
/// when it isn't one, or when the model doesn't sample the atlas at all. The
/// Composite file is parsed once per archive and kept. Only safe on the thread
/// that owns @p dat.
std::optional<ArmorPreviewTextures> build_armor_preview(Gw2Dat& dat, uint32_t mft_index, const ModelPreview& model,
                                                        const std::vector<character::ManifestDye>& dyes);

/// Which piece of a race a mesh is worn as: two pieces can share a mesh and differ in all else (the coats of
/// outfits 59 and 64). Token 0: not known, the first piece with the mesh.
struct PieceOf {
    std::string race;     ///< the Composite race's name
    uint64_t token = 0;
    /// The wearer's skin colour, for the channel that takes it (composite::kSkinColorChannel); none: the first of the
    /// race's.
    std::optional<character::DyeShift> skin;
    bool colours_only = false;   ///< a quick look at its colors: reduced textures, no normal map, no layer for the skin
};

/// As build_armor_preview(), for any Composite part: the bare body, face, hair
/// and ears too, which samples the atlas the same way (the Character Creation
/// editor's base and head; ui/char_editor.h). @p skin colours the texels no dye mask
/// covers (a character's skin colour). @p body: the mesh of one of the race's bare body parts, whose
/// material tells a worn piece's skin from its own (0 = its paint on the face is left out). @p of says which
/// piece it is.
/// build_armor_preview() is unchanged.
std::optional<ArmorPreviewTextures> build_part_preview(Gw2Dat& dat, uint32_t mft_index, const ModelPreview& model,
                                                       const std::vector<character::ManifestDye>& dyes,
                                                       const std::optional<ColorMatrix>& skin = std::nullopt,
                                                       uint32_t body = 0, const PieceOf& of = {});

/// Points every material slot that samples the runtime atlas (reconstruction
/// diffuse/normal and the game shader's samplers) at @p tex, appended to the
/// model's textures. Idempotent: a model already carrying them is left alone.
/// The see-through surfaces that read the atlas are baked too, which can take a second; with @p later
/// they are not, and their materials are named there, for extract::make_surfaces() elsewhere.
void apply_armor_preview(ModelPreview& model, const ArmorPreviewTextures& tex, std::vector<uint32_t>* later = nullptr);

} // namespace castlemist::ripper

#endif // CASTLEMIST_RIPPER_ARMOR_PREVIEW_H
