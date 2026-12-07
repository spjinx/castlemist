#pragma once
/// @file
/// @brief A small synthetic GW2-style character for the research export tests
///        (G2-T10): a seven-joint rig in GW2 space (height along -Z) with a
///        non-identity rest pose, two `actionpoint:` joints, three skinned
///        meshes grouped the way the assembler groups them (Body, Coat,
///        WeaponA1), a shape key, a material with diffuse, normal, emissive and
///        metal-rough maps, and three clips: a zero pose (every track holds the
///        bind local), a moving clip and a clip with a move speed.
///
/// Used by tests/test_ripper_research.cpp (the byte-identity golden) and by
/// cm_research_fixture (the GLB the Blender ctests import). Everything here is
/// deterministic: change it and the golden hashes in test_ripper_research.cpp
/// must be re-recorded against the pre-change writer.

#include "castlemist/extract/model_types.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::test_research {

using M4 = std::array<double, 16>;  // row-major, row vectors (p' = p * M): GW2's ModelJoint convention

inline M4 m4_identity() { return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; }

inline M4 m4_mul(const M4& a, const M4& b) {
    M4 r{};
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            double s = 0;
            for (int k = 0; k < 4; ++k) s += a[i * 4 + k] * b[k * 4 + j];
            r[i * 4 + j] = s;
        }
    return r;
}

// Rigid inverse (rotation + translation; the synthetic rig has unit scale).
inline M4 m4_rigid_inverse(const M4& m) {
    M4 r = m4_identity();
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) r[i * 4 + j] = m[j * 4 + i];
    for (int j = 0; j < 3; ++j) r[12 + j] = -(m[12] * r[0 * 4 + j] + m[13] * r[1 * 4 + j] + m[14] * r[2 * 4 + j]);
    return r;
}

// The joint's local bind matrix: rotation by quaternion q (xyzw), then translation t, for row vectors.
inline M4 m4_local(const float t[3], const float q[4]) {
    const double x = q[0], y = q[1], z = q[2], w = q[3];
    // Column-vector rotation R; row vectors use its transpose.
    const double R[9] = {1 - 2 * (y * y + z * z), 2 * (x * y - z * w),     2 * (x * z + y * w),
                         2 * (x * y + z * w),     1 - 2 * (x * x + z * z), 2 * (y * z - x * w),
                         2 * (x * z - y * w),     2 * (y * z + x * w),     1 - 2 * (x * x + y * y)};
    M4 m = m4_identity();
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) m[i * 4 + j] = R[j * 3 + i];
    m[12] = t[0];
    m[13] = t[1];
    m[14] = t[2];
    return m;
}

inline void quat_axis_angle(float out[4], double ax, double ay, double az, double degrees) {
    const double h = degrees * 3.14159265358979323846 / 360.0, s = std::sin(h);
    out[0] = static_cast<float>(ax * s);
    out[1] = static_cast<float>(ay * s);
    out[2] = static_cast<float>(az * s);
    out[3] = static_cast<float>(std::cos(h));
}

struct SynJoint {
    const char* name;
    int parent;
    float pos[3];
    double axis[3];
    double degrees;
};

// GW2 space: a character stands with its head toward -Z.
inline const SynJoint kJoints[] = {
    {"bone:Root", -1, {0, 0, 0}, {0, 0, 1}, 0},
    {"bone:Pelvis", 0, {0, 0, -40}, {1, 0, 0}, 30},
    {"bone:Spine", 1, {0, 0, -20}, {0, 1, 0}, 20},
    {"bone:Head", 2, {0, 1, -15}, {0, 0, 1}, -15},
    {"bone:HandR", 2, {10, 2, -5}, {0, 0, 1}, 45},
    {"actionpoint:RStowBack", 2, {0, 5, -10}, {0, 0, 1}, 90},
    {"actionpoint:RGripHand", 4, {2, 0, 0}, {1, 0, 0}, -60},
};
inline constexpr size_t kJointCount = sizeof(kJoints) / sizeof(kJoints[0]);

inline constexpr uint64_t kTokZero = 0x0102030405060708ull;  // above 2^31: an ID-property int would overflow
inline constexpr uint64_t kTokWalk = 0x0000000000004321ull;
inline constexpr uint64_t kTokWave = 0x0A0B0C0D0E0F1011ull;

// Bind world matrices of every joint (row vectors: world = local * parentWorld).
inline std::vector<M4> bind_worlds() {
    std::vector<M4> w(kJointCount);
    for (size_t i = 0; i < kJointCount; ++i) {
        float q[4];
        quat_axis_angle(q, kJoints[i].axis[0], kJoints[i].axis[1], kJoints[i].axis[2], kJoints[i].degrees);
        const M4 l = m4_local(kJoints[i].pos, q);
        w[i] = kJoints[i].parent < 0 ? l : m4_mul(l, w[static_cast<size_t>(kJoints[i].parent)]);
    }
    return w;
}

inline GVertex syn_vertex(double x, double y, double z, float u, float v, uint32_t joint) {
    GVertex g{};
    g.px = static_cast<float>(x);
    g.py = static_cast<float>(y);
    g.pz = static_cast<float>(z);
    g.nx = 0; g.ny = 0; g.nz = -1;
    g.tx = 1; g.ty = 0; g.tz = 0;
    g.bx = 0; g.by = 1; g.bz = 0;
    g.u = u; g.v = v;
    g.bidx[0] = joint;
    g.bwt[0] = 1;
    return g;
}

// A box of half size h around joint j's bind origin, rigidly bound to it.
inline ModelMeshCPU syn_box(const std::vector<M4>& worlds, uint32_t j, double h, const char* group) {
    ModelMeshCPU mesh;
    const M4& w = worlds[j];
    for (int k = 0; k < 8; ++k) {
        const double x = w[12] + ((k & 1) ? h : -h), y = w[13] + ((k & 2) ? h : -h), z = w[14] + ((k & 4) ? h : -h);
        mesh.vertices.push_back(syn_vertex(x, y, z, (k & 1) ? 1.f : 0.f, (k & 2) ? 1.f : 0.f, j));
    }
    static const uint32_t kIdx[36] = {0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4,
                                      2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5};
    mesh.indices.assign(std::begin(kIdx), std::end(kIdx));
    mesh.vertexCount = 8;
    mesh.hasTangents = true;
    mesh.hasSkin = true;
    mesh.materialIndex = 0;
    mesh.meshName = group;
    return mesh;
}

inline ModelTextureCPU syn_texture(uint32_t file_id, uint8_t r, uint8_t g, uint8_t b, bool normal) {
    ModelTextureCPU t;
    t.fileId = file_id;
    t.baseId = file_id;
    t.width = 2;
    t.height = 2;
    t.fmt = "RGBA";
    t.channels = "RGBA";
    t.isNormal = normal;
    for (int i = 0; i < 4; ++i) t.rgba.insert(t.rgba.end(), {r, g, b, 255});
    return t;
}

// A constant curve holding `dim` values.
inline castlemist::granny::Curve const_curve(std::vector<float> v) {
    castlemist::granny::Curve c;
    c.fmt = castlemist::granny::F_K32fC32f;
    c.dim = static_cast<int>(v.size());
    c.degree = 0;
    c.knots = {0.0f};
    c.controls = std::move(v);
    return c;
}

/// The synthetic character in GW2 space, as the assembler's build() leaves it
/// (before write_glb's mirror_x).
inline ModelPreview research_model() {
    ModelPreview mp;
    const std::vector<M4> worlds = bind_worlds();
    for (size_t i = 0; i < kJointCount; ++i) {
        ModelJoint j;
        j.name = kJoints[i].name;
        j.parent = kJoints[i].parent;
        for (int k = 0; k < 3; ++k) j.localPos[k] = kJoints[i].pos[k];
        quat_axis_angle(j.localQuat, kJoints[i].axis[0], kJoints[i].axis[1], kJoints[i].axis[2], kJoints[i].degrees);
        for (int k = 0; k < 3; ++k) j.pos[k] = static_cast<float>(worlds[i][12 + k]);
        const M4 inv = m4_rigid_inverse(worlds[i]);
        for (int k = 0; k < 16; ++k) j.invWorld[k] = static_cast<float>(inv[k]);
        mp.joints.push_back(j);
    }

    ModelMeshCPU body = syn_box(worlds, 2, 6, "Body");  // on the spine
    MorphTargetCPU jaw;
    jaw.name = "Jaw Width+";
    for (size_t v = 0; v < body.vertices.size(); ++v) jaw.delta.insert(jaw.delta.end(), {v % 2 ? 1.0f : -1.0f, 0, 0});
    jaw.weight = 0.25f;
    body.morphs.push_back(jaw);
    mp.meshes.push_back(body);
    mp.meshes.push_back(syn_box(worlds, 1, 4, "Coat"));      // on the pelvis
    mp.meshes.push_back(syn_box(worlds, 6, 2, "WeaponA1"));  // on the grip actionpoint

    mp.textures.push_back(syn_texture(1001, 200, 150, 120, false));
    mp.textures.push_back(syn_texture(1002, 128, 128, 255, true));
    mp.textures.push_back(syn_texture(1003, 255, 64, 0, false));
    mp.textures.push_back(syn_texture(1004, 0, 128, 255, false));
    ModelMaterialCPU mat;
    mat.index = 0;
    mat.materialFile = 5001;
    mat.materialName = "CharacterAtlas";
    mat.diffuseTex = 0;
    mat.normalTex = 1;
    mat.emissiveTex = 2;
    mat.metalRoughTex = 3;
    mp.materials.push_back(mat);

    namespace gr = castlemist::granny;
    // "zeropose": every joint's track holds its bind local transform.
    gr::Anim zero;
    zero.valid = true;
    zero.name = "zeropose";
    zero.duration = 1.0f;
    for (const ModelJoint& j : mp.joints) {
        gr::Track t;
        t.name = j.name;
        t.pos = const_curve({j.localPos[0], j.localPos[1], j.localPos[2]});
        t.ori = const_curve({j.localQuat[0], j.localQuat[1], j.localQuat[2], j.localQuat[3]});
        zero.tracks.push_back(t);
    }
    // "ugmrun f": the spine swings 0 -> 40 degrees about X over a second; the root moves forward.
    gr::Anim walk;
    walk.valid = true;
    walk.name = "ugmrun    f ";
    walk.duration = 1.0f;
    {
        gr::Track spine;
        spine.name = "bone:Spine";
        spine.ori.fmt = gr::F_K32fC32f;
        spine.ori.dim = 4;
        spine.ori.degree = 1;
        spine.ori.knots = {0.0f, 1.0f};
        float q0[4], q1[4];
        quat_axis_angle(q0, 1, 0, 0, 0);
        quat_axis_angle(q1, 1, 0, 0, 40);
        spine.ori.controls = {q0[0], q0[1], q0[2], q0[3], q1[0], q1[1], q1[2], q1[3]};
        walk.tracks.push_back(spine);
        gr::Track root;
        root.name = "bone:Root";
        root.pos.fmt = gr::F_K32fC32f;
        root.pos.dim = 3;
        root.pos.degree = 1;
        root.pos.knots = {0.0f, 1.0f};
        root.pos.controls = {0, 0, 0, 0, 30, 0};
        walk.tracks.push_back(root);
    }
    // "wave": the hand turns about Z.
    gr::Anim wave;
    wave.valid = true;
    wave.name = "wave";
    wave.duration = 0.5f;
    {
        gr::Track hand;
        hand.name = "bone:HandR";
        hand.ori.fmt = gr::F_K32fC32f;
        hand.ori.dim = 4;
        hand.ori.degree = 1;
        hand.ori.knots = {0.0f, 0.5f};
        float q0[4], q1[4];
        quat_axis_angle(q0, 0, 0, 1, 45);
        quat_axis_angle(q1, 0, 0, 1, 120);
        hand.ori.controls = {q0[0], q0[1], q0[2], q0[3], q1[0], q1[1], q1[2], q1[3]};
        wave.tracks.push_back(hand);
    }
    mp.animClips = {zero, walk, wave};
    mp.animClipTokens = {kTokZero, kTokWalk, kTokWave};
    mp.animationTokens = mp.animClipTokens;
    mp.animClipBank = {0, 777001, 777002};
    mp.animClipMoveSpeed = {0.0f, 260.0f, 0.0f};
    mp.hasAnimation = true;
    return mp;
}

// ---------------------------------------------------------------------------
// The edge-case character (R3 review): research_model() plus every identity
// hazard a name-based import trips over. Its own golden hashes pin the default
// writer on it (test_ripper_research.cpp); cm_research_fixture exports it for
// the Blender ctests.
//   joints 7/8   "bone:Dup" twice (same local, different parents)
//   joints 9/10  "bone:Ctl\x01" and "bone:Ctl": one glTF name once sanitised
//   joint 11     "" (the writer names it "<stem>_joint11")
//   joint 12     a second "actionpoint:RGripHand" (same local as joint 6)
//   joint 13     a 75-byte name (past Blender's 63-byte limit)
//   clips        a second "wave" moving differently, a 80-byte name, and a
//                valid clip that animates no joint (no glTF animation)
//   maps         three extra maps: decal (UV1, wired to occlusion), mask and
//                detail (no glTF slot), each its own colour
// ---------------------------------------------------------------------------

inline const std::string kLongJoint = "bone:" + std::string(70, 'L');
inline const std::string kLongClip = "ugmlong" + std::string(73, 'x');
inline constexpr uint64_t kTokWave2 = 0x0A0B0C0D0E0F1012ull;
inline constexpr uint64_t kTokLong = 0x0000000000007777ull;
inline constexpr uint64_t kTokNoJoint = 0x0000000000008888ull;
inline constexpr size_t kEdgeJointCount = 14;

struct EdgeJoint {
    std::string name;
    int parent;
    float pos[3];
    double axis[3];
    double degrees;
};

inline std::vector<EdgeJoint> edge_joints() {
    std::vector<EdgeJoint> out;
    for (const SynJoint& j : kJoints)
        out.push_back({j.name, j.parent, {j.pos[0], j.pos[1], j.pos[2]}, {j.axis[0], j.axis[1], j.axis[2]}, j.degrees});
    out.push_back({"bone:Dup", 2, {3, 0, -3}, {0, 0, 1}, 10});
    out.push_back({"bone:Dup", 3, {3, 0, -3}, {0, 0, 1}, 10});
    out.push_back({std::string("bone:Ctl\x01", 9), 1, {0, 4, 0}, {0, 1, 0}, 5});
    out.push_back({"bone:Ctl", 1, {0, -4, 0}, {0, 1, 0}, -5});
    out.push_back({"", 4, {1, 1, 1}, {1, 0, 0}, 0});
    out.push_back({"actionpoint:RGripHand", 10, {2, 0, 0}, {1, 0, 0}, -60});
    out.push_back({kLongJoint, 0, {0, 0, -70}, {0, 0, 1}, 0});
    return out;
}

inline std::vector<M4> edge_bind_worlds() {
    const std::vector<EdgeJoint> js = edge_joints();
    std::vector<M4> w(js.size());
    for (size_t i = 0; i < js.size(); ++i) {
        float q[4];
        quat_axis_angle(q, js[i].axis[0], js[i].axis[1], js[i].axis[2], js[i].degrees);
        const M4 l = m4_local(js[i].pos, q);
        w[i] = js[i].parent < 0 ? l : m4_mul(l, w[static_cast<size_t>(js[i].parent)]);
    }
    return w;
}

inline castlemist::granny::Track turn_track(const std::string& joint, double ax, double ay, double az, double from,
                                            double to, float duration) {
    namespace gr = castlemist::granny;
    gr::Track t;
    t.name = joint;
    t.ori.fmt = gr::F_K32fC32f;
    t.ori.dim = 4;
    t.ori.degree = 1;
    t.ori.knots = {0.0f, duration};
    float q0[4], q1[4];
    quat_axis_angle(q0, ax, ay, az, from);
    quat_axis_angle(q1, ax, ay, az, to);
    t.ori.controls = {q0[0], q0[1], q0[2], q0[3], q1[0], q1[1], q1[2], q1[3]};
    return t;
}

inline ModelPreview research_model_edge() {
    ModelPreview mp = research_model();
    namespace gr = castlemist::granny;
    const std::vector<EdgeJoint> js = edge_joints();
    const std::vector<M4> worlds = edge_bind_worlds();
    mp.joints.clear();
    for (size_t i = 0; i < js.size(); ++i) {
        ModelJoint j;
        j.name = js[i].name;
        j.parent = js[i].parent;
        for (int k = 0; k < 3; ++k) j.localPos[k] = js[i].pos[k];
        quat_axis_angle(j.localQuat, js[i].axis[0], js[i].axis[1], js[i].axis[2], js[i].degrees);
        for (int k = 0; k < 3; ++k) j.pos[k] = static_cast<float>(worlds[i][12 + k]);
        const M4 inv = m4_rigid_inverse(worlds[i]);
        for (int k = 0; k < 16; ++k) j.invWorld[k] = static_cast<float>(inv[k]);
        mp.joints.push_back(j);
    }
    // The zero pose holds every joint (the duplicates share their locals, so one track fits both).
    gr::Anim& zero = mp.animClips[0];
    zero.tracks.clear();
    for (const ModelJoint& j : mp.joints) {
        gr::Track t;
        t.name = j.name;
        t.pos = const_curve({j.localPos[0], j.localPos[1], j.localPos[2]});
        t.ori = const_curve({j.localQuat[0], j.localQuat[1], j.localQuat[2], j.localQuat[3]});
        zero.tracks.push_back(t);
    }
    gr::Anim wave2;
    wave2.valid = true;
    wave2.name = "wave";  // the same name as clip 2, another motion
    wave2.duration = 0.75f;
    wave2.tracks.push_back(turn_track("bone:HandR", 0, 0, 1, 45, -30, 0.75f));
    gr::Anim longc;
    longc.valid = true;
    longc.name = kLongClip;
    longc.duration = 0.5f;
    longc.tracks.push_back(turn_track("bone:Head", 1, 0, 0, 0, 25, 0.5f));
    gr::Anim nojoint;
    nojoint.valid = true;
    nojoint.name = "nojoint";
    nojoint.duration = 0.5f;
    nojoint.tracks.push_back(turn_track("bone:NotInThisRig", 1, 0, 0, 0, 25, 0.5f));
    mp.animClips.push_back(wave2);
    mp.animClips.push_back(nojoint);
    mp.animClips.push_back(longc);
    mp.animClipTokens = {kTokZero, kTokWalk, kTokWave, kTokWave2, kTokNoJoint, kTokLong};
    mp.animationTokens = mp.animClipTokens;
    mp.animClipBank = {0, 777001, 777002, 777003, 777004, 777005};
    mp.animClipMoveSpeed = {0.0f, 260.0f, 0.0f, 0.0f, 0.0f, 0.0f};

    // Three extra maps: decal on UV1 (glTF's occlusion slot), mask and detail with no slot.
    mp.textures.push_back(syn_texture(1005, 10, 220, 30, false));
    mp.textures.push_back(syn_texture(1006, 230, 20, 200, false));
    mp.textures.push_back(syn_texture(1007, 90, 60, 250, false));
    ModelMaterialCPU& mat = mp.materials[0];
    mat.extraTextures.push_back({4, 1, 1005, "decal", 0});
    mat.extraTextures.push_back({5, 0, 1006, "mask", 0});
    mat.extraTextures.push_back({6, 0, 1007, "detail", 0});
    return mp;
}

}  // namespace castlemist::test_research
