#ifndef CASTLEMIST_EXTRACT_ITEM_VERSIONS_H
#define CASTLEMIST_EXTRACT_ITEM_VERSIONS_H
/// @file item_versions.h
/// @brief The versions of a weapon that one model file holds, by the letters of its clips, with a name for each.
///
/// 140 weapon files hold a red, a green, a blue and a plain sword, or one for the day and one for the night
/// (docs/research/gw2-model-looks.md, "In the hands"). carried_item.h shows one of them; this is the list to choose from.

#include <cstdint>
#include <string>
#include <vector>

#include "castlemist/extract/clip_visibility.h"

namespace castlemist::extract {

struct ItemVersion {
    char letter = 0;    ///< "drawnb" is b: what carried_clip() takes
    std::string name;   ///< "Plain", "Red", "Day", "Version 2"
    bool operator==(const ItemVersion&) const = default;
};

/// The versions a file holds, the one that shows without a choice first, then by letter. Empty when it has one look: its
/// clips have one letter, or all letters show the same parts. A version that shows nothing is left out.
///
/// The names are what the file calls the bones of each version's parts: "pistolred", "swordnight", "axebase" (plain). Of
/// two versions where only one is called night, the other is the day. When that does not name them all, they are numbered.
///
/// @p clips are the clips' visibility keys, @p names their names, @p bones the bones the parts name
/// (ModelMeshCPU::visBone), 0 for a part that no clip hides.
std::vector<ItemVersion> item_versions(const std::vector<ClipVisTracks>& clips, const std::vector<std::string>& names,
                                       const std::vector<uint64_t>& bones);

} // namespace castlemist::extract

#endif // CASTLEMIST_EXTRACT_ITEM_VERSIONS_H
