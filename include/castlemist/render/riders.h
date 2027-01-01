/// @file
/// @brief The people on the mount or chair a model view shows (castlemist/extract/rider_scene.h).
/// @ingroup render
///
/// The view's model stays the mount alone: its parts, clips, materials and exports know nothing of
/// the riders. They are drawn beside it with the same camera, light and look, each on its seat and in
/// step with the mount's clip or its movement. Not in the "Colour by" views and not side by side.
///
/// All of it acts on the current view (model_view.h). set_model() takes the riders off.

#pragma once

#include <memory>

#include "castlemist/extract/rider_scene.h"

namespace castlemist::render {

/// Puts the riders on the current model; null takes them off.
void set_riders(std::shared_ptr<const castlemist::extract::RiderScene> scene);
std::shared_ptr<const castlemist::extract::RiderScene> riders();
/// A rider had no clip for what the mount does in the last frame, and holds a pose.
bool rider_holds_pose();
/// A rider moves although the mount is still: the view wants new frames.
bool riders_move_alone();

}  // namespace castlemist::render
