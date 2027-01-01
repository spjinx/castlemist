#ifndef CASTLEMIST_EXTRACT_WEAPON_PLACE_H
#define CASTLEMIST_EXTRACT_WEAPON_PLACE_H
/// @file weapon_place.h
/// @brief Where a weapon goes on a character, in use and put away: the one rule of the Ripper and the game view.
///
/// The client's own (0x1411306b0 in use, 0x141130450 put away, 0x14112fa90 the weapon's point):
/// docs/research/gw2-engine-body-and-gear.md, section 5.

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace castlemist {

/// The client's places on a body, by its own numbers.
enum class WeaponSocket : uint8_t {
    BackMiddle = 2, BackLeft = 3, BackRight = 4, LeftHand = 6, RightHand = 7, ShieldArm = 8, HipLeft = 9, HipRight = 10
};

/// A place on the character, and the weapon's point that goes on it.
struct WeaponPlace {
    const char* body;
    const char* weapon;
};

/// Every place gear hangs from.
inline constexpr const char* kGearSockets[] = {
    "actionpoint:RightHand",    "actionpoint:LeftHand",     "actionpoint:Shield",       "actionpoint:LHolsterHip",
    "actionpoint:RHolsterHip",  "actionpoint:LHolsterBack", "actionpoint:RHolsterBack", "actionpoint:CHolsterBack"};

/// Whether worn armor may move @p bone (native/bone_offset.hpp). Some lists also name bones of the body, a hundredth of
/// an inch off or a twist bone turned: those stay, the skin hangs on them.
inline bool is_gear_socket(std::string_view bone) {
    for (const char* s : kGearSockets)
        if (bone == s) return true;
    return false;
}

inline WeaponPlace weapon_points(WeaponSocket s) {
    switch (s) {
    case WeaponSocket::BackMiddle: return {"actionpoint:CHolsterBack", "actionpoint:CStowBack"};
    case WeaponSocket::BackLeft: return {"actionpoint:LHolsterBack", "actionpoint:LStowBack"};
    case WeaponSocket::BackRight: return {"actionpoint:RHolsterBack", "actionpoint:RStowBack"};
    case WeaponSocket::LeftHand: return {"actionpoint:LeftHand", "actionpoint:RGripHand"};   // the right grip here too
    case WeaponSocket::RightHand: return {"actionpoint:RightHand", "actionpoint:RGripHand"};
    case WeaponSocket::ShieldArm: return {"actionpoint:Shield", "actionpoint:ShieldGrip"};   // on the left elbow
    case WeaponSocket::HipLeft: return {"actionpoint:LHolsterHip", "actionpoint:LStowHip"};
    case WeaponSocket::HipRight: break;
    }
    return {"actionpoint:RHolsterHip", "actionpoint:RStowHip"};
}

/// Where the client has a weapon of @p type (cmap::SkinFacts::part) that is in the main hand's slot or the off hand's.
inline WeaponSocket weapon_socket(uint8_t type, bool off_hand, bool in_use) {
    if (type == 16) return in_use ? WeaponSocket::ShieldArm : WeaponSocket::BackMiddle;
    if (in_use) {
        switch (type) {
        case 2: case 3:             // bows
        case 13: case 14: case 15:  // focus, torch, warhorn
            return WeaponSocket::LeftHand;
        default: return off_hand ? WeaponSocket::LeftHand : WeaponSocket::RightHand;
        }
    }
    switch (type) {
    case 1: case 9: case 12: case 19: case 21: case 23:  // hammer, staff, spear, trident
        return WeaponSocket::BackLeft;
    case 2: case 3: case 6: case 10: case 20:            // bows, greatsword, rifle, harpoon gun
        return WeaponSocket::BackRight;
    case 22: return WeaponSocket::HipLeft;
    default: return off_hand ? WeaponSocket::HipRight : WeaponSocket::HipLeft;
    }
}

/// The places to try, the client's first: the first whose two points are there is it. The rest is for a weapon without
/// the point its type has, and for a model whose type (@p type) is not known. @p own: the place its skin names for when it
/// is put away (cmap::SkinFacts::place), 0 for none.
inline std::vector<WeaponPlace> weapon_places(std::optional<uint8_t> type, bool off_hand, bool in_use, uint8_t own = 0) {
    std::vector<WeaponPlace> out;
    const auto add = [&](WeaponSocket s) { out.push_back(weapon_points(s)); };
    if (in_use) {
        const WeaponSocket first = weapon_socket(type.value_or(0xFF), off_hand, true);
        add(first);
        const WeaponSocket hand = first == WeaponSocket::ShieldArm ? WeaponSocket::LeftHand : first;
        if (hand != first) add(hand);
        out.push_back({weapon_points(hand).body, "actionpoint:LGripHand"});
        if (!type) add(WeaponSocket::ShieldArm);
        return out;
    }
    if (own >= 2 && own <= 10 && own != 5) add(static_cast<WeaponSocket>(own));   // 1 is the root, 5 a bone of the cloth
    if (type) add(weapon_socket(*type, off_hand, false));
    add(off_hand ? WeaponSocket::HipRight : WeaponSocket::HipLeft);
    add(off_hand ? WeaponSocket::HipLeft : WeaponSocket::HipRight);
    add(WeaponSocket::BackRight);
    add(WeaponSocket::BackLeft);
    add(WeaponSocket::BackMiddle);
    return out;
}

} // namespace castlemist

#endif // CASTLEMIST_EXTRACT_WEAPON_PLACE_H
