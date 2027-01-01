/// @file
/// @brief How the mouse turns and zooms a model view: one mapping for the main
///        model view (ModelWndProc) and for a tool window's preview (ModelSurface).

#pragma once

#include <windows.h>

#include <cmath>

#include "castlemist/render/model_renderer.h"
#include "castlemist/render/photo.h"

namespace castlemist::ui {

/// A drag from @p last to @p now orbits the view. Both deltas are negated so the
/// model follows the cursor (drag right spins it right, drag down tilts it down). It turns about
/// the point looked at: its middle, or the head in a portrait.
inline void orbit_by_drag(POINT last, POINT now) {
    castlemist::render::orbit_in_focus(static_cast<float>(last.x - now.x) * 0.01f, static_cast<float>(last.y - now.y) * 0.01f);
}

/// @p notches of the wheel zoom the view: up brings the model closer.
inline void zoom_by_wheel(float notches) { castlemist::render::zoom(std::pow(0.9f, notches)); }

/// WM_MOUSEWHEEL's turn in notches: a touchpad or a fine wheel sends parts of one.
inline float wheel_notches(WPARAM wparam) { return static_cast<float>(GET_WHEEL_DELTA_WPARAM(wparam)) / WHEEL_DELTA; }

/// The dots and rings of a model bent by hand, in the current view (render/pose_view.h; pose_input.cpp).
/// True: the message was for them.
bool pose_by_mouse(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);

} // namespace castlemist::ui
