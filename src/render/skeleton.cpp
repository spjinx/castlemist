/// @file
/// @brief Bind pose, animated pose, the bone palette and the CPU skinning fallback.

#include "detail/state.h"

#include "castlemist/native/granny_pose.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace castlemist::render {

// The pose composition and skin-matrix maths live in native/granny_pose.hpp so
// this renderer and the bgfx "Game 1:1" surface share one implementation.
using BoneXform = castlemist::granny::PoseXform;

// ModelJoint -> the shared PoseBone view. Rebuilt per call rather than cached:
// it is six pointers per bone against a full hierarchy walk, and caching it
// would need invalidating every time g_joints changed.
static std::vector<castlemist::granny::PoseBone> pose_bones() {
    std::vector<castlemist::granny::PoseBone> pb(g_joints.size());
    for (size_t i = 0; i < g_joints.size(); ++i) {
        const ModelJoint& j = g_joints[i];
        pb[i] = {j.name.c_str(), j.parent, j.localPos, j.localQuat, j.localScale, j.invWorld};
    }
    return pb;
}

// Poses the skeleton at the current clip + time into per-bone world transforms.
// clip -1 = bind pose: reuse the InverseWorld-derived positions with identity
// linear part (the skin palette then resolves to identity). Otherwise the shared
// Granny composition walks the hierarchy, sampling each bone's track by name and
// falling back to its bind local transform when the clip does not drive it.
void compute_clip_world(std::vector<BoneXform>& out) {
    const auto& J = g_joints;
    if (g_guest_pose && g_guest_pose->size() == J.size()) {
        out = *g_guest_pose;
        return;
    }
    if (g_mix.on() && g_mix.pose().size() == J.size()) {
        out = g_mix.pose();
        return;
    }
    const bool posed = (g_clip_index >= 0 && g_clip_index < static_cast<int>(g_clips.size()));
    if (!posed && ((g_aim.on() && g_aim.can_aim()) || g_aim.active() || g_stand.on() || g_billboards.any() || springs_shown() || worn_moves_bones())) {   // turned, so with the bones' real axes
        out.resize(J.size());
        for (size_t i = 0; i < J.size(); ++i) out[i] = castlemist::extract::bind_pose(J[i].invWorld);
        return;
    }
    if (!posed) {
        out.assign(J.size(), BoneXform{});
        for (size_t i = 0; i < J.size(); ++i) std::memcpy(out[i].pos, J[i].pos, sizeof out[i].pos);
        return;
    }
    castlemist::granny::composePose(pose_bones(), &g_clips[g_clip_index], g_anim_time, out);
}

void compute_world(std::vector<BoneXform>& out) {
    if (g_guest_pose) return compute_clip_world(out);
    if (!by_hand(out)) {   // bent by the user: in place of the clip and the look at the camera
        compute_clip_world(out);
        g_stand.apply(out);   // the client's order: the feet, the look, the legs of a creature with many
        g_aim.apply(out);
        g_stand.apply_chains(out);
        pose_worn(out);
        if (springs_shown()) g_springs.apply(g_spring_state, out);
    }
    turn_billboards(out);
}

// Uploads the bone matrix palette (register b1). Each entry = InverseWorld(bind,
// model->bone) * AnimatedWorld(bone->model), so a bind-pose bone resolves to
// identity and the vertex is left where it started. Row-major to match the HLSL.
void update_bone_palette() {
    if (!g_bonePalette || g_bone_cap == 0) return;
    std::vector<BoneXform> W;
    compute_world(W);
    std::vector<castlemist::granny::PoseBone> pb = pose_bones();
    int n = std::min<int>(static_cast<int>(g_joints.size()), static_cast<int>(g_bone_cap));
    const bool posed = rig_posed();
    std::vector<float> pal(static_cast<size_t>(g_bone_cap) * 16, 0.0f);
    for (int b = 0; b < static_cast<int>(g_bone_cap); ++b) {
        float* m = pal.data() + b * 16;
        if (!posed || b >= n) { // identity
            m[0] = m[5] = m[10] = m[15] = 1.0f;
            continue;
        }
        // Row-major, row-vector: the HLSL below does mul(rowvec, M).
        castlemist::granny::skinMatrix(pb[b], W[b], m);
    }
    D3D11_MAPPED_SUBRESOURCE ms;
    if (SUCCEEDED(g_ctx->Map(g_bonePalette.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
        std::memcpy(ms.pData, pal.data(), pal.size() * sizeof(float));
        g_ctx->Unmap(g_bonePalette.Get(), 0);
    }
}

// (Re)creates the bone palette StructuredBuffer sized to the current rig. 4 rows
// (float4) per bone; DYNAMIC so update_bone_palette refills it each frame.
void ensure_bone_palette(size_t bones) {
    if (bones == 0) { g_bonePalette.Reset(); g_bonePaletteSRV.Reset(); g_bone_cap = 0; return; }
    if (g_bone_cap >= bones && g_bonePalette) return; // existing buffer is big enough
    g_bonePaletteSRV.Reset();
    g_bonePalette.Reset();
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = 16; // one float4 row
    bd.ByteWidth = static_cast<UINT>(bones * 4 * 16); // 4 rows * 16 bytes per bone
    if (FAILED(g_dev->CreateBuffer(&bd, nullptr, &g_bonePalette))) { g_bone_cap = 0; return; }
    D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
    sv.Format = DXGI_FORMAT_UNKNOWN;
    sv.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    sv.Buffer.FirstElement = 0;
    sv.Buffer.NumElements = static_cast<UINT>(bones * 4);
    if (FAILED(g_dev->CreateShaderResourceView(g_bonePalette.Get(), &sv, &g_bonePaletteSRV))) {
        g_bonePalette.Reset(); g_bone_cap = 0; return;
    }
    g_bone_cap = static_cast<UINT>(bones);
}

// Fills the dynamic line buffer from the current pose. A bone is a green cross with a line
// to the nearest bone above it; an attach point is an orange cross alone (some stand far off
// the body, and a line to each would cover it); a helper node, when shown, is a grey cross
// with its line. Cheap enough to run every frame during playback.
void rebuild_skel_lines() {
    if (!g_has_skeleton || !g_skelVb || g_joints.empty()) return;
    std::vector<BoneXform> W;
    compute_world(W);
    const float cross = (g_radius > 1e-3f ? g_radius : 1.0f) * 0.012f;
    std::vector<LineVtx> verts;
    verts.reserve(W.size() * 8);
    using castlemist::extract::RigNodeKind;
    const auto kind = [](size_t i) { return i < g_joint_kinds.size() ? g_joint_kinds[i] : RigNodeKind::Bone; };
    const auto drawn = [&](size_t i) { return kind(i) == RigNodeKind::Bone || (kind(i) == RigNodeKind::Helper && g_show_skel_helpers); };
    for (size_t i = 0; i < W.size(); ++i) {
        const RigNodeKind k = kind(i);
        if (k == RigNodeKind::Helper && !g_show_skel_helpers) continue;
        static constexpr float kColors[3][3] = {{0.20f, 1.0f, 0.35f}, {1.0f, 0.62f, 0.18f}, {0.60f, 0.64f, 0.70f}};
        const float* c = kColors[static_cast<size_t>(k)];
        const auto put = [&](float x, float y, float z) { verts.push_back({x, y, z, c[0], c[1], c[2]}); };
        const float* p = W[i].pos;
        if (k != RigNodeKind::Attach) {
            int par = g_joints[i].parent;
            // A parent comes before its children in the file; the bound stops a bad file's loop.
            for (size_t steps = 0; steps < W.size() && par >= 0 && par < static_cast<int>(W.size()) && !drawn(static_cast<size_t>(par)); ++steps)
                par = g_joints[static_cast<size_t>(par)].parent;
            if (par >= 0 && par < static_cast<int>(W.size())) {
                const float* pp = W[static_cast<size_t>(par)].pos;
                put(pp[0], pp[1], pp[2]);
                put(p[0], p[1], p[2]);
            }
        }
        put(p[0] - cross, p[1], p[2]); put(p[0] + cross, p[1], p[2]);
        put(p[0], p[1] - cross, p[2]); put(p[0], p[1] + cross, p[2]);
        put(p[0], p[1], p[2] - cross); put(p[0], p[1], p[2] + cross);
    }
    g_skel_vert_count = std::min<UINT>(static_cast<UINT>(verts.size()), g_skel_vert_cap);
    if (!g_skel_vert_count) return;
    D3D11_MAPPED_SUBRESOURCE ms;
    if (SUCCEEDED(g_ctx->Map(g_skelVb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
        std::memcpy(ms.pData, verts.data(), g_skel_vert_count * sizeof(LineVtx));
        g_ctx->Unmap(g_skelVb.Get(), 0);
    }
}

// Stores the skeleton + decoded clips and allocates the dynamic line buffer.
void build_skeleton(const ModelPreview& model) {
    g_skelVb.Reset();
    g_skel_vert_count = 0;
    g_skel_vert_cap = 0;
    g_has_skeleton = false;
    g_joints = model.joints;
    g_joint_kinds = castlemist::extract::rig_node_kinds(model);
    set_aim_rig(model);
    set_spring_rig(model);
    g_billboards = castlemist::extract::BillboardRig::of(model.joints);
    forget_hand_pose();
    g_clips = model.animClips;
    g_ground_pass.set_model(model.animClips, model.animClipMoveSpeed);
    g_clip_uvs = model.animClipUvs;
    g_clip_consts = model.animClipConsts;
    g_clip_index = -1;
    g_anim_time = 0.0f;
    g_anim_playing = false;
    g_clip_run = {};
    g_mix.end();
    if (g_dev) ensure_bone_palette(g_joints.size()); // dynamic, any rig size
    if (!g_dev || g_joints.empty()) return;

    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.ByteWidth = static_cast<UINT>(g_joints.size() * 8 * sizeof(LineVtx));
    if (SUCCEEDED(g_dev->CreateBuffer(&bd, nullptr, &g_skelVb))) {
        g_skel_vert_cap = static_cast<UINT>(g_joints.size() * 8);
        g_has_skeleton = true;
        rebuild_skel_lines();
    }
}

// Static lighting/fog/texture-transform uniform environment for the game
// shaders (ported from gw2gsviewer.cpp main()). Camera uniforms are refilled
// per frame in render_game(); these constants stay put. A daylight SH rig +
// full-visibility fxclr so forward-lit and stipple-discard shaders both draw.
// (Re)derives the sun + SH-ambient GameShader lighting uniforms from the active
// environment rig (g_env_rig -- the map's real env chunk, the UI pick, or the
// baked GW2-daylight default). Split out of setup_game_uniforms so it can be
// re-run whenever the rig changes without touching the static (fog/texture)
// uniforms. The game's light PS reads each shChannel as dot(float4(N,1), ch), so
// .w is the flat (DC) ambient term and .y adds a vertical sky gradient. GW2_LIGHT
// scales it. Mapping is calibrated so a real ~1.0-1.3 intensity sun lands near
// ~0.8 (moody, no white clip) rather than blowing out to a "lamp".

void set_model_clips(const ModelPreview& model) {
    ++g_edited_clips;
    set_part_clips(model);
    g_clips = model.animClips;
    g_ground_pass.set_model(model.animClips, model.animClipMoveSpeed);
    g_clip_aims = model.animClipAims;
    g_stand.set_clips(model.rigProps, model.animClipTokens, model.animClips);
    g_clip_uvs = model.animClipUvs;
    g_clip_consts = model.animClipConsts;
    g_clip_index = -1;
    g_anim_time = 0.0f;
    g_anim_playing = false;
    g_clip_run = {};
    rebuild_skel_lines();
    update_parts();
}

void begin_pose_mix(castlemist::granny::PoseMixer::Clips clips, ClipParts parts) {
    g_mix.begin(std::move(clips));
    g_parts.begin_mix(std::move(parts));
    update_parts();
}
void set_pose_mix(const std::vector<castlemist::granny::MixLayer>& layers, float yaw, float pitch, float roll) {
    g_parts.set_mix(castlemist::extract::clip_shares(layers));
    update_parts();
    if (g_joints.empty()) return;
    g_mix.update(pose_bones(), layers, yaw, pitch, roll);
    if (g_show_skeleton) rebuild_skel_lines();
}
bool pose_mixing() { return g_mix.on(); }
void end_pose_mix() {
    g_parts.begin_mix(nullptr);
    update_parts();
    if (!g_mix.on()) {
        g_mix.end();
        return;
    }
    g_mix.end();
    rebuild_skel_lines();
}

void set_show_skeleton_helpers(bool show) {
    if (g_show_skel_helpers == show) return;
    g_show_skel_helpers = show;
    rebuild_skel_lines();
}
bool show_skeleton_helpers() { return g_show_skel_helpers; }
castlemist::extract::RigNodeCounts skeleton_nodes() { return castlemist::extract::rig_node_counts(g_joint_kinds); }

int animation_count() { return static_cast<int>(g_clips.size()); }
const char* animation_name(int i) {
    return (i >= 0 && i < static_cast<int>(g_clips.size())) ? g_clips[i].name.c_str() : "";
}
float animation_duration(int i) {
    return (i >= 0 && i < static_cast<int>(g_clips.size())) ? g_clips[i].duration : 0.0f;
}
// True if a curve is keyframed AND its control values actually vary across keys.
// Note: a static "zeropose" can still encode a few multi-knot spline curves whose
// control values are all identical (no real motion), so knots.size()>1 alone is not
// enough -- we must check that the samples actually change.
static bool curve_has_motion(const castlemist::granny::Curve& c, float least) {
    if (c.knots.size() <= 1 || c.dim <= 0) return false;
    int nk = static_cast<int>(c.controls.size()) / c.dim;
    if (nk <= 1) return false;
    for (int d = 0; d < c.dim; ++d) {
        float mn = c.controls[d], mx = mn;
        for (int k = 1; k < nk; ++k) {
            float v = c.controls[(size_t)k * c.dim + d];
            if (v < mn) mn = v; if (v > mx) mx = v;
        }
        if (mx - mn > least) return true;
    }
    return false;
}
// A clip has real motion if any transform curve is keyframed with varying values.
// Mount/prop models embed only a static "zeropose"; character/boss/weapon models
// embed many real keyframed clips that actually move the rig.
// A clip that moves only material state (UVs, constants; clip_material_anim.h) counts too:
// 564426's SandL slides its tentacles' mask and fades its cloud and poses no bone.
// With @p visibly, only a move big enough to see counts.
static bool clip_moves_bones(int i, bool visibly = false) {
    if (i < 0 || i >= static_cast<int>(g_clips.size())) return false;
    const float turn = visibly ? 0.03f : 1e-4f, move = visibly ? 0.5f : 1e-4f;
    for (const castlemist::granny::Track& tr : g_clips[i].tracks)
        if (curve_has_motion(tr.ori, turn) || curve_has_motion(tr.pos, move) || curve_has_motion(tr.sca, turn))
            return true;
    return false;
}
static bool clip_moves(int i) {
    if (i < 0 || i >= static_cast<int>(g_clips.size())) return false;
    if (clip_moves_bones(i) || g_shapes.model.moved_by(g_clips[static_cast<size_t>(i)])) return true;
    const size_t c = static_cast<size_t>(i);
    static const std::vector<ModelUvAnimCPU> kNoUvs;
    static const std::vector<ModelMatConstAnimCPU> kNoConsts;
    return castlemist::extract::clip_material_has_motion(c < g_clip_uvs.size() ? g_clip_uvs[c] : kNoUvs,
                                                         c < g_clip_consts.size() ? g_clip_consts[c] : kNoConsts);
}
// So does a clip that only shows and hides parts.
bool animation_has_motion(int i) { return clip_moves(i) || g_parts.clip_toggles(i, animation_duration(i), g_fxSim != nullptr); }
int first_motion_animation(int own) {
    // 118599's first own clip, "Invis", hides the tree and moves no bone by more than 0.05.
    for (int i = 0; i < own && i < static_cast<int>(g_clips.size()); ++i)
        if (g_clips[i].duration > 0.15f && clip_moves_bones(i, true)) return i;
    // Prefer a substantial clip: the static "zeropose" can carry a couple of
    // barely-varying curves over its ~1-frame (0.033s) duration, so require both
    // real motion and a non-trivial length to land on an actual animation.
    for (int i = 0; i < static_cast<int>(g_clips.size()); ++i)
        if (g_clips[i].duration > 0.15f && clip_moves(i)) return i;
    // Fallback: any clip with motion regardless of length.
    for (int i = 0; i < static_cast<int>(g_clips.size()); ++i)
        if (animation_has_motion(i)) return i;
    return -1;
}
int current_animation() { return g_clip_index; }
void set_animation(int clip_index) {
    if (clip_index < -1 || clip_index >= static_cast<int>(g_clips.size()))
        clip_index = -1;
    g_clip_run = {};
    end_hand_pose();
    if (!g_anim_playing && clip_index != g_clip_index) g_spring_state.clear();   // a still pose: hanging
    g_clip_index = clip_index;
    g_anim_time = 0.0f;
    QueryPerformanceCounter(&g_qpc_last);
    rebuild_skel_lines();
    update_parts();
}
void play_clip_run(const ClipRun& run) {
    set_animation(run.on() ? run.clips.front() : -1);
    if (g_clip_index < 0) return;
    g_clip_run = run;
    set_playing(true);
}
const ClipRun& clip_run() { return g_clip_run; }
void set_anim_time(float seconds) {
    if (seconds != g_anim_time) end_hand_pose();
    if (!g_anim_playing && seconds != g_anim_time) g_spring_state.clear();   // a held frame: hanging, and it holds
    g_anim_time = seconds;
    rebuild_skel_lines();
    update_parts();
}
float anim_time() { return g_anim_time; }
void set_playing(bool playing) {
    if (playing) end_hand_pose();
    g_anim_playing = playing;
    if (playing) QueryPerformanceCounter(&g_qpc_last);
}
bool is_playing() { return g_anim_playing; }
void pass_ground_by_clip(double seconds) {
    if (g_clip_index < 0 || static_cast<size_t>(g_clip_index) >= g_clips.size() || g_mix.on()) return;
    g_ground_pass.play(g_clip_index, seconds);
}

void set_playback_speed(float factor) { g_playback_speed = std::clamp(factor, 0.05f, 8.0f); }
float playback_speed() { return g_playback_speed; }


/// Writes the posed vertices, as many as g_cpu_verts has.
static void skin_to(GVertex* out) {
    std::vector<BoneXform> W;
    compute_world(W);
    std::vector<castlemist::granny::PoseBone> pb = pose_bones();
    const int nb = static_cast<int>(g_joints.size());
    std::vector<std::array<float, 16>> S(nb); // per-bone SkinMat (row-major, row-vector)
    for (int b = 0; b < nb; ++b) castlemist::granny::skinMatrix(pb[b], W[b], S[b].data());
    for (size_t i = 0; i < g_cpu_verts.size(); ++i) {
        const GVertex& s = g_cpu_verts[i];
        GVertex o = s;
        float p[3] = {0, 0, 0}, n[3] = {0, 0, 0}, t[3] = {0, 0, 0}, bt[3] = {0, 0, 0}, wsum = 0;
        for (int c = 0; c < 4; ++c) {
            float w = s.bwt[c];
            if (w <= 0.0f) continue;
            int bi = static_cast<int>(s.bidx[c]);
            if (bi < 0 || bi >= nb) continue;
            const float* M = S[bi].data();
            p[0] += w*(s.px*M[0]+s.py*M[4]+s.pz*M[8]+M[12]);
            p[1] += w*(s.px*M[1]+s.py*M[5]+s.pz*M[9]+M[13]);
            p[2] += w*(s.px*M[2]+s.py*M[6]+s.pz*M[10]+M[14]);
            n[0] += w*(s.nx*M[0]+s.ny*M[4]+s.nz*M[8]);
            n[1] += w*(s.nx*M[1]+s.ny*M[5]+s.nz*M[9]);
            n[2] += w*(s.nx*M[2]+s.ny*M[6]+s.nz*M[10]);
            t[0] += w*(s.tx*M[0]+s.ty*M[4]+s.tz*M[8]);
            t[1] += w*(s.tx*M[1]+s.ty*M[5]+s.tz*M[9]);
            t[2] += w*(s.tx*M[2]+s.ty*M[6]+s.tz*M[10]);
            bt[0] += w*(s.bx*M[0]+s.by*M[4]+s.bz*M[8]);
            bt[1] += w*(s.bx*M[1]+s.by*M[5]+s.bz*M[9]);
            bt[2] += w*(s.bx*M[2]+s.by*M[6]+s.bz*M[10]);
            wsum += w;
        }
        if (wsum > 1e-6f) {
            o.px = p[0]; o.py = p[1]; o.pz = p[2];
            o.nx = n[0]; o.ny = n[1]; o.nz = n[2];
            o.tx = t[0]; o.ty = t[1]; o.tz = t[2];
            o.bx = bt[0]; o.by = bt[1]; o.bz = bt[2];
        }
        out[i] = o;
    }
}

Mat4 posed_by_bone(size_t i) {
    Mat4 m = identity();
    if (i >= g_cpu_verts.size() || g_joints.empty() || !g_skin_ok || g_cpu_verts[i].bwt[0] < 0.999f) return m;
    const size_t bone = g_cpu_verts[i].bidx[0];
    std::vector<BoneXform> W;
    compute_world(W);
    const std::vector<castlemist::granny::PoseBone> pb = pose_bones();
    if (bone < pb.size() && bone < W.size()) castlemist::granny::skinMatrix(pb[bone], W[bone], m.m);
    return m;
}

bool cpu_skin_into(ID3D11Buffer* dst) {
    if (!dst || g_cpu_verts.empty() || g_joints.empty()) return false;
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(g_ctx->Map(dst, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return false;
    skin_to(static_cast<GVertex*>(ms.pData));
    g_ctx->Unmap(dst, 0);
    return true;
}

std::vector<GVertex> posed_vertices() {
    if (g_cloth_enabled && g_cloth_work.size() == g_cloth_rest.size()) return g_cloth_work;
    if (g_cpu_verts.empty() || g_joints.empty() || !rig_posed()) return g_cloth_rest;
    std::vector<GVertex> out(g_cpu_verts.size());
    skin_to(out.data());
    return out;
}

// Fullscreen relight pass: samples the offscreen game-shader render (g_sceneSRV)
// and writes exposure+ambient+gamma-brightened color to the backbuffer. Bound
// with no depth view so the fullscreen triangle always draws.

} // namespace castlemist::render
