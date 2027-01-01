/// @file
/// @brief A short list of poses to pick from for a character: standing, sitting, a few emotes, the weapon ready.
/// @ingroup ui
///
/// Each is a clip the race has; one it does not have is not on the list.

#pragma once

#include <optional>
#include <string>
#include <vector>

namespace castlemist::ui::char_editor {

/// The letter a weapon's clips start with ("ggmalert": a greatsword), by the weapon type of its skin
/// (cmap::SkinFacts::part of a weapon). The game's own table; a spear on land has clips of its own.
/// 'w' for a type it has none for.
char weapon_stance(int weapon_type, bool water);

struct ReadyPose {
    std::string label;   ///< "Sitting"
    int clip = -1;       ///< its place in the race's clips
    bool of_weapon = false;   ///< another weapon has another one
};
/// @p clips: the race's clip names. @p weapon_type: of the weapon in the hands, none = no weapon there.
std::vector<ReadyPose> ready_poses(const std::vector<std::string>& clips, std::optional<int> weapon_type, bool water);

} // namespace castlemist::ui::char_editor
