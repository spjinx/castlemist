/// @file
/// @brief The single model's blend shapes as the clip moves them, or a hand holds them
///        (castlemist/extract/clip_shapes.h has the rules).

#include <algorithm>

#include "detail/state.h"

namespace castlemist::render {

using namespace castlemist::extract;

void init_shapes(const ModelPreview& model) {
    g_shapes = ShapeView{};
    const auto has = [](const ModelMeshCPU& m) { return m.fileShapes && m.fileShapes->vertices.back() < m.vertices.size(); };
    if (std::none_of(model.meshes.begin(), model.meshes.end(), has)) return;
    size_t first = 0;
    for (const ModelMeshCPU& m : model.meshes) {
        g_shapes.model.add(has(m) ? m.fileShapes : nullptr);
        ShapeView::Mesh& mesh = g_shapes.meshes.emplace_back();
        mesh.first = first;
        if (has(m))
            for (const uint32_t v : m.fileShapes->vertices) mesh.rest.push_back(m.vertices[v]);
        first += m.vertices.size();
    }
}

void update_shapes() {
    if (!g_shapes.model.any() || !g_vb) return;
    ClipShapeWeights& w = g_shapes.weights;
    w.clear();
    if (g_mix.on()) {
        const std::vector<castlemist::granny::Anim>& clips = g_mix.clips();
        for (const castlemist::granny::MixLayer& l : g_mix.layers())
            if (l.clip >= 0 && static_cast<size_t>(l.clip) < clips.size()) w.add(clips[static_cast<size_t>(l.clip)], l.time, l.weight);
    } else if (g_clip_index >= 0 && g_clip_index < static_cast<int>(g_clips.size())) {
        w.add(g_clips[static_cast<size_t>(g_clip_index)], g_anim_time);
    }
    for (const size_t m : g_shapes.model.update(w)) {
        const ShapeView::Mesh& mesh = g_shapes.meshes[m];
        const FileShapes& file = *g_shapes.model.shapes(m);
        const std::vector<ShapeOffset>& add = g_shapes.model.offsets(m);
        for (size_t i = 0; i < add.size(); ++i) {
            GVertex& v = g_cloth_rest[mesh.first + file.vertices[i]];
            v = mesh.rest[i];
            shape_vertex(v, add[i], file.packedFrame);
        }
        const size_t from = mesh.first + file.vertices.front();
        upload_vertices(from, file.vertices.back() - file.vertices.front() + size_t{1});
    }
}

void shapes_given_vertices(size_t first, size_t count) {
    if (!g_shapes.model.any()) return;
    for (size_t m = 0; m < g_shapes.meshes.size(); ++m) {
        ShapeView::Mesh& mesh = g_shapes.meshes[m];
        const FileShapes* file = g_shapes.model.shapes(m);
        if (!file || first > mesh.first + file->vertices.front() || first + count <= mesh.first + file->vertices.back()) continue;
        for (size_t i = 0; i < file->vertices.size(); ++i) mesh.rest[i] = g_cloth_rest[mesh.first + file->vertices[i]];
        g_shapes.model.at_rest(m);
    }
}

std::vector<GVertex> vertices_without_shapes() {
    std::vector<GVertex> out = g_cloth_rest;
    for (size_t m = 0; m < g_shapes.meshes.size(); ++m)
        if (const FileShapes* file = g_shapes.model.shapes(m))
            for (size_t i = 0; i < file->vertices.size(); ++i) out[g_shapes.meshes[m].first + file->vertices[i]] = g_shapes.meshes[m].rest[i];
    return out;
}

// ---- public API (model_renderer.h) ----------------------------------------

bool has_clip_shapes() { return g_shapes.model.any(); }
void hold_shape(const std::string& name, float weight) {
    g_shapes.model.hold(name, weight);
    update_shapes();
}
void release_shapes() {
    g_shapes.model.release();
    update_shapes();
}
float shape_weight(const std::string& name) { return g_shapes.model.weight(name); }

} // namespace castlemist::render
