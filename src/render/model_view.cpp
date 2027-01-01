/// @file
/// @brief Model views: the renderer's state, one copy per view, swapped in while
///        a view is current (castlemist/render/model_view.h).
///
/// The renderer's state is the inline variables of detail/state.h, listed in
/// detail/view_state.h. The variables themselves always hold the current view's
/// state. Every other view's state rests in its View (the main view's in g_main),
/// and making a view current swaps the two sets: the outgoing view's values go to
/// its store, the incoming view's come out of its own. A swap moves handles and
/// buffers, never copies them, so pointers into the state (a model's vectors, the
/// effects' simulation) stay valid across it.

#include "castlemist/render/model_view.h"

#include <algorithm>
#include <iterator>
#include <type_traits>
#include <utility>

#include "castlemist/render/portrait_view.h"
#include "detail/view_state.h"

namespace castlemist::render {

/// One view's state while it is not the current one.
struct View {
#define X(name) std::remove_reference_t<decltype(::castlemist::render::name)> name{};
    CM_RENDER_VIEW_STATE(X)
#undef X
};

namespace {

template <typename T>
void copy_plain(T& to, const T& from) {
    // Settings and counters are copied; a handle, a container or a simulation starts
    // empty in a new view, as it does in the renderer before initialize().
    if constexpr (std::is_trivially_copyable_v<T>) to = from;
    else (void)from;
}
template <typename T, size_t N>
void copy_plain(T (&to)[N], const T (&from)[N]) {
    for (size_t i = 0; i < N; ++i) copy_plain(to[i], from[i]);
}

void copy_defaults(View& to, const View& from) {
#define X(name) copy_plain(to.name, from.name);
    CM_RENDER_VIEW_STATE(X)
#undef X
}

/// The current view's state <-> @p store.
void swap_with(View& store) {
    using std::swap;
#define X(name) swap(::castlemist::render::name, store.name);
    CM_RENDER_VIEW_STATE(X)
#undef X
}

/// The renderer's state as the program starts: the defaults a new view gets. Taken
/// during static initialisation, after state.h's variables (they are defined above
/// this one in this file, the only one that defines it), before anything can have
/// changed them.
View snapshot_defaults() {
    View v;
#define X(name) copy_plain(v.name, ::castlemist::render::name);
    CM_RENDER_VIEW_STATE(X)
#undef X
    return v;
}
const View g_defaults = snapshot_defaults();

View g_main;                // the main view's state while another view is current
View* g_current = nullptr;  // null: the main view

void make_current(View* view) {
    if (view == g_current) return;
    swap_with(g_current ? *g_current : g_main);  // the outgoing view's state to its store
    swap_with(view ? *view : g_main);            // the incoming view's state out of its own
    g_current = view;
}

const char* const kNames[] = {
#define X(name) #name,
    CM_RENDER_VIEW_STATE(X)
#undef X
};

} // namespace

const char* const* view_state_names(size_t& count) {
    count = sizeof kNames / sizeof kNames[0];
    return kNames;
}

ID3D11Device* view_device() { return g_dev.Get(); }

View* create_view() {
    View* v = new View;
    copy_defaults(*v, g_defaults);
    return v;
}

void destroy_view(View* view) {
    if (!view) return;
    {
        ViewScope scope(view);
        shutdown();  // its model, pipeline, swap chain and device
    }
    delete view;
}

ViewScope::ViewScope(View* view) : previous_(g_current), switched_(view != g_current) {
    if (switched_) make_current(view);
}

ViewScope::~ViewScope() {
    if (switched_) make_current(previous_);
}

View* current_view() { return g_current; }

Camera camera() {
    Camera c{};
    c.portrait = g_portrait;
    c.portrait.still = at_portrait() ? 1 : 0;
    std::copy(std::begin(g_rot.m), std::end(g_rot.m), c.rotation);
    c.distance = g_dist;
    std::copy(std::begin(g_focus), std::end(g_focus), c.focus);
    c.fov_y = g_fov_y;
    c.shift = g_shift_y;
    return c;
}

float camera_fov_y() { return g_fov_y; }

void set_grid_under_feet(bool on) { g_grid_under_feet = on; }
bool grid_under_feet() { return g_grid_under_feet; }
void set_ground_offset(float x, float y) {
    g_ground_offset[0] = x;
    g_ground_offset[1] = y;
    g_ground_pass.come(x, y);
}

void set_camera(const Camera& camera) {
    g_portrait = camera.portrait;
    g_portrait.still = 0;
    g_portrait_at = camera;
    std::copy(std::begin(camera.rotation), std::end(camera.rotation), g_rot.m);
    g_fov_y = camera.fov_y > 0.0f ? camera.fov_y : kMainFovY;
    g_shift_y = camera.shift;
    g_dist = g_fov_y == kMainFovY ? std::clamp(camera.distance, 0.2f, 20.0f) : camera.distance;   // zoom()'s own range
    std::copy(std::begin(camera.focus), std::end(camera.focus), g_focus);
    if (camera.portrait.still) refit_portrait(static_cast<float>(g_w) / static_cast<float>(std::max(1, g_h)));   // this frame's shape
    else g_portrait_at = {};
}

} // namespace castlemist::render
