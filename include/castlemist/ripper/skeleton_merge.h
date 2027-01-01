#ifndef CASTLEMIST_RIPPER_SKELETON_MERGE_H
#define CASTLEMIST_RIPPER_SKELETON_MERGE_H

// Building one rigged character out of separately extracted models: armor,
// body parts and back items share the race skeleton by joint NAME (their own
// joint numbering differs), and weapons are moved onto a holster/hand joint.
// Joint matrices follow ModelJoint: row vectors, invWorld = model -> bone.

#include <array>
#include <cstddef>
#include <string>
#include <vector>

#include "castlemist/extract/model_types.h"

namespace castlemist::ripper {

/// Appends `src`'s meshes, materials and textures to `dst`, re-pointing every
/// vertex's bone indices at `dst`'s joints by name. Joints `dst` lacks (cape
/// bones) are appended, parented to the dst joint named like their src parent, and keep
/// their bind pose: where `src` has that parent at another place, turn or size, their local
/// bind is worked out again, so an export at rest stands where the geometry (and the preview) is.
/// An empty `dst` simply takes `src`'s skeleton. Returns the index of the
/// first appended mesh. `even_bones`: as attach_skinned().
size_t merge_into(ModelPreview& dst, const ModelPreview& src, bool even_bones = false);

/// merge_into, after turning and moving `src` (never resizing it) so its `joint` lands on
/// `dst`'s joint of the same name (bind pose): geometry and the joints `dst` lacks move with it. A cape made
/// for another race then hangs from this body's back holster instead of where that
/// race's back is (after upstream castlemist 92f9ed7, Ridwan Hidayatullah, MIT).
/// Plain merge_into when either side lacks the joint or the two already coincide.
size_t merge_aligned(ModelPreview& dst, const ModelPreview& src, const std::string& joint, bool even_bones = false);

/// Places `weapon` so its `weapon_joint` sits on `dst`'s `body_joint` (bind
/// pose) and appends its geometry rigidly skinned to that body joint; the
/// weapon's own joints are not added. False (nothing appended) if either
/// joint is missing.
bool attach_rigid(ModelPreview& dst, const ModelPreview& weapon, const std::string& weapon_joint,
                  const std::string& body_joint);

/// Places a self-rigged attachment (a back item with its own bones, hung from
/// the shared root) so its `src_joint` sits on `dst`'s `body_joint`: geometry
/// and src's own joints move there, src's root-level joints are re-parented to
/// `body_joint`, and joints `dst` already has (the root) collapse onto it. A skinned one with a
/// body bone's name (a pet's own Spine03) stays apart, as "back:" + the name, so the body's clips
/// do not move it. Its bones stay animatable. An empty `src_joint` is src's origin.
/// `even_bones`: take the size out of its skinned bones, geometry as it is (a posed src: an uneven size
/// under a turned bone is one an export cannot say). False (nothing appended) if either joint is missing.
bool attach_skinned(ModelPreview& dst, const ModelPreview& src, const std::string& src_joint,
                    const std::string& body_joint, bool even_bones = false);

/// Moves `m`'s joints as worn armor does (native/bone_offset.hpp), with the joints under them, in the bind pose and in
/// every clip. The geometry stays where it is. Returns how many joints moved. Before gear is attached to them.
size_t move_sockets(ModelPreview& m, const std::vector<castlemist::model::BoneOffset>& moves);

/// Makes the joints `names` of `m` `size` times as big, in the bind pose and in every clip, so what is attached to
/// them is too. Their place and turn, and the joints under them, stay. Before gear is attached to them.
void size_sockets(ModelPreview& m, const std::vector<std::string>& names, float size);

/// Makes the pose of `clip` at `t` seconds `m`'s own rest: positions, normals, tangents and blend shapes are
/// skinned into it, and the joints' binds follow, with the weights kept. A joint keeps the size it had; what the
/// pose resizes is in the geometry. False, and `m` untouched, when the pose is the rest `m` has.
/// `m`'s own clips are measured from the old rest: do not play them on it afterwards.
bool pose_at_rest(ModelPreview& m, const castlemist::granny::Anim& clip, float t);

/// A joint's bind local transform (x y z, quat x y z w) recomputed from the
/// invWorld matrices -- what attach_skinned writes for re-parented joints. @p scale: its three
/// scales too, when given.
std::array<float, 7> local_from_bind(const ModelPreview& m, size_t joint, float* scale = nullptr);

} // namespace castlemist::ripper

#endif // CASTLEMIST_RIPPER_SKELETON_MERGE_H
