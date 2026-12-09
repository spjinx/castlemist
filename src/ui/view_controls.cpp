/// @file
/// @brief Toolbar commands: zoom, fit, render mode, gizmo mode, LOD selectors.

#include "detail/app_state.h"

#include "castlemist/core/text.h"
#include "castlemist/render/gw2bgfx_view.h"

#include <algorithm>
#include <cwchar>

namespace castlemist::ui {

void set_export_enabled(bool enabled) {
    if (g_file_menu == nullptr) {
        return;
    }
    UINT flags = enabled ? MF_ENABLED : (MF_GRAYED | MF_DISABLED);
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_COMPRESSED, flags);
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_DECOMPRESSED, flags);

    bool modelReady = enabled && g_app != nullptr &&
                      g_app->current_entry.kind == PreviewKind::Model && g_app->current_entry.model;
    bool mapReady = enabled && g_app != nullptr &&
                    g_app->current_entry.kind == PreviewKind::Map && !g_app->current_entry.decompressed.empty();
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_GLTF_MODEL, modelReady ? MF_ENABLED : (MF_GRAYED | MF_DISABLED));
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_GLTF_MODEL_ATLAS,
                   modelReady ? MF_ENABLED : (MF_GRAYED | MF_DISABLED));
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_VRCHAT_MODEL, modelReady ? MF_ENABLED : (MF_GRAYED | MF_DISABLED));
    // Greyed while an Export World (Map) runs: one export at a time.
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_WORLD_MAP,
                   mapReady && !world_export_running() ? MF_ENABLED : (MF_GRAYED | MF_DISABLED));
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_SKYBOX_MAP, mapReady ? MF_ENABLED : (MF_GRAYED | MF_DISABLED));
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
        relayout();
    }
    castlemist::render::set_mode(mode);
    sync_anim_timer();   // Shader mode may show a scrolling material
    InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
}

void sync_anim_timer() {
    if (g_app == nullptr || g_app->hwnd_main == nullptr) return;
    namespace r = castlemist::render;
    const bool moving = r::is_playing() || r::cloth_enabled() || (r::has_effects() && r::show_effects()) ||
                        r::has_scrolling_materials();
    if (moving) SetTimer(g_app->hwnd_main, TIMER_ANIM, 16, nullptr);   // ~60 fps
    else KillTimer(g_app->hwnd_main, TIMER_ANIM);
}

void reset_model_view() {
    // Reset whichever surface is actually on screen.
    if (g_app != nullptr && g_app->bgfx_view_active) {
        castlemist::gw2bgfxview::reset_view();
        InvalidateRect(g_app->hwnd_model_bgfx, nullptr, FALSE);
        return;
    }
    castlemist::render::reset_view();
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

void update_lod_control_state() {
    if (g_app == nullptr) return;
    const bool rowUseful = castlemist::render::lod_level_count() >= 2 && !castlemist::render::lod_levels_identical();
    const LodControlState st =
        lod_control_state(g_app->bgfx_view_active, castlemist::render::lod_side_by_side(), rowUseful);
    if (g_app->hwnd_lod_combo) EnableWindow(g_app->hwnd_lod_combo, st.combo ? TRUE : FALSE);
    if (g_app->hwnd_lod_side) EnableWindow(g_app->hwnd_lod_side, st.sideBySide ? TRUE : FALSE);
}

// Rebuild the submesh selector for a freshly loaded model.
void populate_lod_controls() {
    if (g_app == nullptr) return;
    SendMessageW(g_app->hwnd_submesh_combo, CB_RESETCONTENT, 0, 0);
    SendMessageW(g_app->hwnd_submesh_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"All submeshes"));
    int n = castlemist::render::submesh_count();
    for (int i = 0; i < n; ++i) {
        wchar_t w[160];
        MultiByteToWideChar(CP_UTF8, 0, castlemist::render::submesh_label(i), -1, w, 160);
        SendMessageW(g_app->hwnd_submesh_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(w));
    }
    SendMessageW(g_app->hwnd_submesh_combo, CB_SETCURSEL, 0, 0);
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
