#ifndef CASTLEMIST_EXPORTGLTF_HUMANOID_MAP_H
#define CASTLEMIST_EXPORTGLTF_HUMANOID_MAP_H

/// @file
/// @brief A skeleton -> Unity humanoid bone map, with a verdict.
///
/// One table (GW2 bone name -> Unity HumanBodyBones name) serves the Character
/// Ripper's VRChat export (ripper/vrchat.h humanoid_name) and every plain model
/// export. humanoid_map() decides from the names AND the parent chain AND the
/// bind pose, so a four-legged rig that reuses a few human bone names is not
/// called a humanoid.

#include <string>
#include <vector>

#include "castlemist/extract/model_types.h"

namespace castlemist::exportgltf {

/// @brief Unity HumanBodyBones name for a GW2 bone name without its prefix
///        ("COG" -> "Hips", "ShoulderL" -> "LeftUpperArm", "Jaw" -> "Jaw");
///        empty when the bone is no humanoid bone. Exact case.
std::string humanoid_bone_name(const std::string& bare_gw2_name);

/// @brief Unity's HumanBodyBones names in enum order (LastBone left out).
const std::vector<std::string>& humanoid_known_bones();

/// @brief The bones Unity will not build a humanoid Avatar without.
const std::vector<std::string>& humanoid_required_bones();

struct HumanoidBone {
    std::string human;  ///< "LeftUpperArm"
    int joint = -1;     ///< index into the joints given
    std::string name;   ///< that joint's name as given ("bone:ShoulderL")
};

struct HumanoidMap {
    bool hasSkeleton = false;
    bool humanoid = false;
    /// The bones found and accepted, in HumanBodyBones order. Complete enough for
    /// Unity only when `humanoid` is true.
    std::vector<HumanoidBone> bones;
    std::vector<std::string> missing;   ///< required bones with no joint ("LeftHand")
    std::vector<std::string> problems;  ///< why a rig with the names is still no humanoid
    std::vector<std::string> dropped;   ///< optional bones left out (wrong place in the tree)
    /// True when the verdict is close: a humanoid that only just passes the pose
    /// checks or has its hands near the ground, or a rig that has nearly every
    /// required name (three or fewer missing) or fails only the chain or pose.
    bool doubtful = false;
    /// One plain line. Empty when `humanoid` is true.
    std::string reason;

    /// Bind-pose measures (0 unless every required bone was found). Heights are
    /// along GW2's up axis (-Z), as a share of the head's height above the feet.
    float upright = 0;     ///< cosine between hips->head and straight up
    float handHeight = 0;  ///< the lower hand above the lower foot
    float hipHeight = 0;   ///< the hips above the lower foot

    const HumanoidBone* find(const std::string& human) const {
        for (const HumanoidBone& b : bones)
            if (b.human == human) return &b;
        return nullptr;
    }
};

/// @brief Maps a skeleton to Unity's humanoid bones.
///
/// Names: the part after the last ':' is looked up ("bone:COG", "Rig:bone:COG"
/// and "COG" are the same bone); "actionpoint:" nodes are never bones. Case is
/// ignored only when no exact name matches.
/// Chain: spine under hips, chest under spine, neck and head above them, each arm
/// under the chest, each leg under the hips and not under the spine, every limb
/// bone under the one before it. Fingers must hang from their hand, eyes and jaw
/// from the head; an optional bone in the wrong place is dropped, not fatal.
/// Pose (bind pose, GW2 model space, up = -Z): head above the feet, the line from
/// hips to head within 45 degrees of straight up, feet below the hips, left and
/// right limbs on two sides. Hands near the ground only make the verdict doubtful.
/// Every bone needs a finite position: a required one without fails, an optional one is left out.
/// A rig with no Spine01 uses Spine02 as its Spine (pedestrian NPC rigs).
HumanoidMap humanoid_map(const std::vector<ModelJoint>& joints);

} // namespace castlemist::exportgltf

#endif // CASTLEMIST_EXPORTGLTF_HUMANOID_MAP_H
