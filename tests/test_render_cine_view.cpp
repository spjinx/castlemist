/// @file
/// @brief The cinematic viewer's off-screen picture (castlemist/render/cine_view.h) on a
///        made-up model: it lands where the camera looks, fades, takes its pose, and bad
///        numbers draw nothing.

#include "test_framework.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/render/cine_view.h"

#include <limits>

using namespace castlemist::render;

namespace {

/// A square of 2 units across the Y axis, on one bone.
ModelPreview square() {
    ModelPreview m;
    ModelMeshCPU mesh;
    for (const auto& [x, z] : {std::pair{-1.f, -1.f}, {1.f, -1.f}, {-1.f, 1.f}, {1.f, 1.f}}) {
        GVertex v{};
        v.px = x;
        v.pz = z;
        v.ny = -1;
        mesh.vertices.push_back(v);
    }
    mesh.indices = {0, 1, 2, 1, 3, 2};
    m.meshes.push_back(mesh);
    m.radius = 1.5f;
    return m;
}

int bright(const std::vector<uint8_t>& p, int w, int x, int y) {
    const size_t at = (static_cast<size_t>(y) * w + x) * 4;
    return p[at] + p[at + 1] + p[at + 2];
}

} // namespace

CM_TEST(cine_view, draws_an_actor_where_the_camera_looks) {
    CineView v;
    if (!v.create()) SKIP_NO_DATA("no Direct3D 11 device");
    const ModelPreview m = square();
    const int id = v.add_actor_model(m, *prepare_world_model_shared(m, true));
    CHECK_EQ(id, 0);
    CineFrame f;
    f.camera.pos[1] = -10;
    f.camera.fwd[0] = 0;
    f.camera.fwd[1] = 1;
    f.camera.farDist = 1000;
    std::vector<uint8_t> empty, full, faded, off;
    CHECK(v.render(f, 64, 48, empty));
    CHECK_EQ(empty.size(), size_t{64 * 48 * 4});
    CineActorDraw a;
    a.model = id;
    a.world = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    f.actors = {a};
    CHECK(v.render(f, 64, 48, full));
    CHECK(bright(full, 64, 32, 24) > bright(empty, 64, 32, 24) + 60);
    CHECK_EQ(bright(full, 64, 2, 2), bright(empty, 64, 2, 2));
    f.actors[0].opacity = 0.5f;
    CHECK(v.render(f, 64, 48, faded));
    CHECK(bright(faded, 64, 32, 24) < bright(full, 64, 32, 24) - 20);
    CHECK(bright(faded, 64, 32, 24) > bright(empty, 64, 32, 24) + 20);
    // Up is -Z: an actor two units higher is in the upper half.
    f.actors[0].opacity = 1;
    f.actors[0].world[14] = -3;
    CHECK(v.render(f, 64, 48, off));
    CHECK(bright(off, 64, 32, 24 - 12) > bright(empty, 64, 32, 24 - 12) + 60);
    CHECK_EQ(bright(off, 64, 32, 24 + 12), bright(empty, 64, 32, 24 + 12));
}

CM_TEST(cine_view, relief_layers_are_not_solid) {
    CineView v;
    if (!v.create()) SKIP_NO_DATA("no Direct3D 11 device");
    CineFrame f;
    f.camera.pos[1] = -10;
    f.camera.fwd[0] = 0;
    f.camera.fwd[1] = 1;
    f.camera.farDist = 1000;
    std::vector<uint8_t> empty, solid, relief;
    CHECK(v.render(f, 64, 48, empty));
    const auto draw = [&](uint64_t word, std::vector<uint8_t>& out) {
        ModelPreview m = square();
        m.materials.resize(1);
        m.textures.resize(1);
        m.textures[0].fileId = 187896;  // a normal map, the only texture it has
        m.materials[0].diffuseTex = 0;
        m.materials[0].blendWord = word;
        CineActorDraw a;
        a.model = v.add_actor_model(m, *prepare_world_model_shared(m, true));
        a.world = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        f.actors = {a};
        CHECK(v.render(f, 64, 48, out));
    };
    draw(0, solid);
    draw(0x3939000, relief);
    CHECK(bright(solid, 64, 32, 24) > bright(empty, 64, 32, 24) + 60);
    CHECK(relief == empty);
}

CM_TEST(cine_view, bad_numbers_draw_nothing) {
    CineView v;
    if (!v.create()) SKIP_NO_DATA("no Direct3D 11 device");
    CineFrame f;
    f.floor = true;
    f.floor_cell = 0;
    std::vector<uint8_t> px;
    CHECK(v.render(f, 16, 16, px));
    CHECK_FALSE(v.render(f, 0, 16, px));
    CHECK_FALSE(v.render(f, 16, 1 << 20, px));
    CineActorDraw a;
    a.model = 7;
    f.actors.push_back(a);  // no such model
    CHECK(v.render(f, 16, 16, px));
    f.camera.pos[0] = std::numeric_limits<float>::quiet_NaN();
    CHECK_FALSE(v.render(f, 16, 16, px));
    // A palette is finite whatever is asked for.
    ModelPreview m;
    ModelJoint j;
    j.name = "root";
    m.joints.push_back(j);
    const std::vector<float> p = actor_palette(m, 99, 1e30, 0.5f, -7, -1.0);
    CHECK_EQ(p.size(), size_t{16});
    for (size_t i = 0; i < p.size(); ++i) CHECK_EQ(p[i], i % 5 == 0 ? 1.0f : 0.0f);
}
