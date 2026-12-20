/// @file
/// @brief How the mouse turns and zooms a model view: one mapping for the main
///        model view (ModelWndProc) and for a tool window's preview (ModelSurface).

#pragma once

#include <windows.h>

#include <cmath>

#include "castlemist/render/model_renderer.h"

namespace castlemist::ui {

/// A drag from @p last to @p now orbits the view. Both deltas are negated so the
/// model follows the cursor (drag right spins it right, drag down tilts it down).
inline void orbit_by_drag(POINT last, POINT now) {
    castlemist::render::orbit(static_cast<float>(last.x - now.x) * 0.01f, static_cast<float>(last.y - now.y) * 0.01f);
}

/// @p notches of the wheel zoom the view: up brings the model closer.
inline void zoom_by_wheel(int notches) { castlemist::render::zoom(std::pow(0.9f, static_cast<float>(notches))); }

} // namespace castlemist::ui
