/// @file
/// @brief Exports of one model leave out its far copies (castlemist/exportgltf/far_copies.h).

#include "test_framework.h"

#include "castlemist/exportgltf/far_copies.h"
#include "castlemist/exportgltf/gltf_export.h"
#include "castlemist/extract/cloth_mesh.h"
#include "castlemist/extract/model_lod_view.h"

#include <nlohmann/json.hpp>

#include <cstring>
#include <set>
#include <string>
#include <vector>

namespace ex = castlemist::extract;
using namespace castlemist::exportgltf;
using nlohmann::json;

namespace {

ModelMeshCPU triangle(uint32_t material, uint32_t flags, const char* name) {
    ModelMeshCPU m;
    m.vertices.resize(3);
    for (GVertex& v : m.vertices) v = GVertex{};
    m.vertices[1].px = m.vertices[2].py = 1.0f;
    for (GVertex& v : m.vertices) v.nz = 1.0f;
    m.indices = {0, 1, 2};
    m.vertexCount = 3;
    m.materialIndex = material;
    m.meshFlags = flags;
    m.meshName = name;
    return m;
}

ModelMeshCPU cloth(uint32_t material) {
    ModelMeshCPU m = triangle(material, 0, "cloth");
    m.sourceIndex = ex::kClothPart;
    return m;
}

/// Material i draws picture i; the shader facts run beside the materials.
ModelPreview model_of(std::vector<ModelMeshCPU> meshes, size_t materials) {
    ModelPreview p;
    p.meshes = std::move(meshes);
    for (size_t i = 0; i < materials; ++i) {
        ModelMaterialCPU m;
        m.index = static_cast<uint32_t>(i);
        m.diffuseTex = static_cast<int>(i);
        p.materials.push_back(m);
        GameMaterial g;
        g.index = static_cast<uint32_t>(i);
        p.gameMaterials.push_back(g);
        ModelTextureCPU t;
        t.fileId = 0;   // made here: the export names it by its place
        t.width = t.height = 1;
        t.rgba = {static_cast<uint8_t>(i), 0, 0, 255};
        p.textures.push_back(t);
    }
    return p;
}

std::vector<uint8_t> glb(const ModelPreview& m) {
    std::vector<uint8_t> bytes;
    GltfExportOptions o;
    o.glbBytes = &bytes;
    CHECK(export_model_gltf(m, "never_written.glb", o).ok);
    return bytes;
}

json doc_of(const std::vector<uint8_t>& bytes) {
    if (bytes.size() < 20) return json::object();
    uint32_t n = 0;
    std::memcpy(&n, bytes.data() + 12, 4);
    return json::parse(bytes.begin() + 20, bytes.begin() + 20 + n);
}

std::set<std::string> mesh_nodes(const json& j) {
    std::set<std::string> out;
    for (const json& n : j["nodes"])
        if (n.contains("mesh")) out.insert(n["name"].get<std::string>());
    return out;
}

std::string left_out(const std::vector<FarCopyMesh>& meshes) {
    std::string s;
    for (const bool b : far_copies_to_leave_out(meshes)) s += b ? 'x' : '.';
    return s;
}

} // namespace

// Model 86120 has such a material. The export read past the end of the vertex: other numbers on every run.
CM_TEST(exportgltf_uv_sets, a_texture_on_a_uv_set_no_vertex_has_reads_the_first) {
    ModelPreview m = model_of({triangle(0, 0, "a")}, 2);
    m.materials[0].normalTex = 1;
    m.materials[0].normalUv = 194;
    m.materials[0].extraTextures.push_back({1, 3, 0, "mask"});
    const json doc = doc_of(glb(m));
    const json& attributes = doc["meshes"][0]["primitives"][0]["attributes"];
    CHECK(attributes.contains("TEXCOORD_0"));
    CHECK(attributes.contains("TEXCOORD_3"));   // one the vertex has stays
    CHECK_FALSE(attributes.contains("TEXCOORD_194"));
    CHECK(doc["materials"][0].contains("normalTexture"));
    CHECK_EQ(doc["materials"][0]["normalTexture"].value("texCoord", 0), 0);
}

// What the model view shows at full detail is what an export keeps.
CM_TEST(far_copies, only_what_full_detail_does_not_show_goes) {
    CHECK_EQ(left_out({}), std::string());
    CHECK_EQ(left_out({{0, true, false}, {2, true, false}}), std::string(".."));
    CHECK_EQ(left_out({{4, true, false}, {0, true, false}, {1, true, false}}), std::string("x.x"));
    CHECK_EQ(left_out({{0, true, false}, {4 | ex::kMeshFlagLodByName, true, false}}), std::string(".x"));
    // Far copies alone are the model, also beside cloth or a body that draws nothing.
    CHECK_EQ(left_out({{4, true, false}, {4, true, false}}), std::string(".."));
    CHECK_EQ(left_out({{4, true, false}, {1, true, false}}), std::string(".."));
    CHECK_EQ(left_out({{4, true, false}, {0, true, true}}), std::string(".."));
    CHECK_EQ(left_out({{4, true, false}, {0, false, false}}), std::string(".."));
    CHECK_EQ(left_out({{0, true, false}, {4, false, false}}), std::string(".."));
}

CM_TEST(far_copies, a_far_copy_goes_with_what_only_it_used) {
    // Materials: 0 the copy's own, 1 the body's, 2 shared by both, 3 a cloud's, 4 without a user.
    ModelPreview whole = model_of({triangle(0, ex::kMeshFlagLodProxy, "lod"), triangle(1, 0, "body"), triangle(2, 0, ""),
                                   triangle(2, ex::kMeshFlagLodProxy, "lod"), cloth(1)}, 5);
    whole.clouds.resize(1);
    whole.clouds[0].materialIndex = 3;
    ModelPreview cut = whole;
    CHECK_EQ(count_far_copies(whole), size_t(2));
    const FarCopiesOut out = leave_out_far_copies(cut);
    CHECK_EQ(out.meshes, size_t(2));
    CHECK_EQ(out.materials, size_t(1));
    CHECK_EQ(out.textures, size_t(1));
    CHECK_EQ(count_far_copies(cut), size_t(0));

    // Every place still names the same thing.
    CHECK_EQ(cut.meshes.size(), whole.meshes.size());
    CHECK_EQ(cut.materials.size(), size_t(4));
    CHECK_EQ(cut.gameMaterials.size(), size_t(4));
    for (size_t i = 0; i < 4; ++i) CHECK_EQ(cut.gameMaterials[i].index, cut.materials[i].index);
    CHECK_EQ(cut.materials[cut.meshes[1].materialIndex].index, 1u);
    CHECK_EQ(cut.materials[cut.meshes[2].materialIndex].index, 2u);
    CHECK_EQ(cut.materials[cut.meshes[4].materialIndex].index, 1u);
    CHECK_EQ(cut.materials[cut.clouds[0].materialIndex].index, 3u);

    // The file: the same nodes but the two, no picture of the copy, the others under their own names.
    const json a = doc_of(glb(whole)), b = doc_of(glb(cut));
    std::set<std::string> gone = mesh_nodes(a);
    for (const std::string& n : mesh_nodes(b)) CHECK_EQ(gone.erase(n), size_t(1));
    CHECK_EQ(gone.size(), size_t(2));
    CHECK_EQ(a["images"].size(), size_t(5));
    CHECK_EQ(b["images"].size(), size_t(4));
    std::set<std::string> pictures;
    for (const json& i : a["images"]) pictures.insert(i.value("name", ""));
    for (const json& i : b["images"]) CHECK_EQ(pictures.erase(i.value("name", "")), size_t(1));
}

// A 3D view's shader may name a picture that no export writes for that material.
CM_TEST(far_copies, a_picture_only_a_sampler_names_goes_too) {
    ModelPreview m = model_of({triangle(0, 0, "body"), triangle(1, ex::kMeshFlagLodProxy, "lod")}, 2);
    GameSamplerCPU s;
    s.gameTex = 1;
    m.gameMaterials[0].samplers.push_back(s);
    CHECK_EQ(leave_out_far_copies(m).textures, size_t(1));
    CHECK_EQ(doc_of(glb(m))["images"].size(), size_t(1));
}

// Nor does one read a material's colour layers: the world export does.
CM_TEST(far_copies, a_picture_only_a_colour_layer_names_goes_too) {
    ModelPreview m = model_of({triangle(0, 0, "body"), triangle(1, ex::kMeshFlagLodProxy, "lod")}, 3);
    m.materials[2].diffuseTex = -1;
    ModelColorLayerCPU layer;
    layer.tex.texIndex = 1;   // the copy's
    m.materials[0].colorLayers.push_back(layer);
    layer.tex.texIndex = 2;   // never the copy's: stays as in any other model
    m.materials[0].colorLayers.push_back(layer);
    CHECK_EQ(leave_out_far_copies(m).textures, size_t(1));
    CHECK_EQ(doc_of(glb(m))["images"].size(), size_t(2));
}

CM_TEST(far_copies, a_model_without_any_to_leave_out_exports_the_same_bytes) {
    for (const ModelPreview& whole :
         {model_of({triangle(0, 0, "body"), triangle(1, 2, "")}, 3),                                   // none
          model_of({triangle(0, ex::kMeshFlagLodProxy, "lod"), triangle(1, ex::kMeshFlagLodProxy, "lod")}, 2),   // nothing else
          model_of({triangle(0, ex::kMeshFlagLodProxy, "lod"), cloth(1)}, 2)}) {
        ModelPreview m = whole;
        const FarCopiesOut out = leave_out_far_copies(m);
        CHECK_EQ(out.meshes + out.materials + out.textures, size_t(0));
        CHECK(glb(m) == glb(whole));
    }
}

CM_TEST(far_copies, the_note_counts_them) {
    CHECK(far_copies_note(0).empty());
    CHECK(far_copies_note(1).starts_with("1 far copy was left out"));
    CHECK(far_copies_note(3).starts_with("3 far copies were left out"));
}
