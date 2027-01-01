/// @file
/// @brief A second model in the view's place, for as long as it is drawn: a rider beside a mount
///        (riders.cpp), an effect on a character (worn_view.cpp).
///
/// The renderer shows one model: its buffers, materials, rig and parts are state.h's variables. A guest is
/// a second set of those alone (CM_RENDER_RIDER_STATE).
///
/// @warning Not a public header -- internal to `src/render/`.

#pragma once

#include <algorithm>
#include <iterator>
#include <type_traits>
#include <utility>

#include "state.h"

// The variables that are the model's own: what set_model() fills and a draw of it reads.
// clang-format off
#define CM_RENDER_RIDER_STATE(X) \
    X(g_vb) X(g_ib) X(g_ibTwins) X(g_cpu_verts) X(g_vb_skinned) X(g_cloth) X(g_cloth_enabled)         \
    X(g_cloth_rest) X(g_cloth_lod0) X(g_cloth_work) X(g_vb_cloth) X(g_cloth_pieces)                   \
    X(g_cloth_file_active) X(g_mats) X(g_subs) X(g_has_model) X(g_model_generation) X(g_lod_levels)   \
    X(g_lod_level) X(g_lod_side_by_side) X(g_lod_stats) X(g_copy_offset_x) X(g_lod_cells)             \
    X(g_lod_saved) X(g_parts) X(g_shapes) X(g_game_mats) X(g_game_scrolls) X(g_game_any_ok)           \
    X(g_bonePalette) X(g_bonePaletteSRV) X(g_bone_cap) X(g_skin_ok) X(g_skelVb) X(g_skel_vert_count)  \
    X(g_skel_vert_cap) X(g_has_skeleton) X(g_joint_kinds) X(g_edited_materials) X(g_edited_clips)     \
    X(g_edited_vertices) X(g_joints) X(g_clips) X(g_ground_pass) X(g_clip_uvs) X(g_clip_consts) X(g_clip_index) \
    X(g_anim_time) X(g_anim_playing) X(g_mix) X(g_aim) X(g_clip_aims) X(g_aim_last) X(g_aim_at_once)  \
    X(g_fxClouds) X(g_fxEmitters) X(g_fxLights) X(g_fxSim) X(g_fxGeneration) X(g_fxBones) X(g_fxPosed) \
    X(g_fxSolo) X(g_highlight_submesh) X(g_alpha_cutoff) X(g_island_ranges) X(g_island_lookup)        \
    X(g_islands_tried) X(g_island_srv) X(g_color_by_serial)                                           \
    X(g_clip_run) X(g_billboards) X(g_by_hand) X(g_ground_picture)       \
    X(g_stand) X(g_stand_last) X(g_springs) X(g_spring_state) X(g_spring_last) X(g_worn)
// What set_model() starts afresh besides: the view's, put back after a guest is loaded.
#define CM_RENDER_VIEW_KEPT(X) \
    X(g_center) X(g_radius) X(g_half_extent) X(g_rot) X(g_dist) X(g_home_dist) X(g_home_rot)          \
    X(g_home_fitted) X(g_focus) X(g_scene_shown) X(g_obj_pos) X(g_obj_rot) X(g_obj_scale)             \
    X(g_gizmo_dragging) X(g_gizmo_axis) X(g_post_exp) X(g_fx_qpc_init) X(g_show_effects) X(g_show_skeleton) \
    X(g_fov_y) X(g_shift_y) X(g_portrait) X(g_portrait_at)
// clang-format on

namespace castlemist::render {

struct GuestModel {
#define X(name) std::remove_reference_t<decltype(::castlemist::render::name)> name{};
    CM_RENDER_RIDER_STATE(X)
#undef X
    void swap_in() {
        using std::swap;
#define X(name) swap(::castlemist::render::name, this->name);
        CM_RENDER_RIDER_STATE(X)
#undef X
    }
};

/// The guest's model in place of the view's.
class GuestScope {
public:
    explicit GuestScope(GuestModel& m) : m_(m), soft_(g_guest_soft) {
        g_guest_soft = std::any_of(g_game_mats.begin(), g_game_mats.end(), [](const GameMatGPU& g) { return g.ok && g.depthSlots; });
        m_.swap_in();
    }
    ~GuestScope() {
        m_.swap_in();
        g_guest_soft = soft_;
        g_guest_place = nullptr;
        g_guest_pose = nullptr;
    }
    GuestScope(const GuestScope&) = delete;
    GuestScope& operator=(const GuestScope&) = delete;
    /// Where it is, and how it is posed (null: by its own clip).
    void at(const Mat4* place, const std::vector<castlemist::granny::PoseXform>* pose = nullptr) {
        g_guest_place = place;
        g_guest_pose = pose;
    }

private:
    GuestModel& m_;
    bool soft_;
};

template <typename T>
struct Kept {
    explicit Kept(T& v) : at(v), was(v) {}
    ~Kept() { at = was; }
    T& at;
    T was;
};
template <typename T, size_t N>
struct Kept<T[N]> {
    explicit Kept(T (&v)[N]) : at(v) { std::copy(std::begin(v), std::end(v), was); }
    ~Kept() { std::copy(std::begin(was), std::end(was), at); }
    T (&at)[N];
    T was[N];
};

/// Loads @p model as a guest; the view stays as it is. False when it has nothing to show.
inline bool load_guest(GuestModel& guest, const ModelPreview& model) {
    guest.g_lod_level = 0;
    guest.g_clip_index = -1;
    guest.g_highlight_submesh = -1;
    guest.g_alpha_cutoff = -1.0f;
    {
#define X(name) [[maybe_unused]] const Kept<std::remove_reference_t<decltype(::castlemist::render::name)>> kept_##name(::castlemist::render::name);
        CM_RENDER_VIEW_KEPT(X)
#undef X
        GuestScope scope(guest);
        set_model(model);
    }
    return guest.g_has_model;
}

/// A buffer for the posed vertices of a guest: the game's shaders take them so.
inline ComPtr<ID3D11Buffer> guest_vertices(const GuestModel& guest) {
    ComPtr<ID3D11Buffer> out;
    if (!g_dev || guest.g_cpu_verts.empty()) return out;
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.ByteWidth = static_cast<UINT>(guest.g_cpu_verts.size() * sizeof(GVertex));
    if (FAILED(g_dev->CreateBuffer(&bd, nullptr, &out))) out.Reset();
    return out;
}

} // namespace castlemist::render
