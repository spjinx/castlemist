/// @file
/// @brief The lights of a map (src/render/world_lights.h, world/map_light.h): strength, flicker, the mix by the hour,
///        reach and cones, which ones are chosen, and that the shader gives a surface what the C++ sum says.

#include "test_framework.h"

#include "castlemist/world/map_light.h"
#include "detail/mesh_bake.h"
#include "world_camera.h"
#include "world_lights.h"
#include "world_materials.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

using namespace castlemist::render;
using castlemist::world::light_curve;
using castlemist::world::light_curve_index;
using castlemist::world::light_mean_signed;
using castlemist::world::light_mean_strength;
using Microsoft::WRL::ComPtr;
using MapLights = castlemist::model::Extractor::MapLights;

namespace {

LightCurve curve(uint32_t type, float amplitude = 1, float period = 2) {
    LightCurve c;
    c.curveType = type;
    c.amplitude = amplitude;
    c.phase = period;
    return c;
}

/// A placed light's two records (B, G, R): red by day, blue by night.
void place(MapLights& m, float x, float dayIntensity, float nightIntensity) {
    castlemist::model::Extractor::MapPointLight l;
    l.position[0] = x;
    l.color[2] = 255;
    l.intensity = dayIntensity;
    l.nearDistance = 10;
    l.farDistance = 110;
    l.groupIndex = static_cast<int>(m.groups.size());
    m.groups.emplace_back();
    m.lights.push_back(l);
    l.color[2] = 0;
    l.color[0] = 255;
    l.intensity = nightIntensity;
    m.lights.push_back(l);
}

ShownLight lamp(float x, float strength = 1, float reach = 100) {
    ShownLight l;
    l.pos[0] = x;
    l.color[0] = l.color[1] = l.color[2] = strength;
    l.farDistance = reach;
    return l;
}

struct Device {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
};
Device warp() {
    Device d;
    D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &d.dev, nullptr, &d.ctx);
    if (!d.dev) SKIP_NO_DEVICE("no WARP device");
    return d;
}

constexpr int kW = 64, kH = 32;

/// The light buffer (rgba floats) over a wall that fills the picture, @p depth ahead of @p cam and facing it. @p set
/// changes the frame; @p gloss: the wall's, below 0 when the normals do not hold it.
std::vector<float> light_buffer(const Device& d, WorldLights& lights, const WorldCamera& cam, float depth,
                                const std::function<void(WorldLights::Frame&)>& set = {}, float gloss = -1) {
    const auto texture = [&](DXGI_FORMAT f, UINT bind, const void* px, UINT pitch) {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = kW; td.Height = kH; td.MipLevels = td.ArraySize = 1;
        td.Format = f; td.SampleDesc.Count = 1; td.BindFlags = bind;
        const D3D11_SUBRESOURCE_DATA sd{px, pitch, 0};
        ComPtr<ID3D11Texture2D> t;
        CHECK(SUCCEEDED(d.dev->CreateTexture2D(&td, px ? &sd : nullptr, &t)));
        return t;
    };
    const float n = world_camera_near(cam.farDist), z = cam.farDist / (cam.farDist - n) * (1 - n / depth);
    std::vector<float> normals, zs(kW * kH, z);
    for (int i = 0; i < kW * kH; ++i) {
        for (int k = 0; k < 3; ++k) normals.push_back(-cam.fwd[k] * 0.5f + 0.5f);
        normals.push_back(gloss);
    }
    const auto nt = texture(DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, normals.data(), kW * 16);
    const auto zt = texture(DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE, zs.data(), kW * 4);
    const auto target = texture(DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET, nullptr, 0);
    ComPtr<ID3D11ShaderResourceView> ns, zv;
    ComPtr<ID3D11RenderTargetView> rt;
    CHECK(SUCCEEDED(d.dev->CreateShaderResourceView(nt.Get(), nullptr, &ns)));
    CHECK(SUCCEEDED(d.dev->CreateShaderResourceView(zt.Get(), nullptr, &zv)));
    CHECK(SUCCEEDED(d.dev->CreateRenderTargetView(target.Get(), nullptr, &rt)));
    const float clear[4] = {0.25f, 0, 0, 0.5f};   // what the sun and the sky left there
    d.ctx->ClearRenderTargetView(rt.Get(), clear);
    const D3D11_VIEWPORT vp{0, 0, kW, kH, 0, 1};
    d.ctx->RSSetViewports(1, &vp);

    float planes[6][4];
    frustum_planes(world_camera_viewproj(cam, static_cast<float>(kW) / kH), planes);
    WorldLights::Frame f;
    f.dev = d.dev.Get(); f.ctx = d.ctx.Get(); f.cam = &cam; f.planes = planes; f.w = kW; f.h = kH;
    f.on = true;
    if (set) set(f);
    lights.begin(f);
    d.ctx->RSSetViewports(1, &vp);
    lights.add_to_light_buffer(d.ctx.Get(), rt.Get(), ns.Get(), zv.Get(), 1.0f, gloss >= 0);

    D3D11_TEXTURE2D_DESC td{};
    target->GetDesc(&td);
    td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> read;
    CHECK(SUCCEEDED(d.dev->CreateTexture2D(&td, nullptr, &read)));
    d.ctx->CopyResource(read.Get(), target.Get());
    D3D11_MAPPED_SUBRESOURCE ms;
    CHECK(SUCCEEDED(d.ctx->Map(read.Get(), 0, D3D11_MAP_READ, 0, &ms)));
    std::vector<float> out;
    for (int y = 0; y < kH; ++y) {
        const float* row = reinterpret_cast<const float*>(static_cast<const char*>(ms.pData) + static_cast<size_t>(y) * ms.RowPitch);
        out.insert(out.end(), row, row + kW * 4);
    }
    d.ctx->Unmap(read.Get(), 0);
    return out;
}

/// Where pixel (@p x, @p y) of light_buffer's wall is.
void wall_at(const WorldCamera& cam, float depth, int x, int y, float p[3]) {
    float o[3], way[3];
    world_camera_ray(cam, kW, kH, x, y, o, way);
    const float t = depth / (way[0] * cam.fwd[0] + way[1] * cam.fwd[1] + way[2] * cam.fwd[2]);
    for (int k = 0; k < 3; ++k) p[k] = o[k] + way[k] * t;
}

/// Frames of @p lights without a picture, @p seconds from the last one.
struct Clock {
    const Device& d;
    WorldLights& lights;
    WorldCamera cam;
    double now = 100;
    void frame(double seconds, const std::function<void(WorldLights::Frame&)>& set = {}) {
        now += seconds;
        float planes[6][4];
        frustum_planes(world_camera_viewproj(cam, 2.0f), planes);
        WorldLights::Frame f;
        f.dev = d.dev.Get(); f.ctx = d.ctx.Get(); f.cam = &cam; f.planes = planes; f.w = kW; f.h = kH;
        f.on = true; f.now = now;
        if (set) set(f);
        lights.begin(f);
    }
};

std::vector<uint32_t> ids(const LightList& l) {
    std::vector<uint32_t> out;
    for (const LightPick& p : l.on()) out.push_back(p.light);
    std::sort(out.begin(), out.end());
    return out;
}
float how_much(const LightList& l, uint32_t light) {
    for (const LightPick& p : l.on())
        if (p.light == light) return p.fade;
    return -1;
}

} // namespace

CM_TEST(world_lights, stored_strength_is_one_below_and_curves_are_a_bit) {
    CHECK_EQ(light_curve_index(0), 0);
    CHECK_EQ(light_curve_index(1), 0);
    CHECK_EQ(light_curve_index(0x40001), 0);
    CHECK_EQ(light_curve_index(32), 5);
    CHECK_EQ(light_curve_index(0x20000), 17);
    for (const int i : {1, 9, 10, 11}) {   // up from 0 to 1
        CHECK_NEAR(light_curve(i, 0), 0, 1e-3);
        CHECK_NEAR(light_curve(i, 1), 1, 1e-2);
    }
    for (const int i : {15, 16, 17}) {     // up and down
        CHECK_NEAR(light_curve(i, 0), 0, 1e-3);
        CHECK_NEAR(light_curve(i, 0.5f), 1, 1e-3);
        CHECK_NEAR(light_curve(i, 1), 0, 1e-3);
    }
    CHECK_EQ(light_curve(0, 0.3f), 1.0f);
    CHECK_EQ(light_curve(99, 0.3f), 1.0f);

    const LightCurve still = curve(1);
    CHECK_NEAR(light_mean_strength(-1, false, &still), 0, 1e-6);
    CHECK_NEAR(light_mean_strength(0, false, &still), 1, 1e-6);
    CHECK_NEAR(light_mean_strength(0.5f, true, nullptr), 1.5, 1e-6);
    const LightCurve half = curve(1, 0.5f), wave = curve(0x20000);
    CHECK_NEAR(light_mean_strength(1, false, &half), 1, 1e-6);
    CHECK_NEAR(light_mean_strength(1, true, &half), 2, 1e-6);        // steady: the curve is not used
    CHECK_NEAR(light_mean_strength(0, false, &wave), 0.5, 0.01);
    CHECK_EQ(light_mean_strength(NAN, false, &still), 0.0f);
    CHECK_EQ(light_mean_strength(-26592, false, &still), 0.0f);
    CHECK_EQ(light_mean_signed(-1.5f, false, &still), -0.5f);        // it takes light away
    CHECK_EQ(light_mean_signed(-26592, false, &still), -50.0f);
}

CM_TEST(world_lights, flicker_follows_its_curve) {
    LightState s;
    LightFlicker f;
    const LightCurve wave = curve(0x20000);   // up and down in 2 seconds
    CHECK_NEAR(light_strength(s, &wave, 0, 0.1f, f), 0, 1e-5);
    CHECK_NEAR(light_strength(s, &wave, 1, 0.1f, f), 1, 1e-5);
    CHECK_NEAR(light_strength(s, &wave, 2.5, 0.1f, f), 0.5, 1e-4);
    s.steady = true;
    CHECK_NEAR(light_strength(s, &wave, 0, 0.1f, f), 1, 1e-6);
    s.steady = false;
    // The wandering kind stays in 0..1, moves, and is not the same for two seeds.
    LightCurve w = curve(0x40001, 1, 1);
    w.gust = 5;
    LightFlicker a, b;
    b.seed = 12345;
    float lo = 9, hi = -9, apart = 0;
    for (int i = 0; i < 2000; ++i) {
        const float va = light_strength(s, &w, i * 0.016, 0.016f, a), vb = light_strength(s, &w, i * 0.016, 0.016f, b);
        lo = std::min(lo, va);
        hi = std::max(hi, va);
        apart = std::max(apart, std::fabs(va - vb));
    }
    CHECK(lo >= 0 && lo < 0.3f);
    CHECK(hi <= 1.0001f && hi > 0.7f);
    CHECK(apart > 0.2f);
    // Gusts keep to a small band and never run away.
    LightCurve g = curve(1);
    g.gust = 0.4f;
    g.gustFreq = 40;
    LightFlicker gf;
    for (int i = 0; i < 5000; ++i) {
        const float v = light_strength(s, &g, i * 0.016, 0.016f, gf);
        CHECK(v >= 0.95f && v <= 1.4f);
    }
}

CM_TEST(world_lights, light_falls_evenly_and_a_cone_has_an_edge) {
    ShownLight l = lamp(0, 2, 110);
    l.nearDistance = 10;
    const float n[3] = {-1, 0, 0};
    float rgb[3];
    const auto at = [&](float x, float y = 0) {
        const float p[3] = {x, y, 0};
        light_at(l, p, n, rgb);
        return rgb[1];
    };
    CHECK_NEAR(at(5), 2, 1e-4);
    CHECK_NEAR(at(60), 1, 1e-4);
    CHECK_NEAR(at(110), 0, 1e-4);
    const float away[3] = {1, 0, 0}, p[3] = {60, 0, 0};
    light_at(l, p, away, rgb);
    CHECK_EQ(rgb[0], 0.0f);
    l.spot = true;
    l.dir[0] = 1; l.dir[2] = 0;
    l.inner = 0.3f;
    l.outer = 0.6f;
    CHECK_NEAR(at(60), 1, 1e-4);
    CHECK_EQ(at(60, 60 * std::tan(0.7f)), 0.0f);
    CHECK(at(60, 60 * std::tan(0.45f)) > 0.05f);
}

CM_TEST(world_lights, picks_the_near_and_strong_and_fades_the_last) {
    WorldCamera cam;   // at 0, along +X
    float planes[6][4];
    frustum_planes(world_camera_viewproj(cam, 1.5f), planes);
    std::vector<ShownLight> l = {lamp(9000), lamp(500), lamp(-500), lamp(700, 0), lamp(3000)};
    auto p = pick_lights(l, cam.pos, planes, 10);
    CHECK_EQ(p.size(), size_t(3));   // not the one behind, nor the dark one
    CHECK_EQ(p[0].light, 1u);
    CHECK_EQ(p[1].light, 4u);
    CHECK_EQ(p[2].light, 0u);
    CHECK_EQ(p[2].fade, 1.0f);
    p = pick_lights(l, cam.pos, planes, 2);
    CHECK_EQ(p.size(), size_t(2));
    CHECK_EQ(p[0].fade, 1.0f);
    l[4] = l[0];                     // as good as the one left out: it is just leaving
    p = pick_lights(l, cam.pos, planes, 2);
    CHECK_NEAR(p[1].fade, 0, 1e-4);
}

CM_TEST(world_lights, the_shader_gives_what_the_sum_says) {
    const Device d = warp();
    MapLights m;
    place(m, 150, 0, 1);
    // Damaged records add nothing.
    place(m, NAN, 0, 0);
    place(m, 150, NAN, 0);
    m.lights.back().farDistance = -5;
    WorldLights lights;
    lights.set_placed(m);
    CHECK_EQ(lights.known(), 1);

    WorldCamera cam;
    cam.fwd[0] = 0.8f; cam.fwd[1] = 0.6f;
    cam.fovY = 1.0f;
    EffectLightCPU e;
    e.color[0] = 0; e.color[1] = 1; e.color[2] = 0;
    e.intensity = 0.5f;
    e.nearDistance = 0;
    e.farDistance = 200;
    Mat4 at = identity();
    at.m[12] = 100; at.m[13] = 120; at.m[14] = 10;
    lights.add(3, {e}, {at});
    lights.add(3, {e}, {at});   // the same model again: replaced
    CHECK_EQ(lights.known(), 2);

    const float depth = 190;
    ShownLight a = lamp(150, 1, 110), b = lamp(100, 0.5f, 200);
    a.nearDistance = 10; a.color[1] = a.color[2] = 0;
    b.pos[1] = 120; b.pos[2] = 10;
    const std::vector<float> px = light_buffer(d, lights, cam, depth);
    CHECK_EQ(lights.shown(), 2);
    CHECK_FALSE(lights.flickers());
    float red = 0, green = 0;
    for (int y = 0; y < kH; y += 5)
        for (int x = 0; x < kW; x += 7) {
            float p[3];
            wall_at(cam, depth, x, y, p);
            const float n[3] = {-cam.fwd[0], -cam.fwd[1], -cam.fwd[2]};
            float ra[3], rb[3];
            light_at(a, p, n, ra);
            light_at(b, p, n, rb);
            const float* got = &px[static_cast<size_t>(y * kW + x) * 4];
            CHECK_NEAR(got[0], 0.25 + ra[0], 2e-3);   // added to what was there
            CHECK_NEAR(got[1], rb[1], 2e-3);
            CHECK_NEAR(got[2], 0, 1e-6);
            CHECK_NEAR(got[3], 0.5, 1e-6);
            red = std::max(red, ra[0]);
            green = std::max(green, rb[1]);
        }
    CHECK(red > 0.05f);
    CHECK(green > 0.1f);

    // One that its prop's clip dims and brightens, 0 to 1 in two seconds: the picture goes on.
    auto run = std::make_shared<LightRun>();
    run->play = {{0}, false};
    run->durations = {2};
    run->in = {{.clip = 0, .told = true, .hasTrack = true}};
    run->in[0].curve.fmt = 1;
    run->in[0].curve.degree = 1;
    run->in[0].curve.dim = 1;
    run->in[0].curve.knots = {0, 2};
    run->in[0].curve.controls = {0, 1};
    const auto greenest = [&](double clock) {
        const std::vector<float> p = light_buffer(d, lights, cam, depth, [clock](WorldLights::Frame& f) { f.clock = clock; });
        float most = 0;
        for (size_t i = 1; i < p.size(); i += 4) most = std::max(most, p[i]);
        return most;
    };
    const float steady = greenest(0);
    lights.add(3, {{e, run}}, {at});
    CHECK_NEAR(greenest(4), 0, 1e-4);
    CHECK_NEAR(greenest(1), steady, 2e-3);   // half way: as strong as the steady one
    CHECK_NEAR(greenest(3.8), steady * 1.8f, 4e-3);
    CHECK(lights.flickers());
    lights.add(3, {e}, {at});

    // Night: the other state, blue. Off: nothing.
    const std::vector<float> night = light_buffer(d, lights, cam, depth, [](WorldLights::Frame& f) { f.day = 0; });
    float blue = 0;
    for (size_t i = 2; i < night.size(); i += 4) blue = std::max(blue, night[i]);
    CHECK(blue > 0.1f);
    for (size_t i = 0; i < night.size(); i += 4) CHECK_EQ(night[i], 0.25f);
    const std::vector<float> off = light_buffer(d, lights, cam, depth, [](WorldLights::Frame& f) { f.on = false; });
    CHECK_EQ(lights.shown(), 0);
    for (size_t i = 0; i < off.size(); i += 4) CHECK_EQ(off[i], 0.25f);

    // A new device and a new world: the lights come back.
    const Device again = warp();
    lights.reset();
    CHECK_EQ(lights.known(), 0);
    lights.set_placed(m);
    light_buffer(again, lights, cam, depth);
    CHECK_EQ(lights.shown(), 1);
}

CM_TEST(world_lights, the_hour_mixes_the_two_states) {
    LightState day, night;
    day.color[0] = 1; night.color[2] = 0.5f;
    day.intensity = -1; night.intensity = 1;
    day.nearDistance = 100; night.nearDistance = 200;
    day.farDistance = 1000; night.farDistance = 500;
    day.pos[1] = 10; night.pos[1] = 20;
    day.dir[0] = 1; day.dir[2] = 0;            // night: along +z
    day.inner = 0.2f; night.inner = 0.4f;
    day.outer = 0.5f; night.outer = 0.9f;
    day.picture = 7; night.picture = 9;
    const LightState dusk = mix_light(day, night, 0.5f), late = mix_light(day, night, 0.25f);
    CHECK_NEAR(dusk.color[0], 0.5, 1e-6);
    CHECK_NEAR(dusk.color[2], 0.25, 1e-6);
    CHECK_NEAR(dusk.intensity, 0, 1e-6);
    CHECK_NEAR(dusk.nearDistance, 150, 1e-4);
    CHECK_NEAR(dusk.farDistance, 750, 1e-4);
    CHECK_NEAR(dusk.pos[1], 15, 1e-5);
    CHECK_NEAR(dusk.dir[0], std::sqrt(0.5), 1e-6);
    CHECK_NEAR(dusk.dir[2], std::sqrt(0.5), 1e-6);
    CHECK_NEAR(dusk.inner, 0.3, 1e-6);
    CHECK_NEAR(dusk.outer, 0.7, 1e-6);
    CHECK_EQ(dusk.picture, 7u);                // the picture jumps half way
    CHECK_EQ(late.picture, 9u);
    CHECK_NEAR(late.farDistance, 625, 1e-4);
    CHECK_EQ(mix_light(day, night, 1).intensity, -1.0f);
    CHECK_EQ(mix_light(day, night, 0).farDistance, 500.0f);

    // In the picture: off by day, half as strong at dusk as at night.
    const Device d = warp();
    MapLights m;
    place(m, 150, -1, 1);
    WorldLights lights;
    lights.set_placed(m);
    const auto at = [&](float hour) {
        light_buffer(d, lights, WorldCamera{}, 100, [&](WorldLights::Frame& f) { f.day = hour; });
        return lights.shown() ? lights.lamp(0) : ShownLight{};
    };
    CHECK_EQ(at(1).farDistance, 0.0f);
    CHECK_NEAR(at(0.5f).color[0], 0.5, 1e-5);  // red by day, blue by night: half of each, at strength 1
    CHECK_NEAR(at(0.5f).color[2], 0.5, 1e-5);
    CHECK_NEAR(at(0).color[2], 2, 1e-5);
}

CM_TEST(world_lights, a_light_must_be_ten_percent_better_to_push_one_out) {
    LightList l(3, 0.25f);
    const std::vector<LightWish> four = {{0, 1}, {1, 2}, {2, 3}, {5, 2.9f}};
    l.step({{0, 1}, {1, 2}, {2, 3}}, 0.1f, true);
    CHECK(ids(l) == (std::vector<uint32_t>{0, 1, 2}));
    l.step(four, 0.1f, false);                                   // 3 is not above 1.1 x 2.9
    CHECK(ids(l) == (std::vector<uint32_t>{0, 1, 2}));
    CHECK_FALSE(l.moving());
    l.step(four, 0.1f, true);                                    // but a fresh choice takes the three best
    CHECK(ids(l) == (std::vector<uint32_t>{0, 1, 5}));
    CHECK_EQ(how_much(l, 5), 1.0f);

    // 10 % better: the old one goes in a quarter of a second, then the new one comes.
    l.step({{0, 1}, {1, 2}, {2, 3}, {5, 2.9f}}, 0, true);
    const std::vector<LightWish> better = {{0, 1}, {1, 2}, {5, 3}, {2, 2.7f}};
    l.step(better, 0.1f, false);
    CHECK(l.moving());
    CHECK(ids(l) == (std::vector<uint32_t>{0, 1, 5}));
    CHECK_NEAR(how_much(l, 5), 0.6, 1e-5);
    l.step(better, 0.1f, false);
    CHECK_NEAR(how_much(l, 5), 0.2, 1e-5);
    l.step(better, 0.1f, false);
    CHECK(ids(l) == (std::vector<uint32_t>{0, 1, 2}));
    CHECK_EQ(how_much(l, 2), 0.0f);
    l.step(better, 0.1f, false);
    CHECK_NEAR(how_much(l, 2), 0.4, 1e-5);
    CHECK_EQ(how_much(l, 0), 1.0f);
    l.step(better, 1, false);
    CHECK_EQ(how_much(l, 2), 1.0f);
    CHECK_FALSE(l.moving());

    // One that is gone is off at once, and one that was not there a moment ago is on at once.
    l.step({{0, 1}, {1, 2}, {9, 50}}, 0.01f, false);
    CHECK(ids(l) == (std::vector<uint32_t>{0, 1, 9}));
    CHECK_EQ(how_much(l, 9), 1.0f);
    l.step({}, 0.01f, false);
    CHECK(l.on().empty());
}

CM_TEST(world_lights, a_lamp_ranks_by_its_distance_in_its_own_reach) {
    const float eye[3] = {0, 0, 0};
    CHECK_NEAR(light_rank(lamp(300, 1, 100), eye), 9, 1e-5);
    CHECK_NEAR(light_rank(lamp(300, 9, 600), eye), 0.25, 1e-5);   // how strong it is does not count
    ShownLight s = lamp(300, 1, 200);
    s.spot = true;
    s.dir[0] = -1; s.dir[2] = 0;
    CHECK_NEAR(light_rank(s, eye), 4, 1e-5);                      // from the middle of its light: 200, over 100
}

CM_TEST(world_lights, sixty_three_placed_lamps_and_the_props_own_places) {
    const Device d = warp();
    MapLights m;
    for (int i = 0; i < 80; ++i) {
        place(m, 120.0f + 10 * static_cast<float>(i), 0, 0);
        m.lights[m.lights.size() - 2].flags = m.lights.back().flags = i == 3 ? 2u : 0u;
    }
    WorldLights lights;
    lights.set_placed(m);
    CHECK_EQ(lights.known(), 80);
    Clock c{d, lights, WorldCamera{}};
    c.frame(0);
    CHECK_EQ(lights.shown(), 63);
    EffectLightCPU e;
    e.farDistance = 100;
    std::vector<Mat4> at(40, identity());
    for (size_t i = 0; i < at.size(); ++i) at[i].m[12] = 100 + 10 * static_cast<float>(i);
    lights.add(0, {e}, at);
    c.frame(0.1);
    CHECK_EQ(lights.shown(), 63 + 27);
    c.frame(0.1, [](WorldLights::Frame& f) { f.props = false; });
    CHECK_EQ(lights.shown(), 63);
    // Without the lamps the volume lights hold there is one less to choose from.
    lights.set_placed([&] { MapLights few = m; few.lights.resize(20); return few; }());
    c.frame(0.1, [](WorldLights::Frame& f) { f.props = false; });
    CHECK_EQ(lights.shown(), 10);
    c.frame(0.1, [](WorldLights::Frame& f) { f.props = false; f.baked = false; });
    CHECK_EQ(lights.shown(), 9);
}

CM_TEST(world_lights, lamps_far_from_the_place_looked_at_come_and_go_in_a_second) {
    const Device d = warp();
    MapLights m;
    place(m, 16500, 0, 0);
    WorldLights lights;
    lights.set_placed(m);
    Clock c{d, lights, WorldCamera{}};
    c.frame(0);
    CHECK_EQ(lights.shown(), 0);             // 750 ahead: the square ends at 16,110
    c.cam.pos[0] = 600;
    c.frame(0.1);
    CHECK(lights.fading());
    const auto strength = [&] {              // on a wall right in front of the lamp, to its 100 of falloff
        WorldCamera there = c.cam;
        there.fovY = 0.01f;
        const std::vector<float> px = light_buffer(d, lights, there, 16560 - there.pos[0], [&](WorldLights::Frame& f) { f.now = c.now; });
        return px[static_cast<size_t>(kH / 2 * kW + kW / 2) * 4] - 0.25f;
    };
    c.frame(0.5);
    const float half = strength();
    c.frame(0.6);
    const float full = strength();
    CHECK_FALSE(lights.fading());
    CHECK(full > 0.1f);
    CHECK_NEAR(half / full, 0.6, 0.02);
    // Its group is switched off: a second again, or at once.
    lights.set_lit({0}, true);
    CHECK(lights.fading());
    c.frame(5);                              // the first frame after a rest starts it
    CHECK_EQ(lights.shown(), 1);
    c.frame(1.1);
    CHECK_EQ(lights.shown(), 0);
    CHECK_FALSE(lights.fading());
    lights.set_lit({1}, false);
    c.frame(0.01);
    CHECK_NEAR(strength(), full, 1e-4);
}

CM_TEST(world_lights, a_kept_picture_does_not_hang_on_what_was_before) {
    const Device d = warp();
    MapLights m;
    for (int i = 0; i < 100; ++i) place(m, 120.0f + 10 * static_cast<float>(i), 0, 0);
    LightCurve w = curve(0x40001, 1, 1);     // it wanders
    w.gust = 5;
    m.curves.push_back(w);
    for (auto& l : m.lights) l.curve = 0;
    const auto kept = [](WorldLights::Frame& f) { f.still = true; f.clock = 3; };
    WorldLights fresh, old;
    fresh.set_placed(m);
    old.set_placed(m);
    WorldCamera cam;
    cam.pos[0] = 700;
    const std::vector<float> want = light_buffer(d, fresh, cam, 200, kept);

    Clock c{d, old, WorldCamera{}};
    for (int i = 0; i < 40; ++i) c.frame(0.05, [&](WorldLights::Frame& f) { f.clock = c.now; });
    old.set_lit({0, 0, 1}, true);
    c.cam.pos[0] = 700;
    c.frame(0.01);
    old.set_lit({}, true);
    CHECK(old.fading());
    CHECK(light_buffer(d, old, cam, 200, kept) == want);
    CHECK(old.fading());                     // and the screen goes on where it was
    c.frame(0.01);
    CHECK(old.fading());
}

CM_TEST(world_lights, spots_against_numbers_worked_out_by_hand) {
    ShownLight l = lamp(0, 2, 200);          // from (0, 0, 0) along +x
    l.spot = true;
    l.nearDistance = 100;
    l.dir[0] = 1; l.dir[2] = 0;
    l.inner = std::acos(0.9f);
    l.outer = std::acos(0.8f);
    const float n[3] = {-1, 0, 0};
    float rgb[3], uv[2];
    // On the axis at 150: half of the falloff.
    const float mid[3] = {150, 0, 0};
    light_at(l, mid, n, rgb);
    CHECK_NEAR(rgb[0], 1, 1e-5);
    light_picture_at(l, mid, uv);
    CHECK_NEAR(uv[0], 0.5, 1e-6);
    CHECK_NEAR(uv[1], 0.5, 1e-6);
    // At an angle whose cosine is 0.85, 100 away: half of the cone's edge, and 0.85 for the slope.
    const float side = std::sqrt(1 - 0.85f * 0.85f), edge[3] = {85, 100 * side, 0};
    light_at(l, edge, n, rgb);
    CHECK_NEAR(rgb[0], 2 * 0.5 * 0.85, 1e-4);
    // right = (0, 1, 0) x (1, 0, 0) = (0, 0, -1), up = (1, 0, 0) x (0, 0, -1) = (0, 1, 0); tan(outer) = 0.75.
    light_picture_at(l, edge, uv);
    CHECK_NEAR(uv[0], 0.5, 1e-5);
    CHECK_NEAR(uv[1], 0.5 - 0.5 * side / 0.85 / 0.75, 1e-5);
    // Straight north the other rule: right = (0, 0, -1) x (0, 1, 0) = (1, 0, 0).
    l.dir[0] = 0; l.dir[1] = 1;
    const float north[3] = {30, 100, 0};
    light_picture_at(l, north, uv);
    CHECK_NEAR(uv[0], 0.5 + 0.5 * 0.3 / 0.75, 1e-5);
    CHECK_NEAR(uv[1], 0.5, 1e-5);
    // The shine of the first spot, seen from the lamp itself: 0.5 at its brightest, whatever its colour is.
    l.dir[0] = 1; l.dir[1] = 0;
    const float eye[3] = {0, 0, 0}, aside[3] = {0, 150, 0};
    CHECK_NEAR(light_shine_at(l, mid, n, eye, 0.5f), 0.5 * 0.5, 1e-5);
    // 45 degrees between the two ways: the half way is 22.5 off, to the power of 0.125 x 128.
    CHECK_NEAR(light_shine_at(l, mid, n, aside, 0.125f), 0.5 * 0.5 * std::pow(std::cos(0.3926991), 16), 1e-4);
    CHECK_EQ(light_shine_at(lamp(0, 2, 200), mid, n, eye, 0.5f), 0.0f);   // a lamp all around has none
}

CM_TEST(world_lights, the_shader_draws_spots_with_their_picture_and_shine) {
    const Device d = warp();
    MapLights m;
    place(m, 0, 0, 0);
    for (auto& r : m.lights) {
        r.position[1] = 40;
        r.spot = true;
        r.direction[0] = 2; r.direction[1] = -0.6f; r.direction[2] = 0.3f;
        r.innerAngle = 0.4f;
        r.outerAngle = 0.8f;
        r.farDistance = 400;
        r.textureFile = 55;
        r.color[0] = r.color[1] = r.color[2] = 255;
        r.flags = 0x20;
    }
    WorldLights lights;
    lights.set_placed(m);
    CHECK(lights.pictures() == std::vector<uint32_t>{55});
    WorldCamera cam;
    const float depth = 150, gloss = 0.05f;
    const auto check = [&](const std::vector<float>& px, bool picture) {
        ShownLight l = lights.lamp(0);
        float most = 0, bright = 0;
        for (int y = 1; y < kH; y += 3)
            for (int x = 1; x < kW; x += 3) {
                const float n[3] = {-1, 0, 0};
                float p[3], rgb[3], uv[2];
                wall_at(cam, depth, x, y, p);
                light_at(l, p, n, rgb);
                light_picture_at(l, p, uv);
                const float u = std::clamp(uv[0], 0.0f, 1.0f), v = std::clamp(uv[1], 0.0f, 1.0f);
                const float* got = &px[static_cast<size_t>(y * kW + x) * 4];
                const float shine = light_shine_at(l, p, n, cam.pos, gloss);
                CHECK_NEAR(got[1], rgb[1] * (picture ? u : 1), 0.012);
                CHECK_NEAR(got[2], rgb[2] * (picture ? v : 1), 0.012);
                CHECK_NEAR(got[3], 0.5 + shine * (picture ? 0.5 : 1), 0.006);
                most = std::max(most, shine);
                bright = std::max(bright, rgb[0]);
            }
        CHECK(most > 0.05f);
        CHECK(bright > 0.3f);
    };
    const std::vector<float> plain = light_buffer(d, lights, cam, depth, {}, gloss);
    CHECK_EQ(lights.lamp(0).picture, -1);     // not decoded yet: an even light
    check(plain, false);
    CHECK_EQ(lights.shadow_lamps().size(), size_t(1));

    // Red 1, green from the left, blue from the top, half as much shine.
    CappedTexture t;
    t.fileId = 55;
    t.width = t.height = 128;
    std::vector<uint8_t> px;
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 128; ++x)
            for (const int v : {255, x * 2, y * 2, 128}) px.push_back(static_cast<uint8_t>(v));
    t.mips.push_back(px);
    TextureCache textures;
    textures.add(d.dev.Get(), t);
    const std::vector<float> with = light_buffer(d, lights, cam, depth, [&](WorldLights::Frame& f) { f.textures = &textures; }, gloss);
    CHECK_EQ(lights.lamp(0).picture, 0);
    check(with, true);
    // Without the gloss in the normals there is no shine.
    CHECK_EQ(light_buffer(d, lights, cam, depth)[3], 0.5f);
}

CM_TEST(world_lights, a_lamp_below_zero_takes_light_away) {
    const Device d = warp();
    MapLights m;
    place(m, 100, -1.1f, -1);                // -0.1, red
    WorldLights lights;
    lights.set_placed(m);
    const size_t mid = static_cast<size_t>(kH / 2 * kW + kW / 2) * 4;
    const WorldCamera cam;
    std::vector<float> px = light_buffer(d, lights, cam, 95);
    CHECK_EQ(px[mid], 0.25f);                // it is behind the wall
    MapLights strong;
    place(strong, 60, -1.1f, -3);
    lights.set_placed(strong);
    px = light_buffer(d, lights, cam, 90);
    CHECK_NEAR(px[mid], 0.25 - 0.1 * 0.8, 2e-3);
    CHECK_EQ(px[mid + 1], 0.0f);
    place(strong, 60, -3, -3);               // more than there is: black, not less
    lights.set_placed(strong);
    px = light_buffer(d, lights, cam, 90);
    CHECK_EQ(px[mid], 0.0f);
    CHECK_EQ(px[mid + 3], 0.5f);
}
