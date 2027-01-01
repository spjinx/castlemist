/// @file
/// @brief ModelMeshCPU -> glTF mesh (one primitive: positions/normals/UV,
///        optional tangents and skin attributes, and an index buffer).

#include "internal.h"

#include "castlemist/core/tangent_frame.h"
#include "castlemist/exportgltf/world_lods.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace castlemist::exportgltf {

using nlohmann::json;

namespace {

constexpr int kFloat = 5126;
constexpr int kUnsignedShort = 5123;
constexpr int kUnsignedInt = 5125;
constexpr int kArrayBuffer = 34962;
constexpr int kElementArrayBuffer = 34963;

} // namespace

std::vector<MeshExportInfo> write_meshes(GltfWriter& w, const ModelPreview& model,
                                         const std::vector<int>& materialIndices, int lodLevels,
                                         bool uv1CopyToUv4, bool vertexColors, bool allUvSets) {
    std::vector<MeshExportInfo> out;
    out.reserve(model.meshes.size());

    for (size_t mi = 0; mi < model.meshes.size(); ++mi) {
        const ModelMeshCPU& mesh = model.meshes[mi];
        if (mesh.vertices.empty() || mesh.indices.size() < 3) continue;
        // A mesh whose material index names no material is an editor helper the game never
        // draws (3124756's "mounta" / "mountb" attach markers and "scaleref" box, 2026-10-22):
        // exported, it came out with no material and Unity drew it with its Default-Material.
        if (mesh.materialIndex >= model.materials.size()) continue;

        size_t n = mesh.vertices.size();
        std::vector<float> positions, normals, uvs, tangents, colors;
        std::vector<uint16_t> joints;
        std::vector<float> weights;
        positions.reserve(n * 3);
        normals.reserve(n * 3);
        uvs.reserve(n * 2);

        // Extra UV channel(s) this mesh's material actually samples for its
        // diffuse/normal texture, beyond UV0 -- see ModelMaterialCPU::diffuseUv's
        // doc comment. Binding every texture to TEXCOORD_0 regardless of which
        // channel it really uses is what made trim-sheet/detail materials (more
        // than one texture layered over the same geometry via different UV
        // sets) export misaligned. `channel` is 1..7 (GVertex.uv1[channel-1]);
        // 0 (already covered by TEXCOORD_0/`uvs` above) is never added here.
        // Also covers extraTextures (decal/detail/mask layers beyond
        // diffuse/normal -- see that struct's doc comment): the occlusionTexture
        // slot material_export.cpp wires the first one to needs its own real UV
        // set too, and any material can carry more than one distinct extra
        // channel (this exact model: diffuse+normal share UV0, one decal
        // overlay uses UV1).
        std::vector<uint8_t> extraChannels;
        if (mesh.materialIndex < materialIndices.size()) {
            const ModelMaterialCPU& mat = model.materials[mesh.materialIndex];
            auto addChannel = [&](uint8_t named) {
                const uint8_t c = vertex_uv_set(named);
                if (c != 0 && std::find(extraChannels.begin(), extraChannels.end(), c) == extraChannels.end())
                    extraChannels.push_back(c);
            };
            addChannel(mat.diffuseUv);
            if (mat.surfaceTex >= 0) addChannel(mat.surfaceUv);
            addChannel(mat.normalUv);
            for (const auto& ex : mat.extraTextures) addChannel(ex.uvIndex);
        }
        if (mesh.exportUv1 && std::find(extraChannels.begin(), extraChannels.end(), uint8_t{1}) == extraChannels.end())
            extraChannels.push_back(1);
        if (allUvSets)
            for (uint8_t c = 1; c < 8; ++c)
                if ((mesh.fvf & ((0x100u << c) | (0x10000u << c))) &&
                    std::find(extraChannels.begin(), extraChannels.end(), c) == extraChannels.end())
                    extraChannels.push_back(c);
        if (allUvSets) std::sort(extraChannels.begin(), extraChannels.end());
        // extraSource[e]: the GVertex channel TEXCOORD_<extraChannels[e]> is read from.
        std::vector<uint8_t> extraSource(extraChannels);
        if (uv1CopyToUv4 && std::find(extraChannels.begin(), extraChannels.end(), uint8_t{1}) != extraChannels.end()) {
            for (uint8_t c : {uint8_t{2}, uint8_t{3}})
                if (std::find(extraChannels.begin(), extraChannels.end(), c) == extraChannels.end()) {
                    extraChannels.push_back(c);
                    extraSource.push_back(c);
                }
            if (std::find(extraChannels.begin(), extraChannels.end(), uint8_t{4}) == extraChannels.end()) {
                extraChannels.push_back(4);
                extraSource.push_back(1);
            }
        }
        std::vector<std::vector<float>> extraUvs(extraChannels.size());
        for (auto& e : extraUvs) e.reserve(n * 2);

        float minP[3] = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                         std::numeric_limits<float>::max()};
        float maxP[3] = {std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(),
                         std::numeric_limits<float>::lowest()};

        for (const GVertex& v : mesh.vertices) {
            positions.push_back(v.px); positions.push_back(v.py); positions.push_back(v.pz);
            minP[0] = std::min(minP[0], v.px); minP[1] = std::min(minP[1], v.py); minP[2] = std::min(minP[2], v.pz);
            maxP[0] = std::max(maxP[0], v.px); maxP[1] = std::max(maxP[1], v.py); maxP[2] = std::max(maxP[2], v.pz);

            // The game packs a normal into bytes, up to 1.5% off in length; glTF asks for length 1.
            const float len = std::sqrt(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz);
            const bool dir = len > 1e-6f && std::isfinite(len);
            normals.push_back(dir ? v.nx / len : 0.0f);
            normals.push_back(dir ? v.ny / len : 0.0f);
            normals.push_back(dir ? v.nz / len : 1.0f);
            uvs.push_back(v.u); uvs.push_back(v.v);
            for (size_t e = 0; e < extraChannels.size(); ++e) {
                const float* c = v.uv1[extraSource[e] - 1];
                extraUvs[e].push_back(c[0]);
                extraUvs[e].push_back(c[1]);
            }

            if (mesh.hasTangents) {
                // glTF TANGENT is a vec4: a unit xyz (including for packed GW2
                // frames) plus a handedness sign for the bitangent. The explicit
                // GW2 B supplies the sign on each chart.
                const auto g = castlemist::tangent_frame::gltf_tangent(
                    {v.nx, v.ny, v.nz}, {v.tx, v.ty, v.tz}, {v.bx, v.by, v.bz});
                tangents.insert(tangents.end(), {g.t.x, g.t.y, g.t.z, g.w});
            }
            if (vertexColors && mesh.hasColor)
                for (int k = 0; k < 4; ++k) colors.push_back(v.col[k] / 255.0f);
            if (mesh.hasSkin) {
                for (int k = 0; k < 4; ++k) joints.push_back(static_cast<uint16_t>(v.bidx[k]));
                for (int k = 0; k < 4; ++k) weights.push_back(v.bwt[k]);
            }
        }

        json minJson = {minP[0], minP[1], minP[2]};
        json maxJson = {maxP[0], maxP[1], maxP[2]};
        int posAcc = w.add_accessor(positions.data(), positions.size() * sizeof(float), kFloat, "VEC3", n,
                                    kArrayBuffer, &minJson, &maxJson);
        int normAcc = w.add_accessor(normals.data(), normals.size() * sizeof(float), kFloat, "VEC3", n, kArrayBuffer);
        int uvAcc = w.add_accessor(uvs.data(), uvs.size() * sizeof(float), kFloat, "VEC2", n, kArrayBuffer);

        json attributes{{"POSITION", posAcc}, {"NORMAL", normAcc}, {"TEXCOORD_0", uvAcc}};
        for (size_t e = 0; e < extraChannels.size(); ++e) {
            int extraAcc = w.add_accessor(extraUvs[e].data(), extraUvs[e].size() * sizeof(float), kFloat, "VEC2", n,
                                          kArrayBuffer);
            attributes["TEXCOORD_" + std::to_string(extraChannels[e])] = extraAcc;
        }

        if (mesh.hasTangents) {
            int tanAcc = w.add_accessor(tangents.data(), tangents.size() * sizeof(float), kFloat, "VEC4", n, kArrayBuffer);
            attributes["TANGENT"] = tanAcc;
        }
        if (vertexColors && mesh.hasColor) {
            // GW2's vertex colour, as stored (its effect shaders read it as parameters).
            int colAcc = w.add_accessor(colors.data(), colors.size() * sizeof(float), kFloat, "VEC4", n, kArrayBuffer);
            attributes["COLOR_0"] = colAcc;
        }
        if (mesh.hasSkin) {
            int jointsAcc = w.add_accessor(joints.data(), joints.size() * sizeof(uint16_t), kUnsignedShort, "VEC4",
                                           n, kArrayBuffer);
            int weightsAcc = w.add_accessor(weights.data(), weights.size() * sizeof(float), kFloat, "VEC4", n,
                                            kArrayBuffer);
            attributes["JOINTS_0"] = jointsAcc;
            attributes["WEIGHTS_0"] = weightsAcc;
        }

        std::vector<uint32_t> indices32(mesh.indices.begin(), mesh.indices.end());
        int indexAcc = w.add_accessor(indices32.data(), indices32.size() * sizeof(uint32_t), kUnsignedInt, "SCALAR",
                                      indices32.size(), kElementArrayBuffer);

        json primitive{{"attributes", attributes}, {"indices", indexAcc}};
        if (mesh.materialIndex < materialIndices.size()) {
            primitive["material"] = materialIndices[mesh.materialIndex];
        }

        json meshJson{{"primitives", json::array()}};
        std::vector<std::string> emittedTargets;
        // Blend shapes: one POSITION-delta target each; Blender names its shape
        // keys from extras.targetNames, and mesh.weights are their defaults.
        if (!mesh.morphs.empty()) {
            json targets = json::array(), names = json::array(), weightsJson = json::array();
            for (const MorphTargetCPU& mt : mesh.morphs) {
                if (mt.delta.size() != n * 3) continue;
                float lo[3] = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                               std::numeric_limits<float>::max()};
                float hi[3] = {std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(),
                               std::numeric_limits<float>::lowest()};
                for (size_t i = 0; i < n; ++i)
                    for (int c = 0; c < 3; ++c) {
                        lo[c] = std::min(lo[c], mt.delta[i * 3 + c]);
                        hi[c] = std::max(hi[c], mt.delta[i * 3 + c]);
                    }
                json mn = {lo[0], lo[1], lo[2]}, mx = {hi[0], hi[1], hi[2]};
                int acc = w.add_accessor(mt.delta.data(), mt.delta.size() * sizeof(float), kFloat, "VEC3", n,
                                         kArrayBuffer, &mn, &mx);
                targets.push_back({{"POSITION", acc}});
                names.push_back(mt.name);
                emittedTargets.push_back(mt.name);
                weightsJson.push_back(mt.weight);
            }
            if (!targets.empty()) {
                primitive["targets"] = targets;
                meshJson["weights"] = weightsJson;
                meshJson["extras"] = {{"targetNames", names}};
            }
        }
        meshJson["primitives"].push_back(primitive);
        const json lodTemplate = meshJson;   // before add_mesh moves it
        int meshIdx = w.add_mesh(meshJson);

        MeshExportInfo info;
        info.meshIndex = meshIdx;
        info.materialIndex = mesh.materialIndex;
        info.sourceIndex = mi;
        info.morphTargets = std::move(emittedTargets);
        // World export LODs (world_lods.h): one glTF mesh per level with its own set.
        for (int level = 1, prev = -1; level < lodLevels; ++level) {
            const int src = mesh_lod_source(mesh, level);
            if (src < 0 || src == prev) continue;   // repeats LOD0 or the level before
            prev = src;
            const std::vector<uint32_t>& lod = mesh.lodIndices[size_t(src)];
            const int lodAcc = w.add_accessor(lod.data(), lod.size() * sizeof(uint32_t), kUnsignedInt, "SCALAR",
                                              lod.size(), kElementArrayBuffer);
            json lodMesh = lodTemplate;
            lodMesh["primitives"][0]["indices"] = lodAcc;
            info.lods.emplace_back(level, w.add_mesh(lodMesh));
        }
        out.push_back(info);
    }
    return out;
}

} // namespace castlemist::exportgltf
