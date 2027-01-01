/// @file
/// @brief The model toolbar's Portrait button (castlemist/ui/shell_model_info.h, portrait_state).

#include "castlemist/ui/shell_model_info.h"

#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/photo.h"
#include "castlemist/render/portrait_view.h"
#include "castlemist/render/pose_view.h"
#include "detail/app_state.h"

namespace castlemist::ui::shell {
namespace {

namespace r = castlemist::render;
namespace gv = castlemist::gw2bgfxview;
namespace ex = castlemist::extract;

struct Shown {
    uint64_t upload = 0;     ///< the model the rest is about
    int count = 0;
    int index = 0;           ///< the portrait shown last
    int clip = -1;           ///< the pose the button took, -1: the user's own
    std::optional<ex::PortraitCamera> camera;
} g_shown;

const Shown& shown() {
    if (const uint64_t now = r::model_edits().upload; now != g_shown.upload) {
        g_shown = {};
        g_shown.upload = now;
        g_shown.count = r::portrait_count();
    }
    return g_shown;
}

bool model_on_show() {
    if (!g_app || !g_app->has_loaded_entry || r::scene_shown()) return false;
    const ExtractedEntry& e = g_app->current_entry();
    return e.kind == PreviewKind::Model && !e.collision && e.model;
}

bool there() { return g_app->bgfx_view_active ? gv::at_portrait() : r::at_portrait(); }

void pick_clip(int clip) {
    SendMessageW(g_app->hwnd_anim_combo, CB_SETCURSEL, static_cast<WPARAM>(clip + 1), 0);   // the first line is the rest
    r::set_playing(false);
    r::set_animation(clip);
    gv::set_playing(false);
    gv::set_animation(clip);
    update_anim_seek_ui(true);
    sync_anim_timer();
}

void repaint() {
    InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
    if (g_app->hwnd_model_bgfx) InvalidateRect(g_app->hwnd_model_bgfx, nullptr, FALSE);
}

} // namespace

ModelPortrait portrait_state() {
    ModelPortrait p;
    if (!model_on_show()) return p;
    p.shown = shown().count > 0;
    p.ok = p.shown && (g_app->bgfx_view_active || !r::lod_side_by_side());
    p.on = p.ok && there();
    p.more = shown().count > 1;
    return p;
}

void next_portrait() {
    if (!portrait_state().ok) return;
    Shown& s = g_shown;
    // From the rest the model stands as in the game's portraits; a pose the user picked stays.
    if (r::current_animation() < 0 && !r::hand_pose()) {
        const int clip = ex::portrait_clip(*g_app->current_entry().model, !g_app->made_title.empty());
        if (clip >= 0 && clip < r::animation_count()) {
            pick_clip(clip);
            s.clip = clip;
        }
    } else if (g_app->bgfx_view_active && gv::has_model()) {
        r::set_anim_time(gv::anim_time());   // the one on screen has its own playhead
    }
    const int next = there() ? (s.index + 1) % s.count : s.index;
    const auto camera = r::portrait_camera(next);
    if (!camera) return;
    s.index = next;
    s.camera = camera;
    r::place_portrait(*camera);
    if (gv::has_model()) gv::place_portrait(*camera);
    repaint();
}

void end_portrait() {
    Shown& s = g_shown;
    if (!s.camera || !g_app) return;
    s.camera.reset();
    s.index = 0;
    home_main_view();
    if (gv::has_model()) gv::reset_view();
    if (s.clip >= 0 && !r::hand_pose() && r::current_animation() == s.clip && !r::is_playing() && !gv::is_playing()) pick_clip(-1);
    s.clip = -1;
    repaint();
}

void carry_portrait_to_game_view() {
    if (g_shown.camera && g_shown.upload == r::model_edits().upload && r::at_portrait()) gv::place_portrait(*g_shown.camera);
}

} // namespace castlemist::ui::shell
