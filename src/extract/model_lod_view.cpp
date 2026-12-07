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

float lod_view_offset(int i, int count, float radius) {
    if (count <= 1) return 0.0f;
    const float step = 2.0f * radius * (1.0f + kLodViewMargin);
    return (static_cast<float>(i) - 0.5f * static_cast<float>(count - 1)) * step;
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

LodViewCamera lod_view_row_camera(int count, float radius, float cx, float cy, float cz, float halfFovY, float aspect,
                                  float zoom, float gridRadius) {
    count = std::max(count, 1);
    const float halfFovX = std::atan(std::tan(halfFovY) * aspect);
    const float sh = std::sin(halfFovX), ch = std::cos(halfFovX);
    const float sv = std::sin(halfFovY), cv = std::cos(halfFovY);
    // The outermost spheres decide: (|x| cos h + r) / sin h grows with |x|.
    float fit = 0.0f;
    for (int i : {0, count - 1}) {
        const float x = std::fabs(cx + lod_view_offset(i, count, radius));
        fit = std::max(fit, (x * ch + radius) / sh - cz);
    }
    fit = std::max(fit, (std::fabs(cy) * cv + radius) / sv - cz);
    LodViewCamera c;
    c.distance = std::max(fit * kLodViewPadding, 0.05f * radius) * zoom;
    // The ground grid turns with the model about the look-at point and reaches 3 sqrt 2 (about
    // 4.3) of its radii from it, so the near plane must clear that as well as the copies.
    c.zNear = std::max(std::min(c.distance + cz - 1.5f * radius, c.distance - kLodViewGridReach * gridRadius),
                       0.05f * radius);
    c.zFar = c.distance + std::max(cz, 0.0f) + 6.0f * std::max(radius, gridRadius);
    return c;
}

} // namespace castlemist::extract
