#include "castlemist/render/character_rig.h"

namespace castlemist::render::character {

const char* slot_label(Slot slot) {
    switch (slot) {
        case Slot::MainHand:  return "Main hand";
        case Slot::OffHand:   return "Off hand";
        case Slot::Shield:    return "Shield";
        case Slot::Back:      return "Back";
        case Slot::Head:      return "Head";
        case Slot::Hair:      return "Hair";
        case Slot::Face:      return "Face";
        case Slot::Shoulders: return "Shoulders";
        case Slot::Chest:     return "Chest";
        case Slot::Gloves:    return "Gloves";
        case Slot::Legs:      return "Legs";
        case Slot::Boots:     return "Boots";
        case Slot::Outfit:    return "Outfit";
        default:              return "";
    }
}

bool is_socket_slot(Slot slot) {
    return slot == Slot::MainHand || slot == Slot::OffHand || slot == Slot::Shield || slot == Slot::Back;
}

Slot slot_for_composite_type(unsigned type) {
    switch (type) {
        case 5:  return Slot::Face;
        case 6:  return Slot::Hair;
        case 8:  return Slot::Boots;
        case 9:  return Slot::Chest;
        case 10: return Slot::Gloves;
        case 11:
        case 13: return Slot::Head;
        case 12: return Slot::Legs;
        case 14: return Slot::Shoulders;
        default: return Slot::Count;
    }
}

std::vector<BonePair> bone_pairs(Slot slot, Wield wield) {
    // The Ripper's pairs (ripper/assemble.cpp). Stowing tries the right stow
    // first, as the export fills its holsters.
    const std::vector<BonePair> stow = {{"actionpoint:RStowBack", "actionpoint:RHolsterBack"},
                                        {"actionpoint:LStowBack", "actionpoint:LHolsterBack"},
                                        {"actionpoint:CStowBack", "actionpoint:CHolsterBack"}};
    switch (slot) {
        case Slot::Back:
            return {{"actionpoint:CStowBack", "actionpoint:CHolsterBack"}};
        case Slot::MainHand:
            if (wield == Wield::Stowed) return stow;
            return {{"actionpoint:RGripHand", "actionpoint:RightHand"}, {"actionpoint:LGripHand", "actionpoint:RightHand"}};
        case Slot::OffHand:
            if (wield == Wield::Stowed) return stow;
            return {{"actionpoint:LGripHand", "actionpoint:LeftHand"}, {"actionpoint:RGripHand", "actionpoint:LeftHand"}};
        case Slot::Shield:
            if (wield == Wield::Stowed) return {{"actionpoint:CStowBack", "actionpoint:CHolsterBack"}};
            return {{"actionpoint:ShieldGrip", "actionpoint:LeftHand"},
                    {"actionpoint:LGripHand", "actionpoint:LeftHand"},
                    {"actionpoint:RGripHand", "actionpoint:LeftHand"}};
        default:
            return {};
    }
}

int find_bone(const std::vector<std::string>& bones, std::string_view name) {
    if (name.empty()) return -1;
    for (size_t i = 0; i < bones.size(); ++i)
        if (bones[i] == name) return static_cast<int>(i);
    return -1;
}

Pairing pair_bones(Slot slot, Wield wield, const std::vector<std::string>& character_bones,
                   const std::vector<std::string>& item_bones, std::string_view socket_override,
                   std::string_view grip_override) {
    Pairing p;
    const std::vector<BonePair> pairs = bone_pairs(slot, wield);
    if (!socket_override.empty()) {
        p.socket = find_bone(character_bones, socket_override);
        if (p.socket < 0) return p;
        p.how = "manual";
    } else {
        // The first pair both sides have; failing that, the first socket the
        // character has, with the item held at its origin.
        for (const BonePair& bp : pairs) {
            const int s = find_bone(character_bones, bp.socket);
            if (s < 0) continue;
            const int g = find_bone(item_bones, bp.grip);
            if (g >= 0) {
                p.socket = s;
                p.grip = g;
                p.how = "auto";
                break;
            }
            if (p.socket < 0) {
                p.socket = s;
                p.how = "socket only";
            }
        }
        if (p.socket < 0) return p;
    }
    if (!grip_override.empty()) {
        p.grip = find_bone(item_bones, grip_override);
        p.how = p.grip >= 0 ? "manual" : "";
        return p;
    }
    if (!socket_override.empty()) {
        // A manual socket keeps the automatic grip: the first pair's grip the
        // item has, whatever socket that pair names.
        for (const BonePair& bp : pairs)
            if ((p.grip = find_bone(item_bones, bp.grip)) >= 0) break;
    }
    return p;
}

void socket_matrix(const float* inverse_grip, const float socket_world[16], float out[16]) {
    static const float kIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const float* a = inverse_grip ? inverse_grip : kIdentity;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            out[r * 4 + c] = a[r * 4 + 0] * socket_world[0 * 4 + c] + a[r * 4 + 1] * socket_world[1 * 4 + c] +
                             a[r * 4 + 2] * socket_world[2 * 4 + c] + a[r * 4 + 3] * socket_world[3 * 4 + c];
}

} // namespace castlemist::render::character
