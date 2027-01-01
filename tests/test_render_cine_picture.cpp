/// @file
/// @brief A cutscene with the picture steps of the Map window (CineFrame::picture): each one is there in In-game only, an
///        actor stands in the same light as the map, lamps of the map and of actors count, and a cut leaves nothing behind.

#include "test_framework.h"
#include "mirror_fixture.h"
#include "render_view_device.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/render/cine_view.h"
#include "castlemist/render/world_prep.h"
#include "castlemist/render/world_view.h"
#include "castlemist/world/world_scene.h"
#include "world_actors.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

using namespace castlemist::render;

namespace {

constexpr int W = 160, H = 120;
/// What the place looks like to the east, west, north, south, down and up.
constexpr std::array<std::array<uint8_t, 3>, 6> kSides = {{{250, 0, 0}, {0, 250, 0}, {0, 0, 250}, {250, 250, 0}, {0, 250, 250}, {250, 0, 250}}};
constexpr uint32_t kMedium = kStepCorners | kStepLift | kStepShine | kStepEdges | kStepLive | kStepTouch | kStepLamps;

std::vector<uint8_t> dxbc(const std::string& src, const char* entry, const char* target) {
    Microsoft::WRL::ComPtr<ID3DBlob> b, err;
    if (FAILED(D3DCompile(src.data(), src.size(), "test", nullptr, nullptr, entry, target, 0, 0, &b, &err))) return {};
    const auto* p = static_cast<const uint8_t*>(b->GetBufferPointer());
    return {p, p + b->GetBufferSize()};
}
/// A material that shows the light buffer, its shine in red, with a normal pass of its own. Its skinned shaders unpack
/// the normal from bytes, as the game's do.
std::shared_ptr<const ModelPreview> lit_material() {
    auto g = std::make_shared<ModelPreview>();
    GameMaterial m;
    m.index = 0;
    m.ok = true;
    m.vsDXBC = dxbc("cbuffer U : register(b0) { float4x4 WorldViewProjection; };\n"
                    "float4 VSMain(float3 p : POSITION) : SV_Position { return mul(float4(p, 1.0), WorldViewProjection); }\n",
                    "VSMain", "vs_5_0");
    m.vsUniforms = {{"WorldViewProjection", 4, 0, 0, 4}};
    GameMaterial own = m;
    own.vsDXBC = dxbc("cbuffer U : register(b0) { float4x4 WorldViewProjection; };\n"
                      "struct O { float3 n : TEXCOORD0; float4 p : SV_Position; };\n"
                      "O VSMain(float3 p : POSITION, float3 n : NORMAL) { O o; o.n = n; o.p = mul(float4(p, 1.0), WorldViewProjection); return o; }\n",
                      "VSMain", "vs_5_0");
    own.psDXBC = dxbc("float4 PSMain(float3 n : TEXCOORD0) : SV_Target { return float4(n * 0.5 + 0.5, 9 / 128.0); }\n", "PSMain", "ps_5_0");
    const std::string skin = "cbuffer U : register(b0) { float4x4 ViewProjection; float4 grbones[1020]; };\n"
                             "struct O { float3 n : TEXCOORD0; float4 p : SV_Position; };\n"
                             "float3 by(float4 v, uint b) { return float3(dot(grbones[b], v), dot(grbones[b + 1], v), dot(grbones[b + 2], v)); }\n"
                             "O VSMain(float3 p : POSITION, float3 n : NORMAL, uint4 b : BLENDINDICES, float4 w : BLENDWEIGHT) { O o;\n"
                             "  o.n = normalize(by(float4(n.zyx * 2 - 1, 0), b.x * 4)); o.p = mul(float4(by(float4(p, 1), b.x * 4) * w.x, 1), ViewProjection); return o; }\n";
    m.vsSkinDXBC = own.vsSkinDXBC = dxbc(skin, "VSMain", "vs_5_0");
    m.vsSkinUniforms = own.vsSkinUniforms = {{"ViewProjection", 4, 0, 0, 4}, {"grbones", 4, 0, 64, 1020}};
    m.normalPass = std::make_shared<GameMaterial>(own);
    m.psDXBC = dxbc("Texture2D t0 : register(t0);\n"
                    "float4 PSMain(float4 p : SV_Position) : SV_Target { float4 l = t0.Load(int3(p.xy, 0)); return float4(l.a, l.g, l.b, 1); }\n",
                    "PSMain", "ps_5_0");
    GameSamplerCPU s;
    s.global = 1;
    s.engineRole = 34;
    m.samplers = {s};
    g->gameMaterials.push_back(std::move(m));
    return g;
}
/// lit_material() with a picture that mirrors the place: what a look to the west sees in the surface.
std::shared_ptr<const ModelPreview> mirror_material() {
    auto g = std::make_shared<ModelPreview>(*lit_material());
    GameMaterial& m = g->gameMaterials[0];
    m.vsDXBC = m.normalPass->vsDXBC;
    m.psDXBC = dxbc("TextureCube t0 : register(t0);\n"
                    "SamplerState s0 : register(s0);\n"
                    "float4 PSMain(float3 n : TEXCOORD0) : SV_Target { return float4(t0.SampleLevel(s0, reflect(float3(-1, 0, 0), n), 0).rgb, 1); }\n",
                    "PSMain", "ps_5_0");
    m.normalPass = nullptr;
    m.samplers[0].global = 2;
    return g;
}
/// A wall of 200 units that looks to the east, where the sun and the camera are.
/// @p skinned: on one bone.
std::shared_ptr<const ModelPreview> wall(bool skinned = false) {
    auto mp = std::make_shared<ModelPreview>();
    ModelMeshCPU m;
    for (int c = 0; c < 4; ++c) {
        GVertex v{};
        v.py = c & 1 ? 100.0f : -100.0f;
        v.pz = c & 2 ? 100.0f : -100.0f;
        v.nx = 1;
        v.bwt[0] = skinned ? 1.0f : 0.0f;
        m.vertices.push_back(v);
    }
    m.indices = {0, 1, 2, 1, 3, 2, 0, 2, 1, 1, 2, 3};
    m.vertexCount = 4;
    if (skinned) m.hasSkin = true, m.fvf = 0x70087u;
    mp->meshes.push_back(std::move(m));
    mp->materials.resize(1);
    mp->radius = 142;
    return mp;
}
std::array<float, 16> at(float x, float y, float z, float scale) {
    return {scale, 0, 0, 0, 0, scale, 0, 0, 0, 0, scale, 0, x, y, z, 1};
}
castlemist::world::PropInstance prop(const std::array<float, 16>& m) {
    castlemist::world::PropInstance p;
    p.model = 0;
    std::copy(m.begin(), m.end(), p.world);
    return p;
}
/// A weak spot of the map that throws shadows, from the camera's side onto (x, y, z).
void add_lamp(castlemist::world::WorldScene& s, float x, float y, float z) {
    castlemist::model::Extractor::MapPointLight r;
    r.spot = true;
    r.position[0] = x + 200; r.position[1] = y + 120; r.position[2] = z;
    const float len = std::hypot(200.0f, 120.0f);
    r.direction[0] = -200 / len; r.direction[1] = -120 / len; r.direction[2] = 0;
    r.color[0] = r.color[1] = r.color[2] = 255;
    r.intensity = -0.7f;
    r.farDistance = 900;
    r.innerAngle = 0.63f;
    r.outerAngle = 0.7f;
    r.flags = 0x20;
    auto& lights = s.environment.lights;
    r.groupIndex = static_cast<int>(lights.groups.size());
    lights.groups.emplace_back();
    lights.lights.push_back(r);
    lights.lights.push_back(r);
}

/// A view of props and actors, all of them walls.
struct Stage {
    explicit Stage(const std::vector<std::array<float, 16>>& props, const std::vector<std::array<float, 3>>& lamps = {},
                   bool skinned = false, const std::shared_ptr<const ModelPreview>& look = lit_material()) {
        if (!v.create()) SKIP_NO_DEVICE("no Direct3D 11 device");
        castlemist::world::WorldScene s;
        s.models.push_back({9001});
        for (const auto& p : props) s.props.push_back(prop(p));
        for (const auto& l : lamps) add_lamp(s, l[0], l[1], l[2]);
        castlemist::model::Extractor::MapCubeMaps::Sample mirror;
        mirror.dayDefault = mirror.nightDefault = 11;
        s.environment.cubemaps.samples = {mirror};
        v.set_world(s);
        const std::shared_ptr<const ModelPreview> m = wall(), who = wall(skinned);
        if (skinned) actor.palette = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        actor.model = v.add_actor_model(*who, *prepare_world_model_shared(*who, true));
        WorldView* const game = v.open_game(s);
        if (!game) SKIP_NO_DEVICE("no game look on this device");
        game->set_mirror_files([](uint32_t) { return castlemist::test::mirror_file(kSides); });
        game->add_models({{0u, m}});
        game->set_shading(WorldShading::InGame);
        game->add_game_materials({{0u, lit_material()}});
        ActorPart part;
        part.model = *who;
        if (skinned) part.bones = {0};
        game->add_actor(actor.model, {part}, look);
        v.set_look(WorldShading::InGame);
        f.camera.fwd[0] = -1;
        f.camera.fwd[1] = f.camera.fwd[2] = 0;
        f.camera.farDist = 5000;
        f.picture = PictureLook::Medium;
        game->prepare_shader(f.camera, 0);
    }
    void put(const std::vector<std::array<float, 16>>& actors) {
        f.actors.clear();
        for (const auto& w : actors) {
            actor.world = w;
            f.actors.push_back(actor);
        }
    }
    std::vector<uint8_t> picture() {
        std::vector<uint8_t> px;
        CHECK(v.render(f, W, H, px));
        return px;
    }
    std::vector<uint8_t> picture(PictureLook look, uint32_t off = 0) {
        f.picture = look;
        f.steps_off = off;
        return picture();
    }
    uint32_t steps() const { return v.game()->stats().pictureSteps; }

    CineView v;
    CineActorDraw actor;
    CineFrame f;
};
int most(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    int d = a.size() == b.size() ? 0 : 256;
    for (size_t i = 0; i < std::min(a.size(), b.size()); ++i) d = std::max(d, std::abs(int(a[i]) - int(b[i])));
    return d;
}
/// How many pixels differ by more than @p by.
int differ(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int by) {
    int n = a.size() == b.size() ? 0 : W * H;
    for (size_t i = 0; i + 3 < std::min(a.size(), b.size()); i += 4) {
        int d = 0;
        for (size_t k = 0; k < 3; ++k) d = std::max(d, std::abs(int(a[i + k]) - int(b[i + k])));
        n += d > by;
    }
    return n;
}
int green(const std::vector<uint8_t>& px, int x, int y) { return px[static_cast<size_t>(y * W + x) * 4 + 1]; }

const std::array<float, 16> kWall = at(-300, 0, 0, 1), kPost = at(-200, 60, 0, 0.1f);

} // namespace

CM_TEST(cine_picture, each_step_is_there_in_game_only) {
    Stage s({kWall}, {{-300, 0, 0}});
    s.put({kPost, at(-292, -50, 0, 0.25f)});   // one before the wall, one close to it
    const std::vector<uint8_t> low = s.picture(PictureLook::Low);
    CHECK_EQ(s.v.stats().actors_game, 2);
    CHECK_EQ(s.steps(), 0u);
    CHECK_EQ(s.v.game()->stats().lightsShown, 0);
    CHECK_EQ(s.v.game()->stats().liveDraws + s.v.game()->stats().ownNormalDraws, 0);
    s.picture(PictureLook::Medium);
    CHECK_EQ(s.steps(), kMedium);
    s.picture(PictureLook::High);
    CHECK_EQ(s.steps(), kMedium | kStepEye);   // no sun card here
    s.picture(PictureLook::High, kStepEye);
    CHECK_EQ(s.steps(), kMedium);
    for (const uint32_t step : {kStepCorners, kStepLift, kStepShine, kStepEdges, kStepLive, kStepLamps}) {
        const std::vector<uint8_t> without = s.picture(PictureLook::Medium, kMedium), with = s.picture(PictureLook::Medium, ~step);
        CHECK_EQ(s.steps(), step);
        CHECK(with != without);
        CHECK(s.picture(PictureLook::Low) == low);
    }
    for (const WorldShading other : {WorldShading::Geometry, WorldShading::Materials, WorldShading::Shader}) {
        s.v.set_look(other);
        const std::vector<uint8_t> plain = s.picture(PictureLook::Low);
        CHECK(s.picture(PictureLook::High) == plain);
        CHECK(s.picture(PictureLook::Medium) == plain);
    }
}

// The same walls, once as the map's and once as actors: every pixel is the same, corners, shine, lamps and shadows too.
CM_TEST(cine_picture, an_actor_stands_in_the_light_of_the_map) {
    const std::vector<std::array<float, 3>> lamp = {{-300, 0, 0}};
    const std::array<float, 16> post = at(-200, 60, 0, 0.25f);   // the map gives very small things a plain shine
    Stage props({kWall, post}, lamp);
    Stage mixed({kWall}, lamp);
    mixed.put({post});
    Stage actors({at(-300, 9000, 0, 1)}, lamp);   // nothing of the map in view
    actors.put({kWall, post});
    for (const uint32_t off : {0u, uint32_t{kStepShine}, uint32_t{kStepCorners | kStepLift}}) {
        const std::vector<uint8_t> want = props.picture(PictureLook::Medium, off);
        CHECK(most(mixed.picture(PictureLook::Medium, off), want) <= 1);
        CHECK(most(actors.picture(PictureLook::Medium, off), want) <= 1);
    }
    CHECK_EQ(mixed.v.game()->stats().lampCasters, 2);
    // One that a bone moves turns its shiny side the same way.
    Stage moved({kWall}, lamp, true);
    moved.put({post});
    CHECK(most(moved.picture(PictureLook::Medium), props.picture(PictureLook::Medium)) <= 1);
    CHECK_EQ(moved.v.stats().actors_game, 1);
}

// A shiny thing that a bone turns mirrors the side it looks at then, as one that stands so by itself.
CM_TEST(cine_picture, a_turned_bone_mirrors_the_right_side) {
    const std::vector<std::array<float, 16>> away = {at(-300, 9000, 0, 1)};   // nothing of the map in view
    Stage still(away, {}, false, mirror_material()), moved(away, {}, true, mirror_material());
    for (Stage* s : {&still, &moved}) {
        s->v.set_look(WorldShading::Shader);
        s->v.game()->set_shading(WorldShading::Shader);
        s->put({kWall});
    }
    const auto middle = [](const std::vector<uint8_t>& px) {
        const size_t at = static_cast<size_t>(H / 2 * W + W / 2) * 4;
        return std::array<uint8_t, 3>{px[at], px[at + 1], px[at + 2]};
    };
    const std::array<uint8_t, 3> east = middle(still.picture());
    std::printf("    still: %d %d %d\n", east[0], east[1], east[2]);
    CHECK(east == kSides[0]);
    // The wall looks east; turned by an eighth it sends the look to the north or the south, up or down.
    struct Turn { size_t side; int axis; float by; };
    for (const Turn t : {Turn{0, 1, 0}, Turn{2, 1, 1}, Turn{3, 1, -1}, Turn{4, 2, 1}, Turn{5, 2, -1}}) {
        const float c = std::cos(t.by * 0.7853982f), n = std::sin(t.by * 0.7853982f);
        std::vector<float> bone = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        const size_t a = static_cast<size_t>(t.axis);
        bone[0] = bone[a * 5] = c, bone[a] = n, bone[a * 4] = -n;
        moved.actor.palette = bone;
        moved.put({kWall});
        const std::array<uint8_t, 3> got = middle(moved.picture());
        CHECK_EQ(moved.v.stats().actors_game, 1);
        std::printf("    side %zu: %d %d %d\n", t.side, got[0], got[1], got[2]);
        CHECK(got == kSides[t.side]);
    }
}

CM_TEST(cine_picture, lamps_and_their_shadows_reach_actors) {
    Stage s({kWall}, {{-300, 0, 0}});
    const std::vector<uint8_t> alone = s.picture();
    CHECK_EQ(s.v.game()->stats().lightsShown, 1);
    CHECK_EQ(s.v.game()->stats().lampShadows, 1);
    s.put({kPost});
    const std::vector<uint8_t> with = s.picture(PictureLook::Medium, kStepLive | kStepCorners);
    CHECK(green(with, W / 2, H / 2) < green(alone, W / 2, H / 2) - 15);   // the actor stands before the lamp
    // One that the scene brings along.
    Stage dark({kWall});
    dark.put({kPost});
    const std::vector<uint8_t> before = dark.picture();
    CineLamp l;
    l.pos = {-150, 60, 0};
    l.color = {0, 0.4f, 0};
    l.reach = 120;
    dark.f.lamps = {l};
    const std::vector<uint8_t> after = dark.picture();
    CHECK_EQ(dark.v.game()->stats().lightsShown, 1);
    int brighter = 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) brighter += green(after, x, y) > green(before, x, y) + 10;
    CHECK(brighter > 20);
    l.pos[0] = std::nanf("");
    dark.f.lamps = {l};
    CHECK(dark.picture() == before);
    dark.f.lamps = {};
    CHECK(dark.picture() == before);
}

CM_TEST(cine_picture, a_cut_leaves_nothing_behind) {
    const std::vector<std::array<float, 16>> walls = {kWall, at(-300, 3000, 0, 1)};
    const std::vector<std::array<float, 3>> lamps = {{-300, 0, 0}, {-300, 3000, 0}, {-300, 3080, 40}};
    const auto there = [](Stage& s, float y) {
        s.f.camera.pos[1] = y;
        s.put({at(-200, y + 60, 0, 0.1f)});
        s.f.jump = true;
        const std::vector<uint8_t> px = s.picture(PictureLook::High);
        s.f.jump = false;
        return px;
    };
    Stage fresh(walls, lamps);
    const std::vector<uint8_t> want = there(fresh, 3000);
    Stage s(walls, lamps);
    for (int k = 0; k < 3; ++k) {
        there(s, 0);
        s.f.time += 0.04;
        s.picture();
        CHECK(there(s, 3000) == want);
        s.picture(PictureLook::Low);   // nor does a change of the choice
        s.f.picture = PictureLook::High;
        CHECK(s.picture() == want);
        CHECK_FALSE(s.v.changing());
    }
}

// What lies flat over the picture, and what fades: neither gets darker or brighter through the steps.
CM_TEST(cine_picture, a_layer_and_a_fade_keep_their_look) {
    Stage s({at(-300, 9000, 0, 1)}, {{-300, 0, 0}});
    s.put({kWall});
    s.f.actors[0].casts = false;
    const std::vector<uint8_t> low = s.picture(PictureLook::Low);
    CHECK(s.picture(PictureLook::Medium, kStepEdges) == low);
    // A solid actor and the same one a moment after it began to fade.
    s.put({kWall});
    const std::vector<uint8_t> solid = s.picture(PictureLook::Medium);
    s.f.actors[0].opacity = 0.99f;
    CHECK(differ(s.picture(PictureLook::Medium), solid, 5) <= 8);   // but for the corners of its outline
}
