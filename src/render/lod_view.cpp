/// @file
/// @brief The single model's LOD view: one level at a time, or every level side by side
///        (castlemist/extract/model_lod_view.h has the rules).

#include "detail/state.h"

#include <algorithm>

namespace castlemist::render {

namespace lv = castlemist::extract;

namespace {

std::vector<lv::LodViewMesh> sub_views() {
    std::vector<lv::LodViewMesh> v;
    v.reserve(g_subs.size());
    for (const SubMesh& s : g_subs) v.push_back(s.view);
    return v;
}

} // namespace

void init_lod_view() {
    const std::vector<lv::LodViewMesh> views = sub_views();
    const std::vector<lv::LodViewKind> roles = lv::lod_view_roles(views);
    for (size_t i = 0; i < g_subs.size(); ++i) {
        if (roles[i] == lv::LodViewKind::StandIn) g_subs[i].label += " - far stand-in";
        if (roles[i] == lv::LodViewKind::StandIn2) g_subs[i].label += " - far stand-in 2";
    }
    g_lod_levels = lv::lod_view_levels(views);
    // Every level's selection, once: a level change and each side-by-side copy just copy it.
    g_lod_cells.assign(g_lod_levels.size() * g_subs.size(), LodCell{});
    for (size_t l = 0; l < g_lod_levels.size(); ++l) {
        const std::vector<int> sets = lv::lod_view_select(views, g_lod_levels[l]);
        for (size_t i = 0; i < g_subs.size(); ++i) {
            const SubMesh& s = g_subs[i];
            LodCell& cell = g_lod_cells[l * g_subs.size() + i];
            if (sets[i] < 0 || s.lodRanges.empty()) continue;
            cell.set = std::clamp(sets[i], 0, static_cast<int>(s.lodRanges.size()) - 1);   // apply_lod's clamp
            cell.start = s.lodRanges[static_cast<size_t>(cell.set)].first;
            cell.count = s.lodRanges[static_cast<size_t>(cell.set)].second;
        }
    }
    g_lod_saved.clear();
    g_lod_saved.reserve(g_subs.size());
    apply_lod_level(0);
}

void apply_lod_level(int level) {
    if (g_lod_levels.empty()) return;
    g_lod_level = std::clamp(level, 0, static_cast<int>(g_lod_levels.size()) - 1);
    if (g_lod_cells.size() != g_lod_levels.size() * g_subs.size()) return;
    const LodCell* row = g_lod_cells.data() + static_cast<size_t>(g_lod_level) * g_subs.size();
    for (size_t i = 0; i < g_subs.size(); ++i) {
        SubMesh& s = g_subs[i];
        s.visible = row[i].set >= 0 && !s.discarded;
        // A hidden submesh keeps its own pick (UV map and texture inspection read it).
        if (!s.visible) continue;
        s.lod = row[i].set;
        s.indexStart = row[i].start;
        s.indexCount = row[i].count;
    }
}

namespace {

/// The single model's world matrix without a copy offset: the object (gizmo) transform, then
/// the orbit (model_matrix with g_copy_offset_x 0).
Mat4 copy_matrix() { return gizmo_identity() ? giz_view_transform() : mul(object_matrix(), giz_view_transform()); }

bool row_shown() { return g_lod_side_by_side && g_lod_levels.size() >= 2; }

} // namespace

float lod_copy_radius() {
    const Mat4 m = copy_matrix();
    const float lin[9] = {m.m[0], m.m[1], m.m[2], m.m[4], m.m[5], m.m[6], m.m[8], m.m[9], m.m[10]};
    return lv::lod_view_scaled_radius(g_radius, lin);
}

void lod_copy_half_extents(float out[3]) {
    const Mat4 m = copy_matrix();
    const float lin[9] = {m.m[0], m.m[1], m.m[2], m.m[4], m.m[5], m.m[6], m.m[8], m.m[9], m.m[10]};
    lv::lod_view_drawn_half_extents(g_half_extent, lin, out);
}

float lod_copy_spacing() {
    float half[3];
    lod_copy_half_extents(half);
    const float aspect = static_cast<float>(g_w) / static_cast<float>(std::max(1, g_h));   // main_camera's
    return lv::lod_view_row_half_width(half, lod_copy_radius(), 0.5f * kMainFovY, aspect);
}

int lod_primary_copy() {
    return row_shown() ? lv::lod_view_primary_copy(static_cast<int>(g_lod_levels.size())) : 0;
}

float lod_primary_offset() {
    if (!row_shown()) return 0.0f;
    return lv::lod_view_offset(lod_primary_copy(), static_cast<int>(g_lod_levels.size()), lod_copy_spacing());
}

bool lod_row_camera(float aspect, float halfFovY, float& camDist, float& zn, float& zf) {
    if (!row_shown()) return false;
    // The model's centre as drawn, relative to the point the camera looks at (g_center);
    // the camera has no rotation, so world axes are view axes.
    const Mat4 m = copy_matrix();
    const Vec3 c = g_center;
    const float cx = c.x * m.m[0] + c.y * m.m[4] + c.z * m.m[8] + m.m[12] - c.x;
    const float cy = c.x * m.m[1] + c.y * m.m[5] + c.z * m.m[9] + m.m[13] - c.y;
    const float cz = c.x * m.m[2] + c.y * m.m[6] + c.z * m.m[10] + m.m[14] - c.z;
    float half[3];
    lod_copy_half_extents(half);
    const lv::LodViewCamera cam =
        lv::lod_view_row_camera(static_cast<int>(g_lod_levels.size()), half, lod_copy_radius(), cx, cy, cz,
                                halfFovY, aspect, g_dist / g_home_dist, g_radius);
    camDist = cam.distance;
    zn = cam.zNear;
    zf = cam.zFar;
    return true;
}

// ---- public API (model_renderer.h) ----------------------------------------

int lod_level_count() { return static_cast<int>(g_lod_levels.size()); }

const char* lod_level_label(int i) {
    return (i >= 0 && i < static_cast<int>(g_lod_levels.size())) ? g_lod_levels[static_cast<size_t>(i)].label.c_str()
                                                                 : "";
}

void set_lod_level(int level) { apply_lod_level(level); }

int lod_level() { return g_lod_level; }

bool submesh_visible(int i) {
    return i >= 0 && i < static_cast<int>(g_subs.size()) && g_subs[static_cast<size_t>(i)].visible;
}

int lod_level_triangles(int i) {
    return (i >= 0 && i < static_cast<int>(g_lod_stats.size())) ? g_lod_stats[static_cast<size_t>(i)].triangles : 0;
}

bool lod_level_same_as_previous(int i) {
    return i >= 0 && i < static_cast<int>(g_lod_stats.size()) && g_lod_stats[static_cast<size_t>(i)].sameAsPrevious;
}

bool lod_levels_identical() { return lv::lod_view_levels_identical(g_lod_stats); }

ShownNumbers shown_numbers() {
    ShownNumbers n;
    if (!g_has_model) return n;
    const auto add = [&n](const SubMesh& s, int set) {
        if (set < 0 || set >= static_cast<int>(s.lodRanges.size())) return;
        n.triangles += s.lodRanges[static_cast<size_t>(set)].second / 3;
        if (static_cast<size_t>(set) < s.lodVerts.size()) n.vertices += s.lodVerts[static_cast<size_t>(set)];
        n.uvSets = std::max(n.uvSets, s.uvSets);
    };
    if (row_shown() && g_lod_cells.size() == g_lod_levels.size() * g_subs.size()) {
        for (size_t c = 0; c < g_lod_cells.size(); ++c) {
            const SubMesh& s = g_subs[c % g_subs.size()];
            if (s.partShown) add(s, g_lod_cells[c].set < 0 && s.tickedOn ? s.lod : g_lod_cells[c].set);
        }
        return n;
    }
    for (const SubMesh& s : g_subs)
        if (s.drawn()) add(s, s.lod);
    return n;
}

float camera_distance() {
    if (!g_has_model) return 0.0f;
    Vec3 eye;
    Mat4 view, proj;
    main_camera(eye, view, proj);
    return g_center.z - eye.z;   // the camera looks along +z at g_center
}

void set_lod_side_by_side(bool on) { g_lod_side_by_side = on; }

bool lod_side_by_side() { return g_lod_side_by_side; }

} // namespace castlemist::render
