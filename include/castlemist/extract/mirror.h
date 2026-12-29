/// @file
/// @brief GW2's left-handed model data made right-handed, for exports.
/// @ingroup extract
#pragma once

#include <vector>

#include "castlemist/extract/model_types.h"

namespace castlemist::extract {

/// GW2 model space is left-handed (Z down, X/Y east/north); glTF is
/// right-handed, so a rotation alone exports a mirror image ("Left" bones on the
/// character's right, writing that reads backwards). Reflects X in place: vertices,
/// normals, tangent frames, blend-shape deltas, triangle winding, and the skeleton's
/// bind data (S*M*S). Animation clips are dropped (not mirrored).
void mirror_x(ModelPreview& model);

/// The same reflection for animation clips: every track's local position (x),
/// rotation (x,y,z,w -> x,-y,-z,w) and scale/shear (S*M*S), matching what
/// mirror_x does to the joints. Curves of an unexpected width are left as they are.
void mirror_x(std::vector<castlemist::granny::Anim>& clips);

/// A copy of what a glTF mesh, skin and animation are written from (meshes, materials,
/// joints, clips), mirrored. Nothing else is copied: no textures, no effects.
ModelPreview mirrored_geometry(const ModelPreview& model);

}  // namespace castlemist::extract
