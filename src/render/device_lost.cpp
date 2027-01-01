/// @file
/// @brief The model view's start-over after its device was taken away.

#include "castlemist/render/device_maker.h"

#include "detail/state.h"

#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"
#include "castlemist/render/riders.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace castlemist::render {

bool device_lost() { return device_gone(g_dev.Get()); }
bool drawn_in_software() { return software_device(g_dev.Get()); }

namespace {

/// How the model stands before the camera: what set_model() starts afresh and the user has set.
struct Standing {
    Mat4 rot = g_rot, home_rot = g_home_rot;
    Vec3 focus{g_focus[0], g_focus[1], g_focus[2]};
    float fov = g_fov_y, shift = g_shift_y;
    float dist = g_dist, home_dist = g_home_dist;
    bool home_fitted = g_home_fitted;
    PortraitLight portrait = g_portrait;
    Camera portrait_at = g_portrait_at;
    float pos[3], turn[3], scale[3];
    Standing() {
        std::copy(std::begin(g_obj_pos), std::end(g_obj_pos), pos);
        std::copy(std::begin(g_obj_rot), std::end(g_obj_rot), turn);
        std::copy(std::begin(g_obj_scale), std::end(g_obj_scale), scale);
    }
    void put_back() const {
        std::copy(std::begin(pos), std::end(pos), g_obj_pos);
        std::copy(std::begin(turn), std::end(turn), g_obj_rot);
        std::copy(std::begin(scale), std::end(scale), g_obj_scale);
        g_rot = rot;
        g_focus[0] = focus.x; g_focus[1] = focus.y; g_focus[2] = focus.z;
        g_dist = dist;
        g_fov_y = fov;
        g_shift_y = shift;
        g_home_rot = home_rot;
        g_home_dist = home_dist;
        g_home_fitted = home_fitted;
        g_portrait = portrait;
        g_portrait_at = portrait_at;
    }
};

} // namespace

void swap_model(const ModelPreview& model) {
    const Standing standing;
    const ClipRun run = g_clip_run;
    const int clip = g_clip_index, level = g_lod_level;
    const float time = g_anim_time;
    const bool playing = g_anim_playing, cloth = g_cloth_enabled, side_by_side = g_lod_side_by_side;
    const size_t subs = g_subs.size(), clips = g_clips.size(), bones = g_joints.size();
    const std::vector<castlemist::extract::HeldShape> held = g_shapes.model.held();
    ByHand by_hand = std::move(g_by_hand);
    auto parts = g_parts;

    set_model(model);
    if (g_subs.size() != subs || g_clips.size() != clips || g_joints.size() != bones) {   // another file after all
        home_view(static_cast<float>(g_w) / static_cast<float>(g_h));
        return;
    }
    g_shapes.model.set_held(held);
    g_aim_at_once = g_aim.on();
    set_animation(clip);
    g_clip_run = run;
    g_parts = std::move(parts);
    for (size_t i = 0; i < g_subs.size(); ++i) {
        g_subs[i].partShown = g_parts.shown(i);
        g_subs[i].tickedOn = g_parts.ticked_on(i) && g_parts.far_copy(i);
    }
    set_anim_time(time);
    set_playing(playing);
    g_by_hand = std::move(by_hand);
    if (level < lod_level_count()) set_lod_level(level);
    g_lod_side_by_side = side_by_side;
    if (cloth) set_cloth_enabled(true);
    standing.put_back();
}

bool recover_device(HWND window, const ModelPreview* on_show) {
    // None of it is on the device.
    const Standing standing;
    const float cutoff = g_alpha_cutoff, time = g_anim_time;
    const bool playing = g_anim_playing, cloth = g_cloth_enabled, side_by_side = g_lod_side_by_side;
    const ClipRun run = g_clip_run;
    const int clip = g_clip_index, highlight = g_highlight_submesh, level = g_lod_level;
    const uint64_t generation = g_model_generation;
    auto subs = g_subs;
    auto parts = g_parts;
    GroundPicture ground{g_ground_picture.side, std::move(g_ground_picture.rgba), {}};
    auto clips = g_clips;
    auto ground_pass = g_ground_pass;
    auto mix = g_mix;
    ByHand by_hand = std::move(g_by_hand);
    auto uvs = g_clip_uvs;
    auto consts = g_clip_consts;
    auto aims = g_clip_aims;
    const std::vector<GVertex> verts = vertices_without_shapes();   // as update_vertices left them
    const std::vector<castlemist::extract::HeldShape> held = g_shapes.model.held();
    const bool had_model = g_has_model;
    const auto people = riders();

    shutdown();
    if (!initialize(window)) {
        shutdown();   // a device without its shaders draws nothing
        return false;
    }
    if (!on_show) return true;
    set_model(*on_show);
    // A model opened while the device was gone never got in: it opens as any other does.
    if (!had_model || subs.size() != g_subs.size()) {
        home_view(static_cast<float>(g_w) / static_cast<float>(g_h));
        return true;
    }

    if (verts.size() == g_cloth_rest.size()) update_vertices(0, verts.data(), verts.size());
    g_shapes.model.set_held(held);
    g_model_generation = generation;
    set_ground_picture(ground.side, std::move(ground.rgba));
    g_clips = std::move(clips);
    g_ground_pass = std::move(ground_pass);
    g_mix = std::move(mix);
    g_clip_uvs = std::move(uvs);
    g_clip_consts = std::move(consts);
    g_clip_aims = std::move(aims);
    g_aim_at_once = g_aim.on();
    set_animation(clip);
    g_clip_run = run;
    g_parts = std::move(parts);
    g_subs = std::move(subs);
    set_anim_time(time);
    set_playing(playing);
    g_by_hand = std::move(by_hand);
    for (int i = 0; i < static_cast<int>(g_subs.size()); ++i)
        if (g_subs[static_cast<size_t>(i)].texReduced) set_submesh_tex_reduced(i, true);   // makes the half-size copies
    g_lod_level = level;
    g_lod_side_by_side = side_by_side;
    g_highlight_submesh = highlight;
    g_alpha_cutoff = cutoff;
    set_cloth_enabled(cloth);
    standing.put_back();
    set_riders(people);
    return true;
}

} // namespace castlemist::render
