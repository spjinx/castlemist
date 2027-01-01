/// @file
/// @brief Cloth pieces as meshes at rest (castlemist/extract/cloth_mesh.h).

#include "castlemist/extract/cloth_mesh.h"

#include <algorithm>

#include "castlemist/native/gw2model.hpp"

namespace castlemist::extract {

ClothPieceCPU cloth_piece(const castlemist::model::ClothPiece& from, const std::vector<int>& bones) {
    ClothPieceCPU d;
    d.materialIndex = from.materialIndex;
    d.lockCount = from.lockCount;
    d.gravity = from.gravity;
    d.drag = from.drag;
    d.wind = from.wind;
    d.rigidness = from.rigidness;
    d.translateWeight = from.translateWeight;
    d.visBone = from.visBone;
    d.fvf = from.fvf;
    d.hasWeights = from.hasWeights && !bones.empty() && bones.size() == from.boneBindings.size() &&
                   std::all_of(bones.begin(), bones.end(), [](int b) { return b >= 0; });
    d.vertices.reserve(from.verts.size());
    for (const auto& v : from.verts) {
        GVertex g{v.px, v.py, v.pz, v.nx, v.ny, v.nz, v.tx, v.ty, v.tz, v.bx, v.by, v.bz, v.u, v.v};
        for (int c = 0; c < 7; ++c) { g.uv1[c][0] = v.uv[c][0]; g.uv1[c][1] = v.uv[c][1]; }
        if (d.hasWeights) {
            float s = 0;
            for (int c = 0; c < 4; ++c) {
                const bool on = v.boneWt[c] > 0 && v.boneIdx[c] < bones.size();
                g.bidx[c] = on ? static_cast<uint32_t>(bones[v.boneIdx[c]]) : 0u;
                g.bwt[c] = on ? v.boneWt[c] : 0.0f;
                s += g.bwt[c];
            }
            if (s > 1e-6f) { for (int c = 0; c < 4; ++c) g.bwt[c] /= s; }
            else { g.bidx[0] = static_cast<uint32_t>(bones[0]); g.bwt[0] = 1.0f; }
        }
        d.vertices.push_back(g);
    }
    d.indices = from.indices;
    d.edges.reserve(from.edges.size());
    for (const auto& e : from.edges) d.edges.push_back({e.a, e.b, e.relationship, e.restLength});
    return d;
}

ModelMeshCPU cloth_mesh(const ClothPieceCPU& piece, size_t k) {
    ModelMeshCPU mesh;
    mesh.sourceIndex = kClothPart + static_cast<int>(k);
    mesh.meshName = "cloth";
    mesh.materialIndex = piece.materialIndex;
    mesh.materialToken = piece.materialToken;
    mesh.visBone = piece.visBone;
    mesh.fvf = piece.fvf;
    if (piece.vertices.empty() || piece.indices.size() < 3) return mesh;
    mesh.vertices = piece.vertices;
    mesh.vertexCount = static_cast<uint32_t>(piece.vertices.size());
    castlemist::model::describeFvf(piece.fvf, &mesh.stride);
    mesh.hasSkin = piece.hasWeights;
    mesh.hasTangents = true;   // parseCloth gives every vertex a frame
    mesh.indices.reserve(piece.indices.size());
    for (size_t i = 0; i + 2 < piece.indices.size(); i += 3) {
        if (std::max({piece.indices[i], piece.indices[i + 1], piece.indices[i + 2]}) >= mesh.vertices.size()) continue;
        mesh.indices.insert(mesh.indices.end(), &piece.indices[i], &piece.indices[i] + 3);
    }
    if (mesh.indices.empty()) mesh.vertices.clear(), mesh.vertexCount = 0;
    return mesh;
}

int append_rest_cloth(ModelPreview& m) {
    int added = 0;
    for (size_t k = 0; k < m.clothPieces.size(); ++k) {
        const int part = kClothPart + static_cast<int>(k);
        if (std::any_of(m.meshes.begin(), m.meshes.end(), [&](const ModelMeshCPU& x) { return x.sourceIndex == part; })) continue;
        ModelMeshCPU mesh = cloth_mesh(m.clothPieces[k], k);
        if (mesh.vertices.empty()) continue;
        m.totalVerts += static_cast<uint32_t>(mesh.vertices.size());
        m.totalTris += static_cast<uint32_t>(mesh.indices.size() / 3);
        m.meshes.push_back(std::move(mesh));
        ++added;
    }
    return added;
}

} // namespace castlemist::extract
