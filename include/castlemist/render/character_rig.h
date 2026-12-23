#ifndef CASTLEMIST_RENDER_CHARACTER_RIG_H
#define CASTLEMIST_RENDER_CHARACTER_RIG_H

/// @file
/// @brief The Character Creation editor's slots and how an item pairs with the
///        character's rig: which character bone (socket) a held or stowed item
///        hangs from, and which of the item's own bones (grip) meets it.
///
/// Pure name logic, no bgfx and no archive: the Game 1:1 surface
/// (gw2bgfx_view.h) and the editor's controller both use it, and the tests
/// check it data-free. The pairs are the Character Ripper's
/// (ripper/assemble.cpp kRightHand / kLeftHand / kStow / kBackStow), so the
/// editor holds a weapon where the export puts it. The slot list and the
/// "equip a slot with a model, socket and grip" shape follow upstream
/// castlemist 2d56a6f (Ridwan Hidayatullah, MIT); see
/// docs/research/character-editor.md.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::render::character {

/// The editor's equipment slots, in the order the editor lists them.
enum class Slot : int {
    MainHand, OffHand, Shield, Back, Head, Hair, Face, Shoulders, Chest, Gloves, Legs, Boots, Outfit, Count
};
constexpr int kSlotCount = static_cast<int>(Slot::Count);

/// "Main hand", "Off hand", ... ; "" for Count.
const char* slot_label(Slot slot);

/// Main hand, off hand, shield and back: items that hang from one character
/// bone (a socket) rather than skinning to the whole rig.
bool is_socket_slot(Slot slot);

/// The slot a Composite FileData type fills (format/composite.h: 5 face, 6
/// hair, 8 boots, 9 coat, 10 gloves, 11 / 13 helm and aquatic helm, 12
/// leggings, 14 shoulders); Count for the bare-body parts (0..3), beards (4),
/// ears (7) and anything unknown. The table is upstream's componentSlot.
Slot slot_for_composite_type(unsigned type);

/// How an item in a socket slot is worn.
enum class Wield : int {
    Held,    ///< in the hand (main hand right, off hand and shield left)
    Stowed,  ///< on its holster: the back, as the export places a kit's spare weapons
};

/// One candidate pairing: the item's bone and the character's bone.
struct BonePair {
    std::string_view grip;    ///< on the item's own rig, e.g. "actionpoint:RGripHand"
    std::string_view socket;  ///< on the character's rig, e.g. "actionpoint:RightHand"
};

/// The pairs to try for @p slot worn @p wield, best first. Empty for a
/// non-socket slot. Held main hand: RGripHand -> RightHand, then LGripHand.
/// Held off hand: LGripHand -> LeftHand, then RGripHand -> LeftHand (off-hands
/// often carry only RGripHand). A shield: ShieldGrip / LGripHand -> LeftHand.
/// Stowed: RStowBack -> RHolsterBack, LStowBack -> LHolsterBack, CStowBack ->
/// CHolsterBack. Back items always stow on CHolsterBack.
std::vector<BonePair> bone_pairs(Slot slot, Wield wield);

/// Index of the bone named exactly @p name in @p bones, -1 if none (or an
/// empty name).
int find_bone(const std::vector<std::string>& bones, std::string_view name);

/// The outcome of pairing an item with the character.
struct Pairing {
    int socket = -1;  ///< index in the character's bones, -1 = none found
    int grip = -1;    ///< index in the item's bones, -1 = the item's origin
    /// "auto" (the first pair both rigs have), "socket only" (the character has
    /// a pair's socket but the item none of the grips: held at its origin),
    /// "manual" (an override named the bone), or "" when no socket was found.
    std::string how;
};

/// Pairs an item with the character; it failed when `how` is empty. A non-empty
/// @p socket_override / @p grip_override names the bone outright; an override
/// that names no bone fails (socket or grip -1), which the caller reports
/// rather than silently falling back. Without overrides the first pair
/// of bone_pairs() whose socket the character has wins, taking that pair's grip
/// when the item has it; the item's origin otherwise.
Pairing pair_bones(Slot slot, Wield wield, const std::vector<std::string>& character_bones,
                   const std::vector<std::string>& item_bones, std::string_view socket_override = {},
                   std::string_view grip_override = {});

/// Row-vector 4x4 (bx convention: v * M): the item's model space carried onto
/// the animated socket. @p inverse_grip is the grip bone's inverse bind (item
/// model space -> grip space), or null for the item's origin; @p socket_world
/// is the socket bone's posed model-space matrix. out = inverse_grip * socket_world.
void socket_matrix(const float* inverse_grip, const float socket_world[16], float out[16]);

} // namespace castlemist::render::character

#endif // CASTLEMIST_RENDER_CHARACTER_RIG_H
