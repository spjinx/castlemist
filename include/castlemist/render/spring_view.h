/// @file
/// @brief Bones that swing (extract/spring_bones.h) in the 3D views: ears, tails, capes, coat flaps. On at
///        first; only how a model is drawn changes, never its clips.
/// @ingroup render

#pragma once

namespace castlemist::render {

/// One switch for every 3D view: the model on show, Game 1:1 and the props of a map. UI thread.
void set_springs_swing(bool on);
bool springs_swing();
/// The model on show has bones that swing.
bool has_springs();

} // namespace castlemist::render
