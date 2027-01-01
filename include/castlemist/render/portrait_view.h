/// @file
/// @brief The view as the game's portrait of the model on show (extract/portrait_camera.h).
/// @ingroup render
///
/// The eye goes where the model's own portrait points are in the pose on show, with the game's narrow lens.
/// The frame holds the game's square picture whatever its own shape is. The studio rig then stands still about
/// the model and only its back light turns with the camera, as in the game; everything else a view shows stays
/// as it is. reset_view() and home_view() end it. gw2bgfxview::place_portrait() does the same for Game 1:1.

#pragma once

#include <optional>

#include "castlemist/extract/portrait_camera.h"
#include "castlemist/render/model_view.h"

namespace castlemist::render {

/// How many portraits the model on show has.
int portrait_count();
/// Portrait @p index of the model on show, in the pose on show.
std::optional<castlemist::extract::PortraitCamera> portrait_camera(int index);
void place_portrait(const castlemist::extract::PortraitCamera& camera);
/// The view stands where place_portrait() put it: nobody turned, zoomed or moved it since.
bool at_portrait();

/// Of half the lens up and down, for a frame of @p aspect (width / height): the square is always whole.
float portrait_half_tan(float aspect);
/// The light for it: how the model's axes lie in the picture.
PortraitLight portrait_light(const castlemist::extract::PortraitCamera& camera);

} // namespace castlemist::render

namespace castlemist::gw2bgfxview {
struct PortraitNow {
    castlemist::extract::PortraitCamera camera;
    castlemist::render::PortraitLight light;
};
} // namespace castlemist::gw2bgfxview
