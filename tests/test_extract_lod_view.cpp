/// @file
/// @brief Tests for the model viewer's LOD levels (model_lod_view.h): which meshes each
///        level draws, the stand-in roles and the side-by-side layout.

#include "test_framework.h"

#include "castlemist/extract/model_lod_view.h"
#include "../tools/sweep/lod_copies.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace castlemist::extract;

namespace {

/// A mesh with @p tris LOD0 triangles and one non-empty lods[] set per entry of @p lodTris
/// (0 = an empty set, which the renderer skips).
ModelMeshCPU mesh(int tris, std::vector<int> lodTris = {}, uint32_t flags = 0) {
    ModelMeshCPU m;
    m.vertices.resize(3);
    m.indices.assign(size_t(tris) * 3, 0);
    for (int t : lodTris) m.lodIndices.emplace_back(size_t(t) * 3, 0);
    m.meshFlags = flags;
    return m;
}

/// A ball of radius 1 around (@p x, 0, 0), @p n steps from pole to pole.
ModelMeshCPU ball(int n, float x = 0, uint32_t flags = 0) {
    ModelMeshCPU m;
    m.meshFlags = flags;
    for (int i = 0; i <= n; ++i)
        for (int k = 0; k <= 2 * n; ++k) {
            const float a = 3.14159265f * float(i) / float(n), b = 3.14159265f * float(k) / float(n);
            GVertex v{};
            v.px = x + std::sin(a) * std::cos(b), v.py = std::sin(a) * std::sin(b), v.pz = std::cos(a);
            m.vertices.push_back(v);
        }
    const auto w = uint32_t(2 * n + 1);
    for (uint32_t i = 0; i < uint32_t(n); ++i)
        for (uint32_t k = 0; k + 1 < w; ++k)
            for (uint32_t at : {i * w + k, i * w + k + 1, i * w + k + w, i * w + k + 1, i * w + k + w + 1, i * w + k + w}) m.indices.push_back(at);
    return m;
}

std::vector<std::string> labels(const std::vector<LodViewLevel>& levels) {
    std::vector<std::string> out;
    for (const LodViewLevel& l : levels) out.push_back(l.label);
    return out;
}

} // namespace

// The flag test the world export also uses (world_lods.h re-exports it).
CM_TEST(lod_view, stand_in_flags) {
    CHECK(mesh_flags_lod_proxy(kMeshFlagLodProxy));
    CHECK(mesh_flags_lod_proxy(kMeshFlagLodProxy2));
    CHECK(mesh_flags_lod_proxy(kMeshFlagLodProxy | 0x80));
    CHECK_FALSE(mesh_flags_lod_proxy(0));
    CHECK_FALSE(mesh_flags_lod_proxy(0x2 | 0x80 | 0x4000));
    CHECK(mesh_is_lod_proxy(mesh(1, {}, kMeshFlagLodProxy)));
    CHECK_FALSE(mesh_is_lod_proxy(mesh(1)));
}

// Submeshes are the meshes with LOD0 indices (render::set_model's rule); sets counts LOD0
// plus each non-empty lods[] entry, as the renderer packs them.
CM_TEST(lod_view, meshes_follow_the_renderer) {
    ModelPreview m;
    m.meshes.push_back(mesh(10, {5, 0, 2}));
    m.meshes.push_back(mesh(0, {3}));                  // no LOD0: no submesh
    m.meshes.push_back(mesh(4, {}, kMeshFlagLodProxy));
    const std::vector<LodViewMesh> v = lod_view_meshes(m);
    CHECK_EQ(v.size(), size_t(2));
    CHECK_EQ(v[0].sets, 3);
    CHECK_EQ(v[0].flags, 0u);
    CHECK_EQ(v[1].sets, 1);
    CHECK_EQ(v[1].flags, kMeshFlagLodProxy);
    CHECK(lod_view_meshes(ModelPreview{}).empty());
}

// No stand-ins: the levels and per-mesh sets are what the "All submeshes" LOD combo always
// gave (max sets, each mesh clamped to its own).
CM_TEST(lod_view, model_without_stand_ins_is_unchanged) {
    const std::vector<LodViewMesh> v = {{3, 0}, {1, 0}, {2, 0x80}};
    const std::vector<LodViewLevel> levels = lod_view_levels(v);
    CHECK(labels(levels) == std::vector<std::string>({"LOD 0", "LOD 1", "LOD 2"}));
    for (int k = 0; k < 3; ++k) CHECK(levels[size_t(k)].kind == LodViewKind::Detail);
    CHECK(lod_view_select(v, levels[0]) == std::vector<int>({0, 0, 0}));
    CHECK(lod_view_select(v, levels[1]) == std::vector<int>({1, 0, 1}));
    CHECK(lod_view_select(v, levels[2]) == std::vector<int>({2, 0, 1}));
}

// No lods[] anywhere: one level, everything drawn at LOD0.
CM_TEST(lod_view, model_without_lods_has_one_level) {
    const std::vector<LodViewMesh> v = {{1, 0}, {1, 0}};
    const std::vector<LodViewLevel> levels = lod_view_levels(v);
    CHECK(labels(levels) == std::vector<std::string>({"LOD 0"}));
    CHECK(lod_view_select(v, levels[0]) == std::vector<int>({0, 0}));
    // No submesh at all still offers LOD 0 (the combo is never empty) and selects nothing.
    const std::vector<LodViewLevel> none = lod_view_levels({});
    CHECK(labels(none) == std::vector<std::string>({"LOD 0"}));
    CHECK(lod_view_select({}, none[0]).empty());
}

// A flag-4 "lod" beside ordinary meshes (3132914): LOD 0 (the default) hides it, its own
// lods[] add no level, and the stand-in level draws it alone.
CM_TEST(lod_view, stand_in_is_its_own_level) {
    const std::vector<LodViewMesh> v = {{3, 0}, {4, kMeshFlagLodProxy}, {2, 0}};
    CHECK(lod_view_roles(v) ==
          std::vector<LodViewKind>({LodViewKind::Detail, LodViewKind::StandIn, LodViewKind::Detail}));
    const std::vector<LodViewLevel> levels = lod_view_levels(v);
    CHECK(labels(levels) == std::vector<std::string>({"LOD 0", "LOD 1", "LOD 2", "Far stand-in"}));
    CHECK(lod_view_select(v, levels[0]) == std::vector<int>({0, -1, 0}));
    CHECK(lod_view_select(v, levels[2]) == std::vector<int>({2, -1, 1}));
    CHECK(lod_view_select(v, levels[3]) == std::vector<int>({-1, 0, -1}));
}

// "lod" (flag 4) and "lod01" (flag 1) together (3132869): each is a level of its own, so the
// two stand-ins never overlap either; flag 1 alone is the far stand-in.
CM_TEST(lod_view, two_stand_ins_are_two_levels) {
    const std::vector<LodViewMesh> v = {{2, 0}, {1, kMeshFlagLodProxy}, {1, kMeshFlagLodProxy2}};
    CHECK(lod_view_roles(v) ==
          std::vector<LodViewKind>({LodViewKind::Detail, LodViewKind::StandIn, LodViewKind::StandIn2}));
    const std::vector<LodViewLevel> levels = lod_view_levels(v);
    CHECK(labels(levels) == std::vector<std::string>({"LOD 0", "LOD 1", "Far stand-in", "Far stand-in 2"}));
    CHECK(lod_view_select(v, levels[0]) == std::vector<int>({0, -1, -1}));
    CHECK(lod_view_select(v, levels[1]) == std::vector<int>({1, -1, -1}));
    CHECK(lod_view_select(v, levels[2]) == std::vector<int>({-1, 0, -1}));
    CHECK(lod_view_select(v, levels[3]) == std::vector<int>({-1, -1, 0}));
    // A mesh with both bits is a flag-4 stand-in.
    CHECK(lod_view_roles({{1, kMeshFlagLodProxy | kMeshFlagLodProxy2}})[0] == LodViewKind::StandIn);

    const std::vector<LodViewMesh> only1 = {{1, 0}, {1, kMeshFlagLodProxy2}};
    CHECK(labels(lod_view_levels(only1)) == std::vector<std::string>({"LOD 0", "Far stand-in"}));
    CHECK(lod_view_select(only1, lod_view_levels(only1)[1]) == std::vector<int>({-1, 0}));
}

// No ordinary mesh (3135444, a cloth curtain plus "lod"): the first level, the default, is the
// far stand-in, so the model is not blank; a flag-1 one beside it stays on its own level.
CM_TEST(lod_view, stand_ins_only_default_to_the_stand_in) {
    const std::vector<LodViewMesh> v = {{3, kMeshFlagLodProxy}, {1, kMeshFlagLodProxy2}};
    const std::vector<LodViewLevel> levels = lod_view_levels(v);
    CHECK(labels(levels) == std::vector<std::string>({"Far stand-in", "Far stand-in 2"}));
    CHECK(lod_view_select(v, levels[0]) == std::vector<int>({0, -1}));
    CHECK(lod_view_select(v, levels[1]) == std::vector<int>({-1, 0}));
}

// Every level draws a disjoint set of meshes: no two levels on top of each other.
CM_TEST(lod_view, levels_never_share_a_mesh) {
    const std::vector<LodViewMesh> v = {{3, 0}, {1, kMeshFlagLodProxy}, {1, kMeshFlagLodProxy2}, {2, 0}};
    const std::vector<LodViewLevel> levels = lod_view_levels(v);
    for (const LodViewLevel& level : levels) {
        const std::vector<int> sel = lod_view_select(v, level);
        CHECK_EQ(sel.size(), v.size());
        int drawn = 0;
        for (size_t i = 0; i < sel.size(); ++i) {
            if (sel[i] < 0) continue;
            ++drawn;
            CHECK(lod_view_roles(v)[i] == level.kind);
            CHECK(sel[i] < v[i].sets);
        }
        CHECK(drawn > 0);
    }
}

// Game 1:1 picks the shown draws from the draws that built (gw2bgfx_view set_model): the
// ordinary ones when any built, else the first stand-in level that did. A non-empty list
// never ends up with nothing shown.
CM_TEST(lod_view, default_shown_from_built_draws) {
    const uint32_t f4 = kMeshFlagLodProxy, f1 = kMeshFlagLodProxy2;
    CHECK(lod_view_default_shown({}).empty());
    // Everything built: the ordinary draws, no stand-in.
    CHECK(lod_view_default_shown({0, f4, 0, f1}) == std::vector<bool>({true, false, true, false}));
    // Every ordinary geoset failed to build, the stand-ins built: the far stand-in shows.
    CHECK(lod_view_default_shown({f4, f1}) == std::vector<bool>({true, false}));
    // A stand-ins-only model whose flag-4 geosets failed while its flag-1 one built: the
    // flag-1 stand-in is the far stand-in now, and shows.
    CHECK(lod_view_default_shown({f1}) == std::vector<bool>({true}));
    CHECK(lod_view_default_shown({f1, f1}) == std::vector<bool>({true, true}));
    // Both bits: a flag-4 stand-in.
    CHECK(lod_view_default_shown({f4 | f1, f1}) == std::vector<bool>({true, false}));
    CHECK(lod_view_default_shown({0, f4 | f1}) == std::vector<bool>({true, false}));
    // Order and length follow the input (several draws per geoset, one per pass).
    CHECK(lod_view_default_shown({f4, 0, 0, f4}) == std::vector<bool>({false, true, true, false}));
    // Never blank: every non-empty combination shows at least one draw.
    const uint32_t kinds[] = {0, f4, f1, f4 | f1};
    for (int n = 1; n <= 3; ++n) {
        int combos = 1;
        for (int k = 0; k < n; ++k) combos *= 4;
        for (int c = 0; c < combos; ++c) {
            std::vector<uint32_t> flags;
            for (int k = 0, v = c; k < n; ++k, v /= 4) flags.push_back(kinds[v % 4]);
            const std::vector<bool> shown = lod_view_default_shown(flags);
            CHECK_EQ(shown.size(), flags.size());
            bool any = false;
            for (bool b : shown) any = any || b;
            CHECK(any);
        }
    }
}

// Side by side: centred on 0, 2w(1 + margin) apart for copies w either side of their centre,
// so the gap between two neighbours is the margin times a copy's width.
CM_TEST(lod_view, side_by_side_offsets) {
    CHECK_NEAR(lod_view_offset(0, 0, 2.0f), 0.0f, 0.0f);
    CHECK_NEAR(lod_view_offset(0, 1, 2.0f), 0.0f, 0.0f);
    const float step = 2.0f * 2.0f * (1.0f + kLodViewMargin);   // 5
    CHECK_NEAR(lod_view_offset(0, 2, 2.0f), -0.5f * step, 1e-5f);
    CHECK_NEAR(lod_view_offset(1, 2, 2.0f), 0.5f * step, 1e-5f);
    for (int i = 1; i < 4; ++i) {
        const float between = lod_view_offset(i, 4, 2.0f) - lod_view_offset(i - 1, 4, 2.0f);
        CHECK_NEAR(between, step, 1e-5f);
        CHECK_NEAR(between - 2.0f * 2.0f, kLodViewMargin * 2.0f * 2.0f, 1e-5f);   // the gap: a quarter width
    }
    CHECK_NEAR(lod_view_offset(0, 4, 2.0f) + lod_view_offset(3, 4, 2.0f), 0.0f, 1e-5f);
}

// The owner's skiff (3223849, measured 2026-12-06: box 342.3 x 677.7 x 334.7 about its
// centre, bounding radius 414.86), seen from the default view (no orbit: model x across the
// screen). Spaced by the radius, the gap between two copies was 695, twice a copy's width;
// spaced by the drawn width it is a quarter of it.
CM_TEST(lod_view, side_by_side_gap_is_a_quarter_of_the_drawn_width) {
    const float half[3] = {171.144f, 338.851f, 167.334f};
    const float radius = 414.862f;
    const float id[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    float drawn[3];
    lod_view_drawn_half_extents(half, id, drawn);
    const float width = 2.0f * drawn[0];
    CHECK_NEAR(width, 342.288f, 1e-2f);
    const float gap = lod_view_offset(1, 3, drawn[0]) - lod_view_offset(0, 3, drawn[0]) - width;
    CHECK_NEAR(gap / width, kLodViewMargin, 1e-5f);
    // What the radius gave: 2r(1.25) - 342 = 695, 2.03 widths.
    const float oldGap = lod_view_offset(1, 3, radius) - lod_view_offset(0, 3, radius) - width;
    CHECK(oldGap / width > 2.0f);
    // Turned a quarter about z, its length runs across the screen: the row re-spaces to it.
    const float qz[9] = {0, 1, 0, -1, 0, 0, 0, 0, 1};
    lod_view_drawn_half_extents(half, qz, drawn);
    CHECK_NEAR(drawn[0], half[1], 1e-3f);
    CHECK_NEAR(drawn[1], half[0], 1e-3f);
    CHECK_NEAR(drawn[2], half[2], 1e-3f);
}

// The box's extent through the object transform and orbit: exact along each view axis, so
// copies spaced by it never overlap -- every corner of the turned box lies within +- out and
// some corner reaches each bound.
CM_TEST(lod_view, drawn_half_extents) {
    const float half[3] = {1.0f, 0.25f, 0.5f};
    const float id[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    float out[3];
    lod_view_drawn_half_extents(half, id, out);
    CHECK_NEAR(out[0], 1.0f, 1e-6f);
    CHECK_NEAR(out[1], 0.25f, 1e-6f);
    CHECK_NEAR(out[2], 0.5f, 1e-6f);
    for (const float a : {0.3f, 1.1f, 2.7f}) {
        const float c = std::cos(a), s = std::sin(a), c2 = std::cos(0.6f), s2 = std::sin(0.6f);
        // Yaw about y, then pitch about x, then a gizmo scale of 2 along x first.
        const float yaw[9] = {c, 0, -s, 0, 1, 0, s, 0, c};
        const float pitch[9] = {1, 0, 0, 0, c2, s2, 0, -s2, c2};
        float m[9] = {};
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                for (int k = 0; k < 3; ++k) m[i * 3 + j] += yaw[i * 3 + k] * pitch[k * 3 + j];
        for (int j = 0; j < 3; ++j) m[j] *= 2.0f;   // row 0: scale x by 2 before the turn
        lod_view_drawn_half_extents(half, m, out);
        float reach[3] = {0, 0, 0};
        for (int corner = 0; corner < 8; ++corner) {
            const float p[3] = {(corner & 1) ? half[0] : -half[0], (corner & 2) ? half[1] : -half[1],
                                (corner & 4) ? half[2] : -half[2]};
            for (int j = 0; j < 3; ++j) {
                const float q = p[0] * m[j] + p[1] * m[3 + j] + p[2] * m[6 + j];
                CHECK(std::fabs(q) <= out[j] + 1e-5f);
                reach[j] = std::max(reach[j], std::fabs(q));
            }
        }
        for (int j = 0; j < 3; ++j) CHECK_NEAR(reach[j], out[j], 1e-5f);
    }
}

// The copy's radius through the object transform: rotation keeps it, the largest per-axis
// scale sets it (scale then rotate, the gizmo's order), and any matrix gets an upper bound.
CM_TEST(lod_view, scaled_radius) {
    const float id[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    CHECK_NEAR(lod_view_scaled_radius(3.0f, id), 3.0f, 1e-6f);
    const float c = std::cos(0.7f), s = std::sin(0.7f);
    const float rot[9] = {c, s, 0, -s, c, 0, 0, 0, 1};
    CHECK_NEAR(lod_view_scaled_radius(3.0f, rot), 3.0f, 1e-5f);
    // Scale (2, 0.5, 1) then the rotation: rows are the scaled rotation rows.
    const float sr[9] = {2 * c, 2 * s, 0, -0.5f * s, 0.5f * c, 0, 0, 0, 1};
    CHECK_NEAR(lod_view_scaled_radius(3.0f, sr), 6.0f, 1e-5f);
    const float neg[9] = {-2, 0, 0, 0, 1, 0, 0, 0, 1};
    CHECK_NEAR(lod_view_scaled_radius(1.0f, neg), 2.0f, 1e-6f);
    // A shear: the true largest stretch of (x, y) -> (x + y, y) is 1.618; the bound covers it.
    const float shear[9] = {1, 0, 0, 1, 1, 0, 0, 0, 1};
    CHECK(lod_view_scaled_radius(1.0f, shear) >= 1.618f);
}

namespace {

/// True when a box at (x, y, z) of half-extents @p h, relative to the look-at point, lies
/// inside the frustum of a camera @p cam.distance back along -z with half-FOVs @p hy and
/// atan(tan hy * a), and its bounding sphere of @p r between the near and far planes.
bool in_frustum(const LodViewCamera& cam, float x, float y, float z, const float h[3], float r, float hy, float a) {
    const float hx = std::atan(std::tan(hy) * a);
    const float d = cam.distance + z;
    return (d - h[2]) * std::sin(hx) - (std::fabs(x) + h[0]) * std::cos(hx) >= -1e-4f &&
           (d - h[2]) * std::sin(hy) - (std::fabs(y) + h[1]) * std::cos(hy) >= -1e-4f && cam.zNear <= d - r &&
           cam.zFar >= d + r;
}

/// The ground grid (6 x 6 grid radii, turned about the look-at point) lies between the planes,
/// or the near plane is at its floor (the eye is then inside the grid's reach).
bool grid_in_depth(const LodViewCamera& cam, float radius, float gridRadius) {
    return (cam.zNear <= cam.distance - 3.0f * std::sqrt(2.0f) * gridRadius || cam.zNear <= 0.05f * radius + 1e-6f) &&
           cam.zFar >= cam.distance + 3.0f * std::sqrt(2.0f) * gridRadius;
}

} // namespace

// The row camera at the default zoom keeps every copy's box inside the horizontal and
// vertical frustum planes and its bounding sphere between the near and far planes.
CM_TEST(lod_view, row_camera_frames_every_copy) {
    const float hy = 0.45f;
    // A cube's box (half 1 / sqrt 3, so its sphere is radius 1), two copies, aspect 1.25.
    {
        const float r = 1.0f, k = 1.0f / std::sqrt(3.0f);
        const float cube[3] = {k, k, k};
        const LodViewCamera two = lod_view_row_camera(2, cube, r, 0, 0, 0, hy, 1.25f, 1.0f, r);
        const float w = lod_view_row_half_width(cube, r, hy, 1.25f);
        for (int i = 0; i < 2; ++i) CHECK(in_frustum(two, lod_view_offset(i, 2, w), 0, 0, cube, r, hy, 1.25f));
    }
    // Rows of 2..5, a narrow and a wide pane, a copy pushed off centre by the gizmo (x, y and
    // toward the camera), slender boxes each way and a scaled one.
    const float boxes[4][3] = {{1.0f, 1.0f, 1.0f}, {0.3f, 1.2f, 0.5f}, {1.5f, 0.2f, 0.3f}, {2.5f, 2.5f, 0.1f}};
    for (int n = 2; n <= 5; ++n)
        for (float a : {0.5f, 1.0f, 1.25f, 2.5f})
            for (const float c : {0.0f, 0.8f, -1.5f})
                for (const auto& box : boxes) {
                    const float rad = std::sqrt(box[0] * box[0] + box[1] * box[1] + box[2] * box[2]);
                    const LodViewCamera cam = lod_view_row_camera(n, box, rad, c, 0.5f * c, c, hy, a, 1.0f, 1.0f);
                    const float w = lod_view_row_half_width(box, rad, hy, a);
                    for (int i = 0; i < n; ++i)
                        CHECK(in_frustum(cam, c + lod_view_offset(i, n, w), 0.5f * c, c, box, rad, hy, a));
                    CHECK(grid_in_depth(cam, rad, 1.0f));
                    CHECK(grid_in_depth(cam, rad, 0.4f));   // a scaled-down copy, the grid unscaled
                    // Fitted, not just far: the outer copy is near the edge (within the padding).
                    const float x = std::fabs(c) + std::fabs(lod_view_offset(n - 1, n, w));
                    const float hx = std::atan(std::tan(hy) * a);
                    const float tight = std::max({(x + box[0]) / std::tan(hx) + box[2] - c,
                                                  (0.5f * std::fabs(c) + box[1]) / std::tan(hy) + box[2] - c,
                                                  box[2] - c + 1.1f * 0.05f * rad});
                    CHECK(cam.distance <= std::max(tight * kLodViewPadding, 0.05f * rad) + 1e-3f);
                }
    // Zoom scales the distance like the single view's g_dist; the far plane clears the grid.
    const float unit[3] = {0.5f, 0.5f, 0.5f};
    const LodViewCamera z2 = lod_view_row_camera(3, unit, 1.0f, 0, 0, 0, hy, 1.5f, 2.0f, 1.0f);
    const LodViewCamera z1 = lod_view_row_camera(3, unit, 1.0f, 0, 0, 0, hy, 1.5f, 1.0f, 1.0f);
    CHECK_NEAR(z2.distance, 2.0f * z1.distance, 1e-4f);
    CHECK(z1.zFar >= z1.distance + 4.3f);
    const float quarter[3] = {0.125f, 0.125f, 0.125f};
    const LodViewCamera small = lod_view_row_camera(2, quarter, 0.25f, 0, 0, 0, hy, 1.5f, 1.0f, 1.0f);
    CHECK(small.zFar >= small.distance + 4.3f);   // the grid follows the unscaled radius
}

namespace {

/// The x extent on screen (NDC, -1..1 across the frame) of a box of half-extents @p h at
/// (@p x, @p z) relative to the look-at point, seen by @p cam with horizontal half-FOV tangent
/// @p tanHx: its eight corners' x / (depth tan h).
void ndc_x_span(const LodViewCamera& cam, float x, float z, const float h[3], float tanHx, float& lo, float& hi) {
    lo = 1e30f;
    hi = -1e30f;
    for (const float sx : {-1.0f, 1.0f})
        for (const float sz : {-1.0f, 1.0f}) {
            const float u = (x + sx * h[0]) / ((cam.distance + z + sz * h[2]) * tanHx);
            lo = std::min(lo, u);
            hi = std::max(hi, u);
        }
}

} // namespace

// Side by side, at the default zoom, neighbouring copies leave a visible gap ON SCREEN, not
// just in the world: a deep copy's near face looks wider than its far face, so copies spaced
// by their width alone overlapped there (three boxes of half (0.5, 0.5, 2) in a 4:3 pane: the
// middle one's right edge at 0.263 of the half-frame, the right one's left edge at 0.167). A
// copy edge-on to the camera (no width) and one with no width or depth (a stick) still get
// their own place in the row.
CM_TEST(lod_view, side_by_side_copies_keep_a_gap_on_screen) {
    const float hy = 0.45f;
    const float boxes[4][3] = {{0.5f, 0.5f, 2.0f}, {0.0f, 0.5f, 2.0f}, {0.0f, 0.5f, 0.0f}, {171.1f, 338.9f, 167.3f}};
    for (const auto& box : boxes)
        for (const float a : {4.0f / 3.0f, 1.0f, 2.5f})
            for (const int n : {2, 3, 5})
                for (const float c : {0.0f, 0.3f}) {
                    const float rad = std::sqrt(box[0] * box[0] + box[1] * box[1] + box[2] * box[2]);
                    const float tanHx = std::tan(hy) * a;
                    const float w = lod_view_row_half_width(box, rad, hy, a);
                    const LodViewCamera cam = lod_view_row_camera(n, box, rad, c * rad, 0, c * rad, hy, a, 1.0f, rad);
                    float prevHi = -1e30f;
                    for (int i = 0; i < n; ++i) {
                        float lo, hi;
                        ndc_x_span(cam, c * rad + lod_view_offset(i, n, w), c * rad, box, tanHx, lo, hi);
                        CHECK(lo >= -1.0f - 1e-4f);   // in the frame
                        CHECK(hi <= 1.0f + 1e-4f);
                        if (i > 0) CHECK(lo - prevHi > 0.02f);   // a gap of 1% of the frame's width at least
                        prevHi = hi;
                    }
                }
    // The owner's numbers: three deep boxes, a 4:3 pane, the middle and right copies.
    const float deep[3] = {0.5f, 0.5f, 2.0f};
    const float rad = std::sqrt(0.25f + 0.25f + 4.0f), a = 4.0f / 3.0f;
    const float w = lod_view_row_half_width(deep, rad, hy, a);
    const LodViewCamera cam = lod_view_row_camera(3, deep, rad, 0, 0, 0, hy, a, 1.0f, rad);
    float lo1, hi1, lo2, hi2;
    ndc_x_span(cam, lod_view_offset(1, 3, w), 0, deep, std::tan(hy) * a, lo1, hi1);
    ndc_x_span(cam, lod_view_offset(2, 3, w), 0, deep, std::tan(hy) * a, lo2, hi2);
    CHECK(hi1 < lo2);
}

// Side by side, the default zoom keeps a copy the gizmo pushed away from the camera in front of
// the near plane: a long thin copy (half (0.02, 0.02, 10)) moved 9.85 along the view put its
// front face 0.35 from the eye, inside the near plane at 0.50 (0.05 radii), so it was clipped.
CM_TEST(lod_view, row_camera_keeps_a_deep_copy_past_the_near_plane) {
    const float h[3] = {0.02f, 0.02f, 10.0f};
    const float rad = std::sqrt(h[0] * h[0] + h[1] * h[1] + h[2] * h[2]);
    for (const float cz : {9.85f, 9.99f, 10.0f, 5.0f, 12.0f, -3.0f})
        for (const int n : {2, 3}) {
            const LodViewCamera cam = lod_view_row_camera(n, h, rad, 0, 0, cz, 0.45f, 4.0f / 3.0f, 1.0f, rad);
            CHECK(cam.distance + cz - h[2] > cam.zNear);   // the front face is drawn
            CHECK(cam.distance + cz + h[2] < cam.zFar);    // and the back face
        }
    // A case the spacing alone does not clear: a flat copy (half (1, 0, 0)) in a 100:1 pane
    // fits so close that, without the near-plane term, its front face sits exactly on the
    // near plane (0.05 vs 0.05); with it, 0.0578.
    const float flat[3] = {1.0f, 0.0f, 0.0f};
    const LodViewCamera wide = lod_view_row_camera(2, flat, 1.0f, 0, 0, 0, 0.45f, 100.0f, 1.0f, 1.0f);
    CHECK(wide.distance - flat[2] > wide.zNear * 1.05f);
}

// Per-level triangles, and which level repeats the one before: a mesh with LOD 1 halves its
// triangles there; one without stays at LOD 0; a lods[] entry equal to LOD 0 draws the same.
CM_TEST(lod_view, level_stats) {
    ModelPreview m;
    m.meshes.push_back(mesh(10, {6, 2}));
    m.meshes.push_back(mesh(4));
    m.meshes.push_back(mesh(3, {}, kMeshFlagLodProxy));
    // Distinct index lists so equal counts are not mistaken for equal sets.
    for (size_t i = 0; i < m.meshes[0].indices.size(); ++i) m.meshes[0].indices[i] = uint32_t(i % 3);
    const std::vector<LodViewLevelStats> st = lod_view_level_stats(m);
    CHECK_EQ(st.size(), size_t(4));   // LOD 0, LOD 1, LOD 2, Far stand-in
    CHECK_EQ(st[0].triangles, 14);
    CHECK_EQ(st[1].triangles, 10);
    CHECK_EQ(st[2].triangles, 6);
    CHECK_EQ(st[3].triangles, 3);
    for (const LodViewLevelStats& s : st) CHECK_FALSE(s.sameAsPrevious);
    CHECK_FALSE(lod_view_levels_identical(st));

    // Every lods[] set a copy of LOD 0: three levels, all the same triangles.
    ModelPreview same;
    same.meshes.push_back(mesh(5));
    same.meshes[0].lodIndices = {same.meshes[0].indices, same.meshes[0].indices};
    const std::vector<LodViewLevelStats> ss = lod_view_level_stats(same);
    CHECK_EQ(ss.size(), size_t(3));
    CHECK_FALSE(ss[0].sameAsPrevious);
    CHECK(ss[1].sameAsPrevious);
    CHECK(ss[2].sameAsPrevious);
    CHECK(lod_view_levels_identical(ss));

    // Same counts, different lists: not the same.
    ModelPreview counts;
    counts.meshes.push_back(mesh(2));
    counts.meshes[0].indices = {0, 1, 2, 0, 2, 1};
    counts.meshes[0].lodIndices = {{0, 2, 1, 0, 1, 2}};
    const std::vector<LodViewLevelStats> cs = lod_view_level_stats(counts);
    CHECK_EQ(cs.size(), size_t(2));
    CHECK_EQ(cs[1].triangles, 2);
    CHECK_FALSE(cs[1].sameAsPrevious);

    // One level is never "identical"; nor is an empty model.
    ModelPreview one;
    one.meshes.push_back(mesh(3));
    CHECK_FALSE(lod_view_levels_identical(lod_view_level_stats(one)));
    CHECK_FALSE(lod_view_levels_identical(lod_view_level_stats(ModelPreview{})));
}

// The numbers the Inspect panel shows.
CM_TEST(lod_view, vertices_are_counted_once_and_uv_sets_by_the_format) {
    CHECK_EQ(lod_view_set_vertices({0, 1, 2, 2, 1, 3}, 10), 4);
    CHECK_EQ(lod_view_set_vertices({0, 1, 99}, 3), 2);   // an index past the end draws nothing
    CHECK_EQ(lod_view_set_vertices({}, 3), 0);
    CHECK_EQ(mesh_uv_sets(0), 0);
    CHECK_EQ(mesh_uv_sets(0x00000100u), 1);
    CHECK_EQ(mesh_uv_sets(0x00030007u), 2);
    CHECK_EQ(mesh_uv_sets(0x00020100u), 2);
}

// Side by side, particles and file-driven cloth go on the middle copy (owner's call: where the
// eye goes); of an even row, the left middle one, the more detailed level.
CM_TEST(lod_view, overlays_go_on_the_middle_copy) {
    CHECK_EQ(castlemist::extract::lod_view_primary_copy(0), 0);
    CHECK_EQ(castlemist::extract::lod_view_primary_copy(1), 0);
    CHECK_EQ(castlemist::extract::lod_view_primary_copy(2), 0);
    CHECK_EQ(castlemist::extract::lod_view_primary_copy(3), 1);
    CHECK_EQ(castlemist::extract::lod_view_primary_copy(4), 1);
    CHECK_EQ(castlemist::extract::lod_view_primary_copy(5), 2);
    CHECK_NEAR(lod_view_offset(castlemist::extract::lod_view_primary_copy(3), 3, 2.0f), 0.0f, 1e-6f);
}

// The sweep's measurement of unmarked low-detail copies (tools/sweep/lod_copies.h).
CM_TEST(lod_view, sweep_finds_low_copies) {
    using castlemist::sweep::find_lod_copies;
    ModelPreview m;
    m.meshes = {ball(24), ball(8)};
    auto c = find_lod_copies(m);
    CHECK_EQ(c.size(), size_t(1));
    CHECK(!c.empty() && c[0].low == 1 && c[0].of == 0 && c[0].lowPlaces * 4 < c[0].fullPlaces);
    ModelMeshCPU sides = ball(12);               // a two-sided layer over a one-sided one: twice the vertices, the same places
    sides.vertices.insert(sides.vertices.end(), sides.vertices.begin(), sides.vertices.end());
    const std::vector<uint32_t> front = sides.indices;
    for (size_t i = 0; i < front.size(); i += 3)
        for (uint32_t at : {front[i], front[i + 2], front[i + 1]}) sides.indices.push_back(at + uint32_t(sides.vertices.size() / 2));
    m.meshes = {sides, ball(12)};
    c = find_lod_copies(m);
    CHECK(c.size() == 1 && c[0].lowPlaces == c[0].fullPlaces);
    m.meshes = {ball(24), ball(20)};             // nearly as many vertices: two layers, not a copy
    CHECK(find_lod_copies(m).empty());
    m.meshes = {ball(24), ball(8, 0.5f)};        // somewhere else
    CHECK(find_lod_copies(m).empty());
    ModelMeshCPU hoop = ball(8);                 // the same box, but only a part of the surface
    hoop.indices.erase(hoop.indices.begin() + 16 * 6, hoop.indices.end() - 16 * 6);
    m.meshes = {ball(24), hoop};
    CHECK(find_lod_copies(m).empty());
    // One mesh for two balls: a copy of both together. A marked one is found the same way,
    // and is never the full mesh another one copies.
    ModelMeshCPU both = ball(8, -2);
    const ModelMeshCPU second = ball(8, 2);
    for (uint32_t k : second.indices) both.indices.push_back(k + uint32_t(both.vertices.size()));
    both.vertices.insert(both.vertices.end(), second.vertices.begin(), second.vertices.end());
    both.meshFlags = kMeshFlagLodProxy;
    m.meshes = {ball(24, -2), ball(24, 2), both};
    c = find_lod_copies(m);
    CHECK(c.size() == 1 && c[0].low == 2 && c[0].of == -1 && !c[0].anyState);
    m.meshes[0].visBone = 5;                     // one ball only in a state of its own
    c = find_lod_copies(m);
    CHECK(c.size() == 1 && c[0].anyState);
    m.meshes = {ball(24, 0, kMeshFlagLodProxy), ball(8)};
    CHECK(find_lod_copies(m).empty());
}
