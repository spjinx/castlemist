/// @file
/// @brief Where the camera of Tools > Mounts and more stands: all of a skin in the picture while it
///        moves, its rider too.

#pragma once

#include <array>
#include <memory>
#include <span>
#include <vector>

#include "castlemist/extract/model_types.h"
#include "castlemist/extract/rider_scene.h"

namespace castlemist::ui::shell {

using ViewPoint = std::array<float, 3>;
using ViewTurn = std::array<float, 9>;   ///< row by row; a point is a row before it

/// Points of @p model's surface at moments of the @p clips that a move plays one after the other (none:
/// as it rests), in model space, with the riders of @p riders on their seats. What flies far off
/// (a bird that brings a letter) counts only near where it is most of the time.
std::vector<ViewPoint> move_points(const ModelPreview& model, std::span<const int> clips, const std::shared_ptr<const extract::RiderScene>& riders);

/// A glider lies in the axes of the bone it hangs from. This stands it up as it is on somebody who
/// glides; a bone that is not known leaves it as it lies.
ViewTurn glider_turn(uint64_t bone);

struct ViewFit {
    ViewPoint middle{};       ///< what the camera looks at, model space
    float radius = 1;         ///< of a ball about it that holds the points
    float distance = 1;       ///< of the camera, in the model's units
};
/// The nearest place of the camera that has all of @p points in a frame of @p aspect (width / height),
/// @p slope the tangent of half its angle. The camera looks along +z after @p turn.
ViewFit fit_points(std::span<const ViewPoint> points, const ViewTurn& turn, float slope, float aspect);
/// Whether nearly all of @p points are in the picture of that camera.
bool points_in_view(std::span<const ViewPoint> points, const ViewTurn& turn, const ViewFit& fit, float slope, float aspect);

} // namespace castlemist::ui::shell
