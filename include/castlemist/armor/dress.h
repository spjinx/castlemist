#ifndef CASTLEMIST_ARMOR_DRESS_H
#define CASTLEMIST_ARMOR_DRESS_H

// The Character Ripper's "Dress up": a look (character/dress_store.h) put on a fetched
// character. Pure: skins come through DressSource, so tests need no archive.
//
// Threads: dress_source() reads the content map; use it on the UI thread or under the content
// map's reader guard, as set_assembly.h says.

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "castlemist/character/dress_store.h"
#include "castlemist/character/manifest.h"
#include "castlemist/character/resolver.h"
#include "castlemist/format/composite.h"
#include "castlemist/format/content_map.h"

namespace castlemist::armor {

struct DressSlot {
    const char* key;     ///< the manifest's name for it; "Outfit" for the outfit
    const char* label;
};
inline constexpr const char* kOutfitSlot = "Outfit";
/// The infusion's name in CharacterManifest::look_slots. No slot of its own: DressLook::infusion.
inline constexpr const char* kInfusionSlot = "Infusion";
/// The same for the guild emblem: DressLook::emblem.
inline constexpr const char* kEmblemSlot = "Emblem";
/// Every slot that can be dressed, in the page's order.
inline constexpr std::array<DressSlot, 14> kDressSlots = {{{"Helm", "Head"}, {"Shoulders", "Shoulders"}, {"Coat", "Chest"},
    {"Gloves", "Hands"}, {"Leggings", "Legs"}, {"Boots", "Feet"}, {"Backpack", "Back"}, {"WeaponA1", "Main hand"},
    {"WeaponA2", "Off hand"}, {"WeaponB1", "Main hand 2"}, {"WeaponB2", "Off hand 2"}, {"WeaponAquaticA", "Underwater"},
    {"WeaponAquaticB", "Underwater 2"}, {kOutfitSlot, "Outfit"}}};
const char* dress_label(std::string_view slot);

/// Whether a skin of this kind goes in @p slot. Any weight; land weapons by hand, spears, harpoon
/// guns and tridents under water (a spear is both).
bool fits_slot(std::string_view slot, const cmap::SkinFacts& facts);
/// A weapon that takes both hands.
bool two_handed(const cmap::SkinFacts& facts);

/// What is known of one skin.
struct DressSkin {
    std::string name;
    cmap::SkinFacts facts;
    uint64_t token = 0;
    std::vector<uint32_t> files;               ///< the model first
    std::array<uint32_t, 4> default_dyes{};    ///< dye ids, 0 = none
};

struct DressSource {
    const composite::Composite* comp = nullptr;
    const character::AssetLookup* assets = nullptr;   ///< outfits, back items' dyes
    std::function<std::optional<DressSkin>(uint32_t)> skin;
    std::function<std::string(uint32_t)> outfit_name;
    std::function<std::string(uint32_t)> infusion_name;   ///< by item id
    /// A dye on a channel (0..3) for a material (index into ripper::kDyeMaterials); none when it is not known.
    std::function<std::optional<character::ManifestDye>(uint32_t, int, int)> dye;
};
/// Over the loaded content map. @p name: a name by cmap content type and id, may be empty.
DressSource dress_source(const composite::Composite* comp, std::function<std::string(uint32_t, uint32_t)> name = {});

/// The piece @p worn has in @p slot, null when none or nothing to show.
const character::ManifestPiece* worn_piece(const character::CharacterManifest& worn, std::string_view slot);

/// @name Changing a look. A change back to what is worn is no change.
/// @{
/// Puts @p skin on (0: takes the slot off). Dyes picked for the slot stay. With a two-handed
/// weapon the other hand of the set is emptied, and the other way round.
void pick_skin(character::DressLook& look, const character::CharacterManifest& worn, std::string_view slot, uint32_t skin,
               const DressSource& source);
/// @p color: a dye id, character::kDyeOwnColor for the skin's own dye.
void pick_dye(character::DressLook& look, const character::CharacterManifest& worn, std::string_view slot, int channel,
              uint32_t color);
/// The other hand of a weapon set comes back too where the change in @p slot had emptied it, or
/// where it leaves no room for the worn weapon.
void reset_slot(character::DressLook& look, const character::CharacterManifest& worn, std::string_view slot,
                const DressSource& source);
/// @}

struct Dressed {
    character::CharacterManifest manifest;     ///< as given when the look is empty
    /// What of the look is not there, each a short sentence; the worn piece stays on.
    std::vector<std::string> notes;
    /// The outfit's pieces, also in `manifest`; the armor under them is in `under`.
    std::vector<character::ManifestPiece> outfit;
    /// The pieces before the outfit went on.
    character::CharacterManifest under;
};
/// @p worn in @p look. @p name goes into the manifest (character::CharacterManifest::look).
Dressed dress(const character::CharacterManifest& worn, const character::DressLook& look, const DressSource& source,
              const std::string& name = {});

}  // namespace castlemist::armor

#endif  // CASTLEMIST_ARMOR_DRESS_H
