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

/// The current view's camera: the orbit (a row-major 4x4 rotation) and the zoom.
/// set_model() resets both; a preview that shows the same subject again, composed
/// anew, reads them first and puts them back.
struct Camera {
    float rotation[16];
    float distance;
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

} // namespace castlemist::render
