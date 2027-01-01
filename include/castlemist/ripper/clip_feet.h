/// @file
/// @brief How fast a walk or run clip goes, read off its feet: a foot that stands on the ground moves
///        back under the body as fast as the body goes ahead (docs/research/gw2-anim-blend-trees.md,
///        "The speed in the feet").
/// @ingroup ripper
///
/// For clips whose file holds no speed. Pure: a rig and a clip in, a number out.

#pragma once

#include <cstdint>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "castlemist/extract/anim_view.h"
#include "castlemist/native/granny_pose.hpp"
#include "castlemist/native/gw2model_types.hpp"

namespace castlemist::ripper {

/// Inches a second, over the ground. 0: the feet cannot tell. Two of them have to stand at different
/// times, each at a steady speed, and agree on it; one that floats, swims or slides has none.
float feet_speed(const std::vector<castlemist::granny::PoseBone>& rig, const castlemist::granny::Anim& clip);

/// The bones of @p model (a MODL file), or of the rig file it names. Empty when there are none.
castlemist::model::Skeleton rig_of(const std::vector<uint8_t>& model, const nlohmann::json& tpl,
                                   const castlemist::extract::AnimReadFile& read);
/// @p rig as the pose math takes it; it points into @p rig.
std::vector<castlemist::granny::PoseBone> pose_bones(const castlemist::model::Skeleton& rig);

}  // namespace castlemist::ripper
