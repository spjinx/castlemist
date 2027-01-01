/// @file
/// @brief Toolbar commands: zoom, fit, render mode, gizmo mode, LOD selectors.

#include "detail/app_state.h"

#include "castlemist/render/model_view.h"
#include "detail/submesh_names.h"

#include "castlemist/core/text.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_image.h"

#include <algorithm>
#include <cmath>
#include <cwchar>

namespace castlemist::ui {

void set_export_enabled(bool enabled) {
    if (g_file_menu == nullptr) {
        return;
    }
    UINT flags = enabled ? MF_ENABLED : (MF_GRAYED | MF_DISABLED);
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_COMPRESSED, flags);
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_DECOMPRESSED, flags);

    const bool image = enabled && g_app != nullptr &&
                       (shell::image_entry_decodable() || (g_app->current_entry().pimg_paged != nullptr));
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_PNG, image ? MF_ENABLED : (MF_GRAYED | MF_DISABLED));

    bool modelReady = enabled && g_app != nullptr &&
                      g_app->current_entry().kind == PreviewKind::Model && g_app->current_entry().model;
    bool mapReady = enabled && g_app != nullptr &&
                    g_app->current_entry().kind == PreviewKind::Map && !g_app->current_entry().decompressed.empty();
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_GLTF_MODEL, modelReady ? MF_ENABLED : (MF_GRAYED | MF_DISABLED));
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_GLTF_MODEL_ATLAS,
                   modelReady ? MF_ENABLED : (MF_GRAYED | MF_DISABLED));
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_VRCHAT_MODEL, modelReady ? MF_ENABLED : (MF_GRAYED | MF_DISABLED));
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_PRINT3D, modelReady ? MF_ENABLED : (MF_GRAYED | MF_DISABLED));
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_SIMPLE_OBJ, modelReady ? MF_ENABLED : (MF_GRAYED | MF_DISABLED));
    // Greyed while an Export World (Map) runs: one export at a time.
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_WORLD_MAP,
                   mapReady && !world_export_running() ? MF_ENABLED : (MF_GRAYED | MF_DISABLED));
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_SKYBOX_MAP, mapReady ? MF_ENABLED : (MF_GRAYED | MF_DISABLED));
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_UNITY,
                   modelReady || (mapReady && !world_export_running()) ? MF_ENABLED : (MF_GRAYED | MF_DISABLED));
}

void show_loading(bool loading, uint32_t mft_index) {
    if (g_app == nullptr) {
        return;
    }
    if (loading) {
        wchar_t buf[128];
        swprintf(buf, 128, L"Loading entry #%u...", mft_index);
        SetWindowTextW(g_app->hwnd_status_label, buf);
        ShowWindow(g_app->hwnd_progress, SW_SHOW);
        SendMessageW(g_app->hwnd_progress, PBM_SETMARQUEE, TRUE, 30);
    } else {
        SendMessageW(g_app->hwnd_progress, PBM_SETMARQUEE, FALSE, 0);
        ShowWindow(g_app->hwnd_progress, SW_HIDE);
        SetWindowTextW(g_app->hwnd_status_label, L"Ready");
    }
}

void zoom_by(float factor) {
    if (g_app == nullptr) {
        return;
    }
    g_app->preview_zoom = std::clamp(g_app->preview_zoom * factor, 0.05f, 40.0f);
    castlemist::gfx::set_view(g_app->preview_zoom, g_app->preview_pan_x, g_app->preview_pan_y);
    InvalidateRect(g_app->hwnd_preview, nullptr, FALSE);
}

void rotate_90() {
    if (g_app == nullptr) {
        return;
    }
    g_app->preview_rotation_quarters = (g_app->preview_rotation_quarters + 1) % 4;
    g_app->preview_pan_x = 0.0f;
    g_app->preview_pan_y = 0.0f;
    castlemist::gfx::set_rotation(g_app->preview_rotation_quarters);
    castlemist::gfx::set_view(g_app->preview_zoom, g_app->preview_pan_x, g_app->preview_pan_y);
    InvalidateRect(g_app->hwnd_preview, nullptr, FALSE);
}

void fit_view() {
    if (g_app == nullptr) {
        return;
    }
    g_app->preview_zoom = 1.0f;
    g_app->preview_pan_x = 0.0f;
    g_app->preview_pan_y = 0.0f;
    castlemist::gfx::reset_view();
    InvalidateRect(g_app->hwnd_preview, nullptr, FALSE);
}

void set_model_mode(castlemist::render::RenderMode mode) {
    if (g_app == nullptr) {
        return;
    }
    g_app->model_mode = mode;
    // Full / Plain / Wireframe / Shader all belong to the Direct3D 11 renderer,
    // so picking one has to bring its surface back. Without this the mode did
    // change underneath, but the "Game 1:1" bgfx surface stayed on top of it
    // and nothing appeared to happen -- the buttons looked dead.
    if (g_app->bgfx_view_active) {
        g_app->bgfx_view_active = false;
        if (g_app->hwnd_mode_gw2bgfx != nullptr)
            SendMessageW(g_app->hwnd_mode_gw2bgfx, BM_SETCHECK, BST_UNCHECKED, 0);
        carry_anim_from_bgfx();   // Game 1:1's playhead was the one on screen
        relayout();
    }
    castlemist::render::set_mode(mode);
    update_cutoff_state();
    update_light_state();
    sync_anim_timer();   // Shader mode may show a scrolling material
    update_anim_seek_ui(false);
    InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
}

bool view_moves_by_itself() {
    if (model_sounds_need_the_clock()) return true;
    return g_app->bgfx_view_active ? castlemist::gw2bgfxview::moves_by_itself() : castlemist::render::moves_by_itself();
}

namespace {

// The next frame of the 3D view on screen, and only while it has something that moves (skeleton
// playback, scrolling materials, particle and light effects). Repainting otherwise -- with the
// bind pose or a still clip, effects that are over or paused -- burns a frame on the UI thread
// and makes dragging and list selection feel unresponsive.
void anim_tick() {
    if (g_app == nullptr) return stop_anim_timer();
    sync_anim_timer();
    if (!anim_timer_on()) return;
    InvalidateRect(g_app->bgfx_view_active ? g_app->hwnd_model_bgfx : g_app->hwnd_model, nullptr, FALSE);
    // The scrub bar follows playback on whichever surface is shown.
    if (castlemist::render::is_playing() || castlemist::gw2bgfxview::is_playing()) update_anim_seek_ui(false);
}

FrameTicker& anim_ticker() {
    static auto* ticker = new FrameTicker(anim_tick);   // outlives the window, never the thread's last message
    return *ticker;
}

// Clips in a row (render::ClipRun) go on in the view on screen alone. The other view, the clip chooser and
// Play follow it here, and once more when the row is over.
void follow_clip_run() {
    namespace r = castlemist::render;
    namespace gv = castlemist::gw2bgfxview;
    static bool followed = false;
    const bool game = g_app->bgfx_view_active && gv::has_model();
    const bool on = game ? gv::clip_run().on() : r::clip_run().on();
    if (!on && !followed) return;
    const bool over = !on;
    followed = on;
    const int clip = game ? gv::current_animation() : r::current_animation();
    if (over || r::current_animation() != gv::current_animation()) {
        if (game) carry_anim_from_bgfx();
        else carry_anim_to_bgfx();
    }
    if (SendMessageW(g_app->hwnd_anim_combo, CB_GETCURSEL, 0, 0) != clip + 1)
        SendMessageW(g_app->hwnd_anim_combo, CB_SETCURSEL, static_cast<WPARAM>(clip + 1), 0);
    const bool playing = game ? gv::is_playing() : r::is_playing();
    if ((SendMessageW(g_app->hwnd_anim_play, BM_GETCHECK, 0, 0) == BST_CHECKED) != playing)
        SendMessageW(g_app->hwnd_anim_play, BM_SETCHECK, playing ? BST_CHECKED : BST_UNCHECKED, 0);
    update_anim_seek_ui(false);
}

} // namespace

void sync_anim_timer() {
    if (g_app == nullptr || g_app->hwnd_main == nullptr) return;
    follow_clip_run();
    follow_model_sounds();
    // Only the surface on screen counts: the other paints nothing.
    const HWND surface = g_app->bgfx_view_active ? g_app->hwnd_model_bgfx : g_app->hwnd_model;
    anim_ticker().run_while(surface, view_moves_by_itself());
}

void stop_anim_timer() { anim_ticker().stop(); }

bool anim_timer_on() { return anim_ticker().running(); }

void update_anim_seek_ui(bool reset) {
    if (g_app == nullptr || g_app->hwnd_anim_seek == nullptr) return;
    namespace r = castlemist::render;
    namespace gv = castlemist::gw2bgfxview;
    // The clip index means the same clip in both views; the time is the visible surface's,
    // as the two keep their own clocks.
    const int clip = r::current_animation();
    const float dur = clip >= 0 ? std::max(0.0f, r::animation_duration(clip)) : 0.0f;
    EnableWindow(g_app->hwnd_anim_seek, clip >= 0 && dur > 0.0f);
    if (g_app->anim_seek_dragging) return;   // the thumb and the readout are the user's
    float t = 0.0f;
    if (clip >= 0 && !reset) t = (g_app->bgfx_view_active && gv::has_model()) ? gv::anim_time() : r::anim_time();
    t = dur > 0.0f ? std::clamp(t, 0.0f, dur) : 0.0f;
    const int pos = dur > 0.0f ? static_cast<int>(std::lround(t / dur * kAnimSeekMax)) : 0;
    if (static_cast<int>(SendMessageW(g_app->hwnd_anim_seek, TBM_GETPOS, 0, 0)) != pos)
        SendMessageW(g_app->hwnd_anim_seek, TBM_SETPOS, TRUE, pos);
    wchar_t buf[64], cur[64] = L"";
    std::swprintf(buf, 64, L"%.2f / %.2f s", t, dur);
    GetWindowTextW(g_app->hwnd_anim_time, cur, 64);
    if (std::wcscmp(buf, cur) != 0) SetWindowTextW(g_app->hwnd_anim_time, buf);   // ~60 Hz: only on change
}

void carry_anim_to_bgfx() {
    namespace r = castlemist::render;
    namespace gv = castlemist::gw2bgfxview;
    if (!gv::has_model()) return;
    const int clip = r::current_animation();
    if (r::clip_run().on()) gv::play_clip_run(r::clip_run());
    else gv::set_animation(clip);   // -1 when this view could not decode that clip
    if (clip >= 0 && gv::current_animation() == clip) gv::set_anim_time(r::anim_time());
    gv::set_playing(r::is_playing());
    gv::set_playback_speed(r::playback_speed());
    shell::carry_parts_to_game_view();
    shell::carry_pose_to_game_view();
}

void carry_anim_from_bgfx() {
    namespace r = castlemist::render;
    namespace gv = castlemist::gw2bgfxview;
    if (!gv::has_model()) return;
    // Clips in a row may have gone on to the next one there.
    if (gv::clip_run().on()) r::play_clip_run(gv::clip_run());
    else if (gv::current_animation() >= 0 && r::clip_run().on()) r::set_animation(gv::current_animation());
    const int clip = r::current_animation();
    if (clip >= 0 && gv::current_animation() == clip) r::set_anim_time(gv::anim_time());
    r::set_playing(gv::is_playing());   // re-anchors the clock: hidden, it was not ticking
}

void home_main_view() {
    RECT rc{};
    if (g_app == nullptr || !GetClientRect(g_app->hwnd_model, &rc) || rc.right <= 0 || rc.bottom <= 0) rc = {0, 0, 4, 3};
    castlemist::render::home_view(static_cast<float>(rc.right) / static_cast<float>(rc.bottom));
}

void reset_model_view() {
    shell::end_portrait();
    // Reset whichever surface is actually on screen.
    if (g_app != nullptr && g_app->bgfx_view_active) {
        castlemist::gw2bgfxview::reset_view();
        InvalidateRect(g_app->hwnd_model_bgfx, nullptr, FALSE);
        return;
    }
    home_main_view();
    InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
}

// Refresh the transform-readout overlay with the current Loc/Rot/Scale values.
void update_gizmo_readout() {
    if (g_app == nullptr || g_app->hwnd_gizmo_readout == nullptr) return;
    float p[3], r[3], s[3];
    castlemist::render::get_object_transform(p, r, s);
    const wchar_t* mode = L"Move";
    switch (castlemist::render::gizmo_mode()) {
        case castlemist::render::GizmoMode::Rotate: mode = L"Rotate"; break;
        case castlemist::render::GizmoMode::Scale: mode = L"Scale"; break;
        case castlemist::render::GizmoMode::None: mode = L"View"; break;
        default: break;
    }
    wchar_t buf[256];
    swprintf(buf, 256,
             L"%ls\nLoc   X %.2f  Y %.2f  Z %.2f\nRot   X %.1f  Y %.1f  Z %.1f\nScale X %.2f  Y %.2f  Z %.2f",
             mode, p[0], p[1], p[2], r[0], r[1], r[2], s[0], s[1], s[2]);
    SetWindowTextW(g_app->hwnd_gizmo_readout, buf);
}

// Switch gizmo mode and keep the three push-buttons in a radio state.
void set_gizmo_mode_ui(castlemist::render::GizmoMode m) {
    castlemist::render::set_gizmo_mode(m);
    SendMessageW(g_app->hwnd_gizmo_move, BM_SETCHECK,
                 m == castlemist::render::GizmoMode::Translate ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_app->hwnd_gizmo_rotate, BM_SETCHECK,
                 m == castlemist::render::GizmoMode::Rotate ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_app->hwnd_gizmo_scale, BM_SETCHECK,
                 m == castlemist::render::GizmoMode::Scale ? BST_CHECKED : BST_UNCHECKED, 0);
    update_gizmo_readout();
    InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
}

// The LOD/texture controls target this submesh: combo item 0 = "All submeshes"
// (-1, the overall control); item k = submesh k-1.
int lod_target_submesh() {
    int c = static_cast<int>(SendMessageW(g_app->hwnd_submesh_combo, CB_GETCURSEL, 0, 0));
    return c <= 0 ? -1 : c - 1;
}

// Repopulate the LOD combo + reduced-tex checkbox to reflect the current submesh
// selection. "All" lists the model's levels (LOD 0.., then "Far stand-in"..; one
// shown at a time) with the shown one selected, and an unchecked box as a neutral
// start; one submesh lists its own index sets.
void refresh_lod_controls() {
    if (g_app == nullptr) return;
    int sub = lod_target_submesh();
    int nlod = (sub < 0) ? castlemist::render::lod_level_count() : castlemist::render::submesh_lod_count(sub);
    if (nlod < 1) nlod = 1;
    SendMessageW(g_app->hwnd_lod_combo, CB_RESETCONTENT, 0, 0);
    for (int i = 0; i < nlod; ++i) {
        wchar_t b[48];
        if (sub < 0 && i < castlemist::render::lod_level_count())
            MultiByteToWideChar(CP_UTF8, 0, castlemist::render::lod_level_label(i), -1, b, 48);
        else
            swprintf(b, 48, L"LOD %d", i);
        SendMessageW(g_app->hwnd_lod_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(b));
    }
    int curLod = (sub < 0) ? castlemist::render::lod_level() : castlemist::render::submesh_lod(sub);
    SendMessageW(g_app->hwnd_lod_combo, CB_SETCURSEL, std::min(curLod, nlod - 1), 0);
    bool reduced = (sub >= 0) && castlemist::render::submesh_tex_reduced(sub);
    SendMessageW(g_app->hwnd_tex_reduced, BM_SETCHECK, reduced ? BST_CHECKED : BST_UNCHECKED, 0);
    update_lod_control_state();
}

std::vector<LodRowLevel> lod_row_levels() {
    std::vector<LodRowLevel> out;
    for (int i = 0; i < castlemist::render::lod_level_count(); ++i) {
        LodRowLevel l;
        l.label = castlemist::core::utf8_label(castlemist::render::lod_level_label(i), 40, L"level");
        l.triangles = castlemist::render::lod_level_triangles(i);
        l.sameAsPrevious = castlemist::render::lod_level_same_as_previous(i);
        out.push_back(std::move(l));
    }
    return out;
}

void add_tooltip(HWND control, const wchar_t* text) {
    if (g_app == nullptr || g_app->hwnd_tooltip == nullptr || control == nullptr) return;
    TOOLINFOW ti{};
    ti.cbSize = TTTOOLINFOW_V2_SIZE;   // accepted by comctl32 5 and 6 alike
    ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    ti.hwnd = GetParent(control);
    ti.uId = reinterpret_cast<UINT_PTR>(control);
    ti.lpszText = const_cast<wchar_t*>(text);
    SendMessageW(g_app->hwnd_tooltip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
}

void set_tooltip_text(HWND control, const wchar_t* text) {
    if (g_app == nullptr || g_app->hwnd_tooltip == nullptr || control == nullptr) return;
    TOOLINFOW ti{};
    ti.cbSize = TTTOOLINFOW_V2_SIZE;
    ti.hwnd = GetParent(control);
    ti.uId = reinterpret_cast<UINT_PTR>(control);
    ti.lpszText = const_cast<wchar_t*>(text);
    SendMessageW(g_app->hwnd_tooltip, TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&ti));
}

namespace {
// The Submesh combo's tooltip per item (item 0 = "All submeshes"), made once per model
// load by populate_lod_controls.
std::vector<std::wstring> g_submesh_tips;
} // namespace

void update_submesh_tooltip() {
    if (g_app == nullptr || g_app->hwnd_submesh_combo == nullptr) return;
    const LRESULT c = SendMessageW(g_app->hwnd_submesh_combo, CB_GETCURSEL, 0, 0);
    const size_t i = c > 0 ? static_cast<size_t>(c) : 0;
    const std::wstring text = i < g_submesh_tips.size() ? g_submesh_tips[i] : submesh_combo_hint();
    set_tooltip_text(g_app->hwnd_submesh_combo, text.c_str());
}

void update_lod_control_state() {
    if (g_app == nullptr) return;
    const bool rowUseful = castlemist::render::lod_level_count() >= 2 && !castlemist::render::lod_levels_identical();
    const LodControlState st =
        lod_control_state(g_app->bgfx_view_active, castlemist::render::lod_side_by_side(), rowUseful);
    if (g_app->hwnd_lod_combo) EnableWindow(g_app->hwnd_lod_combo, st.combo ? TRUE : FALSE);
    if (g_app->hwnd_lod_side) EnableWindow(g_app->hwnd_lod_side, st.sideBySide ? TRUE : FALSE);
    // The colour-by view is the reconstruction renderer's; Game 1:1 draws with its own.
    if (g_app->hwnd_color_by) EnableWindow(g_app->hwnd_color_by, g_app->bgfx_view_active ? FALSE : TRUE);
    update_cutoff_state();
    update_light_state();
}

void apply_rig_turn() {
    const float turn = static_cast<float>(SendMessageW(g_app->hwnd_rig_turn, TBM_GETPOS, 0, 0) - 180);
    const float height = static_cast<float>(SendMessageW(g_app->hwnd_rig_height, TBM_GETPOS, 0, 0) - 90);
    castlemist::render::set_rig_turn(turn, height);
    castlemist::gw2bgfxview::set_rig_turn(turn, height);
    update_light_state();
    InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
    if (g_app->hwnd_model_bgfx) InvalidateRect(g_app->hwnd_model_bgfx, nullptr, FALSE);
}

void update_light_state() {
    namespace r = castlemist::render;
    if (g_app == nullptr || g_app->hwnd_rig_turn == nullptr) return;
    // Game 1:1 has the game's rig and nothing else; the other views have all of these but its turn.
    const bool game = g_app->bgfx_view_active;
    const bool shader = !game && g_app->model_mode == r::RenderMode::GameShader;
    for (HWND h : {g_app->hwnd_light_toggle, g_app->hwnd_light_slider, g_app->hwnd_light_gw2rig, g_app->hwnd_light_follow})
        EnableWindow(h, game ? FALSE : TRUE);
    EnableWindow(g_app->hwnd_light_angle, !game && r::light_follow() ? TRUE : FALSE);
    const bool rig = game || (shader && r::preview_rig() && !r::light_follow());
    EnableWindow(g_app->hwnd_rig_turn, rig ? TRUE : FALSE);
    EnableWindow(g_app->hwnd_rig_height, rig ? TRUE : FALSE);
    const bool turned = SendMessageW(g_app->hwnd_rig_turn, TBM_GETPOS, 0, 0) != 180 ||
                        SendMessageW(g_app->hwnd_rig_height, TBM_GETPOS, 0, 0) != 90;
    EnableWindow(g_app->hwnd_rig_reset, rig && turned ? TRUE : FALSE);
}

void update_cutoff_state() {
    namespace r = castlemist::render;
    if (g_app == nullptr || g_app->hwnd_alpha_cutoff == nullptr) return;
    const bool shader = !g_app->bgfx_view_active && g_app->model_mode == r::RenderMode::GameShader;
    const bool on = shader && r::alpha_cutoff_state() == r::CutoffState::Ok;
    const bool own = r::alpha_cutoff() < 0.0f;
    EnableWindow(g_app->hwnd_alpha_cutoff, on ? TRUE : FALSE);
    EnableWindow(g_app->hwnd_alpha_cutoff_reset, on && !own ? TRUE : FALSE);
    SendMessageW(g_app->hwnd_alpha_cutoff, TBM_SETPOS, TRUE,
                 std::lround((own ? r::alpha_cutoff_own() : r::alpha_cutoff()) * 100.0f));
}

void update_game_view_state() {
    if (g_app == nullptr || g_app->hwnd_mode_gw2bgfx == nullptr) return;
    const bool content = g_app->has_loaded_entry && g_app->current_entry().kind == PreviewKind::Content;
    const ModelPreview* model = nullptr;
    if (g_app->has_loaded_entry && g_app->current_entry().kind == PreviewKind::Model) model = g_app->current_entry().model.get();
    else if (content && g_app->content_sub_loaded && g_app->content_sub.kind == PreviewKind::Model) model = g_app->content_sub.model.get();
    const bool in_archive = content || g_app->anim_host_base != 0 ||
                            g_app->current_mft_index < g_app->data_gw2.mft_data_list.size();
    g_app->game_view_note = model ? game_view_reason(!model->meshes.empty(), in_archive, g_app->game_view_error) : L"";
    const bool ok = g_app->game_view_note.empty();
    EnableWindow(g_app->hwnd_mode_gw2bgfx, ok ? TRUE : FALSE);
    if (!ok && g_app->bgfx_view_active) set_model_mode(g_app->model_mode);
}

// Rebuild the submesh selector for a freshly loaded model.
void populate_lod_controls() {
    if (g_app == nullptr) return;
    SendMessageW(g_app->hwnd_submesh_combo, CB_RESETCONTENT, 0, 0);
    SendMessageW(g_app->hwnd_submesh_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"All submeshes"));
    g_submesh_tips.assign(1, submesh_combo_hint());
    // Each submesh by its label, decoded here once (the combo keeps the text), then the
    // renderer's own label; the list drops wide enough for the longest item.
    HDC dc = GetDC(g_app->hwnd_submesh_combo);
    HGDIOBJ old_font = dc ? SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(g_app->hwnd_submesh_combo,
                                                                                   WM_GETFONT, 0, 0)))
                          : nullptr;
    LONG widest = 0;
    int n = castlemist::render::submesh_count();
    for (int i = 0; i < n; ++i) {
        const SubmeshName name = submesh_name(castlemist::render::submesh_mesh_name(i));
        const char* base = castlemist::render::submesh_label(i);
        const std::wstring item = submesh_combo_item(name, base);
        SendMessageW(g_app->hwnd_submesh_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item.c_str()));
        g_submesh_tips.push_back(submesh_tooltip(name, base));
        SIZE sz{};
        if (dc && GetTextExtentPoint32W(dc, item.c_str(), static_cast<int>(item.size()), &sz))
            widest = std::max(widest, sz.cx);
    }
    if (dc) {
        if (old_font) SelectObject(dc, old_font);
        ReleaseDC(g_app->hwnd_submesh_combo, dc);
    }
    // Never narrower than the combo (CB_SETDROPPEDWIDTH takes the larger of the two).
    const int margin = GetSystemMetrics(SM_CXVSCROLL) + 12;
    SendMessageW(g_app->hwnd_submesh_combo, CB_SETDROPPEDWIDTH, static_cast<WPARAM>(std::min<LONG>(widest + margin, 640)), 0);
    SendMessageW(g_app->hwnd_submesh_combo, CB_SETCURSEL, 0, 0);
    update_submesh_tooltip();
    // render::set_model turned side by side off for the new model; the button follows.
    if (g_app->hwnd_lod_side)
        SendMessageW(g_app->hwnd_lod_side, BM_SETCHECK,
                     castlemist::render::lod_side_by_side() ? BST_CHECKED : BST_UNCHECKED, 0);
    // A model whose levels all draw the same triangles gets "Side by side" greyed out
    // (update_lod_control_state); the status bar says why.
    if (castlemist::render::lod_levels_identical() && g_app->hwnd_status_label)
        SetWindowTextW(g_app->hwnd_status_label, lod_row_status(lod_row_levels()).c_str());
    refresh_lod_controls();
    uv_map_notify_changed();
}

// Index of the audio sound currently selected (0 for single-clip entries).
// The entry whose audio is active: the clicked content sub-asset in cntc browser mode,
// otherwise the main selected entry.

} // namespace castlemist::ui
