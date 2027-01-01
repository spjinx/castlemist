/// @file
/// @brief A map's baked sun shadow (src/render/world_shadows.h): the client's test by hand, and that the shader and the
///        light buffer pass give what the C++ version says.

#include "test_framework.h"

#include "world_camera.h"
#include "world_game.h"
#include "world_night.h"
#include "world_shadows.h"
#include "world_view_shaders.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

using namespace castlemist::render;
using Microsoft::WRL::ComPtr;

namespace {

/// A sun straight above (map space: +z is down) over a square of 640 x 640 units, 1000 deep: depth = z / 1000.
WorldShadowMap from_above(uint32_t side = 64) {
    WorldShadowMap m;
    m.width = m.height = side;
    m.depth.assign(static_cast<size_t>(side) * side, 65535);
    m.world_to_shadow[0] = 1 / 320.0f;
    m.world_to_shadow[5] = 1 / 320.0f;
    m.world_to_shadow[10] = 1 / 1000.0f;
    m.world_to_shadow[15] = 1;
    return m;
}
uint16_t code(float depth) { return static_cast<uint16_t>(depth * 65535.0f + 0.5f); }

float lit(const WorldShadowMap& m, float x, float y, float z) {
    const float p[3] = {x, y, z};
    return world_shadow_lit(m, p);
}

/// Ground at depth 0.9 with a roof at 0.4 over its west half.
WorldShadowMap roof(uint32_t side = 64) {
    WorldShadowMap m = from_above(side);
    for (uint32_t y = 0; y < m.height; ++y)
        for (uint32_t x = 0; x < m.width; ++x) m.depth[static_cast<size_t>(y) * m.width + x] = code(x < m.width / 2 ? 0.4f : 0.9f);
    return m;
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

ComPtr<ID3D11Texture2D> texture(const Device& d, DXGI_FORMAT f, UINT bind, const void* px = nullptr, UINT pitch = 0) {
    D3D11_TEXTURE2D_DESC td{};
    td.Width = kW; td.Height = kH; td.MipLevels = td.ArraySize = 1;
    td.Format = f; td.SampleDesc.Count = 1; td.BindFlags = bind;
    const D3D11_SUBRESOURCE_DATA sd{px, pitch, 0};
    ComPtr<ID3D11Texture2D> t;
    CHECK(SUCCEEDED(d.dev->CreateTexture2D(&td, px ? &sd : nullptr, &t)));
    return t;
}

std::vector<float> read(const Device& d, ID3D11Texture2D* t) {
    D3D11_TEXTURE2D_DESC td{};
    t->GetDesc(&td);
    td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> copy;
    CHECK(SUCCEEDED(d.dev->CreateTexture2D(&td, nullptr, &copy)));
    d.ctx->CopyResource(copy.Get(), t);
    D3D11_MAPPED_SUBRESOURCE ms;
    CHECK(SUCCEEDED(d.ctx->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &ms)));
    std::vector<float> out;
    for (int y = 0; y < kH; ++y) {
        const float* row = reinterpret_cast<const float*>(static_cast<const char*>(ms.pData) + static_cast<size_t>(y) * ms.RowPitch);
        out.insert(out.end(), row, row + kW * 4);
    }
    d.ctx->Unmap(copy.Get(), 0);
    return out;
}

/// The light buffer (rgba floats) after the pass, over a wall @p depth ahead of @p cam and facing it: 1, 0.5, 0.25 and
/// a shine of 1 of sun, on 0.125 of sky.
std::vector<float> light_buffer(const Device& d, WorldShadows& shadows, const WorldCamera& cam, float depth, float influence = 0,
                                bool lit = true) {
    const float n = world_camera_near(cam.farDist), z = cam.farDist / (cam.farDist - n) * (1 - n / depth);
    std::vector<float> normals, zs(kW * kH, z);
    for (int i = 0; i < kW * kH; ++i) {
        for (int k = 0; k < 3; ++k) normals.push_back(-cam.fwd[k] * 0.5f + 0.5f);
        normals.push_back(1);
    }
    const auto nt = texture(d, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, normals.data(), kW * 16);
    const auto zt = texture(d, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE, zs.data(), kW * 4);
    const auto target = texture(d, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11ShaderResourceView> ns, zv;
    ComPtr<ID3D11RenderTargetView> rt;
    CHECK(SUCCEEDED(d.dev->CreateShaderResourceView(nt.Get(), nullptr, &ns)));
    CHECK(SUCCEEDED(d.dev->CreateShaderResourceView(zt.Get(), nullptr, &zv)));
    CHECK(SUCCEEDED(d.dev->CreateRenderTargetView(target.Get(), nullptr, &rt)));
    const float clear[4] = {1.125f, 0.625f, 0.375f, 1.0f};
    d.ctx->ClearRenderTargetView(rt.Get(), clear);
    const D3D11_VIEWPORT vp{0, 0, kW, kH, 0, 1};
    d.ctx->RSSetViewports(1, &vp);
    shadows.begin({.dev = d.dev.Get(), .ctx = d.ctx.Get(), .cam = &cam, .h = kH, .lit = lit, .influence = influence, .all = true});
    const float sun[4] = {-cam.fwd[0], -cam.fwd[1], -cam.fwd[2], 0}, colour[4] = {1, 0.5f, 0.25f, 1};
    shadows.darken_light_buffer(d.ctx.Get(), cam, kW, kH, rt.Get(), ns.Get(), zv.Get(), sun, colour, 1.0f);
    return read(d, target.Get());
}

} // namespace

CM_TEST(world_shadows, behind_the_picture_is_dark_and_in_front_is_lit) {
    const WorldShadowMap m = roof();
    CHECK_EQ(lit(m, -200, 0, 300), 1.0f);     // above the roof
    CHECK_EQ(lit(m, -200, 0, 400), 1.0f);     // on it
    CHECK(lit(m, -200, 0, 401) > 0.5f);       // the client's slack: a little behind is still lit
    CHECK(lit(m, -200, 0, 410) < 0.01f);
    CHECK_EQ(lit(m, -200, 0, 900), 0.0f);     // the ground under it
    CHECK_EQ(lit(m, 200, 0, 900), 1.0f);      // and beside it
    const float edge = lit(m, 0, 0, 900);     // half and half at its edge
    CHECK(edge > 0.05f);
    CHECK(edge < 0.95f);
    CHECK_EQ(lit(m, 5000, 0, 900), 1.0f);     // outside the picture
    CHECK_EQ(lit(from_above(), 0, 0, 999), 1.0f);   // nothing there

    // v runs up: the north (+y) is the picture's top row.
    WorldShadowMap top = from_above();
    std::fill_n(top.depth.begin(), top.depth.size() / 2, code(0.2f));
    CHECK_EQ(lit(top, 0, 200, 900), 0.0f);
    CHECK_EQ(lit(top, 0, -200, 900), 1.0f);
    CHECK_EQ(lit(WorldShadowMap{}, 0, 0, 0), 1.0f);
}

CM_TEST(world_shadows, the_maps_shadow_strength) {
    CHECK_EQ(world_shadow_sun(1, 0), 1.0f);
    CHECK_EQ(world_shadow_sun(0, 0), 0.0f);
    CHECK_NEAR(world_shadow_sun(0, -0.25f), 0.25f, 1e-6f);   // weaker shadows
    CHECK_EQ(world_shadow_sun(1, -0.25f), 1.0f);
    CHECK_EQ(world_shadow_sun(0, -1), 1.0f);                 // none
    CHECK_NEAR(world_shadow_sun(1, 0.25f), 0.75f, 1e-6f);    // less sun everywhere

    // At night the light's own strength, at dusk the mean.
    castlemist::model::Extractor::MapEnvLight day, night;
    day.present = night.present = true;
    day.lights.resize(1);
    night.lights.resize(1);
    day.shadowInfluence = 0.2f;
    night.shadowInfluence = -0.6f;
    CHECK_NEAR(world_time_light(day, night, 0).shadowInfluence, -0.6f, 1e-6f);
    CHECK_NEAR(world_time_light(day, night, 0.5f).shadowInfluence, -0.2f, 1e-6f);
}

CM_TEST(world_shadows, the_shader_gives_what_the_test_says) {
    const Device d = warp();
    WorldCamera cam;   // a slanted look at the ground, so the depth differs from pixel to pixel
    cam.pos[0] = -228; cam.pos[2] = 300;
    cam.fwd[0] = 0.6f; cam.fwd[1] = 0; cam.fwd[2] = 0.8f;
    cam.up[0] = 0.8f; cam.up[1] = 0; cam.up[2] = -0.6f;
    cam.fovY = 0.9f;
    const float depth = 380;
    WorldShadows shadows;
    auto map = std::make_shared<WorldShadowMap>(roof(32));   // wide pixels: the averaged copy stays out of it
    for (size_t i = 0; i < map->depth.size(); i += 7) map->depth[i] = code(0.3f + 0.05f * static_cast<float>(i % 11));   // bumps
    shadows.set(map);

    // Off: untouched, and nothing on the graphics card.
    std::vector<float> px = light_buffer(d, shadows, cam, depth);
    CHECK_FALSE(shadows.shown());
    CHECK_FALSE(shadows.loading());
    for (size_t i = 0; i < px.size(); i += 4) CHECK_EQ(px[i], 1.125f);

    shadows.show(true);
    CHECK(shadows.loading());
    for (const float influence : {0.0f, -0.3f, 0.2f}) {
        px = light_buffer(d, shadows, cam, depth, influence);
        CHECK(shadows.shown());
        CHECK_FALSE(shadows.loading());
        float least = 1, most = 0;
        for (int y = 0; y < kH; ++y)
            for (int x = 0; x < kW; ++x) {
                float o[3], way[3];
                world_camera_ray(cam, kW, kH, x, y, o, way);
                const float t = depth / (way[0] * cam.fwd[0] + way[1] * cam.fwd[1] + way[2] * cam.fwd[2]);
                const float p[3] = {o[0] + way[0] * t, o[1] + way[1] * t, o[2] + way[2] * t};
                const float sun = world_shadow_sun(world_shadow_lit(*map, p), influence);
                const float* got = &px[static_cast<size_t>(y * kW + x) * 4];
                CHECK_NEAR(got[0], 0.125f + sun, 0.01f);          // the sky's part stays
                CHECK_NEAR(got[1], 0.125f + 0.5f * sun, 0.01f);
                CHECK_NEAR(got[3], sun, 0.01f);
                least = std::min(least, sun);
                most = std::max(most, sun);
            }
        CHECK(least < 0.5f);
        CHECK(most > 0.7f);
    }
    // The look without a sun of its own, and a new world.
    px = light_buffer(d, shadows, cam, depth, 0, false);
    CHECK_FALSE(shadows.shown());
    CHECK_EQ(px[0], 1.125f);
    shadows.reset();
    CHECK_FALSE(shadows.have());
}

CM_TEST(world_shadows, far_away_the_averaged_copy_is_read) {
    const Device d = warp();
    WorldCamera cam;
    cam.pos[2] = -60000;   // 640 units are a few pixels there
    cam.fwd[0] = 0; cam.fwd[1] = 0; cam.fwd[2] = 1;
    cam.up[0] = 0; cam.up[1] = 1; cam.up[2] = 0;
    cam.fovY = 0.02f;
    cam.farDist = 100000;
    // Lines one pixel wide: from afar the mean of both, not one or the other.
    auto map = std::make_shared<WorldShadowMap>(from_above(256));
    for (size_t i = 0; i < map->depth.size(); ++i) map->depth[i] = code(i % 2 ? 0.2f : 0.9f);
    WorldShadows shadows;
    shadows.show(true);
    shadows.set(map);
    const std::vector<float> px = light_buffer(d, shadows, cam, 60900);
    CHECK(shadows.moments() != nullptr);
    std::vector<float> seen;
    for (int x = kW / 2 - 4; x < kW / 2 + 4; ++x) seen.push_back(px[static_cast<size_t>(kH / 2 * kW + x) * 4] - 0.125f);
    const auto [lo, hi] = std::minmax_element(seen.begin(), seen.end());
    CHECK(*hi - *lo < 0.02f);
    // The rows the game's own shaders take: the place and the depth of a point.
    CHECK_NEAR(shadows.rows()[0][0], 1 / 320.0f, 1e-6f);
    CHECK_NEAR(shadows.rows()[2][2], 1 / 1000.0f, 1e-6f);
    CHECK_EQ(shadows.rows()[3][0], 0.0f);   // no fade with the distance
}

CM_TEST(world_shadows, the_game_shaders_values_change_only_with_a_shadow) {
    GameFrame f;
    CHECK(f.sets(GameDyn::World));
    CHECK_FALSE(f.sets(GameDyn::ShSunData));
    CHECK_FALSE(f.sets(GameDyn::WorldToShadowA));
    const float rows[4][4] = {{1, 2, 3, 4}, {5, 6, 7, 8}, {9, 10, 11, 12}, {0, 0, 0, 0}};
    const GameVals vals{{"shSunData", {0.1f, 0.2f, 0.3f, 0}}};
    f.set_shadow(nullptr, rows, vals, 0.5f);
    CHECK_FALSE(f.sets(GameDyn::WorldToShadowC));
    const Device d = warp();
    const auto t = texture(d, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE);
    ComPtr<ID3D11ShaderResourceView> srv;
    CHECK(SUCCEEDED(d.dev->CreateShaderResourceView(t.Get(), nullptr, &srv)));
    f.set_shadow(srv.Get(), rows, vals, 0.5f);
    CHECK(f.sets(GameDyn::WorldToShadowD));
    CHECK(f.sets(GameDyn::ShSunData));
    CHECK_FALSE(f.sets(GameDyn::ShSunColor));   // the day's, as built
    CHECK_EQ(f.v[static_cast<int>(GameDyn::WorldToShadowC)][3], 12.0f);
    CHECK_EQ(f.v[static_cast<int>(GameDyn::ShSunData)][1], 0.2f);
    CHECK_EQ(f.v[static_cast<int>(GameDyn::ShSunData)][3], 0.5f);
    CHECK(game_dyn_of("WorldToShadowB") == GameDyn::WorldToShadowB);
}
