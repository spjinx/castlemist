/// @file
/// @brief The model on show looks at the camera, with the game's own aim settings
///        (extract/aim_pose.h). Off at first; only how the model is drawn changes, never its clips.
/// @ingroup render

#pragma once

#include <cstdint>

namespace castlemist::render {

/// The model's rig has every bone of at least one of the game's settings.
bool can_look_at_camera();
/// Turns it on or off for this view; it stays so for the next model. @p at_once: no turning
/// there, the next frame shows it done.
void set_look_at_camera(bool on, bool at_once = false);
bool looks_at_camera();
/// The setting in use (token64): the one the clip asks for, else the rig's own. 0: none, since it
/// is off, no setting fits, or the clip asks to be left alone.
uint64_t aim_setting();

} // namespace castlemist::render
