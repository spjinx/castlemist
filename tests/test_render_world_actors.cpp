/// @file
/// @brief Cutting an actor into parts the game's shaders can pose (src/render/world_actors.h): at most
///        255 bones each, no triangle lost, one clip-hidden mesh never with another; and its light.

#include "test_framework.h"

#include "castlemist/extract/model_types.h"
#include "world_actors.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

using namespace castlemist::render;

namespace {

/// @p n triangles, each on a bone of its own from @p first on; vertex x = its bone.
ModelMeshCPU strip(uint32_t first, uint32_t n) {
    ModelMeshCPU mesh;
    mesh.hasSkin = true;
    for (uint32_t t = 0; t < n; ++t)
        for (int k = 0; k < 3; ++k) {
            GVertex v{};
            v.px = static_cast<float>(first + t);
            v.py = static_cast<float>(k);
            v.bidx[0] = first + t;
            v.bwt[0] = 1;
            v.bidx[1] = 9999;   // no weight: not a bone it needs
            mesh.indices.push_back(static_cast<uint32_t>(mesh.vertices.size()));
            mesh.vertices.push_back(v);
        }
    return mesh;
}

size_t triangles(const std::vector<ActorPart>& parts) {
    size_t n = 0;
    for (const ActorPart& p : parts)
        for (const ModelMeshCPU& m : p.model.meshes) n += m.indices.size() / 3;
    return n;
}

} // namespace

CM_TEST(world_actors, a_dragon_of_440_bones_is_cut_and_nothing_is_lost) {
    ModelPreview m;
    m.joints.resize(440);
    m.materials.resize(2);
    m.meshes = {strip(0, 440), strip(10, 20)};
    m.meshes[0].sourceIndex = 0;
    m.meshes[1].sourceIndex = 1;
    m.meshes[1].materialIndex = 1;
    const auto parts = cut_actor(m);
    CHECK(parts.size() >= 2);
    CHECK_EQ(triangles(parts), size_t{460});
    std::set<uint32_t> seen;
    for (const ActorPart& p : parts) {
        CHECK(p.bones.size() <= 255);
        CHECK_EQ(p.model.materials.size(), size_t{2});
        for (const ModelMeshCPU& mesh : p.model.meshes)
            for (uint32_t i : mesh.indices) {
                const GVertex& v = mesh.vertices.at(i);
                CHECK_EQ(p.bones.at(v.bidx[0]), static_cast<uint32_t>(v.px));  // still its own bone
                CHECK(v.bidx[1] < p.bones.size());
                seen.insert(p.bones[v.bidx[0]]);
            }
    }
    CHECK_EQ(seen.size(), size_t{440});
}

CM_TEST(world_actors, a_mesh_a_clip_hides_is_a_part_of_its_own) {
    ModelPreview m;
    m.joints.resize(8);
    m.meshes = {strip(0, 4), strip(2, 4), strip(4, 4)};
    for (size_t i = 0; i < 3; ++i) m.meshes[i].sourceIndex = static_cast<int>(i);
    m.meshes[1].visBone = 77;
    const auto parts = cut_actor(m);
    CHECK_EQ(parts.size(), size_t{2});
    if (parts.size() != 2) return;
    CHECK_EQ(parts[0].model.meshes.size(), size_t{2});
    CHECK_EQ(int(parts[1].mesh), 1);
    CHECK_EQ(parts[1].model.meshes.size(), size_t{1});
}

CM_TEST(world_actors, damaged_meshes_and_short_palettes_do_no_harm) {
    ModelPreview m;
    m.joints.resize(3);
    m.meshes = {strip(0, 5), strip(0, 0)};   // bones 3 and 4 do not exist
    m.meshes[0].indices.push_back(4000000);
    m.meshes[0].indices.push_back(1);
    m.meshes[0].indices.push_back(2);
    const auto parts = cut_actor(m);
    CHECK_EQ(triangles(parts), size_t{5});
    for (const ActorPart& p : parts)
        for (uint32_t b : p.bones) CHECK(b < 3);
    CHECK(cut_actor({}).empty());
    std::vector<float> palette(16, 2.0f);
    const auto part = part_palette(palette, {0, 5});
    CHECK_EQ(part.size(), size_t{32});
    CHECK_EQ(part[3], 2.0f);
    for (size_t k = 0; k < 16; ++k) CHECK_EQ(part[16 + k], k % 5 == 0 ? 1.0f : 0.0f);
}

CM_TEST(world_actors, haze_reads_the_picture_behind_it) {
    auto game = std::make_shared<ModelPreview>();
    game->gameMaterials.resize(3);
    game->gameMaterials[0].index = 5;
    GameSamplerCPU light, scene;
    light.slot = 14, light.engineRole = 34, light.global = 1;
    scene.slot = 14, scene.engineRole = 36, scene.global = 1;
    game->gameMaterials[0].samplers = {light};
    std::set<uint32_t> readers{9};
    CHECK(mark_scene_readers(game, readers) == game);   // no reader: not copied
    CHECK(readers.empty());
    game->gameMaterials[2].samplers = {light, scene};
    const auto out = mark_scene_readers(game, readers);
    CHECK(readers == std::set<uint32_t>{2});
    CHECK_EQ(int(out->gameMaterials[0].samplers[0].global), 1);
    CHECK_EQ(int(out->gameMaterials[2].samplers[0].global), 1);
    CHECK_EQ(int(out->gameMaterials[2].samplers[1].global), 6);
    CHECK_EQ(int(game->gameMaterials[2].samplers[1].global), 1);   // the caller's stays as it was
    readers = {1};
    CHECK(mark_scene_readers(nullptr, readers) == nullptr);
    CHECK(readers.empty());
}

CM_TEST(world_actors, a_scene_without_a_map_is_lit_from_the_viewer) {
    WorldCamera cam;
    cam.fwd[0] = 0, cam.fwd[1] = 1, cam.fwd[2] = 0;
    const auto l = viewer_light({1.0f, 0.5f, std::numeric_limits<float>::quiet_NaN()}, cam);
    CHECK(l.have);
    CHECK(l.sunDir[1] < -0.8f);   // towards the viewer
    CHECK_NEAR(l.sun[0], 2 * l.sun[1], 1e-5);
    CHECK_EQ(l.sun[2], 0.0f);
    for (const auto& [name, v] : l.vals)
        for (float x : v) CHECK(std::isfinite(x));
}
