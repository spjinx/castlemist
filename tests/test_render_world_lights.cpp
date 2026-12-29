/// @file
/// @brief The lights of a map (src/render/world_lights.h, world/map_light.h): strength, flicker, reach and cones, which
///        ones are chosen, and that the shader gives a surface what the C++ sum says.

#include "test_framework.h"

#include "castlemist/world/map_light.h"
#include "detail/mesh_bake.h"
#include "world_camera.h"
#include "world_lights.h"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace castlemist::render;
using castlemist::world::light_curve;
using castlemist::world::light_curve_index;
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

/// The light buffer (rgba floats) over a wall that fills the picture, @p depth ahead of @p cam and facing it.
std::vector<float> light_buffer(const Device& d, WorldLights& lights, const WorldCamera& cam, float depth, bool on = true,
                                bool night = false) {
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
        normals.push_back(1);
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
    f.on = on; f.night = night;
    lights.begin(f);
    lights.add_to_light_buffer(d.ctx.Get(), rt.Get(), ns.Get(), zv.Get(), 1.0f);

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
            float o[3], way[3];
            world_camera_ray(cam, kW, kH, x, y, o, way);
            const float t = depth / (way[0] * cam.fwd[0] + way[1] * cam.fwd[1] + way[2] * cam.fwd[2]);
            const float p[3] = {o[0] + way[0] * t, o[1] + way[1] * t, o[2] + way[2] * t};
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

    // Night: the other state, blue. Off: nothing.
    const std::vector<float> night = light_buffer(d, lights, cam, depth, true, true);
    float blue = 0;
    for (size_t i = 2; i < night.size(); i += 4) blue = std::max(blue, night[i]);
    CHECK(blue > 0.1f);
    for (size_t i = 0; i < night.size(); i += 4) CHECK_EQ(night[i], 0.25f);
    const std::vector<float> off = light_buffer(d, lights, cam, depth, false);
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
