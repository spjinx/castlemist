/// @file
/// @brief The looks a map's placements give a model (see world_looks.h).

#include "castlemist/exportgltf/world_looks.h"

#include "castlemist/exportgltf/world_lods.h"
#include "castlemist/extract/material_tint.h"
#include "internal.h"

#include <algorithm>
#include <tuple>

namespace castlemist::exportgltf {

namespace {

namespace cw = castlemist::world;
using Value = std::pair<std::string, std::array<float, 4>>;

/// Whether @p v changes @p mat: another value than its own, or one its shader reads and it does not set.
bool changes(const ModelMaterialCPU& mat, const Value& v) {
    for (const auto& [name, own] : mat.namedConstantVectors)
        if (name == v.first) return own != v.second;
    if (!mat.recipe || !mat.recipe->decoded) return true;
    const auto& u = mat.recipe->uniforms;
    return std::any_of(u.begin(), u.end(), [&](const auto& x) { return x.name == v.first; });
}

/// Sets a shader value, and what the loader reads out of it (model_preview.cpp).
void set_value(ModelMaterialCPU& mat, const Value& v) {
    const auto& [name, value] = v;
    const auto at = std::find_if(mat.namedConstantVectors.begin(), mat.namedConstantVectors.end(),
                                 [&](const auto& c) { return c.first == name; });
    if (at != mat.namedConstantVectors.end()) {
        at->second = value;
        for (auto& c : mat.namedConstants)
            if (c.first == name) c.second = value[0];
    } else {
        mat.namedConstantVectors.emplace_back(name, value);
        mat.namedConstants.emplace_back(name, value[0]);
    }
    if (name == "prkfall")   // where snow or sand begins and ends (as the map window's own_falloff)
        for (ModelColorLayerCPU& l : mat.colorLayers) std::copy_n(value.begin(), 2, l.fall);
    if (name == "mtlness") mat.metallic = std::clamp(value[0], 0.0f, 1.0f);
    else if (name == "specstr") mat.roughness = 1.0f - std::clamp(value[0], 0.0f, 1.0f);
    if (mat.namedConstantVectors.size() == 1) {
        const auto t = castlemist::extract::lone_constant_tint(name, value.data(), mat.recipe.get(), mat.isEffect);
        std::copy(t.begin(), t.end(), mat.tint);
    }
}

} // namespace

ModelLooks add_model_looks(ModelPreview& m, const cw::PropSwaps& swaps, const std::vector<uint32_t>& sets,
                           const std::string& stem, const std::function<bool(uint32_t)>& hasTexture) {
    ModelLooks out;
    const size_t own = m.materials.size();
    out.lookOf.assign(own, -1);

    std::map<uint32_t, int> texOf;
    for (size_t i = 0; i < m.textures.size(); ++i) texOf.emplace(m.textures[i].fileId, static_cast<int>(i));
    const auto texture = [&](uint32_t fileId) {
        const auto [it, fresh] = texOf.try_emplace(fileId, static_cast<int>(m.textures.size()));
        if (fresh) m.textures.emplace_back().fileId = fileId;
        return it->second;
    };

    // One added material per (material, its files' stand-ins, its values).
    using Files = std::map<uint32_t, uint32_t>;
    std::map<std::tuple<uint32_t, Files, std::vector<Value>>, uint32_t> made;
    const auto material = [&](uint32_t base, const Files& files, const std::vector<Value>& values) {
        if (files.empty() && values.empty()) return base;
        const auto [it, fresh] = made.try_emplace({base, files, values}, static_cast<uint32_t>(m.materials.size()));
        if (!fresh) return it->second;
        ModelMaterialCPU mat = m.materials[base];
        const auto file_of = [&](int tex) { return tex >= 0 && tex < static_cast<int>(m.textures.size()) ? m.textures[tex].fileId : 0u; };
        const auto swap = [&](int& tex) {
            if (const auto f = files.find(file_of(tex)); f != files.end()) tex = texture(f->second);
        };
        swap(mat.diffuseTex);
        swap(mat.normalTex);
        for (auto& x : mat.extraTextures) {
            const auto f = files.find(x.fileId);
            if (f == files.end()) continue;
            x.fileId = f->second;
            x.texIndex = texture(f->second);
        }
        const auto layer = [&](ModelLayerTextureCPU& t) {
            const auto f = files.find(t.fileId);
            if (f == files.end()) return;
            t.fileId = f->second;
            t.texIndex = texture(f->second);
        };
        for (ModelColorLayerCPU& l : mat.colorLayers) {
            layer(l.tex);
            for (auto& w : l.weight) layer(w.tex);
            for (auto& t : l.times) layer(t.tex);
        }
        for (uint32_t& id : mat.textureFileIds)
            if (const auto f = files.find(id); f != files.end()) id = f->second;
        for (auto& slot : mat.blitSlots)
            if (const auto f = files.find(slot.first); f != files.end()) slot.first = f->second;
        for (const Value& v : values) set_value(mat, v);
        mat.materialName = material_name(m.materials[base]) + "_look" + std::to_string(m.materials.size() - own + 1);
        m.materials.push_back(std::move(mat));
        out.lookOf.push_back(static_cast<int>(base));
        return it->second;
    };

    const auto drawn = [&](const ModelMeshCPU& mesh) {
        return !mesh.vertices.empty() && mesh.indices.size() >= 3 && mesh.materialIndex < own;
    };
    for (uint32_t set : sets) {
        const cw::PropSwap& s = swaps.sets[set];
        // Each material's files that change. Cubemaps stay the model's own.
        std::vector<Files> files(own);
        for (size_t i = 0; i < own; ++i)
            for (const auto& [file, name] : m.materials[i].blitSlots) {
                const uint32_t to = cw::swapped_texture(m.materials[i].blitSlots, file, s.blit);
                if (to != file && texOf.count(file) && hasTexture(to)) files[i][file] = to;
            }
        // What each mesh draws with; a material all its meshes agree on is swapped as a whole.
        std::map<uint32_t, std::map<size_t, uint32_t>> ofMaterial;
        for (size_t i = 0; i < m.meshes.size(); ++i) {
            if (!drawn(m.meshes[i])) continue;
            const uint32_t base = m.meshes[i].materialIndex;
            std::map<std::string, std::array<float, 4>> values;
            for (const cw::PropConstant& c : s.constants)
                if (m.meshes[i].sourceIndex >= 0 && static_cast<uint32_t>(m.meshes[i].sourceIndex) == c.mesh)
                    values[c.name] = {c.value[0], c.value[1], c.value[2], c.value[3]};
            std::vector<Value> kept;
            for (const auto& v : values)
                if (changes(m.materials[base], {v.first, v.second})) kept.emplace_back(v.first, v.second);
            ofMaterial[base][i] = material(base, files[base], kept);
        }
        ModelLook look;
        for (const auto& [base, meshes] : ofMaterial) {
            const uint32_t first = meshes.begin()->second;
            const bool agree = std::all_of(meshes.begin(), meshes.end(), [&](const auto& x) { return x.second == first; });
            const uint32_t to = agree ? first : material(base, files[base], {});
            if (to != base) look.materials[base] = to;
            for (const auto& [i, mat] : meshes)
                if (mat != to) look.meshes.emplace_back(mesh_node_name(m, i, stem), mat);
        }
        if (look.empty()) continue;
        const auto at = std::find(out.looks.begin(), out.looks.end(), look);
        out.ofSet[set] = static_cast<uint32_t>(at - out.looks.begin());
        if (at == out.looks.end()) out.looks.push_back(std::move(look));
    }
    return out;
}

nlohmann::json model_looks_json(const ModelLooks& l) {
    nlohmann::json out = nlohmann::json::array();
    for (const ModelLook& look : l.looks) {
        nlohmann::json mats = nlohmann::json::array(), meshes = nlohmann::json::array();
        for (const auto& [from, to] : look.materials) mats.push_back({from, to});
        for (const auto& [node, to] : look.meshes) meshes.push_back({{"node", node}, {"material", to}});
        out.push_back({{"materials", std::move(mats)}, {"meshes", std::move(meshes)}});
    }
    return out;
}

} // namespace castlemist::exportgltf
