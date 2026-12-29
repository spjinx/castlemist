#ifndef CASTLEMIST_RIPPER_PHYSIQUE_H
#define CASTLEMIST_RIPPER_PHYSIQUE_H

// Physiques (the character creator's body types) on a rigged character.
//
// A race's Composite lists them as bone-scale presets (bodyBoneScales): groups
// (chest, hips, shoulders, legs, ...) with a slider value, each changing named
// bones: a turn, a size and how far out each sits on its parent. The rule, the
// same for every view and export, is in ripper/bone_rule.h.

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
/// size, turn and place, and the joints' bind poses follow, so the rig stays
/// consistent. The bones keep unit scale: a size that carries down is baked into
/// the vertices and into the places of the joints under it. The model's clips
/// are rebased onto the moved bind (each moved joint's delta applied before its
/// animated local, places times their factors and the carried sizes, ripper/clip_rebase.h);
/// `clips`, when given, receives that report. Returns how many joints it moved.
size_t apply_physique(ModelPreview& model, const composite::BoneScalePreset& preset,
                      ClipRebaseReport* clips = nullptr);

struct FaceRig;   // ripper/face_morphs.h

/// A body type and face settings as one change per joint, for a view that skins on the GPU
/// (render/gw2bgfx_view.h BoneShape). 4x4, row vectors.
struct JointShape {
    std::string joint;
    std::array<float, 16> local;  // before the joint's turn on its parent; carries down (with the carried size)
    std::array<float, 3> place;   // factors on the joint's place on its parent, along the parent's axes
    std::array<float, 16> skin;   // of what the joint itself moves, in its own axes
};

/// What `preset` (none: null) and the bone regions of `face` (none: null) at `face_sliders`
/// (ripper/face_morphs.h) do to `skeleton`, the race's rig. Empty when nothing moves.
/// Posed by a view, it is the game's rule in every pose (the view's bones may have a size).
std::vector<JointShape> body_shape(const ModelPreview& skeleton, const composite::BoneScalePreset* preset,
                                   const FaceRig* face, const std::map<std::string, float>& face_sliders);

} // namespace castlemist::ripper

#endif // CASTLEMIST_RIPPER_PHYSIQUE_H
