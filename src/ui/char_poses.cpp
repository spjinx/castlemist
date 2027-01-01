/// @file
/// @brief The short list of poses (castlemist/ui/char_poses.h).

#include "castlemist/ui/char_poses.h"

#include <algorithm>
#include <cctype>

#include "castlemist/ripper/animator.h"

namespace castlemist::ui::char_editor {

char weapon_stance(int weapon_type, bool water) {
    // By weapon type: sword, hammer, longbow, short bow, axe, dagger, greatsword, mace, pistol, polearm, rifle, scepter,
    // staff, focus, torch, warhorn, shield, small bundle, large bundle, spear, harpoon gun, trident.
    // From the game program's table (docs/research/gw2-engine-riding-and-gear.md).
    static constexpr char kLetters[] = "whbbwwgwtprcswwwwqqwrw";
    constexpr int kSpear = 19;
    if (weapon_type == kSpear && !water) return 'l';   // lgmalert, lgapierce, lgaram
    return weapon_type >= 0 && weapon_type < static_cast<int>(sizeof kLetters) - 1 ? kLetters[weapon_type] : 'w';
}

std::vector<ReadyPose> ready_poses(const std::vector<std::string>& clips, std::optional<int> weapon_type, bool water) {
    std::vector<std::string> names;
    names.reserve(clips.size());
    for (const std::string& c : clips) {
        names.push_back(castlemist::ripper::clean_clip_name(c));
        for (char& l : names.back()) l = static_cast<char>(std::tolower(static_cast<unsigned char>(l)));
    }
    std::vector<ReadyPose> out;
    // The first of the names that is there. "08" is the part of an emote that goes round.
    const auto take = [&](const char* label, const std::vector<std::string>& of) {
        for (const std::string& name : of) {
            const auto it = std::find(names.begin(), names.end(), name);
            if (it == names.end()) continue;
            out.push_back({label, static_cast<int>(it - names.begin())});
            return;
        }
    };
    take("Standing", {"ugmidle"});
    if (weapon_type) {
        const std::string way = water ? "wmalert" : "gmalert";
        take("Weapon ready", {weapon_stance(*weapon_type, water) + way, "w" + way});
    } else {
        take("Fists up", {"fgmalert"});
    }
    if (!out.empty() && out.back().label != std::string("Standing")) out.back().of_weapon = true;
    take("Arms crossed", {"npcarmcross08"});
    take("Hero", {"heroic08"});
    take("Sitting", {"ugesit08"});
    take("On a chair", {"chairsit"});
    take("Kneeling", {"ugekneel08"});
    take("Lying down", {"ugesleep08"});
    take("At a wall", {"leanwall08"});
    take("Waving", {"ugewave"});
    take("Bowing", {"ugebow"});
    take("Saluting", {"ugesalute08", "ugesalute"});
    take("Cheering", {"ugecheer"});
    take("Dancing", {"ugedance08"});
    take("In water", {"uwmidle"});
    return out;
}

} // namespace castlemist::ui::char_editor
