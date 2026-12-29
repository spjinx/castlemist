/// @file
/// @brief The game's items and skins as the observation history keeps them
///        (castlemist/db/asset_age.h), from the loaded content map.
#pragma once

#include "castlemist/db/asset_age.h"

namespace castlemist::extract {

/// The items, skins, outfits and mount skins of the content map in memory, with their names
/// in the game's own text. Empty rows without a map; the revision is the map's. The caller
/// keeps the map from changing meanwhile, as for every read of it.
db::ContentSnapshot content_snapshot();

} // namespace castlemist::extract
