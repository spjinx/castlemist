/// @file
/// @brief The star-field preview's pure parts (star_view_model.cpp): the dome and
///        panorama projections, the compass, sprite placement and size, hover
///        hit-testing, the CPU star renderer and the readout texts.
///
/// The window (star_view.cpp) owns the controls and the GDI drawing; everything
/// here is plain data in, data out, so it is tested without a dat or a window
/// (tests/test_ui_star_view.cpp).
///
/// Directions follow docs/research/gw2-sky.md §8.3: e0 = 0 is east and e0 grows
/// toward south (clockwise seen from above); e1 is the elevation above the
/// horizon. The dome is the sky seen from below, as a star chart shows it: zenith
/// in the centre, horizon on the rim, north up and east LEFT. The panorama runs
/// N, E, S, W, N from left to right (turning right from north), horizon at the
/// bottom and zenith at the top.
///
/// @warning Not a public header -- internal to `src/ui/`.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "castlemist/format/star_field.h"

namespace castlemist::ui::stars {

using castlemist::format::Star;
using castlemist::format::StarField;

enum class Projection { Dome, Panorama };

/// Pixels kept clear around the map for the compass labels.
constexpr int kMargin = 22;

/// @brief Where the map sits in a view of a given size.
struct Layout {
    Projection proj = Projection::Dome;
    int width = 0, height = 0;
    float cx = 0, cy = 0, radius = 0;          ///< dome: centre (zenith) and horizon radius
    float left = 0, top = 0, w = 0, h = 0;     ///< panorama: the 360 x 90 degree rectangle
    bool operator==(const Layout&) const = default;
};

/// The dome: the largest circle that fits with kMargin around it. The panorama:
/// a 4:1 rectangle (equal degrees across and up), as wide as fits, centred.
Layout make_layout(Projection proj, int width, int height);

/// @brief How far the view is zoomed in and which part of the map it shows.
///
/// (u, v) is the map point at the view's centre, from the map's own centre: in
/// radii for the dome, in map widths and heights for the panorama. So it holds
/// when the window changes size. Zoom 1 is the whole map, always centred.
struct ZoomPan {
    float zoom = 1, u = 0, v = 0;
    bool operator==(const ZoomPan&) const = default;
};
constexpr float kZoomMin = 1.0f, kZoomMax = 64.0f;

/// The map of @p fit (make_layout) as @p zp shows it, in the same view.
Layout zoom_layout(const Layout& fit, const ZoomPan& zp);
/// @p zp at @p zoom (kept in the limits), the map point under (mx, my) staying
/// where it is. The view's centre never leaves the map, so a point outside the
/// map may move; at kZoomMin the map is centred again.
ZoomPan zoom_at(const Layout& fit, const ZoomPan& zp, float zoom, float mx, float my);
/// @p zp after the map was dragged by (dx, dy) pixels, kept on the map.
ZoomPan pan_by(const Layout& fit, const ZoomPan& zp, float dx, float dy);
/// The next step of the image view's zoom ladder, in the limits.
float zoom_step(float zoom, int direction);
/// "150 %", as the image view writes it.
std::wstring zoom_text(float zoom);

/// @brief Where a picture drawn for layout @p from goes in a view that shows
///        @p to: the stand-in until the sharp one is drawn. Same projection only.
struct PictureRect {
    float x = 0, y = 0, w = 0, h = 0;
};
PictureRect picture_rect(const Layout& from, const Layout& to);

/// @brief Screen position of direction (e0, e1). False for a non-finite angle or
///        one below the horizon (e1 < 0), which the map does not show; the
///        panorama also refuses e1 above the zenith.
bool project(const Layout& layout, float e0, float e1, float& x, float& y);

enum class Compass { N, E, S, W };

/// e0 of a compass direction: E 0, S pi/2, W pi, N -pi/2 (§8.3).
float compass_azimuth(Compass c);

/// The compass label's centre: just outside the dome's rim, or under the
/// panorama's horizon (N at its left end).
void compass_point(const Layout& layout, Compass c, float& x, float& y);

/// @brief Screen unit vectors of a star sprite's u0 side (local +Y, §8.3 eL) and
///        v1 side (local +Z, eD) at azimuth @p e0. In the dome the v1 side points
///        away from the zenith; in the panorama the sprite is upright with u0 on
///        the left, as the game shows a star at e0 = e1 = 0.
struct Axes {
    float lx = 0, ly = 0;   ///< u0 side
    float dx = 0, dy = 0;   ///< v1 side
};
Axes sprite_axes(const Layout& layout, float e0);

struct Point {
    float x = 0, y = 0;
};
using Line = std::vector<Point>;

/// Degrees between grid lines: 30 for the whole map, down to 1 when zoomed in.
int grid_step(const Layout& layout, float zoom);
/// The horizon, and the grid's lines every @p step degrees. Only what crosses
/// the view, so a deep zoom costs no more than the whole map.
std::vector<Line> horizon_lines(const Layout& layout);
std::vector<Line> grid_lines(const Layout& layout, int step);

/// @brief What the view draws stars at.
struct View {
    Layout layout;
    float size = 2.0f;          ///< the size slider: sprite width = size x S x the rectangle's atlas pixels
    int atlas_w = 0, atlas_h = 0;  ///< 0: no atlas (dots, sized as if it were 256 square)
    bool operator==(const View&) const = default;
};

/// Default and range of View::size.
constexpr float kSizeDefault = 2.0f, kSizeMin = 0.5f, kSizeMax = 8.0f;

/// View::size at @p zoom for the slider's @p size: the stars grow slower than the
/// map (its square root), so they spread apart, and only up to their picture's own
/// size (one atlas pixel on one screen pixel), so they never blur.
float zoomed_star_size(float size, float scale, float zoom);

/// @brief A star's sprite half-extents in pixels along its u and v axes:
///        0.5 x size x S x (rectangle in atlas pixels), at least 0.5.
void sprite_half_px(const View& view, float scale, const Star& s, float& hu, float& hv);

/// @brief The star under (mx, my): the nearest one whose centre is within
///        max(@p pick_px, its sprite's half-diagonal) of it; -1 when none.
int hit_test(const View& view, const StarField& field, float mx, float my, float pick_px = 6.0f);

/// @brief An RGBA8 image (the decoded atlas).
struct Image {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;   ///< width x height x 4, top row first
    bool ok() const {
        return width > 0 && height > 0 && rgba.size() == static_cast<size_t>(width) * height * 4;
    }
};

/// Bilinear atlas sample at (u, v), clamped to the edge; channels 0..1. @p img is ok().
void sample(const Image& img, float u, float v, float out[3]);

/// @brief Draw the stars into @p bgra (view.layout.width x height, top row
///        first, 0xAARRGGBB), black first.
///
/// With an atlas each star is its own sprite: the atlas rectangle sampled
/// bilinearly over the star's quad, added as 2 T.rgb^2 (§8.4 with twinkle
/// tw = 0, StarDensity 1, no haze), ONE/ONE. A sprite smaller than a pixel
/// keeps its total light. Without one (@p atlas null or not ok) each star is a
/// soft white dot of the same size.
void render_stars(const View& view, const StarField& field, const Image* atlas, std::vector<uint32_t>& bgra);

/// @brief A star's atlas rectangle in pixels.
struct PixelRect {
    int x = 0, y = 0, w = 0, h = 0;
};
PixelRect atlas_rect_px(const Star& s, int atlas_w, int atlas_h);

/// @brief The hover card's lines: the star's index, azimuth and elevation in
///        degrees and radians, and its atlas rectangle in pixels (in u/v when
///        there is no atlas). Lines end with "\r\n".
std::wstring hover_text(const StarField& field, int index, int atlas_w, int atlas_h);

/// @brief The info panel's star-field section: star count, S, the atlas fileId
///        (and how the atlas read, @p atlas_status), the azimuth and elevation
///        ranges. For a field that did not read, the error.
std::wstring info_text(const StarField& field, const std::string& atlas_status);

/// Degrees from radians.
inline double degrees(double r) { return r * 57.295779513082320876798; }

} // namespace castlemist::ui::stars
