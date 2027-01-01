#ifndef CASTLEMIST_ARMOR_NPC_LOOK_H
#define CASTLEMIST_ARMOR_NPC_LOOK_H

// An NPC's clothes on a player's character, of any race. An NPC names its pieces by their Composite token,
// its dyes by the color shift alone. Here they get the player's skin and dye with the same numbers, where
// there is one; the rest goes on as it is and is named.
//
// Pure: skins come through DressSource (armor/dress.h, with its rules for threads).

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "castlemist/armor/dress.h"
#include "castlemist/character/manifest.h"

namespace castlemist::armor {

/// What players have: which skins are a piece of the Composite file, and all dyes.
struct PieceIndex {
    std::map<uint64_t, std::vector<uint32_t>> skins;     ///< by token; without the pieces of outfits
    std::map<uint64_t, std::vector<uint32_t>> outfits;   ///< by token, the outfits it is a piece of
    struct Dye {
        uint32_t id = 0;
        std::array<character::DyeShift, 4> shifts{};     ///< by material (ripper::kDyeMaterials)
    };
    std::vector<Dye> dyes;
    std::array<uint8_t, 3> dyed{128, 26, 26};            ///< the color the shifts are made for
};
/// Over the loaded content map.
PieceIndex piece_index();

/// The skin a player wears @p piece as, 0 when there is none: by its token, for its slot.
uint32_t player_skin(const character::ManifestPiece& piece, const PieceIndex& index, const DressSource& source);
/// The dye with this shift on @p material (an NPC keeps it in bytes); 0 for a color that is no dye.
uint32_t same_dye(const character::DyeShift& shift, int material, const PieceIndex& index);
/// The dye that looks most like it.
uint32_t nearest_dye(const character::DyeShift& shift, int material, const PieceIndex& index);

struct NpcLookWorn {
    character::CharacterManifest manifest;            ///< the body's, in the NPC's clothes
    character::WornOutfit outfit;                     ///< where the clothes are a whole outfit
    std::vector<std::string> left_out;                ///< what could not go on, a short sentence each
    std::vector<std::string> npc_only;                ///< on, but no player has it: "helm (same shape as Seer Mask)"
    std::vector<std::string> of_outfits;              ///< on, but players only have it in an outfit: "chest (Jungle Explorer Outfit)"
    std::vector<character::ManifestPiece> kept;       ///< what this race has no model of, for another one
    std::string words() const;                        ///< all of it, for people; "" for nothing to say
};

/// The clothes of @p npc (npc::npc_assembly's manifest) on @p body: its race, gender and infusion stay, its pieces go.
NpcLookWorn wear_npc_look(const character::CharacterManifest& npc, const character::CharacterManifest& body,
                          const PieceIndex& index, const DressSource& source);

/// What a character wears on one of another race. @p kept: what the last race had no model of; it goes on
/// where the slot is free.
NpcLookWorn wear_on_race(const character::CharacterManifest& worn, const character::WornOutfit& outfit,
                         const std::vector<character::ManifestPiece>& kept, const character::CharacterManifest& body,
                         const PieceIndex& index, const DressSource& source);

/// Gives each dye of @p worn and @p outfit that is only a color the dye most like it, for a link.
/// Whether there was one.
bool name_dyes(character::CharacterManifest& worn, character::WornOutfit& outfit, const PieceIndex& index, const DressSource& source);

}  // namespace castlemist::armor

#endif  // CASTLEMIST_ARMOR_NPC_LOOK_H
