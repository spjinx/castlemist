/// @file
/// @brief Exports of one model leave out its far copies (far_copies.h).
#include "castlemist/exportgltf/far_copies.h"

#include "castlemist/extract/cloth_mesh.h"
#include "castlemist/extract/model_lod_view.h"

#include <algorithm>
#include <utility>

namespace castlemist::exportgltf {

namespace {

/// Calls @p f with every place in ModelPreview::textures an export of one model writes for @p mat.
template <class F>
void each_texture(const ModelMaterialCPU& mat, F&& f) {
    for (const int t : {mat.diffuseTex, mat.normalTex, mat.emissiveTex, mat.metalRoughTex, mat.surfaceTex}) f(t);
    for (const auto& x : mat.extraTextures) f(x.texIndex);
}

/// Calls @p f with every field of @p model that is a place in ModelPreview::materials.
template <class F>
void each_material_user(ModelPreview& model, F&& f) {
    for (ModelMeshCPU& m : model.meshes) f(m.materialIndex);
    for (ClothPieceCPU& c : model.clothPieces) f(c.materialIndex);
    for (ParticleCloudCPU& c : model.clouds) f(c.materialIndex);
    for (LightningBoltCPU& b : model.lightning) f(b.materialIndex);
    for (StreakCPU& s : model.streaks) f(s.materialIndex);
}

/// The textures the exports write for the materials, by place; for the marked ones alone with @p only.
std::vector<bool> textures_written(const ModelPreview& model, const std::vector<bool>* only = nullptr) {
    std::vector<bool> named(model.textures.size(), false);
    for (size_t i = 0; i < model.materials.size(); ++i) {
        if (only && !(*only)[i]) continue;
        each_texture(model.materials[i], [&](int t) {
            if (t >= 0 && static_cast<size_t>(t) < named.size()) named[static_cast<size_t>(t)] = true;
        });
    }
    return named;
}

/// Erases the marked places of @p list. Returns old place -> new place, -1 for an erased one.
template <class T>
std::vector<int> erase_places(std::vector<T>& list, const std::vector<bool>& gone) {
    std::vector<int> moved(list.size(), -1);
    size_t at = 0;
    for (size_t i = 0; i < list.size(); ++i) {
        if (gone[i]) continue;
        moved[i] = static_cast<int>(at);
        if (at != i) list[at] = std::move(list[i]);
        ++at;
    }
    list.erase(list.begin() + static_cast<std::ptrdiff_t>(at), list.end());
    return moved;
}

size_t count(const std::vector<bool>& v) { return static_cast<size_t>(std::count(v.begin(), v.end(), true)); }

std::vector<FarCopyMesh> meshes_of(const ModelPreview& model) {
    std::vector<FarCopyMesh> meshes;
    meshes.reserve(model.meshes.size());
    for (const ModelMeshCPU& m : model.meshes)
        meshes.push_back({m.meshFlags, !m.vertices.empty() && m.indices.size() >= 3 && m.materialIndex < model.materials.size(),
                          extract::is_cloth_mesh(m)});
    return meshes;
}

} // namespace

std::vector<bool> far_copies_to_leave_out(const std::vector<FarCopyMesh>& meshes) {
    std::vector<bool> out(meshes.size(), false);
    std::vector<uint32_t> flags;
    bool body = false;
    for (const FarCopyMesh& m : meshes) {
        if (!m.drawable) continue;
        flags.push_back(m.flags);
        body = body || (!m.cloth && !extract::mesh_flags_lod_proxy(m.flags));
    }
    if (!body) return out;
    const std::vector<bool> shown = extract::lod_view_default_shown(flags);
    size_t at = 0;
    for (size_t i = 0; i < meshes.size(); ++i)
        if (meshes[i].drawable) out[i] = !shown[at++];
    return out;
}

size_t count_far_copies(const ModelPreview& model) { return count(far_copies_to_leave_out(meshes_of(model))); }

FarCopiesOut leave_out_far_copies(ModelPreview& model) {
    FarCopiesOut r;
    const std::vector<FarCopyMesh> meshes = meshes_of(model);
    const std::vector<bool> out = far_copies_to_leave_out(meshes);
    r.meshes = count(out);
    if (!r.meshes) return r;

    // A material goes when a far copy used it and nothing else does.
    constexpr uint32_t kNone = UINT32_MAX;
    std::vector<bool> goes(model.materials.size(), false);
    for (size_t i = 0; i < model.meshes.size(); ++i) {
        if (!out[i]) continue;
        ModelMeshCPU& m = model.meshes[i];
        goes[m.materialIndex] = true;
        model.totalVerts -= std::min(model.totalVerts, static_cast<uint32_t>(m.vertices.size()));
        model.totalTris -= std::min(model.totalTris, static_cast<uint32_t>(m.indices.size() / 3));
        m.vertices.clear();
        m.indices.clear();
        m.lodIndices.clear();
        m.morphs.clear();
        m.materialIndex = kNone;
    }
    // A mesh nothing draws is no user: if its material goes, it has none.
    std::vector<uint32_t> undrawn(model.meshes.size(), kNone);
    for (size_t i = 0; i < model.meshes.size(); ++i)
        if (!meshes[i].drawable) std::swap(undrawn[i], model.meshes[i].materialIndex);
    each_material_user(model, [&](uint32_t i) {
        if (i < goes.size()) goes[i] = false;
    });
    for (size_t i = 0; i < model.meshes.size(); ++i)
        if (!meshes[i].drawable) model.meshes[i].materialIndex = undrawn[i];
    r.materials = count(goes);
    if (!r.materials) return r;

    const std::vector<bool> named = textures_written(model, &goes);
    // gameMaterials runs parallel to materials when it is there.
    if (model.gameMaterials.size() == model.materials.size()) erase_places(model.gameMaterials, goes);
    const std::vector<int> material = erase_places(model.materials, goes);
    each_material_user(model, [&](uint32_t& i) {
        if (i < material.size()) i = static_cast<uint32_t>(material[i]);   // -1: kNone
    });

    // A texture without pixels is not written (the baked atlas does the same with its old ones).
    // One that only a shader's sampler or a colour layer still names goes too: the 3D views and the
    // world export read those, an export of one model does not.
    const std::vector<bool> still = textures_written(model);
    for (size_t i = 0; i < named.size(); ++i) {
        if (!named[i] || still[i]) continue;
        model.textures[i].rgba = {};
        ++r.textures;
    }
    return r;
}

std::string far_copies_note(size_t meshes) {
    if (!meshes) return {};
    return meshes == 1 ? "1 far copy was left out: a rough copy the game shows at a distance."
                       : std::to_string(meshes) + " far copies were left out: rough copies the game shows at a distance.";
}

} // namespace castlemist::exportgltf
