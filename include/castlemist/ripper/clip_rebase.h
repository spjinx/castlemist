#ifndef CASTLEMIST_RIPPER_CLIP_REBASE_H
#define CASTLEMIST_RIPPER_CLIP_REBASE_H

// The bind-pose contract for animated characters (T05-F01).
//
// GW2's clips hold each joint's local transform on the game's skeleton. VRChat
// preparation folds joints (Spine02, Pelvis, the twist bones) and re-parents the
// eyes, and a physique moves joints in their own frame; both change the bind pose
// under the clips. rebase_clips re-expresses every clip on the changed skeleton so
// that, at every sample the glTF writer takes, each kept joint has the world
// transform the clip gives it on the skeleton it was authored for -- with a
// physique's turn applied before the clip's local and its factors on the clip's place, exactly as
// apply_physique moves the bind. A clip that holds the authored bind pose
// therefore plays the changed skeleton's bind pose.
//
// A physique's size can reach the joints under a joint (ripper/physique.h). In the game
// those joints then live in a stretched space. The exported bones keep unit scale, so
// the size is baked into the vertices and into each joint's place: at every sample a
// kept joint's origin is where the game's rule puts it, and its axes turn as the clip
// turns them. A vertex on one joint then has the shape the rule gives while every passed
// size is even (x = y = z) or the joints under it hold their bind turn; a joint that turns
// under an uneven size keeps the stretch of its bind pose, where the rule would shear it.
// A vertex shared by joints the body type changes differently is exact in the bind pose only:
// in a clip it can be off (up to about 2 inches on Norn Female's first body type).
//
// Where the passed sizes are even and only its place changes on a joint, its curves are kept and
// only its places grow; the other changed joints are keyed again at the writer's rate.
//
// The reference is the pose the writer gives the authored skeleton: each track
// sampled over its bind local with only the scale's diagonal (glTF carries no
// off-diagonal scale or shear, rebased or not). Against it the whole world
// transform is compared -- origin and the full 3x3 linear part, so a lost
// reflection, a wrong scale or a shear the writer cannot carry is reported.
//
// Joint matrices follow ModelJoint: row-major, row vectors (p' = p * M).

#include <array>
#include <cstddef>
#include <string>
#include <vector>

#include "castlemist/extract/model_types.h"

namespace castlemist::ripper {

/// The rate export_character (assemble.cpp) samples clips at; rebased clips are
/// keyed at exactly the writer's sample times for it (exportgltf::animation_sample_times).
constexpr int kCharacterClipFps = 30;

/// How far a kept joint's world transform may stray from the authored one, at any
/// writer sample, for the contract to hold: model units (GW2 inches; 1e-3 in =
/// 0.0254 mm), radians, and for the linear part each transformed basis vector's
/// difference relative to its authored length (at least 1).
constexpr double kClipRebasePositionTolerance = 1e-3;
constexpr double kClipRebaseRotationTolerance = 1e-4;
constexpr double kClipRebaseLinearTolerance = 1e-4;

struct ClipRebaseReport {
    size_t clips = 0;     ///< clips that needed a joint re-expressed
    size_t stretched = 0; ///< tracks that kept their curves, with the places made bigger or smaller
    size_t baked = 0;     ///< tracks written (rebased joints)
    /// Tracks of authored joints the new skeleton no longer has (folded or pruned), summed over
    /// clips: left in the clip, ignored by the writer. Their motion reaches the kept joints through
    /// the kept children; a folded leaf (a twist bone) loses its own.
    size_t orphaned = 0;
    /// Worst world-space difference on a kept joint after rebasing, over every clip and
    /// writer sample (the contract's residual): model units, radians (pi when one side is
    /// reflected and the other not) and the relative linear residual (scale, sign, shear).
    double max_position_error = 0;
    double max_rotation_error = 0;
    double max_linear_error = 0;
    /// Rebased keys whose new parent's side (below the common ancestor) could not be
    /// inverted -- a zero scale on it: written finite, but wrong.
    size_t singular = 0;
    /// A non-finite value in a rebased local or a compared world transform.
    bool non_finite = false;
    std::string worst;  ///< "<clip> <joint>" where the contract failed worst, for diagnostics
    bool holds() const {
        return !non_finite && singular == 0 && max_position_error <= kClipRebasePositionTolerance &&
               max_rotation_error <= kClipRebaseRotationTolerance && max_linear_error <= kClipRebaseLinearTolerance;
    }
};

/// A row-major row-vector 4x4 (ModelJoint's convention).
using JointMatrix = std::array<double, 16>;

/// Re-expresses `model.animClips` -- authored for `authored` (the skeleton before it
/// changed; joints matched to `model.joints` by name) -- on `model.joints`.
/// `pre` is empty or holds one matrix per `authored` joint, applied before that joint's
/// animated local (a physique's delta, in the joint's own frame). `passed` is empty or
/// holds, per `authored` joint, the size (x y z factors, in its own frame) it hands to the
/// joints under it: their places are stretched by it, their axes are not. `places` is empty or
/// holds, per `authored` joint, the factors on its own animated place, along its parent's axes
/// (ripper/bone_rule.h). Only tracks whose
/// joint's relation to its parent changed are re-keyed (linearly, at the writer's
/// sample times for `fps`): those with an animated joint between them and their new
/// parent, and -- in a clip the writer emits -- those whose new static bind local is
/// not the local the clip wants (a constant track); with an uneven `passed` size also
/// those under a joint that turns below it. Every other track is left as it
/// was, including tracks of joints the new skeleton lacks (the writer ignores them).
/// Then, when any relation changed, the contract is checked over every sample of
/// every clip the writer emits.
ClipRebaseReport rebase_clips(ModelPreview& model, const std::vector<ModelJoint>& authored,
                              const std::vector<JointMatrix>& pre = {}, int fps = kCharacterClipFps,
                              const std::vector<std::array<double, 3>>& passed = {},
                              const std::vector<std::array<double, 3>>& places = {});

/// The world matrices of every joint of `model` at time `t` of clip `clip`, as the glTF
/// writer animates them: each joint's track sampled over its bind local (only the
/// scale's diagonal, as the writer emits it), then composed down the hierarchy.
std::vector<JointMatrix> clip_world_pose(const ModelPreview& model, size_t clip, float t);

} // namespace castlemist::ripper

#endif // CASTLEMIST_RIPPER_CLIP_REBASE_H
