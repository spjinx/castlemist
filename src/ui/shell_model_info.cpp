/// @file
/// @brief The Inspect panel's facts about the model on show (castlemist/ui/shell_model_info.h).

#include "castlemist/ui/shell_model_info.h"

#include "detail/app_state.h"
#include "detail/submesh_names.h"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <set>

#include "castlemist/render/aim_view.h"
#include "castlemist/render/ground_view.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/photo.h"
#include "castlemist/render/plant_view.h"
#include "castlemist/render/spring_view.h"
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

constexpr const wchar_t* kSwingPref = L"ModelSwingingParts";
constexpr const wchar_t* kWindPref = L"ModelPlantWind";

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
        const int state = game ? gv::part_state(r::part_slot(p.index)) : r::part_state(p.index);
        if (state < 0) continue;
        out.push_back(p);
        out.back().vertices = r::submesh_vertices(p.index, game ? 0 : r::submesh_lod(p.index));   // "Game 1:1" draws LOD 0
        out.back().shown = state == 1;
        out.back().picked = r::part_picked(p.index);
        out.back().far_copy = r::part_far_copy(p.index);
        if (out.back().far_copy) out.back().mesh = L"far copy";
    }
    std::stable_partition(out.begin(), out.end(), [](const ModelPart& p) { return !p.far_copy; });
    return out;
}

std::string model_parts_title(const std::vector<ModelPart>& parts) {
    if (parts.empty()) return {};
    const auto far_ones = static_cast<size_t>(std::count_if(parts.begin(), parts.end(), [](const ModelPart& p) { return p.far_copy; }));
    const bool beside = far_ones < parts.size();
    const auto shown = static_cast<size_t>(
        std::count_if(parts.begin(), parts.end(), [&](const ModelPart& p) { return p.shown && !(beside && p.far_copy); }));
    std::string s = "Parts: " + format_count(shown) + " of " + format_count(beside ? parts.size() - far_ones : far_ones) + " shown";
    if (beside && far_ones) s += ", " + format_count(far_ones) + (far_ones == 1 ? " far copy" : " far copies");
    return s;
}

void show_model_part(int index, bool on) {
    if (!parts_model() || index < 0 || index >= r::submesh_count()) return;
    r::set_part_shown(index, on);
    if (parts_have_own_slots()) gv::set_part_shown(r::part_slot(index), on);
    repaint_views();
}

void hide_model_parts() {
    // A far copy that is off anyway needs no choice: it would then be off at the far level too.
    for (const ModelPart& p : model_parts())
        if (p.shown || !p.far_copy) show_model_part(p.index, false);
}

void reset_model_parts() {
    r::reset_parts();
    gv::reset_parts();
    repaint_views();
}

void carry_parts_to_game_view() {
    gv::release_shapes();
    for (const castlemist::extract::HeldShape& s : r::model_look().shapes) gv::hold_shape(s.name, s.weight);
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
            if (it == g_shapes.shapes.end()) it = g_shapes.shapes.insert(it, BlendShape{t.name, 0, {}, 0, false});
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
    if (!model) return {};
    std::vector<BlendShape> out = listed_shapes(model);
    const bool game = g_app->bgfx_view_active;
    if (game ? gv::has_clip_shapes() : r::has_clip_shapes())   // the clip has its say in them
        for (BlendShape& s : out) s.weight = game ? gv::shape_weight(s.name) : r::shape_weight(s.name);
    return out;
}

std::string blend_shape_reach(const BlendShape& s) {
    return format_count(s.vertices) + (s.vertices == 1 ? " vertex" : " vertices") + " \xC2\xB7 " +
           (s.meshes.size() == 1 ? "mesh " + std::to_string(s.meshes[0]) : format_count(s.meshes.size()) + " meshes");
}

bool blend_shapes_move() { return g_app && (!g_app->bgfx_view_active || gv::has_clip_shapes()); }

void set_blend_shape(const std::string& name, float weight) {
    const std::shared_ptr<const ModelPreview> model = parts_model();
    if (!model || !(weight >= 0.0f)) return;
    std::vector<BlendShape>& shapes = listed_shapes(model);
    const auto it = std::find_if(shapes.begin(), shapes.end(), [&](const BlendShape& s) { return s.name == name; });
    weight = std::min(weight, 1.0f);
    if (it == shapes.end() || (it->weight == weight && it->held)) return;
    it->weight = weight;
    it->held = true;
    gv::hold_shape(name, weight);
    if (r::has_clip_shapes()) r::hold_shape(name, weight);
    else
        for (const int mesh : it->meshes) pose_mesh(*model, static_cast<size_t>(mesh), shapes);
    repaint_views();
}

void reset_blend_shapes() {
    const std::shared_ptr<const ModelPreview> model = parts_model();
    if (!model) return;
    for (const BlendShape& s : listed_shapes(model))
        if (s.held && s.weight != 0) set_blend_shape(s.name, 0.0f);
    for (BlendShape& s : listed_shapes(model)) s.held = false;
    r::release_shapes();
    gv::release_shapes();
    repaint_views();
}

float model_speed() { return r::playback_speed(); }

void set_model_speed(float speed) {
    r::set_playback_speed(speed);
    gv::set_playback_speed(speed);
}

LookAtCamera look_at_camera() {
    LookAtCamera l;
    if (!g_app || !g_app->has_loaded_entry || r::scene_shown()) return l;
    l.ok = r::can_look_at_camera();
    l.on = l.ok && r::looks_at_camera();
    if (!l.ok) l.note = r::has_skeleton() ? "The game has no look settings for this model's bones" : "This model has no bones to turn";
    else if (l.on && !r::aim_setting()) l.note = "This clip keeps its own look";
    return l;
}

void set_look_at_camera(bool on) {
    r::set_look_at_camera(on);
    gv::set_look_at_camera(on);
    repaint_views();
}

GroundUnder ground_under() {
    GroundUnder u;
    if (!g_app || !g_app->has_loaded_entry || r::scene_shown()) return u;
    u.ok = r::can_stand_on_ground();
    u.ground = r::ground();
    if (!u.ok) u.note = r::has_skeleton() ? "The game does not put this model's feet on the ground" : "This model has no bones to move";
    return u;
}

void set_ground_under(const castlemist::extract::SlopedGround& ground) {
    if (ground.on && !r::ground().on) {   // the grid shows it
        r::set_show_grid(true);
        SendMessageW(g_app->hwnd_gizmo_grid, BM_SETCHECK, BST_CHECKED, 0);
    }
    r::set_ground(ground);
    gv::set_ground(ground);
    repaint_views();
}

SwingingParts swinging_parts() {
    return {g_app && g_app->has_loaded_entry && !r::scene_shown() && r::has_springs(), r::springs_swing()};
}

void set_swinging_parts(bool on) {
    r::set_springs_swing(on);
    write_ui_pref_dword(kSwingPref, on);
    repaint_views();
}

void restore_swinging_parts() { r::set_springs_swing(read_ui_pref_dword(kSwingPref).value_or(1) != 0); }

PlantWind plant_wind() {
    return {g_app && g_app->has_loaded_entry && !r::scene_shown() && (r::has_plants() || r::has_windy_effects()), r::plants_in_wind()};
}

void set_plant_wind(bool on) {
    r::set_plants_in_wind(on);
    write_ui_pref_dword(kWindPref, on);
    repaint_views();
}

void restore_plant_wind() { r::set_plants_in_wind(read_ui_pref_dword(kWindPref).value_or(1) != 0); }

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
