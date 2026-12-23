/// @file
/// @brief The bind-pose contract for animated characters (T05-F01, ripper/clip_rebase.h), data-free:
///        a synthetic GW2-style humanoid (spine, pelvis, twist bones, eyes under a face joint)
///        with a rest clip and a moving clip, through VRChat folding, a physique, both, and the
///        exported .glb. World-space invariants, tolerances from clip_rebase.h.

#include "test_framework.h"

#include "research_synthetic.h"
#include "ripper_physique_before.h"
#include "ripper_physique_rule.h"

#include "castlemist/exportgltf/gltf_export.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/clip_rebase.h"
#include "castlemist/ripper/physique.h"
#include "castlemist/ripper/vrchat.h"

#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <map>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

using namespace castlemist::ripper;
namespace tr = castlemist::test_research;
namespace gr = castlemist::granny;
namespace fs = std::filesystem;
using nlohmann::json;
using tr::M4;

namespace {

struct HJoint {
    const char* name;
    int parent;
    float pos[3];
    double axis[3];
    double degrees;
};

// GW2 space (height along -Z), every joint with its own non-trivial bind rotation.
const HJoint kHumanoid[] = {
    {"bone:root", -1, {0, 0, 0}, {0, 0, 1}, 0},
    {"bone:COG", 0, {0, 0, -38}, {0, 0, 1}, 5},             // 1  Hips
    {"bone:Pelvis", 1, {0, 0.5f, 1}, {1, 0, 0}, 10},        // 2  folded
    {"bone:HipL", 2, {4, 0, 2}, {0, 1, 0}, 170},            // 3  LeftUpperLeg
    {"bone:KneeL", 3, {0, 0, -18}, {1, 0, 0}, 5},           // 4  LeftLowerLeg
    {"bone:Spine01", 1, {0, 0, -4}, {1, 0, 0}, -5},         // 5  Spine
    {"bone:Spine02", 5, {0, 0.3f, -5}, {0, 1, 0}, 8},       // 6  folded
    {"bone:Spine03", 6, {0, 0, -6}, {1, 0, 0}, 12},         // 7  Chest
    {"bone:Neck01", 7, {0, 0, -8}, {1, 0, 0}, -10},         // 8  Neck
    {"bone:Head", 8, {0, 0, -4}, {0, 0, 1}, 4},             // 9  Head
    {"bone:FaceRoot", 9, {0, -2, -3}, {0, 1, 0}, 15},       // 10 pruned once the eyes leave it
    {"bone:EyeL", 10, {1.2f, -1, -1}, {0.6, 0.8, 0}, 20},       // 11 LeftEye, re-parented to Head
    {"bone:ClavicleL", 7, {3, 0, -6}, {0, 0, 1}, 90},       // 12 LeftShoulder
    {"bone:ShoulderL", 12, {6, 0, 0}, {0, 0, 1}, -20},      // 13 LeftUpperArm
    {"bone:TwistElbowL", 13, {5, 0, 0}, {1, 0, 0}, 30},     // 14 folded (a leaf)
    {"bone:ElbowL", 13, {11, 0, 0}, {0, 0, 1}, 15},         // 15 LeftLowerArm
    {"bone:TwistWristL", 15, {5, 0, 0}, {1, 0, 0}, -20},    // 16 folded
    {"bone:WristL", 15, {10, 0, 0}, {0, 1, 0}, 10},         // 17 LeftHand
};
constexpr size_t kHumanoidCount = sizeof(kHumanoid) / sizeof(kHumanoid[0]);

std::vector<M4> humanoid_worlds() {
    std::vector<M4> w(kHumanoidCount);
    for (size_t i = 0; i < kHumanoidCount; ++i) {
        float q[4];
        tr::quat_axis_angle(q, kHumanoid[i].axis[0], kHumanoid[i].axis[1], kHumanoid[i].axis[2], kHumanoid[i].degrees);
        const M4 l = tr::m4_local(kHumanoid[i].pos, q);
        w[i] = kHumanoid[i].parent < 0 ? l : tr::m4_mul(l, w[static_cast<size_t>(kHumanoid[i].parent)]);
    }
    return w;
}

gr::Curve linear(int dim, std::vector<float> knots, std::vector<float> controls) {
    gr::Curve c;
    c.fmt = gr::F_K32fC32f;
    c.dim = dim;
    c.degree = 1;
    c.knots = std::move(knots);
    c.controls = std::move(controls);
    return c;
}

// A rotation track turning from `a` to `b` to `c` degrees about `axis`, on top of the bind rotation.
gr::Track turning(const ModelJoint& j, double ax, double ay, double az, double a, double b, double c) {
    gr::Track t;
    t.name = j.name;
    std::vector<float> ctl;
    for (double deg : {a, b, c}) {
        float d[4];
        tr::quat_axis_angle(d, ax, ay, az, deg);
        const float* q = j.localQuat;  // d then the bind rotation (column vectors: q * d)
        ctl.insert(ctl.end(), {q[3] * d[0] + q[0] * d[3] + q[1] * d[2] - q[2] * d[1],
                               q[3] * d[1] - q[0] * d[2] + q[1] * d[3] + q[2] * d[0],
                               q[3] * d[2] + q[0] * d[1] - q[1] * d[0] + q[2] * d[3],
                               q[3] * d[3] - q[0] * d[0] - q[1] * d[1] - q[2] * d[2]});
    }
    t.ori = linear(4, {0.0f, 0.4f, 0.95f}, ctl);
    t.pos = tr::const_curve({j.localPos[0], j.localPos[1], j.localPos[2]});
    return t;
}

constexpr size_t kRest = 0, kMove = 1;

ModelPreview humanoid() {
    ModelPreview mp;
    const std::vector<M4> worlds = humanoid_worlds();
    for (size_t i = 0; i < kHumanoidCount; ++i) {
        ModelJoint j;
        j.name = kHumanoid[i].name;
        j.parent = kHumanoid[i].parent;
        for (int k = 0; k < 3; ++k) j.localPos[k] = kHumanoid[i].pos[k];
        tr::quat_axis_angle(j.localQuat, kHumanoid[i].axis[0], kHumanoid[i].axis[1], kHumanoid[i].axis[2], kHumanoid[i].degrees);
        for (int k = 0; k < 3; ++k) j.pos[k] = static_cast<float>(worlds[i][12 + k]);
        const M4 inv = tr::m4_rigid_inverse(worlds[i]);
        for (int k = 0; k < 16; ++k) j.invWorld[k] = static_cast<float>(inv[k]);
        mp.joints.push_back(j);
    }
    // Skin on the joints that fold too (their weight moves to the parent).
    for (uint32_t j : {2u, 3u, 4u, 6u, 7u, 9u, 11u, 13u, 14u, 15u, 16u, 17u}) mp.meshes.push_back(tr::syn_box(worlds, j, 1.5, "Body"));
    mp.textures.push_back(tr::syn_texture(1001, 200, 150, 120, false));
    ModelMaterialCPU mat;
    mat.index = 0;
    mat.materialFile = 5001;
    mat.materialName = "CharacterAtlas";
    mat.diffuseTex = 0;
    mp.materials.push_back(mat);

    gr::Anim rest;  // every track holds its joint's bind local: the game's rest pose
    rest.valid = true;
    rest.name = "rest";
    rest.duration = 0.95f;
    for (const ModelJoint& j : mp.joints) {
        gr::Track t;
        t.name = j.name;
        t.pos = tr::const_curve({j.localPos[0], j.localPos[1], j.localPos[2]});
        t.ori = tr::const_curve({j.localQuat[0], j.localQuat[1], j.localQuat[2], j.localQuat[3]});
        rest.tracks.push_back(t);
    }
    gr::Anim move;  // folded joints, their children and the eye's old parent all turn
    move.valid = true;
    move.name = "move";
    move.duration = 0.95f;  // not a whole number of frames: the writer's last sample is the duration
    const auto& J = mp.joints;
    move.tracks.push_back(turning(J[2], 1, 0, 0, 0, 12, -8));     // Pelvis
    move.tracks.push_back(turning(J[3], 0, 1, 0, 5, -20, 10));    // HipL
    move.tracks.push_back(turning(J[6], 0, 0, 1, 0, 15, 30));     // Spine02
    move.tracks.push_back(turning(J[7], 1, 0, 0, -10, 5, 20));    // Spine03
    move.tracks.push_back(turning(J[10], 0, 1, 0, 0, 25, -5));    // FaceRoot
    move.tracks.push_back(turning(J[13], 0, 0, 1, 10, 40, 0));    // ShoulderL
    move.tracks.push_back(turning(J[14], 1, 0, 0, 0, 60, 90));    // TwistElbowL (lost with the fold)
    move.tracks.push_back(turning(J[16], 1, 0, 0, 0, -45, 30));   // TwistWristL (a leaf after the fold)
    gr::Track cog = turning(J[1], 0, 0, 1, 0, 3, -3);            // COG also travels
    cog.pos = linear(3, {0.0f, 0.4f, 0.95f}, {0, 0, -38, 0, 6, -37, 0, 14, -38.5f});
    move.tracks.push_back(cog);
    mp.animClips = {rest, move};
    mp.animClipTokens = {1, 2};
    mp.animationTokens = mp.animClipTokens;
    mp.animClipBank = {0, 0};
    mp.animClipMoveSpeed = {0.0f, 0.0f};
    mp.hasAnimation = true;
    return mp;
}

castlemist::composite::BoneScaleSub sub(const char* bone, std::array<float, 9> v, uint8_t flag = 0) {
    castlemist::composite::BoneScaleSub s;
    s.bone = castlemist::model::tokenizeBoneName(bone);
    s.flag = flag;
    s.min = -1;
    s.max = 1;
    s.values = v;
    return s;
}

castlemist::composite::BoneScalePreset preset_of(std::vector<castlemist::composite::BoneScaleSub> subs) {
    castlemist::composite::BoneScaleGroup g;
    g.weight = 1;
    g.subs = std::move(subs);
    castlemist::composite::BoneScalePreset p;
    p.groups.push_back(std::move(g));
    return p;
}

// Bone-scale records on joints that fold (Spine02), keep (HipL, ShoulderL) and only scale (Spine03).
// Spine03's size reaches the joints under it, or with `kept` (flag 1) stays its own.
castlemist::composite::BoneScalePreset physique(bool kept = false) {
    return preset_of({sub("bone:Spine02", {0, 6, 0, 0, 0, 0, 0, 0.3f, -0.5f}), sub("bone:HipL", {4, 0, -3, 0, 0, 0, 0.6f, 0, 0}),
                      sub("bone:ShoulderL", {0, 0, 8, 0, 0, 0, 0.2f, 0.1f, 0}),
                      sub("bone:Spine03", {0, 0, 0, 0.1f, 0.1f, 0.1f, 0, 0, 0}, kept ? 1 : 0)});
}

// Two vertices near every joint, each wholly that joint's.
void add_probe(ModelPreview& m) {
    ModelMeshCPU mesh;
    mesh.hasSkin = true;
    for (uint32_t j = 0; j < m.joints.size(); ++j)
        for (int i = 0; i < 2; ++i) {
            GVertex v{};
            v.px = m.joints[j].pos[0] + (i ? -1.5f : 2.0f);
            v.py = m.joints[j].pos[1] + (i ? 2.5f : 1.0f);
            v.pz = m.joints[j].pos[2] + (i ? 1.0f : -3.0f);
            v.ny = 1.0f;
            v.bidx[0] = j;
            v.bwt[0] = 1.0f;
            mesh.vertices.push_back(v);
        }
    m.meshes.push_back(mesh);
}

namespace rule = castlemist::test_ripper::rule;

// How far the exported character (`m`, its clip `clip` at `t`) is from the viewer's rule on the
// animated skeleton it was authored for: per joint, its origin and its two probe vertices.
struct RuleGap {
    std::vector<double> origin, vertex;
};
RuleGap rule_gap(const ModelPreview& authored, const ModelPreview& m, const castlemist::composite::BoneScalePreset& p, size_t clip,
                 float t) {
    const std::vector<rule::Xform> game = rule::worlds(authored.joints, rule::deltas(authored, p),
                                                       rule::pose_locals(authored.joints, clip_world_pose(authored, clip, t)));
    const std::vector<JointMatrix> posed = clip_world_pose(m, clip, t);
    std::vector<rule::Xform> exported(posed.size());
    for (size_t j = 0; j < posed.size(); ++j) exported[j] = rule::from_rows(posed[j]);
    const auto got = rule::skinned(m, exported), want = rule::skinned(authored, game);
    RuleGap gap;
    for (size_t j = 0; j < posed.size(); ++j) {
        gap.origin.push_back(rule::distance({exported[j].t[0], exported[j].t[1], exported[j].t[2]}, {game[j].t[0], game[j].t[1], game[j].t[2]}));
        const size_t at = got.size() - posed.size() * 2 + j * 2;  // the probe is the last mesh
        gap.vertex.push_back(std::max(rule::distance(got[at], want[at]), rule::distance(got[at + 1], want[at + 1])));
    }
    return gap;
}

M4 to_m4(const JointMatrix& m) {
    M4 r;
    for (size_t k = 0; k < 16; ++k) r[k] = m[k];
    return r;
}

M4 bind_world(const ModelJoint& j) {
    M4 inv;
    for (size_t k = 0; k < 16; ++k) inv[k] = j.invWorld[k];
    return tr::m4_rigid_inverse(inv);
}

double position_error(const M4& a, const M4& b) {
    return std::sqrt((a[12] - b[12]) * (a[12] - b[12]) + (a[13] - b[13]) * (a[13] - b[13]) + (a[14] - b[14]) * (a[14] - b[14]));
}

double rotation_error(const M4& a, const M4& b) {  // angle of a * b^T on the unit-scaled 3x3s
    double ra[3][3], rb[3][3];
    for (int i = 0; i < 3; ++i) {
        double la = 0, lb = 0;
        for (int k = 0; k < 3; ++k) la += a[i * 4 + k] * a[i * 4 + k], lb += b[i * 4 + k] * b[i * 4 + k];
        for (int k = 0; k < 3; ++k) ra[i][k] = a[i * 4 + k] / std::sqrt(la), rb[i][k] = b[i * 4 + k] / std::sqrt(lb);
    }
    double m[3][3];
    for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 3; ++k) m[i][k] = ra[i][0] * rb[k][0] + ra[i][1] * rb[k][1] + ra[i][2] * rb[k][2];
    const double s = std::sqrt((m[2][1] - m[1][2]) * (m[2][1] - m[1][2]) + (m[0][2] - m[2][0]) * (m[0][2] - m[2][0]) +
                               (m[1][0] - m[0][1]) * (m[1][0] - m[0][1])) / 2;
    return std::atan2(s, (m[0][0] + m[1][1] + m[2][2] - 1) / 2);
}

// Inverse of a rigid frame (every bind and animated frame here has unit scale).
M4 inverse(const M4& m) { return tr::m4_rigid_inverse(m); }

int index_of(const ModelPreview& m, const std::string& name) {
    for (size_t i = 0; i < m.joints.size(); ++i)
        if (m.joints[i].name == name) return static_cast<int>(i);
    return -1;
}

// Every sample time the glTF writer takes for `clip`.
std::vector<float> times_of(const ModelPreview& m, size_t clip) {
    return castlemist::exportgltf::animation_sample_times(m.animClips[clip].duration, kCharacterClipFps);
}

// Original GW2 name -> final (renamed) joint, from the VRChat preparation's joint fates.
std::map<std::string, std::string> kept_names(const VrchatPrep& prep) {
    std::map<std::string, std::string> out;
    for (const VrchatJointFate& f : prep.joints)
        if (f.kind == VrchatJointFate::Kind::Kept) out[f.original] = f.final_name;
    return out;
}

// The worlds the clip should give each joint once a physique moved the bind: each joint's
// physique delta (its new bind local after its old one) before its animated local.
std::vector<M4> physique_worlds(const ModelPreview& authored, const ModelPreview& moved, size_t clip, float t) {
    const std::vector<JointMatrix> aw = clip_world_pose(authored, clip, t);
    std::vector<M4> out(authored.joints.size());
    for (size_t j = 0; j < authored.joints.size(); ++j) {
        const int p = authored.joints[j].parent;
        const M4 old_bind_local = p < 0 ? bind_world(authored.joints[j])
                                        : tr::m4_mul(bind_world(authored.joints[j]), inverse(bind_world(authored.joints[static_cast<size_t>(p)])));
        const int mj = index_of(moved, authored.joints[j].name);
        const int mp = moved.joints[static_cast<size_t>(mj)].parent;
        const M4 new_bind_local = mp < 0 ? bind_world(moved.joints[static_cast<size_t>(mj)])
                                         : tr::m4_mul(bind_world(moved.joints[static_cast<size_t>(mj)]),
                                                      inverse(bind_world(moved.joints[static_cast<size_t>(mp)])));
        const M4 delta = tr::m4_mul(new_bind_local, inverse(old_bind_local));
        const M4 anim_local = p < 0 ? to_m4(aw[j]) : tr::m4_mul(to_m4(aw[j]), inverse(to_m4(aw[static_cast<size_t>(p)])));
        const M4 local = tr::m4_mul(delta, anim_local);
        out[j] = p < 0 ? local : tr::m4_mul(local, out[static_cast<size_t>(p)]);  // parents precede children here
    }
    return out;
}

// ---- small rigs for the direct rebase cases (R11) ----

ModelJoint rig_joint(const char* name, int parent, float x, float y, float z, double z_degrees = 0,
                     std::array<float, 3> scale = {1, 1, 1}) {
    ModelJoint j;
    j.name = name;
    j.parent = parent;
    j.localPos[0] = x, j.localPos[1] = y, j.localPos[2] = z;
    tr::quat_axis_angle(j.localQuat, 0, 0, 1, z_degrees);
    j.localScale[0] = scale[0], j.localScale[4] = scale[1], j.localScale[8] = scale[2];
    return j;
}

gr::Track const_track(const ModelJoint& j, std::array<float, 3> scale = {1, 1, 1}) {
    gr::Track t;
    t.name = j.name;
    t.pos = tr::const_curve({j.localPos[0], j.localPos[1], j.localPos[2]});
    t.ori = tr::const_curve({j.localQuat[0], j.localQuat[1], j.localQuat[2], j.localQuat[3]});
    t.sca = tr::const_curve({scale[0], 0, 0, 0, scale[1], 0, 0, 0, scale[2]});
    return t;
}

ModelPreview rig(std::vector<ModelJoint> joints, std::vector<gr::Track> tracks, float duration = 1.0f) {
    ModelPreview mp;
    mp.joints = std::move(joints);
    gr::Anim a;
    a.valid = true;
    a.name = "clip";
    a.duration = duration;
    a.tracks = std::move(tracks);
    mp.animClips = {a};
    mp.hasAnimation = true;
    return mp;
}

// The largest difference of a transformed basis vector (a row of the 3x3).
double linear_error(const M4& a, const M4& b) {
    double worst = 0;
    for (int i = 0; i < 3; ++i) {
        double d = 0;
        for (int k = 0; k < 3; ++k) d += (a[i * 4 + k] - b[i * 4 + k]) * (a[i * 4 + k] - b[i * 4 + k]);
        worst = std::max(worst, std::sqrt(d));
    }
    return worst;
}

const gr::Track* track_named(const ModelPreview& m, size_t clip, const std::string& name) {
    const gr::Track* found = nullptr;
    for (const gr::Track& t : m.animClips[clip].tracks)
        if (t.name == name) found = &t;
    return found;
}

// Every kept joint of `m` (by name) against the same joint of `authored`, over every writer sample:
// the worst position and linear differences.
std::pair<double, double> worst_against(const ModelPreview& authored, const ModelPreview& m, size_t clip) {
    double dp = 0, dl = 0;
    for (float t : castlemist::exportgltf::animation_sample_times(m.animClips[clip].duration, kCharacterClipFps)) {
        const std::vector<JointMatrix> a = clip_world_pose(authored, clip, t), f = clip_world_pose(m, clip, t);
        for (size_t j = 0; j < m.joints.size(); ++j) {
            const int ai = index_of(authored, m.joints[j].name);
            if (ai < 0) continue;
            const M4 fa = to_m4(f[j]), aa = to_m4(a[static_cast<size_t>(ai)]);
            const double p = position_error(fa, aa), l = linear_error(fa, aa);
            dp = std::isfinite(p) ? std::max(dp, p) : INFINITY;
            dl = std::isfinite(l) ? std::max(dl, l) : INFINITY;
        }
    }
    return {dp, dl};
}

// ---- reading a .glb ----

struct Glb {
    json j;
    std::vector<uint8_t> bytes;
    const uint8_t* bin = nullptr;
};

Glb parse_glb(std::vector<uint8_t> b) {
    Glb g;
    g.bytes = std::move(b);
    uint32_t jlen = 0;
    std::memcpy(&jlen, g.bytes.data() + 12, 4);
    g.j = json::parse(std::string(g.bytes.begin() + 20, g.bytes.begin() + 20 + jlen));
    g.bin = g.bytes.data() + 20 + jlen + 8;
    return g;
}

std::vector<float> glb_floats(const Glb& g, size_t acc) {
    const json& a = g.j["accessors"][acc];
    const json& v = g.j["bufferViews"][a["bufferView"].get<size_t>()];
    const size_t comps = a["type"] == "SCALAR" ? 1 : a["type"] == "VEC3" ? 3 : a["type"] == "VEC4" ? 4 : 16;
    std::vector<float> out(a["count"].get<size_t>() * comps);
    std::memcpy(out.data(), g.bin + v.value("byteOffset", size_t{0}) + a.value("byteOffset", size_t{0}), out.size() * 4);
    return out;
}

const json* glb_animation(const Glb& g, const std::string& name) {
    for (const json& a : g.j["animations"])
        if (a["name"] == name) return &a;
    return nullptr;
}

// Every node's world matrix (row-vector form) up to, not through, the scene root the writer adds,
// with sample `frame` of animation `anim` over the node TRS (the static TRS when `anim` is null).
std::vector<M4> glb_pose(const Glb& g, const json* anim, size_t frame) {
    const json& j = g.j;
    const size_t nn = j["nodes"].size();
    std::vector<std::array<double, 10>> trs(nn);  // t3 r4 s3
    for (size_t i = 0; i < nn; ++i) {
        const json& n = j["nodes"][i];
        std::array<double, 10> x{0, 0, 0, 0, 0, 0, 1, 1, 1, 1};
        if (n.contains("translation")) for (int k = 0; k < 3; ++k) x[static_cast<size_t>(k)] = n["translation"][k];
        if (n.contains("rotation")) for (int k = 0; k < 4; ++k) x[static_cast<size_t>(3 + k)] = n["rotation"][k];
        if (n.contains("scale")) for (int k = 0; k < 3; ++k) x[static_cast<size_t>(7 + k)] = n["scale"][k];
        trs[i] = x;
    }
    if (anim)
        for (const json& ch : (*anim)["channels"]) {
            const json& s = (*anim)["samplers"][ch["sampler"].get<size_t>()];
            const std::vector<float> v = glb_floats(g, s["output"].get<size_t>());
            const size_t node = ch["target"]["node"], off = ch["target"]["path"] == "translation" ? 0 : ch["target"]["path"] == "rotation" ? 3 : 7;
            const size_t n = ch["target"]["path"] == "rotation" ? 4 : 3;
            for (size_t k = 0; k < n; ++k) trs[node][off + k] = v[frame * n + k];
        }
    std::vector<int> parent(nn, -1);
    for (size_t i = 0; i < nn; ++i)
        for (const json& c : j["nodes"][i].value("children", json::array())) parent[c.get<size_t>()] = static_cast<int>(i);
    auto local = [&](size_t i) {  // row-vector form of glTF's T*R*S
        const float q[4] = {static_cast<float>(trs[i][3]), static_cast<float>(trs[i][4]), static_cast<float>(trs[i][5]),
                            static_cast<float>(trs[i][6])};
        const float t[3] = {static_cast<float>(trs[i][0]), static_cast<float>(trs[i][1]), static_cast<float>(trs[i][2])};
        M4 l = tr::m4_local(t, q);
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) l[static_cast<size_t>(r * 4 + c)] *= trs[i][7 + static_cast<size_t>(r)];
        return l;
    };
    std::vector<M4> world(nn);
    for (size_t i = 0; i < nn; ++i) {
        M4 w = local(i);
        for (int p = parent[i]; p >= 0 && j["nodes"][static_cast<size_t>(p)].value("name", std::string()) != "GW2_ZupToYup";
             p = parent[static_cast<size_t>(p)])
            w = tr::m4_mul(w, local(static_cast<size_t>(p)));
        world[i] = w;
    }
    return world;
}

int glb_node(const Glb& g, const std::string& name) {
    for (size_t i = 0; i < g.j["nodes"].size(); ++i)
        if (g.j["nodes"][i].value("name", std::string()) == name) return static_cast<int>(i);
    return -1;
}

// The writer's pre-R11 sample times (old_sample_times), kept here to show the new ones equal them
// wherever those were already valid glTF input.
std::vector<float> old_sample_times(float duration, int fps) {
    int frameCount = std::max(1, static_cast<int>(std::ceil(static_cast<double>(duration) * fps - 1e-4)) + 1);
    std::vector<float> t(static_cast<size_t>(frameCount));
    for (int f = 0; f < frameCount; ++f) t[static_cast<size_t>(f)] = std::min(duration, static_cast<float>(f) / static_cast<float>(fps));
    t.back() = duration;
    return t;
}

bool strictly_increasing_from_zero_to(const std::vector<float>& t, float duration) {
    if (t.empty() || t.front() != 0.0f || t.back() != duration) return false;
    for (size_t i = 1; i < t.size(); ++i)
        if (!(t[i] > t[i - 1])) return false;
    return true;
}

}  // namespace

// The writer's sample times: every 1/fps, and the exact duration last.
CM_TEST(clip_rebase, sample_times_end_on_the_duration) {
    const std::vector<float> t = castlemist::exportgltf::animation_sample_times(0.95f, 30);
    CHECK_EQ(t.size(), size_t{30});
    CHECK_EQ(t.front(), 0.0f);
    CHECK_EQ(t.back(), 0.95f);
    CHECK_EQ(castlemist::exportgltf::animation_sample_times(1.0f, 30).size(), size_t{31});
}

// Nothing changed under the clips: no track is touched.
CM_TEST(clip_rebase, an_unchanged_skeleton_leaves_every_track_alone) {
    ModelPreview m = humanoid();
    const ModelPreview before = m;
    const ClipRebaseReport r = rebase_clips(m, before.joints);
    CHECK_EQ(r.clips, size_t{0});
    CHECK_EQ(r.baked, size_t{0});
    for (size_t c = 0; c < m.animClips.size(); ++c) {
        CHECK_EQ(m.animClips[c].tracks.size(), before.animClips[c].tracks.size());
        for (size_t k = 0; k < m.animClips[c].tracks.size(); ++k)
            CHECK(m.animClips[c].tracks[k].ori.controls == before.animClips[c].tracks[k].ori.controls);
    }
}

// The literal contract: a clip holding the game's bind pose plays the exported bind pose at frame 0
// (and every later sample), after VRChat folding, a physique, and both.
CM_TEST(clip_rebase, rest_clip_plays_the_exported_bind_pose) {
    for (int variant = 0; variant < 3; ++variant) {
        ModelPreview m = humanoid();
        ClipRebaseReport phys, fold;
        if (variant != 1) CHECK(apply_physique(m, physique(), &phys) > 0);
        if (variant != 0) make_vrchat_ready(m, nullptr, {}, &fold);
        CHECK(phys.holds());
        CHECK(fold.holds());
        CHECK(variant == 1 || phys.clips > 0);
        CHECK(variant == 0 || fold.clips > 0);
        for (float t : times_of(m, kRest)) {
            const std::vector<JointMatrix> w = clip_world_pose(m, kRest, t);
            for (size_t j = 0; j < m.joints.size(); ++j) {
                CHECK(position_error(to_m4(w[j]), bind_world(m.joints[j])) <= kClipRebasePositionTolerance);
                CHECK(rotation_error(to_m4(w[j]), bind_world(m.joints[j])) <= kClipRebaseRotationTolerance);
            }
        }
    }
}

// A moving clip after VRChat folding: every kept joint where the clip puts it on the game's
// skeleton, at every sample the writer takes -- children of Spine02 and Pelvis, the eye under the
// Head, the hand past the folded twist bones.
CM_TEST(clip_rebase, moving_clip_keeps_world_transforms_after_folding) {
    const ModelPreview authored = humanoid();
    ModelPreview m = authored;
    VrchatPrep prep;
    ClipRebaseReport r;
    make_vrchat_ready(m, &prep, {}, &r);
    CHECK(r.holds());
    CHECK(r.baked > 0);
    const std::map<std::string, std::string> kept = kept_names(prep);
    // Tracks of the joints folding removed (Spine02, Pelvis, the twist bones...) are counted, then
    // dropped with the renaming: every track left animates a joint of the prepared skeleton.
    size_t removed_tracks = 0;
    for (size_t c = 0; c < authored.animClips.size(); ++c) {
        for (const gr::Track& t : authored.animClips[c].tracks) removed_tracks += kept.count(t.name) ? 0 : 1;
        for (const gr::Track& t : m.animClips[c].tracks) CHECK(index_of(m, t.name) >= 0);
    }
    CHECK(removed_tracks > 0);
    CHECK_EQ(r.orphaned, removed_tracks);
    CHECK(kept.count("bone:Spine03") && kept.count("bone:HipL") && kept.count("bone:EyeL") && kept.count("bone:WristL"));
    CHECK_FALSE(kept.count("bone:Spine02"));
    size_t compared = 0;
    double worst_unrebased = 0;  // what the clips did before the contract: the old local under the new parent
    for (float t : times_of(m, kMove)) {
        const std::vector<JointMatrix> a = clip_world_pose(authored, kMove, t), f = clip_world_pose(m, kMove, t);
        for (const auto& [orig, final_name] : kept) {
            const int ai = index_of(authored, orig), fi = index_of(m, final_name);
            CHECK(ai >= 0 && fi >= 0);
            CHECK(position_error(to_m4(f[static_cast<size_t>(fi)]), to_m4(a[static_cast<size_t>(ai)])) <= kClipRebasePositionTolerance);
            CHECK(rotation_error(to_m4(f[static_cast<size_t>(fi)]), to_m4(a[static_cast<size_t>(ai)])) <= kClipRebaseRotationTolerance);
            ++compared;
        }
    }
    CHECK(compared > 0);
    // The same clip left as it was (the T05-F01 defect) is visibly off: the test can tell.
    ModelPreview raw = authored;
    VrchatPrep raw_prep;
    make_vrchat_ready(raw, &raw_prep, {}, nullptr);
    raw.animClips = authored.animClips;  // the authored tracks, renamed as make_vrchat_ready renames them
    for (gr::Anim& c : raw.animClips)
        for (gr::Track& t : c.tracks)
            if (auto it = kept.find(t.name); it != kept.end()) t.name = it->second;
    const std::vector<JointMatrix> a = clip_world_pose(authored, kMove, 0.4f), f = clip_world_pose(raw, kMove, 0.4f);
    worst_unrebased = position_error(to_m4(f[static_cast<size_t>(index_of(raw, "Chest"))]),
                                     to_m4(a[static_cast<size_t>(index_of(authored, "bone:Spine03"))]));
    CHECK(worst_unrebased > 0.5);
}

// A physique moves each joint in its own frame: the animated local follows the bind's delta.
// (Sizes kept to their bones here; one that carries also stretches places: the tests below.)
CM_TEST(clip_rebase, physique_applies_its_delta_before_the_animated_local) {
    const ModelPreview authored = humanoid();
    ModelPreview m = authored;
    ClipRebaseReport r;
    CHECK(apply_physique(m, physique(true), &r) > 0);
    CHECK(r.holds());
    CHECK(r.baked > 0);
    for (float t : times_of(m, kMove)) {
        const std::vector<M4> want = physique_worlds(authored, m, kMove, t);
        const std::vector<JointMatrix> got = clip_world_pose(m, kMove, t);
        for (size_t j = 0; j < m.joints.size(); ++j) {
            CHECK(position_error(to_m4(got[j]), want[j]) <= kClipRebasePositionTolerance);
            CHECK(rotation_error(to_m4(got[j]), want[j]) <= kClipRebaseRotationTolerance);
        }
    }
}

// A physique with no size that carries leaves the model and its clips byte for byte as the rule
// before gave them (ripper_physique_before.h).
CM_TEST(clip_rebase, physique_without_a_carried_size_keeps_its_bytes) {
    ModelPreview m = humanoid(), was = humanoid();
    add_probe(m);
    add_probe(was);
    ClipRebaseReport r, r_was;
    CHECK(apply_physique(m, physique(true), &r) > 0);
    CHECK(castlemist::test_ripper::before::apply_physique(was, physique(true), &r_was) > 0);
    CHECK_EQ(r.baked, r_was.baked);
    CHECK(r.baked > 0);
    for (size_t j = 0; j < m.joints.size(); ++j) {
        CHECK(std::memcmp(m.joints[j].invWorld, was.joints[j].invWorld, sizeof m.joints[j].invWorld) == 0);
        CHECK(std::memcmp(m.joints[j].localPos, was.joints[j].localPos, sizeof m.joints[j].localPos) == 0);
        CHECK(std::memcmp(m.joints[j].localQuat, was.joints[j].localQuat, sizeof m.joints[j].localQuat) == 0);
    }
    CHECK(std::memcmp(m.meshes.back().vertices.data(), was.meshes.back().vertices.data(), m.meshes.back().vertices.size() * sizeof(GVertex)) == 0);
    for (size_t c = 0; c < m.animClips.size(); ++c) {
        CHECK_EQ(m.animClips[c].tracks.size(), was.animClips[c].tracks.size());
        for (size_t k = 0; k < m.animClips[c].tracks.size(); ++k) {
            CHECK(m.animClips[c].tracks[k].name == was.animClips[c].tracks[k].name);
            CHECK(m.animClips[c].tracks[k].pos.controls == was.animClips[c].tracks[k].pos.controls);
            CHECK(m.animClips[c].tracks[k].ori.controls == was.animClips[c].tracks[k].ori.controls);
            CHECK(m.animClips[c].tracks[k].sca.controls == was.animClips[c].tracks[k].sca.controls);
        }
    }
}

// Even sizes that carry (x = y = z), with turns, moves and a kept size beside them: at every
// sample of the moving clip the exported character -- unit-scale bones, the sizes baked into the
// vertices and the joints' places -- is the viewer's rule on the animated skeleton.
CM_TEST(clip_rebase, an_even_carried_size_plays_the_games_shape) {
    ModelPreview authored = humanoid();
    add_probe(authored);
    const castlemist::composite::BoneScalePreset p =
        preset_of({sub("bone:Spine03", {0, 0, 5, 0.25f, 0.25f, 0.25f, 0, 0.2f, 0}), sub("bone:ShoulderL", {0, 0, 0, -0.1f, -0.1f, -0.1f, 0, 0, 0}),
                   sub("bone:COG", {0, 0, 0, 0.05f, 0.05f, 0.05f, 0, 0, 0}), sub("bone:HipL", {3, 0, 0, 0.3f, 0, -0.2f, 0.4f, 0, 0}, 1)});
    ModelPreview m = authored;
    ClipRebaseReport r;
    CHECK_EQ(apply_physique(m, p, &r), size_t{4});
    CHECK(r.holds());
    CHECK(r.baked > 0);
    CHECK(r.stretched > 0);  // joints that only move further out keep their curves
    for (const ModelJoint& j : m.joints)  // unit-scale bones
        for (int a = 0; a < 3; ++a) CHECK_NEAR(double(j.invWorld[a * 4]) * j.invWorld[a * 4] + double(j.invWorld[a * 4 + 1]) * j.invWorld[a * 4 + 1] + double(j.invWorld[a * 4 + 2]) * j.invWorld[a * 4 + 2], 1.0, 1e-5);
    double moved = 0;
    for (size_t clip : {kRest, kMove})
        for (float t : times_of(m, clip)) {
            const RuleGap gap = rule_gap(authored, m, p, clip, t);
            for (size_t j = 0; j < m.joints.size(); ++j) {
                CHECK(gap.origin[j] <= kClipRebasePositionTolerance);
                CHECK(gap.vertex[j] <= 2e-3);
            }
            // The clip is not the bind pose, and the sizes are no detail: against the model as it came.
            const std::vector<JointMatrix> plain = clip_world_pose(authored, clip, t), sized = clip_world_pose(m, clip, t);
            for (size_t j = 0; j < m.joints.size(); ++j) moved = std::max(moved, position_error(to_m4(plain[j]), to_m4(sized[j])));
        }
    CHECK(moved > 2.0);
}

// An uneven size that carries. The bones keep unit scale, so: every joint's origin is where the
// rule puts it at every sample; the rest clip is the rule's shape exactly; so is every vertex
// whose joint has no uneven size above it. A joint that turns under the uneven size keeps the
// stretch of its bind pose, where the game shears it: those vertices are off, by less than the
// stretch's spread times their reach.
CM_TEST(clip_rebase, an_uneven_carried_size_keeps_every_joint_in_its_place) {
    ModelPreview authored = humanoid();
    add_probe(authored);
    const castlemist::composite::BoneScalePreset p = preset_of({sub("bone:Spine03", {0, 0, 0, 0.3f, 0, -0.2f, 0, 0, 0})});
    ModelPreview m = authored;
    ClipRebaseReport r;
    CHECK_EQ(apply_physique(m, p, &r), size_t{1});
    CHECK(r.holds());
    const int spine03 = index_of(authored, "bone:Spine03");
    std::vector<char> under(authored.joints.size(), 0);  // strictly under Spine03
    for (size_t j = 0; j < authored.joints.size(); ++j) {
        const int parent = authored.joints[j].parent;
        under[j] = parent >= 0 && (parent == spine03 || under[static_cast<size_t>(parent)]);
    }
    double sheared = 0;
    for (size_t clip : {kRest, kMove})
        for (float t : times_of(m, clip)) {
            const RuleGap gap = rule_gap(authored, m, p, clip, t);
            for (size_t j = 0; j < m.joints.size(); ++j) {
                CHECK(gap.origin[j] <= kClipRebasePositionTolerance);
                if (clip == kRest || !under[j]) CHECK(gap.vertex[j] <= 2e-3);
                else sheared = std::max(sheared, gap.vertex[j]);
            }
        }
    CHECK(sheared > 0.05);        // it is there, and
    CHECK(sheared < 0.5 * 3.75);  // within the stretch's spread (1.3 against 0.8) times the probe's reach (3.75)
    // A joint under the uneven size whose parent turns gets its place keyed, though its own track
    // is constant or missing.
    bool keyed = false;
    for (const gr::Track& t : m.animClips[kMove].tracks)
        if (t.name == "bone:ElbowL") {
            const std::vector<float>& c = t.pos.controls;
            for (size_t k = 3; k < c.size(); ++k) keyed = keyed || std::fabs(c[k] - c[k % 3]) > 1e-3f;
        }
    CHECK(keyed);
}

// What the writer cannot carry (a shear from folding a joint scaled unevenly under a turned child)
// is measured and reported, never hidden: the assembler then warns (Q35).
CM_TEST(clip_rebase, an_unrepresentable_pose_is_reported) {
    ModelPreview m = humanoid();
    for (gr::Track& t : m.animClips[kMove].tracks)
        if (t.name == "bone:Spine02") t.sca = tr::const_curve({1, 0, 0, 0, 1.6f, 0, 0, 0, 1});
    ClipRebaseReport r;
    make_vrchat_ready(m, nullptr, {}, &r);
    CHECK_FALSE(r.holds());
    CHECK(r.max_position_error > kClipRebasePositionTolerance);
    CHECK_FALSE(r.worst.empty());
}

// End to end: the .glb the assembler writes (mirrored, turned upright). Frame 0 of the rest clip
// puts every skin joint on its inverse bind matrix's inverse.
CM_TEST(clip_rebase, glb_rest_clip_frame0_matches_the_inverse_bind_matrices) {
    ModelPreview m = humanoid();
    CHECK(apply_physique(m, physique()) > 0);
    make_vrchat_ready(m);
    AssemblyOptions opt;
    opt.animations = true;
    CharacterGlb glb;
    std::string err;
    const fs::path dir = fs::temp_directory_path() / "cm_test_clip_rebase";
    fs::create_directories(dir);
    CHECK(render_character_glb(m, (dir / "rest.glb").string(), opt, glb, &err));
    const std::vector<uint8_t>& b = glb.bytes;
    uint32_t jlen = 0;
    std::memcpy(&jlen, b.data() + 12, 4);
    const json j = json::parse(std::string(b.begin() + 20, b.begin() + 20 + jlen));
    const uint8_t* bin = b.data() + 20 + jlen + 8;
    auto floats = [&](size_t acc) {
        const json& a = j["accessors"][acc];
        const json& v = j["bufferViews"][a["bufferView"].get<size_t>()];
        const size_t comps = a["type"] == "SCALAR" ? 1 : a["type"] == "VEC3" ? 3 : a["type"] == "VEC4" ? 4 : 16;
        std::vector<float> out(a["count"].get<size_t>() * comps);
        std::memcpy(out.data(), bin + v.value("byteOffset", size_t{0}) + a.value("byteOffset", size_t{0}), out.size() * 4);
        return out;
    };
    // Node TRS, the rest clip's frame 0 over it.
    const size_t nn = j["nodes"].size();
    std::vector<std::array<double, 10>> trs(nn);  // t3 r4 s3
    for (size_t i = 0; i < nn; ++i) {
        const json& n = j["nodes"][i];
        std::array<double, 10> x{0, 0, 0, 0, 0, 0, 1, 1, 1, 1};
        if (n.contains("translation")) for (int k = 0; k < 3; ++k) x[static_cast<size_t>(k)] = n["translation"][k];
        if (n.contains("rotation")) for (int k = 0; k < 4; ++k) x[static_cast<size_t>(3 + k)] = n["rotation"][k];
        if (n.contains("scale")) for (int k = 0; k < 3; ++k) x[static_cast<size_t>(7 + k)] = n["scale"][k];
        trs[i] = x;
    }
    const json* rest = nullptr;
    for (const json& a : j["animations"])
        if (a["name"] == "rest") rest = &a;
    CHECK(rest != nullptr);
    if (!rest) return;
    for (const json& ch : (*rest)["channels"]) {
        const json& s = (*rest)["samplers"][ch["sampler"].get<size_t>()];
        const std::vector<float> v = floats(s["output"].get<size_t>());
        const size_t node = ch["target"]["node"], off = ch["target"]["path"] == "translation" ? 0 : ch["target"]["path"] == "rotation" ? 3 : 7;
        const size_t n = ch["target"]["path"] == "rotation" ? 4 : 3;
        for (size_t k = 0; k < n; ++k) trs[node][off + k] = v[k];  // frame 0
    }
    std::vector<int> parent(nn, -1);
    for (size_t i = 0; i < nn; ++i)
        for (const json& c : j["nodes"][i].value("children", json::array())) parent[c.get<size_t>()] = static_cast<int>(i);
    auto local = [&](size_t i) {  // row-vector form of glTF's T*R*S
        const float q[4] = {static_cast<float>(trs[i][3]), static_cast<float>(trs[i][4]), static_cast<float>(trs[i][5]),
                            static_cast<float>(trs[i][6])};
        const float t[3] = {static_cast<float>(trs[i][0]), static_cast<float>(trs[i][1]), static_cast<float>(trs[i][2])};
        M4 l = tr::m4_local(t, q);
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) l[static_cast<size_t>(r * 4 + c)] *= trs[i][7 + static_cast<size_t>(r)];
        return l;
    };
    const json& skin = j["skins"][0];
    const std::vector<float> ibm = floats(skin["inverseBindMatrices"].get<size_t>());
    size_t checked = 0;
    for (size_t k = 0; k < skin["joints"].size(); ++k) {
        size_t i = skin["joints"][k];
        M4 w = local(i);  // up to (not through) the scene root the writer adds
        for (int p = parent[i]; p >= 0 && j["nodes"][static_cast<size_t>(p)].value("name", std::string()) != "GW2_ZupToYup";
             p = parent[static_cast<size_t>(p)])
            w = tr::m4_mul(w, local(static_cast<size_t>(p)));
        // glTF stores the column-vector matrix column-major: read in order it is the row-vector form.
        M4 inv_bind;
        for (size_t e = 0; e < 16; ++e) inv_bind[e] = ibm[k * 16 + e];
        const M4 bind = tr::m4_rigid_inverse(inv_bind);
        CHECK(position_error(w, bind) <= kClipRebasePositionTolerance);
        CHECK(rotation_error(w, bind) <= kClipRebaseRotationTolerance);
        ++checked;
    }
    CHECK_EQ(checked, m.joints.size());
}

// ---------------------------------------------------------------- R11

// R11-1: a reflection is kept. A folded joint scaled (-1, 1, 1) over a kept leaf with an identity
// local: the leaf's world has a mirrored X axis, so its rebased local carries scale (-1, 1, 1)
// (not unit scale and an identity rotation, which put the origin in the same place).
CM_TEST(clip_rebase, a_reflected_fold_keeps_its_sign) {
    const std::vector<ModelJoint> joints = {rig_joint("root", -1, 0, 0, 0), rig_joint("fold", 0, 0, 0, 0),
                                            rig_joint("leaf", 1, 0, 0, 0)};
    const ModelPreview authored = rig(joints, {const_track(joints[1], {-1, 1, 1})});
    ModelPreview m = rig({joints[0], joints[2]}, authored.animClips[0].tracks);
    m.joints[1].parent = 0;
    const ClipRebaseReport r = rebase_clips(m, authored.joints);
    CHECK(r.holds());
    const gr::Track* leaf = track_named(m, 0, "leaf");
    CHECK(leaf != nullptr);
    if (!leaf) return;
    CHECK_NEAR(leaf->sca.controls[0], -1.0f, 1e-6f);
    CHECK_NEAR(leaf->sca.controls[4], 1.0f, 1e-6f);
    CHECK_NEAR(leaf->sca.controls[8], 1.0f, 1e-6f);
    const auto [dp, dl] = worst_against(authored, m, 0);
    CHECK(dp <= kClipRebasePositionTolerance);
    CHECK(dl <= kClipRebaseLinearTolerance);
}

// R11-1: what the writer cannot carry is reported even when every joint origin is in place. A
// folded joint turned -45 degrees and scaled (2, 1, 1) over a leaf at its origin turned back +45:
// the leaf's world linear part is a symmetric shear, with no rotation in it for an angle check to see.
CM_TEST(clip_rebase, a_shear_at_a_coincident_origin_is_reported) {
    const std::vector<ModelJoint> joints = {rig_joint("root", -1, 0, 0, 0), rig_joint("fold", 0, 0, 0, 0, -45),
                                            rig_joint("leaf", 1, 0, 0, 0, 45)};
    const ModelPreview authored = rig(joints, {const_track(joints[1], {2, 1, 1})});
    ModelPreview m = rig({joints[0], joints[2]}, authored.animClips[0].tracks);
    m.joints[1].parent = 0;
    const ClipRebaseReport r = rebase_clips(m, authored.joints);
    CHECK(r.max_position_error <= kClipRebasePositionTolerance);  // the origins agree
    CHECK_FALSE(r.holds());
    CHECK_FALSE(r.worst.empty());
}

// R11-1: a non-finite pose never passes for a held contract.
CM_TEST(clip_rebase, a_non_finite_pose_is_reported) {
    const std::vector<ModelJoint> joints = {rig_joint("root", -1, 0, 0, 0), rig_joint("fold", 0, 0, 0, -2),
                                            rig_joint("leaf", 1, 1, 0, 0)};
    gr::Track bad = const_track(joints[1]);
    bad.pos = tr::const_curve({0, NAN, -2});
    const ModelPreview authored = rig(joints, {bad});
    ModelPreview m = rig({joints[0], joints[2]}, authored.animClips[0].tracks);
    m.joints[1].parent = 0;
    const ClipRebaseReport r = rebase_clips(m, authored.joints);
    CHECK_FALSE(r.holds());
}

// R11-2: a clip that needs no new track is still held to the contract, and a changed joint keeps
// its new static bind only where that is the local the clip wants. Here a folded, untracked joint
// scales X by 2 over an untracked kept leaf, and the clip moves only the root: the leaf's new bind
// (unit scale, as VRChat re-derives it) is not what the clip wants, so it gets a constant track.
CM_TEST(clip_rebase, an_untracked_fold_with_static_scale_is_kept) {
    const std::vector<ModelJoint> joints = {rig_joint("root", -1, 0, 0, 0), rig_joint("fold", 0, 0, 0, -5, 0, {2, 1, 1}),
                                            rig_joint("leaf", 1, 1, 0, -6)};
    gr::Track root = const_track(joints[0]);
    root.pos = linear(3, {0.0f, 1.0f}, {0, 0, 0, 0, 3, 0});
    const ModelPreview authored = rig(joints, {root});
    ModelPreview m = rig({joints[0], rig_joint("leaf", 0, 2, 0, -11)}, authored.animClips[0].tracks);
    const ClipRebaseReport r = rebase_clips(m, authored.joints);
    CHECK(r.holds());
    CHECK(track_named(m, 0, "leaf") != nullptr);
    const auto [dp, dl] = worst_against(authored, m, 0);
    CHECK(dp <= kClipRebasePositionTolerance);
    CHECK(dl <= kClipRebaseLinearTolerance);
}

// R11-2: the same with the leaf turned, so the folded scale shears it: no track can carry that,
// and the clip -- which needs no new track for its motion -- is still checked and reported.
CM_TEST(clip_rebase, an_untracked_fold_that_shears_is_reported) {
    const std::vector<ModelJoint> joints = {rig_joint("root", -1, 0, 0, 0), rig_joint("fold", 0, 0, 0, -5, 0, {2, 1, 1}),
                                            rig_joint("leaf", 1, 1, 0, -6, 30)};
    gr::Track root = const_track(joints[0]);
    root.pos = linear(3, {0.0f, 1.0f}, {0, 0, 0, 0, 3, 0});
    const ModelPreview authored = rig(joints, {root});
    ModelPreview m = rig({joints[0], rig_joint("leaf", 0, 2, 0, -11, 30)}, authored.animClips[0].tracks);
    const ClipRebaseReport r = rebase_clips(m, authored.joints);
    CHECK_FALSE(r.holds());
}

// R11-3: a zero scale on a common retained ancestor does not break a fold into it. The parent
// scales X to 0 and moves up 10; the folded joint and the kept child each sit 1 above their parent:
// the child's new local is 2 above the parent (world Y 12), with nothing to invert.
CM_TEST(clip_rebase, a_zero_scale_ancestor_does_not_break_a_fold) {
    const std::vector<ModelJoint> joints = {rig_joint("parent", -1, 0, 0, 0), rig_joint("fold", 0, 0, 1, 0),
                                            rig_joint("child", 1, 0, 1, 0)};
    gr::Track parent = const_track(joints[0], {0, 1, 1});
    parent.pos = tr::const_curve({0, 10, 0});
    const ModelPreview authored = rig(joints, {parent, const_track(joints[1])});
    ModelPreview m = rig({joints[0], rig_joint("child", 0, 0, 2, 0)}, authored.animClips[0].tracks);
    const ClipRebaseReport r = rebase_clips(m, authored.joints);
    CHECK(r.holds());
    const std::vector<JointMatrix> w = clip_world_pose(m, 0, 0.5f);
    CHECK_NEAR(w[1][13], 12.0, 1e-5);
    const auto [dp, dl] = worst_against(authored, m, 0);
    CHECK(dp <= kClipRebasePositionTolerance);
    CHECK(dl <= kClipRebaseLinearTolerance);
}

// R11-4: the shared sample times start at 0, end on the duration once, and strictly increase --
// at a duration a float rounding past a whole number of frames (1928 frames at 30 fps) and one
// shorter than the frame-count epsilon -- and equal the old times wherever those were valid.
CM_TEST(clip_rebase, sample_times_are_strictly_increasing_from_zero) {
    const float long_clip = 64.26667022705078f, tiny = 0.000001f;
    CHECK_EQ(long_clip, static_cast<float>(1928.0 / 30.0));
    std::vector<float> t = castlemist::exportgltf::animation_sample_times(long_clip, 30);
    CHECK(strictly_increasing_from_zero_to(t, long_clip));
    CHECK_EQ(t.size(), size_t{1929});
    t = castlemist::exportgltf::animation_sample_times(tiny, 30);
    CHECK(strictly_increasing_from_zero_to(t, tiny));
    CHECK_EQ(t.size(), size_t{2});
    CHECK(castlemist::exportgltf::animation_sample_times(0.0f, 30) == std::vector<float>{0.0f});
    size_t same = 0, fixed = 0;
    for (int n = 1; n <= 3000; ++n) {
        float d = static_cast<float>(n / 30.0);
        for (int k = 0; k < 3; ++k) d = std::nextafter(d, 0.0f);
        for (int k = -3; k <= 3; ++k, d = std::nextafter(d, 1e9f)) {
            const std::vector<float> now = castlemist::exportgltf::animation_sample_times(d, 30), old = old_sample_times(d, 30);
            CHECK(strictly_increasing_from_zero_to(now, d));
            if (strictly_increasing_from_zero_to(old, d)) {
                CHECK(now == old);
                ++same;
            } else {
                ++fixed;
            }
        }
    }
    CHECK(same > 20000);
    CHECK(fixed > 0);
}

// R11-4: the .glb's time accessors themselves, for the same two durations.
CM_TEST(clip_rebase, glb_time_accessors_are_strictly_increasing_from_zero) {
    ModelPreview m = humanoid();
    for (const float d : {64.26667022705078f, 0.000001f}) {
        gr::Anim c = m.animClips[kMove];
        c.duration = d;
        c.name = d > 1 ? "long" : "tiny";
        m.animClips.push_back(c);
        m.animClipTokens.push_back(m.animClipTokens.size() + 1);
        m.animClipBank.push_back(0);
        m.animClipMoveSpeed.push_back(0);
    }
    m.animationTokens = m.animClipTokens;
    AssemblyOptions opt;
    opt.animations = true;
    CharacterGlb out;
    std::string err;
    const fs::path dir = fs::temp_directory_path() / "cm_test_clip_rebase_times";
    fs::create_directories(dir);
    CHECK(render_character_glb(m, (dir / "times.glb").string(), opt, out, &err));
    const Glb g = parse_glb(out.bytes);
    for (const auto& [name, d] : {std::pair<const char*, float>{"long", 64.26667022705078f}, {"tiny", 0.000001f}}) {
        const json* a = glb_animation(g, name);
        CHECK(a != nullptr);
        if (!a) continue;
        CHECK((*a)["samplers"].size() > 0);
        for (const json& s : (*a)["samplers"]) {
            const std::vector<float> t = glb_floats(g, s["input"].get<size_t>());
            CHECK(strictly_increasing_from_zero_to(t, d));
        }
    }
}

// R11-5: a pruned joint's track never animates a kept joint that takes its name. A pruned leaf
// literally named "Head" and the humanoid bone:Head renamed "Head": the leaf's track (later in the
// clip, so it would win the writer's by-name lookup) is not the head's.
CM_TEST(clip_rebase, an_orphan_track_never_takes_a_renamed_joint) {
    ModelPreview authored = humanoid();
    ModelJoint leaf = rig_joint("Head", 8, 0, 3, -2);  // under bone:Neck01, unweighted: pruned
    authored.joints.push_back(leaf);
    gr::Anim clip;
    clip.valid = true;
    clip.name = "collide";
    clip.duration = 0.95f;
    clip.tracks.push_back(turning(authored.joints[9], 0, 0, 1, 0, 20, 40));  // bone:Head
    clip.tracks.push_back(turning(leaf, 1, 0, 0, 0, -60, 60));               // the pruned "Head"
    authored.animClips.push_back(clip);
    authored.animClipTokens.push_back(3);
    authored.animationTokens = authored.animClipTokens;
    authored.animClipBank.push_back(0);
    authored.animClipMoveSpeed.push_back(0);
    const size_t c = authored.animClips.size() - 1;
    ModelPreview m = authored;
    VrchatPrep prep;
    make_vrchat_ready(m, &prep, {}, nullptr);
    const int head = index_of(m, "Head");
    CHECK(head >= 0);
    CHECK_EQ(kept_names(prep)["bone:Head"], std::string("Head"));
    for (float t : times_of(m, c)) {
        const std::vector<JointMatrix> a = clip_world_pose(authored, c, t), f = clip_world_pose(m, c, t);
        const M4 want = to_m4(a[9]), got = to_m4(f[static_cast<size_t>(head)]);
        CHECK(position_error(got, want) <= kClipRebasePositionTolerance);
        CHECK(rotation_error(got, want) <= kClipRebaseRotationTolerance);
    }
}

// R11-7: the moving clip's last sample in the .glb the assembler writes after VRChat folding, read
// from its channels, against an oracle built here from the authored keys alone (no rebase code):
// each kept joint's authored world at the end of the clip, mirrored in X as the writer un-mirrors GW2.
CM_TEST(clip_rebase, glb_moving_clip_endpoint_matches_the_authored_pose) {
    const ModelPreview authored = humanoid();
    ModelPreview m = authored;
    VrchatPrep prep;
    make_vrchat_ready(m, &prep, {}, nullptr);
    AssemblyOptions opt;
    opt.animations = true;
    CharacterGlb out;
    std::string err;
    const fs::path dir = fs::temp_directory_path() / "cm_test_clip_rebase_endpoint";
    fs::create_directories(dir);
    CHECK(render_character_glb(m, (dir / "move.glb").string(), opt, out, &err));
    const Glb g = parse_glb(out.bytes);
    const json* move = glb_animation(g, "move");
    CHECK(move != nullptr);
    if (!move) return;
    const std::vector<float> times = glb_floats(g, (*move)["samplers"][0]["input"].get<size_t>());
    CHECK(strictly_increasing_from_zero_to(times, 0.95f));
    // The oracle: every authored track's last key (or the bind local), composed down the hierarchy.
    std::vector<M4> world(authored.joints.size());
    for (size_t j = 0; j < authored.joints.size(); ++j) {
        const ModelJoint& aj = authored.joints[j];
        float pos[3] = {aj.localPos[0], aj.localPos[1], aj.localPos[2]};
        float q[4] = {aj.localQuat[0], aj.localQuat[1], aj.localQuat[2], aj.localQuat[3]};
        for (const gr::Track& t : authored.animClips[kMove].tracks) {
            if (t.name != aj.name) continue;
            const std::vector<float>& o = t.ori.controls;
            for (int k = 0; k < 4; ++k) q[k] = o[o.size() - 4 + static_cast<size_t>(k)];
            const std::vector<float>& p = t.pos.controls;
            for (int k = 0; k < 3; ++k) pos[k] = p[p.size() - 3 + static_cast<size_t>(k)];
        }
        const M4 l = tr::m4_local(pos, q);
        world[j] = aj.parent < 0 ? l : tr::m4_mul(l, world[static_cast<size_t>(aj.parent)]);
    }
    const M4 mirror = {-1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const std::vector<M4> pose = glb_pose(g, move, times.size() - 1);
    size_t compared = 0;
    for (const auto& [orig, final_name] : kept_names(prep)) {
        const int n = glb_node(g, final_name);
        CHECK(n >= 0);
        if (n < 0) continue;
        const M4 want = tr::m4_mul(tr::m4_mul(mirror, world[static_cast<size_t>(index_of(authored, orig))]), mirror);
        CHECK(position_error(pose[static_cast<size_t>(n)], want) <= 10 * kClipRebasePositionTolerance);  // float keys
        CHECK(linear_error(pose[static_cast<size_t>(n)], want) <= 10 * kClipRebaseLinearTolerance);
        ++compared;
    }
    CHECK_EQ(compared, m.joints.size());
}
