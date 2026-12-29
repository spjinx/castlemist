/// @file
/// @brief Whole wheel notches out of the small moves a touchpad sends.

#pragma once

#include <windows.h>

namespace castlemist::ui {

/// Adds WM_MOUSEWHEEL's turn to @p left, takes the whole notches out and returns them; the rest
/// stays in @p left for the next move.
inline int take_wheel_steps(int& left, WPARAM wparam) {
    left += GET_WHEEL_DELTA_WPARAM(wparam);
    const int steps = left / WHEEL_DELTA;
    left -= steps * WHEEL_DELTA;
    return steps;
}

} // namespace castlemist::ui
