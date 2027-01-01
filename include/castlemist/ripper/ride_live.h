/// @file
/// @brief Reads the models and pictures of what a mount leaves behind (castlemist/extract/ride_trail.h).
/// @ingroup ripper
#pragma once

#include "castlemist/extract/ride_trail.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct Gw2Dat;

namespace castlemist::ripper {

/// @brief @p marks for a mount with the bones @p bones that plays only @p clips (their names; a part counts as the whole).
///        Slow: a dozen models. Null when that leaves nothing.
std::shared_ptr<const extract::RideLive> ride_live(Gw2Dat& dat, const extract::RideMarks& marks, const std::vector<std::string>& bones,
                                                   const std::vector<uint64_t>& clips);

}  // namespace castlemist::ripper
