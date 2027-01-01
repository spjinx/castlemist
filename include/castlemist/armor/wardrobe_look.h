#ifndef CASTLEMIST_ARMOR_WARDROBE_LOOK_H
#define CASTLEMIST_ARMOR_WARDROBE_LOOK_H

// A wardrobe template link (chat::LookLink) as what a character wears, and the way back. The link has
// 15 slots, four dyes for eight of them, and which are hidden. It has no race, gender, face or body:
// those come from the character it goes on.
//
// The link's dye k is dye channel k of the piece: docs/research/gw2-chat-links.md says how that is proven.
//
// Pure: skins come through DressSource (armor/dress.h, with its rules for threads).

#include <array>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/armor/dress.h"
#include "castlemist/character/manifest.h"
#include "castlemist/format/chat_link.h"

namespace castlemist::armor {

/// The slots of a wardrobe link by their place in it, as the manifest names them.
inline constexpr std::array<const char*, 15> kWardrobeSlots = {"HelmAquatic", "Backpack", "Coat", "Boots", "Gloves", "Helm",
    "Leggings", "Shoulders", kOutfitSlot, "WeaponAquaticA", "WeaponAquaticB", "WeaponA1", "WeaponA2", "WeaponB1", "WeaponB2"};

/// A slot's name inside a sentence: "helm"; "" for no slot of a wardrobe link.
std::string wardrobe_word(std::string_view slot);

/// Whether the game lets a player hide what is in @p slot. The chest, the leggings and the boots always show.
bool can_hide(std::string_view slot);

struct WardrobeLook {
    character::CharacterManifest manifest;   ///< the body's, with the link's pieces; the hidden ones too
    character::WornOutfit outfit;            ///< over them, with its dyes, and which pieces are hidden
    int set = 1;                             ///< the weapon set in the hands
    std::vector<std::string> left_out;       ///< what could not go on, a short sentence each
    std::vector<std::string> hidden;         ///< "helm"
    std::vector<std::string> not_shown;      ///< in the link, but Character Creation has no place for it: "the breather"
    std::string words() const;          ///< for people: what did not go on, or does not show
    std::string hidden_words() const;   ///< "Hidden: helm and shoulders."; "" for none
};

/// @p link on @p body: its race, gender and infusion stay, its pieces go. All its weapon sets are there, by the
/// manifest's names; set 1 is held, or set 2 when set 1 is empty.
WardrobeLook wear_wardrobe_link(const chat::LookLink& link, const character::CharacterManifest& body, const DressSource& source);

/// What @p worn (each piece with its skin id) and @p outfit are as a link. @p opened: the link the look came
/// from. What Character Creation does not show, and what this race cannot wear, stays as it is there; and so
/// do the numbers of a piece nobody changed.
/// @p left_out gets the label of each piece whose skin does not fit in a link.
chat::LookLink wardrobe_link_of(const character::CharacterManifest& worn, const character::WornOutfit& outfit,
                                const chat::LookLink* opened, const DressSource& source, std::vector<std::string>* left_out = nullptr);

}  // namespace castlemist::armor

#endif  // CASTLEMIST_ARMOR_WARDROBE_LOOK_H
