/// @file
/// @brief castlemist/render/ground_view.h: the model renderer's feet, a step a frame.

#include "castlemist/render/ground_view.h"

#include <algorithm>

#include "detail/state.h"

namespace castlemist::render {

bool can_stand_on_ground() { return g_stand.can_stand(); }
void set_ground(const castlemist::extract::SlopedGround& ground) { g_stand.set_ground(ground); }
const castlemist::extract::SlopedGround& ground() { return g_stand.ground(); }

void set_stand_rig(const ModelPreview& model) {
    std::vector<castlemist::granny::PoseBone> bones;
    for (const ModelJoint& j : model.joints) bones.push_back({j.name.c_str(), j.parent, j.localPos, j.localQuat, j.localScale, j.invWorld});
    g_stand.set_rig(model.rigProps, model.aimSettings, bones);
    g_stand.set_clips(model.rigProps, model.animClipTokens, model.animClips);
    g_stand_last.QuadPart = 0;
}

void step_stand() {
    if (!g_stand.on() && !g_stand.active()) {
        g_stand_last.QuadPart = 0;
        return;
    }
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    float seconds = 0;   // as step_aim(): a wait nobody saw is no time to move in
    if (g_stand_last.QuadPart && g_qpc_freq.QuadPart)
        seconds = std::min(static_cast<float>(double(now.QuadPart - g_stand_last.QuadPart) / double(g_qpc_freq.QuadPart)), 0.05f);
    g_stand_last = now;
    std::vector<castlemist::granny::PoseXform> pose;
    compute_clip_world(pose);
    if (g_stand.step(pose, g_mix.on() ? -1 : g_clip_index, g_anim_time, g_anim_playing, seconds, g_time_pin >= 0.0f)) rebuild_skel_lines();
}

} // namespace castlemist::render
