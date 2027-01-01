/// @file
/// @brief The model on show, bent by hand (extract/pose_edit.h): the pose in place of the clip's,
///        and the dots and rings over the 3D view that bend it.
/// @ingroup render
///
/// All of it acts on the current view (model_view.h). A pose starts from the bones as they stand
/// and holds the clip still. Playing, or another clip or moment, takes its place; it is kept then
/// and can be brought back until the next model. A picture (photo.h) never shows dots or rings.

#pragma once

#include "castlemist/extract/pose_edit.h"

namespace castlemist::render {

/// The model on show has joints to bend.
bool can_pose_by_hand();
/// Holds the moment on show and makes it a pose to bend. True as well when there is one already.
bool begin_hand_pose();
/// Back to the clip's own pose. The hand pose is kept.
void end_hand_pose();
/// The pose the user had is on show again. False when there is none.
bool bring_back_hand_pose();
bool can_bring_back_hand_pose();
/// Shows a pose another view had. On another rig: as much of it as fits. False: nothing did.
bool show_hand_pose(const castlemist::extract::PoseEditor& other);

/// The pose on show, or null. Call hand_pose_changed() after changing it.
castlemist::extract::PoseEditor* hand_pose();
void hand_pose_changed();
/// Grows with every change of the pose, of which joint is picked, and when a pose comes or goes.
unsigned hand_pose_version();
/// A hand as one of the ready shapes: out of the model's own clips, else as people have it.
bool set_hand_shape(castlemist::extract::PoseSide side, castlemist::extract::HandShape shape);

/// What is drawn over the view while there is a hand pose.
struct PoseDots {
    bool on = false;      ///< none of it otherwise, and the mouse does what it always did
    bool body = true, fingers = false, more = false;
    bool operator==(const PoseDots&) const = default;
};
void set_pose_dots(PoseDots dots);
PoseDots pose_dots();
int picked_joint();             ///< -1: none
void pick_joint(int joint);

/// @name The mouse, in the view's pixels
/// @{
/// True: a dot or a ring was hit, and the mouse is ours until pose_release().
bool pose_press(int x, int y);
/// Bends while the mouse is held, else lights up what is under it. True: draw again.
bool pose_move(int x, int y);
void pose_release();
bool pose_held();
/// @}

} // namespace castlemist::render
