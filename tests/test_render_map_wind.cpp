/// @file
/// @brief Plants in the Map window's wind: single corners against the game's own shaders, the wind of a place, and
///        whole pictures: what moves, what stands still, and what the switch does. Made-up maps.

#include "test_framework.h"
#include "plant_wind_places.h"
#include "render_view_device.h"

#include "castlemist/render/world_view.h"
#include "castlemist/world/world_scene.h"

#include "world_place.h"
#include "world_plants.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <windows.h>
#include <wrl/client.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace castlemist::render;
using Microsoft::WRL::ComPtr;

namespace {

using Extractor = castlemist::model::Extractor;
using castlemist::test::plant_wind::Case;
using castlemist::test::plant_wind::kCases;

std::vector<uint8_t> compile(const std::string& src, const char* entry, const char* target) {
    ComPtr<ID3DBlob> b, err;
    const HRESULT hr = D3DCompile(src.data(), src.size(), "test", nullptr, nullptr, entry, target, 0, 0, &b, &err);
    if (FAILED(hr) && err) std::fprintf(stderr, "%s\n", static_cast<const char*>(err->GetBufferPointer()));
    if (FAILED(hr)) return {};
    const auto* p = static_cast<const uint8_t*>(b->GetBufferPointer());
    return {p, p + b->GetBufferSize()};
}

const char kMain[] = R"(
cbuffer Corner : register(b0) { float4 cPos, cNormal, cColour, cR0, cR1, cR2; };
RWStructuredBuffer<float4> place : register(u0);
[numthreads(1, 1, 1)]
void main() {
    float4 p = float4(plant_move(cPos.xyz, cNormal.xyz, cColour, cR0, cR1, cR2), 1);
    place[0] = float4(dot(p, cR0), dot(p, cR1), dot(p, cR2), 1);
}
)";

Extractor::MapWind blow(int azimuth, int speed, int gust = 0) {
    Extractor::MapWind w;
    w.azimuth = static_cast<uint8_t>(azimuth);
    w.speed = static_cast<uint8_t>(speed);
    w.gust = static_cast<uint8_t>(gust);
    w.gustFreq = 60;
    w.gustSpeed = 128;
    w.hasGustSpeed = true;
    return w;
}

HWND hidden_window(int w, int h) {
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "cm_test_map_wind";
    RegisterClassA(&wc);
    return CreateWindowExA(0, wc.lpszClassName, "map_wind test", WS_POPUP, 0, 0, w, h, nullptr, nullptr, wc.hInstance, nullptr);
}

/// A slab that stands up from the ground (up is -Z), as wide as it is high: its foot keeps still, its top bends.
/// @p plant: ModelMaterialCPU::plant.
std::shared_ptr<const ModelPreview> slab(uint8_t plant) {
    auto mp = std::make_shared<ModelPreview>();
    ModelMeshCPU m;
    for (int side = 0; side < 2; ++side)
        for (int c = 0; c < 4; ++c) {
            GVertex v{};
            v.px = side ? 5.0f : -5.0f;
            v.py = (c & 1) ? 60.0f : -60.0f;
            v.pz = (c & 2) ? -120.0f : 0.0f;
            v.nx = side ? 1.0f : -1.0f;
            v.u = (c & 1) ? 1.0f : 0.0f;
            v.v = (c & 2) ? 1.0f : 0.0f;
            const uint8_t col[4] = {0, 128, 0, static_cast<uint8_t>((c & 2) ? 200 : 0)};
            std::memcpy(v.col, col, 4);
            m.vertices.push_back(v);
        }
    m.indices = {0, 1, 2, 1, 3, 2, 4, 6, 5, 5, 6, 7};
    m.vertexCount = static_cast<uint32_t>(m.vertices.size());
    mp->meshes.push_back(std::move(m));
    mp->textures.resize(1);
    mp->textures[0].fileId = 701;
    mp->materials.resize(1);
    mp->materials[0].diffuseTex = 0;
    mp->materials[0].plant = plant;
    mp->center[2] = -60;
    mp->radius = 90;
    return mp;
}

castlemist::world::WorldScene scene(const Extractor::MapSky& sky, bool foliage) {
    castlemist::world::WorldScene s;
    s.environment.sky = sky;
    s.models.push_back({9001});
    if (foliage) {
        castlemist::world::ZoneLayer L;
        L.type = 3;
        L.fadeRange[0] = 5000, L.fadeRange[1] = 6000;
        s.zones.present = true;
        s.zones.layers.push_back(L);
        castlemist::world::ZoneInstance z;
        z.world[0] = z.world[5] = z.world[10] = z.world[15] = 1;
        z.world[12] = 400, z.world[14] = 60;
        s.zones.instances.push_back(z);
    } else {
        castlemist::world::PropInstance p;
        p.world[0] = p.world[5] = p.world[10] = p.world[15] = 1;
        p.world[12] = 400, p.world[14] = 60;
        s.props.push_back(p);
    }
    return s;
}

void load(WorldView& v, const Extractor::MapSky& sky, bool foliage, uint8_t plant) {
    const auto s = scene(sky, foliage);
    v.set_world(s, std::make_unique<FoliageGrid>(build_foliage_grid(s)));
    v.add_models({{0u, slab(plant)}});
    auto t = std::make_shared<CappedTexture>();
    t->fileId = 701;
    t->width = t->height = 1;
    t->mips.emplace_back(4, uint8_t(255));
    v.add_textures({t});
}

std::vector<uint8_t> shot(WorldView& v, double seconds) {
    WorldCamera cam;   // at the origin, looking east
    cam.farDist = 5000;
    v.set_time(seconds);
    v.render(cam);
    char tmp[MAX_PATH] = {};
    GetTempPathA(MAX_PATH, tmp);
    const std::string path = std::string(tmp) + "cm_map_wind_" + std::to_string(GetCurrentProcessId()) + ".bmp";
    std::vector<uint8_t> b;
    if (!v.save_screenshot(path.c_str())) return b;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        uint8_t buf[65536];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) b.insert(b.end(), buf, buf + n);
        std::fclose(f);
    }
    DeleteFileA(path.c_str());
    return b;
}
int changed(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    if (a.empty() || a.size() != b.size()) return -1;
    int n = 0;
    for (size_t i = 54; i + 2 < a.size(); i += 3) n += std::memcmp(&a[i], &b[i], 3) != 0;
    return n;
}

} // namespace

CM_TEST(map_wind_view, a_corner_goes_where_the_games_shader_puts_it) {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx)))
        SKIP_NO_DEVICE("no software device");
    const std::vector<uint8_t> code = compile(std::string(kPlantHlsl) + kMain, "main", "cs_5_0");
    CHECK(!code.empty());
    ComPtr<ID3D11ComputeShader> cs;
    CHECK(SUCCEEDED(dev->CreateComputeShader(code.data(), code.size(), nullptr, &cs)));
    const auto buffer = [&](UINT bytes, const void* data, UINT bind, D3D11_USAGE usage) {
        const D3D11_BUFFER_DESC d{bytes, usage, bind, usage == D3D11_USAGE_STAGING ? UINT(D3D11_CPU_ACCESS_READ) : 0u,
                                  bind == D3D11_BIND_UNORDERED_ACCESS ? UINT(D3D11_RESOURCE_MISC_BUFFER_STRUCTURED) : 0u, 16};
        const D3D11_SUBRESOURCE_DATA init{data, 0, 0};
        ComPtr<ID3D11Buffer> b;
        CHECK(SUCCEEDED(dev->CreateBuffer(&d, data ? &init : nullptr, &b)));
        return b;
    };
    const auto out = buffer(16, nullptr, D3D11_BIND_UNORDERED_ACCESS, D3D11_USAGE_DEFAULT);
    const auto back = buffer(16, nullptr, 0, D3D11_USAGE_STAGING);
    ComPtr<ID3D11UnorderedAccessView> uav;
    CHECK(SUCCEEDED(dev->CreateUnorderedAccessView(out.Get(), nullptr, &uav)));
    ctx->CSSetShader(cs.Get(), nullptr, 0);
    ctx->CSSetUnorderedAccessViews(0, 1, uav.GetAddressOf(), nullptr);
    float worst = 0;
    for (const Case& c : kCases) {
        const float co = std::cos(c.yaw) * c.scale, si = std::sin(c.yaw) * c.scale;
        const float corner[6][4] = {{c.pos[0], c.pos[1], c.pos[2], 1},
                                    {c.normal[0], c.normal[1], c.normal[2], 0},
                                    {c.colour[0] / 255.0f, c.colour[1] / 255.0f, c.colour[2] / 255.0f, c.colour[3] / 255.0f},
                                    {co, -si, 0, c.at[0]},
                                    {si, co, 0, c.at[1]},
                                    {0, 0, c.scale, c.at[2]}};
        castlemist::world::WindNow w;
        const float az = c.azimuth / 128.0f * 3.14159265f, el = c.elevation / 128.0f * 3.14159265f;
        w.dir[0] = std::cos(el) * std::cos(az), w.dir[1] = std::cos(el) * std::sin(az), w.dir[2] = std::sin(el);
        w.speed = c.speed;
        w.gust = c.gust;
        PlantCB p = plant_wind(w, c.time);
        std::copy_n(c.para, 4, p.sway);
        p.kind = static_cast<float>(c.mode);
        const auto cb0 = buffer(sizeof corner, corner, D3D11_BIND_CONSTANT_BUFFER, D3D11_USAGE_IMMUTABLE);
        const auto cb6 = buffer(sizeof p, &p, D3D11_BIND_CONSTANT_BUFFER, D3D11_USAGE_IMMUTABLE);
        ctx->CSSetConstantBuffers(0, 1, cb0.GetAddressOf());
        ctx->CSSetConstantBuffers(kPlantCBSlot, 1, cb6.GetAddressOf());
        ctx->Dispatch(1, 1, 1);
        ctx->CopyResource(back.Get(), out.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        CHECK(SUCCEEDED(ctx->Map(back.Get(), 0, D3D11_MAP_READ, 0, &m)));
        const auto* got = static_cast<const float*>(m.pData);
        for (int k = 0; got && k < 3; ++k) worst = std::fmax(worst, std::fabs(got[k] - c.place[k]));
        ctx->Unmap(back.Get(), 0);
    }
    std::printf("      worst corner off by %.4f\n", worst);
    CHECK(worst <= 0.03f);
}

// One wind for the picture: the zones' numbers, day and night, added by weight; not the winds they make.
CM_TEST(map_wind_view, the_zones_mix_their_numbers) {
    Extractor::MapSky s;
    s.zones.resize(2);
    const auto at = [&](float w, float day) { return place_wind(s, {{nullptr, 1 - w}, {&s.zones[0], w}}, day); };
    CHECK(!at(0.5f, 1).blows());                    // nothing there has a wind
    s.wind = {blow(0, 20), blow(0, 60)};
    CHECK_NEAR(at(1, 1).speed, 20 * 7.8125f, 1e-3f);   // the zone has none of its own: the map's
    s.zones[0].wind = {blow(64, 40)};
    CHECK_NEAR(at(1, 1).azimuth, 90, 1e-3f);
    CHECK_NEAR(at(0.5f, 1).azimuth, 45, 1e-3f);
    CHECK_NEAR(at(0.5f, 1).speed, 30 * 7.8125f, 1e-3f);
    CHECK_NEAR(at(0.25f, 0).speed, 55 * 7.8125f, 1e-3f);   // the zone's one wind blows at night too
    CHECK_NEAR(at(0, 0.5f).speed, 40 * 7.8125f, 1e-3f);
    s.wind.clear();                                 // only the zone has one: whole as soon as it counts
    CHECK_NEAR(at(0.25f, 1).speed, 40 * 7.8125f, 1e-3f);

    s.zones[0].shapeInfo.resize(1);
    s.zones[0].bindTarget = 7;
    s.zones[1].guid = 7;
    s.zones[1].wind = {blow(0, 100)};
    CHECK_NEAR(with_second_weather(s).zones[0].wind[0].speed, 100, 0);
}

CM_TEST(map_wind_view, plants_move_and_nothing_else_does) {
    HWND wnd = hidden_window(200, 150);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    Extractor::MapSky still, windy;
    windy.wind = {blow(64, 60, 40)};
    std::vector<uint8_t> moved;
    for (const bool foliage : {false, true}) {
        v.set_wind(true);
        load(v, windy, foliage, 0);
        const auto plain = shot(v, 3);
        CHECK_EQ(changed(plain, shot(v, 4)), 0);        // no plant
        CHECK_EQ(v.stats().plantsMoved, 0);
        CHECK(!v.animating());

        for (const uint8_t kind : {uint8_t(1), uint8_t(2)}) {
            load(v, still, foliage, kind);
            CHECK_EQ(changed(plain, shot(v, 3)), 0);    // no wind
            CHECK(!v.animating());
            load(v, windy, foliage, kind);
            const auto a = shot(v, 3), b = shot(v, 4);
            CHECK_EQ(v.stats().plantsMoved, 1);
            CHECK(changed(plain, a) > 100);
            CHECK(changed(a, b) > 20);
            CHECK_EQ(changed(a, shot(v, 3)), 0);        // a moment looks the same again
            CHECK(v.animating());
            if (kind == 1) {
                if (foliage) CHECK_EQ(changed(a, moved), 0);   // a plant of the ground cover as one placed by itself
                moved = a;
            }
            v.set_motion(false);
            CHECK(!v.animating());
            v.set_motion(true);
            v.set_shading(WorldShading::Geometry);
            const auto bare = shot(v, 3);
            CHECK_EQ(changed(bare, shot(v, 4)), 0);
            v.set_shading(WorldShading::Materials);
            v.set_wind(false);
            CHECK_EQ(changed(plain, shot(v, 3)), 0);
            CHECK_EQ(changed(plain, shot(v, 4)), 0);
            CHECK(!v.animating());
            v.set_wind(true);
        }
    }
}

// The game's own plant shader gets the wind and the material's sway, and its light follows the leaves.
CM_TEST(map_wind_view, the_games_shader_gets_the_wind) {
    HWND wnd = hidden_window(200, 150);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    auto game = std::make_shared<ModelPreview>();
    game->textures.resize(1);
    game->textures[0].fileId = 701;
    GameMaterial m;
    m.index = 0;
    m.ok = true;
    m.vsDXBC = compile("cbuffer U : register(b0) { float4x4 WorldViewProjection; float4 Wind, WindGust, VegPara; };\n"
                       "struct O { float4 p : SV_Position; float4 c : TEXCOORD0; };\n"
                       "O VSMain(float3 p : POSITION) { O o; o.p = mul(float4(p, 1.0), WorldViewProjection);\n"
                       " o.c = float4(Wind.w / 1000, Wind.y / 1000, WindGust.w / 1000, 1) + VegPara * 0; return o; }\n", "VSMain", "vs_5_0");
    m.psDXBC = compile("Texture2D t0 : register(t0); SamplerState s0 : register(s0);\n"
                       "float4 PSMain(float4 p : SV_Position, float4 c : TEXCOORD0) : SV_Target {"
                       " return float4(c.rgb, 1.0) * t0.Sample(s0, float2(0.5, 0.5)); }\n", "PSMain", "ps_5_0");
    m.vsUniforms = {{"WorldViewProjection", 4, 0, 0, 4}, {"Wind", 2, 0, 64, 1}, {"WindGust", 2, 0, 80, 1}, {"VegPara", 2, 0, 96, 1}};
    GameSamplerCPU s;
    s.slot = 0;
    s.gameTex = 0;
    m.samplers = {s};
    game->gameMaterials.push_back(m);

    Extractor::MapSky windy;
    windy.wind = {blow(64, 100)};   // 781 units a second along +Y
    v.set_shading(WorldShading::Shader);
    load(v, windy, false, 1);
    v.add_game_materials({{0u, game}});
    WorldCamera cam;
    cam.farDist = 5000;
    v.prepare_shader(cam, 0);
    const auto centre = [&](const std::vector<uint8_t>& b, int k) {
        const size_t at = 54 + (75 * 200 + 100) * 3 + 2 - static_cast<size_t>(k);
        return at < b.size() ? int(b[at]) : -1;
    };
    const auto on = shot(v, 3);
    CHECK_EQ(v.stats().shaderInstances, 1);
    CHECK_EQ(v.stats().plantsMoved, 1);
    CHECK_NEAR(centre(on, 0), 199, 2);
    CHECK_NEAR(centre(on, 1), 199, 2);
    CHECK_NEAR(centre(on, 2), 0, 1);
    v.set_wind(false);
    const auto off = shot(v, 3);
    CHECK_EQ(centre(off, 0), 0);
    CHECK_EQ(v.stats().plantsMoved, 0);
}
