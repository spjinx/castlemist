/// @file
/// @brief The model on show stands on a ground that slopes, or with one foot on a step
///        (extract/foot_pose.h): in the model renderer, and in Game 1:1 by set_ground() there.
///        Off at first; only how the model is drawn changes, never its clips.
/// @ingroup render

#pragma once

#include "castlemist/extract/foot_pose.h"

namespace castlemist::render {

/// The game puts this model's feet on the ground.
bool can_stand_on_ground();
/// For this view; it stays so for the next model. The ground grid becomes that ground.
void set_ground(const castlemist::extract::SlopedGround& ground);
const castlemist::extract::SlopedGround& ground();

} // namespace castlemist::render
