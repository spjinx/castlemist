/// @file
/// @brief A plant opened by itself in the model view: its corners go where the Map window puts them, it sways in the
///        looks with its materials, and nothing is drawn for a plant that stands still. Made-up plants.

#include "test_framework.h"
#include "plant_wind_places.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"
#include "castlemist/render/photo.h"
#include "castlemist/render/plant_view.h"

#include "detail/game_uniforms.h"
#include "world_plants.h"
#include "world_view_shaders.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <windows.h>
#include <wrl/client.h>

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace r = castlemist::render;
using Microsoft::WRL::ComPtr;

namespace {

ComPtr<ID3DBlob> compile(const std::string& src, const char* entry, const char* target) {
    ComPtr<ID3DBlob> b, err;
    if (FAILED(D3DCompile(src.data(), src.size(), "test", nullptr, nullptr, entry, target, 0, 0, &b, &err)) && err)
        std::fprintf(stderr, "%s\n", static_cast<const char*>(err->GetBufferPointer()));
    return b;
}
std::vector<uint8_t> code_of(const std::string& src, const char* entry, const char* target) {
    const auto b = compile(src, entry, target);
    if (!b) return {};
    const auto* p = static_cast<const uint8_t*>(b->GetBufferPointer());
    return {p, p + b->GetBufferSize()};
}

/// Everything the vertex shaders read of a corner, in one record: the model's own corner, then what the map's
/// shader takes besides (the packed normal, the place of the copy).
struct Corner {
    GVertex v{};
    float nao[4] = {0, 0, 0, 1}, row[3][4] = {}, tint[4] = {1, 1, 1, 1};
};

/// Where @p vs puts one corner (its SV_POSITION).
struct Place {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;

    ComPtr<ID3D11Buffer> buffer(UINT bytes, const void* data, UINT bind, D3D11_USAGE usage) {
        const D3D11_BUFFER_DESC d{bytes, usage, bind, usage == D3D11_USAGE_STAGING ? UINT(D3D11_CPU_ACCESS_READ) : 0u, 0, 0};
        const D3D11_SUBRESOURCE_DATA init{data, 0, 0};
        ComPtr<ID3D11Buffer> b;
        CHECK(SUCCEEDED(dev->CreateBuffer(&d, data ? &init : nullptr, &b)));
        return b;
    }
    std::array<float, 4> of(ID3DBlob* vs, const Corner& corner, const std::vector<float>& cb0, const std::vector<float>& cb1, const r::PlantCB& wind) {
        const auto per = [](const char* name, UINT i, DXGI_FORMAT f, size_t at) {
            return D3D11_INPUT_ELEMENT_DESC{name, i, f, 0, static_cast<UINT>(at), D3D11_INPUT_PER_VERTEX_DATA, 0};
        };
        const auto f3 = DXGI_FORMAT_R32G32B32_FLOAT, f4 = DXGI_FORMAT_R32G32B32A32_FLOAT, f2 = DXGI_FORMAT_R32G32_FLOAT;
        const bool map = cb1.size() > 0;   // the map's shaders have a NORMAL of their own
        const D3D11_INPUT_ELEMENT_DESC il[] = {
            per("POSITION", 0, f3, 0), map ? per("NORMAL", 0, f4, offsetof(Corner, nao)) : per("NORMAL", 0, f3, 12),
            per("TANGENT", 0, f3, 24), per("BITANGENT", 0, f3, 36),
            per("TEXCOORD", 0, map ? f4 : f2, map ? offsetof(Corner, row) : 48), per("TEXCOORD", 1, f4, offsetof(Corner, row) + 16),
            per("TEXCOORD", 2, f4, offsetof(Corner, row) + 32), per("TEXCOORD", 3, f4, offsetof(Corner, tint)),
            per("TEXCOORD", 4, f2, 48), per("TEXCOORD", 5, f2, 48), per("BLENDINDICES", 0, DXGI_FORMAT_R32G32B32A32_UINT, 112),
            per("BLENDWEIGHT", 0, f4, 128), per("COLOR", 0, DXGI_FORMAT_B8G8R8A8_UNORM, offsetof(GVertex, col))};
        ComPtr<ID3D11InputLayout> layout;
        CHECK(SUCCEEDED(dev->CreateInputLayout(il, static_cast<UINT>(std::size(il)), vs->GetBufferPointer(), vs->GetBufferSize(), &layout)));
        ComPtr<ID3D11VertexShader> shader;
        CHECK(SUCCEEDED(dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &shader)));
        const D3D11_SO_DECLARATION_ENTRY so{0, "SV_POSITION", 0, 0, 4, 0};
        const UINT stride = 16, corners = sizeof(Corner), zero = 0;
        ComPtr<ID3D11GeometryShader> gs;
        CHECK(SUCCEEDED(dev->CreateGeometryShaderWithStreamOutput(vs->GetBufferPointer(), vs->GetBufferSize(), &so, 1, &stride, 1,
                                                                  D3D11_SO_NO_RASTERIZED_STREAM, nullptr, &gs)));
        const auto vb = buffer(corners, &corner, D3D11_BIND_VERTEX_BUFFER, D3D11_USAGE_IMMUTABLE);
        const auto out = buffer(16, nullptr, D3D11_BIND_STREAM_OUTPUT, D3D11_USAGE_DEFAULT);
        const auto back = buffer(16, nullptr, 0, D3D11_USAGE_STAGING);
        const auto b0 = buffer(static_cast<UINT>(cb0.size() * 4), cb0.data(), D3D11_BIND_CONSTANT_BUFFER, D3D11_USAGE_IMMUTABLE);
        const auto b1 = map ? buffer(static_cast<UINT>(cb1.size() * 4), cb1.data(), D3D11_BIND_CONSTANT_BUFFER, D3D11_USAGE_IMMUTABLE) : nullptr;
        const auto b6 = buffer(sizeof wind, &wind, D3D11_BIND_CONSTANT_BUFFER, D3D11_USAGE_IMMUTABLE);
        ctx->IASetInputLayout(layout.Get());
        ctx->IASetVertexBuffers(0, 1, vb.GetAddressOf(), &corners, &zero);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);
        ctx->VSSetShader(shader.Get(), nullptr, 0);
        ctx->GSSetShader(gs.Get(), nullptr, 0);
        ctx->VSSetConstantBuffers(0, 1, b0.GetAddressOf());
        ctx->VSSetConstantBuffers(1, 1, b1.GetAddressOf());
        ctx->VSSetConstantBuffers(r::kPlantCBSlot, 1, b6.GetAddressOf());
        ctx->SOSetTargets(1, out.GetAddressOf(), &zero);
        ctx->Draw(1, 0);
        ID3D11Buffer* none = nullptr;
        ctx->SOSetTargets(1, &none, &zero);
        ctx->CopyResource(back.Get(), out.Get());
        std::array<float, 4> at{};
        D3D11_MAPPED_SUBRESOURCE m{};
        CHECK(SUCCEEDED(ctx->Map(back.Get(), 0, D3D11_MAP_READ, 0, &m)));
        if (m.pData) std::memcpy(at.data(), m.pData, 16);
        ctx->Unmap(back.Get(), 0);
        return at;
    }
};

/// A slab that stands up from the ground (up is -Z): its foot keeps still, its top bends.
ModelPreview slab(uint8_t plant, float sideways = 0) {
    ModelPreview mp;
    ModelMeshCPU m;
    for (int side = 0; side < 2; ++side)
        for (int c = 0; c < 4; ++c) {
            GVertex v{};
            v.px = (side ? 5.0f : -5.0f) + sideways;
            v.py = (c & 1) ? 60.0f : -60.0f;
            v.pz = (c & 2) ? -120.0f : 0.0f;
            v.nx = side ? 1.0f : -1.0f;
            v.tx = 1;
            const uint8_t col[4] = {0, 128, 0, static_cast<uint8_t>((c & 2) ? 220 : 0)};
            std::memcpy(v.col, col, 4);
            m.vertices.push_back(v);
        }
    m.indices = {0, 1, 2, 1, 3, 2, 4, 6, 5, 5, 6, 7};
    m.vertexCount = static_cast<uint32_t>(m.vertices.size());
    mp.meshes.push_back(std::move(m));
    mp.materials.resize(1);
    mp.materials[0].plant = plant;
    mp.center[0] = sideways, mp.center[2] = -60;
    mp.radius = 90;
    return mp;
}

/// The game's own vertex shader of a plant, as far as this test goes: it shows what it is given.
GameMaterial given_shader() {
    GameMaterial m;
    m.index = 0;
    m.ok = true;
    m.vsDXBC = code_of("cbuffer U : register(b0) { float4x4 WorldViewProjection, World; float4 Wind, WindGust, VegPara, Time; };\n"
                       "struct O { float4 p : SV_Position; float4 c : TEXCOORD0; };\n"
                       "O VSMain(float3 p : POSITION) { O o; o.p = mul(float4(p, 1.0), WorldViewProjection);\n"
                       " float s = World[3][0] + World[3][1] + World[3][2];\n"
                       " o.c = float4(Wind.w / 500, Time.x / 20, frac(s * 0.01), 1) + (VegPara + WindGust) * 0; return o; }\n", "VSMain", "vs_5_0");
    m.psDXBC = code_of("float4 PSMain(float4 p : SV_Position, float4 c : TEXCOORD0) : SV_Target { return float4(c.rgb, 1.0); }\n", "PSMain", "ps_5_0");
    m.vsUniforms = {{"WorldViewProjection", 4, 0, 0, 4}, {"World", 4, 0, 64, 4}, {"Wind", 2, 0, 128, 1},
                    {"WindGust", 2, 0, 144, 1}, {"VegPara", 2, 0, 160, 1}, {"Time", 2, 0, 176, 1}};
    return m;
}

std::vector<uint8_t> shot() {
    const auto path = std::filesystem::temp_directory_path() / ("cm_plant_view_" + std::to_string(GetCurrentProcessId()) + ".bmp");
    r::save_screenshot(path.string().c_str());
    std::vector<uint8_t> b;
    {
        std::ifstream in(path, std::ios::binary);
        b.assign((std::istreambuf_iterator<char>(in)), {});
    }
    std::error_code ec;
    std::filesystem::remove(path, ec);
    return b;
}
int changed(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    if (a.empty() || a.size() != b.size()) return -1;
    int n = 0;
    for (size_t i = 54; i + 2 < a.size(); i += 3) n += std::memcmp(&a[i], &b[i], 3) != 0;
    return n;
}
std::vector<uint8_t> photo() {
    std::string error;
    auto p = r::PhotoShot::begin(120, 120, false, 2, error);
    while (p && !p->done())
        if (!p->step()) return {};
    return p ? r::resolve_photo(p->take()).rgba : std::vector<uint8_t>{};
}

/// A model view on a window nobody sees.
struct ModelWindow {
    HWND wnd = nullptr;
    r::View* view = nullptr;
    ModelWindow() {
        WNDCLASSA wc{};
        wc.lpfnWndProc = DefWindowProcA;
        wc.hInstance = GetModuleHandleA(nullptr);
        wc.lpszClassName = "cm_test_plant_view";
        RegisterClassA(&wc);
        wnd = CreateWindowExA(0, wc.lpszClassName, "plant view test", WS_POPUP, 0, 0, 240, 240, nullptr, nullptr, wc.hInstance, nullptr);
        view = r::create_view();
    }
    ~ModelWindow() {
        r::set_plants_in_wind(true);
        r::destroy_view(view);
        if (wnd) DestroyWindow(wnd);
    }
};

} // namespace

CM_TEST(plant_view, a_corner_goes_where_the_map_window_puts_it) {
    Place p;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &p.dev, nullptr, &p.ctx)))
        SKIP_NO_DEVICE("no software device");
    const auto map = compile(r::plant_source(r::world_shaders::kPropMat), "VSMain", "vs_5_0");
    const std::array<ComPtr<ID3DBlob>, 3> here = {compile(r::plant_view_source(r::PlantPass::Model), "VSMain", "vs_5_0"),
                                                  compile(r::plant_view_source(r::PlantPass::Normals), "VSNrm", "vs_5_0"),
                                                  compile(r::plant_view_source(r::PlantPass::Outline), "VSHighlight", "vs_5_0")};
    CHECK(map && here[0] && here[1] && here[2]);
    float worst = 0, moved = 0;
    for (const auto& c : castlemist::test::plant_wind::kCases) {
        const float co = std::cos(c.yaw) * c.scale, si = std::sin(c.yaw) * c.scale;
        const float world[3][4] = {{co, -si, 0, r::kPlantPlace[0]}, {si, co, 0, r::kPlantPlace[1]}, {0, 0, c.scale, r::kPlantPlace[2]}};
        Corner corner;
        std::memcpy(&corner.v.px, c.pos, 12);
        std::memcpy(&corner.v.nx, c.normal, 12);
        for (int k = 0; k < 4; ++k) corner.v.col[k < 3 ? 2 - k : 3] = static_cast<uint8_t>(c.colour[k]);
        for (int k = 0; k < 3; ++k) corner.nao[k] = c.normal[k] * 0.5f + 0.5f;
        std::memcpy(corner.row, world, sizeof world);
        castlemist::world::WindNow w;
        const float az = c.azimuth / 128.0f * 3.14159265f, el = c.elevation / 128.0f * 3.14159265f;
        w.dir[0] = std::cos(el) * std::cos(az), w.dir[1] = std::cos(el) * std::sin(az), w.dir[2] = std::sin(el);
        w.speed = c.speed;
        w.gust = c.gust;
        r::PlantCB wind = r::plant_wind(w, c.time);
        std::copy_n(c.para, 4, wind.sway);
        wind.kind = static_cast<float>(c.mode);

        std::vector<float> rows(16, 0.0f), map0(64, 0.0f), map1(16, 0.0f), here0(48, 0.0f);   // row-vector matrices
        for (int col = 0; col < 3; ++col)
            for (int row = 0; row < 4; ++row) rows[row * 4 + col] = world[col][row];
        rows[15] = 1;
        map0[0] = map0[5] = map0[10] = map0[15] = 1;   // the camera: none
        std::copy(rows.begin(), rows.end(), here0.begin());
        std::copy(rows.begin(), rows.end(), here0.begin() + 16);
        const auto there = p.of(map.Get(), corner, map0, map1, wind);
        const r::PlantCB calm = [&] { r::PlantCB x = wind; std::fill_n(x.wind, 8, 0.0f); return x; }();
        const auto rest = p.of(here[0].Get(), corner, here0, {}, calm);
        for (const auto& vs : here) {
            const auto at = p.of(vs.Get(), corner, here0, {}, wind);
            for (int k = 0; k < 3; ++k) worst = std::fmax(worst, std::fabs(at[k] - there[k])), moved = std::fmax(moved, std::fabs(at[k] - rest[k]));
        }
    }
    std::printf("      worst corner off by %.4f; the most moved by %.2f\n", worst, moved);
    CHECK(worst <= 0.01f);
    CHECK(moved > 5.0f);
}

CM_TEST(plant_view, it_sways_in_the_looks_with_materials_and_then_only) {
    ModelWindow w;
    if (!w.wnd) SKIP_NO_DEVICE("no window");
    r::ViewScope scope(w.view);
    if (!r::initialize(w.wnd)) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    r::set_show_grid(false);
    r::set_gizmo_mode(r::GizmoMode::None);
    r::set_mode(r::RenderMode::Full);
    CHECK(r::plants_in_wind());   // on at first
    const auto at = [](float seconds) {
        r::set_time_pin(seconds);
        return shot();
    };
    r::set_model(slab(0));
    r::home_view(1);
    CHECK_FALSE(r::has_plants());
    CHECK_FALSE(r::moves_by_itself());
    const auto plain = at(3);
    CHECK_EQ(changed(plain, at(5)), 0);
    const auto still = photo();
    CHECK(!still.empty());

    for (const uint8_t kind : {uint8_t(1), uint8_t(2)}) {
        r::set_time_pin(-1);
        r::set_model(slab(kind));
        r::home_view(1);
        CHECK(r::has_plants());
        CHECK(r::moves_by_itself());
        const auto a = at(3);
        CHECK(changed(plain, a) > 100);
        CHECK(changed(a, at(5)) > 20);
        CHECK_EQ(changed(a, at(3)), 0);           // a moment looks the same again
        CHECK_FALSE(r::moves_by_itself());        // the clock stands
        CHECK(photo() == still);                  // a saved picture has the plant as it is stored

        // The bend goes with the model: round it and back, and to the other side.
        r::orbit(2.0f, 0.0f);
        const auto turned = at(3);
        r::orbit(-2.0f, 0.0f);
        CHECK(changed(turned, a) > 100);
        CHECK(changed(a, at(3)) < 60);

        for (const r::RenderMode bare : {r::RenderMode::Plain, r::RenderMode::Wireframe}) {
            r::set_mode(bare);
            const auto b = at(3);
            CHECK_EQ(changed(b, at(5)), 0);
            r::set_time_pin(-1);
            CHECK_FALSE(r::moves_by_itself());
        }
        r::set_mode(r::RenderMode::Full);
        r::set_plants_in_wind(false);
        CHECK_EQ(changed(plain, at(3)), 0);
        r::set_time_pin(-1);
        CHECK_FALSE(r::moves_by_itself());        // nothing to draw again for
        r::set_plants_in_wind(true);
        CHECK(r::moves_by_itself());
        const auto before = shot();
        for (int i = 0; i < 20; ++i, Sleep(20)) r::render();
        CHECK(changed(before, shot()) > 20);      // its own clock runs
        r::set_effects_paused(true);
        CHECK_FALSE(r::moves_by_itself());
        const auto held = shot();
        Sleep(120);
        CHECK_EQ(changed(held, shot()), 0);
        r::set_effects_paused(false);
        CHECK(r::moves_by_itself());
        for (int i = 0; i < r::submesh_count(); ++i) r::set_part_shown(i, false);
        CHECK_FALSE(r::moves_by_itself());        // nothing of it is on show
        r::reset_parts();
    }

    // What is picked is outlined where it is.
    r::set_highlight_submesh(0);
    const auto outlined = at(3);
    CHECK(changed(outlined, at(5)) > 20);
    r::set_highlight_submesh(-1);
    r::set_time_pin(-1);

    // A clip that is on and paused holds the wind too.
    ModelPreview posed = slab(2);
    posed.joints.resize(1);
    posed.joints[0].name = "root";
    castlemist::granny::Anim stand;
    stand.valid = true;
    stand.name = "stand";
    stand.duration = 1;
    posed.animClips.push_back(stand);
    r::set_model(posed);
    r::set_animation(0);
    r::set_playing(false);
    CHECK_FALSE(r::moves_by_itself());
    r::set_playing(true);
    CHECK(r::moves_by_itself());
    r::set_playing(false);
    r::set_animation(-1);
    CHECK(r::moves_by_itself());

    // Colours that are a tool's own are no plant.
    ModelPreview flat = slab(2);
    flat.materials[0].flat = ModelMaterialCPU::Flat::Solid;
    r::set_model(flat);
    CHECK_FALSE(r::has_plants());
}

// The Shader look gives the game's own shader the wind, the wind's time, and a place that stays while the view turns.
CM_TEST(plant_view, the_games_shader_gets_the_wind) {
    ModelWindow w;
    if (!w.wnd) SKIP_NO_DEVICE("no window");
    r::ViewScope scope(w.view);
    if (!r::initialize(w.wnd)) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    r::set_show_grid(false);
    r::set_gizmo_mode(r::GizmoMode::None);
    ModelPreview m = slab(2, 37.0f);   // off the middle of its own space: turning the view would move where it stands
    m.gameMaterials.push_back(given_shader());
    r::set_model(m);
    r::home_view(1);
    r::set_mode(r::RenderMode::GameShader);
    CHECK(r::moves_by_itself());
    r::set_time_pin(10);
    const auto middle = [] {   // red, green, blue
        const auto b = shot();
        const size_t at = 54 + (120 * 240 + 120) * 3;
        return b.size() > at + 2 ? std::array<int, 3>{b[at + 2], b[at + 1], b[at]} : std::array<int, 3>{-1, -1, -1};
    };
    const auto on = middle();
    std::printf("      wind %d, time %d, place %d\n", on[0], on[1], on[2]);
    r::orbit(0.6f, 0.3f);
    const auto round = middle();
    std::printf("      turned: %d %d %d\n", round[0], round[1], round[2]);
    r::set_plants_in_wind(false);
    const auto off = middle();
    std::printf("      off: %d %d %d\n", off[0], off[1], off[2]);
    CHECK(round == on);
    CHECK(off[0] < on[0]);
    CHECK_EQ(off[1], on[1]);
    r::set_time_pin(-1);
    CHECK_FALSE(r::moves_by_itself());
}

// The leaf shaders draw their picture times twice this colour, so without it a bush is black.
CM_TEST(plant_view, a_leaf_is_not_black) {
    r::GameVals v;
    r::game_base_uniforms(v, 1.0f);
    CHECK(v["ModelColor"] == std::vector<float>(4, 0.5f));
}
