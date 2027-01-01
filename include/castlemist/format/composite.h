#ifndef CASTLEMIST_FORMAT_COMPOSITE_H
#define CASTLEMIST_FORMAT_COMPOSITE_H

// The character Composite file (packfile container "cmpc", chunk "comp" v19 =
// PackCompositeV20) -- how GW2 dresses a character. Per race/gender it maps an
// armor appearance token (a skin's u64, see content_map.h's
// skin_token()) to that race's model, its dyeable diffuse, normal map, the four
// per-channel dye masks and a cut mask; and it lists the 1024x1024 character
// atlas rects ("blit rects") the armor textures are composited into.
//
// Layout and every measured fact: docs/research/gw2-armor-skins-and-dyes.md.
// The generic struct-template parser misreads this file: in 64-bit packfiles a
// fileref is an 8-byte self-relative pointer, not a 4-byte value.

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace castlemist::composite {

struct BlitRect {
    uint32_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // atlas pixels, [x0,x1) x [y0,y1)
};

struct BlitRectSet {
    std::string name;  // "ArmorHeavy", "ArmorLight", "ArmorCharrHeavy", ...
    uint32_t width = 0, height = 0;
    std::vector<BlitRect> rects;
    std::vector<uint8_t> rect_index;  // rectIndex: each of the 16 slots' first rect, then the rect count
                                      // (slot names: ripper/atlas.h, docs/research/gw2-armor-atlas.md)
};

/// One appearance component for one race/gender. fileIds are 0 when unset.
/// CompositeFileData::flags: the first dye channel takes the character's skin colour and is no dye button (bark and
/// leaves of Sylvari armor, Sylvari hair; docs/research/gw2-engine-body-and-gear.md section 1).
constexpr uint8_t kSkinColorChannel = 2;

struct CompositeFileData {
    uint64_t token = 0;
    uint8_t type = 0;  // piece kind: 8 boots, 9 coat, 10 gloves, 11 helm, 12 leggings, 13 aquatic helm, 14 shoulders
    uint8_t flags = 0;
    uint64_t anim_role_override = 0;
    uint32_t mesh_base = 0, mesh_overlap = 0;
    std::array<uint32_t, 4> mask_dye{};  // dye channel 1..4 masks
    uint32_t mask_cut = 0, texture_base = 0, texture_normal = 0;
    uint32_t dye_flags = 0, hide_flags = 0, skin_flags = 0;
    uint8_t blit_set = 0;  // index into Composite::blit_sets

    /// Whether dye channel @p c (0-3) is the player's to dye: it has a mask, and does not take the skin colour.
    bool offers_dye(size_t c) const { return c < 4 && mask_dye[c] && !(c == 0 && (flags & kSkinColorChannel)); }
};

/// One record of a physique / face preset group (53 bytes, packed): the bone
/// it moves (5-bit packed name, e.g. "claviclel", "spine2", "kneel"), a flag
/// byte, the slider range and 9 floats of deltas.
struct BoneScaleSub {
    uint64_t bone = 0;
    uint8_t flag = 0;
    float max = 0, min = 0;
    std::array<float, 9> values{};
    bool operator==(const BoneScaleSub&) const = default;
};
/// A scale group of a preset (chest, hips, shoulders, legs, ... -- 5-bit packed
/// names), its weight and its records.
struct BoneScaleGroup {
    uint64_t token = 0;
    float weight = 0;
    std::vector<BoneScaleSub> subs;
    bool operator==(const BoneScaleGroup&) const = default;
};
struct MorphWeight {
    uint64_t name = 0;
    float value = 0;
    bool operator==(const MorphWeight&) const = default;
};

/// A physique (bodyBoneScales) or face (faceBoneScales) preset.
struct BoneScalePreset {
    std::vector<BoneScaleGroup> groups;
    std::vector<MorphWeight> morph_weights;
    bool operator==(const BoneScalePreset&) const = default;
};

/// A variant colour (PackCompositeColorV20): five bytes.
struct VariantColor {
    uint8_t brightness = 0, contrast = 0, hue = 0, saturation = 0, lightness = 0;
};
struct VariantComponent {
    uint64_t token = 0;  // a FileData / face / hair / ears / beard token
    std::array<VariantColor, 4> colors{};
};
/// A race's variant: an NPC look preset (token = the look name, 5-bit packed).
struct CompositeVariant {
    uint64_t token = 0;
    uint32_t bone_scale_index = 0;   // into Composite::bone_scales; 0xFFFFFFFF = none
    std::vector<VariantComponent> components;
    VariantColor eye, hair, hair2, pattern, skin;
    uint32_t skin_index = 0, skin_style = 0;
};

struct AnimOverride {
    uint64_t anim_role = 0;
    uint32_t file_id = 0;
};

struct CompositeRace {
    std::string name;  // "SylvariFemale" = API race + gender; also NPC variants ("CreatureCM", ...)
    uint64_t name_token = 0, base_head_token = 0;
    uint32_t flags = 0, type = 0;
    uint32_t skeleton_file = 0;
    std::unordered_map<uint64_t, CompositeFileData> file_data;  // keyed by token
    /// Every FileData entry in file order. A token can repeat (some races name a
    /// few parts twice); `file_data` keeps the first entry of each token.
    std::vector<CompositeFileData> file_data_entries;
    /// Bare-body sets: {chest, feet, hands, legs} tokens into file_data (types 0-3).
    std::vector<std::array<uint64_t, 4>> skin_styles;
    std::vector<uint64_t> faces;        // type 5 entries (face + eyes)
    std::vector<uint64_t> hair_styles;  // type 6 entries
    std::vector<uint64_t> ears;         // type 7 entries
    std::vector<uint64_t> beards;       // type 4 entries
    std::string eye_color_palette, hair_color_palette, skin_color_palette, skin_pattern_palette;
    /// Skin patterns (sylvari patterns, norn tattoos, ...): per pattern one
    /// greyscale mask fileId per bare part, each in that part's own texture
    /// space -- {chest, face, feet, hands, legs, ears}.
    std::vector<std::array<uint32_t, 6>> skin_patterns;
    /// Physiques (the character creator's body types) and face presets.
    std::vector<BoneScalePreset> body_bone_scales, face_bone_scales;
    std::vector<std::string> body_bone_scale_files;  // template fileName strings
    /// NPC look presets (raceSexData[].variants) and the race token they refer to.
    uint64_t variant_ref_race = 0;
    std::vector<CompositeVariant> variants;
    std::vector<AnimOverride> anim_overrides;
};

/// The undergarments every race wears where it has no armor: FileData named
/// "underwearic" (coat slot, type 9: the top -- females only) and "underwearil"
/// (leggings slot, type 12: the bottom), the same tokens in every race. A
/// FileData token is its name 5-bit packed (a = 1 ... z = 26, first letter in
/// the low bits): bare-body parts are "skinbc" / "skinbf" / "skinbh" / "skinbl".
constexpr uint64_t kUndergarmentTopToken = 0x000D32096F2291D5ull;
constexpr uint64_t kUndergarmentBottomToken = 0x003132096F2291D5ull;

struct Composite {
    unsigned chunk_version = 0;   ///< the "comp" chunk's version (19)
    unsigned config_version = 0;  ///< PackCompositeV20::configVersion (u16 at root +48)
    /// PackCompositeV20::armorColorIds; empty when that array does not read.
    std::vector<uint32_t> armor_color_ids;
    /// PackCompositeV20::boneScales: the bone scale presets every race shares
    /// (same record as a race's physiques); empty when that array does not read.
    std::vector<BoneScalePreset> bone_scales;
    std::vector<BlitRectSet> blit_sets;
    std::vector<CompositeRace> races;
    const CompositeRace* race(std::string_view name) const;
    /// The race @p of takes the pieces it lacks from (variantRefRace: CharrFemale -> CharrMale), or null.
    const CompositeRace* shared_race(const CompositeRace& of) const;
    /// The piece @p race wears for a token: its own, else the shared race's; null when neither has one.
    const CompositeFileData* piece(const CompositeRace& race, uint64_t token) const;
};

/// Parses the decompressed Composite packfile. nullopt if it isn't one or any
/// pointer/array falls outside the buffer.
std::optional<Composite> parse_composite(std::span<const uint8_t> decompressed, std::string* error = nullptr);

} // namespace castlemist::composite

#endif // CASTLEMIST_FORMAT_COMPOSITE_H
