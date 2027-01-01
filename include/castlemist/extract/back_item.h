#ifndef CASTLEMIST_EXTRACT_BACK_ITEM_H
#define CASTLEMIST_EXTRACT_BACK_ITEM_H
/// @file back_item.h
/// @brief Where a back item goes on a character, and in which pose: the one rule of the Ripper and the game view.
///
/// The skin says it (docs/research/gw2-engine-body-and-gear.md, section 5: cmap::back_on_body()). Without a skin
/// the bones do, measured over all 450 back skins and compared with pictures from the game
/// (docs/research/gw2-armor-skins-and-dyes.md "Back items").

#include <cstddef>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "castlemist/extract/carried_item.h"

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
/// @p on_body_bones is what the item's skin says, and that counts when it is known.
inline BackPlace back_place(const std::vector<BackJoint>& item, const std::function<bool(std::string_view)>& body_has,
                            std::optional<bool> on_body_bones = {}) {
    bool stow = false, cape = false, on_body = false, body_rig = false, weapon = false;
    for (const BackJoint& j : item) {
        stow |= j.name == kBackStowPoint;
        cape |= j.name == "bone:COGCape";
        weapon |= j.name.starts_with("actionpoint:") && (j.name.find("Grip") != j.name.npos || j.name.find("Stow") != j.name.npos);
        if (j.root || !body_has(j.name)) continue;
        on_body |= j.weighted;
        body_rig |= j.name.starts_with("bone:");
    }
    if (on_body_bones) return *on_body_bones ? BackPlace::Body : stow ? BackPlace::Stow : BackPlace::Origin;
    if (cape && (on_body || !stow)) return BackPlace::Body;
    if (stow) return BackPlace::Stow;
    // A weapon's points on a back item (two skins without a name) are not settled: left as they are.
    return body_rig || weapon ? BackPlace::Body : BackPlace::Origin;
}

/// Whether a worn back item shows its parts on bone @p vis_bone (ModelMeshCPU::visBone): the clip it is worn in
/// (carried_look_clip) says so: a glider in the backpack is hidden, or the user asked for them (@p asked, by bone).
inline bool back_part_shown(const extract::ClipVisTracks& worn, uint64_t vis_bone, const std::set<uint64_t>& asked) {
    return extract::bone_visible_at(worn, vis_bone, kCarryTime) || asked.count(vis_bone) != 0;
}

} // namespace castlemist

#endif // CASTLEMIST_EXTRACT_BACK_ITEM_H
