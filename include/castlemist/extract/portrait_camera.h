/// @file
/// @brief The camera of a model's portrait, as the game takes it (docs/research/gw2-engine-last-picture.md, 8 and 9).
/// @ingroup extract
///
/// Four of ten models with a skeleton hold their portrait's camera themselves: bones named PortraitCamL and
/// PortraitAimL, and the same with R. The eye is at the first and looks along the line to the second, through
/// a lens of 28.5 degrees across the diagonal of a square picture. The points move with the pose, so the camera
/// belongs to one pose: portrait_clip() says which one the game takes.
///
/// Pure: names and places in, a camera out. Lengths are the model's own units, up is -Z.

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/native/granny_pose.hpp"

struct ModelPreview;

namespace castlemist::extract {

inline constexpr float kPortraitDiagonal = 0.497419f;   ///< radians, corner to corner
inline constexpr float kPortraitNear = 1.22f;           ///< nothing nearer to the eye is drawn
/// Of half the lens, straight up as well as sideways: 20.4 degrees in all.
float portrait_half_tan();

/// One camera a rig holds.
struct PortraitSpot {
    int eye = -1, aim = -1;   ///< bones
    char side = 0;            ///< 'L', 'R', or 0 for one without a letter
    int set = 0;              ///< a file with several looks numbers its second cameras 1, 2 ...
    bool operator==(const PortraitSpot&) const = default;
};

struct PortraitBones {
    std::vector<PortraitSpot> spots;   ///< L, R, then the one without a letter if there is neither, then the next set
    int head = -1;
    /// How many portraits the model has: its own, else one from either side of the head, else none.
    int count() const { return !spots.empty() ? static_cast<int>(spots.size()) : head >= 0 ? 2 : 0; }
};
/// Finds them among a skeleton's bone names, which are "actionpoint:PortraitCamL" and "bone:Head" in the files.
PortraitBones portrait_bones(const std::vector<std::string>& names);
PortraitBones portrait_bones(const ModelPreview& model);

/// Where the picture is taken from. The three axes are at right angles and one long; as in the views,
/// x runs to the right of the picture, y up, z away from the eye.
struct PortraitCamera {
    float eye[3] = {0, 0, 0};
    float right[3] = {1, 0, 0}, up[3] = {0, 0, -1}, look[3] = {0, 1, 0};
    float distance = 1;   ///< along `look` to the head: the point to turn the view about
    bool own = false;     ///< the model's own points, not made up from its head
};

/// The camera at @p eye that looks at @p at, upright; nothing when they are one point or one above the other.
std::optional<PortraitCamera> look_from(const float eye[3], const float at[3], bool own = false);

/// Portrait number @p index (0 .. count() - 1) in @p pose, a transform a bone. @p height is the body's, for a
/// model without points: it is then seen level from 24 degrees to its side, 0.32 of its height across, which is
/// the middle of what the models with points do. @p middle is used only when there are points but no head.
/// Nothing when the points give no direction.
std::optional<PortraitCamera> portrait_camera(const PortraitBones& bones, int index,
                                              const std::vector<castlemist::granny::PoseXform>& pose, float height,
                                              const float middle[3]);

/// The clip the game stands a model in for its portrait, at its first moment: "zeropose" for a body that is
/// @p dressed (built from parts), else "ugmidle", else the first idle; -1 = the rest.
int portrait_clip(const std::vector<std::string>& names, bool dressed);
int portrait_clip(const ModelPreview& model, bool dressed);

/// The bones of @p model at the start of @p clip (-1: at rest).
std::vector<castlemist::granny::PoseXform> pose_of(const ModelPreview& model, int clip, float seconds = 0);
/// How tall it is at rest, from its vertices; 0 without any.
float body_height(const ModelPreview& model);

} // namespace castlemist::extract
