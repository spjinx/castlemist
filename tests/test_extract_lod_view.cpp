/// @file
/// @brief Tests for the model viewer's LOD levels (model_lod_view.h): which meshes each
///        level draws, the stand-in roles and the side-by-side layout.

#include "test_framework.h"

#include "castlemist/extract/model_lod_view.h"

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

// Side by side: centred on 0, 2r(1 + margin) apart, so two bounding spheres never touch.
CM_TEST(lod_view, side_by_side_offsets) {
    CHECK_NEAR(lod_view_offset(0, 0, 2.0f), 0.0f, 0.0f);
    CHECK_NEAR(lod_view_offset(0, 1, 2.0f), 0.0f, 0.0f);
    const float step = 2.0f * 2.0f * (1.0f + kLodViewMargin);   // 5
    CHECK_NEAR(lod_view_offset(0, 2, 2.0f), -0.5f * step, 1e-5f);
    CHECK_NEAR(lod_view_offset(1, 2, 2.0f), 0.5f * step, 1e-5f);
    for (int i = 1; i < 4; ++i) {
        const float gap = lod_view_offset(i, 4, 2.0f) - lod_view_offset(i - 1, 4, 2.0f);
        CHECK_NEAR(gap, step, 1e-5f);
        CHECK(gap > 2.0f * 2.0f);   // spheres of radius 2 do not touch
    }
    CHECK_NEAR(lod_view_offset(0, 4, 2.0f) + lod_view_offset(3, 4, 2.0f), 0.0f, 1e-5f);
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

/// True when a sphere at (x, y, z) of radius r, relative to the look-at point, lies inside the
/// frustum of a camera @p cam.distance back along -z with half-FOVs @p hy and atan(tan hy * a).
bool in_frustum(const LodViewCamera& cam, float x, float y, float z, float r, float hy, float a) {
    const float hx = std::atan(std::tan(hy) * a);
    const float d = cam.distance + z;
    return d * std::sin(hx) - std::fabs(x) * std::cos(hx) >= r - 1e-4f &&
           d * std::sin(hy) - std::fabs(y) * std::cos(hy) >= r - 1e-4f && cam.zNear <= d - r && cam.zFar >= d + r;
}

/// The ground grid (6 x 6 grid radii, turned about the look-at point) lies between the planes,
/// or the near plane is at its floor (the eye is then inside the grid's reach).
bool grid_in_depth(const LodViewCamera& cam, float radius, float gridRadius) {
    return (cam.zNear <= cam.distance - 3.0f * std::sqrt(2.0f) * gridRadius || cam.zNear <= 0.05f * radius + 1e-6f) &&
           cam.zFar >= cam.distance + 3.0f * std::sqrt(2.0f) * gridRadius;
}

} // namespace

// The row camera at the default zoom keeps every copy's sphere inside the horizontal and
// vertical frustum planes and between the near and far planes.
CM_TEST(lod_view, row_camera_frames_every_copy) {
    const float hy = 0.45f;
    // The review's case: two copies, aspect 1.25. The old framing put the camera at 3.825r
    // (1.7 x the frame radius 2.25r); a rotated slender mesh then reached x = 2.106r where the
    // frustum allowed 1.997r. Each sphere now fits, so every point of each mesh does.
    const float r = 1.0f;
    const LodViewCamera two = lod_view_row_camera(2, r, 0, 0, 0, hy, 1.25f, 1.0f, r);
    CHECK(two.distance > 3.825f);
    for (int i = 0; i < 2; ++i) CHECK(in_frustum(two, lod_view_offset(i, 2, r), 0, 0, r, hy, 1.25f));
    // The point (0.856r, 0, -0.517r) from the right copy's centre projects inside the frame.
    {
        const float x = lod_view_offset(1, 2, r) + 0.856f, z = -0.517f;
        const float hx = std::atan(std::tan(hy) * 1.25f);
        CHECK(x / (two.distance + z) < std::tan(hx));
    }
    // Rows of 2..5, a narrow and a wide pane, a copy pushed off centre by the gizmo (x, y and
    // toward the camera), and a scaled radius.
    for (int n = 2; n <= 5; ++n)
        for (float a : {0.5f, 1.0f, 1.25f, 2.5f})
            for (const float c : {0.0f, 0.8f, -1.5f})
                for (const float rad : {1.0f, 2.5f}) {
                    const LodViewCamera cam = lod_view_row_camera(n, rad, c, 0.5f * c, c, hy, a, 1.0f, 1.0f);
                    for (int i = 0; i < n; ++i)
                        CHECK(in_frustum(cam, c + lod_view_offset(i, n, rad), 0.5f * c, c, rad, hy, a));
                    CHECK(grid_in_depth(cam, rad, 1.0f));
                    CHECK(grid_in_depth(cam, rad, 0.4f));   // a scaled-down copy, the grid unscaled
                    // Fitted, not just far: the outer copy is near the edge (within the padding).
                    const float x = std::fabs(c) + std::fabs(lod_view_offset(n - 1, n, rad));
                    const float hx = std::atan(std::tan(hy) * a);
                    const float tight = std::max((x * std::cos(hx) + rad) / std::sin(hx),
                                                 (0.5f * std::fabs(c) * std::cos(hy) + rad) / std::sin(hy)) - c;
                    CHECK(cam.distance <= tight * kLodViewPadding + 1e-3f);
                }
    // Zoom scales the distance like the single view's g_dist; the far plane clears the grid.
    const LodViewCamera z2 = lod_view_row_camera(3, 1.0f, 0, 0, 0, hy, 1.5f, 2.0f, 1.0f);
    const LodViewCamera z1 = lod_view_row_camera(3, 1.0f, 0, 0, 0, hy, 1.5f, 1.0f, 1.0f);
    CHECK_NEAR(z2.distance, 2.0f * z1.distance, 1e-4f);
    CHECK(z1.zFar >= z1.distance + 4.3f);
    const LodViewCamera small = lod_view_row_camera(2, 0.25f, 0, 0, 0, hy, 1.5f, 1.0f, 1.0f);
    CHECK(small.zFar >= small.distance + 4.3f);   // the grid follows the unscaled radius
}
