/// @file
/// @brief The Inspect panel's facts about the model on show (castlemist/ui/shell_model_info.h).

#include "castlemist/ui/shell_model_info.h"

#include "detail/app_state.h"
#include "detail/submesh_names.h"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <set>

#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_catalog.h"

namespace castlemist::ui::shell {

namespace r = castlemist::render;
namespace gv = castlemist::gw2bgfxview;

ModelFacts model_facts() {
    ModelFacts f;
    if (!g_app || !g_app->has_loaded_entry) return f;
    const ExtractedEntry& e = g_app->current_entry();
    if (e.kind != PreviewKind::Model || !e.model) return f;
    f.model = true;
    f.game_view = g_app->bgfx_view_active;
    f.rig_file = e.model->externalSkeletonRef;
    if (!f.game_view) {
        const r::ShownNumbers n = r::shown_numbers();
        f.vertices = n.vertices;
        f.triangles = n.triangles;
        f.uv_sets = n.uvSets;
        f.distance = r::camera_distance();
    }
    if (r::has_skeleton()) {
        const castlemist::extract::RigNodeCounts c = r::skeleton_nodes();
        f.bones = c.bones;
        f.attach = c.attach;
        f.helpers = c.helpers;
    }
    f.helpers_shown = r::show_skeleton_helpers();
    return f;
}

void show_skeleton_helpers(bool on) {
    castlemist::render::set_show_skeleton_helpers(on);
    if (g_app && g_app->hwnd_model) InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
}

namespace {

/// The parts' names, decoded once per model.
struct PartNames {
    std::weak_ptr<const ModelPreview> model;
    std::vector<ModelPart> parts;
};
PartNames g_part_names;

std::shared_ptr<const ModelPreview> parts_model() {
    if (!g_app || !g_app->has_loaded_entry || r::scene_shown()) return nullptr;
    const ExtractedEntry& e = g_app->current_entry();
    return e.kind == PreviewKind::Model ? e.model : nullptr;
}

const std::vector<ModelPart>& named_parts(const std::shared_ptr<const ModelPreview>& model) {
    const size_t n = static_cast<size_t>(std::max(0, r::submesh_count()));
    if (g_part_names.model.lock() == model && g_part_names.parts.size() == n) return g_part_names.parts;
    g_part_names.model = model;
    g_part_names.parts.assign(n, {});
    for (size_t i = 0; i < n; ++i) {
        ModelPart& p = g_part_names.parts[i];
        p.index = static_cast<int>(i);
        const std::wstring number = L"esh " + std::to_wstring(i);   // the Submesh list's "mesh 3"
        p.name = submesh_name_tag(submesh_name(r::submesh_mesh_name(p.index)));
        if (p.name.empty()) p.name = L"M" + number;
        else p.mesh = L"m" + number;
    }
    return g_part_names.parts;
}

/// Whether the parts' file mesh numbers tell them apart. Two of the same come from a model put
/// together from several files, which "Game 1:1" does not draw.
bool parts_have_own_slots() {
    std::set<uint32_t> seen;
    for (int i = 0; i < r::submesh_count(); ++i)
        if (!seen.insert(r::part_slot(i)).second) return false;
    return true;
}

void repaint_views() {
    if (!g_app) return;
    if (g_app->hwnd_model) InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
    if (g_app->hwnd_model_bgfx) InvalidateRect(g_app->hwnd_model_bgfx, nullptr, FALSE);
}

} // namespace

std::vector<ModelPart> model_parts() {
    const std::shared_ptr<const ModelPreview> model = parts_model();
    if (!model) return {};
    const bool game = g_app->bgfx_view_active;
    if (game && (!gv::has_model() || !parts_have_own_slots())) return {};
    std::vector<ModelPart> out;
    for (const ModelPart& p : named_parts(model)) {
        const int state = game ? gv::part_state(r::part_slot(p.index)) : r::submesh_visible(p.index) ? r::part_shown(p.index) : -1;
        if (state < 0) continue;
        out.push_back(p);
        out.back().vertices = r::submesh_vertices(p.index, game ? 0 : r::submesh_lod(p.index));   // "Game 1:1" draws LOD 0
        out.back().shown = state == 1;
        out.back().picked = r::part_picked(p.index);
    }
    return out;
}

void show_model_part(int index, bool on) {
    if (!parts_model() || index < 0 || index >= r::submesh_count()) return;
    r::set_part_shown(index, on);
    if (parts_have_own_slots()) gv::set_part_shown(r::part_slot(index), on);
    repaint_views();
}

void hide_model_parts() {
    for (const ModelPart& p : model_parts()) show_model_part(p.index, false);
}

void reset_model_parts() {
    r::reset_parts();
    gv::reset_parts();
    repaint_views();
}

void carry_parts_to_game_view() {
    gv::reset_parts();
    if (!parts_model() || !parts_have_own_slots()) return;
    for (int i = 0; i < r::submesh_count(); ++i)
        if (r::part_picked(i)) gv::set_part_shown(r::part_slot(i), r::part_shown(i));
}

namespace {

/// The shapes of the model on show and their weights, listed once per model.
struct ShapeState {
    std::weak_ptr<const ModelPreview> model;
    uint64_t upload = 0;   ///< r::model_generation(): a new upload is drawn at rest
    std::vector<BlendShape> shapes;
};
ShapeState g_shapes;

std::vector<BlendShape>& listed_shapes(const std::shared_ptr<const ModelPreview>& model) {
    const uint64_t upload = r::model_generation();
    if (g_shapes.model.lock() == model && g_shapes.upload == upload) return g_shapes.shapes;
    g_shapes = {model, upload, {}};
    for (size_t i = 0; i < model->meshes.size(); ++i)
        for (const MorphTargetCPU& t : model->meshes[i].morphs) {
            if (!t.moved) continue;   // one Castlemist made
            auto it = std::find_if(g_shapes.shapes.begin(), g_shapes.shapes.end(),
                                   [&](const BlendShape& s) { return s.name == t.name; });
            if (it == g_shapes.shapes.end()) it = g_shapes.shapes.insert(it, BlendShape{t.name, 0, {}, 0});
            it->vertices += t.moved;
            it->meshes.push_back(static_cast<int>(i));
        }
    return g_shapes.shapes;
}

/// Draws mesh @p mesh again with the weights of now.
void pose_mesh(const ModelPreview& model, size_t mesh, const std::vector<BlendShape>& shapes) {
    size_t first = 0;
    for (size_t i = 0; i < mesh; ++i) first += model.meshes[i].vertices.size();
    const ModelMeshCPU& m = model.meshes[mesh];
    std::vector<float> weights;
    for (const MorphTargetCPU& t : m.morphs) {
        const auto it = std::find_if(shapes.begin(), shapes.end(), [&](const BlendShape& s) { return s.name == t.name; });
        weights.push_back(it == shapes.end() ? t.weight : it->weight);
    }
    const std::vector<GVertex> shaped = shaped_vertices(m, &weights);
    r::update_vertices(first, shaped.data(), shaped.size());
}

} // namespace

std::vector<BlendShape> model_blend_shapes() {
    const std::shared_ptr<const ModelPreview> model = parts_model();
    return model ? listed_shapes(model) : std::vector<BlendShape>();
}

std::string blend_shape_reach(const BlendShape& s) {
    return format_count(s.vertices) + (s.vertices == 1 ? " vertex" : " vertices") + " \xC2\xB7 " +
           (s.meshes.size() == 1 ? "mesh " + std::to_string(s.meshes[0]) : format_count(s.meshes.size()) + " meshes");
}

bool blend_shapes_move() { return g_app && !g_app->bgfx_view_active; }

void set_blend_shape(const std::string& name, float weight) {
    const std::shared_ptr<const ModelPreview> model = parts_model();
    if (!model || !(weight >= 0.0f)) return;
    std::vector<BlendShape>& shapes = listed_shapes(model);
    const auto it = std::find_if(shapes.begin(), shapes.end(), [&](const BlendShape& s) { return s.name == name; });
    weight = std::min(weight, 1.0f);
    if (it == shapes.end() || it->weight == weight) return;
    it->weight = weight;
    for (const int mesh : it->meshes) pose_mesh(*model, static_cast<size_t>(mesh), shapes);
    repaint_views();
}

void reset_blend_shapes() {
    for (const BlendShape& s : model_blend_shapes()) set_blend_shape(s.name, 0.0f);
}

float model_speed() { return r::playback_speed(); }

void set_model_speed(float speed) {
    r::set_playback_speed(speed);
    gv::set_playback_speed(speed);
}

std::string distance_label(float units) {
    if (!(units > 0)) return {};
    char b[64];
    std::snprintf(b, sizeof b, "%.2f m  (%.1f units)", units * 0.0254, units);
    return b;
}

std::string node_count_label(int n, const char* one, const char* many) {
    return format_count(static_cast<size_t>(std::max(0, n))) + " " + (n == 1 ? one : many);
}

RigShare rig_share(const Catalog& c, uint32_t base, uint32_t rig_file) {
    RigShare s;
    s.known = !c.rig_rows.empty();
    if (!s.known) return s;
    const uint32_t holder = rig_file ? base_of_file_id(rig_file) : base;
    if (rig_file && holder != base) s.rig_base = holder;
    // A file can have more than one id, and each model names it by one of them.
    std::vector<uint32_t> files = holder ? file_ids_of_base(holder) : std::vector<uint32_t>();
    if (rig_file && std::find(files.begin(), files.end(), rig_file) == files.end()) files.push_back(rig_file);
    s.bases = models_of_rig(c, files, base);
    return s;
}

} // namespace castlemist::ui::shell
