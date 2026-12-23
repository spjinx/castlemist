/// @file
/// @brief Which meshes the model viewer draws at each LOD level (model_lod_view.h).
#include "castlemist/extract/model_lod_view.h"

#include <algorithm>
#include <cmath>

namespace castlemist::extract {

std::vector<LodViewMesh> lod_view_meshes(const ModelPreview& m) {
    std::vector<LodViewMesh> out;
    for (const ModelMeshCPU& mesh : m.meshes) {
        if (mesh.indices.empty()) continue;
        LodViewMesh v;
        v.flags = mesh.meshFlags;
        for (const auto& set : mesh.lodIndices)
            if (!set.empty()) ++v.sets;
        out.push_back(v);
    }
    return out;
}

std::vector<LodViewKind> lod_view_roles(const std::vector<LodViewMesh>& meshes) {
    bool anyFlag4 = false;
    for (const LodViewMesh& v : meshes) anyFlag4 = anyFlag4 || (v.flags & kMeshFlagLodProxy);
    std::vector<LodViewKind> out;
    out.reserve(meshes.size());
    for (const LodViewMesh& v : meshes) {
        if (!mesh_flags_lod_proxy(v.flags))
            out.push_back(LodViewKind::Detail);
        else if (anyFlag4 && !(v.flags & kMeshFlagLodProxy))
            out.push_back(LodViewKind::StandIn2);
        else
            out.push_back(LodViewKind::StandIn);
    }
    return out;
}

std::vector<LodViewLevel> lod_view_levels(const std::vector<LodViewMesh>& meshes) {
    const std::vector<LodViewKind> roles = lod_view_roles(meshes);
    int detail = 0;
    bool standIn = false, standIn2 = false;
    for (size_t i = 0; i < meshes.size(); ++i) {
        switch (roles[i]) {
            case LodViewKind::Detail: detail = std::max(detail, std::max(meshes[i].sets, 1)); break;
            case LodViewKind::StandIn: standIn = true; break;
            case LodViewKind::StandIn2: standIn2 = true; break;
        }
    }
    std::vector<LodViewLevel> out;
    for (int k = 0; k < detail; ++k) out.push_back({LodViewKind::Detail, k, "LOD " + std::to_string(k)});
    if (standIn) out.push_back({LodViewKind::StandIn, 0, "Far stand-in"});
    if (standIn2) out.push_back({LodViewKind::StandIn2, 0, "Far stand-in 2"});
    if (out.empty()) out.push_back({LodViewKind::Detail, 0, "LOD 0"});
    return out;
}

std::vector<int> lod_view_select(const std::vector<LodViewMesh>& meshes, const LodViewLevel& level) {
    const std::vector<LodViewKind> roles = lod_view_roles(meshes);
    std::vector<int> out(meshes.size(), -1);
    for (size_t i = 0; i < meshes.size(); ++i) {
        if (roles[i] != level.kind) continue;
        out[i] = level.kind == LodViewKind::Detail ? std::clamp(level.set, 0, std::max(meshes[i].sets, 1) - 1) : 0;
    }
    return out;
}

std::vector<bool> lod_view_default_shown(const std::vector<uint32_t>& meshFlags) {
    std::vector<LodViewMesh> meshes;
    meshes.reserve(meshFlags.size());
    for (uint32_t f : meshFlags) meshes.push_back({1, f});
    const std::vector<LodViewKind> roles = lod_view_roles(meshes);
    const LodViewKind shown = lod_view_levels(meshes).front().kind;
    std::vector<bool> out(meshes.size());
    for (size_t i = 0; i < meshes.size(); ++i) out[i] = roles[i] == shown;
    return out;
}

float lod_view_offset(int i, int count, float halfWidth) {
    if (count <= 1) return 0.0f;
    const float step = 2.0f * halfWidth * (1.0f + kLodViewMargin);
    return (static_cast<float>(i) - 0.5f * static_cast<float>(count - 1)) * step;
}

int lod_view_primary_copy(int count) { return count <= 1 ? 0 : (count - 1) / 2; }

void lod_view_drawn_half_extents(const float half[3], const float m[9], float out[3]) {
    // Row vectors: p'_j = sum_i p_i m_ij. Over p_i in [-half_i, half_i] the extreme of p'_j is
    // reached at the corner with p_i = sign(m_ij) half_i.
    for (int j = 0; j < 3; ++j)
        out[j] = std::fabs(m[j]) * half[0] + std::fabs(m[3 + j]) * half[1] + std::fabs(m[6 + j]) * half[2];
}

float lod_view_row_half_width(const float half[3], float radius, float halfFovY, float aspect) {
    // A box at lateral x and centre depth Z, whose corners all satisfy |X| <= Z' tan h at their
    // own depth Z', has its near outer edge at (|x| + hx) / (Z - hz) <= (|x| + w) / Z exactly
    // when w >= (hx Z + |x| hz) / (Z - hz); with |x| + hx <= (Z - hz) tan h that is at most
    // hx + hz tan h. Its inner edges lie inside the same flat segment too.
    const float w = half[0] + half[2] * std::tan(halfFovY) * aspect;
    return std::max(w, kLodViewMinHalfWidth * radius);
}

float lod_view_scaled_radius(float radius, const float m[9]) {
    // The largest eigenvalue of m m^T is its largest squared singular value; Gershgorin bounds
    // it by the largest absolute row sum. (m m^T)_ij is row i . row j, so for a matrix whose
    // rows are orthogonal (scale then rotate) the bound is the largest row length, exactly.
    float worst = 0.0f;
    for (int i = 0; i < 3; ++i) {
        float sum = 0.0f;
        for (int j = 0; j < 3; ++j)
            sum += std::fabs(m[i * 3] * m[j * 3] + m[i * 3 + 1] * m[j * 3 + 1] + m[i * 3 + 2] * m[j * 3 + 2]);
        worst = std::max(worst, sum);
    }
    return radius * std::sqrt(worst);
}

LodViewCamera lod_view_row_camera(int count, const float half[3], float radius, float cx, float cy, float cz,
                                  float halfFovY, float aspect, float zoom, float gridRadius) {
    count = std::max(count, 1);
    const float halfFovX = std::atan(std::tan(halfFovY) * aspect);
    const float cotH = 1.0f / std::tan(halfFovX), cotV = 1.0f / std::tan(halfFovY);
    const float spacing = lod_view_row_half_width(half, radius, halfFovY, aspect);
    const float nearFloor = 0.05f * radius;
    // The outermost copies decide: (|x| + hx) cot h grows with |x|.
    float fit = 0.0f;
    for (int i : {0, count - 1}) {
        const float x = std::fabs(cx + lod_view_offset(i, count, spacing));
        fit = std::max(fit, (x + half[0]) * cotH + half[2] - cz);
    }
    fit = std::max(fit, (std::fabs(cy) + half[1]) * cotV + half[2] - cz);
    // A copy pushed away along the view sits far behind the look-at point, but its front face
    // must still be past the near plane, which never comes closer than nearFloor: a thin
    // copy 20 deep moved 9.85 back had its front face at 0.35 with the plane at 0.50.
    fit = std::max(fit, half[2] - cz + 1.1f * nearFloor);
    LodViewCamera c;
    c.distance = std::max(fit * kLodViewPadding, nearFloor) * zoom;
    // The ground grid turns with the model about the look-at point and reaches 3 sqrt 2 (about
    // 4.3) of its radii from it, so the near plane must clear that as well as the copies.
    c.zNear = std::max(std::min(c.distance + cz - 1.5f * radius, c.distance - kLodViewGridReach * gridRadius),
                       nearFloor);
    c.zFar = c.distance + std::max(cz, 0.0f) + 6.0f * std::max(radius, gridRadius);
    return c;
}

std::vector<LodViewLevelStats> lod_view_level_stats(const ModelPreview& m) {
    // Each drawn mesh's index sets in lod_view_meshes' order: LOD0, then each non-empty lods[].
    std::vector<std::vector<const std::vector<uint32_t>*>> sets;
    for (const ModelMeshCPU& mesh : m.meshes) {
        if (mesh.indices.empty()) continue;
        sets.emplace_back();
        sets.back().push_back(&mesh.indices);
        for (const auto& set : mesh.lodIndices)
            if (!set.empty()) sets.back().push_back(&set);
    }
    const std::vector<LodViewMesh> views = lod_view_meshes(m);
    const std::vector<LodViewLevel> levels = lod_view_levels(views);
    std::vector<LodViewLevelStats> out;
    out.reserve(levels.size());
    std::vector<int> prev;
    for (const LodViewLevel& level : levels) {
        const std::vector<int> pick = lod_view_select(views, level);
        LodViewLevelStats st;
        for (size_t i = 0; i < pick.size(); ++i)
            if (pick[i] >= 0) st.triangles += static_cast<int>(sets[i][static_cast<size_t>(pick[i])]->size() / 3);
        if (!prev.empty()) {
            st.sameAsPrevious = true;
            for (size_t i = 0; i < pick.size() && st.sameAsPrevious; ++i) {
                if ((pick[i] < 0) != (prev[i] < 0)) st.sameAsPrevious = false;
                else if (pick[i] >= 0 && pick[i] != prev[i])
                    st.sameAsPrevious = *sets[i][static_cast<size_t>(pick[i])] == *sets[i][static_cast<size_t>(prev[i])];
            }
        }
        out.push_back(st);
        prev = pick;
    }
    return out;
}

int lod_view_set_vertices(const std::vector<uint32_t>& indices, size_t vertices) {
    std::vector<bool> used(vertices, false);
    int n = 0;
    for (uint32_t i : indices)
        if (i < vertices && !used[i]) {
            used[i] = true;
            ++n;
        }
    return n;
}

int mesh_uv_sets(uint32_t fvf) {
    int n = 0;
    for (int i = 0; i < 8; ++i) n += (fvf & ((0x100u | 0x10000u) << i)) != 0;
    return n;
}

bool lod_view_levels_identical(const std::vector<LodViewLevelStats>& stats) {
    if (stats.size() < 2) return false;
    for (size_t i = 1; i < stats.size(); ++i)
        if (!stats[i].sameAsPrevious) return false;
    return true;
}

} // namespace castlemist::extract
