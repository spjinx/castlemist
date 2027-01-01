/// @file
/// @brief The swinging bones of the model on show: once a frame they go on, at each pose they are laid over it.
///
/// The orbit is the camera's, so turning the model with the mouse leaves them alone; the Move panel's
/// place, turn and size are the model's own, and swing them.

#include "castlemist/render/spring_view.h"

#include <algorithm>

#include "castlemist/native/gw2model.hpp"
#include "detail/state.h"

namespace castlemist::render {
namespace {

bool g_swing = true;

/// What plays now, for the numbers a clip changes.
std::vector<castlemist::extract::SpringClip> playing() {
    if (g_mix.on()) return castlemist::extract::spring_clips(g_mix);
    if (g_clip_index < 0 || static_cast<size_t>(g_clip_index) >= g_clips.size()) return {};
    return {{&g_clips[static_cast<size_t>(g_clip_index)], g_anim_time, 1.0f}};
}

} // namespace

void set_springs_swing(bool on) { g_swing = on; }
bool springs_swing() { return g_swing; }
bool has_springs() {
    return std::any_of(g_joints.begin(), g_joints.end(), [](const ModelJoint& j) { return j.spring && j.spring->active(); });
}

bool springs_shown() { return g_swing && g_springs.any() && !g_by_hand.now.on(); }   // a pose made by hand holds

namespace {
/// The rig of @p joints; the moving cloth's own bones are left out, for the cloth hangs and swings by itself.
void make_springs(const std::vector<ModelJoint>& joints) {
    std::vector<char> cloth(joints.size(), 0);
    if (g_cloth_enabled && g_cloth_file_active)
        for (const ClothPieceCPU& p : g_cloth_pieces)
            for (size_t i = p.hasWeights ? p.lockCount : p.vertices.size(); i < p.vertices.size(); ++i)
                for (int k = 0; k < 4; ++k)
                    if (p.vertices[i].bwt[k] > 0 && p.vertices[i].bidx[k] < cloth.size()) cloth[p.vertices[i].bidx[k]] = 1;
    std::vector<castlemist::extract::SpringRig::Bone> bones;
    for (size_t i = 0; i < joints.size(); ++i) {
        const ModelJoint& j = joints[i];
        bones.push_back({castlemist::model::tokenizeBoneName(j.name), j.parent, j.localPos, j.invWorld, cloth[i] ? nullptr : j.spring});
    }
    g_springs = castlemist::extract::SpringRig(bones);
    g_spring_state.clear();
    g_spring_last.QuadPart = 0;
}
} // namespace

void set_spring_rig(const ModelPreview& model) { make_springs(model.joints); }
void springs_beside_cloth() { make_springs(g_joints); }

void step_springs() {
    if (!springs_shown()) {
        if (!g_spring_state.started()) return;
        g_spring_state.clear();
        if (g_show_skeleton) rebuild_skel_lines();
        return;
    }
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    const bool pinned = g_time_pin >= 0.0f;
    castlemist::extract::SpringFrame frame;
    // At rest nothing was drawn: that wait was no time to swing in.
    if (!pinned && g_spring_state.moving() && g_spring_last.QuadPart && g_qpc_freq.QuadPart)
        frame.seconds = static_cast<float>(double(now.QuadPart - g_spring_last.QuadPart) / double(g_qpc_freq.QuadPart));
    else if (!pinned) frame.seconds = 1.0f / 60;
    g_spring_last = now;
    if (is_playing()) frame.seconds *= g_playback_speed;

    std::vector<castlemist::granny::PoseXform> pose;
    compute_clip_world(pose);
    g_stand.apply(pose);   // as compute_world() does
    g_aim.apply(pose);
    g_stand.apply_chains(pose);
    pose_worn(pose);
    const Mat4 place = object_matrix();
    if (!gizmo_identity()) frame.placement = place.m;
    const std::vector<castlemist::extract::SpringClip> clips = playing();
    frame.clips = clips.data();
    frame.clip_count = clips.size();
    bool changed = g_springs.advance(g_spring_state, pose, frame);
    if (changed && pinned) {   // time stands still, and the pose is another one: hanging, the same on every run
        g_spring_state.clear();
        g_springs.advance(g_spring_state, pose, frame);
    }
    if (changed && g_show_skeleton) rebuild_skel_lines();
}

} // namespace castlemist::render
