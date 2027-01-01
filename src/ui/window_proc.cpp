/// @file
/// @brief The menu bar and the three window procedures.

#include "detail/app_state.h"
#include "detail/atlas_export.h"
#include "detail/background_open.h"
#include "detail/content_links.h"
#include "detail/decoration_list.h"
#include "detail/film_music.h"
#include "detail/homestead_open.h"
#include "detail/index_build.h"
#include "detail/map_window.h"
#include "detail/model_view_input.h"
#include "detail/posted_result.h"
#include "detail/shell_pane_theme.h"
#include "detail/struct_reader.h"
#include "detail/submesh_names.h"
#include "detail/unity_export.h"

#include "castlemist/core/text.h"
#include "castlemist/render/aim_view.h"
#include "castlemist/render/ground_view.h"
#include "castlemist/render/model_view.h"

#include <algorithm>
#include <cwchar>
#include <cstdio>
#include <thread>
#include <windowsx.h>

#include "castlemist/format/struct_template.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/ui/cinematic_player.h"
#include "castlemist/ui/frame_meter.h"
#include "castlemist/ui/model_sounds.h"
#include "castlemist/ui/shell_pose.h"
#include "castlemist/ui/shell_print.h"
#include "castlemist/ui/shell_simple_obj.h"
#include "castlemist/ui/shell_tools.h"
#include "castlemist/ui/shell_windows.h"
#include "castlemist/ui/struct_tree.h"

namespace castlemist::ui {

HMENU build_menu() {
    g_file_menu = CreatePopupMenu();
    AppendMenuW(g_file_menu, MF_STRING, ID_FILE_OPEN, L"&Open .dat...");
    AppendMenuW(g_file_menu, MF_STRING, ID_FILE_OPEN_INDEX, L"Open &Index DB... (gw2index/gw2local)");
    AppendMenuW(g_file_menu, MF_STRING, ID_FILE_OPEN_LOOSE, L"Open &File... (outside a .dat)");
    AppendMenuW(g_file_menu, MF_STRING, ID_FILE_UPDATE_INDEX, L"Upd&ate the Index");
    AppendMenuW(g_file_menu, MF_STRING, ID_FILE_BUILD_INDEX, L"&Build Index DB from .dat...");
    AppendMenuW(g_file_menu, MF_STRING, ID_FILE_LOAD_TEMPLATE, L"Load Struct &JSON... (gw2_packfile.json)");
    AppendMenuW(g_file_menu, MF_STRING, ID_FILE_LOAD_KEYS, L"Load String &Keys... (textkeys.csv)");
    AppendMenuW(g_file_menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(g_file_menu, MF_STRING, ID_FILE_EXPORT_PNG, L"Export Picture as P&NG...");
    AppendMenuW(g_file_menu, MF_STRING, ID_FILE_EXPORT_COMPRESSED, L"Export &Compressed (Before)...");
    AppendMenuW(g_file_menu, MF_STRING, ID_FILE_EXPORT_DECOMPRESSED, L"Export &Decompressed (After)...");
    AppendMenuW(g_file_menu, MF_STRING, ID_FILE_EXPORT_GLTF_MODEL, L"Export &glTF (Model)...");
    AppendMenuW(g_file_menu, MF_STRING, ID_FILE_EXPORT_GLTF_MODEL_ATLAS,
                L"Export glTF (Model, &Baked UV Atlas)...");
    AppendMenuW(g_file_menu, MF_STRING, ID_FILE_EXPORT_VRCHAT_MODEL, L"Export for &VRChat (Model)...");
    AppendMenuW(g_file_menu, MF_STRING, ID_FILE_EXPORT_PRINT3D, L"Export for 3D Prin&ting (.stl)...");
    AppendMenuW(g_file_menu, MF_STRING, ID_FILE_EXPORT_SIMPLE_OBJ, L"Export Simple &OBJ (for RefOBJ)...");
    AppendMenuW(g_file_menu, MF_STRING, ID_FILE_EXPORT_WORLD_MAP, L"Export &World (Map)...");
    AppendMenuW(g_file_menu, MF_STRING, ID_FILE_EXPORT_SKYBOX_MAP, L"Export S&kybox (Map)...");
    // A map export option, on by default. Torches, waterfalls and rain keep their sound.
    AppendMenuW(g_file_menu, MF_STRING | (map_export_sounds() ? MF_CHECKED : MF_UNCHECKED), ID_FILE_EXPORT_MAP_SOUNDS,
                L"&Prop and Weather Sounds in Map Exports");
    AppendMenuW(g_file_menu, MF_STRING | (map_export_stars_3d() ? MF_CHECKED : MF_UNCHECKED), ID_FILE_EXPORT_STARS_3D,
                L"3D &Stars in Map Exports (Unity)");
    // Off: a normal day, or what the Map Window shows of that map.
    AppendMenuW(g_file_menu, MF_STRING | (map_export_everything() ? MF_CHECKED : MF_UNCHECKED), ID_FILE_EXPORT_MAP_ALL,
                L"E&verything at Once in Map Exports");
    AppendMenuW(g_file_menu, MF_STRING | (model_export_far_copies() ? MF_CHECKED : MF_UNCHECKED), ID_FILE_EXPORT_FAR_COPIES,
                L"Keep &Far Copies in Model Exports");
    AppendMenuW(g_file_menu, MF_STRING, ID_FILE_EXPORT_UNITY, L"Export to &Unity Project...");
    AppendMenuW(g_file_menu, MF_STRING, ID_FILE_UNITY_PROJECT, L"Choose Unity Pro&ject...");
    AppendMenuW(g_file_menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(g_file_menu, MF_STRING, ID_FILE_EXIT, L"E&xit");
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_PNG, MF_GRAYED | MF_DISABLED);
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_COMPRESSED, MF_GRAYED | MF_DISABLED);
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_DECOMPRESSED, MF_GRAYED | MF_DISABLED);
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_GLTF_MODEL, MF_GRAYED | MF_DISABLED);
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_PRINT3D, MF_GRAYED | MF_DISABLED);
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_GLTF_MODEL_ATLAS, MF_GRAYED | MF_DISABLED);
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_VRCHAT_MODEL, MF_GRAYED | MF_DISABLED);
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_SIMPLE_OBJ, MF_GRAYED | MF_DISABLED);
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_WORLD_MAP, MF_GRAYED | MF_DISABLED);
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_SKYBOX_MAP, MF_GRAYED | MF_DISABLED);
    EnableMenuItem(g_file_menu, ID_FILE_EXPORT_UNITY, MF_GRAYED | MF_DISABLED);

    g_theme_menu = CreatePopupMenu();
    AppendMenuW(g_theme_menu, MF_STRING, ID_VIEW_THEME_DARK, L"&Dark");
    AppendMenuW(g_theme_menu, MF_STRING, ID_VIEW_THEME_LIGHT, L"&Light");
    AppendMenuW(g_theme_menu, MF_STRING, ID_VIEW_THEME_CUSTOM, L"&Custom");
    AppendMenuW(g_theme_menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(g_theme_menu, MF_STRING, ID_VIEW_THEME_ACCENT, L"Choose &Accent Color...");

    HMENU view_menu = CreatePopupMenu();
    AppendMenuW(view_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(g_theme_menu), L"&Theme");

    HMENU menu_bar = CreateMenu();
    AppendMenuW(menu_bar, MF_POPUP, reinterpret_cast<UINT_PTR>(g_file_menu), L"&File");
    AppendMenuW(menu_bar, MF_POPUP, reinterpret_cast<UINT_PTR>(view_menu), L"&View");
    // The windows by subject, from their one table (castlemist/ui/shell_windows.h).
    for (const shell::Subject s : shell::subjects()) {
        HMENU menu = CreatePopupMenu();
        shell::append_windows(menu, s);
        AppendMenuW(menu_bar, MF_POPUP, reinterpret_cast<UINT_PTR>(menu), (L"&" + utf8_to_wide(shell::subject_name(s))).c_str());
    }
    return menu_bar;
}

// The radio mark follows g_theme_mode rather than being toggled at the click
// site, so the menu is still right after load_theme_preference() restores a
// theme nobody clicked on.
void sync_theme_menu() {
    if (g_theme_menu == nullptr) return;
    CheckMenuRadioItem(g_theme_menu, ID_VIEW_THEME_DARK, ID_VIEW_THEME_CUSTOM,
                       g_theme_mode == ThemeMode::Light    ? ID_VIEW_THEME_LIGHT
                       : g_theme_mode == ThemeMode::Custom ? ID_VIEW_THEME_CUSTOM
                                                           : ID_VIEW_THEME_DARK,
                       MF_BYCOMMAND);
}

/// @brief Switch theme, repaint everything and remember the choice.
static void set_theme(HWND hwnd, ThemeMode mode, COLORREF accent = 0) {
    apply_theme(mode, accent);
    sync_theme_menu();
    refresh_theme(hwnd);
    if (g_app && g_app->embedded) theme_embedded_pane(hwnd);
    save_theme_preference();
}

/// @brief The standard colour picker, seeded with the current accent.
static void do_choose_accent(HWND hwnd) {
    // Custom colours persist for the life of the dialog only; static so a second
    // visit still shows what was mixed on the first.
    static COLORREF custom[16] = {0};
    CHOOSECOLORW cc{};
    cc.lStructSize = sizeof(cc);
    cc.hwndOwner = hwnd;
    cc.rgbResult = g_theme_custom_accent;
    cc.lpCustColors = custom;
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (ChooseColorW(&cc)) {
        set_theme(hwnd, ThemeMode::Custom, cc.rgbResult);
    }
}

LRESULT CALLBACK PreviewWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
    case WM_CTLCOLORSTATIC:
        // The subtitle band: white text on a dark plate, like a video player.
        if (g_app != nullptr && reinterpret_cast<HWND>(lparam) == g_app->hwnd_video_subtitle) {
            HDC dc = reinterpret_cast<HDC>(wparam);
            SetTextColor(dc, RGB(255, 255, 255));
            SetBkColor(dc, RGB(16, 16, 18));
            return reinterpret_cast<LRESULT>(theme_brush(RGB(16, 16, 18)));
        }
        break;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        castlemist::gfx::render();
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEWHEEL: {
        if (g_app == nullptr) {
            break;
        }
        zoom_by(std::pow(1.1f, wheel_notches(wparam)));
        return 0;
    }
    case WM_LBUTTONDOWN:
        SetCapture(hwnd);
        if (g_app != nullptr) {
            g_app->preview_dragging = true;
            g_app->preview_drag_last = POINT{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        }
        return 0;
    case WM_MOUSEMOVE:
        if (g_app != nullptr && g_app->preview_dragging) {
            POINT cur{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
            RECT rc;
            GetClientRect(hwnd, &rc);
            float w = static_cast<float>(std::max<LONG>(1, rc.right - rc.left));
            float h = static_cast<float>(std::max<LONG>(1, rc.bottom - rc.top));
            g_app->preview_pan_x +=
                static_cast<float>(g_app->preview_drag_last.x - cur.x) / w / g_app->preview_zoom;
            g_app->preview_pan_y +=
                static_cast<float>(g_app->preview_drag_last.y - cur.y) / h / g_app->preview_zoom;
            g_app->preview_drag_last = cur;
            castlemist::gfx::set_view(g_app->preview_zoom, g_app->preview_pan_x, g_app->preview_pan_y);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONUP:
        if (g_app != nullptr && g_app->preview_dragging) {
            g_app->preview_dragging = false;
            ReleaseCapture();
        }
        return 0;
    case WM_CAPTURECHANGED:
        // Taken away with no WM_LBUTTONUP (BgfxWndProc says when).
        if (g_app != nullptr) g_app->preview_dragging = false;
        return 0;
    case WM_LBUTTONDBLCLK:
        fit_view();
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

/// Hands the selected entry to the "Game 1:1" surface.
///
/// The bgfx view loads straight out of the archive by MFT index rather than
/// from the ModelPreview castlemist::render consumes -- that is the point of
/// it: nothing between the .dat and the draw call has been reinterpreted, so
/// what it shows can be trusted as a reference for the other renderer.
void sync_bgfx_view() {
    if (g_app == nullptr || !castlemist::gw2bgfxview::available()) return;
    if (!g_app->bgfx_view_active || g_app->hwnd_model_bgfx == nullptr) return;
    if (g_app->bgfx_model_loaded) return;

    if (!castlemist::gw2bgfxview::initialize(g_app->hwnd_model_bgfx)) {
        g_app->bgfx_model_loaded = true; // do not retry every paint
        g_app->game_view_error = castlemist::gw2bgfxview::last_status();
        update_game_view_state();
        return;
    }
    if (!g_app->has_loaded_entry) return;

    // The archive row to load (baseId - 1): the selected entry's, or, in the cntc content
    // browser, the previewed asset's -- the entry itself is then the cntc file, not a model.
    // An animation file or graph plays on a model of its own: that model's.
    uint32_t row = g_app->anim_host_base ? g_app->anim_host_base - 1 : g_app->current_mft_index;
    bool has_row = true;
    if (g_app->current_entry().kind == PreviewKind::Content) {
        const uint32_t base = g_app->content_sub_loaded && g_app->content_sub.kind == PreviewKind::Model
                                  ? get_by_base_id(g_app->data_gw2, g_app->content_sub_fid)
                                  : 0;
        has_row = base != 0;
        if (has_row) row = base - 1;
    }

    std::string error;
    const bool loaded = has_row && castlemist::gw2bgfxview::set_model(g_app->data_gw2, row, error, nullptr, g_app->material_set);
    if (!loaded) {
        // Say why on the button and go back, rather than leave an empty pane.
        castlemist::gw2bgfxview::clear_model();
        g_app->bgfx_model_loaded = true;
        g_app->game_view_error = error.empty() ? "not loaded" : error;
        update_game_view_state();
        return;
    } else {
        // The clips an animation file or graph plays on this model are not in its own file.
        if (g_app->anim_host_base && g_app->current_entry().model)
            castlemist::gw2bgfxview::set_model_clips(*g_app->current_entry().model);
        // The load cleared this view's clip: restore the selection the toolbar shows, its
        // playhead and whether it plays (R36), so switching surfaces mid-clip lands on the
        // same frame, and a clip playing in Shader keeps playing here.
        carry_anim_to_bgfx();
        if (g_app->bgfx_turn_kept) castlemist::gw2bgfxview::set_view_turn(*g_app->bgfx_turn_kept);
        g_app->bgfx_turn_kept.reset();
        // The effects come from the preview, which has them decoded with their textures.
        const std::shared_ptr<ModelPreview>& preview = g_app->current_entry().kind == PreviewKind::Content
                                                           ? g_app->content_sub.model : g_app->current_entry().model;
        castlemist::gw2bgfxview::set_show_effects(castlemist::render::show_effects());
        if (preview) castlemist::gw2bgfxview::set_effects(*preview);
        if (preview) castlemist::gw2bgfxview::set_aim_rig(*preview);
        castlemist::gw2bgfxview::set_look_at_camera(castlemist::render::looks_at_camera(), true);
        shell::carry_portrait_to_game_view();
        castlemist::gw2bgfxview::set_ground(castlemist::render::ground());
    }
    if (const int bad = loaded ? castlemist::gw2bgfxview::malformed_clip_count() : 0; bad > 0) {
        // Game 1:1 decodes the clips itself (with the imports it resolves); a
        // malformed one is left out of its list, so say which and why (R19 M4).
        std::wstring note = L"\r\n\r\nGame 1:1: " + std::to_wstring(bad) + L" malformed clip(s), not decoded:\r\n";
        for (int i = 0; i < bad && i < 4; ++i)
            note += L"  " + castlemist::core::from_ascii(castlemist::gw2bgfxview::malformed_clip_message(i)) + L"\r\n";
        if (bad > 4) note += L"  ...\r\n";
        const int len = GetWindowTextLengthW(g_app->hwnd_text_preview);
        SendMessageW(g_app->hwnd_text_preview, EM_SETSEL, len, len);
        SendMessageW(g_app->hwnd_text_preview, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(note.c_str()));
    }
    g_app->bgfx_model_loaded = true;
    if (loaded) {
        sync_anim_timer();
        update_anim_seek_ui(false);   // the bar now follows this surface's clock
    }
    InvalidateRect(g_app->hwnd_model_bgfx, nullptr, FALSE);
}

void open_armor_sets(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().armor) return open(owner);
    MessageBoxW(owner, L"Armor sets is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Armor sets", MB_OK | MB_ICONINFORMATION);
}

void open_whats_new(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().whats_new) return open(owner);
    MessageBoxW(owner, L"What's new is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"What's new in the update", MB_OK | MB_ICONINFORMATION);
}

void open_spoken_lines(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().spoken) return open(owner);
    MessageBoxW(owner, L"Spoken lines is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Spoken lines", MB_OK | MB_ICONINFORMATION);
}
void open_manifests(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().manifests) return open(owner);
    MessageBoxW(owner, L"Manifests is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Manifests", MB_OK | MB_ICONINFORMATION);
}

void open_music(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().music) return open(owner);
    MessageBoxW(owner, L"The Music player is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Music player", MB_OK | MB_ICONINFORMATION);
}

void open_unused_files(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().unused) return open(owner);
    MessageBoxW(owner, L"Files nothing uses is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Files nothing uses", MB_OK | MB_ICONINFORMATION);
}

void open_picture_search(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().picture_search) return open(owner);
    MessageBoxW(owner, L"Search by picture is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Search by picture", MB_OK | MB_ICONINFORMATION);
}

void open_print3d(HWND owner) {
    if (!shell::print_source_ready()) {
        MessageBoxW(owner, L"Open a model first.", L"Export for 3D printing", MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (const auto& open = castlemist::ui::shell::tool_openers().print3d) return open(owner);
    MessageBoxW(owner, L"Export for 3D printing is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Export for 3D printing", MB_OK | MB_ICONINFORMATION);
}

void open_pose(HWND owner) {
    if (!shell::viewer_pose_ok()) {
        MessageBoxW(owner, L"Open a model with bones first: a character or a creature.", L"Pose the model", MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (const auto& open = castlemist::ui::shell::tool_openers().pose) return open(owner);
    MessageBoxW(owner, L"Pose the model is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Pose the model", MB_OK | MB_ICONINFORMATION);
}

void open_simple_obj(HWND owner) {
    constexpr const wchar_t* kTitle = L"Simple OBJ (for RefOBJ)";
    if (!castlemist::ui::shell::simple_obj_ready()) {
        MessageBoxW(owner, L"Open a model first.", kTitle, MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (const auto& open = castlemist::ui::shell::tool_openers().simple_obj) return open(owner);
    MessageBoxW(owner, L"This export is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                kTitle, MB_OK | MB_ICONINFORMATION);
}

void open_exe_shaders(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().exe_shaders) return open(owner);
    MessageBoxW(owner, L"This is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Shaders in the program", MB_OK | MB_ICONINFORMATION);
}

void open_achievements(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().achievements) return open(owner);
    MessageBoxW(owner, L"Achievements is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Achievements", MB_OK | MB_ICONINFORMATION);
}

void open_compare(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().compare) return open(owner);
    MessageBoxW(owner, L"Compare is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Compare two files", MB_OK | MB_ICONINFORMATION);
}

void open_builds(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().builds) return open(owner);
    MessageBoxW(owner, L"Builds is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Builds", MB_OK | MB_ICONINFORMATION);
}

void open_mounts(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().mounts) return open(owner);
    MessageBoxW(owner, L"Mounts and more is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Mounts and more", MB_OK | MB_ICONINFORMATION);
}

void open_emotes(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().emotes) return open(owner);
    MessageBoxW(owner, L"Emotes and finishers is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Emotes and finishers", MB_OK | MB_ICONINFORMATION);
}

void open_one_page(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().one_page) return open(owner);
    MessageBoxW(owner, L"All about it is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"All about it", MB_OK | MB_ICONINFORMATION);
}

void open_museum(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().museum) return open(owner);
    MessageBoxW(owner, L"Museum is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Museum", MB_OK | MB_ICONINFORMATION);
}

void open_gem_store(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().gem_store) return open(owner);
    MessageBoxW(owner, L"Gem Store is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Gem Store", MB_OK | MB_ICONINFORMATION);
}

void open_world_map(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().world_map) return open(owner);
    MessageBoxW(owner, L"World map is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"World map", MB_OK | MB_ICONINFORMATION);
}

void open_find_prop(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().find_prop) return open(owner);
    MessageBoxW(owner, L"Find a prop is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Find a prop", MB_OK | MB_ICONINFORMATION);
}

void open_collectibles(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().collectibles) return open(owner);
    MessageBoxW(owner, L"Collectibles is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Collectibles", MB_OK | MB_ICONINFORMATION);
}

void open_books(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().books) return open(owner);
    MessageBoxW(owner, L"Books is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Books", MB_OK | MB_ICONINFORMATION);
}

void open_talks(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().talks) return open(owner);
    MessageBoxW(owner, L"Dialogs is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Dialogs", MB_OK | MB_ICONINFORMATION);
}

void open_skill_preview(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().skill_preview) return open(owner);
    MessageBoxW(owner, L"This is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Skill preview", MB_OK | MB_ICONINFORMATION);
}

void open_transformations(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().transformations) return open(owner);
    MessageBoxW(owner, L"Transformations is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Transformations", MB_OK | MB_ICONINFORMATION);
}

void open_addons(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().addons) return open(owner);
    MessageBoxW(owner, L"Add-ons is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Add-ons", MB_OK | MB_ICONINFORMATION);
}

void open_recipes(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().recipes) return open(owner);
    MessageBoxW(owner, L"Recipes is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Recipes", MB_OK | MB_ICONINFORMATION);
}

void open_stories(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().stories) return open(owner);
    MessageBoxW(owner, L"Stories is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Stories", MB_OK | MB_ICONINFORMATION);
}

void open_favorites(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().favorites) return open(owner);
    MessageBoxW(owner, L"Favorites is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Favorites", MB_OK | MB_ICONINFORMATION);
}

void open_chat_links(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().chat_links) return open(owner);
    MessageBoxW(owner, L"All chat links is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"All chat links", MB_OK | MB_ICONINFORMATION);
}

void open_guild_emblem(HWND owner) {
    if (const auto& open = castlemist::ui::shell::tool_openers().guild_emblem) return open(owner);
    MessageBoxW(owner, L"Guild emblem is a window of the browser shell: start castlemist without --classic (a build with the shell).",
                L"Guild emblem", MB_OK | MB_ICONINFORMATION);
}

bool open_character_editor(HWND owner) {
    const auto& open = castlemist::ui::shell::tool_openers().char_editor;
    const wchar_t* why = !open ? L"The Character Creation editor is a window of the browser shell: start castlemist "
                                 L"without --classic (a build with the shell)."
                         : !g_app->dat_loaded ? L"Open Gw2.dat first: the editor builds characters from it."
                         : !castlemist::gw2bgfxview::available()
                             ? L"The Character Creation editor draws with the Game 1:1 view, which this build lacks."
                             : nullptr;
    if (why) {
        MessageBoxW(owner, why, L"Character Creation", MB_OK | MB_ICONINFORMATION);
        return false;
    }
    // Skins, items and chat links resolve through the content map: start it now
    // (a background build when it has no cache); races and model files need none.
    ensure_content_map(g_app->hwnd_main);
    // Its window draws with Game 1:1 on a view of its own; the one device belongs to this
    // window's, which stays as it is, on show or not.
    if (!castlemist::gw2bgfxview::initialize(g_app->hwnd_model_bgfx)) {
        MessageBoxW(owner, L"Game 1:1 view: bgfx could not initialise on this machine.", L"Character Creation",
                    MB_OK | MB_ICONWARNING);
        return false;
    }
    open(owner, g_app->data_gw2);
    return true;
}

/// The "Game 1:1" surface. Deliberately spare next to ModelWndProc: no gizmo,
/// no picking, no transform card -- this view exists to show the model the way
/// the client would draw it, and every extra control is another thing standing
/// between the archive and the pixels.
LRESULT CALLBACK BgfxWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        sync_bgfx_view();
        {
            FrameMeter meter(MeteredView::Game11);
            castlemist::gw2bgfxview::render();
        }
        EndPaint(hwnd, &ps);
        sync_anim_timer();
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        castlemist::gw2bgfxview::on_resize(LOWORD(lparam), HIWORD(lparam));
        return 0;
    case WM_MOUSEWHEEL: {
        castlemist::gw2bgfxview::zoom(std::pow(0.9f, wheel_notches(wparam)));
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONDOWN:
        SetCapture(hwnd);
        if (g_app != nullptr) {
            g_app->bgfx_dragging = true;
            g_app->bgfx_drag_last = POINT{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        }
        return 0;
    case WM_MOUSEMOVE:
        if (g_app != nullptr && g_app->bgfx_dragging) {
            POINT cur{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
            // cur - last, NOT last - cur. ModelWndProc negates both deltas
            // because the Direct3D 11 renderer's camera sits on the other side
            // of its lookAt convention; this view does not share it. Measured
            // through this view's own matrices: a positive dyaw carries the
            // face nearest the camera to the RIGHT, and a positive dpitch
            // carries it DOWN, which is exactly a cursor moving right and down.
            // Copying the negation from ModelWndProc inverted both axes and the
            // model ran away from the mouse.
            castlemist::gw2bgfxview::orbit(
                static_cast<float>(cur.x - g_app->bgfx_drag_last.x) * 0.01f,
                static_cast<float>(cur.y - g_app->bgfx_drag_last.y) * 0.01f);
            g_app->bgfx_drag_last = cur;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONUP:
        if (g_app != nullptr) g_app->bgfx_dragging = false;
        ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED:
        // Capture can be taken away without a WM_LBUTTONUP ever arriving (an
        // alt-tab mid-drag, a modal dialog). Without this the drag flag stays
        // set and every later mouse move keeps spinning the model with no
        // button held.
        if (g_app != nullptr) g_app->bgfx_dragging = false;
        return 0;
    case WM_RBUTTONDOWN:
        // Right-click flips the model 180 deg about X, for the few that are not
        // stored standing along -Z as the rest of the archive's models are.
        if (g_app != nullptr) {
            float t[3];
            castlemist::gw2bgfxview::rotation_trim(t);
            castlemist::gw2bgfxview::set_rotation_trim(t[0] == 0.0f ? 180.0f : 0.0f, t[1], t[2]);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_MBUTTONDOWN:
        // Middle-click toggles the forced two-sided draw. It is on by default so
        // that orbiting under a model does not make its capes and skirts vanish
        // -- the runtime material word that tells the client which surfaces are
        // two-sided is not reconstructible from the archive yet, so the cull bits
        // would otherwise apply to geometry the game never culls. Off is the
        // literal 1:1 state word.
        castlemist::gw2bgfxview::set_force_two_sided(!castlemist::gw2bgfxview::force_two_sided());
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

LRESULT CALLBACK ModelWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (g_app && !g_app->model_dragging && pose_by_mouse(hwnd, msg, wparam, lparam)) return 0;
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        {
            FrameMeter meter(MeteredView::Model);
            castlemist::render::render();
        }
        EndPaint(hwnd, &ps);
        sync_anim_timer();
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_CTLCOLORSTATIC: {
        // The transform readout card (child of this surface): dark-on-light card.
        HDC dc = reinterpret_cast<HDC>(wparam);
        SetBkMode(dc, OPAQUE);
        SetTextColor(dc, kColText);
        SetBkColor(dc, kColCard);
        return reinterpret_cast<LRESULT>(theme_brush(kColCard));
    }
    case WM_MOUSEWHEEL: {
        if (g_app == nullptr) {
            break;
        }
        zoom_by_wheel(wheel_notches(wparam)); // wheel up -> closer
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONDOWN:
        SetCapture(hwnd);
        if (g_app != nullptr) {
            int mx = GET_X_LPARAM(lparam), my = GET_Y_LPARAM(lparam);
            // A gizmo handle under the cursor grabs the click (edit the object
            // transform); otherwise the drag orbits the camera as before.
            if (castlemist::render::gizmo_begin(mx, my)) {
                g_app->gizmo_dragging = true;
                update_gizmo_readout();
                InvalidateRect(hwnd, nullptr, FALSE);
            } else {
                g_app->model_dragging = true;
                g_app->model_drag_last = POINT{mx, my};
                g_app->model_down = POINT{mx, my};
            }
        }
        return 0;
    case WM_MOUSEMOVE:
        if (g_app != nullptr && g_app->gizmo_dragging) {
            castlemist::render::gizmo_update(GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam));
            update_gizmo_readout();
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (g_app != nullptr && g_app->model_dragging) {
            POINT cur{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
            // The model follows the cursor (model_view_input.h, shared with the tool previews).
            orbit_by_drag(g_app->model_drag_last, cur);
            g_app->model_drag_last = cur;
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (g_app != nullptr && castlemist::render::gizmo_mode() != castlemist::render::GizmoMode::None) {
            // Hover highlight of the gizmo handle under the cursor.
            int axis = castlemist::render::gizmo_pick(GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam));
            if (axis != g_app->gizmo_hover_axis) {
                g_app->gizmo_hover_axis = axis;
                castlemist::render::set_gizmo_hover(axis);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;
    case WM_LBUTTONUP:
        if (g_app != nullptr && g_app->gizmo_dragging) {
            castlemist::render::gizmo_end();
            g_app->gizmo_dragging = false;
            update_gizmo_readout();
            ReleaseCapture();
        } else if (g_app != nullptr && g_app->model_dragging) {
            g_app->model_dragging = false;
            ReleaseCapture();
            // Map mode: a click that didn't really drag picks the prop under the
            // cursor into the small inset preview (a drag is an orbit, not a pick).
            if (g_app->map_pick_enabled && castlemist::render::scene_active()) {
                int ux = GET_X_LPARAM(lparam), uy = GET_Y_LPARAM(lparam);
                if (std::abs(ux - g_app->model_down.x) < 5 && std::abs(uy - g_app->model_down.y) < 5) {
                    int m = castlemist::render::pick_scene_instance(ux, uy);
                    if (m >= 0) {
                        castlemist::render::set_scene_focus(m);
                        castlemist::render::set_show_focus(true);
                        InvalidateRect(hwnd, nullptr, FALSE);
                    }
                }
            }
        }
        return 0;
    case WM_CAPTURECHANGED:
        // Taken away with no WM_LBUTTONUP (BgfxWndProc says when): the drag ends where it is.
        if (g_app != nullptr) {
            g_app->model_dragging = false;
            if (g_app->gizmo_dragging) {
                g_app->gizmo_dragging = false;
                castlemist::render::gizmo_end();
                update_gizmo_readout();
            }
        }
        return 0;
    case WM_RBUTTONUP:
        // Right-click clears the map inset preview.
        if (g_app != nullptr && castlemist::render::scene_active() && castlemist::render::scene_focus() >= 0) {
            castlemist::render::set_scene_focus(-1);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONDBLCLK:
        reset_model_view();
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

std::wstring running_export_question() {
    if (unity_export_running())
        return L"A Unity export is still running.\n\nQuit anyway? Castlemist will stop Blender "
               L"and wait for any file updates to finish before closing.";
    if (world_export_running())
        return L"A world export is still running.\n\nQuit anyway? The export stops and its folder "
               L"is left incomplete (no manifest.json, or no .fbx files if Blender was converting).";
    if (skybox_export_running())
        return L"A skybox export is still running.\n\nQuit anyway? The export stops and its folder "
               L"is left marked incomplete: export it again.";
    if (const std::vector<ExportJobView> jobs = export_job_views(); !jobs.empty())
        return utf8_to_wide(jobs.front().title) +
               L" is still running.\n\nQuit anyway? The export stops and its files may be left incomplete: export it again.";
    return {};
}

void start_picture_view(HWND hwnd) {
    if (!castlemist::gfx::initialize(g_app->hwnd_preview))
        MessageBoxW(hwnd, L"Failed to initialize Direct3D 11. Image preview will be unavailable.", L"castlemist",
                    MB_ICONWARNING);
}

void start_model_view(HWND hwnd) {
    if (!castlemist::render::initialize(g_app->hwnd_model))
        MessageBoxW(hwnd, L"Failed to initialize Direct3D 11 for the model viewer. 3D preview will be unavailable.",
                    L"castlemist", MB_ICONWARNING);
    castlemist::render::set_grid_under_feet(true);   // models open standing up (home_view)
}

LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
    case WM_CREATE: {
        g_app = new AppState();
        g_app->hwnd_main = hwnd;
        g_app->embedded = g_start_embedded;
        // Embedded, the client is the preview pane alone: the info column takes a larger
        // share of it than of the whole classic window.
        if (g_app->embedded) g_app->info_width_ratio = 0.3;

        g_app->hwnd_search_edit =
            CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_SEARCH_EDIT)), g_hinstance, nullptr);
        g_app->hwnd_search_fileid_check = CreateWindowExW(
            0, L"BUTTON", L"By File ID", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 0, 0, 0, 0, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_SEARCH_FILEID_CHECK)), g_hinstance, nullptr);
        g_app->hwnd_search_button =
            CreateWindowExW(0, L"BUTTON", L"Search", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_SEARCH_BUTTON), g_hinstance, nullptr);
        g_app->hwnd_clear_button =
            CreateWindowExW(0, L"BUTTON", L"Clear", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_CLEAR_BUTTON), g_hinstance, nullptr);
        // Type/Container filter combos (hidden until an index DB is loaded).
        g_app->hwnd_filter_type = CreateWindowExW(
            0, L"COMBOBOX", L"", WS_CHILD | CBS_DROPDOWNLIST | WS_VSCROLL, 0, 0, 0, 0, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_FILTER_TYPE)), g_hinstance, nullptr);
        g_app->hwnd_filter_container = CreateWindowExW(
            0, L"COMBOBOX", L"", WS_CHILD | CBS_DROPDOWNLIST | WS_VSCROLL, 0, 0, 0, 0, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_FILTER_CONTAINER)), g_hinstance, nullptr);
        // "What does it actually contain" -- the container fourcc alone is too
        // coarse (see castlemist::db::ContentFilter). Own row: the labels are long.
        g_app->hwnd_filter_content = CreateWindowExW(
            0, L"COMBOBOX", L"", WS_CHILD | CBS_DROPDOWNLIST | WS_VSCROLL, 0, 0, 0, 0, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_FILTER_CONTENT)), g_hinstance, nullptr);
        // Release dating (asset_ages_ui.cpp): hidden until a complete index is open, then
        // disabled -- their one item says why -- until the dating data is built.
        g_app->hwnd_filter_era = CreateWindowExW(
            0, L"COMBOBOX", L"", WS_CHILD | CBS_DROPDOWNLIST | WS_VSCROLL, 0, 0, 0, 0, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_FILTER_ERA)), g_hinstance, nullptr);
        g_app->hwnd_filter_seen = CreateWindowExW(
            0, L"COMBOBOX", L"", WS_CHILD | CBS_DROPDOWNLIST | WS_VSCROLL, 0, 0, 0, 0, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_FILTER_SEEN)), g_hinstance, nullptr);

        g_app->hwnd_list = castlemist::mft::create(hwnd, g_hinstance, ID_LISTVIEW);
        castlemist::mft::set_selection_callback(g_app->hwnd_list, on_entry_selected);

        g_app->hwnd_split_list_middle =
            castlemist::ui::create_splitter(hwnd, g_hinstance, ID_SPLIT_LIST_MIDDLE, castlemist::ui::SplitOrientation::Vertical);
        castlemist::ui::set_drag_callback(g_app->hwnd_split_list_middle, [](int delta) {
            RECT rc;
            GetClientRect(g_app->hwnd_main, &rc);
            int client_w = rc.right - rc.left;
            if (client_w <= 0) {
                return;
            }
            g_app->list_width_ratio =
                std::clamp(g_app->list_width_ratio + static_cast<double>(delta) / client_w, 0.08, 0.6);
            request_relayout();  // one per input lull, not per mouse move
        });

        // cntc content-browser splitters (only visible in content mode): a vertical
        // one resizing the Types|Entries|Assets block vs the preview, and a
        // horizontal one resizing the Assets table vs the Types/Entries tables.
        g_app->hwnd_split_content =
            castlemist::ui::create_splitter(hwnd, g_hinstance, ID_SPLIT_CONTENT, castlemist::ui::SplitOrientation::Vertical);
        castlemist::ui::set_drag_callback(g_app->hwnd_split_content, [](int delta) {
            g_app->content_browser_w = std::clamp(g_app->content_browser_w + delta, 240, 1200);
            request_relayout();  // one per input lull, not per mouse move
        });
        g_app->hwnd_split_content_h =
            castlemist::ui::create_splitter(hwnd, g_hinstance, ID_SPLIT_CONTENT_H, castlemist::ui::SplitOrientation::Horizontal);
        castlemist::ui::set_drag_callback(g_app->hwnd_split_content_h, [](int delta) {
            RECT rc; GetClientRect(g_app->hwnd_main, &rc);
            int h = std::max(1, static_cast<int>(rc.bottom - rc.top));
            // Drag down (delta > 0) grows the top tables, shrinks the Assets table.
            g_app->content_assets_ratio =
                std::clamp(g_app->content_assets_ratio - static_cast<double>(delta) / h, 0.12, 0.80);
            request_relayout();  // one per input lull, not per mouse move
        });

        g_app->hwnd_tab = CreateWindowExW(0, WC_TABCONTROLW, L"", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd,
                                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_TAB)), g_hinstance, nullptr);
        {
            TCITEMW item{};
            item.mask = TCIF_TEXT;
            item.pszText = const_cast<wchar_t*>(L"Compressed");
            TabCtrl_InsertItem(g_app->hwnd_tab, 0, &item);
            item.pszText = const_cast<wchar_t*>(L"Decompressed");
            TabCtrl_InsertItem(g_app->hwnd_tab, 1, &item);
            item.pszText = const_cast<wchar_t*>(L"Structure");
            TabCtrl_InsertItem(g_app->hwnd_tab, 2, &item);
            item.pszText = const_cast<wchar_t*>(L"Preview");
            TabCtrl_InsertItem(g_app->hwnd_tab, 3, &item);
            TabCtrl_SetCurSel(g_app->hwnd_tab, static_cast<int>(MiddleTab::Preview));
        }

        // WS_CLIPCHILDREN so the subtitle overlay child survives the D3D present.
        g_app->hwnd_preview =
            CreateWindowExW(WS_EX_CLIENTEDGE, kPreviewClassName, L"",
                            WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 0, 0, hwnd, nullptr,
                            g_hinstance, nullptr);
        g_app->hwnd_zoom_in =
            CreateWindowExW(0, L"BUTTON", L"Zoom In", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_ZOOM_IN), g_hinstance, nullptr);
        g_app->hwnd_zoom_out =
            CreateWindowExW(0, L"BUTTON", L"Zoom Out", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_ZOOM_OUT), g_hinstance, nullptr);
        g_app->hwnd_rotate =
            CreateWindowExW(0, L"BUTTON", L"Rotate", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_ROTATE), g_hinstance, nullptr);
        g_app->hwnd_fit = CreateWindowExW(0, L"BUTTON", L"Fit", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd,
                                           reinterpret_cast<HMENU>(ID_FIT), g_hinstance, nullptr);
        // Alpha on/off: push-like checkbox. Checked (default) = composite over a
        // checkerboard honoring alpha; unchecked = show raw RGB, ignoring alpha.
        g_app->hwnd_alpha =
            CreateWindowExW(0, L"BUTTON", L"Alpha", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_ALPHA_TOGGLE), g_hinstance, nullptr);
        SendMessageW(g_app->hwnd_alpha, BM_SETCHECK, castlemist::gfx::alpha_aware() ? BST_CHECKED : BST_UNCHECKED, 0);
        // Channel view: one radio group of push buttons -- RGB, or one channel as greyscale.
        static const wchar_t* const kChannelLabels[5] = {L"RGB", L"R", L"G", L"B", L"A"};
        for (int c = 0; c < 5; ++c)
            g_app->hwnd_channel[c] = CreateWindowExW(
                0, L"BUTTON", kChannelLabels[c], WS_CHILD | BS_AUTORADIOBUTTON | BS_PUSHLIKE | (c == 0 ? WS_GROUP : 0),
                0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(ID_CHANNEL_RGB + c), g_hinstance, nullptr);
        SendMessageW(g_app->hwnd_channel[castlemist::gfx::channel()], BM_SETCHECK, BST_CHECKED, 0);
        // PIMG atlas extent: off (default) = the textured pages' rectangle; on = every
        // page, the solid filler border included. Kept for the session; toggling
        // re-composites the atlas on screen.
        g_app->hwnd_pimg_full =
            CreateWindowExW(0, L"BUTTON", L"Full atlas", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0,
                            hwnd, reinterpret_cast<HMENU>(ID_PIMG_FULL_ATLAS), g_hinstance, nullptr);
        SendMessageW(g_app->hwnd_pimg_full, BM_SETCHECK, pimg_full_atlas() ? BST_CHECKED : BST_UNCHECKED, 0);

        // Model preview surface (its own D3D device/swapchain) + mode buttons.
        g_app->hwnd_model = CreateWindowExW(WS_EX_CLIENTEDGE, kModelClassName, L"",
                                             WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN, 0, 0, 0, 0, hwnd, nullptr,
                                             g_hinstance, nullptr);
        // The "Game 1:1" surface sits beside it, hidden until the mode is
        // picked. Separate windows because bgfx creates its own D3D11 device
        // and cannot share the one castlemist::render already owns.
        if (castlemist::gw2bgfxview::available()) {
            g_app->hwnd_model_bgfx =
                CreateWindowExW(WS_EX_CLIENTEDGE, kBgfxClassName, L"",
                                 WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN, 0, 0, 0, 0, hwnd,
                                 nullptr, g_hinstance, nullptr);
            g_app->hwnd_mode_gw2bgfx =
                CreateWindowExW(0, L"BUTTON", L"Game 1:1", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE,
                                 0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(ID_MODE_GW2BGFX),
                                 g_hinstance, nullptr);
        }
        g_app->hwnd_mode_full =
            CreateWindowExW(0, L"BUTTON", L"Full", WS_CHILD, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_MODE_FULL), g_hinstance, nullptr);
        g_app->hwnd_mode_plain =
            CreateWindowExW(0, L"BUTTON", L"Plain", WS_CHILD, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_MODE_PLAIN), g_hinstance, nullptr);
        g_app->hwnd_mode_wire =
            CreateWindowExW(0, L"BUTTON", L"Wireframe", WS_CHILD, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_MODE_WIRE), g_hinstance, nullptr);
        // Real game shaders (bgfx DXBC from each material's AMAT package).
        g_app->hwnd_mode_shader =
            CreateWindowExW(0, L"BUTTON", L"Shader", WS_CHILD, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_MODE_SHADER), g_hinstance, nullptr);
        g_app->hwnd_model_reset =
            CreateWindowExW(0, L"BUTTON", L"Reset", WS_CHILD, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_MODEL_RESET), g_hinstance, nullptr);
        // Skeleton on/off: a push-like checkbox so the button stays lit while on.
        g_app->hwnd_skel_toggle =
            CreateWindowExW(0, L"BUTTON", L"Skeleton", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_MODE_SKEL), g_hinstance, nullptr);
        // Animation clip selector + play/pause (populated per model).
        g_app->hwnd_anim_combo =
            CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | CBS_DROPDOWNLIST | WS_VSCROLL, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_ANIM_COMBO), g_hinstance, nullptr);
        g_app->hwnd_anim_play =
            CreateWindowExW(0, L"BUTTON", L"Play", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_ANIM_PLAY), g_hinstance, nullptr);
        // The selected clip's playhead: drag to scrub (pauses playback), follows playback
        // otherwise; "t / duration s" beside it. Disabled while no clip is selected.
        g_app->hwnd_anim_seek =
            CreateWindowExW(0, TRACKBAR_CLASSW, L"", WS_CHILD | TBS_HORZ | TBS_NOTICKS, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_ANIM_SEEK), g_hinstance, nullptr);
        SendMessageW(g_app->hwnd_anim_seek, TBM_SETRANGE, TRUE, MAKELPARAM(0, kAnimSeekMax));
        SendMessageW(g_app->hwnd_anim_seek, TBM_SETPOS, TRUE, 0);
        EnableWindow(g_app->hwnd_anim_seek, FALSE);
        g_app->hwnd_anim_time =
            CreateWindowExW(0, L"STATIC", L"0.00 / 0.00 s", WS_CHILD | SS_LEFT | SS_CENTERIMAGE, 0, 0, 0, 0, hwnd,
                             nullptr, g_hinstance, nullptr);
        // Texture resolution: full-res (default, checked) vs the reduced half-size
        // sibling. Toggling reloads the current model with the chosen resolution.
        g_app->hwnd_tex_fullres =
            CreateWindowExW(0, L"BUTTON", L"Full-res tex", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_TEX_FULLRES), g_hinstance, nullptr);
        SendMessageW(g_app->hwnd_tex_fullres, BM_SETCHECK, BST_CHECKED, 0);
        // Armor dye channels (the rebuilt atlas is re-baked in place).
        g_app->hwnd_armor_dyes =
            CreateWindowExW(0, L"BUTTON", L"Dyes", WS_CHILD, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_ARMOR_DYES), g_hinstance, nullptr);
        // Game-shader material editor (swap / configure the model's materials live).
        g_app->hwnd_materials =
            CreateWindowExW(0, L"BUTTON", L"Materials", WS_CHILD, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_MATERIALS), g_hinstance, nullptr);
        // Light pre-pass toggle (Shader mode): real deferred directional lighting
        // vs the flat light-buffer stand-in. Defaults ON to match the renderer.
        g_app->hwnd_light_toggle =
            CreateWindowExW(0, L"BUTTON", L"Light", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_LIGHT_PREPASS), g_hinstance, nullptr);
        SendMessageW(g_app->hwnd_light_toggle, BM_SETCHECK,
                     castlemist::render::lightprepass() ? BST_CHECKED : BST_UNCHECKED, 0);
        g_app->hwnd_effects_toggle =
            CreateWindowExW(0, L"BUTTON", L"Effects", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_EFFECTS_TOGGLE), g_hinstance, nullptr);
        SendMessageW(g_app->hwnd_effects_toggle, BM_SETCHECK,
                     castlemist::render::show_effects() ? BST_CHECKED : BST_UNCHECKED, 0);
        // Live cloth simulation on/off (push-like; shown only when the model can
        // be simulated). Drapes the mesh from its pinned top band under gravity.
        g_app->hwnd_cloth_toggle =
            CreateWindowExW(0, L"BUTTON", L"Cloth", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_CLOTH_TOGGLE), g_hinstance, nullptr);
        // Model light-intensity slider (Full/Plain reconstruction): 0.0 .. 3.0, so a
        // dark model can be lifted / a bright one dimmed. The multi-directional env
        // light keeps every orientation readable; this scales its overall level.
        g_app->hwnd_light_label =
            CreateWindowExW(0, L"STATIC", L"Light", WS_CHILD | SS_LEFT, 0, 0, 0, 0, hwnd, nullptr, g_hinstance,
                            nullptr);
        g_app->hwnd_light_slider =
            CreateWindowExW(0, TRACKBAR_CLASSW, L"", WS_CHILD | TBS_HORZ | TBS_NOTICKS, 0, 0, 0, 0, hwnd,
                            reinterpret_cast<HMENU>(ID_LIGHT_SLIDER), g_hinstance, nullptr);
        SendMessageW(g_app->hwnd_light_slider, TBM_SETRANGE, TRUE, MAKELPARAM(0, 300));
        SendMessageW(g_app->hwnd_light_slider, TBM_SETPOS, TRUE,
                     static_cast<LPARAM>(castlemist::render::light_intensity() * 100.0f));
        // Headlight controls: a "Follow cam" toggle (light stays behind the camera so
        // the model never darkens as you orbit) + an angle slider that swings the
        // light from directly behind the camera (bright front) to grazing (darker).
        g_app->hwnd_light_follow =
            CreateWindowExW(0, L"BUTTON", L"Follow cam", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_LIGHT_FOLLOW), g_hinstance, nullptr);
        SendMessageW(g_app->hwnd_light_follow, BM_SETCHECK, castlemist::render::light_follow() ? BST_CHECKED : BST_UNCHECKED, 0);
        g_app->hwnd_light_angle =
            CreateWindowExW(0, TRACKBAR_CLASSW, L"", WS_CHILD | TBS_HORZ | TBS_NOTICKS, 0, 0, 0, 0, hwnd,
                            reinterpret_cast<HMENU>(ID_LIGHT_ANGLE), g_hinstance, nullptr);
        SendMessageW(g_app->hwnd_light_angle, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
        SendMessageW(g_app->hwnd_light_angle, TBM_SETPOS, TRUE,
                     static_cast<LPARAM>(castlemist::render::light_angle() * 100.0f));
        // The turn and height of the game's own light, in Game 1:1 and the Shader view, and back.
        g_app->hwnd_rig_turn =
            CreateWindowExW(0, TRACKBAR_CLASSW, L"", WS_CHILD | TBS_HORZ | TBS_NOTICKS, 0, 0, 0, 0, hwnd,
                            reinterpret_cast<HMENU>(ID_RIG_TURN), g_hinstance, nullptr);
        SendMessageW(g_app->hwnd_rig_turn, TBM_SETRANGE, TRUE, MAKELPARAM(0, 360));
        SendMessageW(g_app->hwnd_rig_turn, TBM_SETPOS, TRUE, 180);
        g_app->hwnd_rig_height =
            CreateWindowExW(0, TRACKBAR_CLASSW, L"", WS_CHILD | TBS_HORZ | TBS_NOTICKS, 0, 0, 0, 0, hwnd,
                            reinterpret_cast<HMENU>(ID_RIG_HEIGHT), g_hinstance, nullptr);
        SendMessageW(g_app->hwnd_rig_height, TBM_SETRANGE, TRUE, MAKELPARAM(0, 180));
        SendMessageW(g_app->hwnd_rig_height, TBM_SETPOS, TRUE, 90);
        g_app->hwnd_rig_reset =
            CreateWindowExW(0, L"BUTTON", L"Game light", WS_CHILD, 0, 0, 0, 0, hwnd,
                            reinterpret_cast<HMENU>(ID_RIG_RESET), g_hinstance, nullptr);
        // "GW2 rig": light a lone skin with the game's own Equipment-Preview light
        // rig (8-light studio table read out of the client, verified against a
        // capture) instead of our calibrated daylight stand-in. On by default.
        g_app->hwnd_light_gw2rig =
            CreateWindowExW(0, L"BUTTON", L"GW2 rig", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                            reinterpret_cast<HMENU>(ID_LIGHT_GW2RIG), g_hinstance, nullptr);
        SendMessageW(g_app->hwnd_light_gw2rig, BM_SETCHECK,
                     castlemist::render::preview_rig() ? BST_CHECKED : BST_UNCHECKED, 0);
        // LOD + texture-size controls (single model, second toolbar row): pick the
        // target submesh ("All" = overall), its LOD level, and full/reduced texture.
        g_app->hwnd_submesh_combo =
            CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | CBS_DROPDOWNLIST | WS_VSCROLL, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_SUBMESH_COMBO), g_hinstance, nullptr);
        g_app->hwnd_lod_combo =
            CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | CBS_DROPDOWNLIST | WS_VSCROLL, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_LOD_COMBO), g_hinstance, nullptr);
        g_app->hwnd_tex_reduced =
            CreateWindowExW(0, L"BUTTON", L"Reduced tex", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_TEX_REDUCED), g_hinstance, nullptr);
        // Every LOD level at once, in a row (the LOD combo's order, left to right).
        g_app->hwnd_lod_side =
            CreateWindowExW(0, L"BUTTON", L"Side by side", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_LOD_SIDE_BY_SIDE), g_hinstance, nullptr);
        SendMessageW(g_app->hwnd_lod_side, BM_SETCHECK,
                     castlemist::render::lod_side_by_side() ? BST_CHECKED : BST_UNCHECKED, 0);
        // The "Colour by" debug view (castlemist/render/model_renderer.h, set_color_by), in
        // ColorBy order. Off until picked; it stays on across models.
        g_app->hwnd_color_by =
            CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | CBS_DROPDOWNLIST | WS_VSCROLL, 0, 0, 0, 0, hwnd,
                            reinterpret_cast<HMENU>(ID_COLOR_BY), g_hinstance, nullptr);
        for (const wchar_t* item : {L"Color: shading", L"Color by submesh", L"Color by material", L"Color by UV island",
                                    L"Normal map", L"World normals"})
            SendMessageW(g_app->hwnd_color_by, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item));
        SendMessageW(g_app->hwnd_color_by, CB_SETCURSEL, static_cast<WPARAM>(castlemist::render::color_by()), 0);
        // The Shader view's alpha cutoff (set_alpha_cutoff) and the way back to the material's own.
        g_app->hwnd_alpha_cutoff =
            CreateWindowExW(0, TRACKBAR_CLASSW, L"", WS_CHILD | TBS_HORZ | TBS_NOTICKS, 0, 0, 0, 0, hwnd,
                            reinterpret_cast<HMENU>(ID_ALPHA_CUTOFF), g_hinstance, nullptr);
        SendMessageW(g_app->hwnd_alpha_cutoff, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
        g_app->hwnd_alpha_cutoff_reset =
            CreateWindowExW(0, L"BUTTON", L"Own cutoff", WS_CHILD, 0, 0, 0, 0, hwnd,
                            reinterpret_cast<HMENU>(ID_ALPHA_CUTOFF_RESET), g_hinstance, nullptr);
        update_cutoff_state();
        update_light_state();
        // Hover help for the main window's buttons (only "Side by side" has any yet).
        g_app->hwnd_tooltip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr,
                                              WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, CW_USEDEFAULT, CW_USEDEFAULT,
                                              CW_USEDEFAULT, CW_USEDEFAULT, hwnd, nullptr, g_hinstance, nullptr);
        if (g_app->hwnd_tooltip) {
            SendMessageW(g_app->hwnd_tooltip, TTM_SETMAXTIPWIDTH, 0, 360);
            SendMessageW(g_app->hwnd_tooltip, TTM_SETDELAYTIME, TTDT_AUTOPOP, 20000);
        }
        add_tooltip(g_app->hwnd_anim_seek,
                    L"Scrub the selected clip: drag to any time (this pauses playback); it follows the clip "
                    L"while it plays. Off while no clip is selected.");
        // The Submesh combo's help follows its selection (update_submesh_tooltip): the
        // selected submesh's label and its mesh name in full.
        add_tooltip(g_app->hwnd_submesh_combo, submesh_combo_hint().c_str());
        add_tooltip(g_app->hwnd_lod_side,
                    L"Side by side: shows every LOD level of this model at once, in a row - the most detailed "
                    L"(LOD 0) on the left, then each lower level, then any far stand-in. Compare them to see "
                    L"what each level drops. The status bar names the copies left to right.\n"
                    L"Off for a model with one level, or whose levels all draw the same triangles; "
                    L"off again when you open another model.");
        add_tooltip(g_app->hwnd_color_by,
                    L"Color by: draws each submesh, material or UV island in its own flat color instead of "
                    L"its shading, in any display mode, to see where one ends and the next begins. A mirrored "
                    L"UV half is an island of its own. The shell's Inspect panel lists what each color is. "
                    L"Normal map shows each material's normal map on the model; World normals shows which way "
                    L"each spot faces with it applied. "
                    L"Not on the Game 1:1 surface.");
        add_tooltip(g_app->hwnd_pimg_full,
                    L"Full atlas: draws every page of this paged-image atlas, including the solid-color "
                    L"pages around its textured part (a filler border in some atlases), so the picture gets "
                    L"smaller. Off: the preview is cropped to the textured pages, and the info panel counts the "
                    L"pages left out. Stays as set until you close castlemist.");
        add_tooltip(g_app->hwnd_filter_era,
                    L"Release era: ESTIMATED from the lowest fileId routed to each asset (marked \"~\"), "
                    L"not a release date. Lists the assets of one era, or those with no estimate.");
        add_tooltip(g_app->hwnd_filter_seen,
                    L"First seen, from this install's own history: lists the assets that first appeared "
                    L"in the latest update it recorded. \"+ reuse\" also lists new fileIds whose bytes "
                    L"already existed in the previous revision. Needs at least one recorded update after "
                    L"the baseline.");
        // Opens a popup showing the UV0 wireframe of whichever submesh the combo
        // above has selected -- for cross-referencing against Blender's UV editor
        // when an export's textures don't look like castlemist's own preview.
        g_app->hwnd_uv_map_btn =
            CreateWindowExW(0, L"BUTTON", L"UV Map", WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_UV_MAP_BTN), g_hinstance, nullptr);
        // Blender-style transform gizmo: Move / Rotate / Scale mode buttons (push-
        // like radio group), a Grid toggle, and a Reset. Move is the default mode.
        g_app->hwnd_gizmo_move =
            CreateWindowExW(0, L"BUTTON", L"Move", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_GIZMO_MOVE), g_hinstance, nullptr);
        g_app->hwnd_gizmo_rotate =
            CreateWindowExW(0, L"BUTTON", L"Rotate", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_GIZMO_ROTATE), g_hinstance, nullptr);
        g_app->hwnd_gizmo_scale =
            CreateWindowExW(0, L"BUTTON", L"Scale", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_GIZMO_SCALE), g_hinstance, nullptr);
        g_app->hwnd_gizmo_grid =
            CreateWindowExW(0, L"BUTTON", L"Grid", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_GIZMO_GRID), g_hinstance, nullptr);
        g_app->hwnd_gizmo_reset =
            CreateWindowExW(0, L"BUTTON", L"Reset XF", WS_CHILD, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_GIZMO_RESET), g_hinstance, nullptr);
        // Toggle for the per-submesh texture panel in the bottom-right column.
        g_app->hwnd_tex_panel =
            CreateWindowExW(0, L"BUTTON", L"Textures", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_TEX_PANEL), g_hinstance, nullptr);
        SendMessageW(g_app->hwnd_gizmo_move, BM_SETCHECK,
                     castlemist::render::gizmo_mode() == castlemist::render::GizmoMode::Translate ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(g_app->hwnd_gizmo_rotate, BM_SETCHECK,
                     castlemist::render::gizmo_mode() == castlemist::render::GizmoMode::Rotate ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(g_app->hwnd_gizmo_scale, BM_SETCHECK,
                     castlemist::render::gizmo_mode() == castlemist::render::GizmoMode::Scale ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(g_app->hwnd_gizmo_grid, BM_SETCHECK, castlemist::render::show_grid() ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(g_app->hwnd_tex_panel, BM_SETCHECK, g_app->show_tex_panel ? BST_CHECKED : BST_UNCHECKED, 0);
        // Transform readout overlay: a child of the 3D surface itself so the DXGI
        // present (blt, DISCARD) is clipped around it (parent has WS_CLIPCHILDREN)
        // and it composites reliably at the surface top-left. Fixed at (10,8).
        g_app->hwnd_gizmo_readout =
            CreateWindowExW(0, L"STATIC", L"", WS_CHILD | SS_LEFT, 10, 8, 214, 92, g_app->hwnd_model, nullptr,
                            g_hinstance, nullptr);
        // Audio playback controls (shown only for ASND/audio entries).
        g_app->hwnd_audio_play =
            CreateWindowExW(0, L"BUTTON", L"▶ Play", WS_CHILD, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_AUDIO_PLAY), g_hinstance, nullptr);
        g_app->hwnd_audio_stop =
            CreateWindowExW(0, L"BUTTON", L"■ Stop", WS_CHILD, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_AUDIO_STOP), g_hinstance, nullptr);
        g_app->hwnd_audio_combo =
            CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | CBS_DROPDOWNLIST | WS_VSCROLL, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_AUDIO_COMBO), g_hinstance, nullptr);
        // Playback position / seek trackbar + a "m:ss / m:ss" time readout.
        g_app->hwnd_audio_seek =
            CreateWindowExW(0, TRACKBAR_CLASSW, L"", WS_CHILD | TBS_HORZ | TBS_NOTICKS, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_AUDIO_SEEK), g_hinstance, nullptr);
        SendMessageW(g_app->hwnd_audio_seek, TBM_SETRANGE, TRUE, MAKELPARAM(0, kAudioSeekMax));
        SendMessageW(g_app->hwnd_audio_seek, TBM_SETPOS, TRUE, 0);
        g_app->hwnd_audio_time =
            CreateWindowExW(0, L"STATIC", L"0:00 / 0:00", WS_CHILD | SS_LEFT | SS_CENTERIMAGE, 0, 0, 0, 0, hwnd,
                             nullptr, g_hinstance, nullptr);
        // Bink video transport (shown only for KB2*/BIK* cinematic entries).
        g_app->hwnd_video_play =
            CreateWindowExW(0, L"BUTTON", L"▶ Play", WS_CHILD, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_VIDEO_PLAY), g_hinstance, nullptr);
        g_app->hwnd_video_stop =
            CreateWindowExW(0, L"BUTTON", L"■ Stop", WS_CHILD, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_VIDEO_STOP), g_hinstance, nullptr);
        g_app->hwnd_video_loop =
            CreateWindowExW(0, L"BUTTON", L"Loop", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_VIDEO_LOOP), g_hinstance, nullptr);
        g_app->hwnd_video_mute =
            CreateWindowExW(0, L"BUTTON", L"Mute", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_VIDEO_MUTE), g_hinstance, nullptr);
        g_app->hwnd_video_seek =
            CreateWindowExW(0, TRACKBAR_CLASSW, L"", WS_CHILD | TBS_HORZ | TBS_NOTICKS, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_VIDEO_SEEK), g_hinstance, nullptr);
        SendMessageW(g_app->hwnd_video_seek, TBM_SETRANGE, TRUE, MAKELPARAM(0, kVideoSeekMax));
        g_app->hwnd_video_volume =
            CreateWindowExW(0, TRACKBAR_CLASSW, L"", WS_CHILD | TBS_HORZ | TBS_NOTICKS, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_VIDEO_VOLUME), g_hinstance, nullptr);
        SendMessageW(g_app->hwnd_video_volume, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
        SendMessageW(g_app->hwnd_video_volume, TBM_SETPOS, TRUE, castlemist::vid::volume());
        g_app->hwnd_video_time =
            CreateWindowExW(0, L"STATIC", L"0:00 / 0:00", WS_CHILD | SS_LEFT | SS_CENTERIMAGE, 0, 0, 0, 0, hwnd,
                             nullptr, g_hinstance, nullptr);
        g_app->hwnd_video_track =
            CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | CBS_DROPDOWNLIST | WS_VSCROLL, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_VIDEO_TRACK), g_hinstance, nullptr);
        g_app->hwnd_video_subs =
            CreateWindowExW(0, L"BUTTON", L"Subs", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_VIDEO_SUBS), g_hinstance, nullptr);
        g_app->hwnd_video_clip =
            CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | CBS_DROPDOWNLIST | WS_VSCROLL, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_VIDEO_CLIP), g_hinstance, nullptr);
        // Subtitle band: a child of the D3D surface, so the DXGI present (blt,
        // DISCARD) is clipped around it -- the same trick the gizmo readout uses
        // over the model surface.
        g_app->hwnd_video_subtitle =
            CreateWindowExW(0, L"STATIC", L"", WS_CHILD | SS_CENTER | SS_NOPREFIX, 0, 0, 0, 0,
                            g_app->hwnd_preview, nullptr, g_hinstance, nullptr);
        {
            static HFONT font = CreateFontW(-20, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                            DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
            SendMessageW(g_app->hwnd_video_subtitle, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
        }
        // Map layer toggles (shown only for map/mapc entries).
        g_app->hwnd_layer_prop =
            CreateWindowExW(0, L"BUTTON", L"Props", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_LAYER_PROP), g_hinstance, nullptr);
        g_app->hwnd_layer_zone =
            CreateWindowExW(0, L"BUTTON", L"Zones", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_LAYER_ZONE), g_hinstance, nullptr);
        g_app->hwnd_layer_coll =
            CreateWindowExW(0, L"BUTTON", L"Collision", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_LAYER_COLL), g_hinstance, nullptr);
        g_app->hwnd_layer_terrain =
            CreateWindowExW(0, L"BUTTON", L"Terrain", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_LAYER_TERRAIN), g_hinstance, nullptr);
        SendMessageW(g_app->hwnd_layer_terrain, BM_SETCHECK, BST_CHECKED, 0);
        g_app->hwnd_layer_water =
            CreateWindowExW(0, L"BUTTON", L"Water", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_LAYER_WATER), g_hinstance, nullptr);
        SendMessageW(g_app->hwnd_layer_water, BM_SETCHECK, BST_CHECKED, 0);
        g_app->hwnd_layer_navmesh =
            CreateWindowExW(0, L"BUTTON", L"NavMesh", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_LAYER_NAVMESH), g_hinstance, nullptr);
        // "Map": with a map and a model both loaded, which one owns the surface.
        g_app->hwnd_show_map =
            CreateWindowExW(0, L"BUTTON", L"Map", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_SHOW_MAP), g_hinstance, nullptr);
        // Map: toggle the small inset preview of the prop clicked in the scene.
        g_app->hwnd_map_preview =
            CreateWindowExW(0, L"BUTTON", L"Preview", WS_CHILD | BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(ID_MAP_PREVIEW), g_hinstance, nullptr);
        SendMessageW(g_app->hwnd_map_preview, BM_SETCHECK, BST_CHECKED, 0);

        // Text / strs preview (read-only, both scrollbars for code/markup).
        g_app->hwnd_text_preview = CreateWindowExW(
            WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | ES_AUTOHSCROLL, 0, 0,
            0, 0, hwnd, nullptr, g_hinstance, nullptr);
        // STAR star field: its own toolbar and map (star_view.cpp), hidden until a STAR entry shows.
        g_app->hwnd_star_view = star_view_create(hwnd);
        // cntc content browser = three sortable report-view tables:
        //   Types (name | count) | Entries (id | assets)   -- side by side, top
        //   Assets (# | fileId | kind)                     -- stacked below them
        // Click a column header to sort by it; each row's lParam holds a stable
        // backing-vector index so selection/sort stay in sync (see the WM_NOTIFY
        // and content_lv_compare handlers).
        const DWORD lv_style = WS_CHILD | WS_VSCROLL | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS;
        const DWORD lv_ex = LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER;
        g_app->hwnd_content_list = CreateWindowExW(
            WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"", lv_style, 0, 0, 0, 0, hwnd,
            reinterpret_cast<HMENU>(ID_CONTENT_LIST), g_hinstance, nullptr);
        g_app->hwnd_content_child = CreateWindowExW(
            WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"", lv_style, 0, 0, 0, 0, hwnd,
            reinterpret_cast<HMENU>(ID_CONTENT_CHILD), g_hinstance, nullptr);
        g_app->hwnd_content_asset_list = CreateWindowExW(
            WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"", lv_style, 0, 0, 0, 0, hwnd,
            reinterpret_cast<HMENU>(ID_CONTENT_ASSET_LIST), g_hinstance, nullptr);
        ListView_SetExtendedListViewStyle(g_app->hwnd_content_list, lv_ex);
        ListView_SetExtendedListViewStyle(g_app->hwnd_content_child, lv_ex);
        ListView_SetExtendedListViewStyle(g_app->hwnd_content_asset_list, lv_ex);
        lv_add_col(g_app->hwnd_content_list, 0, L"Type", 112);
        lv_add_col(g_app->hwnd_content_list, 1, L"Count", 55);
        lv_add_col(g_app->hwnd_content_child, 0, L"Id", 80);
        lv_add_col(g_app->hwnd_content_child, 1, L"Name", 200);
        lv_add_col(g_app->hwnd_content_child, 2, L"Assets", 50);
        lv_add_col(g_app->hwnd_content_child, 3, L"Slug (id)", 110);
        lv_add_col(g_app->hwnd_content_child, 4, L"Labels", 320);
        lv_add_col(g_app->hwnd_content_child, 5, L"API id", 70);  // the chat-link / API id (+40); Id is the internal uid
        lv_add_col(g_app->hwnd_content_asset_list, 0, L"#", 36);
        lv_add_col(g_app->hwnd_content_asset_list, 1, L"FileId", 90);
        lv_add_col(g_app->hwnd_content_asset_list, 2, L"Kind", 110);
        // strs string table -> its own report table (one row per string record).
        g_app->hwnd_strs_list = CreateWindowExW(
            WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"", lv_style, 0, 0, 0, 0, hwnd,
            reinterpret_cast<HMENU>(ID_STRS_LIST), g_hinstance, nullptr);
        ListView_SetExtendedListViewStyle(g_app->hwnd_strs_list, lv_ex);
        lv_add_col(g_app->hwnd_strs_list, 0, L"#", 60);
        lv_add_col(g_app->hwnd_strs_list, 1, L"textId", 80);
        lv_add_col(g_app->hwnd_strs_list, 2, L"Encoding", 130);
        lv_add_col(g_app->hwnd_strs_list, 3, L"Bytes", 60);
        lv_add_col(g_app->hwnd_strs_list, 4, L"Text", 900);
        {
            static HFONT text_font = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                                  OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                                                  FIXED_PITCH | FF_MODERN, L"Consolas");
            SendMessageW(g_app->hwnd_text_preview, WM_SETFONT, reinterpret_cast<WPARAM>(text_font), TRUE);
            SendMessageW(g_app->hwnd_text_preview, EM_SETLIMITTEXT, 0, 0);
            SendMessageW(g_app->hwnd_content_list, WM_SETFONT, reinterpret_cast<WPARAM>(text_font), TRUE);
            SendMessageW(g_app->hwnd_content_child, WM_SETFONT, reinterpret_cast<WPARAM>(text_font), TRUE);
            SendMessageW(g_app->hwnd_content_asset_list, WM_SETFONT, reinterpret_cast<WPARAM>(text_font), TRUE);
            SendMessageW(g_app->hwnd_strs_list, WM_SETFONT, reinterpret_cast<WPARAM>(text_font), TRUE);
        }

        g_app->hwnd_hex_before = castlemist::hex::create(hwnd, g_hinstance, ID_HEX_BEFORE, 0, 0, 0, 0);
        g_app->hwnd_hex_after = castlemist::hex::create(hwnd, g_hinstance, ID_HEX_AFTER, 0, 0, 0, 0);

        // "Structure" tab: JSON-struct-template-driven parsed field tree, right
        // after the two hex panels -- see struct_tree.h / BinaryParser.
        // A small toolbar row above the tree lists every chunk actually found
        // inside the CURRENT entry's own packfile (id/offset + fourcc + name --
        // see populate_struct_container_combo()) so picking one jumps straight
        // to that node in the tree below, instead of scrolling/expanding by hand.
        g_app->hwnd_struct_container_label =
            CreateWindowExW(0, L"STATIC", L"Chunk:", WS_CHILD | WS_VISIBLE | SS_LEFT, 0, 0, 0, 0, hwnd,
                             nullptr, g_hinstance, nullptr);
        g_app->hwnd_struct_container_combo = CreateWindowExW(
            0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL, 0, 0, 0, 0, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_STRUCT_CONTAINER_COMBO)), g_hinstance, nullptr);
        g_app->hwnd_struct_tree =
            castlemist::structtree::create(hwnd, g_hinstance, ID_STRUCT_TREE, 0, 0, 0, 0);

        g_app->hwnd_split_middle_info =
            castlemist::ui::create_splitter(hwnd, g_hinstance, ID_SPLIT_MIDDLE_INFO, castlemist::ui::SplitOrientation::Vertical);
        castlemist::ui::set_drag_callback(g_app->hwnd_split_middle_info, [](int delta) {
            RECT rc;
            GetClientRect(g_app->hwnd_main, &rc);
            int client_w = rc.right - rc.left;
            if (client_w <= 0) {
                return;
            }
            g_app->info_width_ratio =
                std::clamp(g_app->info_width_ratio - static_cast<double>(delta) / client_w, 0.08, 0.6);
            request_relayout();  // one per input lull, not per mouse move
        });

        g_app->hwnd_info = castlemist::info::create(hwnd, g_hinstance, ID_INFO_PANEL);

        // Bottom of the right column: the per-submesh texture panel, with a
        // horizontal splitter against the info panel. Both stay hidden unless a
        // model preview with resolvable textures is up (see layout_children).
        g_app->hwnd_split_info_tex =
            castlemist::ui::create_splitter(hwnd, g_hinstance, ID_SPLIT_INFO_TEX, castlemist::ui::SplitOrientation::Horizontal);
        castlemist::ui::set_drag_callback(g_app->hwnd_split_info_tex, [](int delta) {
            RECT rc;
            GetClientRect(g_app->hwnd_main, &rc);
            int h = std::max(1, static_cast<int>(rc.bottom - rc.top));
            // Drag down (delta > 0) grows the info panel and shrinks the textures.
            g_app->tex_panel_ratio =
                std::clamp(g_app->tex_panel_ratio - static_cast<double>(delta) / h, 0.15, 0.85);
            request_relayout();  // one per input lull, not per mouse move
        });
        g_app->hwnd_tex_info = castlemist::texpanel::create(hwnd, g_hinstance, ID_TEX_INFO);
        // Double-clicking a texture row reveals that entry in the MFT list, so the
        // panel is a way *into* a texture, not just a readout about it.
        castlemist::texpanel::set_activate_callback(g_app->hwnd_tex_info,
                                           [](uint32_t fileId, uint32_t) { cl_open_fid(fileId); });
        castlemist::texpanel::set_save_callback(g_app->hwnd_tex_info,
                                       [hwnd](uint32_t fileId, uint32_t) { do_save_model_texture(hwnd, fileId); });

        g_app->hwnd_status_label =
            CreateWindowExW(0, L"STATIC", L"Ready", WS_CHILD | WS_VISIBLE | SS_LEFTNOWORDWRAP, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_STATUS_LABEL)), g_hinstance, nullptr);
        g_app->hwnd_progress =
            CreateWindowExW(0, PROGRESS_CLASSW, L"", WS_CHILD | PBS_MARQUEE, 0, 0, 0, 0, hwnd,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_PROGRESS)), g_hinstance, nullptr);
        // Right end of the status band: whether the files exports read are current.
        // SS_NOTIFY makes the label clickable (STN_CLICKED opens the Data status window).
        g_app->hwnd_data_badge =
            CreateWindowExW(0, L"STATIC", L"Data: checking...", WS_CHILD | WS_VISIBLE | SS_RIGHT | SS_NOTIFY, 0, 0,
                             0, 0, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_DATA_BADGE)), g_hinstance,
                             nullptr);
        SetTimer(hwnd, TIMER_DATA_STATUS, kDataStatusPollMs, nullptr);
        SetTimer(hwnd, TIMER_LOST_VIEWS, kLostViewsMs, nullptr);

        // The browser shell makes the two views next, one at a time (shell::start_core_view).
        if (!g_app->embedded) {
            start_picture_view(hwnd);
            start_model_view(hwnd);
        }
        // The struct template (gw2_packfile.json) is no longer auto-loaded here:
        // it's a multi-megabyte JSON parse that used to run synchronously on
        // every startup whether or not the user ever opens the Structure tab or
        // a model/map entry. It's now loaded lazily, on the first entry/panel
        // that actually needs it, via castlemist::tpl::get_or_auto_load() --
        // see populate_struct_tree() and entry_extractor.cpp. File -> Load
        // Struct JSON... (do_load_template) still loads it eagerly on demand.
        try_autoload_keys();
        // NB: the gw2_index.db auto-load runs from WinMain after the window is shown
        // (not here) -- it loads the .dat MFT synchronously and must not run inside
        // WM_CREATE, where an exception would abort window creation.

        // Apply the modern Segoe UI shell font to every control at once.
        ensure_ui_fonts();
        EnumChildWindows(hwnd, apply_font_cb, reinterpret_cast<LPARAM>(g_ui_font));
        return 0;
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(wparam);
        HWND ctl = reinterpret_cast<HWND>(lparam);
        SetBkMode(dc, OPAQUE);
        if (g_app && ctl == g_app->hwnd_gizmo_readout) {
            SetTextColor(dc, kColText);
            SetBkColor(dc, kColCard);
            return reinterpret_cast<LRESULT>(theme_brush(kColCard));
        }
        if (g_app && ctl == g_app->hwnd_data_badge) {
            SetTextColor(dc, data_badge_colour());
            SetBkColor(dc, kColBand);
            return reinterpret_cast<LRESULT>(theme_brush(kColBand));
        }
        if (g_app && ctl == g_app->hwnd_status_label) {
            SetTextColor(dc, kColSubtle);
            SetBkColor(dc, kColBand);
            return reinterpret_cast<LRESULT>(theme_brush(kColBand));
        }
        SetTextColor(dc, kColText);
        SetBkColor(dc, kColBg);
        return reinterpret_cast<LRESULT>(theme_brush(kColBg));
    }
    case WM_CTLCOLOREDIT: {
        HDC dc = reinterpret_cast<HDC>(wparam);
        SetTextColor(dc, kColText);
        SetBkColor(dc, kColPanel);
        return reinterpret_cast<LRESULT>(theme_brush(kColPanel));
    }
    case WM_CTLCOLORLISTBOX: {
        HDC dc = reinterpret_cast<HDC>(wparam);
        SetTextColor(dc, kColText);
        SetBkColor(dc, kColPanel);
        return reinterpret_cast<LRESULT>(theme_brush(kColPanel));
    }
    case WM_CTLCOLORBTN: {
        HDC dc = reinterpret_cast<HDC>(wparam);
        SetBkColor(dc, kColBg);
        return reinterpret_cast<LRESULT>(theme_brush(kColBg));
    }
    case WM_SIZE:
        if (g_app != nullptr) {
            layout_children(LOWORD(lparam), HIWORD(lparam));
        }
        return 0;
    case WM_HSCROLL:
        // Light-intensity trackbar: rescale the reconstruction environment light.
        if (g_app && reinterpret_cast<HWND>(lparam) == g_app->hwnd_light_slider) {
            int pos = static_cast<int>(SendMessageW(g_app->hwnd_light_slider, TBM_GETPOS, 0, 0));
            castlemist::render::set_light_intensity(pos / 100.0f);
            InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            return 0;
        }
        // Headlight angle trackbar: swing the camera-relative light behind..over.
        if (g_app && reinterpret_cast<HWND>(lparam) == g_app->hwnd_light_angle) {
            int pos = static_cast<int>(SendMessageW(g_app->hwnd_light_angle, TBM_GETPOS, 0, 0));
            castlemist::render::set_light_angle(pos / 100.0f);
            InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            return 0;
        }
        // The game light's turn and height trackbars, for both views that have it.
        if (g_app && lparam && (reinterpret_cast<HWND>(lparam) == g_app->hwnd_rig_turn ||
                                reinterpret_cast<HWND>(lparam) == g_app->hwnd_rig_height)) {
            apply_rig_turn();
            return 0;
        }
        // Alpha cutoff trackbar: moves the Shader view's cutout, nothing else.
        if (g_app && reinterpret_cast<HWND>(lparam) == g_app->hwnd_alpha_cutoff) {
            castlemist::render::set_alpha_cutoff(
                static_cast<float>(SendMessageW(g_app->hwnd_alpha_cutoff, TBM_GETPOS, 0, 0)) / 100.0f);
            update_cutoff_state();
            InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            return 0;
        }
        // Animation scrub bar: the playhead of the selected clip in both views (they keep
        // separate clocks, so both get the time). Scrubbing pauses playback; the time
        // applies live while the thumb moves, a pose is cheap to re-evaluate.
        if (g_app && reinterpret_cast<HWND>(lparam) == g_app->hwnd_anim_seek) {
            const int code = LOWORD(wparam);
            g_app->anim_seek_dragging = (code == TB_THUMBTRACK);
            const int clip = castlemist::render::current_animation();
            if (clip < 0) return 0;
            if (castlemist::render::is_playing() || castlemist::gw2bgfxview::is_playing()) {
                SendMessageW(g_app->hwnd_anim_play, BM_SETCHECK, BST_UNCHECKED, 0);
                castlemist::render::set_playing(false);
                castlemist::gw2bgfxview::set_playing(false);
                sync_anim_timer();
            }
            const int pos = static_cast<int>(SendMessageW(g_app->hwnd_anim_seek, TBM_GETPOS, 0, 0));
            const float dur = castlemist::render::animation_duration(clip);
            const float t = dur * static_cast<float>(pos) / static_cast<float>(kAnimSeekMax);
            castlemist::render::set_anim_time(t);
            castlemist::gw2bgfxview::set_anim_time(t);
            wchar_t buf[64];
            swprintf(buf, 64, L"%.2f / %.2f s", t, dur);
            SetWindowTextW(g_app->hwnd_anim_time, buf);
            InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            if (g_app->hwnd_model_bgfx != nullptr) InvalidateRect(g_app->hwnd_model_bgfx, nullptr, FALSE);
            return 0;
        }
        // Audio seek bar: scrub the playback head. Track thumb drag while it's held
        // (so the auto-refresh doesn't fight the user), then seek on release/jump.
        if (g_app && reinterpret_cast<HWND>(lparam) == g_app->hwnd_audio_seek) {
            int code = LOWORD(wparam);
            g_app->audio_seek_dragging = (code == TB_THUMBTRACK);
            int permille = static_cast<int>(SendMessageW(g_app->hwnd_audio_seek, TBM_GETPOS, 0, 0));
            double dur = g_app->audio_sel_info.ok ? g_app->audio_sel_info.seconds
                                                  : castlemist::snd::duration_seconds();
            double target = dur * permille / kAudioSeekMax;
            // Live time readout while dragging; commit the seek when the thumb settles.
            SetWindowTextW(g_app->hwnd_audio_time,
                           (castlemist::core::format_mmss(target) + L" / " + castlemist::core::format_mmss(dur)).c_str());
            if (code != TB_THUMBTRACK && audio_seek_to(target))
                SetTimer(g_app->hwnd_main, TIMER_AUDIO, 100, nullptr);
            return 0;
        }
        // Video seek bar: same pattern, but in FRAMES. The actual BinkGoto only
        // fires when the thumb settles -- seeking on every THUMBTRACK message
        // would decode a key frame per mouse pixel.
        if (g_app && reinterpret_cast<HWND>(lparam) == g_app->hwnd_video_seek) {
            int code = LOWORD(wparam);
            g_app->video_seek_dragging = (code == TB_THUMBTRACK);
            const castlemist::vid::Info& vi = castlemist::vid::info();
            int permille = static_cast<int>(SendMessageW(g_app->hwnd_video_seek, TBM_GETPOS, 0, 0));
            uint32_t target = (vi.frames > 1)
                                  ? static_cast<uint32_t>(static_cast<double>(permille) / kVideoSeekMax *
                                                              (vi.frames - 1) + 0.5)
                                  : 0;
            double dur = castlemist::vid::duration_seconds();
            double tsec = (vi.fps_num > 0) ? static_cast<double>(target) * vi.fps_den / vi.fps_num : 0.0;
            wchar_t t[96];
            swprintf(t, 96, L"%ls / %ls  (%u/%u)", castlemist::core::format_mmss(tsec).c_str(), castlemist::core::format_mmss(dur).c_str(),
                     vi.frames ? target + 1 : 0u, vi.frames);
            SetWindowTextW(g_app->hwnd_video_time, t);
            if (code != TB_THUMBTRACK && castlemist::vid::is_open()) {
                // An exact seek replays the delta chain (single-key-frame files),
                // so a long jump genuinely takes seconds -- say so instead of
                // looking hung.
                double cost = castlemist::vid::seek_cost_estimate_ms(target);
                HCURSOR prev = nullptr;
                if (cost > 250.0) {
                    prev = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
                    wchar_t s[128];
                    swprintf(s, 128, L"Seeking to frame %u — decoding ~%.1f s…", target + 1, cost / 1000.0);
                    SetWindowTextW(g_app->hwnd_status_label, s);
                    UpdateWindow(g_app->hwnd_status_label);
                }
                hush_film_music();
                castlemist::vid::seek_frame(target);
                present_video_frame();
                update_video_ui(false);
                if (prev) {
                    SetCursor(prev);
                    SetWindowTextW(g_app->hwnd_status_label, L"Ready");
                }
            }
            return 0;
        }
        if (g_app && reinterpret_cast<HWND>(lparam) == g_app->hwnd_video_volume) {
            castlemist::vid::set_volume(static_cast<int>(SendMessageW(g_app->hwnd_video_volume, TBM_GETPOS, 0, 0)));
            return 0;
        }
        break;
    case WM_NOTIFY: {
        auto* header = reinterpret_cast<NMHDR*>(lparam);
        if (g_app == nullptr) {
            return 0;
        }
        if (header->hwndFrom == g_app->hwnd_list) {
            return castlemist::mft::handle_notify(g_app->hwnd_list, header);
        }
        if (header->hwndFrom == g_app->hwnd_tab && header->code == TCN_SELCHANGE) {
            relayout();
        }
        if (header->hwndFrom == g_app->hwnd_struct_tree) {
            return castlemist::structtree::handle_notify(g_app->hwnd_struct_tree, header);
        }
        // cntc content-browser tables (Types / Entries / Assets): selection drives
        // the drill-down; column-header clicks sort. Each carries a backing index
        // in its row lParam, so sorting stays consistent with the click handlers.
        HWND from = header->hwndFrom;
        int listIdx = (from == g_app->hwnd_content_list)         ? 0
                      : (from == g_app->hwnd_content_child)       ? 1
                      : (from == g_app->hwnd_content_asset_list)  ? 2
                                                                  : -1;
        if (listIdx >= 0) {
            if (header->code == LVN_COLUMNCLICK) {
                auto* nlv = reinterpret_cast<NMLISTVIEW*>(header);
                content_sort_click(listIdx, from, nlv->iSubItem);
            } else if (header->code == LVN_ITEMCHANGED) {
                auto* nlv = reinterpret_cast<NMLISTVIEW*>(header);
                if ((nlv->uChanged & LVIF_STATE) && (nlv->uNewState & LVIS_SELECTED) &&
                    !(nlv->uOldState & LVIS_SELECTED)) {
                    if (listIdx == 0) on_content_master_select(static_cast<int>(nlv->lParam));
                    else if (listIdx == 1) on_content_child_select(static_cast<int>(nlv->lParam));
                    else on_content_asset_select();
                }
            }
        }
        return 0;
    }
    case WM_APP_INDEX_PROGRESS:
        if (index_build_progress_is_current(wparam)) {
            on_index_progress(wparam);
            const auto progress = index_progress();
            setup_wizard_index_progress(progress.processed + progress.skipped, progress.total);
        }
        return 0;
    case WM_APP_INDEX_RELEASE:
        on_index_release(wparam);
        return 0;
    case WM_APP_INDEX_DONE:
        on_index_build_done(hwnd, wparam);
        return 0;
    case WM_APP_GLTF_EXPORT_DONE:
        // wparam 0: Export World (Map)'s report; 1: a model glTF export.
        if (wparam == 0) on_world_export_done(hwnd, lparam);
        else on_gltf_export_done(hwnd, lparam);
        return 0;
    case WM_APP_VRCHAT_MODEL_DONE:
        on_vrchat_model_done(hwnd, wparam != 0, lparam);
        return 0;
    case WM_APP_SKYBOX_EXPORT_DONE:
        on_skybox_export_done(hwnd, lparam);
        return 0;
    case WM_APP_CMAP_DONE:
        on_content_map_renewed(hwnd);
        on_main_cmap_done(hwnd);
        return 0;
    case WM_APP_DATA_STATUS_REFRESH:
        on_data_status_refresh(wparam != 0);
        return 0;
    case WM_APP_DATA_STATUS_DONE:
        on_data_status_done(lparam);
        return 0;
    case WM_APP_NAMES_PROGRESS:
        on_names_progress(static_cast<size_t>(wparam), static_cast<size_t>(lparam));
        return 0;
    case WM_APP_NAMES_BULK_DONE:
        on_names_bulk_done(wparam != 0, static_cast<size_t>(lparam));
        return 0;
    case WM_APP_NAME_GUESSES_DONE:
        on_name_guesses_done();
        return 0;
    case WM_APP_SURFACES_DONE:
        on_surfaces_done(static_cast<uint64_t>(wparam));
        return 0;
    case WM_APP_DECORATIONS_READ:
        on_decorations_read();
        return 0;
    case WM_APP_ASSET_AGES_DONE:
        on_asset_ages_done(wparam, lparam);
        if (renewing_content_map()) renew_content_map(hwnd);   // its line stays over the dating's
        return 0;
    case WM_APP_VIDEO_SUBS_DONE:
        on_video_subtitles_done(lparam);
        return 0;
    case WM_APP_BACKGROUND_READ:
        on_background_read(wparam);
        return 0;
    case WM_APP_MAP_PICTURES_DONE:
    case WM_APP_MAP_NAMES_DONE:
        if (msg == WM_APP_MAP_NAMES_DONE) {
            on_map_names_done();
        } else {
            on_map_pictures_done();
            texture_gallery_map_pictures();
            // The picture on show was drawn with its water as see-through: again.
            if (g_app->content_sub_loaded && map_picture_outdated(g_app->content_sub, {g_app->content_sub_fid}))
                load_content_asset_fid(g_app->content_sub_fid);
            else if (g_app->has_loaded_entry && g_app->loose_path.empty() &&
                     map_picture_outdated(g_app->current_entry(), get_by_file_id(g_app->data_gw2, g_app->current_mft_index + 1)))
                on_entry_selected(g_app->current_mft_index);
        }
        {   // A name search on show finds them now.
            wchar_t text[256] = L"";
            GetWindowTextW(g_app->hwnd_search_edit, text, 256);
            if (is_name_query(text)) apply_filters();
        }
        [[fallthrough]];
    case WM_APP_CONTENT_NAMES_DONE:
        on_content_names_for_guesses();
        castlemist::mft::redraw_visible_rows(g_app->hwnd_list);  // the main list's Name column
        refresh_content_names();
        request_entry_info_refresh();  // once per burst of batches, not per batch
        return 0;
    case WM_APP_STRUCT_READ:
        apply_struct_read(std::unique_ptr<StructRead>(reinterpret_cast<StructRead*>(lparam)));
        return 0;
    case WM_APP_EXTRACT_DONE: {
        std::unique_ptr<ExtractResult> result(reinterpret_cast<ExtractResult*>(lparam));
        if (g_app == nullptr) return 0;
        ExtractDone done = settle_extract_result(g_app->preview_request, result->generation,
                                                       result->success, result->entry, pimg_full_atlas());
        if (done == ExtractDone::Discard) {
            return 0; // superseded by a newer selection (or a newly opened archive) -- discard
        }
        // What the paged pictures are came while this one was drawn without it.
        if (done == ExtractDone::Show && result->success &&
            map_picture_outdated(result->entry, get_by_file_id(g_app->data_gw2, result->mft_index + 1)))
            done = ExtractDone::Requeue;
        if (done == ExtractDone::Requeue) {
            // "Full atlas" was toggled after the worker read it: extract the atlas again
            // at the extent now asked for. The loading indicator stays up meanwhile, and an
            // "Open" waiting on this load waits on the new one.
            on_entry_selected(result->mft_index);
            if (g_app->preview_request.in_flight) {
                navigate_preview_requeued(result->generation, g_app->preview_request.generation);
                return 0;
            }
            // It could not start (no such row any more): show what there is.
        }
        show_loading(false, 0);
        // Before the entry is applied, which may put something more specific there.
        navigate_preview_done(result->generation, result->success, result->error_message);
        if (result->success) {
            set_precomputed_name_guess(result->mft_index, std::move(result->name_guess),
                                       std::move(result->name_guess_tpl));
            ask_map_pictures_for(result->entry);
            apply_extracted_entry(result->mft_index, std::move(result->entry));
            shell::Event applied{shell::EventKind::EntryApplied};
            applied.mft_index = result->mft_index;
            shell::notify(applied);
        } else {
            // No longer in flight (finish above), so opening this row again retries it.
            stop_video();
            g_app->set_current_entry({});
            g_app->has_loaded_entry = false;
            set_export_enabled(false);
            shell::Event applied{shell::EventKind::EntryApplied};
            applied.mft_index = result->mft_index;
            shell::notify(applied);
            MessageBoxA(hwnd, result->error_message.c_str(), "Extraction failed", MB_ICONWARNING);
        }
        return 0;
    }
    case WM_COMMAND:
        switch (LOWORD(wparam)) {
        case ID_FILE_OPEN:
            if (!index_build_active()) do_open_file(hwnd);
            return 0;
        case ID_FILE_OPEN_LOOSE:
            do_open_loose_file(hwnd);
            return 0;
        case ID_FILE_BUILD_INDEX:
            do_build_index(hwnd);
            return 0;
        case ID_FILE_UPDATE_INDEX:
            do_update_index(hwnd);
            return 0;
        case ID_FILE_OPEN_INDEX:
            if (!index_build_active()) do_open_index(hwnd);
            return 0;
        case ID_TOOLS_DECODE_LINK:
            open_chat_link_decoder(hwnd);
            return 0;
        case ID_TOOLS_CHARACTER:
            open_character_dialog(hwnd);
            return 0;
        case ID_TOOLS_DOWNLOAD_NAMES:
            // From the menu (a button that says what it gets has kNamesAsked): it goes online for a while.
            if (lparam != kNamesAsked && g_app->dat_loaded && !names_download_active() &&
                MessageBoxW(hwnd, L"Get the names of all things in the game from the game's official web service?\n\n"
                                  L"There are about 170,000 names. The first time takes about 15 minutes. You can go on "
                                  L"working. Later it only gets what is new. Nothing about you is sent.",
                            L"Download all game names", MB_YESNO | MB_ICONQUESTION) != IDYES)
                return 0;
            download_all_names(hwnd, false);
            return 0;
        case ID_TOOLS_NPC_CATALOGUE:
            open_npc_catalogue(hwnd);
            return 0;
        case ID_TOOLS_ARMOR_SETS:
            open_armor_sets(hwnd);
            return 0;
        case ID_TOOLS_SPOKEN_LINES:
            open_spoken_lines(hwnd);
            return 0;
        case ID_TOOLS_MANIFESTS:
            open_manifests(hwnd);
            return 0;
        case ID_TOOLS_POSE:
            open_pose(hwnd);
            return 0;
        case ID_TOOLS_GUILD_EMBLEM:
            open_guild_emblem(hwnd);
            return 0;
        case ID_TOOLS_MUSIC:
            open_music(hwnd);
            return 0;
        case ID_TOOLS_UNUSED_FILES:
            open_unused_files(hwnd);
            return 0;
        case ID_TOOLS_PICTURE_SEARCH:
            open_picture_search(hwnd);
            return 0;
        case ID_TOOLS_EXE_SHADERS:
            open_exe_shaders(hwnd);
            return 0;
        case ID_TOOLS_ACHIEVEMENTS:
            open_achievements(hwnd);
            return 0;
        case ID_TOOLS_COMPARE:
            open_compare(hwnd);
            return 0;
        case ID_TOOLS_BUILDS:
            open_builds(hwnd);
            return 0;
        case ID_TOOLS_MOUNTS:
            open_mounts(hwnd);
            return 0;
        case ID_TOOLS_EMOTES:
            open_emotes(hwnd);
            return 0;
        case ID_TOOLS_ONE_PAGE:
            open_one_page(hwnd);
            return 0;
        case ID_TOOLS_MUSEUM:
            open_museum(hwnd);
            return 0;
        case ID_TOOLS_GEM_STORE:
            open_gem_store(hwnd);
            return 0;
        case ID_TOOLS_WORLD_MAP:
            open_world_map(hwnd);
            return 0;
        case ID_TOOLS_FIND_PROP:
            open_find_prop(hwnd);
            return 0;
        case ID_TOOLS_BOOKS:
            open_books(hwnd);
            return 0;
        case ID_TOOLS_TALKS:
            open_talks(hwnd);
            return 0;
        case ID_TOOLS_COLLECTIBLES:
            open_collectibles(hwnd);
            return 0;
        case ID_TOOLS_SKILL_PREVIEW:
            open_skill_preview(hwnd);
            return 0;
        case ID_TOOLS_TRANSFORMATIONS:
            open_transformations(hwnd);
            return 0;
        case ID_TOOLS_ADDONS:
            open_addons(hwnd);
            return 0;
        case ID_TOOLS_RECIPES:
            open_recipes(hwnd);
            return 0;
        case ID_TOOLS_STORIES:
            open_stories(hwnd);
            return 0;
        case ID_TOOLS_FAVORITES:
            open_favorites(hwnd);
            return 0;
        case ID_TOOLS_CHAT_LINKS:
            open_chat_links(hwnd);
            return 0;
        case ID_TOOLS_WHATS_NEW:
            open_whats_new(hwnd);
            return 0;
        case ID_TOOLS_CHARACTER_EDITOR:
            open_character_editor(hwnd);
            return 0;
        case ID_TOOLS_DECODE_TOKEN:
            open_token_decoder(hwnd);
            return 0;
        case ID_TOOLS_DATA_STATUS:
            open_data_status_dialog(hwnd);
            return 0;
        case ID_TOOLS_SETUP:
            open_setup_wizard(hwnd);
            return 0;
        case ID_TOOLS_MAP_WINDOW:
            prompt_map_window(hwnd);
            return 0;
        case ID_TOOLS_HOMESTEAD:
            ask_homestead_layout(hwnd);
            return 0;
        case ID_VIEW_TEXTURE_GALLERY:
            open_texture_gallery(hwnd);
            return 0;
        case ID_VIEW_PARTICLE_BROWSER:
            open_particle_browser(hwnd);
            return 0;
        case ID_DATA_BADGE:
            if (HIWORD(wparam) == STN_CLICKED) open_data_status_dialog(hwnd);
            return 0;
        case ID_VIEW_THEME_DARK:
            set_theme(hwnd, ThemeMode::Dark);
            return 0;
        case ID_VIEW_THEME_LIGHT:
            set_theme(hwnd, ThemeMode::Light);
            return 0;
        case ID_VIEW_THEME_CUSTOM:
            set_theme(hwnd, ThemeMode::Custom, g_theme_custom_accent);
            return 0;
        case ID_VIEW_THEME_ACCENT:
            do_choose_accent(hwnd);
            return 0;
        case ID_FILE_LOAD_TEMPLATE:
            do_load_template(hwnd);
            return 0;
        case ID_FILE_LOAD_KEYS:
            do_load_keys(hwnd);
            return 0;
        case ID_FILE_EXPORT_PNG:
            do_export_png(hwnd);
            return 0;
        case ID_FILE_EXPORT_COMPRESSED:
            do_export(hwnd, true);
            return 0;
        case ID_FILE_EXPORT_DECOMPRESSED:
            do_export(hwnd, false);
            return 0;
        case ID_FILE_EXPORT_GLTF_MODEL:
            do_export_gltf_model(hwnd);
            return 0;
        case ID_FILE_EXPORT_VRCHAT_MODEL:
            do_export_vrchat_model(hwnd);
            return 0;
        case ID_FILE_EXPORT_PRINT3D:
            open_print3d(hwnd);
            return 0;
        case ID_FILE_EXPORT_SIMPLE_OBJ:
            open_simple_obj(hwnd);
            return 0;
        case ID_FILE_EXPORT_GLTF_MODEL_ATLAS:
            do_export_gltf_model_atlas(hwnd);
            return 0;
        case ID_FILE_EXPORT_WORLD_MAP:
            do_export_world_map(hwnd);
            return 0;
        case ID_FILE_EXPORT_SKYBOX_MAP:
            do_export_skybox_map(hwnd);
            return 0;
        case ID_FILE_EXPORT_MAP_SOUNDS:
            set_map_export_sounds(!map_export_sounds());
            if (g_file_menu)
                CheckMenuItem(g_file_menu, ID_FILE_EXPORT_MAP_SOUNDS,
                              MF_BYCOMMAND | (map_export_sounds() ? MF_CHECKED : MF_UNCHECKED));
            SetWindowTextW(g_app->hwnd_status_label,
                           map_export_sounds() ? L"Map exports now include prop and weather sounds."
                                               : L"Map exports now leave prop and weather sounds out.");
            return 0;
        case ID_FILE_EXPORT_STARS_3D:
            set_map_export_stars_3d(!map_export_stars_3d());
            if (g_file_menu)
                CheckMenuItem(g_file_menu, ID_FILE_EXPORT_STARS_3D,
                              MF_BYCOMMAND | (map_export_stars_3d() ? MF_CHECKED : MF_UNCHECKED));
            SetWindowTextW(g_app->hwnd_status_label,
                           map_export_stars_3d() ? L"Map exports now give Unity real 3D stars. The sky pictures have none."
                                                 : L"Map exports now have the stars in the sky pictures.");
            return 0;
        case ID_FILE_EXPORT_MAP_ALL:
            set_map_export_everything(!map_export_everything());
            if (g_file_menu)
                CheckMenuItem(g_file_menu, ID_FILE_EXPORT_MAP_ALL, MF_BYCOMMAND | (map_export_everything() ? MF_CHECKED : MF_UNCHECKED));
            SetWindowTextW(g_app->hwnd_status_label,
                           map_export_everything() ? L"Map exports now hold everything at once: all festivals, all versions of a building."
                                                   : L"Map exports now hold what the Map Window shows of that map, or a normal day.");
            return 0;
        case ID_FILE_EXPORT_FAR_COPIES:
            set_model_export_far_copies(!model_export_far_copies());
            if (g_file_menu)
                CheckMenuItem(g_file_menu, ID_FILE_EXPORT_FAR_COPIES,
                              MF_BYCOMMAND | (model_export_far_copies() ? MF_CHECKED : MF_UNCHECKED));
            SetWindowTextW(g_app->hwnd_status_label,
                           model_export_far_copies() ? L"Model exports now keep the far copies: the rough ones the game shows at a distance."
                                                     : L"Model exports now leave the far copies out.");
            return 0;
        case ID_FILE_EXPORT_UNITY:
            do_export_unity(hwnd);
            return 0;
        case ID_FILE_UNITY_PROJECT:
            choose_unity_project(hwnd);
            return 0;
        case ID_FILE_EXIT:
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
            return 0;
        case ID_SEARCH_BUTTON:
            do_search();
            return 0;
        case ID_CLEAR_BUTTON:
            do_clear_search();
            return 0;
        case ID_ZOOM_IN:
            zoom_by(1.25f);
            return 0;
        case ID_ZOOM_OUT:
            zoom_by(1.0f / 1.25f);
            return 0;
        case ID_ROTATE:
            rotate_90();
            return 0;
        case ID_FIT:
            fit_view();
            return 0;
        case ID_ALPHA_TOGGLE:
            castlemist::gfx::set_alpha_aware(SendMessageW(g_app->hwnd_alpha, BM_GETCHECK, 0, 0) == BST_CHECKED);
            castlemist::gfx::render();
            return 0;
        case ID_PIMG_FULL_ATLAS:
            set_pimg_full_atlas(SendMessageW(g_app->hwnd_pimg_full, BM_GETCHECK, 0, 0) == BST_CHECKED);
            // Re-composite the atlas on screen: a cntc browser's selected asset, or the entry.
            if (g_app->dat_loaded && g_app->has_loaded_entry) {
                if (g_app->current_entry().kind == PreviewKind::Content) {
                    if (g_app->content_sub_loaded && g_app->content_sub.is_pimg_atlas)
                        load_content_asset_fid(g_app->content_sub_fid);
                } else if (g_app->current_entry().is_pimg_atlas) {
                    on_entry_selected(g_app->current_mft_index);
                }
            }
            return 0;
        case ID_CHANNEL_RGB:
        case ID_CHANNEL_RGB + 1:
        case ID_CHANNEL_RGB + 2:
        case ID_CHANNEL_RGB + 3:
        case ID_CHANNEL_A:
            castlemist::gfx::set_channel(static_cast<int>(LOWORD(wparam) - ID_CHANNEL_RGB));
            castlemist::gfx::render();
            return 0;
        case ID_SUBMESH_COMBO:
            if (HIWORD(wparam) == CBN_SELCHANGE) {
                update_submesh_tooltip();
                refresh_lod_controls();
                castlemist::render::set_highlight_submesh(lod_target_submesh());
                InvalidateRect(g_app->hwnd_preview, nullptr, FALSE);
                uv_map_notify_changed();
            }
            return 0;
        case ID_UV_MAP_BTN:
            open_uv_map_viewer(hwnd);
            return 0;
        case ID_LOD_COMBO:
            if (HIWORD(wparam) == CBN_SELCHANGE) {
                int lod = static_cast<int>(SendMessageW(g_app->hwnd_lod_combo, CB_GETCURSEL, 0, 0));
                // "All submeshes" picks a model level (LOD k or a stand-in level, shown
                // alone); one submesh picks that submesh's own index set.
                if (lod_target_submesh() < 0)
                    castlemist::render::set_lod_level(lod);
                else
                    castlemist::render::set_submesh_lod(lod_target_submesh(), lod);
                InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            }
            return 0;
        case ID_COLOR_BY:
            if (HIWORD(wparam) == CBN_SELCHANGE) {
                const int pick = static_cast<int>(SendMessageW(g_app->hwnd_color_by, CB_GETCURSEL, 0, 0));
                if (pick >= 0 && pick < castlemist::render::kColorByCount)
                    castlemist::render::set_color_by(static_cast<castlemist::render::ColorBy>(pick));
                InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            }
            return 0;
        case ID_RIG_RESET:
            SendMessageW(g_app->hwnd_rig_turn, TBM_SETPOS, TRUE, 180);
            SendMessageW(g_app->hwnd_rig_height, TBM_SETPOS, TRUE, 90);
            apply_rig_turn();
            return 0;
        case ID_ALPHA_CUTOFF_RESET:
            castlemist::render::set_alpha_cutoff(-1.0f);
            update_cutoff_state();
            InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            return 0;
        case ID_LOD_SIDE_BY_SIDE: {
            const bool on = SendMessageW(g_app->hwnd_lod_side, BM_GETCHECK, 0, 0) == BST_CHECKED;
            if (on) shell::end_portrait();   // it shows one copy
            castlemist::render::set_lod_side_by_side(on);
            update_lod_control_state();   // the LOD combo is off while the row is up
            // The view has no text overlay: the status bar names the copies left to right,
            // and loses that line again when they go (other text is left alone).
            std::wstring cur(static_cast<size_t>(GetWindowTextLengthW(g_app->hwnd_status_label)) + 1, L'\0');
            cur.resize(static_cast<size_t>(GetWindowTextW(g_app->hwnd_status_label, cur.data(), static_cast<int>(cur.size()))));
            SetWindowTextW(g_app->hwnd_status_label, lod_side_by_side_status(on, cur, lod_row_levels()).c_str());
            InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            return 0;
        }
        case ID_TEX_REDUCED: {
            bool on = SendMessageW(g_app->hwnd_tex_reduced, BM_GETCHECK, 0, 0) == BST_CHECKED;
            castlemist::render::set_submesh_tex_reduced(lod_target_submesh(), on);
            InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            return 0;
        }
        case ID_GIZMO_MOVE:
            set_gizmo_mode_ui(castlemist::render::GizmoMode::Translate);
            return 0;
        case ID_GIZMO_ROTATE:
            set_gizmo_mode_ui(castlemist::render::GizmoMode::Rotate);
            return 0;
        case ID_GIZMO_SCALE:
            set_gizmo_mode_ui(castlemist::render::GizmoMode::Scale);
            return 0;
        case ID_GIZMO_GRID:
            castlemist::render::set_show_grid(SendMessageW(g_app->hwnd_gizmo_grid, BM_GETCHECK, 0, 0) == BST_CHECKED);
            InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            return 0;
        case ID_TEX_PANEL:
            g_app->show_tex_panel = SendMessageW(g_app->hwnd_tex_panel, BM_GETCHECK, 0, 0) == BST_CHECKED;
            relayout();   // the panel takes space out of the right column
            return 0;
        case ID_GIZMO_RESET:
            castlemist::render::reset_object_transform();
            update_gizmo_readout();
            InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            return 0;
        case ID_MODE_FULL:
            set_model_mode(castlemist::render::RenderMode::Full);
            return 0;
        case ID_MODE_PLAIN:
            set_model_mode(castlemist::render::RenderMode::Plain);
            return 0;
        case ID_MODE_WIRE:
            set_model_mode(castlemist::render::RenderMode::Wireframe);
            break;
        case ID_MODE_SHADER:
            set_model_mode(castlemist::render::RenderMode::GameShader);
            return 0;
        case ID_MODE_GW2BGFX: {
            // Swap which surface is on screen. Nothing about the D3D11 renderer
            // changes -- it keeps its model, its camera and its mode, so
            // toggling back lands exactly where it was left.
            g_app->bgfx_view_active =
                SendMessageW(g_app->hwnd_mode_gw2bgfx, BM_GETCHECK, 0, 0) == BST_CHECKED;
            g_app->bgfx_model_loaded = false;
            // Leaving Game 1:1: the Direct3D 11 view takes its playhead. Entering it, the
            // reload sync_bgfx_view does restores the clip state (carry_anim_to_bgfx).
            if (!g_app->bgfx_view_active) carry_anim_from_bgfx();
            relayout();
            if (g_app->bgfx_view_active) {
                sync_bgfx_view();
                InvalidateRect(g_app->hwnd_model_bgfx, nullptr, FALSE);
            } else {
                InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            }
            sync_anim_timer();
            update_anim_seek_ui(false);   // the time readout and thumb of the surface now shown
            return 0;
        }
        case ID_MODEL_RESET:
            reset_model_view();
            return 0;
        case ID_MAP_PREVIEW: {
            bool on = SendMessageW(g_app->hwnd_map_preview, BM_GETCHECK, 0, 0) == BST_CHECKED;
            g_app->map_pick_enabled = on;
            castlemist::render::set_show_focus(on);
            if (!on) castlemist::render::set_scene_focus(-1);
            InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            return 0;
        }
        case ID_LAYER_PROP:
            castlemist::render::set_layer_visible(castlemist::render::LAYER_PROP,
                                      SendMessageW(g_app->hwnd_layer_prop, BM_GETCHECK, 0, 0) == BST_CHECKED);
            InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            return 0;
        case ID_LAYER_COLL:
            castlemist::render::set_layer_visible(castlemist::render::LAYER_COLLISION,
                                      SendMessageW(g_app->hwnd_layer_coll, BM_GETCHECK, 0, 0) == BST_CHECKED);
            InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            return 0;
        case ID_LAYER_TERRAIN:
            castlemist::render::set_layer_visible(castlemist::render::LAYER_TERRAIN,
                                      SendMessageW(g_app->hwnd_layer_terrain, BM_GETCHECK, 0, 0) == BST_CHECKED);
            InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            return 0;
        case ID_LAYER_WATER:
            castlemist::render::set_layer_visible(castlemist::render::LAYER_WATER,
                                      SendMessageW(g_app->hwnd_layer_water, BM_GETCHECK, 0, 0) == BST_CHECKED);
            InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            return 0;
        case ID_LAYER_NAVMESH:
            castlemist::render::set_layer_visible(castlemist::render::LAYER_NAVMESH,
                                      SendMessageW(g_app->hwnd_layer_navmesh, BM_GETCHECK, 0, 0) == BST_CHECKED);
            InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            return 0;
        case ID_SHOW_MAP: {
            // The map survives a model preview, so this is a pure surface swap --
            // nothing is re-extracted or re-uploaded either way.
            bool on = SendMessageW(g_app->hwnd_show_map, BM_GETCHECK, 0, 0) == BST_CHECKED;
            castlemist::render::set_scene_shown(on);
            sync_anim_timer();   // the surface's new owner may scroll, or stop scrolling
            InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            return 0;
        }
        case ID_LAYER_ZONE: {
            bool on = SendMessageW(g_app->hwnd_layer_zone, BM_GETCHECK, 0, 0) == BST_CHECKED;
            castlemist::render::set_layer_visible(castlemist::render::LAYER_ZONE, on);
            InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            return 0;
        }
        case ID_MODE_SKEL:
            g_app->show_skeleton =
                SendMessageW(g_app->hwnd_skel_toggle, BM_GETCHECK, 0, 0) == BST_CHECKED;
            castlemist::render::set_show_skeleton(g_app->show_skeleton);
            InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            return 0;
        case ID_FILTER_TYPE:
        case ID_FILTER_CONTAINER:
        case ID_FILTER_CONTENT:
        case ID_FILTER_ERA:
        case ID_FILTER_SEEN:
            if (HIWORD(wparam) == CBN_SELCHANGE) apply_filters();
            return 0;
        case ID_STRUCT_CONTAINER_COMBO:
            if (HIWORD(wparam) == CBN_SELCHANGE) on_struct_container_changed();
            return 0;
        case ID_ANIM_COMBO:
            if (HIWORD(wparam) == CBN_SELCHANGE) {
                int sel = static_cast<int>(SendMessageW(g_app->hwnd_anim_combo, CB_GETCURSEL, 0, 0));
                castlemist::render::set_animation(sel - 1); // item 0 = bind pose (-1), 1..nclips = clips
                // The "Game 1:1" surface decodes the same clips in the same order
                // (both filter to the valid ones, in file order), so the one index
                // means the same clip in both views -- which is what makes them
                // comparable frame by frame.
                castlemist::gw2bgfxview::set_animation(sel - 1);
                g_app->anim_seek_dragging = false;
                update_anim_seek_ui(true);   // a new clip starts at 0; the bar is off at rest
                // Selecting the rig implies the user wants to see it.
                if (castlemist::render::has_skeleton() && !g_app->show_skeleton) {
                    g_app->show_skeleton = true;
                    SendMessageW(g_app->hwnd_skel_toggle, BM_SETCHECK, BST_CHECKED, 0);
                    castlemist::render::set_show_skeleton(true);
                }
                InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
                if (g_app->hwnd_model_bgfx != nullptr)
                    InvalidateRect(g_app->hwnd_model_bgfx, nullptr, FALSE);
            }
            return 0;
        case ID_ANIM_PLAY: {
            bool playing = SendMessageW(g_app->hwnd_anim_play, BM_GETCHECK, 0, 0) == BST_CHECKED;
            // Play from the bind pose auto-selects the first embedded clip with real
            // keyframed motion (character/boss/weapon models); mounts/props embed only a
            // static zeropose, so there's nothing to auto-play there.
            if (playing && castlemist::render::current_animation() == -1) {
                int own = 0;   // its own clips come first, then the shared banks'
                if (g_app->has_loaded_entry && g_app->current_entry().model)
                    for (const uint32_t bank : g_app->current_entry().model->animClipBank) {
                        if (bank) break;
                        ++own;
                    }
                int motion = castlemist::render::first_motion_animation(own);
                if (motion >= 0) {
                    SendMessageW(g_app->hwnd_anim_combo, CB_SETCURSEL, motion + 1, 0); // item0 = bind
                    castlemist::render::set_animation(motion);
                    castlemist::gw2bgfxview::set_animation(motion);
                    update_anim_seek_ui(true);
                }
            }
            castlemist::render::set_playing(playing);
            castlemist::gw2bgfxview::set_playing(playing);
            sync_anim_timer();
            InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            if (g_app->hwnd_model_bgfx != nullptr)
                InvalidateRect(g_app->hwnd_model_bgfx, nullptr, FALSE);
            return 0;
        }
        case ID_AUDIO_PLAY: {
            const auto& clips = active_audio_entry().audio_clips;
            int sel = audio_selected_index();
            if (sel >= 0 && sel < static_cast<int>(clips.size()) &&
                castlemist::snd::play(clips[sel].data.data(), clips[sel].data.size())) {
                g_app->audio_seek_dragging = false;
                update_audio_seek_ui(false);
                SetTimer(g_app->hwnd_main, TIMER_AUDIO, 100, nullptr); // ~10 Hz seek-bar refresh
            }
            return 0;
        }
        // The cntc content tables are ListViews now -> their selection/sort events
        // arrive via WM_NOTIFY (LVN_ITEMCHANGED / LVN_COLUMNCLICK), not WM_COMMAND.
        case ID_AUDIO_STOP:
            castlemist::snd::stop();
            KillTimer(g_app->hwnd_main, TIMER_AUDIO);
            g_app->audio_seek_dragging = false;
            update_audio_seek_ui(true);
            return 0;
        case ID_VIDEO_PLAY:
            castlemist::vid::toggle_pause();
            update_video_ui(false);
            return 0;
        case ID_VIDEO_STOP:
            castlemist::vid::stop();
            present_video_frame();
            update_video_ui(true);
            return 0;
        case ID_VIDEO_LOOP:
            castlemist::vid::set_looping(SendMessageW(g_app->hwnd_video_loop, BM_GETCHECK, 0, 0) == BST_CHECKED);
            return 0;
        case ID_VIDEO_MUTE:
            castlemist::vid::set_muted(SendMessageW(g_app->hwnd_video_mute, BM_GETCHECK, 0, 0) == BST_CHECKED);
            return 0;
        case ID_VIDEO_SUBS:
            g_app->video_subs.want(SendMessageW(g_app->hwnd_video_subs, BM_GETCHECK, 0, 0) == BST_CHECKED);
            update_video_ui(false);
            return 0;
        case ID_VIDEO_CLIP:
            if (HIWORD(wparam) == CBN_SELCHANGE) {
                int sel = static_cast<int>(SendMessageW(g_app->hwnd_video_clip, CB_GETCURSEL, 0, 0));
                if (sel >= 0 && sel != g_app->cinp_video_sel) {
                    std::wstring err = start_cinp_video(sel);
                    SetWindowTextW(g_app->hwnd_text_preview,
                                   cinematic_info_text(g_app->current_entry(), err).c_str());
                    relayout();
                }
            }
            return 0;
        case ID_VIDEO_TRACK:
            if (HIWORD(wparam) == CBN_SELCHANGE) {
                // Row 0 = "All tracks (mixed)"; rows 1..n = track 0..n-1. Applied
                // by per-track volume, so it takes effect mid-playback with no
                // reopen and no re-seek.
                int row = static_cast<int>(SendMessageW(g_app->hwnd_video_track, CB_GETCURSEL, 0, 0));
                castlemist::vid::set_active_track(row <= 0 ? -1 : row - 1);
            }
            return 0;
        case ID_AUDIO_COMBO:
            if (HIWORD(wparam) == CBN_SELCHANGE) {
                castlemist::snd::unload();  // another sound: a scrub loads it, not the last one
                KillTimer(g_app->hwnd_main, TIMER_AUDIO);
                g_app->audio_seek_dragging = false;
                update_audio_info(audio_selected_index());
                update_audio_seek_ui(true);
            }
            return 0;
        case ID_ARMOR_DYES:
            open_dye_dialog(hwnd);
            return 0;
        case ID_MATERIALS:
            open_material_dialog(hwnd);
            return 0;
        case ID_TEX_FULLRES: {
            bool full = SendMessageW(g_app->hwnd_tex_fullres, BM_GETCHECK, 0, 0) == BST_CHECKED;
            set_texture_full_res(full);
            // Reload the current model so materials re-decode at the chosen resolution.
            if (g_app->dat_loaded && g_app->has_loaded_entry &&
                g_app->current_entry().kind == PreviewKind::Model) {
                on_entry_selected(g_app->current_mft_index);
            }
            return 0;
        }
        case ID_LIGHT_PREPASS: {
            bool on = SendMessageW(g_app->hwnd_light_toggle, BM_GETCHECK, 0, 0) == BST_CHECKED;
            castlemist::render::set_lightprepass(on);
            InvalidateRect(g_app->hwnd_model, nullptr, FALSE); // redraw with the new lighting
            return 0;
        }
        case ID_LIGHT_FOLLOW: {
            bool on = SendMessageW(g_app->hwnd_light_follow, BM_GETCHECK, 0, 0) == BST_CHECKED;
            castlemist::render::set_light_follow(on);
            update_light_state();
            InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            return 0;
        }
        case ID_LIGHT_GW2RIG: {
            bool on = SendMessageW(g_app->hwnd_light_gw2rig, BM_GETCHECK, 0, 0) == BST_CHECKED;
            castlemist::render::set_preview_rig(on);
            update_light_state();
            InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            return 0;
        }
        case ID_EFFECTS_TOGGLE: {
            bool on = SendMessageW(g_app->hwnd_effects_toggle, BM_GETCHECK, 0, 0) == BST_CHECKED;
            castlemist::render::set_show_effects(on);
            castlemist::gw2bgfxview::set_show_effects(on);
            if (g_app->hwnd_model_bgfx) InvalidateRect(g_app->hwnd_model_bgfx, nullptr, FALSE);
            // Start/stop the repaint timer so idle effects keep (or stop) animating.
            sync_anim_timer();
            InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            return 0;
        }
        case ID_CLOTH_TOGGLE: {
            bool on = SendMessageW(g_app->hwnd_cloth_toggle, BM_GETCHECK, 0, 0) == BST_CHECKED;
            castlemist::render::set_cloth_enabled(on);
            on = castlemist::render::cloth_enabled();  // build may have failed -> reflect real state
            SendMessageW(g_app->hwnd_cloth_toggle, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
            // Keep repainting while the sim runs so the cloth animates continuously.
            sync_anim_timer();
            InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
            return 0;
        }
        default:
            break;
        }
        break;
    case WM_TIMER:
        if (wparam == TIMER_DATA_STATUS) {
            request_data_status_refresh();
            return 0;
        }
        if (wparam == TIMER_LOST_VIEWS) {
            check_lost_views();
            return 0;
        }
        if (wparam == TIMER_AUDIO) {
            update_audio_seek_ui(false);
            if (!castlemist::snd::is_playing()) {
                // Clip finished on its own -> park the bar at the end and stop ticking.
                KillTimer(g_app->hwnd_main, TIMER_AUDIO);
            }
        }
        if (wparam == TIMER_VIDEO && castlemist::vid::is_open()) {
            // pump() returns false until the next frame is actually due, so this
            // ticks ~120 times a second but only does real work ~30 times.
            if (castlemist::vid::pump()) {
                present_video_frame();
                update_video_ui(false);
            } else if (castlemist::vid::finished()) {
                update_video_ui(false); // flip the button back to "Play"
            }
            tick_film_music();
        }
        return 0;
    case WM_CLOSE:
        // Closing during Export World would leave a half-written folder and,
        // before the job object, an orphaned Blender: ask first (review I5).
        // A skybox export likewise (R24 M1): it may be waiting out a file
        // another program holds. And a model's, a character's or an NPC's.
        if (const std::wstring q = running_export_question(); !q.empty()) {
            const int a = MessageBoxW(hwnd, q.c_str(), L"castlemist", MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2);
            if (a != IDYES) return 0;
            for (const ExportJobView& job : export_job_views()) cancel_export_job(job.id);
            cancel_world_export();
            cancel_skybox_export();
            cancel_unity_export();
        }
        if (defer_close_for_index(hwnd)) return 0;
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        // Some work below only ends at its next step: the window goes first. A cutscene's threads end here,
        // or the wait for the threads of cutscenes below would always last its whole time.
        if (g_app->embedded) {
            ShowWindow(GetAncestor(hwnd, GA_ROOT), SW_HIDE);
            shell::notify(shell::Event{shell::EventKind::CoreClosing});
        }
        finish_index_worker_on_shutdown();
        shell::set_model_sounds(false);   // joins its worker; off, so no late paint starts another
        // The Map window is not owned by this one, so it is not destroyed
        // with it: close it first, so its worker generation is bumped (and its
        // threads start stopping) before the message loop exits.
        close_map_window();
        stop_homestead();
        close_texture_gallery();
        close_particle_browser();
        stop_anim_timer();
        KillTimer(hwnd, TIMER_AUDIO);
        stop_video();  // also drops the subtitle search
        shell::CinematicPlayer::wait_idle(std::chrono::seconds(10));   // the reader of a film's music
        drain_posted<VideoSubtitlesResult>(hwnd, WM_APP_VIDEO_SUBS_DONE);
        castlemist::vid::shutdown();
        castlemist::snd::shutdown();
        castlemist::gfx::shutdown();
        castlemist::render::shutdown();
        stop_atlas_export();   // its view goes first
        castlemist::gw2bgfxview::shutdown();
        // The guess worker posts to this window and reads the archive: stop it and
        // wait for it (its read in flight is bounded and cancelled) before g_app goes.
        stop_name_guesses();
        // The release-dating job reads the index and posts here: cancel it, wait briefly,
        // and free a result still queued (one still in a step is joined after the loop).
        stop_asset_ages();
        stop_background_reads();
        stop_struct_reads();
        {
            // Embedded in the browser shell, the shell's loop is the one to end: it does,
            // then runs the same tail as the classic loop (shell_bridge.h, shutdown_core).
            const bool embedded = g_app->embedded;
            next_names_epoch();   // a search in slices ends here
            delete g_app;
            g_app = nullptr;
            if (embedded) shell::notify(shell::Event{shell::EventKind::CoreClosed});
            else PostQuitMessage(0);
        }
        return 0;
    default:
        break;
    }

    return DefWindowProcW(hwnd, msg, wparam, lparam);
}


} // namespace castlemist::ui
