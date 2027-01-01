/// @file
/// @brief The cinematic viewer's off-screen picture (castlemist/render/cine_view.h) on a
///        made-up model: it lands where the camera looks, fades, takes its pose, and bad
///        numbers draw nothing.

#include "test_framework.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/render/cine_view.h"
#include "world_actors.h"

#include <algorithm>
#include <cstdlib>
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

CM_TEST(cine_view, a_bone_past_255_moves_its_part_and_a_hidden_part_is_gone) {
    CineView v;
    if (!v.create()) SKIP_NO_DATA("no Direct3D 11 device");
    ModelPreview m = square();
    m.joints.resize(300);
    m.meshes[0].hasSkin = true;
    for (GVertex& g : m.meshes[0].vertices) g.bidx[0] = 299, g.bwt[0] = 1;
    CineActorDraw a;
    a.model = v.add_actor_model(m, *prepare_world_model_shared(m, true));
    a.world = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (int b = 0; b < 300; ++b)
        for (int k = 0; k < 16; ++k) a.palette.push_back(k % 5 == 0 ? 1.0f : 0.0f);
    CineFrame f;
    f.camera.pos[1] = -10;
    f.camera.fwd[0] = 0;
    f.camera.fwd[1] = 1;
    f.camera.farDist = 1000;
    std::vector<uint8_t> empty, still, moved, hidden;
    CHECK(v.render(f, 64, 48, empty));
    f.actors = {a};
    CHECK(v.render(f, 64, 48, still));
    CHECK(bright(still, 64, 32, 24) > bright(empty, 64, 32, 24) + 60);
    f.actors[0].palette[299 * 16 + 14] = -3;  // up
    CHECK(v.render(f, 64, 48, moved));
    CHECK_EQ(bright(moved, 64, 32, 24 + 4), bright(empty, 64, 32, 24 + 4));
    CHECK(bright(moved, 64, 32, 24 - 12) > bright(empty, 64, 32, 24 - 12) + 60);
    f.actors[0] = a;
    f.actors[0].hidden = {static_cast<int>(m.meshes[0].sourceIndex)};
    CHECK(v.render(f, 64, 48, hidden));
    CHECK(hidden == empty);
}

/// Red all over in Materials; plain in Geometry; and with no shader of the game's, Shader and In-game
/// show it as Materials does.
CM_TEST(cine_view, looks_go_on_and_off) {
    CineView v;
    if (!v.create()) SKIP_NO_DATA("no Direct3D 11 device");
    ModelPreview m = square();
    m.materials.resize(1);
    m.textures.resize(1);
    m.textures[0].fileId = 7;
    m.materials[0].diffuseTex = 0;
    auto red = std::make_shared<CappedTexture>();
    red->fileId = 7;
    red->width = red->height = 1;
    red->mips = {{230, 20, 20, 255}};
    v.add_textures({red});
    CineActorDraw a;
    a.model = v.add_actor_model(m, *prepare_world_model_shared(m, true));
    a.world = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    CineFrame f;
    f.actors = {a};
    f.camera.pos[1] = -10;
    f.camera.fwd[0] = 0;
    f.camera.fwd[1] = 1;
    f.camera.farDist = 1000;
    const size_t mid = (24 * 64 + 32) * 4;
    std::vector<uint8_t> materials, geometry, early, shader, ingame, back;
    CHECK(v.render(f, 64, 48, materials));
    CHECK(materials[mid] > materials[mid + 1] + 40);
    v.set_look(WorldShading::Geometry);
    CHECK(v.render(f, 64, 48, geometry));
    CHECK(std::abs(int(geometry[mid]) - int(geometry[mid + 1])) < 25);
    CHECK(geometry[mid] > 40);
    // A see-through sheet is no shape: Geometry leaves it out.
    m.materials[0].blendWord = 0x3939000;
    CineFrame sheet = f;
    sheet.actors[0].model = v.add_actor_model(m, *prepare_world_model_shared(m, true));
    std::vector<uint8_t> none, empty;
    CHECK(v.render(sheet, 64, 48, none));
    sheet.actors.clear();
    CHECK(v.render(sheet, 64, 48, empty));
    CHECK(none == empty);
    m.materials[0].blendWord = 0;
    // Asked for before anything of the game is there: the picture stays what Materials shows.
    v.set_look(WorldShading::Shader);
    CHECK(v.render(f, 64, 48, early));
    CHECK(early == materials);
    if (!v.open_game({}, nullptr, nullptr)) SKIP_NO_DATA("the game look needs a hardware feature this device lacks");
    v.game()->add_actor(a.model, cut_actor(m), nullptr);
    CHECK_EQ(v.game()->actor_state(a.model), -1);
    CHECK(v.render(f, 64, 48, shader));
    CHECK_EQ(shader.size(), materials.size());
    CHECK(shader[mid] > shader[mid + 1] + 30);
    v.set_look(WorldShading::InGame);
    CHECK(v.render(f, 64, 48, ingame));
    CHECK(ingame[mid] > ingame[mid + 1] + 30);
    CHECK(v.render(f, 96, 40, ingame));   // another size
    CHECK_EQ(ingame.size(), size_t{96 * 40 * 4});
    v.set_look(WorldShading::Materials);
    CHECK(v.render(f, 64, 48, back));
    CHECK(back == materials);
}

CM_TEST(cine_view, a_fade_lies_over_every_look_and_goes_again) {
    CineView v;
    if (!v.create()) SKIP_NO_DATA("no Direct3D 11 device");
    const ModelPreview m = square();
    const int id = v.add_actor_model(m, *prepare_world_model_shared(m, true));
    CHECK(v.open_game(castlemist::world::WorldScene{}) != nullptr);
    v.game()->add_actor(id, *cut_actor_shared(m), nullptr);
    CineFrame f;
    f.camera.pos[1] = -10;
    f.camera.fwd[0] = 0;
    f.camera.fwd[1] = 1;
    f.camera.farDist = 1000;
    CineActorDraw a;
    a.model = id;
    a.world = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    f.actors = {a};
    for (const auto look : {WorldShading::Geometry, WorldShading::Materials, WorldShading::Shader, WorldShading::InGame}) {
        v.set_look(look);
        std::vector<uint8_t> plain, half, white, after;
        f.curtain = {};
        CHECK(v.render(f, 64, 48, plain));
        f.curtain = {1, 0, 0, 0.5f};
        CHECK(v.render(f, 64, 48, half));
        const size_t at = (24 * 64 + 32) * 4;
        CHECK(std::abs(half[at] - (plain[at] + 255) / 2) <= 2);
        CHECK(std::abs(half[at + 1] - plain[at + 1] / 2) <= 2);
        f.curtain = {1, 1, 1, 1};
        CHECK(v.render(f, 64, 48, white));
        CHECK(std::all_of(white.begin(), white.end(), [](uint8_t x) { return x == 255; }));
        f.curtain = {};
        CHECK(v.render(f, 64, 48, after));
        CHECK(after == plain);
    }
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

/// A glow changes the actor and nothing round it, in each of its three ways; not in Geometry.
CM_TEST(cine_view, a_glow_lies_over_an_actor) {
    CineView v;
    if (!v.create()) SKIP_NO_DATA("no Direct3D 11 device");
    const ModelPreview m = square();
    CineActorDraw a;
    a.model = v.add_actor_model(m, *prepare_world_model_shared(m, true));
    a.world = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    CineFrame f;
    f.camera.pos[1] = -10;
    f.camera.fwd[0] = 0;
    f.camera.fwd[1] = 1;
    f.camera.farDist = 1000;
    f.actors = {a};
    const auto draw = [&](ActorGlow::Way way, std::array<float, 4> c) {
        f.actors[0].glow = {way, c};
        std::vector<uint8_t> out;
        CHECK(v.render(f, 64, 48, out));
        return out;
    };
    using enum ActorGlow::Way;
    const std::vector<uint8_t> plain = draw(None, {});
    const size_t at = (24 * 64 + 32) * 4;
    const std::vector<uint8_t> added = draw(Add, {0.2f, 0, 0, 1});
    CHECK_NEAR(float(added[at]), std::min(255.f, float(plain[at]) + 51), 2.f);
    CHECK_EQ(added[at + 1], plain[at + 1]);
    CHECK_EQ(bright(added, 64, 2, 2), bright(plain, 64, 2, 2));
    const std::vector<uint8_t> over = draw(Blend, {0, 0, 1, 0.5f});
    CHECK_NEAR(float(over[at]), float(plain[at]) / 2, 2.f);
    CHECK_NEAR(float(over[at + 2]), float(plain[at + 2]) / 2 + 127.5f, 2.f);
    const std::vector<uint8_t> twice = draw(Twice, {0.25f, 0.5f, 0.5f, 1});
    CHECK_NEAR(float(twice[at]), float(plain[at]) / 2, 2.f);
    CHECK_NEAR(float(twice[at + 1]), float(plain[at + 1]), 2.f);
    v.set_look(WorldShading::Geometry);
    CHECK(draw(None, {}) == draw(Add, {1, 0, 0, 1}));
}
