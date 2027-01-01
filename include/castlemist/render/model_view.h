/// @file
/// @brief More than one model view: the model renderer (model_renderer.h) with a
///        state of its own per view.
/// @ingroup render
///
/// The model renderer is one set of state: a device and swap chain on one window,
/// one model, one camera, one set of display settings. The main window's model
/// view is that state. A tool window that shows a model of its own (the Character
/// Ripper's and the NPC catalogue's previews) needs the same renderer on another
/// window, with another model, without disturbing the main view.
///
/// A View is a second copy of that state. While a ViewScope for it is alive, every
/// function of model_renderer.h acts on it: initialize() gives it its own device
/// and swap chain, set_model() its own model, orbit(), zoom(), set_mode() and
/// render() its own camera, settings and frames. When the scope ends, the view
/// that was current before (the main one, outside any scope) is current again,
/// exactly as it was left. Nothing is drawn twice and nothing is shared: it is the
/// same code, run on another state.
///
/// Rules:
///   - the UI thread only, like the renderer itself;
///   - keep a scope short and do nothing inside it that runs other windows' code
///     (no message box, no modal loop): while a scope is alive the main window's
///     model view must not be asked to draw;
///   - scopes nest; entering the view that is already current costs nothing.

#pragma once

namespace castlemist::render {

struct View;

/// A new view with the renderer's defaults (no device yet: enter a ViewScope and
/// call initialize()).
View* create_view();
/// Shuts the view's renderer down (its model, device and swap chain) and frees it.
/// Null is ignored. Not while a scope for it is alive.
void destroy_view(View* view);

/// Makes @p view the one model_renderer.h acts on for the scope's life; null means
/// the main view.
class ViewScope {
public:
    explicit ViewScope(View* view);
    ~ViewScope();
    ViewScope(const ViewScope&) = delete;
    ViewScope& operator=(const ViewScope&) = delete;

private:
    View* previous_;
    bool switched_;
};

/// The view model_renderer.h acts on now; null for the main view.
View* current_view();

/// The light of a portrait (portrait_view.h): the rig stands still about the model, as it does in the
/// game's own portraits, in place of about the camera. Off everywhere else.
struct PortraitLight {
    int on = 0;
    int still = 0;        ///< of camera(): nobody turned, zoomed or moved the view since
    float body[9] = {};   ///< a row for each of the model's axes, in the picture's
    bool operator==(const PortraitLight&) const = default;
};

/// The current view's camera: the orbit (a row-major 4x4 rotation) and the zoom.
/// set_model() resets both; a preview that shows the same subject again, composed
/// anew, reads them first and puts them back.
struct Camera {
    PortraitLight portrait;   ///< on: the view stands at a portrait, or was turned from one
    float rotation[16];
    float distance;
    float focus[3];   ///< the point looked at, off the model's middle (photo.h move_view)
    float fov_y = 0;  ///< another lens and where that point lies in the frame (character_camera.h); 0: the view's own
    float shift = 0;
};
Camera camera();
void set_camera(const Camera& camera);
/// The camera's vertical field of view, radians.
float camera_fov_y();

/// The grid as the floor of a model the view stands upright: the archive's models
/// stand along -Z, and the renderer's grid is the XZ plane a radius under the
/// centre, which is a wall beside such a model once an orbit has stood it up. On:
/// the XY plane at the model's largest z, under its feet. Off by default.
void set_grid_under_feet(bool on);
bool grid_under_feet();
/// How far the ground has passed under a model that moves in place, in its own units along x
/// and y: the floor grid slides by it. 0, 0 = it lies still.
void set_ground_offset(float x, float y);

/// The home view: what a model opens with and "Reset" goes back to. reset_view() looks along the
/// model's up axis (the archive's models stand along -Z), which shows a character as the top of
/// its head; this stands the model up, turns it a little and steps back until all of it is in a
/// frame of @p aspect (width / height). Without a model only the angle is set.
void home_view(float aspect);
/// The home view again for a frame of a new shape, while nobody has turned or zoomed since; else
/// the camera stays (false). For a view that got its size after its model.
bool refit_home_view(float aspect);
/// The box the views frame this model by, in place of the one about its rest: a pose folds what the
/// rest spreads (wings). It holds until the next model; home_view() then goes by it.
void frame_box(const float lo[3], const float hi[3]);

/// The home view's turn about the screen's vertical, radians.
inline constexpr float kHomeTurn = 0.45f;

/// Whether a model of this size (model axes) opens a quarter turn further, on its side: a hand-held
/// thing stored so that the front view shows its thin end, as a sword along Y or a shield flat in X.
/// Bigger things and flat ones (a rug) open from the front. Both model views follow it.
inline bool opens_on_its_side(float x, float y, float z) {
    const float xz = x > z ? x : z, yz = y < z ? y : z;
    if (xz > 150.0f || y > 150.0f || !(xz > 0.0f)) return false;
    return y >= 3.0f * xz || x <= 0.45f * yz;
}

/// How far above it the home view looks at a model of this size from, radians: 0, but for one that
/// lies flat (a rug, a bow stored on its side), which is a line when seen level.
inline float home_look_down(float x, float y, float z) {
    return z > 0.0f && z < 0.1f * (x < y ? x : y) ? 0.7f : 0.0f;
}

} // namespace castlemist::render
