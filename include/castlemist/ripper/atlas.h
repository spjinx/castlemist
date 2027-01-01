#ifndef CASTLEMIST_RIPPER_ATLAS_H
#define CASTLEMIST_RIPPER_ATLAS_H

// The character atlas: GW2 composites every armor piece's textures into one
// 1024x1024 image, each into its own blit rect, and armor UVs address that
// atlas directly. A piece texture is drawn at 2x, anchored at its rect's
// top-left and clipped to the rect (docs/research/gw2-armor-skins-and-dyes.md
// section 3). For a standalone piece export we cut that block back out and
// remap the UVs to it.

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "castlemist/format/composite.h"

namespace castlemist::ripper {

constexpr float kAtlasSize = 1024.0f;

struct ImageRgba {
    int w = 0, h = 0;
    std::vector<uint8_t> px;  // w*h RGBA8
};

/// The rect of `set` containing the UV box (atlas px, 2 px tolerance), or nullopt.
std::optional<composite::BlitRect> piece_rect(const composite::BlitRectSet& set, float umin, float vmin, float umax,
                                              float vmax);

/// A UV coordinate folded into [0,1] the way the game's repeat sampler sees it.
/// GW2 mirrors a garment's halves by shifting one half's UVs by -1 (Angler Vest:
/// u from -0.99 to 0.37), so raw UVs fall outside every atlas rect. Values
/// already in [0,1] -- including a rect's 1.0 edge -- are returned unchanged.
float wrap_uv(float u);

/// One mesh, as rect selection sees it: its UV box, vertex count, and whether
/// its material is the body `Skin` (which samples the body texture, not the armor).
struct MeshUvInfo {
    float umin = 0, vmin = 0, umax = 0, vmax = 0;
    size_t verts = 0;
    bool skin = false;
};

/// The piece's rect: among non-Skin meshes whose UV box fits a rect, the rect
/// holding the most vertices. nullopt when none fits.
std::optional<composite::BlitRect> choose_armor_rect(const composite::BlitRectSet& set,
                                                     const std::vector<MeshUvInfo>& meshes);

/// The block of `tex` the rect shows: its top-left (rect width / scale) x
/// (rect height / scale) texels, transparent where `tex` is smaller. `scale` is
/// atlas pixels per texel: 2 for the usual reduced texture, 1 for a
/// full-resolution copy.
ImageRgba crop_piece(const ImageRgba& tex, const composite::BlitRect& rect, float scale = 2.0f);

/// Nearest-neighbour resize (dye masks that come at another resolution than
/// the base texture are brought to its size rather than dropped).
ImageRgba resize_nearest(const ImageRgba& src, int w, int h);

/// Bilinear resize (bringing a base texture up to its sharper dye masks' size).
ImageRgba resize_bilinear(const ImageRgba& src, int w, int h);

/// Where one part's texture lands in the full character atlas: the rects its
/// UV points fall in, and the anchor (their common top-left) the texture is
/// drawn from at 2x.
struct AtlasRegion {
    std::vector<composite::BlitRect> rects;
    uint32_t ax = 0, ay = 0;
};

/// The rects of `set` containing the (already wrapped) UV points, ignoring
/// rects hit by fewer than 1% of them (stray vertices). With `seam_px` > 0
/// (the character's face and body parts: kSeamPx): most-hit rect first, and a
/// further rect counts only its points more than `seam_px` from the rects
/// already taken (seam vertices on or just past a border). With 0 every rect
/// past the 1% counts, so a piece exported alone keeps a thin strip it really
/// has. Anchor = their top-left. Empty when no rect is hit.
AtlasRegion region_for(const composite::BlitRectSet& set, const std::vector<std::pair<float, float>>& uvs,
                       float seam_px = 0.0f);

/// region_for's seam distance for the character's own parts (face, hair, body).
inline constexpr float kSeamPx = 8.0f;

/// Where a texture `w` x `h` atlas pixels big starts for rects anchored at
/// (x, y): there, moved back as far as it takes to stay inside the atlas -- a
/// texture bigger than its rects is laid out for a larger block (Baggy Cargo
/// Pants: 512 wide for rects from x 640; Devout Gloves: the whole atlas for a
/// 128 px rect).
void fit_anchor(uint32_t& x, uint32_t& y, float w, float h);

/// The alpha from which armor is solid: its shaders cut `saturate(2a) < 0.5` away and read the shine from the
/// upper half, so solid cloth is 128 and no half-clear layer (2026-12-22: 2,512 pieces with skin under them).
inline constexpr uint8_t kSolidAlpha = 64;

/// How a part's texture meets what is already in the atlas.
enum class BlitMode {
    Replace,  // copy RGBA (armor and body: their alpha is a cut-out)
    Over,     // blend RGB by the texture's alpha, alpha = the larger of the two
              // (hair and scalp layers painted over the face, as the game
              // composites them; strands outside the face keep their coverage)
    Colour,   // blend RGB by the texture's alpha, the atlas keeps its own (paint on skin in view: a mask changes
              // colour, never alpha)
    Cutout,   // copy RGBA where the texture is solid, leave the rest (armor over the skin)
    Add,      // add RGB, alpha = the larger of the two (glow layers summing)
};

/// Draws `tex` into the atlas from the region's anchor at `scale` atlas pixels
/// per texel (2 = the usual reduced texture, 1 = a full-resolution copy),
/// bilinearly filtered, writing only pixels inside the region's rects.
void blit(ImageRgba& atlas, const ImageRgba& tex, const AtlasRegion& region, float scale = 2.0f,
          BlitMode mode = BlitMode::Replace);

/// The blit set's slots, in rectIndex order (measured on every playable race and all five blit sets, 2026-12-20:
/// docs/research/gw2-armor-atlas.md). The two overlap slots hold the second mesh (mesh_overlap) of boots and
/// gloves: the boot top and the glove's forearm ("Glovearms" on ArenaNet's UV sheet). Helm and hair share one rect;
/// Human and Norn ear geometry samples the face slot, other races' ears the ears/beard slot.
constexpr size_t kCoatSlot = 0;
constexpr size_t kLeggingsSlot = 1;
constexpr size_t kBootsOverlapSlot = 2;
constexpr size_t kBootsSlot = 3;
constexpr size_t kGlovesSlot = 4;
constexpr size_t kGlovesOverlapSlot = 5;
constexpr size_t kHelmSlot = 6;
constexpr size_t kAquaticHelmSlot = 7;
constexpr size_t kShouldersSlot = 8;
constexpr size_t kFaceSlot = 9;
constexpr size_t kHairSlot = 10;
constexpr size_t kBeardSlot = 11;  // ears / beard (and some female hair)
constexpr size_t kChestSkinSlot = 12;
constexpr size_t kFeetSkinSlot = 13;
constexpr size_t kHandsSkinSlot = 14;
constexpr size_t kLegsSkinSlot = 15;
constexpr size_t kSlotCount = 16;

/// A display name for slot `slot` ("coat", "glove overlap", ...); nullptr past the last slot.
const char* atlas_slot_name(size_t slot);
/// fileData skinFlags / hideFlags bits (same layout: 9 face, 10 hair, 11 chest, 12 feet, 13 hands, 14 legs).
constexpr uint32_t kSkinFlagFace = 0x200;
constexpr uint32_t kHideFlagHair = 0x400;
/// The bare chest; the feet, the hands and the legs follow.
constexpr uint32_t kHideFlagChest = 0x800;
/// The second mesh of the boots (the shaft) and of the gloves (the cuff), the ears, and the beard: a worn piece with
/// one of these leaves that mesh out (read in the client's composite code).
constexpr uint32_t kHideFlagBootShaft = 1u << 2;
constexpr uint32_t kHideFlagGloveCuff = 1u << 5;
constexpr uint32_t kHideFlagEars = 1u << 15;
constexpr uint32_t kHideFlagBeard = 1u << 17;
/// The bit that leaves out the second mesh of a piece of composite type @p type; 0 for a type without one.
constexpr uint32_t overlap_hide_flag(uint8_t type) {
    return type == 8 ? kHideFlagBootShaft : type == 10 ? kHideFlagGloveCuff : 0u;
}

/// The bit that leaves out a whole piece of composite type @p type; 0 for a type that is not worn.
constexpr uint32_t own_hide_flag(uint8_t type) {
    switch (type) {
        case 9: return 1u << 0;    // coat
        case 12: return 1u << 1;   // leggings
        case 8: return 1u << 3;    // boots
        case 10: return 1u << 4;   // gloves
        case 11: return 1u << 6;   // helm
        case 13: return 1u << 7;   // headgear that leaves the hair
        case 14: return 1u << 8;   // shoulders
        default: return 0;
    }
}

/// What a worn piece says about the rest: its composite type and its hideFlags.
struct WornFlags {
    uint8_t type = 0;
    uint32_t hide_flags = 0;
};

/// Which of @p worn hide something, in the game's order (coat, leggings, boots, gloves, helm, shoulders, other
/// headgear): a piece an earlier one hides adds nothing. Places in @p worn.
/// docs/research/gw2-engine-body-and-gear.md section 3.
std::vector<size_t> hiding_order(const std::vector<WornFlags>& worn);

/// The hideFlags of all of @p worn joined that way: a bare hand is drawn unless kHideFlagChest << 2 is in it.
uint32_t joined_hide_flags(const std::vector<WornFlags>& worn);

/// The rects of slot `slot`: rect_index holds each slot's first rect, then the rect count. Empty when out of range.
std::vector<composite::BlitRect> slot_rects(const composite::BlitRectSet& set, size_t slot);

constexpr size_t kNoSlot = static_cast<size_t>(-1);

/// The slots a composite piece type owns (2026-11-02, from the Mad Prince's textures; 2026-12-20 measured on the
/// mesh UVs of every race): 9 coat -> 0, 12 leggings -> 1, 8 boots -> 2 (overlap mesh), 3, 10 gloves -> 4,
/// 5 (overlap mesh), 11 helm -> 6, 13 aquatic helm -> 7, 14 shoulders -> 8. Empty for any other type.
/// Boots and gloves without an overlap mesh (`has_overlap` false) do not have its slot (2, 5).
std::vector<size_t> armor_slots(uint8_t type, bool has_overlap = true);

/// The slot a hideFlags / skinFlags bit names: bits 0..10 are slots 0..10, 11..14 the chest / feet / hands /
/// legs skin (slots 12..15), 16 the ears/beard slot (11).
/// Bit 17 hides the beard's mesh and bit 15 the ears' (2,999 of 4,941 helms), without naming an atlas slot.
/// kNoSlot for any other bit.
size_t flag_slot(int bit);

/// Face, ears/beard and the bare body: slots a piece can paint as skin.
bool is_skin_slot(size_t slot);

/// `rects` of `set`, those outside the skin slots first, then those in one.
std::pair<std::vector<composite::BlitRect>, std::vector<composite::BlitRect>> split_skin(
    const std::vector<composite::BlitRect>& rects, const composite::BlitRectSet& set);

struct PieceRegions {
    AtlasRegion paint;  // drawn as the piece draws (its own slots and the ones its hideFlags take)
    AtlasRegion skin;   // drawn through its cut mask
    AtlasRegion over;   // skin only its hideFlags name: drawn over it where it is solid (BlitMode::Cutout)
    bool placed = false;  // laid out by its slots (its regions can still be empty: every slot it names lost)
};

/// Where a piece's texture goes by the blit set: laid out from the top-left of every slot it names -- its own,
/// the ones its hideFlags take and the skin its hide / skinFlags name -- it paints its own slots and the slots
/// its hideFlags take, less `lost` (taken by another piece); the skin its skinFlags name, which shows the
/// character's own, through its cut mask (`skin`), and skin its hideFlags alone name where it is solid (`over`). Not
/// `placed`, and all three empty, when the set has no rectIndex, the type is not armour, or a `tw` x `th` texture
/// at `scale` does not reach every rect: such a piece goes by its UVs (region_for), less the lost slots
/// (drop_lost_slots).
/// Boots and gloves without an overlap mesh (`has_overlap` false) do not have its slot (2, 5): their textures
/// start at the others' corner. Measured 2026-12-22 on 169 such pieces of the ten races, all of them.
PieceRegions piece_regions(const composite::BlitRectSet& set, uint8_t type, uint32_t hide_flags, uint32_t skin_flags,
                           const std::vector<size_t>& lost, int tw, int th, float scale, bool has_overlap = true);

/// Takes the slots other pieces have (`lost`) out of a UV-placed piece's region, keeping its anchor. A rect
/// that is also one of the piece's own slots, not lost, stays (helm and hair share one). Everything goes when
/// every own slot of the armor `type` is lost: the piece is hidden and paints nothing. `has_overlap` as in
/// piece_regions(): without it the overlap slot is not the piece's own.
void drop_lost_slots(AtlasRegion& region, const composite::BlitRectSet& set, uint8_t type,
                     const std::vector<size_t>& lost, bool has_overlap = true);

/// `region` split into its rects that are the face slot's and the rest; both keep its anchor.
std::pair<AtlasRegion, AtlasRegion> split_face(const AtlasRegion& region, const composite::BlitRectSet& set);

/// Seals the seams of a baked atlas: for `rings` passes, every texel `used` marks 0 that touches a used (or
/// already sealed) texel takes the average colour and alpha of those neighbours. `used` is one byte per texel.
void seal_seams(ImageRgba& img, const std::vector<uint8_t>& used, int rings);

/// `tex` with its alpha replaced by `mask`'s red (nearest-resized to `tex` when the sizes differ).
ImageRgba with_mask_alpha(const ImageRgba& tex, const ImageRgba& mask);

/// Atlas UV -> UV within the cropped block: u' = (u*1024 - x0) / (x1 - x0), same for v.
void remap_uv(float& u, float& v, const composite::BlitRect& rect);

} // namespace castlemist::ripper

#endif // CASTLEMIST_RIPPER_ATLAS_H
