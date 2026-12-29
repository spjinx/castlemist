/// @file
/// @brief The picture and 3D views after the graphics device was taken away (a driver update,
///        sleep, a reset): a new device, and what was on show put up again.

#include "detail/app_state.h"
#include "detail/atlas_export.h"

#include "castlemist/media/video_player.h"
#include "castlemist/render/d3d_renderer.h"
#include "castlemist/render/device_maker.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/model_renderer.h"
#include "detail/popup_host.h"

#include <utility>

namespace castlemist::ui {

namespace gfx = castlemist::gfx;
namespace r = castlemist::render;
namespace bv = castlemist::gw2bgfxview;

namespace {

const ModelPreview* model_on_show() {
    if (!g_app->has_loaded_entry) return nullptr;
    const ExtractedEntry& e = g_app->current_entry();
    if (e.kind == PreviewKind::Model) return e.model.get();
    if (e.kind == PreviewKind::Content && g_app->content_sub_loaded && g_app->content_sub.kind == PreviewKind::Model)
        return g_app->content_sub.model.get();
    return nullptr;
}

void put_picture_back() {
    if (!g_app->has_loaded_entry) return;
    if (castlemist::vid::is_open()) {
        gfx::begin_video(castlemist::vid::info().width, castlemist::vid::info().height);
        present_video_frame();
    } else if (g_app->current_entry().kind == PreviewKind::Content) {
        const ExtractedEntry& e = g_app->content_sub;
        if (g_app->content_sub_loaded && e.is_image && !e.preview_pixels.empty())
            gfx::set_texture(e.preview_dxgi_format, e.preview_width, e.preview_height, e.preview_pitch,
                             e.preview_pixels.data(), e.preview_pixels.size());
    } else {
        const float zoom = g_app->preview_zoom, x = g_app->preview_pan_x, y = g_app->preview_pan_y;
        const int turns = g_app->preview_rotation_quarters;
        update_preview_texture();   // starts unturned at the fitted size
        g_app->preview_zoom = zoom;
        g_app->preview_pan_x = x;
        g_app->preview_pan_y = y;
        g_app->preview_rotation_quarters = turns;
    }
    gfx::set_rotation(g_app->preview_rotation_quarters);
    gfx::set_view(g_app->preview_zoom, g_app->preview_pan_x, g_app->preview_pan_y);
}

bool any_lost() { return gfx::device_lost() || r::device_lost() || bv::device_lost(); }

void tell_tool_views() {
    const auto tools = g_app->on_game_views_emptied;   // one may close its window
    for (const auto& [owner, emptied] : tools)
        if (emptied) emptied();
}

/// All three start over: what took one device takes the others in the same moment or the next.
bool start_over(bool show_again) {
    // Game 1:1 starts, and loads its model, when it is painted next (sync_bgfx_view), turned as it
    // was and at the same playhead. A Character Creation window draws on the same device: that is
    // there at once, for its next Build.
    const bool others = bv::view_count() > 0;
    g_app->bgfx_turn_kept.reset();
    if (show_again && bv::has_model()) {
        if (g_app->bgfx_view_active) carry_anim_from_bgfx();
        g_app->bgfx_turn_kept = bv::view_turn();
    }
    bv::shutdown();
    gfx::shutdown();
    bool ok = r::recover_device(g_app->hwnd_model, show_again ? model_on_show() : nullptr);
    ok = gfx::recover_device(g_app->hwnd_preview) && ok;
    g_app->bgfx_model_loaded = false;
    if (others) bv::initialize(g_app->hwnd_model_bgfx);
    if (others) tell_tool_views();
    if (ok && show_again) put_picture_back();
    for (const HWND view : {g_app->hwnd_preview, g_app->hwnd_model, g_app->hwnd_model_bgfx})
        if (view) InvalidateRect(view, nullptr, FALSE);
    return ok;
}

void give_up() {
    g_app->views_down = true;
    g_app->bgfx_turn_kept.reset();
    gfx::shutdown();
    r::shutdown();
    bv::shutdown();
    tell_tool_views();
    g_app->bgfx_model_loaded = true;   // no try on every paint
    say_view_gone(g_app->hwnd_main);
}

/// Stops an atlas export before its device goes (it keeps what it made there between two steps),
/// and says so once the views are back.
struct StoppedExport {
    const bool any = stop_atlas_export();
    ~StoppedExport() {
        if (any && g_app)
            popup_notice(g_app->hwnd_main, L"The graphics card was reset, so the atlas export stopped. Please export it again.",
                         L"castlemist", MB_ICONWARNING);
    }
};

} // namespace

bool lost_again(ULONGLONG& last) {
    const ULONGLONG now = GetTickCount64();
    const bool again = last && now - last < 30'000;
    last = now;
    return again;
}

void say_view_gone(HWND owner) {
    if (g_app) {   // several views go together: one message
        const ULONGLONG now = GetTickCount64(), said = std::exchange(g_app->said_view_gone, now);
        if (said && now - said < 5'000) return;
    }
    popup_notice(owner, L"The graphics card was reset and the picture could not be shown again. Open the file again to see it.",
                 L"castlemist", MB_ICONWARNING);
}

void check_lost_views() {
    if (!g_app || g_app->views_down || !any_lost()) return;
    const StoppedExport stopped;
    g_app->ask_card_again = true;
    if (lost_again(g_app->last_device_loss) || !start_over(true)) return give_up();
    if (g_app->hwnd_status_label)
        SetWindowTextW(g_app->hwnd_status_label, L"The graphics card was reset. The view was loaded again.");
}

void wake_lost_views() {
    if (!g_app) return;
    g_app->bgfx_turn_kept.reset();
    if (!g_app->views_down && !any_lost()) {
        // Lost during a driver update, the views came back in software: once the card is there, on
        // it. Not under a Character Creation window, which would lose its character.
        if (!g_app->ask_card_again || !r::drawn_in_software() || bv::view_count() > 0 || !r::card_ready()) return;
        g_app->ask_card_again = false;   // once: a card these views cannot use is not asked for at every file
    } else {
        g_app->ask_card_again = true;
        g_app->last_device_loss = GetTickCount64();
    }
    const StoppedExport stopped;
    g_app->views_down = !start_over(false);
    if (g_app->views_down) give_up();
}

} // namespace castlemist::ui
