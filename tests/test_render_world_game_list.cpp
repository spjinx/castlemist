/// @file
/// @brief GameList: made-up placements drawn many at a time, from lists made on several threads, are, pixel for
///        pixel, what each drawn by itself with constants of its own is; and FrameWorkers, which makes them.

#include "test_framework.h"

#include "castlemist/extract/model_types.h"

#include "frame_workers.h"
#include "world_game.h"

#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

using namespace castlemist::render;
using Microsoft::WRL::ComPtr;

namespace {

constexpr int kSide = 384;

std::vector<uint8_t> compile(const char* src, const char* target) {
    ComPtr<ID3DBlob> b, err;
    if (FAILED(D3DCompile(src, std::strlen(src), "test", nullptr, nullptr, "main", target, 0, 0, &b, &err))) {
        if (err) std::printf("%s\n", static_cast<const char*>(err->GetBufferPointer()));
        return {};
    }
    const uint8_t* p = static_cast<const uint8_t*>(b->GetBufferPointer());
    return {p, p + b->GetBufferSize()};
}

// Its World and WorldView are each placement's, all else is the same for all.
const char* const kSolidVs = R"(
cbuffer U : register(b0) { float4 room; float4x4 World; float4x4 WorldView; float4x4 ViewProjection; float4 TexTransform0A, TexTransform0B; };
struct O { float4 pos : SV_Position; float3 n : TEXCOORD0; float2 uv : TEXCOORD1; float3 v : TEXCOORD2; };
O main(float3 p : POSITION, float3 n : NORMAL, float2 uv : TEXCOORD0) {
    O o;
    o.pos = mul(mul(float4(p, 1), World), ViewProjection);
    o.n = mul(float4(n, 0), World).xyz;
    o.v = mul(float4(p, 1), WorldView).xyz;
    o.uv = float2(dot(float4(uv, 1, 1), TexTransform0A), dot(float4(uv, 1, 1), TexTransform0B)) + room.x;
    return o;
})";
// Its colour is each placement's too, as a plant's.
const char* const kPlantVs = R"(
cbuffer U : register(b0) { float4x4 WorldViewProjection; float4 ModelColor; float4x4 World; };
struct O { float4 pos : SV_Position; float3 n : TEXCOORD0; float2 uv : TEXCOORD1; float3 v : TEXCOORD2; };
O main(float3 p : POSITION, float3 n : NORMAL, float2 uv : TEXCOORD0) {
    O o;
    o.pos = mul(float4(p, 1), WorldViewProjection);
    o.n = mul(float4(n, 0), World).xyz;
    o.v = ModelColor.rgb * 3 * ModelColor.a;
    o.uv = uv;
    return o;
})";
const char* const kSkinVs = R"(
cbuffer U : register(b0) { float4x4 ViewProjection; float4x4 grbones[255]; };
struct O { float4 pos : SV_Position; float3 n : TEXCOORD0; float2 uv : TEXCOORD1; float3 v : TEXCOORD2; };
O main(float3 p : POSITION, float3 n : NORMAL, float2 uv : TEXCOORD0, uint4 bi : BLENDINDICES, float4 bw : BLENDWEIGHT) {
    O o;
    float3 at = 0, wn = 0;
    for (int k = 0; k < 4; ++k) {
        at += bw[k] * mul(float4(p, 1), grbones[bi[k]]).xyz;
        wn += bw[k] * mul(float4(n, 0), grbones[bi[k]]).xyz;
    }
    o.pos = mul(float4(at, 1), ViewProjection);
    o.n = wn;
    o.v = at * 0.01;
    o.uv = uv;
    return o;
})";
// The light buffer (t1) is what the pre-pass made, so a wrong normal shows in the picture.
const char* const kPs = R"(
cbuffer U : register(b0) { float4 tone; float4 ScreenDims; };
Texture2D t0 : register(t0);
Texture2D light : register(t1);
SamplerState s0 : register(s0);
float4 main(float4 pos : SV_Position, float3 n : TEXCOORD0, float2 uv : TEXCOORD1, float3 v : TEXCOORD2) : SV_Target {
    float4 c = t0.Sample(s0, uv);
    if (tone.w > 0.5) clip(c.a - 0.5);
    return float4(c.rgb * tone.rgb * (0.3 + light.Load(int3(pos.xy, 0)).rgb) + frac(v * 0.05) * 0.2 + normalize(n) * 0.05, 0.4);
})";
// Its pixel shader reads the placement's matrix, and of that three rows only, so its copies cannot share a call.
const char* const kOwnPs = R"(
cbuffer U : register(b0) { float4 tone; float4x4 World; };
float4 main(float4 pos : SV_Position, float3 n : TEXCOORD0) : SV_Target {
    return float4(frac(World[3].xy * 0.013) * tone.rg, 1, 1);
})";

// A material's own normal pass: its normal, and a gloss of its own.
const char* const kNormalPs = R"(
cbuffer U : register(b0) { float4 tone; };
float4 main(float4 pos : SV_Position, float3 n : TEXCOORD0, float2 uv : TEXCOORD1, float3 v : TEXCOORD2) : SV_Target {
    if (tone.w > 0.5) clip(frac(uv.x * 3) - 0.4);
    return float4(normalize(n + tone.rgb * 0.3) * 0.5 + 0.5, 0.2 + frac(v.x * 0.02) * 0.7);
})";

/// The matrix is stored as its rows are the columns HLSL reads: as the pass writes them.
GameShaderUniform u(const char* name, int off, int vec4s) { return {name, vec4s == 4 ? 4 : 2, 0, off, vec4s}; }

GameMaterial material(uint32_t index, const char* vs, const char* ps, float r, float g, float b, float cut) {
    GameMaterial m;
    m.index = index;
    m.ok = true;
    m.vsDXBC = compile(vs, "vs_5_0");
    m.psDXBC = compile(ps, "ps_5_0");
    if (vs == kPlantVs) m.vsUniforms = {u("WorldViewProjection", 0, 4), u("ModelColor", 64, 1), u("World", 80, 4)};
    else m.vsUniforms = {u("room", 0, 1), u("World", 16, 4), u("WorldView", 80, 4), u("ViewProjection", 144, 4), u("TexTransform0A", 208, 1), u("TexTransform0B", 224, 1)};
    if (ps == kOwnPs) m.psUniforms = {u("tone", 0, 1), u("World", 16, 4)};
    else m.psUniforms = {u("tone", 0, 1), u("ScreenDims", 16, 1)};
    GameConstOverride c;
    const float tone[4] = {r, g, b, cut};
    std::copy_n(tone, 4, c.value);
    m.psConsts = {c};
    if (vs == kPlantVs) {
        GameConstOverride own;
        own.byteOff = 64;
        const float colour[4] = {0.2f, 0.9f, 0.4f, 0.7f};
        std::copy_n(colour, 4, own.value);
        m.vsConsts = {own};
    }
    if (ps == kPs) {
        GameSamplerCPU t, light;
        t.slot = 0;
        t.gameTex = 0;
        light.slot = 1;
        light.global = 1;
        m.samplers = {t, light};
    }
    m.prepassTextureCutout = cut > 0.5f;
    m.shaderPassFlags = 0;
    return m;
}

/// Four parts of one shape: a box each, so that they lie over one another in depth.
std::shared_ptr<ModelPreview> model(const std::vector<GameMaterial>& mats, float size, bool skin = false) {
    auto p = std::make_shared<ModelPreview>();
    p->gameMaterials = mats;
    p->materials.resize(mats.size());
    p->textures.resize(1);
    p->textures[0].fileId = 701;
    for (size_t k = 0; k < mats.size(); ++k) {
        p->materials[k].index = static_cast<uint32_t>(k);
        ModelMeshCPU m;
        m.materialIndex = static_cast<uint32_t>(k);
        m.sourceIndex = static_cast<int>(k);
        for (int f = 0; f < 6; ++f) {
            const int axis = f / 2, a = (axis + 1) % 3, b = (axis + 2) % 3;
            const uint32_t first = static_cast<uint32_t>(m.vertices.size());
            for (int c = 0; c < 4; ++c) {
                GVertex v{};
                float at[3] = {}, n[3] = {};
                n[axis] = f & 1 ? 1.0f : -1.0f;
                at[axis] = n[axis] * size;
                at[a] = c & 1 ? size : -size;
                at[b] = c & 2 ? size : -size;
                v.px = at[0] + static_cast<float>(k) * size * 1.3f;
                v.py = at[1];
                v.pz = at[2] - static_cast<float>(k) * size * 0.4f;
                v.nx = n[0], v.ny = n[1], v.nz = n[2];
                v.u = c & 1 ? 1.0f : 0.0f;
                v.v = c & 2 ? 1.0f : 0.0f;
                if (skin) {
                    v.bidx[0] = static_cast<uint32_t>(c), v.bidx[1] = 4;
                    v.bwt[0] = 0.6f, v.bwt[1] = 0.4f;
                }
                m.vertices.push_back(v);
            }
            for (uint32_t i : {0u, 1u, 2u, 2u, 1u, 3u}) m.indices.push_back(first + i);
        }
        if (skin) {
            m.hasSkin = true;
            m.fvf = k ? 0 : 0xFFFFFFFFu;   // the first bends, the others hang on a bone
        }
        p->meshes.push_back(std::move(m));
    }
    return p;
}

Mat4 place(int i, float step) {
    const float a = 0.7f * static_cast<float>(i), s = 0.6f + 0.05f * static_cast<float>(i % 9), c = std::cos(a) * s, d = std::sin(a) * s;
    Mat4 m = identity();
    m.m[0] = c, m.m[1] = d, m.m[4] = -d, m.m[5] = c, m.m[10] = s;
    m.m[12] = -180.0f + step * static_cast<float>(i % 23);
    m.m[13] = -180.0f + step * 0.8f * static_cast<float>(i / 23);
    m.m[14] = static_cast<float>(i * 7 % 50);
    return m;
}

struct Picture {
    std::vector<uint8_t> px;
    int draws = 0;
    size_t tris = 0;
    WorldDrawCounts counts;
    size_t ownShades = 0;   ///< the colours kOwnPs drew
    int standIns = 0;       ///< of draws, for What::Normals
};

enum class Way { OneByOne, Together, OnThreads };
enum class What { Colours, Normals };   ///< Normals: what the materials' own normal passes and the stand-ins leave

/// The same placements each way. False: no device.
bool draw(Way way, What what, Picture& out) {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx))) return false;
    WorldGamePass pass;
    TextureCache tex;
    CHECK(pass.create(dev.Get()));
    CHECK(pass.create_prepass(dev.Get()));
    CHECK(pass.resize_prepass(dev.Get(), kSide, kSide));
    pass.set_plain(way == Way::OneByOne);
    pass.keep_normals(what == What::Normals);
    CappedTexture t;
    t.fileId = 701;
    t.width = t.height = 4;
    t.mips.assign(3, {});
    for (int m = 0; m < 3; ++m)
        for (int i = 0; i < (4 >> m) * (4 >> m); ++i)
            for (int k = 0; k < 4; ++k) t.mips[static_cast<size_t>(m)].push_back(static_cast<uint8_t>(k == 3 ? (i % 3 ? 255 : 0) : 60 + i * 11 * (k + 1)));
    tex.add(dev.Get(), t);

    GameMaterial clear = material(1, kSolidVs, kPs, 0.4f, 0.5f, 1.0f, 0);
    clear.renderState = (uint64_t(5) | (uint64_t(6) << 4) | (uint64_t(5) << 8) | (uint64_t(6) << 12)) << 12;
    clear.shaderPassFlags = 0x0040;
    std::vector<std::shared_ptr<ModelPreview>> models = {
        model({material(0, kSolidVs, kPs, 1, 0.8f, 0.6f, 0), material(1, kSolidVs, kPs, 0.3f, 1, 0.6f, 0), material(2, kSolidVs, kPs, 1, 0.3f, 0.6f, 1),
               material(3, kPlantVs, kPs, 0.9f, 0.9f, 0.6f, 0)}, 6),
        model({material(0, kPlantVs, kPs, 1, 1, 0.6f, 1), clear, material(2, kSolidVs, kOwnPs, 1, 0.7f, 0.9f, 0)}, 9),
        model({material(0, kSolidVs, kPs, 1, 1, 1, 0), material(1, kSolidVs, kPs, 0.7f, 0.2f, 1, 0)}, 12, true),
    };
    models[0]->materials[1].texTransforms.resize(1);
    models[0]->materials[1].texTransforms[0].scroll[0] = 0.21f;
    GameMaterial& bent = models[2]->gameMaterials[0];
    bent.vsSkinDXBC = compile(kSkinVs, "vs_5_0");
    bent.vsSkinUniforms = {u("ViewProjection", 0, 4), {"grbones", 4, 0, 64, 1020}};

    // Two have none, and need a stand-in or nothing; one leaves the depth alone; the one that bends does so here too.
    const auto own_pass = [&](GameMaterial& of, float r, float cut) {
        auto n = std::make_shared<GameMaterial>(material(of.index, kSolidVs, kNormalPs, r, 0.4f, 0.1f, cut));
        of.normalPass = n;
        return n;
    };
    own_pass(models[0]->gameMaterials[0], 1, 0);
    own_pass(models[0]->gameMaterials[1], 0.2f, 1);
    own_pass(models[0]->gameMaterials[2], 0.5f, 0)->shaderPassFlags = 0x0040;
    own_pass(models[1]->gameMaterials[0], 0.7f, 0);
    const auto bends = own_pass(bent, 0.1f, 0);
    bends->vsSkinDXBC = bent.vsSkinDXBC;
    bends->vsSkinUniforms = bent.vsSkinUniforms;

    GameVals vals;
    vals["shRed"] = {0.2f, 0.1f, -0.4f, 0.5f};
    vals["shGreen"] = {-0.2f, 0.3f, -0.1f, 0.4f};
    vals["shBlue"] = {0.1f, -0.3f, -0.2f, 0.6f};
    vals["TexTransform0A"] = {1, 0, 0, 0};
    vals["TexTransform0B"] = {0, 1, 0, 0};
    pass.reset(models.size());
    for (uint32_t m = 0; m < models.size(); ++m) {
        CHECK(pass.add(m, models[m]));
        pass.build(dev.Get(), m, *models[m], vals);
        CHECK(pass.state(m, models[m].get(), tex) == GameModelWorld::State::Ready);
    }

    D3D11_TEXTURE2D_DESC td{kSide, kSide, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
    ComPtr<ID3D11Texture2D> target, back, deep;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11DepthStencilView> dsv;
    ComPtr<ID3D11DepthStencilState> dss, read;
    ComPtr<ID3D11RasterizerState> rs;
    CHECK(SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &target)));
    CHECK(SUCCEEDED(dev->CreateRenderTargetView(target.Get(), nullptr, &rtv)));
    td.BindFlags = 0;
    td.Usage = D3D11_USAGE_STAGING;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    CHECK(SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &back)));
    td = {kSide, kSide, 1, 1, DXGI_FORMAT_D24_UNORM_S8_UINT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL, 0, 0};
    CHECK(SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &deep)));
    CHECK(SUCCEEDED(dev->CreateDepthStencilView(deep.Get(), nullptr, &dsv)));
    D3D11_DEPTH_STENCIL_DESC dd{};
    dd.DepthEnable = TRUE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    CHECK(SUCCEEDED(dev->CreateDepthStencilState(&dd, &dss)));
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    CHECK(SUCCEEDED(dev->CreateDepthStencilState(&dd, &read)));
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    CHECK(SUCCEEDED(dev->CreateRasterizerState(&rd, &rs)));

    // More copies than one draw holds, some with a plant's colour, some in a pose.
    std::vector<Mat4> at, few, posed;
    std::vector<uint32_t> tints;
    for (int i = 0; i < 700; ++i) at.push_back(place(i, 12)), tints.push_back(i % 3 ? 0xFF2040u + static_cast<uint32_t>(i) : 0u);
    for (int i = 0; i < 40; ++i) few.push_back(place(i * 13, 14));
    for (int i = 0; i < 9; ++i) posed.push_back(place(i * 50 + 3, 13));
    std::vector<float> pose;
    for (int b = 0; b < 5; ++b) {
        Mat4 m = place(b, 0);
        m.m[12] = 4.0f * static_cast<float>(b), m.m[13] = -3.0f * static_cast<float>(b);
        pose.insert(pose.end(), m.m, m.m + 16);
    }
    CHECK(pass.can_animate(2, 5));

    GameFrame f;
    f.view = identity();
    f.view.m[14] = 100;
    f.viewProj = identity();
    f.viewProj.m[0] = f.viewProj.m[5] = 1 / 200.0f;
    f.viewProj.m[10] = 1 / 300.0f;
    f.viewProj.m[14] = 0.4f;
    f.viewProj.m[4] = 0.0007f;   // not all square to the picture
    f.seconds = 3.3;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) f.v[static_cast<int>(GameDyn::ViewProjection)][i * 4 + j] = f.viewProj.m[j * 4 + i];
    const WorldDrawCounts before = pass.counts;
    FrameWorkers workers;
    workers.set_alone(way != Way::OnThreads);
    std::array<GameList, 3> normals, solid;
    GameList blended;
    for (int frame = 0; frame < 3; ++frame) {   // the later ones go behind the first in the same buffer
        out.draws = 0;
        out.tris = 0;
        pass.begin_frame(f);
        std::vector<WorldGamePass::PrepassInst> li;
        for (const Mat4& w : at) li.push_back({0, &w, 0});
        for (const Mat4& w : few) li.push_back({1, &w, 0});
        for (const Mat4& w : posed) li.push_back({2, &w, 0, &pose});
        if (what == What::Normals) {
            for (size_t i = 0; i < li.size(); i += 7) li[i].tiny = true;
            pass.settle_normals(li, tex);
            const size_t parts = way == Way::OneByOne ? 1 : normals.size();
            const GameList::Order own = GameList::prepass_order(pass, li, parts, GameList::Normals::Own);
            const GameList::Order others = GameList::prepass_order(pass, li, parts, GameList::Normals::StandIn);
            CHECK(own.at.size() < li.size());
            CHECK_EQ(others.at.size(), li.size());
            std::array<GameList, 3> standIns;
            std::vector<const GameList*> lists, standInLists;
            workers.run(parts, [&](size_t k) {
                normals[k].begin(pass, f);
                normals[k].normals(li, own, k, GameList::Normals::Own);
                standIns[k].begin(pass, f);
                standIns[k].normals(li, others, k, GameList::Normals::StandIn);
            });
            for (size_t k = 0; k < parts; ++k) lists.push_back(&normals[k]), standInLists.push_back(&standIns[k]);
            pass.own_normals(ctx.Get(), lists, standInLists, dsv.Get(), dss.Get(), read.Get(), rs.Get(), tex, kSide, kSide);
            out.standIns = pass.stand_in_normal_draws();
            out.draws = pass.own_normal_draws() + out.standIns;
            continue;
        }
        if (way == Way::OneByOne) {
            pass.light_prepass(ctx.Get(), li, dsv.Get(), dss.Get(), rs.Get(), tex, vals, kSide, kSide);
        } else {
            const GameList::Order order = GameList::prepass_order(pass, li, normals.size());
            CHECK_EQ(order.at.size(), li.size());
            workers.run(normals.size(), [&](size_t k) {
                normals[k].begin(pass, f);
                normals[k].normals(li, order, k);
            });
            pass.light_prepass(ctx.Get(), {&normals[0], &normals[1], &normals[2]}, dsv.Get(), dss.Get(), rs.Get(), tex, vals, kSide, kSide);
        }
        const float clearTo[4] = {0.1f, 0.1f, 0.2f, 1};
        ctx->ClearRenderTargetView(rtv.Get(), clearTo);
        ctx->ClearDepthStencilView(dsv.Get(), D3D11_CLEAR_DEPTH, 1, 0);
        ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), dsv.Get());
        const D3D11_VIEWPORT vp{0, 0, kSide, kSide, 0, 1};
        ctx->RSSetViewports(1, &vp);
        ctx->RSSetState(rs.Get());
        pass.bind_common(ctx.Get());
        const auto ptrs = [](const std::vector<Mat4>& v) {
            std::vector<const Mat4*> p;
            for (const Mat4& m : v) p.push_back(&m);
            return p;
        };
        workers.run(4, [&](size_t k) {
            GameList& l = k < 3 ? solid[k] : blended;
            l.begin(pass, f);
            if (k == 0)
                for (const Mat4& w : posed) l.posed(2, w, pose, false, 0);
            if (k == 1) l.group(0, ptrs(at), 0, &tints);
            if (k == 2) l.group(1, ptrs(few), 0);
            if (k == 3)
                for (const Mat4& w : few) l.one(1, w, true, 0, 0);
        });
        out.draws += pass.draw(dev.Get(), ctx.Get(), {&solid[0], &solid[1], &solid[2]}, tex, dss.Get(), read.Get(), out.tris);
        out.draws += pass.draw(dev.Get(), ctx.Get(), {&blended}, tex, dss.Get(), read.Get(), out.tris);
        solid[0].begin(pass, f);
        CHECK_EQ(pass.draw(dev.Get(), ctx.Get(), {&solid[0]}, tex, dss.Get(), read.Get(), out.tris), 0);   // it is empty again
        ID3D11ShaderResourceView* none[16] = {};
        ctx->PSSetShaderResources(0, 16, none);
    }
    out.counts = pass.counts - before;
    ComPtr<ID3D11Resource> made = target;
    if (what == What::Normals) {
        made.Reset();
        pass.light_normals()->GetResource(&made);
    }
    ctx->CopyResource(back.Get(), made.Get());
    D3D11_MAPPED_SUBRESOURCE m{};
    CHECK(SUCCEEDED(ctx->Map(back.Get(), 0, D3D11_MAP_READ, 0, &m)));
    out.px.resize(static_cast<size_t>(kSide) * kSide * 4);
    for (size_t y = 0; y < kSide; ++y) std::memcpy(&out.px[y * kSide * 4], static_cast<const uint8_t*>(m.pData) + y * m.RowPitch, kSide * 4);
    ctx->Unmap(back.Get(), 0);
    std::set<std::array<uint8_t, 2>> own;
    for (size_t i = 0; i < out.px.size(); i += 4)
        if (out.px[i + 2] == 255) own.insert({out.px[i], out.px[i + 1]});   // the only one all blue
    out.ownShades = own.size();
    return true;
}

}  // namespace

CM_TEST(world_game_list, many_at_once_are_pixel_for_pixel_one_by_one) {
    Picture one;
    if (!draw(Way::OneByOne, What::Colours, one)) SKIP_NO_DEVICE("no D3D11 software device");
    CHECK_EQ(one.draws, 700 * 4 + 40 * 2 + 9 * 2 + 40);
    CHECK(one.counts.writes > static_cast<uint64_t>(3 * 2 * one.draws));
    size_t drawn = 0;
    for (size_t i = 0; i < one.px.size(); i += 4) drawn += one.px[i] != one.px[0] || one.px[i + 1] != one.px[1];
    CHECK(drawn > one.px.size() / 8);   // half of the picture at least
    CHECK(one.ownShades > 10);          // each by where it stands
    for (const Way way : {Way::Together, Way::OnThreads}) {
        Picture all;
        CHECK(draw(way, What::Colours, all));
        size_t differ = 0;
        for (size_t i = 0; i < one.px.size(); i += 4) differ += std::memcmp(&one.px[i], &all.px[i], 4) != 0;
        CHECK_EQ(differ, 0u);
        CHECK_EQ(one.tris, all.tris);
        // 512 or 315 copies a call; the shader with the placement in its pixels goes one by one.
        CHECK_EQ(all.draws, 3 * 2 + 3 + 1 + 40 + 9 * 2 + 40);
        CHECK(all.counts.writes < 20);
    }
}

CM_TEST(world_game_list, the_materials_own_normals_are_too) {
    Picture one;
    if (!draw(Way::OneByOne, What::Normals, one)) SKIP_NO_DEVICE("no D3D11 software device");
    std::set<uint8_t> gloss;
    size_t standIns = 0;
    for (size_t i = 0; i < one.px.size(); i += 4) gloss.insert(one.px[i + 3]), standIns += one.px[i + 3] == 64;
    CHECK(gloss.size() > 50);   // the materials' own
    CHECK(standIns > 500);
    CHECK(one.standIns > 700);
    for (const Way way : {Way::Together, Way::OnThreads}) {
        Picture all;
        CHECK(draw(way, What::Normals, all));
        size_t differ = 0;
        for (size_t i = 0; i < one.px.size(); i += 4) differ += std::memcmp(&one.px[i], &all.px[i], 4) != 0;
        CHECK_EQ(differ, 0u);
        CHECK(all.draws < 60);
        CHECK(all.standIns > 3 && all.standIns < 30);
        CHECK(all.counts.writes < 20);
    }
}

// A job is done once by the time it is waited for, whoever does it; also with every thread busy.
CM_TEST(world_game_list, work_handed_to_other_threads_is_done_once_and_waited_for) {
    for (const bool alone : {true, false}) {
        FrameWorkers w;
        w.set_alone(alone);
        for (int round = 0; round < 200; ++round) {
            std::array<std::atomic<int>, 40> did{};
            {
                std::vector<FrameWorkers::Job> jobs;
                for (size_t k = 0; k < did.size(); ++k)
                    jobs.push_back(w.post([&did, k, round] {
                        if (round == 0) std::this_thread::sleep_for(std::chrono::milliseconds(k % 3));
                        ++did[k];
                    }));
                jobs[5].wait();
                CHECK_EQ(did[5].load(), 1);
                jobs[5].wait();   // again: nothing
            }   // gone: waited for
            for (const auto& n : did) CHECK_EQ(n.load(), 1);
            w.run(did.size(), [&](size_t k) { ++did[k]; });
            for (const auto& n : did) CHECK_EQ(n.load(), 2);
            w.run(0, [&](size_t) { CHECK(false); });
        }
    }
}

// How far into its constants a shader reads: what lies behind is not sent.
CM_TEST(world_game_list, a_shaders_constants_end_where_it_stops_reading) {
    CHECK_EQ(shader_constants_read(compile("cbuffer C : register(b0) { float4 a; float4 b; float4 rest[500]; };"
                                           "float4 main() : SV_Target { return a + b; }", "ps_5_0")), 32u);
    CHECK_EQ(shader_constants_read(compile("cbuffer C : register(b0) { float4 a; float4 rest[500]; };"
                                           "float4 main(float4 p : SV_Position) : SV_Target { return a + rest[uint(p.x) % 500]; }", "ps_5_0")), SIZE_MAX);
    CHECK_EQ(shader_constants_read({}), SIZE_MAX);
}
