/// @file
/// @brief The map's ground under the feet of a body that stands on it, as the leg solver asks for it.
///
/// @warning Not a public header -- internal to `src/ui/`.
#pragma once

#include "castlemist/extract/foot_pose.h"
#include "castlemist/world/walk.h"

namespace castlemist::ui {

/// @brief The hulls and the ground of a map under a body placed at @p at (its space to the map's, turned but not
///        stretched). @p hulls must outlive it.
castlemist::extract::GroundRayFn ground_on_map(const castlemist::granny::PoseXform& at, const castlemist::world::CollisionIndex& hulls);

}   // namespace castlemist::ui
