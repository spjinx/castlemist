/// @file
/// @brief The Character Creation editor's bone pairing (render/character_rig.h):
///        which character bone a held, dual or stowed item hangs from, which of
///        its own bones meets it, manual overrides, and the socket matrix.

#include "test_framework.h"

#include "castlemist/extract/weapon_place.h"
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
                                             "actionpoint:CHolsterBack",
                                             "actionpoint:Shield"};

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

// Dual: the same weapon in the off hand has its right grip in the left hand, as the client has it; the left one only
// when there is no other.
CM_TEST(character_rig, the_off_hand_takes_the_right_grip) {
    const std::vector<std::string> both = {"actionpoint:RGripHand", "actionpoint:LGripHand"};
    ch::Pairing p = ch::pair_bones(Slot::OffHand, Wield::Held, kCharacter, both);
    CHECK_EQ(p.socket, 2);
    CHECK_EQ(p.grip, 0);
    const std::vector<std::string> left_only = {"actionpoint:LGripHand"};
    p = ch::pair_bones(Slot::OffHand, Wield::Held, kCharacter, left_only);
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

// The client's places by kind of weapon (cmap::SkinFacts::part).
CM_TEST(character_rig, each_kind_of_weapon_has_its_place) {
    using W = castlemist::WeaponSocket;
    const auto held = [](int type, bool off = false) { return castlemist::weapon_socket((uint8_t)type, off, true); };
    const auto away = [](int type, bool off = false) { return castlemist::weapon_socket((uint8_t)type, off, false); };
    for (int one_handed : {0, 4, 5, 7, 8, 11}) {   // sword, axe, dagger, mace, pistol, scepter
        CHECK(held(one_handed) == W::RightHand && held(one_handed, true) == W::LeftHand);
        CHECK(away(one_handed) == W::HipLeft && away(one_handed, true) == W::HipRight);
    }
    for (int bow : {2, 3}) CHECK(held(bow) == W::LeftHand && away(bow) == W::BackRight);
    for (int t : {6, 10, 20}) CHECK(held(t) == W::RightHand && away(t) == W::BackRight);         // greatsword, rifle, harpoon gun
    for (int t : {1, 12, 19, 21}) CHECK(held(t) == W::RightHand && away(t) == W::BackLeft);      // hammer, staff, spear, trident
    for (int t : {13, 14, 15}) CHECK(held(t, true) == W::LeftHand && away(t, true) == W::HipRight);
    CHECK(held(16, true) == W::ShieldArm && away(16, true) == W::BackMiddle);

    const std::vector<std::string> body = {"actionpoint:LeftHand", "actionpoint:RightHand", "actionpoint:LHolsterHip", "actionpoint:RHolsterHip",
                                           "actionpoint:RHolsterBack"};
    const std::vector<std::string> bow = {"actionpoint:RGripHand", "actionpoint:RStowBack"}, sword = {"actionpoint:RGripHand", "actionpoint:LStowHip", "actionpoint:RStowHip"};
    CHECK_EQ(ch::pair_bones(Slot::MainHand, Wield::Held, body, bow, {}, {}, 2).socket, 0);
    CHECK_EQ(ch::pair_bones(Slot::MainHand, Wield::Held, body, bow).socket, 1);   // not known to be a bow
    CHECK_EQ(ch::pair_bones(Slot::MainHand, Wield::Stowed, body, sword, {}, {}, 0).socket, 2);
    CHECK_EQ(ch::pair_bones(Slot::OffHand, Wield::Stowed, body, sword, {}, {}, 0).socket, 3);
    // A hammer without the point for the left back goes where it can.
    CHECK_EQ(ch::pair_bones(Slot::MainHand, Wield::Stowed, body, bow, {}, {}, 1).socket, 4);
}

// Stowed and back items go to the holsters.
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

// A shield has no grip for a hand: it goes on the arm, and put away on the middle of the back.
CM_TEST(character_rig, a_shield_goes_on_the_arm) {
    const std::vector<std::string> shield = {"actionpoint:CStowBack", "actionpoint:ShieldGrip"};
    ch::Pairing p = ch::pair_bones(Slot::Shield, Wield::Held, kCharacter, shield);
    CHECK_EQ(p.socket, 6);
    CHECK_EQ(p.grip, 1);
    p = ch::pair_bones(Slot::Shield, Wield::Stowed, kCharacter, shield);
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
