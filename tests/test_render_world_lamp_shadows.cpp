/// @file
/// @brief The shadows of spot lamps (src/render/world_lamp_shadows.h): what a lamp's picture shows, which lamps have one,
///        when it is drawn again, and what the Map window's view makes of a post between a lamp and a wall.

#include "test_framework.h"
#include "render_view_device.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/render/world_prep.h"
#include "castlemist/render/world_view.h"
#include "castlemist/world/world_scene.h"
#include "detail/mesh_bake.h"
#include "world_camera.h"
#include "world_lamp_shadows.h"
#include "world_lights.h"
#include "world_lights_hlsl.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace castlemist::render;
using Microsoft::WRL::ComPtr;
using MapLights = castlemist::model::Extractor::MapLights;

namespace {

ShownLight spot(float x, float y, float z, float dx, float dy, float dz, float outer, float reach) {
    ShownLight l;
    l.spot = true;
    l.pos[0] = x; l.pos[1] = y; l.pos[2] = z;
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    l.dir[0] = dx / len; l.dir[1] = dy / len; l.dir[2] = dz / len;
    l.outer = outer;
    l.inner = outer * 0.9f;
    l.farDistance = reach;
    for (float& c : l.color) c = 1;
    return l;
}

/// Adds a white spot of the map with @p flags, the same by day and by night.
void place(MapLights& m, const ShownLight& l, uint32_t flags) {
    castlemist::model::Extractor::MapPointLight r;
    r.spot = true;
    std::copy_n(l.pos, 3, r.position);
    std::copy_n(l.dir, 3, r.direction);
    r.color[0] = r.color[1] = r.color[2] = 255;
    r.farDistance = l.farDistance;
    r.innerAngle = l.inner;
    r.outerAngle = l.outer;
    r.flags = flags;
    r.groupIndex = static_cast<int>(m.groups.size());
    m.groups.emplace_back();
    m.lights.push_back(r);
    m.lights.push_back(r);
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
template <class T>
ComPtr<ID3D11Buffer> buffer(const Device& d, const std::vector<T>& v, UINT bind) {
    const D3D11_BUFFER_DESC bd{static_cast<UINT>(v.size() * sizeof(T)), D3D11_USAGE_DEFAULT, bind, 0, 0, 0};
    const D3D11_SUBRESOURCE_DATA sd{v.data(), 0, 0};
    ComPtr<ID3D11Buffer> b;
    CHECK(SUCCEEDED(d.dev->CreateBuffer(&bd, &sd, &b)));
    return b;
}
/// A flat square, @p half to each side of its middle.
MeshGPU plate(const Device& d, float half) {
    std::vector<MapVtx> v(4);
    for (int c = 0; c < 4; ++c) {
        const float p[3] = {c & 1 ? half : -half, c & 2 ? half : -half, 0};
        std::memcpy(static_cast<void*>(&v[static_cast<size_t>(c)]), p, sizeof p);
    }
    MeshGPU m;
    m.vb = buffer(d, v, D3D11_BIND_VERTEX_BUFFER);
    m.ib = buffer(d, std::vector<uint32_t>{0, 1, 2, 1, 3, 2}, D3D11_BIND_INDEX_BUFFER);
    m.lodRanges = {{0u, 6u}};
    m.radius = half * 1.5f;
    m.ok = true;
    return m;
}
Mat4 at_place(float x, float y, float z) {
    Mat4 m = identity();
    m.m[12] = x; m.m[13] = y; m.m[14] = z;
    return m;
}

/// Looks down on the ground z = 0 (up is -z).
WorldCamera above(float x = 0) {
    WorldCamera c;
    c.pos[0] = x; c.pos[1] = 0; c.pos[2] = -900;
    c.fwd[0] = c.fwd[1] = 0; c.fwd[2] = 1;
    c.up[0] = 1; c.up[1] = c.up[2] = 0;
    c.farDist = 20000;
    return c;
}

constexpr int kSide = 64;

/// The lamps of a map over the ground z = 0, and what they give it.
struct Lamps {
    Lamps(const Device& on, const MapLights& m) : d(on) {
        lights.set_placed(m);
        const std::string src = CM_WORLD_LIGHTS_HLSL
                                "cbuffer B : register(b0) { float4 uAt; };\n"
                                "float4 VSMain(uint i : SV_VertexID) : SV_Position { return float4(i == 2 ? 3 : -1, i == 1 ? 3 : -1, 0, 1); }\n"
                                "float4 PSMain(float4 p : SV_Position) : SV_Target {\n"
                                "    float3 P = float3(uAt.xy + (p.xy / 64.0 * 2 - 1) * uAt.w, uAt.z);\n"
                                "    float shine;\n"
                                "    float3 light = lampsAt(P, float3(0, 0, -1), 0.02, shine);\n"
                                "    return float4(light, shine);\n}\n";
        ComPtr<ID3DBlob> v, p, err;
        CHECK(SUCCEEDED(D3DCompile(src.data(), src.size(), "test", nullptr, nullptr, "VSMain", "vs_5_0", 0, 0, &v, &err)));
        CHECK(SUCCEEDED(D3DCompile(src.data(), src.size(), "test", nullptr, nullptr, "PSMain", "ps_5_0", 0, 0, &p, &err)));
        CHECK(SUCCEEDED(d.dev->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &vs)));
        CHECK(SUCCEEDED(d.dev->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &ps)));
        D3D11_TEXTURE2D_DESC td{};
        td.Width = td.Height = kSide; td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R32G32B32A32_FLOAT; td.SampleDesc.Count = 1; td.BindFlags = D3D11_BIND_RENDER_TARGET;
        CHECK(SUCCEEDED(d.dev->CreateTexture2D(&td, nullptr, &target)));
        CHECK(SUCCEEDED(d.dev->CreateRenderTargetView(target.Get(), nullptr, &rtv)));
        td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        CHECK(SUCCEEDED(d.dev->CreateTexture2D(&td, nullptr, &staging)));
        CHECK(shadows.create(d.dev.Get()));
    }
    /// Chooses the lamps of a frame, @p now seconds in.
    void begin(const WorldCamera& cam, bool shades = true, double now = 0, bool more = false) {
        float planes[6][4];
        frustum_planes(world_camera_viewproj(cam, 1), planes);
        WorldLights::Frame f;
        f.dev = d.dev.Get(); f.ctx = d.ctx.Get(); f.cam = &cam; f.planes = planes;
        f.on = true;
        f.now = f.clock = now;
        f.shades = shades;
        lights.begin(f);
        shadows.begin(d.ctx.Get(), lights.shades(), more);
    }
    /// Draws @p mesh at each of @p at into every picture. @return the pictures that were drawn.
    int cast(const MeshGPU& mesh, const std::vector<Mat4>& at) {
        for (int k = 0; k < kShadowLamps; ++k)
            for (const Mat4& w : at)
                if (shadows.draws(k) && shadows.reaches(k, &w.m[12], mesh.radius)) shadows.add(k, ShadowCaster{.mesh = &mesh, .world = &w});
        shadows.draw(d.ctx.Get(), pass, textures, nullptr);
        return shadows.drawn();
    }
    /// The lamps' light and shine on the ground, over @p half units each way around (x, y).
    std::vector<float> read(float x, float y, float half) {
        const auto cb = buffer(d, std::vector<float>{x, y, 0, half}, D3D11_BIND_CONSTANT_BUFFER);
        const D3D11_VIEWPORT vp{0, 0, kSide, kSide, 0, 1};
        d.ctx->RSSetViewports(1, &vp);
        d.ctx->RSSetState(nullptr);
        d.ctx->OMSetDepthStencilState(nullptr, 0);
        d.ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
        d.ctx->IASetInputLayout(nullptr);
        d.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        d.ctx->VSSetShader(vs.Get(), nullptr, 0);
        d.ctx->PSSetShader(ps.Get(), nullptr, 0);
        d.ctx->PSSetConstantBuffers(0, 1, cb.GetAddressOf());
        lights.bind(d.ctx.Get(), true);
        d.ctx->Draw(3, 0);
        d.ctx->CopyResource(staging.Get(), target.Get());
        std::vector<float> out;
        D3D11_MAPPED_SUBRESOURCE ms;
        CHECK(SUCCEEDED(d.ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &ms)));
        for (int row = 0; row < kSide; ++row) {
            const float* r = reinterpret_cast<const float*>(static_cast<const char*>(ms.pData) + static_cast<size_t>(row) * ms.RowPitch);
            out.insert(out.end(), r, r + kSide * 4);
        }
        d.ctx->Unmap(staging.Get(), 0);
        return out;
    }
    /// The light at one place.
    float light(float x, float y) { return read(x, y, 0.5f)[static_cast<size_t>(kSide * kSide / 2 + kSide / 2) * 4]; }

    Device d;
    WorldLights lights;
    WorldLampShadows shadows;
    ShadowCasterPass pass;
    TextureCache textures;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11Texture2D> target, staging;
    ComPtr<ID3D11RenderTargetView> rtv;
};

std::vector<int> lamps_of(const WorldLights& l) {
    std::vector<int> out;
    for (const LampShade& s : l.shades()) out.push_back(s.lamp);
    return out;
}

} // namespace

// The lamp's depth picture lies on the picture in its light, and holds all it lights from its near distance on.
CM_TEST(world_lamp_shadows, a_picture_shows_what_the_lamp_lights) {
    CHECK_EQ(lamp_shadow_near(600), 10.0f);
    CHECK_EQ(lamp_shadow_near(20480), 20.0f);
    CHECK_NEAR(lamp_shadow_near(5), 4.9f, 1e-5f);
    for (const ShownLight& l : {spot(100, -50, 30, 1, 0.3f, 0.5f, 0.6f, 800), spot(0, 0, 0, 0.05f, -1, 0.02f, 1.2f, 3000), spot(5, 6, -400, 0, 0, 1, 0.3f, 500)}) {
        const Mat4 m = lamp_shadow_view(l);
        Vec3 right, up;
        light_picture_axes(l, right, up);
        for (const float deep : {11.0f, 90.0f, l.farDistance * 0.99f})
            for (const float a : {-0.9f, 0.0f, 0.6f})
                for (const float b : {-0.5f, 0.0f, 0.95f}) {
                    const float r = a * deep * light_picture_half(l), u = b * deep * light_picture_half(l);
                    const float p[3] = {l.pos[0] + l.dir[0] * deep + right.x * r + up.x * u, l.pos[1] + l.dir[1] * deep + right.y * r + up.y * u,
                                        l.pos[2] + l.dir[2] * deep + right.z * r + up.z * u};
                    float clip[4], uv[2];
                    for (int k = 0; k < 4; ++k) clip[k] = p[0] * m.m[k] + p[1] * m.m[4 + k] + p[2] * m.m[8 + k] + m.m[12 + k];
                    CHECK_NEAR(clip[3], deep, deep * 1e-3f);
                    light_picture_at(l, p, uv);
                    CHECK_NEAR(clip[0] / clip[3] * 0.5f + 0.5f, uv[0], 2e-3f);
                    CHECK_NEAR(0.5f - clip[1] / clip[3] * 0.5f, uv[1], 2e-3f);
                    const float n = lamp_shadow_near(l.farDistance), f = l.farDistance;
                    CHECK_NEAR(clip[2] / clip[3], f / (f - n) * (1 - n / deep), 2e-3f);
                }
    }
}

// A plate between a lamp and the ground: dark behind it, as bright as before beside it. What is at the lamp itself, its own
// body, does not put it out.
CM_TEST(world_lamp_shadows, a_thing_in_the_light_darkens_the_ground) {
    const Device d = warp();
    MapLights m;
    const ShownLight l = spot(0, 0, -400, 0, 0, 1, 0.8f, 900);
    place(m, l, 0x20);
    Lamps lamps(d, m);
    const MeshGPU small = plate(d, 25), wide = plate(d, 3000);
    const WorldCamera cam = above();
    lamps.begin(cam);
    CHECK(lamps.shadows.wanted());
    CHECK_EQ(lamps.cast(wide, {}), 1);
    const std::vector<float> plain = lamps.read(0, 0, 150);
    CHECK_NEAR(plain[static_cast<size_t>(kSide * kSide / 2 + kSide / 2) * 4], 500.0f / 900, 0.01f);

    lamps.begin(cam);
    CHECK_EQ(lamps.cast(small, {at_place(0, 0, -200)}), 1);   // its shadow: 50 to each side
    CHECK(lamps.shadows.shown());
    const std::vector<float> with = lamps.read(0, 0, 150);
    int dark = 0, light = 0;
    for (int y = 0; y < kSide; ++y)
        for (int x = 0; x < kSide; ++x) {
            const auto from = [](int i) { return std::abs(((static_cast<float>(i) + 0.5f) / kSide * 2 - 1) * 150); };
            const float off = std::max(from(x), from(y));
            const size_t at = static_cast<size_t>(y * kSide + x) * 4;
            if (off > 44 && off < 56) continue;   // its soft edge
            for (const size_t k : {size_t{0}, size_t{3}}) CHECK_NEAR(with[at + k], off < 50 ? 0.0f : plain[at + k], 2e-3f);   // light and shine
            ++(off < 50 ? dark : light);
        }
    CHECK(dark > 300);
    CHECK(light > 2000);
    // A frame that has no shadows of lamps.
    lamps.begin(cam, false);
    CHECK_FALSE(lamps.shadows.wanted());
    const std::vector<float> off = lamps.read(0, 0, 150);
    for (size_t i = 0; i < off.size(); ++i) CHECK_NEAR(off[i], plain[i], 1e-4f);

    // The ground itself is in the picture and stays lit, straight below and at the edge of the light.
    lamps.begin(cam);
    lamps.cast(wide, {at_place(0, 0, 0)});
    const std::vector<float> own = lamps.read(0, 0, 300);
    lamps.begin(cam, false);
    const std::vector<float> none = lamps.read(0, 0, 300);
    for (size_t i = 0; i < own.size(); ++i) CHECK_NEAR(own[i], none[i], 5e-3f);

    // The lamp's body: nearer than its near distance, and farther.
    lamps.begin(cam);
    lamps.cast(small, {at_place(0, 0, -400 + 9)});
    CHECK_NEAR(lamps.light(0, 0), 500.0f / 900, 0.01f);
    lamps.begin(cam);
    lamps.cast(small, {at_place(0, 0, -400 + 12)});
    CHECK_NEAR(lamps.light(0, 0), 0, 1e-3f);
}

CM_TEST(world_lamp_shadows, only_what_is_in_its_light_counts) {
    const Device d = warp();
    MapLights m;
    place(m, spot(0, 0, -400, 0, 0, 1, 0.5f, 900), 0x20);
    Lamps lamps(d, m);
    lamps.begin(above());
    const auto reaches = [&](float x, float z, float radius) {
        const float at[3] = {x, 0, z};
        return lamps.shadows.reaches(0, at, radius);
    };
    CHECK(reaches(0, 0, 20));
    CHECK(reaches(200, 0, 20));             // the light is 218 wide there
    CHECK_FALSE(reaches(300, 0, 20));       // beside it
    CHECK(reaches(300, 0, 100));
    CHECK_FALSE(reaches(0, -500, 20));      // behind the lamp
    CHECK_FALSE(reaches(0, 600, 20));       // past where it ends
    CHECK_FALSE(reaches(0, 0, 0.3f));       // less than a point of the picture
    CHECK_FALSE(lamps.shadows.reaches(1, above().pos, 1000));   // no such lamp
}

// A picture is kept for as long as what casts stands still.
CM_TEST(world_lamp_shadows, a_still_place_is_not_drawn_again) {
    const Device d = warp();
    MapLights m;
    place(m, spot(0, 0, -400, 0, 0, 1, 0.5f, 900), 0x20);
    place(m, spot(2000, 0, -400, 0, 0, 1, 0.5f, 900), 0x20);
    Lamps lamps(d, m);
    WorldCamera cam = above(1000);
    cam.pos[2] = -3000;
    const MeshGPU small = plate(d, 25);
    double now = 0;
    const auto frame = [&](const std::vector<Mat4>& at) {
        lamps.begin(cam, true, now += 0.05);
        return lamps.cast(small, at);
    };
    const Mat4 a = at_place(0, 0, -200), b = at_place(2000, 0, -200), aside = at_place(2060, 0, -200), away = at_place(1000, 0, 0);
    CHECK_EQ(frame({a, b}), 2);
    CHECK_EQ(frame({a, b}), 0);
    CHECK_EQ(frame({b, a}), 0);             // in another order
    CHECK_EQ(frame({b, a, away}), 0);       // in neither light
    CHECK_EQ(lamps.light(0, 0), 0.0f);      // the kept picture is still there
    CHECK_EQ(lamps.light(2000, 0), 0.0f);
    cam.pos[0] = 1010;
    CHECK_EQ(frame({a, b}), 0);             // the camera moved
    CHECK_EQ(frame({a, aside}), 1);         // one thing did
    CHECK_EQ(lamps.light(0, 0), 0.0f);
    CHECK(lamps.light(2000, 0) > 0.4f);
    CHECK_EQ(frame({a, aside, b}), 1);      // one arrived
    CHECK_EQ(frame({a}), 1);                // and both went
    CHECK_EQ(frame({a}), 0);
}

// While things move by themselves one lamp a frame is looked at, and a new one at once.
CM_TEST(world_lamp_shadows, lamps_take_turns_while_things_move) {
    const Device d = warp();
    MapLights m;
    for (const float x : {0.0f, 1000.0f, 2000.0f}) place(m, spot(x, 0, -400, 0, 0, 1, 0.5f, 900), 0x20);
    Lamps lamps(d, m);
    WorldCamera cam = above(1000);
    cam.pos[2] = -3000;
    const MeshGPU small = plate(d, 25);
    double now = 0;
    float at = 0;
    const auto frame = [&](bool more) {
        lamps.begin(cam, true, now += 0.05, more);
        CHECK_EQ(lamps.shadows.lamps(), 3);
        at += 1;
        return lamps.cast(small, {at_place(at, 0, -200), at_place(1000 + at, 0, -200), at_place(2000 + at, 0, -200)});
    };
    CHECK_EQ(frame(true), 3);
    for (int i = 0; i < 3; ++i) CHECK_EQ(frame(true), 1);
    at = 100;                                                              // out of the way
    CHECK_EQ(frame(true), 1);
    const auto lit = [&] { return (lamps.light(0, 0) > 0.4f) + (lamps.light(1000, 0) > 0.4f) + (lamps.light(2000, 0) > 0.4f); };
    CHECK_EQ(lit(), 1);
    CHECK_EQ(frame(true), 1);
    CHECK_EQ(lit(), 2);
    CHECK_EQ(frame(true), 1);
    CHECK_EQ(lit(), 3);
    CHECK_EQ(frame(false), 3);                                             // nothing says that a frame follows
}

// The best three that are in view have a shadow, and only of the kind that is drawn live.
CM_TEST(world_lamp_shadows, three_are_the_most) {
    const Device d = warp();
    MapLights m;
    const float at[] = {900, 300, -200, 700, 0};
    for (const float x : at) place(m, spot(x, 0, -400, 0, 0, 1, 0.5f, 900), 0x20);
    place(m, spot(50, 0, -400, 0, 0, 1, 0.5f, 900), 0);          // one that throws none
    place(m, spot(9000, 0, -400, 0, 0, 1, 0.5f, 900), 0x20);     // one out of view
    {
        Lamps lamps(d, m);
        lamps.begin(above());
        CHECK_EQ(lamps.lights.shown(), 6);
        CHECK((lamps_of(lamps.lights) == std::vector<int>{4, 2, 1}));
        CHECK_EQ(lamps.lights.shades()[0].strength, 1.0f);
        // When a better one pushes one out, it goes and comes in five seconds, and the others keep their places.
        const WorldCamera there = above(450);
        lamps.begin(there, true, 0.1);
        CHECK((lamps_of(lamps.lights) == std::vector<int>{4, 2, 1}));
        CHECK(lamps.lights.fading());
        double now = 0.1;
        for (int i = 0; i < 25; ++i) lamps.begin(there, true, now += 0.1);
        CHECK_EQ(lamps.lights.shades()[1].lamp, 2);
        CHECK_NEAR(lamps.lights.shades()[1].strength, 0.5f, 0.05f);
        for (int i = 0; i < 80; ++i) lamps.begin(there, true, now += 0.1);
        CHECK((lamps_of(lamps.lights) == std::vector<int>{4, 3, 1}));
        CHECK_EQ(lamps.lights.shades()[1].strength, 1.0f);
        CHECK_FALSE(lamps.lights.fading());
        // Without shadows nobody has one.
        lamps.begin(there, false, now);
        CHECK((lamps_of(lamps.lights) == std::vector<int>{-1, -1, -1}));
    }
    // The kind that only shows a picture of the map file takes a place, and has no shadow without that picture.
    MapLights kinds;
    place(kinds, spot(0, 0, -400, 0, 0, 1, 0.5f, 900), 0x40);
    place(kinds, spot(100, 0, -400, 0, 0, 1, 0.5f, 900), 0x60);
    place(kinds, spot(200, 0, -400, 0, 0, 1, 0.5f, 900), 0x40);
    kinds.lights[4].shadowFile = kinds.lights[5].shadowFile = 77;
    place(kinds, spot(300, 0, -400, 0, 0, 1, 0.5f, 900), 0x20);
    Lamps lamps(d, kinds);
    lamps.begin(above());
    CHECK_EQ(lamps.lights.shadow_lamps().size(), size_t{3});
    CHECK((lamps_of(lamps.lights) == std::vector<int>{1, 2, -1}));
}

// ---- in the view -------------------------------------------------------------

namespace {

constexpr int W = 160, H = 120;

struct Window {
    HWND h = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, W, H, nullptr, nullptr, nullptr, nullptr);
    ~Window() { if (h) DestroyWindow(h); }
};
std::vector<uint8_t> dxbc(const std::string& src, const char* entry, const char* target) {
    ComPtr<ID3DBlob> b, err;
    if (FAILED(D3DCompile(src.data(), src.size(), "test", nullptr, nullptr, entry, target, 0, 0, &b, &err))) return {};
    const auto* p = static_cast<const uint8_t*>(b->GetBufferPointer());
    return {p, p + b->GetBufferSize()};
}
/// A material that shows the light buffer.
std::shared_ptr<const ModelPreview> lit_material() {
    auto g = std::make_shared<ModelPreview>();
    GameMaterial m;
    m.index = 0;
    m.ok = true;
    m.vsDXBC = dxbc("cbuffer U : register(b0) { float4x4 WorldViewProjection; };\n"
                    "float4 VSMain(float3 p : POSITION) : SV_Position { return mul(float4(p, 1.0), WorldViewProjection); }\n",
                    "VSMain", "vs_5_0");
    m.vsUniforms = {{"WorldViewProjection", 4, 0, 0, 4}};
    m.psDXBC = dxbc("Texture2D t0 : register(t0);\n"
                    "float4 PSMain(float4 p : SV_Position) : SV_Target { return float4(t0.Load(int3(p.xy, 0)).rgb, 1); }\n",
                    "PSMain", "ps_5_0");
    GameSamplerCPU s;
    s.global = 1;
    s.engineRole = 34;
    m.samplers = {s};
    g->gameMaterials.push_back(std::move(m));
    return g;
}
/// A wall of 200 units that looks to the east.
std::shared_ptr<const ModelPreview> wall() {
    auto mp = std::make_shared<ModelPreview>();
    ModelMeshCPU m;
    for (int c = 0; c < 4; ++c) {
        GVertex v{};
        v.py = c & 1 ? 100.0f : -100.0f;
        v.pz = c & 2 ? 100.0f : -100.0f;
        v.nx = 1;
        m.vertices.push_back(v);
    }
    m.indices = {0, 1, 2, 1, 3, 2, 0, 2, 1, 1, 2, 3};
    m.vertexCount = 4;
    mp->meshes.push_back(std::move(m));
    mp->materials.resize(1);
    mp->radius = 142;
    return mp;
}
castlemist::world::PropInstance placed(float x, float y, float z, float scale) {
    castlemist::world::PropInstance p;
    p.model = 0;
    p.world[0] = p.world[5] = p.world[10] = scale;
    p.world[15] = 1;
    p.world[12] = x; p.world[13] = y; p.world[14] = z;
    return p;
}
/// The wall 300 units before the camera, a lamp aside that shines on its middle, and a post half way.
void show(WorldView& v, const WorldCamera& cam, uint32_t flags, bool materials) {
    castlemist::world::WorldScene s;
    s.models.push_back({9001});
    s.props = {placed(-300, 0, 0, 1), placed(-200, 60, 0, 0.1f)};
    place(s.environment.lights, spot(-100, 120, 0, -200, -120, 0, 0.7f, 900), flags);
    for (auto& l : s.environment.lights.lights) l.intensity = -0.7f;   // so weak that the wall is not all white
    v.set_world(s);
    v.add_models({{0u, wall()}});
    v.set_shading(WorldShading::InGame);
    if (materials) v.add_game_materials({{0u, lit_material()}});
    v.prepare_shader(cam, 0);
}
std::vector<uint8_t> shot(WorldView& v, const WorldCamera& cam, uint32_t steps) {
    WorldMaterialSettings m = v.material_settings();
    m.picture = PictureLook::High;
    m.stepsOff = ~steps;
    v.set_material_settings(m);
    std::vector<uint8_t> px;
    v.render(cam);
    CHECK(v.read_pixels(px));
    return px;
}
int green(const std::vector<uint8_t>& px, int x, int y) { return px[static_cast<size_t>(y * W + x) * 4 + 1]; }

} // namespace

CM_TEST(world_lamp_shadows, a_post_before_a_lamp_darkens_the_wall) {
    Window wnd;
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd.h);
    v.set_effects(true);
    v.set_shadows(true);
    WorldCamera cam;
    cam.fwd[0] = -1; cam.fwd[1] = cam.fwd[2] = 0;
    cam.farDist = 5000;
    for (const bool materials : {true, false}) {   // on the game's shaders, and without them
        show(v, cam, 0, materials);
        const std::vector<uint8_t> plain = shot(v, cam, kStepLamps);   // a lamp without the flags
        CHECK_EQ(v.stats().lightsShown, 1);
        CHECK_EQ(v.stats().lampShadows, 0);
        CHECK_EQ(v.stats().pictureSteps, 0u);
        show(v, cam, 0x40, materials);
        CHECK(shot(v, cam, kStepLamps) == plain);
        show(v, cam, 0x20, materials);
        CHECK(shot(v, cam, 0) == plain);                               // the step is off
        const std::vector<uint8_t> with = shot(v, cam, kStepLamps);
        CHECK_EQ(v.stats().lampShadows, 1);
        CHECK_EQ(v.stats().lampCasters, 2);
        CHECK_EQ(v.stats().pictureSteps, static_cast<uint32_t>(kStepLamps));
        if (materials) {   // a wall without a picture takes no light of lamps
            CHECK(green(plain, W / 2, H / 2) < 250);
            CHECK(green(with, W / 2, H / 2) < green(plain, W / 2, H / 2) - 15);
        }
        for (const int side : {-1, 1}) CHECK_NEAR(green(with, W / 2, H / 2 + side * 25), green(plain, W / 2, H / 2 + side * 25), 1.0f);
        // Nothing moves: the picture stays, also when the camera goes a step.
        v.render(cam);
        CHECK_EQ(v.stats().lampPictures, 0);
        CHECK_EQ(v.stats().lampDraws, 0);
        cam.pos[1] = 5;
        v.render(cam);
        CHECK_EQ(v.stats().lampPictures, 0);
        cam.pos[1] = 0;
        // "Shadows" off, Effects off and the other looks have none.
        v.set_shadows(false);
        CHECK(shot(v, cam, kStepLamps) == plain);
        v.set_shadows(true);
        v.set_effects(false);
        v.render(cam);
        CHECK_EQ(v.stats().lampShadows, 0);
        v.set_effects(true);
        for (const WorldShading look : {WorldShading::Materials, WorldShading::Shader}) {
            v.set_shading(look);
            v.render(cam);
            CHECK_EQ(v.stats().lampShadows, 0);
        }
        v.set_shading(WorldShading::InGame);
    }
}
