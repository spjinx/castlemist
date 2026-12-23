#ifndef CASTLEMIST_RIPPER_PHYSIQUE_H
#define CASTLEMIST_RIPPER_PHYSIQUE_H

// Physiques (the character creator's body types) on a rigged character.
//
// A race's Composite lists them as bone-scale presets (bodyBoneScales): groups
// (chest, hips, shoulders, legs, ...) with a slider weight, each moving named
// bones -- per bone 9 deltas in its own frame at full weight: rotation in
// degrees (x y z), scale (x y z, added to 1), offset (x y z). A flag bit (2)
// applies a left bone's deltas to its right twin too.
//
// The rule, the same as the bone viewer's. It is read off the files, not off the
// game's code: in the bone's own frame the size comes first, then the turn, then the move. Turn and
// move carry down to the child bones. So does the size -- a bigger hand has
// bigger fingers -- unless flag bit 1 is set: then the size stays on the bone
// and its children neither grow nor move for it. (Whether the game moves a child's
// place for a kept size is not known.)

#include <array>
#include <cstddef>
#include <map>
#include <string>
#include <vector>

#include "castlemist/extract/model_types.h"
#include "castlemist/format/composite.h"
#include "castlemist/ripper/clip_rebase.h"

namespace castlemist::ripper {

/// Bakes `preset` into `model` by the rule above: the vertices take their bones'
/// size, turn and move, and the joints' bind poses follow, so the rig stays
/// consistent. The bones keep unit scale: a size that carries down is baked into
/// the vertices and into the places of the joints under it. The model's clips
/// are rebased onto the moved bind (each moved joint's delta applied before its
/// animated local, places stretched by the carried sizes, ripper/clip_rebase.h);
/// `clips`, when given, receives that report. A preset without a carried size
/// gives what it always gave. Returns how many joints it moved.
size_t apply_physique(ModelPreview& model, const composite::BoneScalePreset& preset,
                      ClipRebaseReport* clips = nullptr);

/// A body type and face settings as one change per joint, for a view that skins on the GPU
/// (render/gw2bgfx_view.h BoneShape). 4x4, row vectors.
struct JointShape {
    std::string joint;
    std::array<float, 16> local;  // before the joint's place on its parent; carries down (with the carried size)
    std::array<float, 16> skin;   // of what the joint itself moves, in its own axes
};

/// What `preset` (none: null) and `face_sliders` (ripper/face_morphs.h) do to `skeleton`, the
/// race's rig: apply_physique and add_face_morphs, measured on it. Empty when nothing moves.
/// Posed by a view, it is the game's rule in every pose (the view's bones may have a size).
std::vector<JointShape> body_shape(const ModelPreview& skeleton, const composite::BoneScalePreset* preset,
                                   const std::map<std::string, float>& face_sliders);

} // namespace castlemist::ripper

#endif // CASTLEMIST_RIPPER_PHYSIQUE_H
