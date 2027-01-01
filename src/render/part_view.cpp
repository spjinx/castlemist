/// @file
/// @brief Which parts of the single model are drawn: the clip's visibility keys at the playhead
///        and the user's own picks (castlemist/extract/clip_visibility.h has the rules).

#include "detail/state.h"

namespace castlemist::render {

void init_parts(const ModelPreview& model) {
    g_parts = castlemist::extract::PartVisibility{};
    for (const SubMesh& s : g_subs) {
        const ModelMeshCPU& m = model.meshes[static_cast<size_t>(s.ordinal)];
        g_parts.add(m.sourceIndex >= 0 ? static_cast<uint32_t>(m.sourceIndex) : static_cast<uint32_t>(s.ordinal),
                    m.visBone, castlemist::extract::mesh_flags_lod_proxy(m.meshFlags));
    }
    set_part_clips(model);
}

void set_part_clips(const ModelPreview& model) {
    g_parts.set_clips(model.animClipVis, castlemist::extract::rest_visibility_clip(
                                             model.animClips.size(), [&](size_t i) { return model.animClips[i].name; }));
    update_parts();
}

void update_parts() {
    const bool on = g_clip_index >= 0 && g_clip_index < static_cast<int>(g_clips.size());
    if (!g_parts.update(on ? g_clip_index : -1, on ? g_anim_time : 0.0f)) return;
    for (size_t i = 0; i < g_subs.size(); ++i) {
        g_subs[i].partShown = g_parts.shown(i);
        g_subs[i].tickedOn = g_parts.ticked_on(i) && g_parts.far_copy(i);
    }
}

// ---- public API (model_renderer.h) ----------------------------------------

uint32_t part_slot(int i) { return i >= 0 ? g_parts.slot(static_cast<size_t>(i)) : 0; }
bool part_shown(int i) { return i >= 0 && g_parts.shown(static_cast<size_t>(i)); }
int part_state(int i) {
    if (i < 0 || i >= static_cast<int>(g_subs.size())) return -1;
    const SubMesh& s = g_subs[static_cast<size_t>(i)];
    if (s.drawn()) return 1;
    return s.visible || (!s.discarded && part_far_copy(i)) ? 0 : -1;
}
bool part_far_copy(int i) { return i >= 0 && g_parts.far_copy(static_cast<size_t>(i)); }
bool part_picked(int i) { return i >= 0 && g_parts.picked(static_cast<size_t>(i)); }
void set_part_shown(int i, bool on) {
    if (i < 0) return;
    g_parts.pick(static_cast<size_t>(i), on);
    update_parts();
}
void reset_parts() {
    g_parts.clear_picks();
    update_parts();
}

} // namespace castlemist::render
