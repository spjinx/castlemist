#ifndef CASTLEMIST_RIPPER_FACE_MORPHS_H
#define CASTLEMIST_RIPPER_FACE_MORPHS_H

// The character creator's face sliders on a rigged character. Which sliders a race and sex has,
// their names and ranges come from the game's content records (format/face_sliders.h). A slider
// drives a named shape of the face, ear or horn model, or a bone region of the race's Composite
// (faceBoneScales): sizes and places of bones in their own local change, which carry down to the
// bones under them, so ears, horns and hair follow.
//
// On a model each slider is up to two shape keys (Unity / VRChat blendshapes only run 0..100):
// "<name>+" is its high end and "<name>-" its low one, each as far as the game goes. The mesh
// without them is the model as the file has it. A bone region has no shape in the game: its keys
// are baked from the moved bones. The default weights show the wanted position; no position is
// the middle, where the game's own characters leave a slider. docs/research/gw2-face-morphs.md.
//
// The game's data and rules were found by Ridwan Hidayatullah (the original Castlemist, MIT,
// commits ed2c257 and a18fea9).

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "castlemist/extract/model_types.h"
#include "castlemist/format/composite.h"
#include "castlemist/format/face_sliders.h"

struct Gw2Dat;

namespace castlemist::ripper {

/// A race's sliders and what the bone regions of one of its faces do.
struct FaceRig {
    face::SliderSet set;
    std::vector<composite::BoneScaleGroup> regions;   ///< the ones a slider drives
    /// Whether a slider drives the model shape of this name (MorphTargetCPU::token).
    bool has_shape(uint64_t token) const;
};

FaceRig make_face_rig(face::SliderSet set, const composite::CompositeRace& race, int face_index);

/// The slider sets of the archive, read once and kept. Empty when it has none this can read.
std::shared_ptr<const std::vector<face::SliderSet>> face_slider_sets(Gw2Dat& dat);

/// The bare-body style (CompositeRace::skin_styles) of a body: @p chosen when there is one, else what the
/// game's list of body types has for @p physique, else the first. The list has some sizes twice, once with
/// each skin: the first of them counts.
int skin_style_of(Gw2Dat& dat, const composite::CompositeRace& race, int physique, int chosen);
int skin_style_of(const face::SliderSet* set, const composite::CompositeRace& race, int physique, int chosen);

/// make_face_rig from the archive; null when the race has no sliders there.
std::shared_ptr<const FaceRig> load_face_rig(Gw2Dat& dat, const composite::CompositeRace& race, int face_index);

/// Drops the file's own shapes (MorphTargetCPU::token set) no slider drives; all with no rig.
void keep_face_shapes(ModelPreview& model, const FaceRig* rig);

/// Turns the shapes keep_face_shapes left and the bone regions into the slider keys above, on
/// every mesh they move. `values`: slider -> 0..1 (missing = 0.5, the middle) sets the default
/// weights; with `as_made` all are 0: the face as the model is. Needs the race skeleton's bind
/// pose (joints by name). Returns the number of meshes that received keys.
size_t add_face_morphs(ModelPreview& model, const FaceRig& rig, const std::map<std::string, float>& values = {},
                       bool as_made = false);

/// The weight of each of `mesh`'s morphs, in order, under `values`: what add_face_morphs
/// gives the slider keys as their default weights, so a preview posed with these (extract's
/// shaped_vertices) shows what an export with the same values writes. Other keys keep theirs.
std::vector<float> face_morph_weights(const ModelMeshCPU& mesh, const FaceRig& rig, const std::map<std::string, float>& values);

/// How far each slider moves a vertex the view draws, at the end that moves it most, in GW2
/// inches: 0 = nothing on this model.
std::map<std::string, float> face_slider_reach(const ModelPreview& model, const FaceRig& rig);

/// For a view that has the shapes and poses the bones itself: the weight of each of the game's
/// shapes (by token; the ones at 0 left out) ...
std::vector<std::pair<uint64_t, float>> face_shape_weights(const FaceRig& rig, const std::map<std::string, float>& values);

/// ... and where the bone regions put the joints whose bone -> model matrices are `world`
/// (row vectors), all regions at once, as the game does.
std::vector<std::array<double, 16>> face_worlds(const std::vector<ModelJoint>& joints,
                                                const std::vector<std::array<double, 16>>& world, const FaceRig& rig,
                                                const std::map<std::string, float>& values);

/// The factors in that on each joint's place on its parent (1: as it is).
std::vector<std::array<double, 3>> face_place_factors(const std::vector<ModelJoint>& joints, const FaceRig& rig,
                                                      const std::map<std::string, float>& values);

/// VRChat's face keys -- "Blink", "Blink_L", "Blink_R" and the visemes
/// "vrc.v_aa" .. "vrc.v_th" -- made by hand on the face bones (jaw opening, mouth
/// corners, lips, eyelids), appended to the meshes they move. Approximate: the
/// game has no visemes to take them from. Its files do hold blend shapes, but no
/// name among them is a speech sound (docs/research/gw2-blend-shapes.md: 406
/// models; face-shape choices, breaking props, gliders). Returns the number of meshes that received keys.
size_t add_vrchat_face_keys(ModelPreview& model);
const std::vector<std::string>& vrchat_face_key_names();

} // namespace castlemist::ripper

#endif // CASTLEMIST_RIPPER_FACE_MORPHS_H
