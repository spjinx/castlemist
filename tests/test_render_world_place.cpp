/// @file
/// @brief The Map window's light, haze and sky above water by place: the zones' weights, what they mix, the second
///        weather over them, and the whole picture, ground and sky, on the way into a zone. Made-up maps.

#include "test_framework.h"
#include "render_view_device.h"

#include "castlemist/exportgltf/sky_export.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/render/world_sky_live.h"
#include "castlemist/render/world_view.h"
#include "castlemist/world/world_scene.h"

#include "world_night.h"
#include "world_place.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <memory>
#include <string>
#include <vector>

using namespace castlemist::render;

namespace {

namespace sky = castlemist::exportgltf::sky;
using Extractor = castlemist::model::Extractor;
using Rig = Extractor::MapEnvLight;
using Zone = Extractor::MapEnvZone;

/// A sun of one colour and strength that shines from @p azimuth (radians) at 45 degrees, and a fill light.
Rig rig(float r, float g, float b, float strength, float azimuth, float fill) {
    Rig out;
    out.present = true;
    Rig::Light sun, side;
    const float c[3] = {r, g, b}, d[3] = {0.7071f * std::cos(azimuth), 0.7071f * std::sin(azimuth), 0.7071f};
    for (int k = 0; k < 3; ++k) {
        sun.color[k] = out.sunColor[k] = c[k];
        sun.direction[k] = out.sunDir[k] = d[k];
        side.color[k] = out.fillColor[k] = 0.3f + 0.2f * static_cast<float>(k);
    }
    side.direction[2] = -1;
    sun.intensity = out.sunIntensity = strength;
    side.intensity = out.fillIntensity = fill;
    out.lights = {sun, side};
    out.lightCount = 2;
    return out;
}
Extractor::MapHaze haze(float r, float g, float b, float reach) {
    Extractor::MapHaze h;
    const float c[4] = {r, g, b, 1};
    std::copy_n(c, 4, h.farColor);
    std::copy_n(c, 4, h.nearColor);
    std::copy_n(c, 4, h.heightColor);
    h.nearColor[3] = 0;
    h.distRange[0] = 500;
    h.distRange[1] = reach;
    return h;
}
Zone ball(float x, float inner, float outer) {
    Zone z;
    z.shapes.emplace_back();
    Zone::ShapeInfo s;
    s.center[0] = x;
    s.fadeInner = inner;
    s.fadeOuter = outer;
    z.shapeInfo = {s};
    return z;
}
// The fill lights stay where the view's calibration (detail/light_calib.h) is a straight line: a map lit like the zone
// has the zone's own calibration, the zone has its map's.
void light_like_a_cave(std::vector<Rig>& lights, std::vector<Extractor::MapHaze>& hazes) {
    lights = {rig(0.9f, 0.4f, 0.2f, 0.5f, 1.2f, 0.32f), rig(0.3f, 0.9f, 0.5f, 0.8f, 1.2f, 0.4f), Rig{}};
    hazes = {haze(0.8f, 0.3f, 0.1f, 6000), haze(0.0f, 0.25f, 0.2f, 5000), haze(0, 0, 1, 1000)};
}
void light_like_a_field(std::vector<Rig>& lights, std::vector<Extractor::MapHaze>& hazes) {
    lights = {rig(1, 0.9f, 0.7f, 1.2f, 0.4f, 0.45f), rig(0.4f, 0.5f, 1, 0.9f, 0.4f, 0.35f), Rig{}};
    hazes = {haze(0.4f, 0.6f, 0.9f, 9000), haze(0.1f, 0.1f, 0.3f, 7000), haze(0, 0, 1, 1000)};
}

struct At {
    Rig light;
    Extractor::MapHaze haze;
};
At at(const Extractor::MapSky& s, float x, float day) {
    const float p[3] = {x, 0, 0};
    const auto parts = env_parts(s, p);
    At a;
    a.light = place_light(s, parts, day);
    CHECK(place_haze(s, parts, day, a.haze));
    return a;
}

} // namespace

CM_TEST(world_place, zones_mix_their_light_and_haze_by_weight) {
    Extractor::MapSky s;
    s.lighting = {rig(1, 0, 0, 1, 0.2f, 1), rig(1, 0, 0, 0.5f, 0.2f, 1)};
    s.haze = {haze(0, 1, 0, 1000), haze(0, 0.5f, 0, 1000)};
    s.zones = {ball(0, 0, 100), ball(1000, 100, 100), ball(1000, 0, 200)};
    s.zones[0].lighting = {rig(0, 0, 1, 3, 1.0f, 2), rig(0, 0, 1, 1, 1.0f, 2)};
    s.zones[0].haze = {haze(1, 0, 0, 3000), haze(1, 0, 0, 3000)};
    s.zones[1].lighting = {rig(0, 1, 0, 2, 0.2f, 1)};
    s.zones[1].haze = {haze(0, 0, 1, 1000)};

    // Outside every zone: the map's own, at each hour.
    CHECK_NEAR(at(s, 500, 1).light.sunIntensity, 1.0f, 1e-6f);
    CHECK_NEAR(at(s, 500, 0).light.sunIntensity, 0.5f, 1e-6f);
    CHECK_NEAR(at(s, 500, 0.5f).light.sunIntensity, 0.75f, 1e-6f);
    CHECK_NEAR(at(s, 500, 1).haze.farColor[1], 1.0f, 1e-6f);
    // In one zone: the zone's.
    CHECK_NEAR(at(s, 0, 1).light.sunIntensity, 3.0f, 1e-6f);
    CHECK_NEAR(at(s, 0, 0).light.sunIntensity, 1.0f, 1e-6f);
    CHECK_NEAR(at(s, 0, 1).haze.farColor[0], 1.0f, 1e-6f);
    // On its edge the map keeps a quarter: colour, strength and the angles of the direction each on their own.
    const At edge = at(s, 50, 1);
    CHECK_NEAR(edge.light.sunIntensity, 0.75f * 3 + 0.25f, 1e-5f);
    CHECK_NEAR(edge.light.sunColor[2], 0.75f, 1e-5f);
    CHECK_NEAR(std::atan2(edge.light.sunDir[1], edge.light.sunDir[0]), 0.75f * 1.0f + 0.25f * 0.2f, 1e-4f);
    CHECK_NEAR(edge.light.fillIntensity, 1.75f, 1e-5f);
    CHECK_NEAR(edge.haze.distRange[1], 2500.0f, 1e-2f);
    CHECK_NEAR(at(s, 50, 0.5f).light.sunIntensity, 0.75f * 2 + 0.25f * 0.75f, 1e-5f);
    // Two over each other share; the second has no light and no haze of its own, so its half is the map's.
    const At both = at(s, 1000, 1);
    CHECK_NEAR(both.light.sunIntensity, 1.5f, 1e-5f);
    CHECK_NEAR(both.light.sunColor[1], 0.5f, 1e-5f);
    CHECK_NEAR(both.haze.farColor[2], 0.5f, 1e-5f);
    CHECK_NEAR(both.haze.farColor[1], 0.5f, 1e-5f);
    // Flag bit 0: only that zone counts.
    s.zones[1].flags = 1;
    CHECK_NEAR(at(s, 1000, 1).light.sunIntensity, 2.0f, 1e-5f);
    CHECK_NEAR(at(s, 1000, 1).haze.farColor[2], 1.0f, 1e-5f);
    s.zones[1].flags = 0;
    s.zones[2].flags = 1;
    CHECK_NEAR(at(s, 1000, 1).light.sunIntensity, 1.0f, 1e-5f);
    // A map with nothing at all.
    s = {};
    const float p[3] = {0, 0, 0};
    Extractor::MapHaze h;
    CHECK(!place_haze(s, env_parts(s, p), 1, h));
    CHECK(!place_light(s, env_parts(s, p), 1).present);
}

namespace {

SkyPlace sky_at(const Extractor::MapSky& s, float x, float day, std::array<bool, 4> have = {true, true, true, true}) {
    const float p[3] = {x, 0, 0};
    return place_sky(s, env_parts(s, p), day, have);
}
float share_of(const std::vector<SkyPlace::Block>& blocks, const Zone* z) {
    float w = 0;
    for (const auto& b : blocks)
        if (b.zone == z) w += b.w;
    return w;
}

} // namespace

CM_TEST(world_place, the_sky_is_mixed_by_the_same_weights) {
    Extractor::MapSky s;
    s.params.dayBrightness = 1;
    s.params.nightStarDensity = 2;
    s.zones = {ball(0, 0, 100), ball(1000, 100, 100)};
    Zone& z = s.zones[0];
    z.hasSky = z.hasCards = true;   // sky numbers of its own, an empty list of cards, the map's clouds
    z.params.dayBrightness = 3;
    z.params.flags = 1;
    s.zones[1].hasClouds = true;
    s.zones[1].clouds.resize(2);

    SkyPlace a = sky_at(s, 500, 1);   // the map's own
    CHECK_NEAR(a.params.dayBrightness, 1, 1e-6f);
    CHECK_NEAR(a.sets[0], 1, 1e-6f);
    CHECK_NEAR(share_of(a.cards, nullptr), 1, 1e-6f);
    CHECK_NEAR(share_of(a.clouds, nullptr), 1, 1e-6f);
    a = sky_at(s, 50, 1);             // three quarters in the zone
    CHECK_NEAR(a.params.dayBrightness, 0.75f * 3 + 0.25f, 1e-5f);
    CHECK_NEAR(a.params.nightStarDensity, 0.5f, 1e-5f);
    CHECK_NEAR(a.sets[0], 0.25f, 1e-5f);
    CHECK_NEAR(a.sets[2], 0.75f, 1e-5f);
    CHECK_NEAR(share_of(a.cards, nullptr), 0.25f, 1e-5f);
    CHECK_NEAR(share_of(a.cards, &z), 0.75f, 1e-5f);
    CHECK_NEAR(share_of(a.clouds, nullptr), 1, 1e-5f);
    a = sky_at(s, 50, 0.5f);          // at dusk all four pictures
    CHECK_NEAR(a.sets[0], 0.125f, 1e-5f);
    CHECK_NEAR(a.sets[1], 0.125f, 1e-5f);
    CHECK_NEAR(a.sets[2], 0.375f, 1e-5f);
    CHECK_NEAR(a.sets[3], 0.375f, 1e-5f);
    a = sky_at(s, 1000, 0);
    CHECK_NEAR(a.sets[1], 1, 1e-6f);
    CHECK_NEAR(share_of(a.clouds, &s.zones[1]), 1, 1e-6f);
    CHECK_NEAR(share_of(a.clouds, nullptr), 0, 1e-6f);
    // A picture that is missing: the other set's.
    a = sky_at(s, 50, 1, {true, true, false, true});
    CHECK_NEAR(a.sets[0], 1, 1e-5f);
    a = sky_at(s, 500, 1, {false, false, true, true});
    CHECK_NEAR(a.sets[2], 1, 1e-5f);
    // Broken numbers do not spread.
    z.params.dayHazeBottom = std::numeric_limits<float>::quiet_NaN();
    z.params.dayHazeDensity = std::numeric_limits<float>::infinity();
    a = sky_at(s, 0, 1);
    CHECK_EQ(a.params.dayHazeBottom, 0.0f);
    CHECK_EQ(a.params.dayHazeDensity, 0.0f);
}

// What the game can lay over a zone, part by part.
CM_TEST(world_place, the_second_weather_replaces_the_parts_it_has) {
    Extractor::MapSky s;
    light_like_a_field(s.lighting, s.haze);
    s.zones = {ball(0, 0, 100), Zone{}, Zone{}};
    Zone &z = s.zones[0], &storm = s.zones[1], &over = s.zones[2];
    CHECK_FALSE(has_second_weather(s));
    z.guid = 10;
    storm.guid = 11;
    over.guid = 12;
    storm.type = over.type = 3;
    light_like_a_cave(z.lighting, z.haze);
    z.hasSky = true;
    z.params.dayBrightness = 0.5f;
    z.effect.resize(1);
    z.particleFields.resize(1);
    CHECK_FALSE(has_second_weather(s));
    z.bindTarget = 11;
    CHECK_FALSE(has_second_weather(s));   // it has nothing to show
    storm.haze = {haze(1, 0, 0, 700)};
    storm.hasClouds = true;               // none at all: the map's go
    storm.particleFields.resize(3);
    CHECK(has_second_weather(s));

    Extractor::MapSky on = with_second_weather(s);
    CHECK_EQ(on.zones.size(), size_t(3));
    CHECK_NEAR(on.zones[0].haze[0].farColor[0], 1, 1e-6f);
    CHECK(on.zones[0].hasClouds);
    CHECK_EQ(on.zones[0].particleFields.size(), size_t(3));
    CHECK_NEAR(on.zones[0].params.dayBrightness, 0.5f, 1e-6f);   // these stay
    CHECK_EQ(on.zones[0].effect.size(), size_t(1));
    CHECK_NEAR(on.zones[0].lighting[0].sunIntensity, z.lighting[0].sunIntensity, 1e-6f);
    CHECK_EQ(on.zones[0].shapeInfo.size(), size_t(1));
    CHECK_EQ(on.zones[0].bindTarget, uint64_t(0));
    CHECK_FALSE(has_second_weather(on));
    // The second block's own second one lies over it; a ring ends.
    storm.bindTarget = 12;
    over.bindTarget = 10;
    over.hasSky = true;
    over.params.dayBrightness = 4;
    on = with_second_weather(s);
    CHECK_NEAR(on.zones[0].haze[0].farColor[0], 1, 1e-6f);
    CHECK_NEAR(on.zones[0].params.dayBrightness, 4, 1e-6f);
    // Itself, or a block the map has not.
    for (const uint64_t target : {uint64_t(10), uint64_t(99)}) {
        z.bindTarget = target;
        CHECK_FALSE(has_second_weather(s));
        CHECK_NEAR(with_second_weather(s).zones[0].params.dayBrightness, 0.5f, 1e-6f);
    }
    // A zone that waits for the game itself does not count.
    z.bindTarget = 11;
    z.type = 3;
    CHECK_FALSE(has_second_weather(s));
}

namespace {

constexpr int W = 240, H = 160;

HWND window() {
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "cm_test_world_place";
    RegisterClassA(&wc);
    return CreateWindowExA(0, wc.lpszClassName, "world_place test", WS_POPUP, 0, 0, W, H, nullptr, nullptr, wc.hInstance, nullptr);
}

sky::Image flat(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    sky::Image i;
    i.width = i.height = 8;
    for (int k = 0; k < 64; ++k) i.rgba.insert(i.rgba.end(), {r, g, b, a});
    return i;
}

/// A sky with haze, the sun's glow and a cloud layer that moves.
sky::SkyInputs sky_inputs(const Extractor::MapSky& s) {
    sky::SkyInputs in;
    in.sky = s;
    in.hasCameraZ = true;
    in.textures[1] = flat(70, 90, 130, 255);
    in.textures[2] = flat(200, 190, 180, 120);
    in.textures[3] = flat(180, 40, 60, 255);
    return in;
}
Extractor::MapSky plain_sky() {
    Extractor::MapSky s;
    s.present = true;
    Extractor::MapSkyMode m;
    m.ne = m.sw = m.top = 1;
    s.modes = {m, m};
    s.params.dayBrightness = 1;
    s.params.nightBrightness = 0.6f;
    s.params.dayHazeFalloff = s.params.nightHazeFalloff = 0.5f;
    s.params.dayHazeBottom = s.params.nightHazeBottom = 0.05f;
    s.params.dayHazeDensity = s.params.nightHazeDensity = 1;
    s.params.dayLightIntensity = 0.7f;
    s.params.nightLightIntensity = 0.5f;
    Extractor::MapSkyCloudLayer l;
    l.texture = 2;
    l.altitude = 3000;
    l.extent = l.scale = 1;
    Extractor::MapSkyCloudAttr a;
    a.brightness = 1;
    a.density = 0.6f;
    a.haze = a.lightIntensity = 0.5f;
    a.velocity[0] = 10;
    a.fadeWidth = 100;
    l.attributes = {a, a, a};
    s.clouds = {l};
    return s;
}

/// A white cube @p half to each side.
std::shared_ptr<const ModelPreview> cube(float half) {
    auto mp = std::make_shared<ModelPreview>();
    ModelMeshCPU m;
    for (int f = 0; f < 6; ++f) {
        const int axis = f / 2, a = (axis + 1) % 3, b = (axis + 2) % 3;
        const float side = f % 2 ? 1.0f : -1.0f;
        const uint32_t base = static_cast<uint32_t>(m.vertices.size());
        for (int c = 0; c < 4; ++c) {
            float pos[3] = {0, 0, 0}, n[3] = {0, 0, 0};
            pos[axis] = side * half;
            n[axis] = side;
            pos[a] = (c & 1) ? half : -half;
            pos[b] = (c & 2) ? half : -half;
            GVertex v{};
            v.px = pos[0]; v.py = pos[1]; v.pz = pos[2];
            v.nx = n[0]; v.ny = n[1]; v.nz = n[2];
            m.vertices.push_back(v);
        }
        m.indices.insert(m.indices.end(), {base, base + 1, base + 2, base + 1, base + 3, base + 2});
    }
    m.vertexCount = static_cast<uint32_t>(m.vertices.size());
    mp->meshes.push_back(std::move(m));
    mp->textures.resize(1);
    mp->textures[0].fileId = 701;
    mp->materials.resize(1);
    mp->materials[0].diffuseTex = 0;
    mp->radius = half * std::sqrt(3.0f);
    return mp;
}

/// The world: a near cube to the left, and a wall so far away that it is nothing but haze.
void show(WorldView& v, const Extractor::MapSky& s, const WorldCamera& cam) {
    castlemist::world::WorldScene w;
    w.environment.sky = s;
    w.environment.light = s.lighting[0];
    w.models.push_back({9001});
    w.models.push_back({9002});
    for (uint32_t k = 0; k < 2; ++k) {
        castlemist::world::PropInstance p;
        p.model = k;
        p.world[0] = p.world[5] = p.world[10] = p.world[15] = 1;
        p.world[12] = k ? 10500.0f : 300.0f;
        p.world[13] = k ? -1500.0f : 100.0f;
        w.props.push_back(p);
    }
    v.set_world(w);
    v.add_models({{0u, cube(40)}, {1u, cube(600)}});
    auto t = std::make_shared<CappedTexture>();
    t->fileId = 701;
    t->width = t->height = 1;
    t->mips.emplace_back(4, uint8_t(255));
    v.add_textures({t});
    const sky::SkyInputs in = sky_inputs(s);
    std::vector<std::string> notes;
    const auto live = make_world_sky_live(in, notes);
    v.set_sky(bake_world_sky_live(in, 512, notes, live.get()), live);
    v.prepare_shader(cam, 0);
}

/// The picture, red, green and blue of every pixel from the top.
std::vector<int> shot(WorldView& v, const WorldCamera& cam) {
    v.render(cam);
    char tmp[MAX_PATH] = {};
    GetTempPathA(MAX_PATH, tmp);
    const std::string path = std::string(tmp) + "cm_world_place_" + std::to_string(GetCurrentProcessId()) + ".bmp";
    std::vector<int> out;
    if (!v.save_screenshot(path.c_str())) return out;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        std::vector<uint8_t> b(54 + static_cast<size_t>(W * 3 * H));
        const size_t n = std::fread(b.data(), 1, b.size(), f);
        std::fclose(f);
        if (n == b.size())
            for (int y = H - 1; y >= 0; --y)   // the file has the lowest row first
                for (int x = 0; x < W; ++x)
                    for (int k = 2; k >= 0; --k) out.push_back(b[54 + static_cast<size_t>((y * W + x) * 3 + k)]);
    }
    DeleteFileA(path.c_str());
    return out;
}
struct Off {
    double mean = 0;
    int worst = 0;
};
Off off(const std::vector<int>& a, const std::vector<int>& b) {
    Off o;
    if (a.empty() || a.size() != b.size()) return {1e9, 255};
    for (size_t i = 0; i < a.size(); ++i) {
        const int d = std::abs(a[i] - b[i]);
        o.worst = std::max(o.worst, d);
        o.mean += d;
    }
    o.mean /= static_cast<double>(a.size());
    return o;
}

} // namespace

// The whole picture in a zone is that of a map lit that way, and beside it that of the map without zones.
CM_TEST(world_place, the_picture_in_a_zone_is_that_of_a_map_lit_like_it) {
    HWND wnd = window();
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    Extractor::MapSky field = plain_sky(), cave = plain_sky(), both;
    light_like_a_field(field.lighting, field.haze);
    light_like_a_cave(cave.lighting, cave.haze);
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    WorldCamera cam;   // at the origin, looking east
    cam.farDist = 10000;
    for (const WorldShading look : {WorldShading::Materials, WorldShading::Shader, WorldShading::InGame})
        for (const WorldSkyTime hour : {WorldSkyTime::Day, WorldSkyTime::Dusk, WorldSkyTime::Night}) {
            v.set_shading(look);
            v.set_sky_time(hour);
            show(v, field, cam);
            const std::vector<int> outside = shot(v, cam);
            show(v, cave, cam);
            const std::vector<int> inside = shot(v, cam);
            const auto where = [&](float x) {
                both = field;
                both.zones = {ball(x, 1000, 2000)};
                both.zones[0].lighting = cave.lighting;
                both.zones[0].haze = cave.haze;
                show(v, both, cam);
                return shot(v, cam);
            };
            const std::vector<int> in = where(0), beside = where(-5000);
            const Off a = off(in, inside), b = off(beside, outside), apart = off(inside, outside);
            const int name = static_cast<int>(look) * 10 + static_cast<int>(hour);
            if (a.mean > 0.8 || a.worst > 4 || b.worst > 2)
                std::printf("  %d: in %.2f %d, beside %.2f %d, apart %.2f %d\n", name, a.mean, a.worst, b.mean, b.worst, apart.mean, apart.worst);
            CHECK(apart.mean > 15);
            CHECK(a.mean <= 0.8);
            CHECK(a.worst <= 4);
            // The light goes through its angles. At dusk the map without zones has the mean of its day and its night
            // picture; the one with zones is drawn from the numbers halfway, as the game does.
            CHECK(b.worst <= (hour == WorldSkyTime::Dusk ? 5 : 2));
            // The far wall and the sky beside it, at the height of the eye. A little of the wall is left, and the two
            // hazes of the test are over 100 apart.
            if (hour != WorldSkyTime::Dusk && !in.empty())
                for (int k = 0; k < 3; ++k) {
                    const size_t row = static_cast<size_t>((H / 2 - 3) * W);
                    CHECK_NEAR(in[(row + 200) * 3 + static_cast<size_t>(k)], in[(row + 140) * 3 + static_cast<size_t>(k)], 24);
                }
        }
}

// Flying in, the picture changes a little with each step and never jumps; standing still it does not change.
CM_TEST(world_place, no_jump_on_the_way_into_a_zone) {
    HWND wnd = window();
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    Extractor::MapSky s = plain_sky();
    light_like_a_field(s.lighting, s.haze);
    s.zones = {ball(0, 0, 200)};
    light_like_a_cave(s.zones[0].lighting, s.zones[0].haze);
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    WorldCamera cam;
    cam.farDist = 10000;
    v.set_shading(WorldShading::InGame);
    for (const WorldSkyTime hour : {WorldSkyTime::Day, WorldSkyTime::Dusk, WorldSkyTime::Night}) {
        v.set_sky_time(hour);
        cam.pos[1] = -210;
        show(v, s, cam);
        std::vector<int> last = shot(v, cam);
        const std::vector<int> first = last;
        double most = 0;
        for (float y = -205; y <= 0; y += 5) {
            cam.pos[1] = y;
            const std::vector<int> now = shot(v, cam);
            // The sky only: the cube moves in the picture.
            const auto top = [](const std::vector<int>& p) { return std::vector<int>(p.begin(), p.begin() + W * (H / 3) * 3); };
            if (now.empty() || last.empty()) return;
            most = std::max(most, off(top(now), top(last)).mean);
            last = now;
        }
        CHECK(off(last, first).mean > 15);
        CHECK(most < 8);
        CHECK_EQ(off(shot(v, cam), last).worst, 0);
    }
}

namespace {

/// A map with a second pair of pictures, that a zone with its own sky numbers shows, and a storm behind that zone.
Extractor::MapSky two_skies() {
    Extractor::MapSky s = plain_sky();
    light_like_a_field(s.lighting, s.haze);
    Extractor::MapSkyMode m;
    m.ne = m.sw = m.top = 3;
    s.modes.push_back(m);
    s.modes.push_back(m);
    s.zones = {ball(0, 0, 200), Zone{}};
    Zone &z = s.zones[0], &storm = s.zones[1];
    z.hasSky = true;
    z.params = s.params;
    z.params.flags = 1;
    z.params.dayBrightness = 0.8f;
    z.params.dayHazeBottom = 0.3f;
    z.guid = 1;
    z.bindTarget = storm.guid = 2;
    storm.type = 3;
    storm.haze = {haze(0.5f, 0.1f, 0.6f, 3000), haze(0.3f, 0, 0.3f, 3000)};
    storm.hasClouds = true;
    return s;
}

} // namespace

// The pictures of both sides of a border are baked before it is crossed, each once.
CM_TEST(world_place, every_picture_a_place_can_show_is_ready) {
    Extractor::MapSky s = two_skies();
    sky::SkyInputs in = sky_inputs(s);
    const auto bake = [&] {
        std::vector<std::string> notes;
        const auto live = make_world_sky_live(in, notes);
        return bake_world_sky_live(in, 128, notes, live.get());
    };
    auto p = bake();   // sets 0 and 1 are one picture, 2 and 3 another
    CHECK_EQ(p.size(), size_t(2));
    if (p.size() == 2) {
        CHECK_EQ(int(p[0].sets), 3);
        CHECK_EQ(int(p[1].sets), 12);
        CHECK_EQ(int(p[0].rgba[0]), 70);   // the picture alone: no haze, no glow, no cloud
        CHECK_EQ(int(p[1].rgba[0]), 180);
    }
    // Nobody shows the second pair: it is left out. The one that waits behind a zone is baked with the rest.
    in.sky.zones[0].params.flags = 0;
    CHECK_EQ(bake().size(), size_t(1));
    in.sky.zones[1].hasSky = true;
    in.sky.zones[1].params.flags = 1;
    CHECK_EQ(bake().size(), size_t(2));
    // Without zones: the finished pictures, as ever.
    in.sky.zones.clear();
    for (const auto& i : bake()) CHECK_EQ(int(i.sets), 0);
}

// Another picture, other sky numbers and a cloud layer that goes: still no jump, and the switch goes both ways.
CM_TEST(world_place, the_picture_fades_into_the_zones_and_the_second_weather_can_be_taken_off) {
    HWND wnd = window();
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    WorldCamera cam;
    cam.farDist = 10000;
    v.set_shading(WorldShading::InGame);
    const auto top = [](const std::vector<int>& p) { return p.empty() ? p : std::vector<int>(p.begin(), p.begin() + W * (H / 3) * 3); };
    const Extractor::MapSky s = two_skies();
    CHECK_FALSE(v.has_event_weather());
    for (const WorldSkyTime hour : {WorldSkyTime::Day, WorldSkyTime::Dusk, WorldSkyTime::Night}) {
        v.set_sky_time(hour);
        cam.pos[1] = -210;
        show(v, s, cam);
        std::vector<int> last = shot(v, cam);
        const std::vector<int> first = last;
        double most = 0;
        for (float y = -205; y <= 0; y += 5) {
            cam.pos[1] = y;
            const std::vector<int> now = shot(v, cam);
            if (now.empty()) return;
            most = std::max(most, off(top(now), top(last)).mean);
            last = now;
        }
        const double apart = off(top(last), top(first)).mean;
        if (apart <= 5 || most >= 3) std::printf("  hour %d: apart %.2f, a step %.2f\n", static_cast<int>(hour), apart, most);
        CHECK(apart > 5);   // the night's pictures are dim
        CHECK(most < 3);
        // Here, then with the storm, and back again to the pixel.
        CHECK(v.has_event_weather());
        CHECK_FALSE(v.event_weather());
        v.set_event_weather(true);
        const std::vector<int> storm = shot(v, cam);
        CHECK(off(storm, last).mean > 5);
        v.set_event_weather(false);
        CHECK_EQ(off(shot(v, cam), last).worst, 0);
    }
    CHECK(v.stats().skyMB > 0);
    // A map without second blocks: nothing to switch, and the switch changes nothing.
    Extractor::MapSky calm = s;
    calm.zones[0].bindTarget = 0;
    show(v, calm, cam);
    CHECK_FALSE(v.has_event_weather());
    const std::vector<int> before = shot(v, cam);
    v.set_event_weather(true);
    CHECK_EQ(off(shot(v, cam), before).worst, 0);
    // It stays on for the next map.
    show(v, s, cam);
    CHECK(v.event_weather());
    CHECK(off(shot(v, cam), before).mean > 5);
}
