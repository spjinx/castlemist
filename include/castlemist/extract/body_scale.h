/// @file
/// @brief How much larger the game makes the effects on a body: `masterscale` in the list of its rig
///        (castlemist/extract/rig_props.h). A norn 1.5, a charr 1.33, an asura 0.75.
/// @ingroup extract

#pragma once

#include <cstdint>

struct Gw2Dat;

namespace castlemist::extract {

/// The number of the model @p file_id, or of the file it takes its bones from; 1 when neither names one.
float body_scale(Gw2Dat& dat, uint32_t file_id);

} // namespace castlemist::extract
