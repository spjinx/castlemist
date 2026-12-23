/// @file
/// @brief The Character Creation editor's bone pairing (render/character_rig.h):
///        which character bone a held, dual or stowed item hangs from, which of
///        its own bones meets it, manual overrides, and the socket matrix.

#include "test_framework.h"

#include "castlemist/render/character_rig.h"

#include <string>
#include <vector>

namespace ch = castlemist::render::character;
using ch::Slot;
using ch::Wield;

namespace {

const std::vector<std::string> kCharacter = {"bone:root",
                                             "bone:WristR",
                                             "actionpoint:LeftHand",
                                             "actionpoint:RightHand",
                                             "actionpoint:RHolsterBack",
                                             "actionpoint:CHolsterBack"};

} // namespace

CM_TEST(character_rig, slots_and_composite_types) {
    CHECK_EQ(std::string(ch::slot_label(Slot::MainHand)), std::string("Main hand"));
    CHECK_EQ(std::string(ch::slot_label(Slot::Outfit)), std::string("Outfit"));
    CHECK_EQ(std::string(ch::slot_label(Slot::Count)), std::string(""));
    CHECK(ch::is_socket_slot(Slot::Back));
    CHECK_FALSE(ch::is_socket_slot(Slot::Chest));
    CHECK(ch::slot_for_composite_type(9) == Slot::Chest);
    CHECK(ch::slot_for_composite_type(11) == Slot::Head);
    CHECK(ch::slot_for_composite_type(13) == Slot::Head);  // aquatic helm
    CHECK(ch::slot_for_composite_type(14) == Slot::Shoulders);
    CHECK(ch::slot_for_composite_type(5) == Slot::Face);
    for (unsigned bare : {0u, 1u, 2u, 3u, 4u, 7u, 15u, 255u}) CHECK(ch::slot_for_composite_type(bare) == Slot::Count);
}

// Held main hand: the right grip into the right hand.
CM_TEST(character_rig, held_main_hand_pairs_right_grip_with_right_hand) {
    const std::vector<std::string> sword = {"bone:root", "actionpoint:LGripHand", "actionpoint:RGripHand"};
    const ch::Pairing p = ch::pair_bones(Slot::MainHand, Wield::Held, kCharacter, sword);
    CHECK_EQ(p.socket, 3);
    CHECK_EQ(p.grip, 2);
    CHECK_EQ(p.how, std::string("auto"));
}

// Dual: the same weapon in the off hand takes the left grip into the left hand, and an
// off-hand with only a right grip still goes into the left hand.
CM_TEST(character_rig, dual_off_hand_pairs_left_and_falls_back_to_right_grip) {
    const std::vector<std::string> both = {"actionpoint:RGripHand", "actionpoint:LGripHand"};
    ch::Pairing p = ch::pair_bones(Slot::OffHand, Wield::Held, kCharacter, both);
    CHECK_EQ(p.socket, 2);
    CHECK_EQ(p.grip, 1);
    const std::vector<std::string> right_only = {"actionpoint:RGripHand"};
    p = ch::pair_bones(Slot::OffHand, Wield::Held, kCharacter, right_only);
    CHECK_EQ(p.socket, 2);
    CHECK_EQ(p.grip, 0);
    CHECK_EQ(p.how, std::string("auto"));
}

// An item with none of the grips is held at its origin; a rig with none of the sockets fails.
CM_TEST(character_rig, origin_when_no_grip_and_failure_when_no_socket) {
    const std::vector<std::string> bare = {"bone:root"};
    ch::Pairing p = ch::pair_bones(Slot::MainHand, Wield::Held, kCharacter, bare);
    CHECK_EQ(p.socket, 3);
    CHECK_EQ(p.grip, -1);
    CHECK_EQ(p.how, std::string("socket only"));
    p = ch::pair_bones(Slot::MainHand, Wield::Held, {"bone:root"}, bare);
    CHECK_EQ(p.socket, -1);
    CHECK(p.how.empty());
    CHECK(ch::pair_bones(Slot::Chest, Wield::Held, kCharacter, bare).how.empty());  // not a socket slot
}

// Stowed and back items go to the holsters, the right one first.
CM_TEST(character_rig, stowed_and_back_items_use_holsters) {
    const std::vector<std::string> greatsword = {"actionpoint:RGripHand", "actionpoint:RStowBack"};
    ch::Pairing p = ch::pair_bones(Slot::MainHand, Wield::Stowed, kCharacter, greatsword);
    CHECK_EQ(p.socket, 4);
    CHECK_EQ(p.grip, 1);
    const std::vector<std::string> cape = {"actionpoint:CStowBack"};
    p = ch::pair_bones(Slot::Back, Wield::Held, kCharacter, cape);
    CHECK_EQ(p.socket, 5);
    CHECK_EQ(p.grip, 0);
}

// Manual overrides name the bones outright and never fall back silently.
CM_TEST(character_rig, manual_overrides) {
    const std::vector<std::string> sword = {"actionpoint:RGripHand", "bone:Blade"};
    ch::Pairing p = ch::pair_bones(Slot::MainHand, Wield::Held, kCharacter, sword, "bone:WristR");
    CHECK_EQ(p.socket, 1);
    CHECK_EQ(p.grip, 0);  // the automatic grip stays
    CHECK_EQ(p.how, std::string("manual"));
    p = ch::pair_bones(Slot::MainHand, Wield::Held, kCharacter, sword, "", "bone:Blade");
    CHECK_EQ(p.socket, 3);
    CHECK_EQ(p.grip, 1);
    CHECK_EQ(p.how, std::string("manual"));
    p = ch::pair_bones(Slot::MainHand, Wield::Held, kCharacter, sword, "bone:Nope");
    CHECK_EQ(p.socket, -1);
    CHECK(p.how.empty());
    p = ch::pair_bones(Slot::MainHand, Wield::Held, kCharacter, sword, "", "bone:Nope");
    CHECK_EQ(p.grip, -1);
    CHECK(p.how.empty());
}

// The grip lands on the socket, even in bind pose: grip point * inverse grip * socket = socket.
CM_TEST(character_rig, socket_matrix_puts_grip_on_socket) {
    // Socket: rotated 90 degrees about Z, at (10, 20, 30); row-vector convention.
    const float socket[16] = {0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 10, 20, 30, 1};
    // Grip bone bound at (2, 4, 1): its inverse bind translates by -(2, 4, 1).
    const float inverse_grip[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -2, -4, -1, 1};
    float m[16];
    ch::socket_matrix(inverse_grip, socket, m);
    for (int c = 0; c < 3; ++c) CHECK_NEAR(2 * m[c] + 4 * m[4 + c] + 1 * m[8 + c] + m[12 + c], socket[12 + c], 1e-5);
    ch::socket_matrix(nullptr, socket, m);  // the item's origin
    for (int i = 0; i < 16; ++i) CHECK_NEAR(m[i], socket[i], 1e-6);
}
