/// @file
/// @brief Orchestrates one ModelPreview -> one .glb document (the single-model export path).

#include "internal.h"
#include "castlemist/core/write_atomic.h"
#include "castlemist/exportgltf/world_lods.h"
#include "castlemist/extract/mirror.h"
#include "long_path.h"
#include "sha1.h"

#include <algorithm>
#include <filesystem>
#include <fstream>

namespace castlemist::exportgltf {

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

/// Every textureInfo under @p j ("...Texture": {index, texCoord}) with its index
/// replaced by the image URI it samples ("image"), so the key names content
/// (pool files are content- or fileId-named), not this file's numbering.
void resolve_textures(const GltfWriter& w, json& j) {
    if (!j.is_object()) return;
    for (auto it = j.begin(); it != j.end(); ++it) {
        json& v = it.value();
        const std::string& k = it.key();
        if (v.is_object() && k.size() > 7 && k.compare(k.size() - 7, 7, "Texture") == 0 && v.contains("index") &&
            v["index"].is_number_integer()) {
            v["image"] = w.texture_uri(v["index"].get<int>());
            v.erase("index");
        } else if (v.is_object()) {
            resolve_textures(w, v);
        }
    }
}

/// Task 15d: each material's key, SHA-1 of {gltf: the material without its name,
/// textures resolved; vrchat: the caller's input}, written as
/// extras.castlemistMaterialKey. nlohmann::json keeps object keys sorted, so the
/// text is canonical for equal content.
std::vector<std::string> write_material_keys(GltfWriter& w, const std::vector<int>& materialIndices,
                                             const std::vector<std::string>& inputs) {
    std::vector<std::string> keys;
    keys.reserve(materialIndices.size());
    for (size_t i = 0; i < materialIndices.size(); ++i) {
        json g = w.material_json(materialIndices[i]);
        g.erase("name");
        resolve_textures(w, g);
        const std::string key = sha1_hex(json{{"gltf", g}, {"vrchat", inputs[i]}}.dump());
        w.material_json(materialIndices[i])["extras"]["castlemistMaterialKey"] = key;
        keys.push_back(key);
    }
    return keys;
}

/// Writes @p glb beside @p path under a name of its own, then gives it that name: a full disk or
/// a cancel leaves the file that was there. "" when done, else what went wrong.
std::string write_glb_file(const fs::path& path, const std::vector<uint8_t>& glb, const std::atomic<bool>* cancel) {
    const auto shown = path.u8string();
    const std::string name = "'" + std::string(shown.begin(), shown.end()) + "'";
    const fs::path temp = long_path(path.parent_path() / core::detail::temp_name(path.filename().wstring(), 0));
    std::error_code ec;
    std::string error;
    {
        std::ofstream out(temp, std::ios::binary);
        if (!out) return "Could not open " + name + " for writing.";
        constexpr size_t kChunk = size_t{16} << 20;
        for (size_t at = 0; out && at < glb.size() && error.empty(); at += kChunk) {
            if (cancel && cancel->load()) error = "export cancelled";
            else out.write(reinterpret_cast<const char*>(glb.data() + at),
                           static_cast<std::streamsize>(std::min(kChunk, glb.size() - at)));
        }
        out.close();
        if (error.empty() && !out) error = "Failed writing " + name + ". Is the disk full?";
    }
    if (error.empty()) {
        fs::rename(temp, long_path(path), ec);
        if (!ec) return {};
        error = "Could not write " + name + ". Is it open in another program?";
    }
    fs::remove(temp, ec);
    return error;
}

} // namespace

GltfExportResult export_model_gltf(const ModelPreview& model, const std::string& glbPath,
                                   const GltfExportOptions& opts) {
    GltfExportResult result;
    result.glbPath = glbPath;

    // A model of effects alone (particle clouds on bones) still exports: its skeleton,
    // animations, materials and the particle sidecar.
    if (model.meshes.empty() && !model.hasEffects()) {
        result.error = "This model has no drawable meshes to export.";
        return result;
    }

    fs::path outPath = fs::path(std::u8string(glbPath.begin(), glbPath.end()));  // glbPath is UTF-8
    std::string stem = outPath.stem().string();

    std::error_code ec;
    make_dirs(outPath.parent_path(), ec);

    // Between the steps that take long (each texture is packed as a PNG, each clip is sampled).
    const auto cancelled = [&] {
        if (!opts.cancel || !opts.cancel->load()) return false;
        result.error = "export cancelled";
        return true;
    };
    GltfWriter w;
    if (opts.generatedImages) w.set_generated_pool(opts.generatedImages.get(), opts.generatedImageUriPrefix);

    std::vector<int> texIndices;
    using extract::MissingTextureReason;
    std::vector<std::optional<MissingTextureReason>> failures;
    // The world export writes many models at once: each stays on its own thread there.
    std::shared_ptr<ExportPngs> pngs = opts.pngs;
    const bool parallel = !opts.sharedImages && !opts.generatedImages;
    if (parallel) {
        if (!pngs) pngs = std::make_shared<ExportPngs>();
        if (pngs->textures.size() != model.textures.size()) pngs->encode_textures(model.textures, opts.cancel);
        if (cancelled()) return result;
    }
    write_model_textures(w, model.textures, texIndices, opts.imageDirUtf8, opts.imageUriPrefix,
                         opts.sharedImages.get(), opts.sharedImageUriPrefix, &failures,
                         parallel ? &pngs->textures : nullptr, opts.cancel);
    if (cancelled()) return result;
    const uint32_t sourceId = opts.modelFileId ? opts.modelFileId : model.sourceFileId;
    for (const ModelMaterialCPU& mat : model.materials) {
        auto add = [&](uint32_t fileId, const std::string& role, MissingTextureReason reason) {
            result.missingTextures.push_back({sourceId, mat.index, material_name(mat), fileId,
                                              role.empty() ? "texture" : role, reason});
        };
        for (const auto& slot : mat.missingTextureSlots) {
            // A character atlas or a bake can fill an empty slot before export.
            if (slot.reason == MissingTextureReason::NoSource &&
                ((slot.role == "diffuse" && mat.diffuseTex >= 0) ||
                 (slot.role == "normal" && mat.normalTex >= 0))) continue;
            add(slot.fileId, slot.role, slot.reason);
        }
        auto check = [&](int i, const std::string& role) {
            if (i >= 0 && static_cast<size_t>(i) < failures.size() && failures[i])
                add(model.textures[i].fileId, role, *failures[i]);
        };
        check(mat.diffuseTex, "diffuse");
        check(mat.normalTex, "normal");
        check(mat.emissiveTex, "emissive");
        check(mat.metalRoughTex, "metallicRoughness");
        for (const auto& extra : mat.extraTextures) check(extra.texIndex, extra.role);
    }
    sort_texture_issues(result.missingTextures);
    std::vector<int> materialIndices = write_materials(w, model, texIndices, &result.materialSlotMaps, pngs.get(),
                                                       parallel ? &pngs->cache : nullptr, opts.cancel);
    pngs.reset();
    if (cancelled()) return result;
    if (!opts.materialKeyInputs.empty() && opts.materialKeyInputs.size() == materialIndices.size())
        result.materialKeys = write_material_keys(w, materialIndices, opts.materialKeyInputs);
    if (cancelled()) return result;
    std::optional<ModelPreview> flipped;
    if (opts.unmirror) flipped = extract::mirrored_geometry(model);
    const ModelPreview& geometry = flipped ? *flipped : model;
    std::vector<MeshExportInfo> meshes =
        write_meshes(w, geometry, materialIndices, opts.exportLods ? model_lod_levels(model) : 1, opts.uv1CopyToUv4,
                     opts.vertexColors, opts.allUvSets);
    if (cancelled()) return result;

    result.textureImages.assign(texIndices.size(), -1);
    for (size_t i = 0; i < texIndices.size(); ++i) result.textureImages[i] = w.texture_image(texIndices[i]);

    std::vector<JointExportInfo> joints;
    int skinIndex = -1;
    if (!model.joints.empty()) {
        joints = write_skeleton(w, geometry, stem);
        skinIndex = write_skin(w, geometry, joints);
        result.animations = write_animations(w, geometry, joints, opts.animFps, parallel, opts.cancel);
        for (const GltfEmittedAnimation& a : result.animations) result.animationClips.push_back(a.sourceIndex);
        for (const JointExportInfo& j : joints) result.jointNodes.push_back(j.nodeIndex);
    }
    if (cancelled()) return result;

    json rootChildren = json::array();
    for (const MeshExportInfo& mesh : meshes) {
        // ModelMeshDataV66.meshName when the file actually named this submesh
        // (see ModelMeshCPU::meshName's doc comment) -- still suffixed with
        // the source index, since several submeshes commonly share one name
        // (this exact model: most of them are just "airship") and glTF node
        // names aren't required to be unique but Blender's Outliner is much
        // more useful when they are.
        const std::string nodeName = mesh_node_name(model, mesh.sourceIndex, stem);
        json node{{"name", nodeName}, {"mesh", mesh.meshIndex}};
        if (skinIndex >= 0 && model.meshes[mesh.sourceIndex].hasSkin) node["skin"] = skinIndex;
        if (const std::optional<MeshPartNote>& note = model.meshes[mesh.sourceIndex].partNote) {
            json& extras = node["extras"];
            extras["castlemist_part"] = note->part;
            extras["castlemist_uv_tile"] = note->uvTile;
            if (!note->coveredBy.empty()) extras["castlemist_covered_by"] = note->coveredBy;
            if (!note->paintedMaterial.empty()) extras["castlemist_painted_material"] = note->paintedMaterial;
        }
        const int nodeIndex = w.add_node(std::move(node));
        result.meshNodes.push_back({mesh.sourceIndex, nodeIndex, nodeName, mesh.morphTargets});
        rootChildren.push_back(nodeIndex);
    }
    // World export LODs: "<LOD0 node name>_LOD<k>", after every LOD0 node, only for
    // the levels a mesh has its own index set for (world_lods.h).
    for (const MeshExportInfo& mesh : meshes) {
        if (mesh.lods.empty()) continue;
        const std::string base = mesh_node_name(model, mesh.sourceIndex, stem);
        for (const auto& [level, meshIndex] : mesh.lods) {
            json node{{"name", base + "_LOD" + std::to_string(level)}, {"mesh", meshIndex}};
            if (skinIndex >= 0 && model.meshes[mesh.sourceIndex].hasSkin) node["skin"] = skinIndex;
            rootChildren.push_back(w.add_node(std::move(node)));
        }
    }
    for (size_t i = 0; i < model.joints.size(); ++i) {
        if (model.joints[i].parent < 0) rootChildren.push_back(joints[i].nodeIndex);
    }

    // The scene root absorbs the turn from GW2's axes (up is -Z) to glTF's Y-up
    // (kUprightRoot) so every mesh vertex and joint transform
    // below it stays in GW2's own native numbers -- see internal.h's design note.
    // A world model file takes map_to_gltf_root instead (a reflection, so a
    // matrix rather than a quaternion): its data is then in map space.
    json root;
    if (opts.rootMatrix) {
        root = json{
            {"name", "GW2_MapToGltf"},
            {"matrix", std::vector<float>(opts.rootMatrix->begin(), opts.rootMatrix->end())},
            {"children", rootChildren},
        };
    } else {
        root = json{
            {"name", "GW2_ZupToYup"},
            {"rotation", {opts.rootRotation[0], opts.rootRotation[1], opts.rootRotation[2], opts.rootRotation[3]}},
            {"children", rootChildren},
        };
        if (opts.rootScale != 1.0) root["scale"] = {opts.rootScale, opts.rootScale, opts.rootScale};
    }
    int rootIndex = w.add_node(std::move(root));
    w.add_scene_root(rootIndex);

    if (!w.image_error().empty()) {
        result.error = w.image_error();
        return result;
    }

    std::vector<uint8_t> glb;
    try {
        glb = w.finish();
    } catch (const std::length_error& e) {
        result.error = e.what();
        return result;
    }
    if (cancelled()) return result;   // from here on files are written
    if (opts.glbBytes) {  // in memory: the caller stages the file
        result.particlesJsonPath = write_particle_sidecar(model, materialIndices, glbPath);
        *opts.glbBytes = std::move(glb);
        result.ok = true;
        return result;
    }
    if (result.error = write_glb_file(outPath, glb, opts.cancel); !result.error.empty()) return result;
    result.particlesJsonPath = write_particle_sidecar(model, materialIndices, glbPath);

    if (opts.writeTextureLog && !result.missingTextures.empty()) {
        fs::path log = outPath;
        log.replace_extension();
        log += L"_export.log";
        if (write_texture_issue_log(log, result.missingTextures)) {
            const auto u8 = log.u8string();
            result.textureLogPath.assign(u8.begin(), u8.end());
        }
    }
    result.ok = true;
    return result;
}

} // namespace castlemist::exportgltf
