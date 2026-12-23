#ifndef CASTLEMIST_RIPPER_AVATAR_MANIFEST_H
#define CASTLEMIST_RIPPER_AVATAR_MANIFEST_H

// The avatar manifest (`<name>.avatar.json`, capability task G2-T2): a
// machine-readable record of what export_vrchat made, written next to the
// .glb/.fbx so the Unity builders read it instead of rediscovering bones,
// meshes and blend shapes by name. Schema:
// tools/unity/CastlemistAvatar/avatar-manifest.schema.json ("manifestVersion": 1).
//
// make_vrchat_ready (ripper/vrchat.h) fills a VrchatPrep while it folds,
// prunes and renames; avatar_manifest_json() turns it, the character manifest
// and the exported files into the JSON. Nothing here changes the model.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "castlemist/character/manifest.h"
#include "castlemist/exportgltf/gltf_export.h"
#include "castlemist/extract/model_types.h"

namespace castlemist::ripper {

inline constexpr int kAvatarManifestVersion = 1;

/// What became of one joint of the skeleton make_vrchat_ready was given.
struct VrchatJointFate {
    enum class Kind { Kept, Folded, Pruned };
    std::string original;  ///< the GW2 name ("bone:Spine02", "actionpoint:RightHand")
    Kind kind = Kind::Kept;
    std::string final_name;   ///< Kept: the exported name
    std::string folded_into;  ///< Folded: the exported joint that took its weight (never empty;
                              ///< a fold with no surviving destination is recorded as Pruned)
};

struct VrchatPhysBoneChain {
    std::string root;                  ///< exported name; the same as make_vrchat_ready's return
    std::vector<std::string> members;  ///< root first, then every exported descendant (depth first)
    std::string kind;                  ///< "hair", "cloth", "stem" or "back item"
};

/// A named actionpoint (weapon holster, hand grip, FX point) of the input skeleton,
/// kept as a transform whether or not it stays a joint.
struct VrchatActionpoint {
    std::string original;  ///< "actionpoint:RightHand"
    std::string name;      ///< "AP_RightHand" (its exported name when it is a joint)
    std::string parent;    ///< exported name of the nearest surviving ancestor ("" = none)
    bool in_skeleton = false;
    float pos[3] = {0, 0, 0};       ///< bind model-space origin, GW2 space and units
    float rot[4] = {0, 0, 0, 1};    ///< bind model-space rotation (xyzw), GW2 space
};

/// One mesh node of the written .glb (GltfExportResult::meshNodes), in node order.
struct VrchatMeshInfo {
    std::string piece;       ///< ModelMeshCPU::meshName after merging ("Body", "Coat", ...)
    std::string node;        ///< the glTF node's name
    int node_index = -1;     ///< the glTF node's index
    std::string fbx_object;  ///< the .fbx object castlemist_vrchat.py joins this node into
    uint32_t material = 0;   ///< index into the model's materials
    size_t vertices = 0;
    std::vector<std::string> blend_shapes;  ///< the node's morph targets as written (GltfEmittedMesh::morphTargets)
};

/// A prepared mesh the .glb does not carry (the writer skips it), and why.
struct VrchatOmittedMesh {
    std::string piece;
    uint32_t material = 0;
    std::string reason;  ///< "empty" (no triangle), "no material", or "not written"
};

struct AvatarClip {
    std::string name;
    float duration = 0;
    uint64_t token = 0;  ///< token64; 0 when unknown
};

struct VrchatMaterialInfo {
    std::string name;
    std::vector<std::string> maps;  ///< files write_vrchat_maps wrote for it (file names only)
};

/// Everything make_vrchat_ready knows that the .glb does not say.
struct VrchatPrep {
    bool valid = false;
    std::vector<VrchatJointFate> joints;                       ///< one per input joint, input order
    /// Unity HumanBodyBones name -> GW2 joint (kept only). The exported bone carries the
    /// Unity name, except Jaw: its bone is "JawBone" (see `joints`).
    std::vector<std::pair<std::string, std::string>> humanoid;
    std::vector<VrchatPhysBoneChain> chains;
    std::vector<VrchatActionpoint> actionpoints;
    std::string left_eye, right_eye;  ///< exported names; empty when the skeleton has none
    float left_eye_pos[3] = {0, 0, 0}, right_eye_pos[3] = {0, 0, 0};  ///< GW2 space and units
    std::vector<VrchatMeshInfo> meshes;          ///< the .glb's mesh nodes
    std::vector<VrchatOmittedMesh> omitted_meshes;
    std::vector<VrchatMaterialInfo> materials;
    std::vector<AvatarClip> clips;  ///< the .glb's animations, in its order, named as written
};

/// The .fbx object name castlemist_vrchat.py gives a .glb mesh node: it joins the
/// nodes "<piece>_<n>" of a piece into one object "<piece>".
std::string fbx_object_name(const std::string& gltf_node);

/// Fills prep.meshes / omitted_meshes / materials / clips from what the .glb writer
/// reported for the prepared model (`written`: export_model_gltf's result on it).
/// `maps` is (material name, file name) per map write_vrchat_maps wrote; `clips` the
/// model's clips (ModelPreview::animClips order) with their tokens.
void describe_avatar_export(const ModelPreview& model, const exportgltf::GltfExportResult& written,
                            const std::vector<std::pair<std::string, std::string>>& maps,
                            const std::vector<AvatarClip>& clips, VrchatPrep& prep);

/// GW2 model space -> the exported glTF frame (+Y up, right-handed): un-mirrored
/// x, then the avatar root's turn (assemble.cpp write_glb), times `scale`
/// (0.0254 for metres). (x, y, z) -> scale * (x, -z, -y).
std::array<double, 3> gw2_to_export(const float p[3], double scale);

/// A joint's bind model-space rotation (xyzw, GW2 space) from its invWorld,
/// scale and shear removed.
void joint_bind_rotation(const ModelJoint& j, float out_xyzw[4]);

/// A GW2 model-space rotation (xyzw) as the .glb orients that joint's node in the
/// exported frame: the avatar root's turn times the mirrored rotation (mirror_x).
/// An identity GW2 rotation becomes the root's turn itself.
std::array<double, 4> gw2_rotation_to_export(const float q[4]);

struct AvatarManifestInput {
    const character::CharacterManifest* character = nullptr;
    const VrchatPrep* prep = nullptr;
    std::string glb, fbx, notes, textures_dir;  ///< file names (not paths); empty when not written
    double scale = 0.0254;                       ///< GW2 units -> exported units
    bool animations = false;                     ///< false: "clips" is empty
    std::vector<AvatarClip> clips;
    std::string commit = "unknown";    ///< castlemist_build_commit()
    std::optional<bool> commit_dirty;  ///< castlemist_build_dirty(); nullopt = unknown
    std::string kind;                  ///< "model" for a plain model export; empty = an avatar (no "kind" key)
};

nlohmann::json avatar_manifest_json(const AvatarManifestInput& in);

/// What a plain model export (not the Character Ripper's avatar) says about its rig.
struct ModelHumanoidReport {
    bool humanoid = false;
    std::string manifest;  ///< the written `<stem>.avatar.json` (UTF-8 path); empty when none
    size_t bones = 0;      ///< humanoid bones mapped
    /// One plain line for the export's result: the map that was written, or why
    /// the model is no humanoid. Never empty.
    std::string note;
    std::string error;     ///< set when the map could not be written
};

/// The prep a plain model's manifest is made from: every joint kept under its own
/// name, the humanoid map of exportgltf::humanoid_map, eyes and actionpoints.
/// `valid` is false when the skeleton is no humanoid.
VrchatPrep model_humanoid_prep(const ModelPreview& model);

/// Writes `<stem>.avatar.json` beside a plain model's .glb when its skeleton
/// is a humanoid (exportgltf::humanoid_map): the same manifest the avatar export
/// writes, with "kind": "model", the bones under their GW2 names, GW2 units. Unity's
/// "Make Humanoid" and castlemist_vrchat.py read it. A model that is
/// no humanoid gets no file (a "kind": "model" manifest left there by an earlier
/// export is removed) and nothing else about its export changes.
/// `fbx_name`: the .fbx beside it (file name), empty when there is none. Never throws.
ModelHumanoidReport write_model_humanoid_manifest(const ModelPreview& model, const std::string& glb_path_utf8,
                                                  const std::string& fbx_name = {});

/// The commit this binary was built from: HEAD of the source tree when the ripper
/// layer was last built (cmake/BuildCommit.cmake regenerates it on every build and
/// recompiles only when it changed). "unknown" when git or the tree was not available.
std::string castlemist_build_commit();
/// Whether that tree had uncommitted changes to tracked files at build time; nullopt
/// when unknown.
std::optional<bool> castlemist_build_dirty();

/// Writes `manifest` to `path_utf8` through the shared atomic writer (core/write_atomic.h):
/// the path holds either the complete manifest or what it held before. The temporary file
/// is created exclusively beside it (`<name>.tmp-...`, or a short `.<16 hex>.tmp` of its own
/// when the manifest's name leaves no room within the 255-character limit), so concurrent
/// writers never share one and no existing file is truncated. Paths past MAX_PATH work.
/// False with `error` set when any step fails (the temporary file, ours, is removed).
///
/// Known limitation (review A8): concurrent exports to the same name are not serialised.
/// export_vrchat publishes the .glb, .fbx, texture PNGs, notes and this manifest one file at
/// a time, each replaced on its own. Two exports of different looks to the same folder and
/// name that overlap can both report success and leave a mixed set (one export's .glb next to
/// the other's manifest). Run one export per output name at a time; nothing checks this.
bool write_avatar_manifest(const std::string& path_utf8, const nlohmann::json& manifest, std::string& error);

} // namespace castlemist::ripper

#endif // CASTLEMIST_RIPPER_AVATAR_MANIFEST_H
