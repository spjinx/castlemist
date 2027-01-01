/// @file
/// @brief What of the game shows a file: skins, items, creatures, gadgets, skills.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::ui {

/// "Skin: Glint's Shard (from Glint's Shard Box)", each line once, for the file ids of one file. UI thread.
/// @p waiting: more names are on their way; ask again in a moment.
std::vector<std::string> what_uses(const std::vector<uint32_t>& files, bool& waiting);

} // namespace castlemist::ui
