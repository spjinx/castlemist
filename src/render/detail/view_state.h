/// @file
/// @brief The model renderer's state as one list: what a model view owns.
///
/// Every variable of detail/state.h that is not `constexpr`, in its order there.
/// model_view.cpp keeps one copy of each per view and swaps the current view's in
/// (castlemist/render/model_view.h). A variable added to state.h goes here too:
/// one left out would be shared by every view, and
/// tests/test_render_model_view.cpp fails on it.
///
/// @warning Not a public header -- internal to `src/render/`.

#pragma once

#include <cstddef>

#include "detail/state.h"

// clang-format off
#define CM_RENDER_VIEW_STATE(X) \
    X(g_light_intensity) X(g_light_follow) X(g_light_angle) X(g_preview_rig) X(g_hwnd) X(g_dev)   \
    X(g_light_turn) X(g_ambient) X(g_sun_scale) X(g_rig_turn)                                     \
    X(g_ctx) X(g_swap) X(g_rtv) X(g_dsv) X(g_sceneTex) X(g_sceneRTV) X(g_sceneSRV)                \
    X(g_behindTex) X(g_behindRTV) X(g_behindSRV) X(g_behindPS) X(g_standsPS) X(g_blendAlphaOnly) X(g_dssBehind) X(g_postVS)                        \
    X(g_sceneDepthTex) X(g_sceneDepthRTV) X(g_sceneDepthSRV) X(g_sceneDepthPS) X(g_sampPoint)     \
    X(g_postPS) X(g_postCB) X(g_post_ready) X(g_post_exp) X(g_post_amb) X(g_post_gamma)           \
    X(g_post_exp_env) X(g_nrmTex) X(g_nrmRTV) X(g_nrmSRV) X(g_lightTex) X(g_lightRTV)             \
    X(g_lightSRV) X(g_nrmVs) X(g_nrmPs) X(g_lightVs) X(g_lightPs) X(g_lightCB)                    \
    X(g_lightprepass_on) X(g_vs) X(g_ps) X(g_il) X(g_ilUv) X(g_hiVs) X(g_hiPs) X(g_highlight_submesh) \
    X(g_cbyVs) X(g_cbyPs) X(g_cby_tried) X(g_color_by) X(g_color_by_serial) X(g_island_ranges)    \
    X(g_island_lookup) X(g_islands_tried) X(g_island_srv) X(g_nvVs) X(g_nvMapPs) X(g_nvWorldPs)   \
    X(g_nv_tried) X(g_nvDepth) X(g_nvDepthSRV) X(g_cutCB) X(g_alpha_cutoff)                       \
    X(g_cb) X(g_samp) X(g_rsSolid) X(g_rsWire) X(g_rsCullFront) X(g_rsCullBack) X(g_dss)          \
    X(g_dssNoWrite) X(g_blendOpaque) X(g_blendAlpha) X(g_vb) X(g_ib) X(g_ibTwins) X(g_cpu_verts)  \
    X(g_glassVs) X(g_glassPs) X(g_glassIl) X(g_glassCb) X(g_blendGlass) X(g_blendNoColour)        \
    X(g_blendPane)                                                                                \
    X(g_dssEqual)                                                                                 \
    X(g_vb_skinned) X(g_qpc_start) X(g_time_pin) X(g_cloth) X(g_cloth_enabled) X(g_cloth_rest)    \
    X(g_cloth_lod0) X(g_cloth_work) X(g_vb_cloth) X(g_cloth_wind) X(g_cloth_last) X(g_cloth_pieces)               \
    X(g_cloth_file_active)                                                                        \
    X(g_mats) X(g_subs) X(g_has_model) X(g_model_generation) X(g_lod_levels) X(g_lod_level) X(g_lod_side_by_side)       \
    X(g_lod_stats) X(g_copy_offset_x) X(g_lod_cells) X(g_lod_saved) X(g_parts) X(g_ground_picture) X(g_shapes) X(g_playback_speed) X(g_game_mats)    \
    X(g_game_vals) X(g_game_scrolls) X(g_scene_game_scrolls) X(g_game_any_ok)                     \
    X(g_game_uniforms_ready) X(g_env_rig) X(g_env_rig_active) X(g_bonePalette)                    \
    X(g_bonePaletteSRV) X(g_bone_cap) X(g_skin_ok) X(g_lineVs) X(g_linePs) X(g_lineIl)            \
    X(g_dssNoDepth) X(g_skelVb) X(g_skel_vert_count) X(g_skel_vert_cap) X(g_has_skeleton)         \
    X(g_show_skeleton) X(g_joint_kinds) X(g_show_skel_helpers) X(g_gizVs) X(g_gizPs) X(g_gizIl) X(g_gizVb) X(g_giz_vert_cap)              \
    X(g_gizmo_mode) X(g_show_grid) X(g_gizmo_hover) X(g_gizmo_axis) X(g_gizmo_dragging)           \
    X(g_grid_under_feet) X(g_ground_offset) X(g_ground_pass)                                      \
    X(g_edited_materials) X(g_edited_clips) X(g_edited_vertices)                                  \
    X(g_obj_pos) X(g_obj_rot) X(g_obj_scale) X(g_giz_down) X(g_giz_start_pos) X(g_giz_start_rot)  \
    X(g_giz_start_scale) X(g_giz_start_angle) X(g_giz_start_dist) X(g_joints) X(g_clips)          \
    X(g_clip_uvs) X(g_clip_consts) X(g_clip_index) X(g_anim_time) X(g_anim_playing) X(g_clip_run) X(g_mix)      \
    X(g_qpc_freq) X(g_qpc_last) X(g_scene_models) X(g_scene_insts) X(g_scene_mode)                \
    X(g_scene_shown) X(g_scene_center) X(g_scene_radius) X(g_scene_lo) X(g_scene_hi)              \
    X(g_layer_visible) X(g_focus_model) X(g_show_focus) X(g_w) X(g_h) X(g_center) X(g_radius)     \
    X(g_half_extent) X(g_rot) X(g_dist) X(g_mode) X(g_fxClouds) X(g_fxEmitters) X(g_fxLights)     \
    X(g_home_dist) X(g_home_rot) X(g_home_fitted)                                                 \
    X(g_fxSim) X(g_show_effects) X(g_fxIntensity) X(g_fxWindDir) X(g_fxWindGust)                  \
    X(g_fx_qpc_last) X(g_fx_qpc_init) X(g_fxGeneration) X(g_fxSeed) X(g_fxSpeed) X(g_fxPaused)    \
    X(g_fxSolo) X(g_fxBones) X(g_fxPosed) X(g_fxLate) X(g_clip_way) X(g_came) X(g_partVs) X(g_partPs) X(g_partPsStraight) X(g_partIl) X(g_partVb) X(g_partCb) X(g_partVbCap)        \
    X(g_blendAdd) X(g_softDisc)                                                                   \
    X(g_aim) X(g_clip_aims) X(g_aim_last) X(g_aim_at_once) X(g_billboards) X(g_by_hand)            \
    X(g_stand) X(g_stand_last) X(g_springs) X(g_spring_state) X(g_spring_last) X(g_plant_clock) X(g_plant_pipe)                                             \
    X(g_backdrop) X(g_backPS) X(g_backCB) X(g_focus) X(g_jitter) X(g_fov_y) X(g_shift_y)      \
    X(g_portrait) X(g_portrait_at) X(g_stillSRV) X(g_stillPS)                  \
    X(g_riders) X(g_worn) X(g_in_combat) X(g_guest_place) X(g_guest_pose) X(g_guest_soft) X(g_guest_strength)
// clang-format on

namespace castlemist::render {

/// The names in CM_RENDER_VIEW_STATE, for the test that compares them with state.h.
const char* const* view_state_names(size_t& count);

/// The current view's device, for the test that counts what shutdown() leaves on it.
ID3D11Device* view_device();

} // namespace castlemist::render
