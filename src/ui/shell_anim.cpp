/// @file
/// @brief The animation viewer's reach into the classic preview pane
///        (castlemist/ui/shell_anim.h, "bridge"): which entry is on show, the host
///        model in the 3D view, the clip on it and the playhead.

#include "castlemist/ui/shell_anim.h"

#include "detail/app_state.h"

#include <commctrl.h>

#include <algorithm>
#include <cstring>
#include <cwchar>

#include "castlemist/core/packfile.h"
#include "castlemist/core/text.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/model_renderer.h"

namespace castlemist::ui::shell {
namespace {

const wchar_t kHostPref[] = L"ShellAnimHostFile";
const wchar_t kGraphModelPref[] = L"ShellAnimGraphModel";

/// The clip chooser's items for the model on show, as apply_extracted_entry fills
/// them: the rest item, then every clip with its length.
void fill_clip_combo() {
    namespace r = castlemist::render;
    SendMessageW(g_app->hwnd_anim_combo, CB_RESETCONTENT, 0, 0);
    const int n = r::animation_count();
    if (n <= 0) return;
    SendMessageW(g_app->hwnd_anim_combo, CB_ADDSTRING, 0,
                 reinterpret_cast<LPARAM>(r::has_skeleton() ? L"Bind pose (rest)" : L"Rest (no clip)"));
    for (int i = 0; i < n; ++i) {
        const char* nm = r::animation_name(i);
        std::wstring item = castlemist::core::utf8_label(nm ? nm : "", 95, L"clip");
        wchar_t dur[64];
        swprintf(dur, 64, L"  (%.2fs)", r::animation_duration(i));
        item += dur;
        SendMessageW(g_app->hwnd_anim_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item.c_str()));
    }
    SendMessageW(g_app->hwnd_anim_combo, CB_SETCURSEL, 0, 0);
}

void repaint_model() {
    if (g_app->hwnd_model) InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
    if (g_app->bgfx_view_active && g_app->hwnd_model_bgfx) InvalidateRect(g_app->hwnd_model_bgfx, nullptr, FALSE);
}

} // namespace

int anim_entry_kind() {
    if (!g_app || !g_app->has_loaded_entry) return 0;
    const std::vector<uint8_t>& b = g_app->current_entry().decompressed;
    if (castlemist::core::is_packfile(b, "anic")) return castlemist::core::has_chunk(b, "mach") ? 2 : 0;
    if (!castlemist::core::is_packfile(b, "MODL")) return 0;
    // No meshes: no GEOM chunk, or the empty one an animation bank carries (28 to 32
    // bytes in the archive of 2026-12; a GEOM with meshes runs to kilobytes).
    bool anim = false, meshes = false;
    for (const castlemist::core::PackfileChunk& c : castlemist::core::chunks(b)) {
        if (std::memcmp(c.name, "ANIM", 4) == 0) anim = true;
        if (std::memcmp(c.name, "GEOM", 4) == 0 && c.size >= 128) meshes = true;
    }
    return anim && !meshes ? 1 : 0;
}

AnimEntry anim_entry() {
    AnimEntry e;
    e.kind = anim_entry_kind();
    if (!e.kind) return e;
    e.base = g_app->current_mft_index + 1;
    e.bytes = std::make_shared<const std::vector<uint8_t>>(g_app->current_entry().decompressed);
    e.dat_path = g_app->data_gw2.file_info.file_path;
    return e;
}

const void* anim_model_on_show(size_t* clips) {
    if (clips) *clips = 0;
    if (!g_app || !g_app->has_loaded_entry) return nullptr;
    const ExtractedEntry& e = g_app->current_entry();
    if (e.kind != PreviewKind::Model || !e.model || e.model->meshes.empty()) return nullptr;
    if (clips) *clips = e.model->animClips.size();
    return e.model.get();
}

std::shared_ptr<const castlemist::extract::AnimFileView> anim_model_clips() {
    // An animation file's meshes are its host's.
    if (!anim_model_on_show(nullptr) || anim_entry_kind()) return nullptr;
    return anim_model_clips(*g_app->current_entry().model);
}

void anim_show_host(const std::shared_ptr<ModelPreview>& host, uint32_t host_file) {
    if (!g_app || !g_app->has_loaded_entry || !host) return;
    // The entry stays what it is (its bytes feed Structure, Hex, Raw and the raw
    // exports); only what the 3D view shows of it changes.
    ExtractedEntry e = (g_app->current_entry_owner.use_count() == 1)
                           ? std::move(g_app->current_entry()) : g_app->current_entry();
    e.kind = PreviewKind::Model;
    e.model = std::make_shared<ModelPreview>(*host);
    // A loose file stays loose: apply_extracted_entry forgets the path (it is made
    // for archive rows), and without it the next host would fail the session's
    // current-entry check and a name refresh would bring back the archive row's
    // header. The inspector names the file again, as open_loose_file_path left it.
    const uint32_t row = g_app->current_mft_index;
    if (g_app->keep_loose_across([&] { apply_extracted_entry(row, std::move(e)); })) {
        castlemist::info::show_loose_info(g_app->hwnd_info, g_app->current_entry(), g_app->loose_path,
                                          g_app->loose_bytes);
    }
    // "Game 1:1" loads the host by its own archive row and takes the clips on show here
    // (sync_bgfx_view).
    g_app->anim_host_base = host_file ? get_by_base_id(g_app->data_gw2, host_file) : 0;
    g_app->bgfx_model_loaded = false;
    update_game_view_state();
    if (g_app->hwnd_model_bgfx) InvalidateRect(g_app->hwnd_model_bgfx, nullptr, FALSE);
    // A rig without a mesh is only visible as its bones.
    if (host->meshes.empty() && castlemist::render::has_skeleton()) {
        g_app->show_skeleton = true;
        SendMessageW(g_app->hwnd_skel_toggle, BM_SETCHECK, BST_CHECKED, 0);
        castlemist::render::set_show_skeleton(true);
        repaint_model();
    }
}

bool anim_set_clips(const ModelPreview* carrier) {
    namespace r = castlemist::render;
    if (!g_app || !g_app->has_loaded_entry || g_app->current_entry().kind != PreviewKind::Model ||
        !g_app->current_entry().model)
        return false;
    ModelPreview& model = *g_app->current_entry().model;
    static const ModelPreview kNone;
    const ModelPreview& from = carrier ? *carrier : kNone;
    model.animationTokens = from.animationTokens;
    model.animClips = from.animClips;
    model.animClipBank = from.animClipBank;
    model.animClipTokens = from.animClipTokens;
    model.animClipErrors = from.animClipErrors;
    model.animClipMoveSpeed = from.animClipMoveSpeed;
    model.clipFootDowns = from.clipFootDowns;
    model.animClipVis = from.animClipVis;
    model.animClipAims = from.animClipAims;
    model.animClipConsts = from.animClipConsts;
    model.animClipUvs = from.animClipUvs;
    model.animClipEffectTracks = from.animClipEffectTracks;

    // The classic transport lets go first: its Play button and timer follow the
    // renderer, which the shell's own clock drives from here.
    SendMessageW(g_app->hwnd_anim_play, BM_SETCHECK, BST_UNCHECKED, 0);
    r::set_model_clips(model);
    fill_clip_combo();
    g_app->anim_seek_dragging = false;
    if (r::animation_count() > 0) {
        r::set_animation(0);
        SendMessageW(g_app->hwnd_anim_combo, CB_SETCURSEL, 1, 0);
    }
    // Game 1:1 plays the same clip on the same model when it has it loaded; otherwise its
    // next load takes the clips (sync_bgfx_view).
    if (g_app->anim_host_base && g_app->bgfx_model_loaded && castlemist::gw2bgfxview::has_model()) {
        castlemist::gw2bgfxview::set_model_clips(model);
        carry_anim_to_bgfx();
    } else {
        castlemist::gw2bgfxview::set_playing(false);
        castlemist::gw2bgfxview::set_animation(-1);
        g_app->bgfx_model_loaded = false;
    }
    update_anim_seek_ui(true);
    sync_anim_timer();
    repaint_model();
    return true;
}

void anim_seek(float seconds) {
    namespace r = castlemist::render;
    if (!g_app || r::current_animation() < 0) return;
    const float dur = r::animation_duration(r::current_animation());
    const float t = std::clamp(seconds, 0.0f, std::max(0.0f, dur));
    r::set_anim_time(t);
    castlemist::gw2bgfxview::set_anim_time(t);
    update_anim_seek_ui(false);
    repaint_model();
}

void anim_seek_parts(const std::vector<float>& parts, float seconds) {
    namespace r = castlemist::render;
    if (!g_app || r::current_animation() < 0) return;
    size_t part = 0;
    while (part + 1 < parts.size() && seconds >= parts[part]) seconds -= parts[part++];
    const int clip = static_cast<int>(part);
    if (!parts.empty() && clip < r::animation_count() && r::current_animation() != clip) {
        r::set_animation(clip);
        castlemist::gw2bgfxview::set_animation(clip);
        SendMessageW(g_app->hwnd_anim_combo, CB_SETCURSEL, static_cast<WPARAM>(clip) + 1, 0);
    }
    anim_seek(seconds);
}

float anim_clip_duration() {
    namespace r = castlemist::render;
    const int clip = r::current_animation();
    return clip >= 0 ? r::animation_duration(clip) : 0.0f;
}

void anim_viewer_enable(bool on) { castlemist::extract::set_animation_entries_light(on); }

uint32_t anim_remembered_host() { return g_app ? read_ui_pref_dword(kHostPref).value_or(0) : 0; }
void anim_remember_host(uint32_t fileId) {
    if (g_app) write_ui_pref_dword(kHostPref, fileId);
}
uint32_t anim_remembered_graph_model() { return g_app ? read_ui_pref_dword(kGraphModelPref).value_or(0) : 0; }
void anim_remember_graph_model(uint32_t fileId) {
    if (g_app) write_ui_pref_dword(kGraphModelPref, fileId);
}

} // namespace castlemist::ui::shell
