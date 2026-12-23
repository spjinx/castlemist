#ifndef CASTLEMIST_RIPPER_FACE_MORPHS_H
#define CASTLEMIST_RIPPER_FACE_MORPHS_H

// Face-detail blend shapes, modelled on the Total Makeover Kit's sliders (head
// shape, mouth, nose, eyes). GW2 drives these sliders through its face rig
// (bone:Jaw, bone:Chin, bone:Nose, cheek / lip / brow / eyelid bones), but the
// per-slider bone data lives in the client, not the dat -- so each slider here
// is an authored bone deformation (scale / rotate / move about the bone's own
// pivot, carried down the hierarchy), baked through the skin weights into
// per-vertex offsets. Every slider becomes two shape keys, "<name>+" and
// "<name>-" (Unity / VRChat blendshapes only run 0..100), and a slider value
// (0..1, 0.5 = the middle tick) sets their default weights.

#include <map>
#include <string>
#include <vector>

#include "castlemist/extract/model_types.h"

namespace castlemist::ripper {

/// The slider names, in makeover-kit order (head shape, mouth, nose, eyes).
const std::vector<std::string>& face_slider_names();

/// Adds "<slider>+" / "<slider>-" morph targets to every mesh of `model` that
/// any slider moves (vertices skinned to the face rig: face, ears, hair,
/// scalp, a helm...). `values`: slider -> 0..1 (0.5 neutral; missing = 0.5)
/// sets the default weights. Needs the race skeleton's bind pose (joints by
/// name); returns the number of meshes that received targets.
size_t add_face_morphs(ModelPreview& model, const std::map<std::string, float>& values = {});

/// The weight of each of `mesh`'s morphs, in order, under `values`: what add_face_morphs
/// gives the slider keys as their default weights, so a preview posed with these (extract's
/// shaped_vertices) shows what an export with the same values writes. Other keys keep theirs.
std::vector<float> face_morph_weights(const ModelMeshCPU& mesh, const std::map<std::string, float>& values);

/// How far each slider (face_slider_names order) moves a vertex the view draws, at the end
/// that moves it most, in GW2 inches: 0 = nothing on this model (its face has no part on the
/// bones the slider moves).
std::vector<float> face_slider_reach(const ModelPreview& model);

/// VRChat's face keys -- "Blink", "Blink_L", "Blink_R" and the visemes
/// "vrc.v_aa" .. "vrc.v_th" -- from the same face rig (jaw opening, mouth
/// corners, lips, eyelids), appended to the meshes they move. Approximate: the
/// game has no visemes to take them from. Its files do hold blend shapes, but no
/// name among them is a speech sound (docs/research/gw2-blend-shapes.md: 406
/// models; face-shape choices, breaking props, gliders). Returns the number of meshes that received keys.
size_t add_vrchat_face_keys(ModelPreview& model);
const std::vector<std::string>& vrchat_face_key_names();

} // namespace castlemist::ripper

#endif // CASTLEMIST_RIPPER_FACE_MORPHS_H
