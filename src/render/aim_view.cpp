/// @file
/// @brief castlemist/render/aim_view.h: one step of the turn a frame, and the poses made with it.

#include "castlemist/render/aim_view.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "castlemist/native/gw2model_types.hpp"
#include "detail/state.h"

namespace castlemist::render {
namespace {

/// @p p, a place of the drawn world, in the model's own space.
Vec3 to_model(const Mat4& m, Vec3 p) {
    const float (&a)[16] = m.m;
    p = {p.x - a[12], p.y - a[13], p.z - a[14]};
    const Vec3 r0{a[0], a[1], a[2]}, r1{a[4], a[5], a[6]}, r2{a[8], a[9], a[10]};
    const auto cross = [](Vec3 u, Vec3 v) { return Vec3{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x}; };
    const auto dot = [](Vec3 u, Vec3 v) { return u.x * v.x + u.y * v.y + u.z * v.z; };
    const Vec3 c0 = cross(r1, r2), c1 = cross(r2, r0), c2 = cross(r0, r1);
    const float det = dot(r0, c0);
    if (!(std::fabs(det) > 1e-12f)) return p;
    return {dot(p, c0) / det, dot(p, c1) / det, dot(p, c2) / det};
}

bool on_clip() { return g_clip_index >= 0 && g_clip_index < static_cast<int>(g_clips.size()); }

uint64_t asked() {
    return on_clip() && static_cast<size_t>(g_clip_index) < g_clip_aims.size() ? g_clip_aims[static_cast<size_t>(g_clip_index)] : 0;
}

} // namespace

bool rig_posed() { return g_guest_pose || g_by_hand.now.on() || g_mix.on() || on_clip() || g_aim.active() || g_stand.on() || g_stand.active() || g_billboards.any() || springs_shown() || worn_moves_bones(); }

void set_aim_rig(const ModelPreview& model) {
    std::vector<uint64_t> joints;
    std::vector<int> parents;
    for (const ModelJoint& j : model.joints) {
        joints.push_back(castlemist::model::tokenizeBoneName(j.name));
        parents.push_back(j.parent);
    }
    g_aim.set_rig(model.aimSettings, joints, std::move(parents));
    g_clip_aims = model.animClipAims;
    g_aim_last.QuadPart = 0;
    set_stand_rig(model);
}

void step_aim() {
    if (g_by_hand.now.on() || (!g_aim.on() && !g_aim.active())) {
        g_aim_at_once = false;
        g_aim_last.QuadPart = 0;
        return;
    }
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    float seconds = 0;
    // A view nobody touched drew no frames: the wait was no time to turn in.
    if (g_aim_last.QuadPart && g_qpc_freq.QuadPart && g_time_pin < 0.0f)
        seconds = std::min(static_cast<float>(double(now.QuadPart - g_aim_last.QuadPart) / double(g_qpc_freq.QuadPart)), 0.05f);
    g_aim_last = now;

    std::vector<castlemist::granny::PoseXform> pose;
    compute_clip_world(pose);
    g_stand.apply(pose);
    Vec3 eye;
    Mat4 view, proj;
    main_camera(eye, view, proj);
    const Vec3 at = to_model(model_matrix(), eye);
    const float target[3] = {at.x, at.y, at.z};
    bool changed = true;
    if (g_aim_at_once) g_aim.settle(pose, target, asked());
    else changed = g_aim.advance(pose, target, asked(), seconds);
    g_aim_at_once = false;
    if (changed) rebuild_skel_lines();
}

bool can_look_at_camera() { return g_aim.can_aim(); }

void set_look_at_camera(bool on, bool at_once) {
    if (at_once) g_aim_at_once = true;
    g_aim.set_on(on);
}

bool looks_at_camera() { return g_aim.on(); }

uint64_t aim_setting() {
    const castlemist::extract::AimConfig* c = g_aim.on() ? g_aim.config(g_aim.setting(asked())) : nullptr;
    return c ? c->name : 0;
}

} // namespace castlemist::render
