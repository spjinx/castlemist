#ifndef CASTLEMIST_EXTRACT_BACK_ITEM_H
#define CASTLEMIST_EXTRACT_BACK_ITEM_H
/// @file back_item.h
/// @brief Where a back item goes on a character, and in which pose: the one rule of the Ripper and the game view.
///
/// Measured over all 450 back skins and compared with pictures from the game
/// (docs/research/gw2-armor-skins-and-dyes.md "Back items").

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist {

inline constexpr std::string_view kBackStowPoint = "actionpoint:CStowBack";       ///< on the item
inline constexpr std::string_view kBackHolsterPoint = "actionpoint:CHolsterBack"; ///< on the character

enum class BackPlace {
    Body,    ///< made on the body's own rig (a cape, a pack with straps): its bones are the body's
    Stow,    ///< its stow point goes on the holster, with its turn and size
    Origin,  ///< no point and no body rig: its origin goes on the holster
};

struct BackJoint {
    std::string_view name;
    bool root = false;      ///< has no parent
    bool weighted = false;  ///< vertices hang from it
};

/// A pet or a backpack can name its bones like the body's (the Griffon Hatchling has a Spine03 and
/// knees of its own), so shared names alone say nothing: only a cape rig (bone:COGCape) is the body's.
inline BackPlace back_place(const std::vector<BackJoint>& item, const std::function<bool(std::string_view)>& body_has) {
    bool stow = false, cape = false, on_body = false, body_rig = false, weapon = false;
    for (const BackJoint& j : item) {
        stow |= j.name == kBackStowPoint;
        cape |= j.name == "bone:COGCape";
        weapon |= j.name.starts_with("actionpoint:") && (j.name.find("Grip") != j.name.npos || j.name.find("Stow") != j.name.npos);
        if (j.root || !body_has(j.name)) continue;
        on_body |= j.weighted;
        body_rig |= j.name.starts_with("bone:");
    }
    if (cape && (on_body || !stow)) return BackPlace::Body;
    if (stow) return BackPlace::Stow;
    // A weapon's points on a back item (two skins without a name) are not settled: left as they are.
    return body_rig || weapon ? BackPlace::Body : BackPlace::Origin;
}

/// The moment of back_worn_clip() an export stands in: its start, where the game view starts too.
inline constexpr float kBackWornTime = 0.0f;

/// The clip a back item with a stow point is worn in: folded wings, a pet that clings. -1: it has none, and
/// is worn as its file has it. A clip's last two digits are its part, as in the emotes: 04 the way in, 08 the
/// loop, 12 the way out ("stoweda04" ends where "stoweda08" starts in 70 of 72 skins). So the loop, else the
/// one clip there is ("StowedA"). @p name_of gives a clip's name by index.
template <class NameOf>
int back_worn_clip(size_t clips, NameOf&& name_of) {
    int first = -1;
    for (size_t i = 0; i < clips; ++i) {
        const std::string_view name = name_of(i);
        constexpr std::string_view want = "stowed";
        if (name.size() < want.size()) continue;
        bool is = true;
        for (size_t k = 0; k < want.size(); ++k) is = is && (name[k] | 0x20) == want[k];
        if (!is) continue;
        if (name.ends_with("08")) return static_cast<int>(i);
        if (first < 0) first = static_cast<int>(i);
    }
    return first;
}

} // namespace castlemist

#endif // CASTLEMIST_EXTRACT_BACK_ITEM_H
