/// @file
/// @brief The star-field preview's 3D view, its pure parts (star_view_3d.cpp): a
///        camera inside or outside the star dome, the star quads drawn on the CPU,
///        the horizon ring, the grid, the compass and the hover pick.
///
/// The dome is the game's (docs/research/gw2-sky.md §8.3, format::star_quad): every
/// star is a quad on one sphere around the viewer. The star file holds directions
/// only, no distances, so the sphere here has radius 1. Everything is in map axes
/// (+X east, +Y north, up = -Z), and only the half above the horizon is shown, as
/// in the 2D maps.
///
/// @warning Not a public header -- internal to `src/ui/`.

#pragma once

#include <cstdint>
#include <vector>

#include "detail/star_view.h"

namespace castlemist::ui::stars {

/// Inside: the viewer stands under the dome. Outside: the dome is a globe to turn.
enum class Look { Inside, Outside };

/// @brief Where the camera looks. Never rolled: the horizon is always level.
struct Camera {
    Look look = Look::Inside;
    /// Compass bearing looked toward, radians clockwise from north.
    float bearing = 0;
    /// Inside: how far up it looks. Outside: how high it stands, looking down. Radians.
    float pitch = 0;
    /// Inside: 1 shows 90 degrees across the longer side. Outside: nearer when larger.
    float zoom = 1;
    bool operator==(const Camera&) const = default;
};
Camera default_camera(Look look);
float camera_zoom_min(Look look);
float camera_zoom_max(Look look);

struct DomeView {
    Camera camera;
    int width = 0, height = 0;
    float size = 1;             ///< times the game's star size (format::kStarDomeRadius)
    bool operator==(const DomeView&) const = default;
};

/// @brief Screen position of direction (e0, e1). False for a non-finite angle, one
///        below the horizon, or one behind the camera. May lie outside the view.
bool project_dome(const DomeView& view, float e0, float e1, float& x, float& y);

/// @brief The direction under pixel (x, y); from outside, the near side of the
///        sphere. e0 is in -pi..pi, e1 may be below the horizon. False when the
///        pixel misses the sphere.
bool unproject_dome(const DomeView& view, float x, float y, float& e0, float& e1);

/// @brief @p view's camera after a drag by (dx, dy) pixels: the sky under the
///        pointer goes along with it.
Camera drag_camera(const DomeView& view, float dx, float dy);
/// @brief One zoom step in (@p direction 1) or out (-1). From inside, the sky under
///        (mx, my) stays there.
Camera zoom_camera(const DomeView& view, int direction, float mx, float my);

/// The compass letter's place: just outside the horizon ring, or under it.
/// False when it is behind the camera or out of the view.
bool dome_compass_point(const DomeView& view, Compass c, float& x, float& y);

/// @brief A line of the ring or the grid. @p far_side: on the far side of the dome,
///        seen through it (from outside only).
struct Stroke {
    Line points;
    bool far_side = false;
};
/// Degrees between the grid's lines.
int dome_grid_step(const DomeView& view);
/// The horizon ring, and the lines every @p step degrees: the parts in the view.
std::vector<Stroke> dome_horizon(const DomeView& view);
std::vector<Stroke> dome_grid(const DomeView& view, int step);

/// @brief Draw the stars into @p bgra (width x height, top row first, 0xAARRGGBB).
///
/// Each star is its quad in perspective, its atlas rectangle added as 2 T.rgb^2
/// (§8.4 with twinkle 0, StarDensity 1 and no haze). A quad thinner than a pixel is
/// widened to one and dimmed by as much, so it neither flickers nor vanishes. From
/// inside, what is below the horizon is a plain dark ground.
void render_dome(const DomeView& view, const StarField& field, const Image* atlas, std::vector<uint32_t>& bgra);

/// Pixels from a star's centre to its farthest corner as drawn; 0 when it is not.
float dome_star_reach(const DomeView& view, float scale, const Star& star);

/// The star under (mx, my), as hit_test for the maps; -1 when none.
int hit_test_dome(const DomeView& view, const StarField& field, float mx, float my, float pick_px = 6.0f);

} // namespace castlemist::ui::stars
