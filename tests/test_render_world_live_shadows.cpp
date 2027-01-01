/// @file
/// @brief The sun's live shadows (src/render/world_live_shadows.h): what each picture covers and where it counts, that the
///        shader says what the rule says, and what the Map window's view makes of a thing between a wall and the sun.

#include "test_framework.h"
#include "render_view_device.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/render/cine_view.h"
#include "castlemist/render/world_prep.h"
#include "castlemist/render/world_view.h"
#include "castlemist/world/world_scene.h"
#include "world_actors.h"
#include "world_camera.h"
#include "world_live_shadows.h"
#include "world_shadows_hlsl.h"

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

namespace {

constexpr float kSuns[][3] = {{-0.469f, -0.606f, -0.643f}, {0.1f, 0.98f, -0.17f}, {0, 0, -1}, {0.7f, 0.1f, -0.2f}};

/// At (x, y, z) in map space, looking along @p yaw and @p pitch down.
WorldCamera look(float x, float y, float z, float yaw = 0, float pitch = 0) {
    WorldCamera c;
    c.pos[0] = x; c.pos[1] = y; c.pos[2] = z;
    c.fwd[0] = std::cos(yaw) * std::cos(pitch); c.fwd[1] = std::sin(yaw) * std::cos(pitch); c.fwd[2] = std::sin(pitch);
    c.up[0] = std::cos(yaw) * std::sin(pitch); c.up[1] = std::sin(yaw) * std::sin(pitch); c.up[2] = -std::cos(pitch);
    c.fovY = 0.9f;
    c.farDist = 60000;
    return c;
}
double at(const float (&a)[4], const float p[3]) {
    return static_cast<double>(a[0]) * p[0] + static_cast<double>(a[1]) * p[1] + static_cast<double>(a[2]) * p[2] + a[3];
}
/// How much the first picture, the second and the baked one count for.
std::array<float, 3> weights(const LiveCascade (&c)[kLiveCascades], const float sun[3], const float cam[3], const float p[3]) {
    const LiveShare s = live_share(c, sun, cam, p);
    if (s.cascade < 0) return {0, 0, 1};
    return s.cascade == 0 ? std::array<float, 3>{s.share, 1 - s.share, 0} : std::array<float, 3>{0, s.share, 1 - s.share};
}

} // namespace

CM_TEST(world_live_shadows, the_view_is_split_between_even_and_growing_steps) {
    CHECK_NEAR(live_split(10, 5000, 0, 2), 10, 1e-3f);
    CHECK_NEAR(live_split(10, 5000, 2, 2), 5000, 0.1f);
    CHECK_NEAR(live_split(10, 5000, 1, 2), 0.5f * 2505 + 0.5f * std::sqrt(50000.0f), 0.1f);
    // The smallest ball: through the corners of both ends, or around the far end when that is wide.
    float r = 0;
    const float mid = live_ball(100, 200, 0.5f, r);
    CHECK_NEAR(std::hypot(200 - mid, 100), r, 0.01f);
    CHECK_NEAR(std::hypot(mid - 100, 50), r, 0.01f);
    CHECK_EQ(live_ball(10, 5000, 1.2f, r), 5000.0f);
    CHECK_NEAR(r, 6000, 0.5f);
}

// Nothing crawls: however the camera moves, a place stays at the same spot between the points of a picture.
CM_TEST(world_live_shadows, the_box_moves_in_whole_points) {
    for (const auto& sun : kSuns) {
        LiveCascade first[kLiveCascades];
        live_cascades(look(1200, -3400, -500), 16 / 9.0f, sun, first);
        const float place[3] = {1500, -3300, -250};
        for (int n = 1; n < 40; ++n) {
            LiveCascade c[kLiveCascades];
            live_cascades(look(1200 + 1.37f * n, -3400 + 0.61f * n, -500 - 0.33f * n, 0.21f * n, 0.05f * (n % 9)), 16 / 9.0f, sun, c);
            for (int k = 0; k < kLiveCascades; ++k) {
                CHECK_NEAR(c[k].radius, first[k].radius, first[k].radius * 1e-5f);   // however it turns
                for (const auto& axis : {&LiveCascade::u, &LiveCascade::v}) {
                    const double moved = (at(c[k].*axis, place) - at(first[k].*axis, place)) * kLiveSize;
                    CHECK_NEAR(moved, std::round(moved), 0.03);
                }
            }
        }
    }
}

CM_TEST(world_live_shadows, the_box_holds_its_piece_of_the_view) {
    for (const auto& sun : kSuns) {
        const WorldCamera cam = look(-20000, 31000, -900, 0.7f, 0.3f);
        LiveCascade c[kLiveCascades];
        live_cascades(cam, 1.5f, sun, c);
        CHECK_NEAR(c[1].far_to, kLiveReach, 1.0f);
        CHECK_EQ(c[0].slack, kLiveSlack);
        CHECK_NEAR(c[1].slack, kLiveSlack * c[1].far_to / c[0].far_to, 1e-7f);
        for (int x : {0, 299})
            for (int y : {0, 199})
                for (int k = 0; k < kLiveCascades; ++k) {
                    float o[3], way[3];
                    world_camera_ray(cam, 300, 200, x, y, o, way);
                    const float t = 0.99f * c[k].far_to / (way[0] * cam.fwd[0] + way[1] * cam.fwd[1] + way[2] * cam.fwd[2]);
                    const float p[3] = {o[0] + way[0] * t, o[1] + way[1] * t, o[2] + way[2] * t};
                    for (const double v : {at(c[k].u, p), at(c[k].v, p), at(c[k].w, p)}) CHECK(v > -0.002 && v < 1.002);
                    // Toward the sun is nearer to it, and the matrix says the same place.
                    const float up[3] = {p[0] + sun[0] * 50, p[1] + sun[1] * 50, p[2] + sun[2] * 50};
                    CHECK(at(c[k].w, up) < at(c[k].w, p));
                    float clip[2] = {c[k].viewProj.m[12], c[k].viewProj.m[13]};
                    for (int a = 0; a < 3; ++a)
                        for (int b = 0; b < 2; ++b) clip[b] += p[a] * c[k].viewProj.m[a * 4 + b];
                    CHECK_NEAR(clip[0] * 0.5f + 0.5f, at(c[k].u, p), 1e-4);
                    CHECK_NEAR(0.5f - clip[1] * 0.5f, at(c[k].v, p), 1e-4);
                }
    }
}

// From the camera outward: the first picture, the second, then the baked shadow, and never a jump.
CM_TEST(world_live_shadows, one_goes_over_into_the_next_without_a_jump) {
    for (const auto& sun : kSuns)
        for (const float pitch : {0.0f, 0.4f, 1.2f}) {
            const WorldCamera cam = look(300, 200, -400, 0.4f, pitch);
            LiveCascade c[kLiveCascades];
            live_cascades(cam, 16 / 9.0f, sun, c);
            // Toward the sun there is no end: a look along it never leaves the first.
            const float along = std::abs(cam.fwd[0] * sun[0] + cam.fwd[1] * sun[1] + cam.fwd[2] * sun[2]) / std::hypot(sun[0], sun[1], sun[2]);
            const float ends = 14000 / std::sqrt(std::max(1 - along * along, 1e-4f));
            std::array<float, 3> last = {1, 0, 0};   // all of it is the first's from where the view begins
            for (float t = world_camera_near(cam.farDist); t < ends; t += 1) {
                const float p[3] = {cam.pos[0] + cam.fwd[0] * t, cam.pos[1] + cam.fwd[1] * t, cam.pos[2] + cam.fwd[2] * t};
                const std::array<float, 3> now = weights(c, sun, cam.pos, p);
                CHECK_NEAR(now[0] + now[1] + now[2], 1, 1e-5f);
                for (int k = 0; k < 3; ++k) CHECK_NEAR(now[k], last[k], 0.01f);
                CHECK(now[2] >= last[2] - 1e-5f);   // the baked one only comes
                last = now;
            }
            CHECK_EQ(last[2], 1.0f);
        }
}

namespace {

constexpr int kSide = 128;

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

/// What the world shaders' worldSun gives on the ground z = 0, over a square of 2 * @p half units around (x, y).
struct Ground {
    explicit Ground(const Device& on) : d(on) {
        const std::string src = std::string(CM_WORLD_SHADOWS_HLSL) +
                                "cbuffer B : register(b0) { float4 uAt; };\n"
                                "float4 VSMain(uint i : SV_VertexID) : SV_Position { return float4(i == 2 ? 3 : -1, i == 1 ? 3 : -1, 0, 1); }\n"
                                "float4 PSMain(float4 p : SV_Position) : SV_Target {\n"
                                "    float3 P = float3(uAt.xy + (p.xy / 128.0 * 2 - 1) * uAt.w, uAt.z);\n"
                                "    return float4(worldSun(P), liveSun(P), 0);\n}\n";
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
    }
    /// Four floats a place: worldSun, liveSun's two, 0.
    std::vector<float> read(float x, float y, float half, float z = 0) {
        const auto cb = buffer(d, std::vector<float>{x, y, z, half}, D3D11_BIND_CONSTANT_BUFFER);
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
    static float place(float middle, float half, int i) { return middle + ((static_cast<float>(i) + 0.5f) / kSide * 2 - 1) * half; }

    Device d;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11Texture2D> target, staging;
    ComPtr<ID3D11RenderTargetView> rtv;
};

} // namespace

// A plate over the ground, near and far, still and moved: its shadow is where the sun puts it, whole there and nothing beside.
CM_TEST(world_live_shadows, the_shadow_goes_with_what_casts_it) {
    const Device d = warp();
    Ground ground(d);
    const TextureCache textures;
    const MeshGPU small = plate(d, 60), wide = plate(d, 30000);
    const WorldCamera cam = look(0, 0, -200);
    WorldLiveShadows live;
    double clock = 0;
    for (const auto& sun : {kSuns[0], kSuns[2]})
        for (const float influence : {0.0f, -0.4f}) {
            for (const std::array<float, 2> to : {std::array{400.0f, 0.0f}, std::array{400.0f, 37.0f}, std::array{2800.0f, -300.0f}}) {
                const float height = 90;
                const Mat4 where = at_place(to[0] + sun[0] / -sun[2] * height, to[1] + sun[1] / -sun[2] * height, -height);
                const auto draw = [&](bool on) {
                    live.begin({.dev = d.dev.Get(), .ctx = d.ctx.Get(), .cam = &cam, .w = 16, .h = 9, .on = on,
                                .sun = {sun[0], sun[1], sun[2]}, .influence = influence, .clock = clock += 0.1, .every = true});
                    CHECK_EQ(live.wanted(), on);
                    if (!on) return;
                    for (int k = 0; k < kLiveCascades; ++k) {
                        CHECK_EQ(live.reaches(k, &where.m[12], small.radius), k == 1 || to[0] < 1000);
                        CHECK_FALSE(live.reaches(k, &where.m[12], live.cascade(k).point() * 0.4f));   // less than one point
                        live.add(k, ShadowCaster{.mesh = &small, .world = &where});
                        live.add(k, ShadowGround{wide.vb.Get(), wide.ib.Get(), wide.stride, 6});   // the ground does not darken itself
                    }
                    CHECK_EQ(live.size(), size_t{4});
                    CHECK_EQ(live.draw(d.ctx.Get(), textures, nullptr), 4);
                    CHECK(live.shown());
                };
                draw(true);
                const std::vector<float> px = ground.read(to[0], to[1], 150);
                int dark = 0, light = 0;
                for (int y = 0; y < kSide; ++y)
                    for (int x = 0; x < kSide; ++x) {
                        const float off = std::max(std::abs(Ground::place(0, 150, x)), std::abs(Ground::place(0, 150, y)));
                        const float* got = &px[static_cast<size_t>(y * kSide + x) * 4];
                        const float p[3] = {Ground::place(to[0], 150, x), Ground::place(to[1], 150, y), 0};
                        LiveCascade c[kLiveCascades];
                        for (int k = 0; k < kLiveCascades; ++k) c[k] = live.cascade(k);
                        CHECK_NEAR(got[2], weights(c, sun, cam.pos, p)[2], 2e-3f);   // the rule of the CPU
                        if (off > 38 && off < 82) continue;   // its soft edge, wide in the far picture under a low sun
                        const float left = off < 60 ? got[2] : 1.0f;   // the rest is the baked picture's, and there is none
                        CHECK_NEAR(got[1] + got[2], left, 5e-3f);
                        CHECK_NEAR(got[0], 1 - (1 - left) * (1 + influence), 5e-3f);
                        ++(off < 60 ? dark : light);
                    }
                CHECK(dark > 900);
                CHECK(light > 1000);
                draw(false);
                for (const float v : ground.read(to[0], to[1], 150)) CHECK(v == 1 || v == 0);
            }
        }
    // The hour has no shadows, or no sun.
    live.begin({.dev = d.dev.Get(), .ctx = d.ctx.Get(), .cam = &cam, .on = true, .sun = {0, 0, -1}, .influence = -1});
    CHECK_FALSE(live.wanted());
    live.begin({.dev = d.dev.Get(), .ctx = d.ctx.Get(), .cam = &cam, .on = true});
    CHECK_FALSE(live.wanted());
}

// While frames follow each other the far picture is drawn every other time, and what is in it stays where it is.
CM_TEST(world_live_shadows, the_far_picture_rests_every_other_frame) {
    const Device d = warp();
    Ground ground(d);
    const TextureCache textures;
    const MeshGPU small = plate(d, 60);
    const Mat4 where = at_place(3000, 0, -50);
    const float sun[3] = {0, 0, -1};
    WorldLiveShadows live;
    const auto frame = [&](const WorldCamera& cam, double clock, bool every = false) {
        const bool whole = live.begin({.dev = d.dev.Get(), .ctx = d.ctx.Get(), .cam = &cam, .w = 16, .h = 9, .on = true,
                                       .sun = {0, 0, -1}, .clock = clock, .every = every});
        CHECK(live.draws(0));
        CHECK_EQ(live.draws(1), whole);
        for (int k = 0; k < kLiveCascades; ++k)
            if (live.draws(k) && live.reaches(k, &where.m[12], small.radius)) live.add(k, ShadowCaster{.mesh = &small, .world = &where});
        live.draw(d.ctx.Get(), textures, nullptr);
        CHECK(ground.read(3000, 0, 10)[1] < 0.01f);
        CHECK(ground.read(3000, 200, 10)[1] > 0.5f);
        return whole;
    };
    CHECK(frame(look(0, 0, -200), 0));
    CHECK_FALSE(frame(look(3, 0, -200), 1));
    CHECK(frame(look(6, 0, -200), 2));
    CHECK_FALSE(frame(look(9, 0, -200), 3));
    CHECK(frame(look(9, 0, -200), 3));              // nothing says that another frame follows
    CHECK(frame(look(400, 0, -200), 4));            // a jump
    CHECK_FALSE(frame(look(403, 0, -200), 5));
    CHECK(frame(look(406, 0, -200), 6, true));
    CHECK(frame(look(409, 0, -200), 7, true));
}

// A posed copy casts where its bones put it, beside one that stands as it was made.
CM_TEST(world_live_shadows, a_pose_moves_the_shadow) {
    const Device d = warp();
    Ground ground(d);
    const TextureCache textures;
    MeshGPU m = plate(d, 40);
    std::vector<SkinVtx> skin(4);
    for (SkinVtx& v : skin) v = SkinVtx{}, v.bone[0] = 1, v.weight[0] = 255;
    m.vbSkin = buffer(d, skin, D3D11_BIND_VERTEX_BUFFER);
    const WorldCamera cam = look(0, 0, -200);
    const Mat4 where = at_place(400, 0, -50);
    WorldLiveShadows live;
    const auto lit = [&](const std::vector<const std::vector<float>*>& poses) {
        live.begin({.dev = d.dev.Get(), .ctx = d.ctx.Get(), .cam = &cam, .w = 16, .h = 9, .on = true, .sun = {0, 0, -1}, .every = true});
        for (const std::vector<float>* p : poses) live.add(0, ShadowCaster{.mesh = &m, .world = &where, .pose = p});
        live.draw(d.ctx.Get(), textures, nullptr);
        return std::array<bool, 2>{ground.read(400, 0, 10)[1] > 0.5f, ground.read(400, 200, 10)[1] > 0.5f};
    };
    std::vector<float> pose(32, 0.0f);   // the first bone rests, the second is moved
    for (size_t b = 0; b < 2; ++b)
        for (size_t k = 0; k < 4; ++k) pose[b * 16 + k * 5] = 1;
    const std::vector<float> rest = pose;
    pose[16 + 13] = 200;
    CHECK((lit({nullptr}) == std::array{false, true}));
    CHECK((lit({&rest}) == std::array{false, true}));
    CHECK((lit({&pose}) == std::array{true, false}));
    CHECK((lit({nullptr, &pose, &rest}) == std::array{false, false}));
    CHECK((lit({}) == std::array{true, true}));
}

// ---- in the view -------------------------------------------------------------

namespace {

constexpr int W = 160, H = 120;
constexpr uint32_t kOwn = kStepLive | kStepTouch;
constexpr uint32_t kOthers = kStepCorners | kStepLift | kStepShine | kStepRays | kStepEdges | kStepEye;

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
/// A wall of 200 units that looks to the east, where the sun is too.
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
castlemist::world::PropInstance placed(float x, float y, float z, float scale, uint32_t flags = 0) {
    castlemist::world::PropInstance p;
    p.model = 0;
    p.world[0] = p.world[5] = p.world[10] = scale;
    p.world[15] = 1;
    p.world[12] = x; p.world[13] = y; p.world[14] = z;
    p.flags = flags;
    return p;
}
/// The wall 300 units before the camera and @p small before it.
void show(WorldView& v, const WorldCamera& cam, const castlemist::world::PropInstance& small, bool materials = true) {
    castlemist::world::WorldScene s;
    s.models.push_back({9001});
    s.props = {placed(-300, 0, 0, 1), small};
    v.set_world(s);
    v.add_models({{0u, wall()}});
    v.set_shading(WorldShading::InGame);
    if (materials) v.add_game_materials({{0u, lit_material()}});
    v.prepare_shader(cam, 0);
}
void choose(WorldView& v, PictureLook look, uint32_t off = 0) {
    WorldMaterialSettings m = v.material_settings();
    m.picture = look;
    m.stepsOff = off;
    v.set_material_settings(m);
}
std::vector<uint8_t> shot(WorldView& v, const WorldCamera& cam) {
    std::vector<uint8_t> px;
    v.render(cam);
    CHECK(v.read_pixels(px));
    return px;
}
float green(const std::vector<uint8_t>& px, int x, int y) { return px[static_cast<size_t>(y * W + x) * 4 + 1]; }
WorldCamera eye() {
    WorldCamera c;
    c.fwd[0] = -1; c.fwd[1] = c.fwd[2] = 0;
    c.farDist = 5000;
    return c;
}
/// So that its shadow falls on the middle of the wall: the view's own sun, without a map's, comes from there.
castlemist::world::PropInstance before_the_middle(float along = 100, uint32_t flags = 0, float scale = 0.2f) {
    return placed(-300 + 0.45f * along, 0.8f * along, -0.4f * along, scale, flags);
}

} // namespace

CM_TEST(world_live_shadows, a_thing_before_a_wall_darkens_it) {
    Window wnd;
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd.h);
    const WorldCamera cam = eye();
    for (const bool materials : {true, false}) {   // on the game's shaders, and without them
        show(v, cam, before_the_middle(), materials);
        choose(v, PictureLook::High, kOthers);
        const std::vector<uint8_t> off = shot(v, cam);   // "Shadows" is off
        CHECK_EQ(v.stats().liveDraws, 0);
        CHECK_EQ(v.stats().pictureSteps, 0u);
        v.set_shadows(true);
        choose(v, PictureLook::Low);
        CHECK(shot(v, cam) == off);                      // Picture Low: not one pixel is another
        CHECK_EQ(v.stats().liveDraws, 0);
        choose(v, PictureLook::High, kOthers | kOwn);
        CHECK(shot(v, cam) == off);

        choose(v, PictureLook::High, kOthers | kStepTouch);
        const std::vector<uint8_t> on = shot(v, cam);
        CHECK(v.stats().liveDraws > 0);
        CHECK(v.stats().liveCasters > 0);
        if (!materials) continue;   // a wall without a picture takes no shadow, the baked one neither
        CHECK(green(on, W / 2, H / 2) < green(off, W / 2, H / 2) - 40);
        CHECK_NEAR(green(on, W / 2 + 20, H / 2 + 20), green(off, W / 2 + 20, H / 2 + 20), 1.0f);

        // It goes with the thing.
        show(v, cam, placed(-250, 60, 60, 0.2f), materials);
        const std::vector<uint8_t> moved = shot(v, cam);
        CHECK_NEAR(green(moved, W / 2, H / 2), green(off, W / 2, H / 2), 1.0f);
        // A thing whose file says so casts none.
        show(v, cam, before_the_middle(100, 0x800), materials);
        CHECK_NEAR(green(shot(v, cam), W / 2, H / 2), green(off, W / 2, H / 2), 1.0f);
        v.set_shadows(false);
        for (const WorldShading look : {WorldShading::Geometry, WorldShading::Materials, WorldShading::Shader}) {
            v.set_shading(look);
            const std::vector<uint8_t> plain = shot(v, cam);
            v.set_shadows(true);
            CHECK(shot(v, cam) == plain);
            CHECK_EQ(v.stats().liveDraws, 0);
            v.set_shadows(false);
        }
    }
}

// Close behind a thing, where the live pictures still call a place lit, the last steps toward the light find it.
CM_TEST(world_live_shadows, what_touches_the_wall_darkens_it_beside_itself) {
    Window wnd;
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd.h);
    WorldCamera cam = eye();
    cam.pos[0] = -270;
    show(v, cam, before_the_middle(4, 0, 0.03f));
    v.set_shadows(true);
    choose(v, PictureLook::High, kOthers | kStepTouch);
    const std::vector<uint8_t> live = shot(v, cam);
    choose(v, PictureLook::High, kOthers);
    const std::vector<uint8_t> both = shot(v, cam);
    CHECK_EQ(v.stats().pictureSteps, kOwn);
    int darker = 0, brighter = 0;
    for (size_t i = 1; i < std::min(live.size(), both.size()); i += 4) {
        darker += both[i] + 8 < live[i];
        brighter += both[i] > live[i] + 1;
    }
    CHECK(darker > 0);
    CHECK_EQ(brighter, 0);
}

// Whoever stands or walks on the map casts one too, and stands in the shadow of the rest.
CM_TEST(world_live_shadows, an_actor_casts_and_takes_shadows) {
    const Device d = warp();
    WorldView v;
    CHECK(v.create_offscreen(d.dev.Get(), d.ctx.Get(), W, H));
    const WorldCamera cam = eye();
    show(v, cam, placed(-300, 0, 3000, 0.2f));
    choose(v, PictureLook::High, kOthers | kStepTouch);
    ActorPart part;
    part.model = *wall();
    v.add_actor(0, {part}, lit_material());
    const auto picture = [&](const castlemist::world::PropInstance& at, bool shadows, float opacity = 1) {
        CineActorDraw a;
        a.model = 0;
        a.world = {at.world[0], 0, 0, 0, 0, at.world[5], 0, 0, 0, 0, at.world[10], 0, at.world[12], at.world[13], at.world[14], 1};
        a.opacity = opacity;
        v.actors().show({a});
        v.set_shadows(shadows);
        v.render(cam);
        ComPtr<ID3D11Texture2D> copy;
        D3D11_TEXTURE2D_DESC td;
        v.target()->GetDesc(&td);
        td.BindFlags = 0; td.MiscFlags = 0; td.Usage = D3D11_USAGE_STAGING; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        CHECK(SUCCEEDED(d.dev->CreateTexture2D(&td, nullptr, &copy)));
        d.ctx->CopyResource(copy.Get(), v.target());
        std::vector<uint8_t> px;
        D3D11_MAPPED_SUBRESOURCE ms;
        CHECK(SUCCEEDED(d.ctx->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &ms)));
        for (size_t y = 0; y < static_cast<size_t>(H); ++y) {
            const auto* row = static_cast<const uint8_t*>(ms.pData) + y * ms.RowPitch;
            px.insert(px.end(), row, row + W * 4);
        }
        d.ctx->Unmap(copy.Get(), 0);
        return px;
    };
    picture(before_the_middle(), true);
    CHECK_EQ(v.actor_state(0), 1);
    const std::vector<uint8_t> off = picture(before_the_middle(), false), on = picture(before_the_middle(), true);
    CHECK(green(on, W / 2, H / 2) < green(off, W / 2, H / 2) - 40);
    CHECK_NEAR(green(on, W / 2 + 20, H / 2 + 20), green(off, W / 2 + 20, H / 2 + 20), 1.0f);
    // It walks on, and the shadow with it.
    CHECK_NEAR(green(picture(placed(-250, 60, 60, 0.2f), true), W / 2, H / 2), green(off, W / 2, H / 2), 1.0f);
    // Now a thing of the map stands between it and the sun: the actor, before the wall, is the darker one.
    show(v, cam, placed(-200 + 0.45f * 60, 0.8f * 60, -0.4f * 60, 0.1f));
    for (const float opacity : {1.0f, 0.9f}) {
        const std::vector<uint8_t> bright = picture(placed(-200, 0, 0, 0.3f), false, opacity), dark = picture(placed(-200, 0, 0, 0.3f), true, opacity);
        CHECK(green(dark, W / 2, H / 2) < green(bright, W / 2, H / 2) - 30);
    }
}

// What the window showed before it leaves no trace in a kept picture.
CM_TEST(world_live_shadows, a_kept_picture_does_not_hang_on_time) {
    Window wnd;
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd.h);
    const WorldCamera cam = eye();
    WorldCamera away = cam;
    away.pos[1] = 3000;
    show(v, cam, before_the_middle());
    v.set_shadows(true);
    choose(v, PictureLook::High);
    v.set_time(0);
    const std::vector<uint8_t> a = shot(v, cam);
    for (int k = 0; k < 5; ++k) {
        v.set_time(0.1 * k);
        v.render(k % 2 ? cam : away);
    }
    v.set_time(1);
    CHECK(shot(v, cam) == a);
}

// A cutscene, in the In-game look: a figure on the plain floor, lit from the viewer, darkens the floor behind it. The next
// shot has nothing of it, near or far, and the other looks have none at all.
CM_TEST(world_live_shadows, a_figure_in_a_cutscene_darkens_the_floor) {
    CineView v;
    if (!v.create()) SKIP_NO_DEVICE("no Direct3D 11 device");
    const std::shared_ptr<const ModelPreview> m = wall();
    CineActorDraw a;
    int models[2];   // one on the game's shaders, one that stays as in Materials
    for (int& id : models) id = v.add_actor_model(*m, *prepare_world_model_shared(*m, true));
    if (!v.open_game({})) SKIP_NO_DEVICE("no game look on this device");
    ActorPart part;
    part.model = *m;
    v.game()->add_actor(models[0], {part}, lit_material());
    v.game()->add_actor(models[1], {part}, nullptr);
    v.set_look(WorldShading::InGame);
    CineFrame f;
    f.floor = true;
    const auto picture = [&](bool shadows) {
        std::vector<uint8_t> px;
        f.picture = shadows ? PictureLook::Medium : PictureLook::Low;
        f.steps_off = ~kOwn;
        f.time += 0.05;   // it plays
        CHECK(v.render(f, W, H, px));
        return px;
    };
    const auto darker = [](const std::vector<uint8_t>& now, const std::vector<uint8_t>& before) {
        int n = 0;
        for (size_t i = 1; i < now.size(); i += 4) n += now[i] + 10 < before[i];
        return n;
    };
    for (const auto& [size, model] : {std::pair{0.2f, 0}, {3.0f, 0}, {0.2f, 1}}) {   // in the near picture, and in the far one
        const float away = size * 600;
        a.model = models[model];
        f.camera = look(away, 0, -away, std::acos(-1.0f), 0.785f);
        f.floor_cell = away * 100;   // no lines in the picture
        a.world = {size, 0, 0, 0, 0, size, 0, 0, 0, 0, size, 0, 0, 0, -200 * size, 1};   // over the floor, else it hides its shadow
        f.actors = {a};
        const std::vector<uint8_t> plain = picture(false), dark = picture(true);
        CHECK_EQ(v.stats().actors_game, 1 - model);
        CHECK(v.game()->stats().liveDraws > 0);
        CHECK(darker(dark, plain) > 40);
        CHECK(darker(dark, plain) < W * H / 10);
        CHECK_EQ(darker(plain, dark), 0);
        f.actors[0].casts = false;   // a thing laid over the screen
        CHECK(picture(true) == plain);
        f.actors[0].casts = true;
        f.actors[0].hidden = {m->meshes[0].sourceIndex};
        CHECK(picture(true) == picture(false));
        for (int k = 0; k < 2; ++k) {   // each frame is a new shot
            f.actors = {a};
            picture(true);
            f.actors.clear();
            CHECK(picture(true) == picture(false));
        }
        f.actors = {a};
        for (const WorldShading other : {WorldShading::Geometry, WorldShading::Materials, WorldShading::Shader}) {
            v.set_look(other);
            CHECK(picture(true) == picture(false));
        }
        v.set_look(WorldShading::InGame);
    }
}

// On a map it is the map's sun, and past the live shadows its baked one, whole in the first picture already.
CM_TEST(world_live_shadows, a_cutscene_on_a_map_has_both_shadows) {
    CineView v;
    if (!v.create()) SKIP_NO_DEVICE("no Direct3D 11 device");
    castlemist::world::WorldScene s;
    s.models.push_back({9001});
    s.props = {placed(-300, 0, 0, 1), placed(-300, 20000, 0, 40)};
    const std::shared_ptr<const ModelPreview> m = wall();
    v.set_world(s);
    CineActorDraw a;
    a.model = v.add_actor_model(*m, *prepare_world_model_shared(*m, true));
    WorldView* const game = v.open_game(s);
    if (!game) SKIP_NO_DEVICE("no game look on this device");
    game->add_models({{0u, m}});
    game->set_shading(WorldShading::InGame);
    game->add_game_materials({{0u, lit_material()}});
    ActorPart part;
    part.model = *m;
    game->add_actor(a.model, {part}, lit_material());
    v.set_look(WorldShading::InGame);
    CineFrame f;
    f.camera = eye();
    game->prepare_shader(f.camera, 0);
    const castlemist::world::PropInstance at = before_the_middle();
    a.world = {at.world[0], 0, 0, 0, 0, at.world[5], 0, 0, 0, 0, at.world[10], 0, at.world[12], at.world[13], at.world[14], 1};
    f.actors = {a};
    const auto picture = [&](bool shadows) {
        std::vector<uint8_t> px;
        f.picture = shadows ? PictureLook::Medium : PictureLook::Low;
        f.steps_off = ~kOwn;
        CHECK(v.render(f, W, H, px));
        return px;
    };
    const std::vector<uint8_t> plain = picture(false), dark = picture(true);
    CHECK(green(dark, W / 2, H / 2) < green(plain, W / 2, H / 2) - 40);
    CHECK_NEAR(green(dark, W / 2 + 20, H / 2 + 20), green(plain, W / 2 + 20, H / 2 + 20), 1.0f);

    auto baked = std::make_shared<WorldShadowMap>();   // all of the map lies in it
    baked->width = baked->height = 256;
    baked->depth.assign(256 * 256, 0);
    baked->world_to_shadow[14] = 0.5f;
    baked->world_to_shadow[15] = 1;
    f.actors.clear();
    f.camera.pos[0] = 15000;   // the live ones end long before
    f.camera.pos[1] = 20000;
    f.camera.farDist = 60000;
    const std::vector<uint8_t> bright = picture(true);
    game->set_shadow_map(baked);
    CHECK(green(picture(true), W / 2, H / 2) < green(bright, W / 2, H / 2) - 40);
    CHECK(picture(false) == bright);
    // The other looks have neither, whatever was drawn before them.
    f.actors = {a};
    f.actors[0].world = {40, 0, 0, 0, 0, 40, 0, 0, 0, 0, 40, 0, -200, 20000, 0, 1};
    for (const WorldShading other : {WorldShading::Geometry, WorldShading::Materials, WorldShading::Shader}) {
        v.set_look(other);
        const std::vector<uint8_t> before = picture(false);
        v.set_look(WorldShading::InGame);
        picture(true);
        v.set_look(other);
        CHECK(picture(true) == before);
    }
}
