/// @file
/// @brief Reads all content packs of an archive side by side. Internal to src/world/.
#pragma once

#include "castlemist/format/map_markers.h"
#include "castlemist/native/gw2dat.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace castlemist::world {

/// No archive has more packs than this.
inline constexpr size_t kMostPacks = 64;

/// @brief The part @p part keeps of each pack, in the packs' order. A pack that cannot be read keeps
///        its place with its file id alone, since links count packs. Runs on @p threads threads.
/// @param part gets the pack, its bytes and its place; it is called from several threads.
/// @return nothing when @p stop, asked between packs, said true.
std::optional<std::vector<castlemist::format::MarkerPack>> read_packs(
    Gw2Dat& dat, unsigned threads, const std::function<bool()>& stop,
    const std::function<castlemist::format::MarkerPack(castlemist::cntc::Pack&&, const std::vector<uint8_t>&, size_t)>& part);

/// Runs @p each for 0 <= i < @p count on @p threads threads until @p stop says so; false then.
bool side_by_side(size_t count, unsigned threads, const std::function<bool()>& stop, const std::function<void(size_t)>& each);

} // namespace castlemist::world
