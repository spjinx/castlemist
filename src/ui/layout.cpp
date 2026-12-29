/// @file
/// @brief Positioning every child window for the current client size.

#include "detail/app_state.h"

#include "castlemist/core/text.h"
#include "castlemist/ui/shell_controls.h"
#include "castlemist/ui/shell_model_collision.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/model_view.h"

#include <algorithm>
#include <cwchar>

namespace castlemist::ui {

namespace {

/// Whether @p h is a combo box: its MoveWindow height is the open list's, not the
/// window's, so only its position and width can be compared.
bool is_combo(HWND h) {
    wchar_t cls[16];
    return GetClassNameW(h, cls, 16) > 0 && _wcsicmp(cls, WC_COMBOBOXW) == 0;
}

/// MoveWindow for layout_children, skipped for a window already there.
void place(HWND h, int x, int y, int w, int height, BOOL repaint) {
    move_child_if_changed(h, x, y, w, height, repaint);
}

constexpr UINT_PTR kRelayoutTimer = 0x524C;  // 'RL'
bool g_relayout_pending = false;

void CALLBACK relayout_tick(HWND hwnd, UINT, UINT_PTR id, DWORD) {
    KillTimer(hwnd, id);
    g_relayout_pending = false;
    relayout();
}

} // namespace

bool move_child_if_changed(HWND h, int x, int y, int w, int height, BOOL repaint) {
    if (h == nullptr) return false;
    RECT r;
    if (GetWindowRect(h, &r)) {
        MapWindowPoints(HWND_DESKTOP, GetParent(h), reinterpret_cast<POINT*>(&r), 2);
        if (r.left == x && r.top == y && r.right - r.left == w && (r.bottom - r.top == height || is_combo(h)))
            return false;
    }
    MoveWindow(h, x, y, w, height, repaint);
    return true;
}

void layout_children(int client_w, int client_h) {
    if (g_app == nullptr) {
        return;
    }

    // Embedded in the browser shell (shell_bridge.h), the window is the shell's preview
    // pane: the shell draws the list, the search, the filters, the tabs and the status
    // bar, so those get no room here (the controls stay, zero-sized, for the code that
    // reads and writes them). Only the preview and info columns are laid out.
    const bool embedded = g_app->embedded;
    // Bare (the shell draws every viewer control and the info inspector,
    // shell_controls.h): no viewer toolbars and no info column; the surface fills the
    // window. The classic controls stay, zero-sized, and keep their show/hide logic,
    // which tells the shell which of them apply.
    const bool bare = embedded && g_app->bare;

    // Reserve the bottom status strip (loading label + progress bar) out of
    // the height every other pane gets to use.
    const int usable_h = embedded ? client_h : std::max(0, client_h - kStatusBarHeight);

    int list_w = embedded ? 0
                          : std::clamp(static_cast<int>(client_w * g_app->list_width_ratio), kMinPaneSize,
                                       std::max(kMinPaneSize, client_w - 2 * kMinPaneSize - 2 * kSplitterThickness));
    int info_w = bare ? 0
                      : std::clamp(static_cast<int>(client_w * g_app->info_width_ratio), kMinPaneSize,
                                   std::max(kMinPaneSize, client_w - list_w - kMinPaneSize - 2 * kSplitterThickness));
    const int list_split = embedded ? 0 : kSplitterThickness;
    const int info_split = bare ? 0 : kSplitterThickness;
    int middle_w = bare ? client_w : std::max(kMinPaneSize, client_w - list_w - info_w - list_split - info_split);

    // Left column: search bar + list.
    if (embedded) {
        for (HWND h : {g_app->hwnd_search_edit, g_app->hwnd_search_fileid_check, g_app->hwnd_search_button,
                       g_app->hwnd_clear_button, g_app->hwnd_filter_type, g_app->hwnd_filter_container,
                       g_app->hwnd_filter_content, g_app->hwnd_filter_era, g_app->hwnd_filter_seen, g_app->hwnd_list,
                       g_app->hwnd_split_list_middle})
            place(h, 0, 0, 0, 0, FALSE);
    } else {
    place(g_app->hwnd_search_edit, 6, 6, std::max(0, list_w - 12), 22, TRUE);
    place(g_app->hwnd_search_fileid_check, 6, 32, std::max(0, list_w - 12 - 130), 22, TRUE);
    place(g_app->hwnd_search_button, std::max(6, list_w - 122), 32, 55, 22, TRUE);
    place(g_app->hwnd_clear_button, std::max(6, list_w - 63), 32, 55, 22, TRUE);
    // Filter combos (index mode): Type | Container share a row; Content gets its
    // own below, because its entries are sentences rather than fourccs.
    {
        int cw = std::max(40, (list_w - 12 - 6) / 2);
        place(g_app->hwnd_filter_type, 6, 60, cw, 200, TRUE);
        place(g_app->hwnd_filter_container, 6 + cw + 6, 60, cw, 200, TRUE);
        place(g_app->hwnd_filter_content, 6, 86, std::max(40, list_w - 12), 260, TRUE);
        // Release dating: Era | Seen share the fourth row, like Type | Container.
        place(g_app->hwnd_filter_era, 6, 112, cw, 260, TRUE);
        place(g_app->hwnd_filter_seen, 6 + cw + 6, 112, cw, 200, TRUE);
        // Their open lists may be wider than the closed combos: era names and the Seen
        // choices stay whole at the narrowest list width.
        for (HWND combo : {g_app->hwnd_filter_era, g_app->hwnd_filter_seen})
            if (combo) SendMessageW(combo, CB_SETDROPPEDWIDTH, static_cast<WPARAM>(std::max(cw, 240)), 0);
    }
    place(g_app->hwnd_list, 0, kSearchBarHeight, list_w, std::max(0, usable_h - kSearchBarHeight), TRUE);
    }

    int x = list_w;
    if (!embedded) place(g_app->hwnd_split_list_middle, x, 0, kSplitterThickness, usable_h, TRUE);
    x += list_split;

    const int middle_x = x;
    // Embedded, the shell's own tab strip drives the tab control (shell::set_preview_tab).
    place(g_app->hwnd_tab, middle_x, 0, embedded ? 0 : middle_w, embedded ? 0 : kTabHeight, TRUE);

    const int content_y = embedded ? 0 : kTabHeight;
    const int content_h = std::max(0, usable_h - content_y);
    int sel = TabCtrl_GetCurSel(g_app->hwnd_tab);
    MiddleTab tab = (sel == 0)   ? MiddleTab::Compressed
                     : (sel == 1) ? MiddleTab::Decompressed
                     : (sel == 2) ? MiddleTab::Structure
                                  : MiddleTab::Preview;

    ShowWindow(g_app->hwnd_hex_before, tab == MiddleTab::Compressed ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_hex_after, tab == MiddleTab::Decompressed ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_struct_tree, tab == MiddleTab::Structure ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_struct_container_label, tab == MiddleTab::Structure ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_struct_container_combo, tab == MiddleTab::Structure ? SW_SHOW : SW_HIDE);
    // Lazy struct-tree parse: this is the single choke point that already knows
    // whether the Structure tab just became the active one (covers both the
    // TCN_SELCHANGE click and a resize that leaves it selected), so it's the
    // right place to trigger the deferred template load + binary walk. A no-op
    // when the tree isn't stale or Structure isn't showing.
    populate_struct_tree_if_visible();

    // The single Preview tab hosts one of three surfaces depending on the
    // selected entry's detected type: image (gw2gfx), model (gw2m3d), or a
    // read-only text control (text/strs, and the fallback for anything else).
    bool show_preview = tab == MiddleTab::Preview;
    PreviewKind pk = g_app->has_loaded_entry ? g_app->current_entry().kind : PreviewKind::None;
    // cntc content browser: types list | entries list; the right pane shows the
    // clicked entry's asset, so its type ("ek") drives which surface is shown.
    bool content_mode = show_preview && pk == PreviewKind::Content;
    PreviewKind ek = content_mode ? (g_app->content_sub_loaded ? g_app->content_sub.kind : PreviewKind::None) : pk;
    const ExtractedEntry& se = content_mode ? g_app->content_sub : g_app->current_entry();
    // A Bink cinematic streams into the very same gw2gfx surface as a still
    // image (its frames are just a texture that changes 30 times a second), so
    // "show_image" covers the D3D pane for both; only the toolbar differs.
    // ...but only once the stream is actually open; if the Bink runtime is
    // missing or refused the file we fall through to the text surface, which
    // carries the header details plus the reason.
    bool show_video =
        show_preview && (ek == PreviewKind::Video || ek == PreviewKind::Cinematic) && castlemist::vid::is_open();
    bool show_image = show_preview && (ek == PreviewKind::Image || show_video);
    // The scene controls follow a live set_scene scene (the headless GW2_SCENE
    // shot). A map entry previews as text (its world_summary); Tools > Map
    // Window... is where a map is viewed.
    bool show_map = show_preview && !content_mode && ek != PreviewKind::Map && castlemist::render::scene_active();
    bool show_model = show_preview && ((ek == PreviewKind::Model && se.model != nullptr) || show_map);
    bool show_audio = show_preview && ek == PreviewKind::Audio;
    // strs gets its own table surface instead of the plain-text control.
    bool show_strs = show_preview && ek == PreviewKind::Strs;
    // A STAR star field gets the star map (star_view.cpp); one that did not read
    // shows its error on the text surface. (A STAR asset inside the cntc browser
    // previews as text: the star view follows the selected entry only.)
    bool show_stars = show_preview && !content_mode && ek == PreviewKind::StarField && se.star_field.field.ok() &&
                      g_app->hwnd_star_view != nullptr;
    bool show_text = show_preview && !show_image && !show_model && !show_audio && !show_strs && !show_stars;
    // cntc browser tables: Types | Entries (side by side, top) + Assets (below).
    // All three are always visible in content mode -- the asset table is a real
    // pane in the left column now, not a dropdown floating over the preview toolbar.
    ShowWindow(g_app->hwnd_content_list, content_mode ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_content_child, content_mode ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_content_asset_list, content_mode ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_split_content, content_mode ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_split_content_h, content_mode ? SW_SHOW : SW_HIDE);

    ShowWindow(g_app->hwnd_preview, show_image ? SW_SHOW : SW_HIDE);
    // Exactly one 3D surface is up at a time: the "Game 1:1" bgfx view takes
    // the pane when it is toggled on, otherwise the Direct3D 11 renderer keeps
    // it. Neither is destroyed, so switching back restores the other view's
    // camera and model untouched.
    const bool use_bgfx = show_model && g_app->bgfx_view_active && g_app->hwnd_model_bgfx != nullptr;
    ShowWindow(g_app->hwnd_model, (show_model && !use_bgfx) ? SW_SHOW : SW_HIDE);
    if (g_app->hwnd_model_bgfx != nullptr)
        ShowWindow(g_app->hwnd_model_bgfx, use_bgfx ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_text_preview, show_text ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_strs_list, show_strs ? SW_SHOW : SW_HIDE);
    if (g_app->hwnd_star_view != nullptr) ShowWindow(g_app->hwnd_star_view, show_stars ? SW_SHOW : SW_HIDE);
    bool show_still = show_image && !show_video;
    ShowWindow(g_app->hwnd_zoom_in, show_still ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_zoom_out, show_still ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_rotate, show_still ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_fit, show_still ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_alpha, show_still ? SW_SHOW : SW_HIDE);
    for (HWND h : g_app->hwnd_channel) ShowWindow(h, show_still ? SW_SHOW : SW_HIDE);
    const bool show_pimg_full = show_still && se.is_pimg_atlas;
    ShowWindow(g_app->hwnd_pimg_full, show_pimg_full ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_video_play, show_video ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_video_stop, show_video ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_video_loop, show_video ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_video_mute, (show_video && castlemist::vid::has_audio()) ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_video_volume, (show_video && castlemist::vid::has_audio()) ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_video_seek, show_video ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_video_time, show_video ? SW_SHOW : SW_HIDE);
    // Track selector only earns its space when the movie really has >1 track.
    bool video_multi_track = show_video && castlemist::vid::track_count() > 1;
    ShowWindow(g_app->hwnd_video_track, video_multi_track ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_video_subs, show_video ? SW_SHOW : SW_HIDE);
    bool video_multi_clip = show_video && g_app->current_entry().cinp_video_ids.size() > 1;
    ShowWindow(g_app->hwnd_video_clip, video_multi_clip ? SW_SHOW : SW_HIDE);
    if (!show_video) ShowWindow(g_app->hwnd_video_subtitle, SW_HIDE);
    ShowWindow(g_app->hwnd_mode_full, show_model ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_mode_plain, show_model ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_mode_wire, show_model ? SW_SHOW : SW_HIDE);
    // "Shader" (real DXBC) mode: shown for any 3D model surface.
    ShowWindow(g_app->hwnd_mode_shader, show_model ? SW_SHOW : SW_HIDE);
    if (g_app->hwnd_mode_gw2bgfx != nullptr)
        ShowWindow(g_app->hwnd_mode_gw2bgfx, show_model ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_model_reset, show_model ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_skel_toggle, (show_model && !show_map) ? SW_SHOW : SW_HIDE);
    // Any clip at all, rig or not: a rig-less model's clips can still move its materials
    // (564426's tentacles, clip_material_anim.h).
    bool show_anim = show_model && !show_map && castlemist::render::animation_count() > 0;
    ShowWindow(g_app->hwnd_anim_combo, show_anim ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_anim_play, show_anim ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_anim_seek, show_anim ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_anim_time, show_anim ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_tex_fullres, (show_model && !show_map) ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_armor_dyes, (show_model && !show_map && g_app->armor_pristine) ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_materials, (show_model && !show_map) ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_light_toggle, (show_model && !show_map) ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_effects_toggle, (show_model && !show_map) ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_cloth_toggle, (show_model && !show_map && castlemist::render::has_cloth()) ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_light_label, (show_model && !show_map) ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_light_slider, (show_model && !show_map) ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_light_follow, (show_model && !show_map) ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_light_angle, (show_model && !show_map) ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_light_gw2rig, (show_model && !show_map) ? SW_SHOW : SW_HIDE);
    for (HWND h : {g_app->hwnd_rig_turn, g_app->hwnd_rig_height, g_app->hwnd_rig_reset})
        ShowWindow(h, (show_model && !show_map) ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_submesh_combo, (show_model && !show_map) ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_lod_combo, (show_model && !show_map) ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_tex_reduced, (show_model && !show_map) ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_lod_side, (show_model && !show_map) ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_color_by, (show_model && !show_map) ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_alpha_cutoff, (show_model && !show_map) ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_alpha_cutoff_reset, (show_model && !show_map) ? SW_SHOW : SW_HIDE);
    update_lod_control_state();   // off on the Game 1:1 surface; the combo off side by side
    ShowWindow(g_app->hwnd_uv_map_btn, (show_model && !show_map) ? SW_SHOW : SW_HIDE);
    bool gizmo_ui = show_model && !show_map;
    ShowWindow(g_app->hwnd_gizmo_move, gizmo_ui ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_gizmo_rotate, gizmo_ui ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_gizmo_scale, gizmo_ui ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_gizmo_grid, gizmo_ui ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_gizmo_reset, gizmo_ui ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_gizmo_readout, gizmo_ui ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_tex_panel,
               (gizmo_ui && castlemist::texpanel::row_count(g_app->hwnd_tex_info) > 0) ? SW_SHOW : SW_HIDE);
    // The audio row: Play here; the rest where the audio pane is placed below, which knows
    // how much of the row fits (review R46b L3).
    ShowWindow(g_app->hwnd_audio_play, show_audio ? SW_SHOW : SW_HIDE);
    if (!show_audio) {
        ShowWindow(g_app->hwnd_audio_stop, SW_HIDE);
        ShowWindow(g_app->hwnd_audio_combo, SW_HIDE);
        ShowWindow(g_app->hwnd_audio_seek, SW_HIDE);
        ShowWindow(g_app->hwnd_audio_time, SW_HIDE);
    }
    ShowWindow(g_app->hwnd_layer_prop, show_map ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_layer_zone, show_map ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_layer_coll, show_map ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_layer_terrain, show_map ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_layer_water, show_map ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_layer_navmesh, show_map ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_show_map, show_map ? SW_SHOW : SW_HIDE);
    // The inset preview of the prop picked in the scene.
    ShowWindow(g_app->hwnd_map_preview, show_map ? SW_SHOW : SW_HIDE);

    if (tab == MiddleTab::Compressed) {
        place(g_app->hwnd_hex_before, middle_x, content_y, middle_w, content_h, TRUE);
    } else if (tab == MiddleTab::Decompressed) {
        place(g_app->hwnd_hex_after, middle_x, content_y, middle_w, content_h, TRUE);
    } else if (tab == MiddleTab::Structure) {
        // A thin toolbar row above the tree: "Chunk:" combo lists every chunk
        // actually present in the current entry's own parsed packfile (id +
        // name) and jumps the tree to whichever one is picked (see preview.cpp's
        // populate_struct_container_combo / on_struct_container_changed).
        constexpr int kComboRowH = 26;
        constexpr int kLabelW = 64;
        place(g_app->hwnd_struct_container_label, middle_x + 6, content_y + 5, kLabelW, 18, TRUE);
        place(g_app->hwnd_struct_container_combo, middle_x + 6 + kLabelW + 4, content_y + 2,
                   std::max(80, middle_w - kLabelW - 16), 260, TRUE);
        place(g_app->hwnd_struct_tree, middle_x, content_y + kComboRowH, middle_w,
                   std::max(0, content_h - kComboRowH), TRUE);
    } else {
        constexpr int kButtonW = kToolbarButtonW;
        constexpr int kButtonH = 22;
        constexpr int kGap = kToolbarGap;
        // In cntc content-browser mode the left portion is a 3-table browser:
        //   Types | Entries   (side by side, top band)
        //   Assets            (full-width table, stacked below them)
        // The preview surface takes whatever is left to the right. The asset table
        // living here (rather than a dropdown over the toolbar) is what keeps the
        // per-surface buttons from ever being covered, at any window size.
        // Content-browser block is now resizable: content_browser_w (total width,
        // dragged by the vertical splitter) and content_assets_ratio (Assets height
        // fraction, dragged by the horizontal splitter). Types/Entries share the
        // block width ~43/57. All clamped so both the block and the preview keep a
        // usable minimum at any window size.
        int clist_col_w = 0;
        if (content_mode) {
            clist_col_w = std::clamp(g_app->content_browser_w, 240, std::max(240, middle_w - 260));
            int master_w = std::max(80, static_cast<int>((clist_col_w - kGap) * 0.43));
            int child_w = std::max(80, clist_col_w - kGap - master_w);
            int avail = std::max(0, content_h - kGap - kSplitterThickness);
            int assets_h = std::clamp(static_cast<int>(avail * g_app->content_assets_ratio),
                                      std::min(avail, 60), std::min(avail, std::max(60, avail - 60)));
            int top_h = std::max(0, avail - assets_h);
            place(g_app->hwnd_content_list, middle_x, content_y, master_w, top_h, TRUE);
            place(g_app->hwnd_content_child, middle_x + master_w + kGap, content_y, child_w, top_h, TRUE);
            // Horizontal splitter between the top tables and the assets table.
            place(g_app->hwnd_split_content_h, middle_x, content_y + top_h, clist_col_w, kSplitterThickness, TRUE);
            place(g_app->hwnd_content_asset_list, middle_x,
                       content_y + top_h + kSplitterThickness, clist_col_w, assets_h, TRUE);
            // Vertical splitter between the browser block and the preview surface.
            place(g_app->hwnd_split_content, middle_x + clist_col_w, content_y, kSplitterThickness, content_h, TRUE);
        }
        if (bare)
            for (const castlemist::ui::shell::ClassicControl& k : castlemist::ui::shell::classic_controls())
                if (HWND h = k.get(*g_app)) place(h, 0, 0, 0, 0, FALSE);
        int clist_w = content_mode ? (clist_col_w + kSplitterThickness) : 0;
        int pane_x = middle_x + (content_mode ? clist_w + kGap : 0);
        int pane_w = middle_w - (content_mode ? clist_w + kGap : 0);
        auto place_button = [&](HWND h, int slot) {
            place(h, pane_x + kGap + (kButtonW + kGap) * slot, content_y + 3, kButtonW, kButtonH, TRUE);
        };
        int surface_y = content_y + kToolbarHeight;
        int surface_h = std::max(0, content_h - kToolbarHeight);
        if (show_image) {
            int image_toolbar_h = kToolbarHeight;
            if (bare) {
                image_toolbar_h = 0;
            } else if (show_video) {
                // Transport row: Play/Pause  Stop  Loop  Mute | volume | seek | m:ss
                place_button(g_app->hwnd_video_play, 0);
                place_button(g_app->hwnd_video_stop, 1);
                int vx = pane_x + kGap + (kButtonW + kGap) * 2;
                place(g_app->hwnd_video_loop, vx, content_y + 3, 52, kButtonH, TRUE);
                vx += 52 + kGap;
                if (castlemist::vid::has_audio()) {
                    place(g_app->hwnd_video_mute, vx, content_y + 3, 52, kButtonH, TRUE);
                    vx += 52 + kGap;
                    place(g_app->hwnd_video_volume, vx, content_y + 3, 80, kButtonH, TRUE);
                    vx += 80 + kGap;
                    if (castlemist::vid::track_count() > 1) {
                        place(g_app->hwnd_video_track, vx, content_y + 3, 190, 300, TRUE);
                        vx += 190 + kGap;
                    }
                }
                place(g_app->hwnd_video_subs, vx, content_y + 3, 52, kButtonH, TRUE);
                vx += 52 + kGap;
                if (g_app->current_entry().cinp_video_ids.size() > 1) {
                    place(g_app->hwnd_video_clip, vx, content_y + 3, 150, 300, TRUE);
                    vx += 150 + kGap;
                }
                const int vtime_w = 150; // "m:ss / m:ss  (1234/5678)"
                int vseek_w = std::max(80, (pane_x + pane_w - kGap) - vx - vtime_w - kGap);
                place(g_app->hwnd_video_seek, vx, content_y + 3, vseek_w, kButtonH, TRUE);
                place(g_app->hwnd_video_time, vx + vseek_w + kGap, content_y + 3, vtime_w, kButtonH, TRUE);
            } else {
                // Groups that do not fit the pane wrap to further rows (image_toolbar_layout).
                const ImageToolbarLayout tl = image_toolbar_layout(pane_w, show_pimg_full);
                auto row_y = [&](const ToolbarPlace& at) { return content_y + 3 + at.row * kToolbarHeight; };
                const HWND buttons[5] = {g_app->hwnd_zoom_in, g_app->hwnd_zoom_out, g_app->hwnd_rotate,
                                         g_app->hwnd_fit, g_app->hwnd_alpha};
                for (int b = 0; b < 5; ++b)
                    place(buttons[b], pane_x + tl.buttons[b].x, row_y(tl.buttons[b]), kButtonW, kButtonH, TRUE);
                int cx = pane_x + tl.channels.x;
                for (int c = 0; c < 5; ++c) {
                    const int w = c == 0 ? kChannelButtonW + 8 : kChannelButtonW;
                    place(g_app->hwnd_channel[c], cx, row_y(tl.channels), w, kButtonH, TRUE);
                    cx += w;
                }
                if (show_pimg_full)
                    place(g_app->hwnd_pimg_full, pane_x + tl.full_atlas.x, row_y(tl.full_atlas),
                          kFullAtlasButtonW, kButtonH, TRUE);
                image_toolbar_h = tl.rows * kToolbarHeight;
            }
            surface_y = content_y + image_toolbar_h;
            surface_h = std::max(0, content_h - image_toolbar_h);
            place(g_app->hwnd_preview, pane_x, surface_y, pane_w, surface_h, TRUE);
            layout_video_subtitle();
            // A DXGI_SWAP_EFFECT_DISCARD swapchain otherwise keeps showing its
            // last-Presented frame stretched into the new size until the next
            // real Present() -- force one immediately so resizes never look stale.
            // Only after a real resize: relayout() runs on every selection and
            // splitter move, and a same-size call has nothing stale to fix (UI2
            // audit F3); the surface's own WM_PAINT draws new content.
            if (castlemist::gfx::on_resize(pane_w, surface_h)) castlemist::gfx::render();
        } else if (show_model) {
            // Wrapping toolbar: lay every visible control out left-to-right and wrap
            // to a new row when it would overflow the pane, so on a narrow window
            // ALL buttons stay visible (no more controls clipped off the right edge).
            // The 3D surface then starts below however many rows the toolbar used.
            struct TB { HWND h; int w; int ch; int yPad; };
            const int comboH = 240; // combobox height param drives its dropdown list
            std::vector<TB> tb;
            tb.push_back({g_app->hwnd_mode_full, kButtonW, kButtonH, 0});
            tb.push_back({g_app->hwnd_mode_plain, kButtonW, kButtonH, 0});
            tb.push_back({g_app->hwnd_mode_wire, kButtonW, kButtonH, 0});
            tb.push_back({g_app->hwnd_mode_shader, kButtonW, kButtonH, 0});
            if (g_app->hwnd_mode_gw2bgfx != nullptr)
                tb.push_back({g_app->hwnd_mode_gw2bgfx, 72, kButtonH, 0});
            tb.push_back({g_app->hwnd_model_reset, kButtonW, kButtonH, 0});
            if (show_map) {
                tb.push_back({g_app->hwnd_show_map, kButtonW, kButtonH, 0});
                tb.push_back({g_app->hwnd_layer_prop, kButtonW, kButtonH, 0});
                tb.push_back({g_app->hwnd_layer_terrain, kButtonW, kButtonH, 0});
                tb.push_back({g_app->hwnd_layer_water, kButtonW, kButtonH, 0});
                tb.push_back({g_app->hwnd_layer_zone, kButtonW, kButtonH, 0});
                tb.push_back({g_app->hwnd_layer_coll, kButtonW, kButtonH, 0});
                tb.push_back({g_app->hwnd_layer_navmesh, kButtonW, kButtonH, 0});
                tb.push_back({g_app->hwnd_map_preview, kButtonW, kButtonH, 0});
            } else {
                tb.push_back({g_app->hwnd_skel_toggle, kButtonW, kButtonH, 0});
                if (show_anim) {
                    tb.push_back({g_app->hwnd_anim_combo, 150, comboH, 0});
                    tb.push_back({g_app->hwnd_anim_play, 56, kButtonH, 0});
                    tb.push_back({g_app->hwnd_anim_seek, 160, kButtonH, 0});
                    tb.push_back({g_app->hwnd_anim_time, 92, kButtonH, 0});
                }
                tb.push_back({g_app->hwnd_tex_fullres, 90, kButtonH, 0});
                if (g_app->armor_pristine) tb.push_back({g_app->hwnd_armor_dyes, 56, kButtonH, 0});
                tb.push_back({g_app->hwnd_materials, 72, kButtonH, 0});
                tb.push_back({g_app->hwnd_light_toggle, 70, kButtonH, 0});
                tb.push_back({g_app->hwnd_submesh_combo, 190, comboH, 0});
                tb.push_back({g_app->hwnd_lod_combo, 110, comboH, 0});
                tb.push_back({g_app->hwnd_lod_side, 86, kButtonH, 0});
                tb.push_back({g_app->hwnd_color_by, 150, comboH, 0});
                tb.push_back({g_app->hwnd_alpha_cutoff, 110, kButtonH, 0});
                tb.push_back({g_app->hwnd_alpha_cutoff_reset, 86, kButtonH, 0});
                tb.push_back({g_app->hwnd_tex_reduced, 100, kButtonH, 0});
                tb.push_back({g_app->hwnd_uv_map_btn, 70, kButtonH, 0});
                if (castlemist::texpanel::row_count(g_app->hwnd_tex_info) > 0)
                    tb.push_back({g_app->hwnd_tex_panel, 74, kButtonH, 0});
                tb.push_back({g_app->hwnd_effects_toggle, 76, kButtonH, 0});
                if (castlemist::render::has_cloth()) tb.push_back({g_app->hwnd_cloth_toggle, 60, kButtonH, 0});
                tb.push_back({g_app->hwnd_light_label, 34, kButtonH, 4});
                tb.push_back({g_app->hwnd_light_slider, 130, kButtonH, 0});
                tb.push_back({g_app->hwnd_light_gw2rig, 62, kButtonH, 0});
                tb.push_back({g_app->hwnd_light_follow, 78, kButtonH, 0});
                tb.push_back({g_app->hwnd_light_angle, 110, kButtonH, 0});
                tb.push_back({g_app->hwnd_rig_turn, 110, kButtonH, 0});
                tb.push_back({g_app->hwnd_rig_height, 110, kButtonH, 0});
                tb.push_back({g_app->hwnd_rig_reset, 80, kButtonH, 0});
                tb.push_back({g_app->hwnd_gizmo_move, 52, kButtonH, 0});
                tb.push_back({g_app->hwnd_gizmo_rotate, 52, kButtonH, 0});
                tb.push_back({g_app->hwnd_gizmo_scale, 52, kButtonH, 0});
                tb.push_back({g_app->hwnd_gizmo_grid, 44, kButtonH, 0});
                tb.push_back({g_app->hwnd_gizmo_reset, 68, kButtonH, 0});
            }
            int rows = 1;
            if (bare) {
                rows = 0;
            } else {
                int rowLeft = pane_x + kGap;
                int right = pane_x + pane_w - kGap;
                int fx = rowLeft, fy = content_y + 3;
                for (const auto& it : tb) {
                    if (toolbar_wraps(fx, it.w, rowLeft, right)) { fx = rowLeft; fy += kToolbarHeight; rows++; }
                    place(it.h, fx, fy + it.yPad, it.w, it.ch, TRUE);
                    fx += it.w + kGap;
                }
            }
            int toolbar_h = rows * kToolbarHeight;
            int surf_y = content_y + toolbar_h;
            int surf_h = std::max(0, content_h - toolbar_h);
            // Bare, the per-submesh texture list (the Textures toggle) is a strip under
            // the surface, inside the same window, since the info column is gone.
            if (bare && gizmo_ui && g_app->show_tex_panel && castlemist::texpanel::row_count(g_app->hwnd_tex_info) > 0) {
                const int tex_h = std::clamp(surf_h * 35 / 100, std::min(surf_h, 120), std::max(0, surf_h - 120));
                surf_h = std::max(0, surf_h - tex_h - kSplitterThickness);
                ShowWindow(g_app->hwnd_tex_info, SW_SHOW);
                place(g_app->hwnd_tex_info, pane_x, surf_y + surf_h + kSplitterThickness, pane_w, tex_h, TRUE);
            }
            if (use_bgfx) {
                place(g_app->hwnd_model_bgfx, pane_x, surf_y, pane_w, surf_h, TRUE);
                // As the image surface above: a frame only after a real resize.
                if (castlemist::gw2bgfxview::on_resize(pane_w, surf_h)) castlemist::gw2bgfxview::render();
            } else {
                place(g_app->hwnd_model, pane_x, surf_y, pane_w, surf_h, TRUE);
                if (castlemist::render::on_resize(pane_w, surf_h)) {
                    // The first model of a session is loaded before the view has its size.
                    if (pane_w > 0 && surf_h > 0) {
                        const float aspect = static_cast<float>(pane_w) / static_cast<float>(surf_h);
                        castlemist::render::refit_home_view(shell::model_collision_doc_kind() ? std::min(aspect, 1.0f) : aspect);
                    }
                    castlemist::render::render();
                }
            }
        } else if (show_audio) {
            // Audio: Play, Stop, a sound selector (banks with more than one sound), a seek bar
            // and an "m:ss / m:ss" readout above the info text. audio_row_layout fits them to
            // the pane: in a narrow one the readout goes first, then the seek bar, then Stop,
            // then the selector. A voice bank's rows ("10 / 10  voice 281329  (likely
            // encrypted)") want more room than "Sound 3 / 9"; the open list is wide enough for
            // whole rows, as the filter combos' are.
            const bool multi = se.audio_clips.size() > 1;
            const bool voices = std::any_of(se.audio_clips.begin(), se.audio_clips.end(),
                                            [](const AudioClipCPU& c) { return c.voice_id != 0; });
            // Bare: laid out for the widest pane, so every control the entry has is shown
            // (zero-sized) and the shell offers it.
            const AudioRowLayout row = audio_row_layout(bare ? 100000 : pane_w, multi, voices);
            auto place_slot = [&](HWND h, const AudioRowSlot& s, int height) {
                ShowWindow(h, s.shown() ? SW_SHOW : SW_HIDE);
                if (s.shown()) {
                    if (bare) place(h, 0, 0, 0, 0, FALSE);
                    else place(h, pane_x + s.x, content_y + 3, s.w, height, TRUE);
                }
            };
            place_slot(g_app->hwnd_audio_play, row.play, kButtonH);
            place_slot(g_app->hwnd_audio_stop, row.stop, kButtonH);
            place_slot(g_app->hwnd_audio_combo, row.combo, 300);
            if (row.combo.shown())
                SendMessageW(g_app->hwnd_audio_combo, CB_SETDROPPEDWIDTH, static_cast<WPARAM>(voices ? 300 : 160), 0);
            place_slot(g_app->hwnd_audio_seek, row.seek, kButtonH);
            place_slot(g_app->hwnd_audio_time, row.time, kButtonH);
            if (bare) place(g_app->hwnd_text_preview, pane_x, content_y, pane_w, content_h, TRUE);
            else place(g_app->hwnd_text_preview, pane_x, surface_y, pane_w, surface_h, TRUE);
        } else if (show_strs) {
            // strs: the record table fills the whole pane (no toolbar of its own).
            place(g_app->hwnd_strs_list, pane_x, content_y, pane_w, content_h, TRUE);
        } else if (show_stars) {
            // The star view carries its own toolbar row above the map.
            place(g_app->hwnd_star_view, pane_x, content_y, pane_w, content_h, TRUE);
        } else {
            // text / unrecognized / content summary: full-height text control.
            // Nothing floats over the toolbar band anymore, so it can fill the pane.
            place(g_app->hwnd_text_preview, pane_x, content_y, pane_w, content_h, TRUE);
        }
    }

    x = middle_x + middle_w;
    if (bare) {
        // The shell's inspector stands in for the info column (shell_controls.h,
        // info_text); the texture list, when on, was placed under the model above.
        for (HWND h : {g_app->hwnd_split_middle_info, g_app->hwnd_info, g_app->hwnd_split_info_tex}) place(h, 0, 0, 0, 0, FALSE);
        const bool tex_strip = show_model && !show_map && g_app->show_tex_panel &&
                               castlemist::texpanel::row_count(g_app->hwnd_tex_info) > 0;
        if (!tex_strip) ShowWindow(g_app->hwnd_tex_info, SW_HIDE);
        for (HWND h : {g_app->hwnd_data_badge, g_app->hwnd_progress, g_app->hwnd_status_label}) place(h, 0, 0, 0, 0, FALSE);
        return;
    }
    place(g_app->hwnd_split_middle_info, x, 0, kSplitterThickness, usable_h, TRUE);
    x += kSplitterThickness;
    int right_w = std::max(0, client_w - x);

    // Right column: info panel on top, the per-submesh texture panel below it.
    // The texture panel only claims space when there is actually something to
    // show -- a single-model preview, the toggle on, and at least one resolved
    // texture -- so every other entry type keeps the full-height info panel it had
    // before. (Map scenes are excluded: they are many models, not one submesh set.)
    bool tex_visible = gizmo_ui && g_app->show_tex_panel && castlemist::texpanel::row_count(g_app->hwnd_tex_info) > 0;
    ShowWindow(g_app->hwnd_tex_info, tex_visible ? SW_SHOW : SW_HIDE);
    ShowWindow(g_app->hwnd_split_info_tex, tex_visible ? SW_SHOW : SW_HIDE);
    if (tex_visible) {
        int avail = std::max(0, usable_h - kSplitterThickness);
        int tex_h = std::clamp(static_cast<int>(avail * g_app->tex_panel_ratio), std::min(avail, 80),
                               std::max(0, avail - 60));
        int info_h = std::max(0, avail - tex_h);
        place(g_app->hwnd_info, x, 0, right_w, info_h, TRUE);
        place(g_app->hwnd_split_info_tex, x, info_h, right_w, kSplitterThickness, TRUE);
        place(g_app->hwnd_tex_info, x, info_h + kSplitterThickness, right_w, tex_h, TRUE);
    } else {
        place(g_app->hwnd_info, x, 0, right_w, usable_h, TRUE);
    }

    // Bottom status strip: label on the left, progress bar on the right. Embedded, the
    // shell's status bar shows what is written to them (shell_bridge.cpp mirrors them).
    if (embedded) {
        for (HWND h : {g_app->hwnd_data_badge, g_app->hwnd_progress, g_app->hwnd_status_label}) place(h, 0, 0, 0, 0, FALSE);
        return;
    }
    const int status_y = usable_h;
    const int progress_w = 200;
    const int inner_h = kStatusBarHeight - 6;
    // The data badge sits at the far right; the progress bar (shown only while
    // busy) to its left.
    const int badge_w = 230;
    const int badge_x = std::max(0, client_w - badge_w - 8);
    place(g_app->hwnd_data_badge, badge_x, status_y + 3, badge_w, inner_h, TRUE);
    place(g_app->hwnd_progress, std::max(0, badge_x - progress_w - 8), status_y + 3, progress_w, inner_h, TRUE);
    place(g_app->hwnd_status_label, 8, status_y + 3, std::max(0, badge_x - progress_w - 24), inner_h, TRUE);
}

void relayout() {
    if (g_app == nullptr) {
        return;
    }
    RECT rc;
    GetClientRect(g_app->hwnd_main, &rc);
    layout_children(rc.right - rc.left, rc.bottom - rc.top);
}

void request_relayout() {
    if (g_app == nullptr || g_app->hwnd_main == nullptr || g_relayout_pending) return;
    // A timer, not a posted message: WM_TIMER comes only once the input queue is empty,
    // so every mouse move already queued adds to the drag before the one relayout runs.
    // Not re-armed while pending, so a steady drag still relays out every few ms.
    if (SetTimer(g_app->hwnd_main, kRelayoutTimer, USER_TIMER_MINIMUM, relayout_tick)) g_relayout_pending = true;
    else relayout();
}


} // namespace castlemist::ui
