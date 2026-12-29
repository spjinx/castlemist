/// @file
/// @brief The cinematic viewer's 3D picture (castlemist/render/cine_view.h). The map is
///        drawn with WorldView's own shaders and instanced batches (world_view_shaders.h,
///        world_draw.h); the actors with its skinned shader, faded by their opacity.

#include "castlemist/render/cine_view.h"

#include "castlemist/exportgltf/blend_mode.h"
#include "castlemist/exportgltf/world_lods.h"
#include "castlemist/extract/map_types.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/native/granny_pose.hpp"
#include "castlemist/render/device_maker.h"
#include "castlemist/render/world_sky.h"
#include "castlemist/world/terrain.h"
#include "castlemist/world/terrain_blend.h"
#include "castlemist/world/terrain_mesh.h"

#include "detail/light_calib.h"
#include "detail/mesh_bake.h"
#include "world_camera.h"
#include "world_draw.h"
#include "world_materials.h"
#include "world_props.h"
#include "world_view_shaders.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <string>

namespace castlemist::render {

using Microsoft::WRL::ComPtr;

namespace {

constexpr float kGroundTint[3] = {0.52f, 0.56f, 0.46f};
constexpr float kPlainTint[3] = {0.78f, 0.76f, 0.72f};
constexpr float kBack[4] = {0.10f, 0.11f, 0.13f, 1.0f};

/// world_view_shaders.h's WorldCB (register b0).
struct WorldCB {
    Mat4 viewProj;
    float sunDir[3];    float exposure;
    float sunCol[3];    float aoStrength;
    float skyCol[3];    float fogStart;
    float groundCol[3]; float fogEnd;
    float fogCol[3];    float _pad0;
    float camPos[3];    float _pad1;
    float albedo[3];    float _pad2;
    float matSunCol[3]; float _pad3;
    float matSkyCol[3]; float _pad4;
};
static_assert(sizeof(WorldCB) % 16 == 0);

/// kTerrainMat's vertex and ChunkCB.
struct GroundVtx {
    float px, py, pz;
    uint8_t nx, ny, nz, ao;
    uint16_t s, t;
};
static_assert(sizeof(GroundVtx) == 20);
struct ChunkCB {
    float pickerOffset[2]; float pickerScale; float groundRepeats;
    float present[4];
    float normalMaps; float specPower; float albedoOnly; float groundRepeats0;
};
struct MatCB {
    float uvOffset[2]; float uvSet; float alphaMode;
    float textured; float tint[3];
};
static_assert(sizeof(MatCB) == kMatCBBytes);
struct SkinCB {
    uint32_t base, count, pad[2];
};
static_assert(sizeof(SkinCB) == kSkinCBBytes);
struct InstVtx {
    float r0[4], r1[4], r2[4], tint[4];
};

/// The skinned shaders with an opacity: i.tint.a scales what the material leaves on screen.
constexpr const char* kFade = R"(
float4 PSActor(VSOut i) : SV_Target {
    float4 c = PSMain(i);
    float o = i.tint.a;
    if (uAlphaMode >= 6) { float n = (uAlphaMode == 7) ? 0.5 : 1.0; return float4(lerp(n.xxx, c.rgb, o), 1.0); }
    if (uAlphaMode == 4 || uAlphaMode == 5) c.rgb *= o;
    c.a *= o;
    return c;
}
float4 PSActorAo(VSOut i) : SV_Target {
    float4 c = PSAo(i);
    return float4(c.rgb, i.tint.a);
}
)";

/// A plain floor with a grid, fading out far away.
constexpr const char* kFloor = R"(
cbuffer FloorCB : register(b0) {
    row_major float4x4 uViewProj;
    float3 uAt; float uCell;
    float3 uCam; float uReach;
};
struct VSOut { float4 pos : SV_POSITION; float2 xy : TEXCOORD0; float3 wp : TEXCOORD1; };
VSOut VSMain(uint id : SV_VertexID) {
    float2 q = float2((id == 1 || id == 3 || id == 5) ? 1 : -1, (id == 2 || id == 4 || id == 5) ? 1 : -1);
    VSOut o;
    o.wp = float3(uCam.xy + q * uReach, uAt.z);
    o.xy = (o.wp.xy - uAt.xy) / uCell;
    o.pos = mul(float4(o.wp, 1.0), uViewProj);
    return o;
}
float grid(float2 p) {
    float2 w = max(fwidth(p), 1e-5);
    float2 d = abs(frac(p - 0.5) - 0.5) / w;
    return (1.0 - saturate(min(d.x, d.y) - 0.3)) * saturate(1.0 - max(w.x, w.y) * 2.0);
}
float4 PSMain(VSOut i) : SV_Target {
    float line_ = max(grid(i.xy) * 0.5, grid(i.xy / 10.0));
    float3 c = lerp(float3(0.155, 0.165, 0.19), float3(0.33, 0.35, 0.40), line_);
    float fade = saturate(1.0 - distance(i.wp, uCam) / uReach * 1.25);
    return float4(c, fade);
}
)";
struct FloorCB {
    Mat4 viewProj;
    float at[3]; float cell;
    float cam[3]; float reach;
};

struct GroundChunk {
    ComPtr<ID3D11Buffer> vb, ib;
    UINT count = 0;
    float center[3]{}, radius = 0;
    bool resolved = false;
    float pageOffset[2]{}, pageScale = 0, repeats = 0, repeats0 = 0;
    uint32_t color[4]{}, normal[4]{}, page = 0, page2 = 0;
    ComPtr<ID3D11ShaderResourceView> solid, solid2;
};

bool in_view(const float c[3], float r, const float planes[6][4]) {
    for (int p = 0; p < 6; ++p)
        if (planes[p][0] * c[0] + planes[p][1] * c[1] + planes[p][2] * c[2] + planes[p][3] < -r) return false;
    return true;
}

bool blended(WorldAlpha a) { return a != WorldAlpha::Opaque && a != WorldAlpha::Clip && a != WorldAlpha::Unmapped; }

/// The state word multiplies twice what is there (DstColor / SrcColor).
bool relief(const ModelMaterialCPU& m) {
    namespace eg = castlemist::exportgltf;
    return m.blendWord && eg::decode_blend(*m.blendWord, true, false, false).preset == eg::BlendPreset::Multiplicative2x;
}

/// What the material pass needs of a model's materials (as WorldView::add_models).
void take_materials(MeshGPU& mesh, const ModelPreview& m, const std::vector<uint8_t>& tinted = {}) {
    const std::vector<PropMaterial> pms = prop_materials(m);
    mesh.materials.resize(pms.size());
    for (size_t k = 0; k < pms.size(); ++k) {
        mesh.materials[k].m = pms[k];
        mesh.materials[k].blends = word_blends(m.materials[k]);
        // Light and shade on what is behind it, out of a normal map (AMAT 157432). Drawn as a
        // colour it is a solid blue ground, so it is left out.
        if (relief(m.materials[k])) mesh.materials[k].m.textured = false;
        mesh.materials[k].takesTint = k < tinted.size() && tinted[k];
        for (int f = 0; f < 8; ++f)
            mesh.materials[k].alphaBy[f] = world_alpha_mode(m.materials[k], (f & 1) != 0, (f & 2) != 0, (f & 4) != 0);
    }
}

} // namespace

struct CineView::Impl {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    bool gone = false;

    int w = 0, h = 0;
    ComPtr<ID3D11Texture2D> color, resolved, depth, read;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11DepthStencilView> dsv;
    UINT samples = 1;

    struct Pipe {
        ComPtr<ID3D11InputLayout> il;
        ComPtr<ID3D11VertexShader> vs;
        ComPtr<ID3D11PixelShader> ps, ao;
    };
    Pipe ground, groundMat, inst, prop, actor, sky, floor;
    ComPtr<ID3D11Buffer> cb, cbChunk, cbMat, cbSkin, cbSky, cbFloor, instVb, noSkin, paletteBuf;
    ComPtr<ID3D11ShaderResourceView> paletteSrv, flatNormal;
    UINT paletteCap = 0;
    ComPtr<ID3D11SamplerState> wrap, clampS, skyS;
    ComPtr<ID3D11RasterizerState> rs;
    ComPtr<ID3D11DepthStencilState> dss, dssRead, dssOff;
    ComPtr<ID3D11BlendState> blend[static_cast<int>(WorldAlpha::Count)];

    TextureCache textures;
    WorldMaterialSettings mat;
    bool world = false;
    std::vector<GroundChunk> chunks;
    PropSwapSlots swaps;
    std::vector<MeshGPU> models;
    std::vector<uint8_t> tried;
    std::vector<std::vector<uint32_t>> instOf;
    std::vector<InstCPU> props;
    std::vector<MeshGPU> waterMesh;
    std::vector<InstCPU> waterInst;
    float sunDir[3]{}, sunColor[3]{}, fillColor[3]{}, sunIntensity = 1, fillIntensity = 1;
    ComPtr<ID3D11ShaderResourceView> skySrv;
    float horizon[3]{};
    InstancedBatch propBatch, waterBatch;

    struct ActorMesh {
        MeshGPU mesh;
        UINT bones = 0;
    };
    std::vector<ActorMesh> actorMeshes;
    CineViewStats st;

    ComPtr<ID3DBlob> compile(const std::string& src, const char* entry, const char* target) {
        ComPtr<ID3DBlob> code, err;
        if (FAILED(D3DCompile(src.data(), src.size(), "cine_view", nullptr, nullptr, entry, target, 0, 0, &code, &err))) {
            if (err) OutputDebugStringA(static_cast<const char*>(err->GetBufferPointer()));
            return nullptr;
        }
        return code;
    }
    bool pixel(const std::string& src, const char* entry, ComPtr<ID3D11PixelShader>& ps) {
        const auto b = compile(src, entry, "ps_5_0");
        return b && SUCCEEDED(dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &ps));
    }
    bool pipe(const std::string& src, const char* entry, const std::vector<D3D11_INPUT_ELEMENT_DESC>& el, Pipe& p) {
        const auto v = compile(src, "VSMain", "vs_5_0");
        if (!v || FAILED(dev->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &p.vs))) return false;
        if (!el.empty() && FAILED(dev->CreateInputLayout(el.data(), static_cast<UINT>(el.size()), v->GetBufferPointer(),
                                                         v->GetBufferSize(), &p.il)))
            return false;
        return pixel(src, entry, p.ps);
    }
    bool constant(UINT bytes, ComPtr<ID3D11Buffer>& b) {
        D3D11_BUFFER_DESC bd{};
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.ByteWidth = bytes;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        return SUCCEEDED(dev->CreateBuffer(&bd, nullptr, &b));
    }
    void write(ID3D11Buffer* b, const void* data, size_t bytes) {
        D3D11_MAPPED_SUBRESOURCE ms;
        if (FAILED(ctx->Map(b, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return;
        std::memcpy(ms.pData, data, bytes);
        ctx->Unmap(b, 0);
    }
    ComPtr<ID3D11ShaderResourceView> texel(const uint8_t rgba[4]) {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = td.Height = td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA sd{rgba, 4, 0};
        ComPtr<ID3D11Texture2D> t;
        ComPtr<ID3D11ShaderResourceView> v;
        if (SUCCEEDED(dev->CreateTexture2D(&td, &sd, &t))) dev->CreateShaderResourceView(t.Get(), nullptr, &v);
        return v;
    }

    bool make_device() {
        if (const DeviceMaker& maker = device_maker()) return SUCCEEDED(maker(nullptr, nullptr, &dev, &ctx));
        for (const D3D_DRIVER_TYPE type : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
            const D3D_FEATURE_LEVEL want = D3D_FEATURE_LEVEL_11_0;
            if (SUCCEEDED(D3D11CreateDevice(nullptr, type, nullptr, 0, &want, 1, D3D11_SDK_VERSION, &dev, nullptr, &ctx)))
                return true;
        }
        return false;
    }

    bool make_pipeline() {
        using namespace world_shaders;
        constexpr auto V = D3D11_INPUT_PER_VERTEX_DATA;
        constexpr auto I = D3D11_INPUT_PER_INSTANCE_DATA;
        const std::vector<D3D11_INPUT_ELEMENT_DESC> base{{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, V, 0},
                                                         {"NORMAL", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 12, V, 0}};
        auto gm = base;
        gm.push_back({"TEXCOORD", 0, DXGI_FORMAT_R16G16_UNORM, 0, 16, V, 0});
        auto in = base;
        for (UINT k = 0; k < 4; ++k) in.push_back({"TEXCOORD", k, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16 * k, I, 1});
        auto pr = in;
        pr.push_back({"TEXCOORD", 4, DXGI_FORMAT_R32G32_FLOAT, 0, 16, V, 0});
        pr.push_back({"TEXCOORD", 5, DXGI_FORMAT_R32G32_FLOAT, 0, 24, V, 0});
        auto sk = pr;
        sk.push_back({"BLENDINDICES", 0, DXGI_FORMAT_R8G8B8A8_UINT, 2, 0, V, 0});
        sk.push_back({"BLENDWEIGHT", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 2, 4, V, 0});
        const std::string skinned = prop_skinned_source() + kFade;
        if (!pipe(kTerrain, "PSMain", base, ground) || !pipe(kTerrainMat, "PSMain", gm, groundMat) ||
            !pipe(kInstanced, "PSMain", in, inst) || !pipe(kPropMat, "PSMain", pr, prop) ||
            !pipe(skinned, "PSActor", sk, actor) || !pixel(skinned, "PSActorAo", actor.ao) || !pipe(kSky, "PSMain", {}, sky) ||
            !pipe(kFloor, "PSMain", {}, floor))
            return false;
        if (!constant(sizeof(WorldCB), cb) || !constant(sizeof(ChunkCB), cbChunk) || !constant(kMatCBBytes, cbMat) ||
            !constant(kSkinCBBytes, cbSkin) || !constant(sizeof(Mat4) + 16, cbSky) || !constant(sizeof(FloorCB), cbFloor))
            return false;
        D3D11_BUFFER_DESC bd{};
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.ByteWidth = sizeof(InstVtx);
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(dev->CreateBuffer(&bd, nullptr, &instVb))) return false;
        const SkinVtx none{};
        bd.Usage = D3D11_USAGE_IMMUTABLE;
        bd.ByteWidth = sizeof none;
        bd.CPUAccessFlags = 0;
        const D3D11_SUBRESOURCE_DATA sd{&none, 0, 0};
        if (FAILED(dev->CreateBuffer(&bd, &sd, &noSkin))) return false;

        D3D11_SAMPLER_DESC sm{};
        sm.Filter = D3D11_FILTER_ANISOTROPIC;
        sm.MaxAnisotropy = 8;
        sm.AddressU = sm.AddressV = sm.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        sm.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sm.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(dev->CreateSamplerState(&sm, &wrap))) return false;
        sm.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sm.AddressV = sm.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        if (FAILED(dev->CreateSamplerState(&sm, &skyS))) return false;
        sm.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        if (FAILED(dev->CreateSamplerState(&sm, &clampS))) return false;
        const uint8_t flat[4] = {128, 128, 255, 0};
        if (!(flatNormal = texel(flat))) return false;

        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthClipEnable = TRUE;
        rd.MultisampleEnable = TRUE;
        if (FAILED(dev->CreateRasterizerState(&rd, &rs))) return false;
        D3D11_DEPTH_STENCIL_DESC dd{};
        dd.DepthEnable = TRUE;
        dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        dd.DepthFunc = D3D11_COMPARISON_LESS;
        if (FAILED(dev->CreateDepthStencilState(&dd, &dss))) return false;
        dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        if (FAILED(dev->CreateDepthStencilState(&dd, &dssRead))) return false;
        dd.DepthEnable = FALSE;
        if (FAILED(dev->CreateDepthStencilState(&dd, &dssOff))) return false;

        // WorldView's colour factors; the picture's alpha is not used.
        const struct { WorldAlpha a; D3D11_BLEND src, dst; } modes[] = {
            {WorldAlpha::Blend, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA},
            {WorldAlpha::Additive, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_ONE},
            {WorldAlpha::AdditiveOne, D3D11_BLEND_ONE, D3D11_BLEND_ONE},
            {WorldAlpha::Premultiplied, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA},
            {WorldAlpha::Multiply, D3D11_BLEND_DEST_COLOR, D3D11_BLEND_ZERO},
            {WorldAlpha::Multiply2x, D3D11_BLEND_DEST_COLOR, D3D11_BLEND_SRC_COLOR},
        };
        for (const auto& m : modes) {
            D3D11_BLEND_DESC bl{};
            auto& t = bl.RenderTarget[0];
            t.BlendEnable = TRUE;
            t.SrcBlend = m.src;
            t.DestBlend = m.dst;
            t.BlendOp = t.BlendOpAlpha = D3D11_BLEND_OP_ADD;
            t.SrcBlendAlpha = D3D11_BLEND_ZERO;
            t.DestBlendAlpha = D3D11_BLEND_ONE;
            t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
            if (FAILED(dev->CreateBlendState(&bl, &blend[static_cast<int>(m.a)]))) return false;
        }
        return true;
    }

    bool resize(int nw, int nh) {
        if (nw == w && nh == h && rtv) return true;
        rtv.Reset(); dsv.Reset(); color.Reset(); resolved.Reset(); depth.Reset(); read.Reset();
        w = nw;
        h = nh;
        samples = 1;
        UINT q = 0, qd = 0;
        if (SUCCEEDED(dev->CheckMultisampleQualityLevels(DXGI_FORMAT_R8G8B8A8_UNORM, 4, &q)) && q &&
            SUCCEEDED(dev->CheckMultisampleQualityLevels(DXGI_FORMAT_D32_FLOAT, 4, &qd)) && qd &&
            dev->GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_0)
            samples = 4;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = static_cast<UINT>(w);
        td.Height = static_cast<UINT>(h);
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = samples;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET;
        bool ok = SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &color)) &&
                  SUCCEEDED(dev->CreateRenderTargetView(color.Get(), nullptr, &rtv));
        td.Format = DXGI_FORMAT_D32_FLOAT;
        td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        ok = ok && SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &depth)) &&
             SUCCEEDED(dev->CreateDepthStencilView(depth.Get(), nullptr, &dsv));
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.BindFlags = D3D11_BIND_RENDER_TARGET;
        ok = ok && SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &resolved));
        td.BindFlags = 0;
        td.Usage = D3D11_USAGE_STAGING;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ok = ok && SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &read));
        if (!ok) rtv.Reset();
        return ok;
    }

    // ------------------------------------------------------------- the map --

    void add_chunk(const castlemist::world::Terrain& t, size_t ci) {
        const castlemist::world::TerrainChunk& c = t.chunks[ci];
        const int n = c.samples;
        if (n < 2 || c.heights.size() != static_cast<size_t>(n) * n) return;
        const std::vector<float> nrm = castlemist::world::chunk_normals(t, ci);
        const std::vector<uint32_t> idx = castlemist::world::terrain_grid_indices(c);
        if (nrm.size() != c.heights.size() * 3 || idx.empty()) return;
        const float x0 = c.rect[0], y0 = c.rect[1], x1 = c.rect[2], y1 = c.rect[3];
        std::vector<GroundVtx> v(c.heights.size());
        float lo = 1e30f, hi = -1e30f;
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const size_t k = static_cast<size_t>(j) * n + i;
                const float fs = float(i) / float(n - 1), ft = float(j) / float(n - 1);
                GroundVtx& o = v[k];
                o = {x0 + (x1 - x0) * fs, y1 - (y1 - y0) * ft, c.heights[k], enc_n(nrm[k * 3]), enc_n(nrm[k * 3 + 1]),
                     enc_n(nrm[k * 3 + 2]), 255, uint16_t(std::lround(65535.0f * fs)), uint16_t(std::lround(65535.0f * ft))};
                if (std::isfinite(o.pz)) lo = std::min(lo, o.pz), hi = std::max(hi, o.pz);
            }
        if (lo > hi) return;
        GroundChunk g;
        D3D11_BUFFER_DESC bd{};
        bd.Usage = D3D11_USAGE_IMMUTABLE;
        bd.ByteWidth = static_cast<UINT>(v.size() * sizeof v[0]);
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA sd{v.data(), 0, 0};
        if (FAILED(dev->CreateBuffer(&bd, &sd, &g.vb))) return;
        bd.ByteWidth = static_cast<UINT>(idx.size() * 4);
        bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        sd.pSysMem = idx.data();
        if (FAILED(dev->CreateBuffer(&bd, &sd, &g.ib))) return;
        g.count = static_cast<UINT>(idx.size());
        const float mid[3] = {(x0 + x1) / 2, (y0 + y1) / 2, (lo + hi) / 2};
        std::memcpy(g.center, mid, sizeof mid);
        g.radius = std::hypot(std::hypot(x1 - x0, y1 - y0), hi - lo) / 2;
        const castlemist::world::TerrainMaterial& m = c.material;
        g.resolved = m.resolved;
        std::memcpy(g.pageOffset, m.pickerOffset, sizeof g.pageOffset);
        g.pageScale = m.pickerScale;
        g.repeats = castlemist::world::ground_repeats_of_set(m, 1, mat.groundRepeatsPerChunk);
        g.repeats0 = castlemist::world::ground_repeats(m, 0, mat.groundRepeatsPerChunk);
        for (size_t k = 0; k < 4; ++k) {
            g.color[k] = k < m.textureFileIds.size() ? m.textureFileIds[k] : 0;
            g.normal[k] = k < m.normalFileIds.size() ? m.normalFileIds[k] : 0;
        }
        g.page = m.pickerFileId;
        g.page2 = m.picker2FileId;
        if (m.resolved && !g.page) g.solid = texel(m.pickerSolid);
        if (m.resolved && !g.page2) g.solid2 = texel(m.picker2Solid);
        chunks.push_back(std::move(g));
    }

    ID3D11ShaderResourceView* page(uint32_t id, const ComPtr<ID3D11ShaderResourceView>& solid) const {
        return id ? textures.srv(id, false) : solid.Get();
    }
    bool painted(const GroundChunk& g) const {
        if (!g.resolved || !(g.pageScale > 0) || !page(g.page, g.solid) || !page(g.page2, g.solid2)) return false;
        bool any = false;
        for (uint32_t id : g.color) {
            if (id && textures.state(id) != TextureCache::State::Ready) return false;
            any = any || id != 0;
        }
        return any;
    }

    void common_state() {
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ID3D11Buffer* cbs[2] = {cb.Get(), cbChunk.Get()};
        ctx->VSSetConstantBuffers(0, 2, cbs);
        ctx->PSSetConstantBuffers(0, 2, cbs);
        ID3D11SamplerState* ss[2] = {wrap.Get(), clampS.Get()};
        ctx->PSSetSamplers(0, 2, ss);
        ctx->OMSetDepthStencilState(dss.Get(), 0);
        ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
        ctx->RSSetState(rs.Get());
    }

    void draw_ground(const float planes[6][4]) {
        for (const GroundChunk& g : chunks) {
            if (!in_view(g.center, g.radius, planes)) continue;
            const bool full = painted(g);
            const Pipe& p = full ? groundMat : ground;
            ctx->IASetInputLayout(p.il.Get());
            ctx->VSSetShader(p.vs.Get(), nullptr, 0);
            ctx->PSSetShader(p.ps.Get(), nullptr, 0);
            if (full) {
                ChunkCB c{};
                std::memcpy(c.pickerOffset, g.pageOffset, sizeof c.pickerOffset);
                c.pickerScale = g.pageScale;
                c.groundRepeats = g.repeats;
                c.groundRepeats0 = g.repeats0;
                c.normalMaps = mat.terrainNormalMaps ? 1.0f : 0.0f;
                c.specPower = mat.terrainSpecPower;
                ID3D11ShaderResourceView* srv[10] = {};
                for (int k = 0; k < 4; ++k) {
                    c.present[k] = g.color[k] ? 1.0f : 0.0f;
                    srv[k] = g.color[k] ? textures.srv(g.color[k], mat.srgbColourTextures) : nullptr;
                    ID3D11ShaderResourceView* n = g.normal[k] ? textures.srv(g.normal[k], false) : nullptr;
                    srv[6 + k] = n ? n : flatNormal.Get();
                }
                srv[4] = page(g.page, g.solid);
                srv[5] = page(g.page2, g.solid2);
                write(cbChunk.Get(), &c, sizeof c);
                ctx->PSSetShaderResources(0, 10, srv);
            }
            const UINT stride = sizeof(GroundVtx), offset = 0;
            ctx->IASetVertexBuffers(0, 1, g.vb.GetAddressOf(), &stride, &offset);
            ctx->IASetIndexBuffer(g.ib.Get(), DXGI_FORMAT_R32_UINT, 0);
            ctx->DrawIndexed(g.count, 0, 0);
            ++st.chunks;
        }
        ID3D11ShaderResourceView* none[10] = {};
        ctx->PSSetShaderResources(0, 10, none);
    }

    void add_prop(uint32_t model, uint32_t source, const float world16[16], size_t modelCount,
                  const castlemist::world::PropInstance* p = nullptr) {
        if (model >= modelCount || !finite16(world16)) return;
        InstCPU in;
        in.mesh = model;
        in.source = source;
        in.world = colmajor_to_rowvec(world16);
        in.scale = max_column_length(world16);
        if (p && (in.ownLod = castlemist::exportgltf::prop_lod_override(p->lod1, p->lod2, p->flags, in.lodAt)))
            for (float& at : in.lodAt) at *= in.scale;
        instOf[model].push_back(static_cast<uint32_t>(props.size()));
        props.push_back(in);
    }

    // ---------------------------------------------------------- the actors --

    bool palette(const std::vector<float>& pal) {
        const UINT bones = static_cast<UINT>(pal.size() / 16);
        if (!bones) return true;
        if (!paletteBuf || paletteCap < bones) {
            const UINT cap = std::max<UINT>(bones * 2, 512);
            D3D11_BUFFER_DESC bd{};
            bd.Usage = D3D11_USAGE_DYNAMIC;
            bd.ByteWidth = cap * 64;
            bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
            bd.StructureByteStride = 64;
            D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
            vd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
            vd.Buffer.NumElements = cap;
            paletteBuf.Reset();
            paletteSrv.Reset();
            if (FAILED(dev->CreateBuffer(&bd, nullptr, &paletteBuf)) ||
                FAILED(dev->CreateShaderResourceView(paletteBuf.Get(), &vd, &paletteSrv))) {
                paletteCap = 0;
                return false;
            }
            paletteCap = cap;
        }
        write(paletteBuf.Get(), pal.data(), static_cast<size_t>(bones) * 64);
        return true;
    }

    /// One actor: @p pass 1 what covers, 2 what lets light through.
    void draw_actor(const CineActorDraw& a, int pass, double time) {
        if (a.model < 0 || static_cast<size_t>(a.model) >= actorMeshes.size() || !finite16(a.world.data())) return;
        const ActorMesh& am = actorMeshes[static_cast<size_t>(a.model)];
        const MeshGPU& m = am.mesh;
        const bool fading = a.opacity < 0.996f;
        if (m.subRanges.empty()) return;
        const Mat4 W = colmajor_to_rowvec(a.world.data());
        InstVtx in{};
        float* cols[3] = {in.r0, in.r1, in.r2};
        for (int c = 0; c < 3; ++c)
            for (int r = 0; r < 4; ++r) cols[c][r] = W.m[r * 4 + c];
        std::memcpy(in.tint, kPlainTint, sizeof kPlainTint);
        in.tint[3] = std::clamp(a.opacity, 0.0f, 1.0f);
        write(instVb.Get(), &in, sizeof in);
        const bool posed = m.vbSkin && a.palette.size() / 16 >= am.bones && am.bones && palette(a.palette);
        const SkinCB sk{0, posed ? am.bones : 0, {0, 0}};
        write(cbSkin.Get(), &sk, sizeof sk);
        ctx->VSSetConstantBuffers(2, 1, cbSkin.GetAddressOf());
        ctx->VSSetShaderResources(1, 1, paletteSrv.GetAddressOf());
        ID3D11Buffer* vbs[] = {m.vb.Get(), instVb.Get(), posed ? m.vbSkin.Get() : noSkin.Get()};
        const UINT strides[] = {m.stride, sizeof(InstVtx), posed ? UINT(sizeof(SkinVtx)) : 0u}, offsets[] = {0, 0, 0};
        ctx->IASetVertexBuffers(0, 3, vbs, strides, offsets);
        ctx->IASetIndexBuffer(m.ib.Get(), DXGI_FORMAT_R32_UINT, 0);
        ctx->IASetInputLayout(actor.il.Get());
        ctx->VSSetShader(actor.vs.Get(), nullptr, 0);
        for (const SubRange& r : m.subRanges[0]) {
            ID3D11ShaderResourceView* srv = nullptr;
            WorldAlpha mode = WorldAlpha::Opaque;
            const PropMatGPU* pm = r.material < m.materials.size() ? &m.materials[r.material] : nullptr;
            if (pm && pm->m.textured) {
                srv = textures.srv(pm->m.diffuseFileId, mat.srgbColourTextures);
                if (srv) mode = pm->alphaBy[prop_alpha_index(textures.info(pm->m.diffuseFileId))];
                if (mode == WorldAlpha::Unmapped) srv = nullptr, mode = WorldAlpha::Opaque;
            }
            if (pm && pm->blends && !pm->m.textured) continue;  // a glow or an effect, not a surface
            const bool through = blended(mode) || fading;
            if (through != (pass == 2)) continue;
            MatCB c{};
            c.textured = 1;
            c.tint[0] = c.tint[1] = c.tint[2] = 1;
            if (srv) {
                c.uvSet = static_cast<float>(pm->m.uvSet);
                c.alphaMode = static_cast<float>(mode);
                for (int k = 0; k < 2; ++k) {
                    const double o = pm->m.scrollRate[k] * time / mat.uvScrollUnitSeconds;
                    c.uvOffset[k] = static_cast<float>(o - std::floor(o));
                }
            }
            write(cbMat.Get(), &c, sizeof c);
            ID3D11Buffer* cbs[1] = {cbMat.Get()};
            ctx->VSSetConstantBuffers(1, 1, cbs);
            ctx->PSSetConstantBuffers(1, 1, cbs);
            ctx->PSSetShader(srv ? actor.ps.Get() : actor.ao.Get(), nullptr, 0);
            ctx->PSSetShaderResources(0, 1, &srv);
            // A cut-out or solid surface that fades mixes as plain see-through.
            ID3D11BlendState* b = blended(mode) ? blend[static_cast<int>(mode)].Get()
                                  : fading      ? blend[static_cast<int>(WorldAlpha::Blend)].Get()
                                                : nullptr;
            ctx->OMSetBlendState(b, nullptr, 0xffffffff);
            // A fading solid body still hides its own far side.
            ctx->OMSetDepthStencilState(blended(mode) ? dssRead.Get() : dss.Get(), 0);
            ctx->DrawIndexedInstanced(r.count, 1, r.first, 0, 0);
        }
        ID3D11ShaderResourceView* none = nullptr;
        ctx->PSSetShaderResources(0, 1, &none);
    }

    void draw(const CineFrame& f) {
        st.props = st.chunks = st.actors = 0;
        const D3D11_VIEWPORT vp{0, 0, float(w), float(h), 0, 1};
        ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), dsv.Get());
        ctx->RSSetViewports(1, &vp);
        ctx->ClearRenderTargetView(rtv.Get(), kBack);
        ctx->ClearDepthStencilView(dsv.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
        const float farD = std::max(f.camera.farDist, 1.0f), aspect = float(w) / float(h);
        const Mat4 VP = world_camera_viewproj(f.camera, aspect);
        float planes[6][4];
        frustum_planes(VP, planes);

        WorldCB c{};
        c.viewProj = VP;
        c.exposure = c.aoStrength = 1.0f;
        for (int k = 0; k < 3; ++k) {
            c.camPos[k] = f.camera.pos[k];
            c.albedo[k] = kGroundTint[k];
            c.fogCol[k] = skySrv ? std::pow(std::clamp(horizon[k], 0.0f, 1.0f), 2.2f) : std::pow(kBack[k], 2.2f);
        }
        c.groundCol[0] = 0.07f; c.groundCol[1] = 0.065f; c.groundCol[2] = 0.06f;
        if (world) {
            const Vec3 sun = norm({sunDir[0], sunDir[1], sunDir[2]});
            c.sunDir[0] = sun.x; c.sunDir[1] = sun.y; c.sunDir[2] = sun.z;
            for (int k = 0; k < 3; ++k) c.sunCol[k] = sunColor[k] * 0.55f, c.skyCol[k] = fillColor[k] * 0.28f;
            calibrated_light(sunColor, sunIntensity, fillColor, fillIntensity, 1.0f, c.matSunCol, c.matSkyCol);
            c.fogStart = farD * 0.55f;
            c.fogEnd = farD;
        } else {
            // No map: the scene's light from where the viewer is, with some of it all round.
            Vec3 fwd, right, up;
            world_camera_basis(f.camera, fwd, right, up);
            const Vec3 l = norm({up.x * 0.35f - fwd.x, up.y * 0.35f - fwd.y, up.z * 0.35f - fwd.z});
            c.sunDir[0] = l.x; c.sunDir[1] = l.y; c.sunDir[2] = l.z;
            for (int k = 0; k < 3; ++k) {
                const float v = std::clamp(f.light[k], 0.0f, 2.0f);
                c.matSunCol[k] = 0.75f * v;
                c.matSkyCol[k] = c.groundCol[k] = 0.30f * v;
                c.sunCol[k] = 0.55f * v;
                c.skyCol[k] = 0.26f * v;
            }
            c.fogStart = farD * 1e6f;
            c.fogEnd = farD * 2e6f;
        }
        write(cb.Get(), &c, sizeof c);
        if (skySrv) {
            struct { Mat4 inv; float hz[4]; } s{world_camera_sky_inv_viewproj(f.camera, aspect), {horizon[0], horizon[1], horizon[2], 1}};
            write(cbSky.Get(), &s, sizeof s);
            full_screen(sky, cbSky.Get());
            ctx->PSSetShaderResources(0, 1, skySrv.GetAddressOf());
            ctx->PSSetSamplers(0, 1, skyS.GetAddressOf());
            ctx->OMSetDepthStencilState(dssOff.Get(), 0);
            ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
            ctx->Draw(3, 0);
            ID3D11ShaderResourceView* none = nullptr;
            ctx->PSSetShaderResources(0, 1, &none);
        }
        common_state();
        size_t tris = 0;
        int plain = 0;
        const InstPipeline ao{inst.il.Get(), inst.vs.Get(), inst.ps.Get(), blend[static_cast<int>(WorldAlpha::Blend)].Get(),
                              dssRead.Get(), dss.Get()};
        ID3D11BlendState* blendOf[static_cast<int>(WorldAlpha::Count)];
        for (int k = 0; k < static_cast<int>(WorldAlpha::Count); ++k) blendOf[k] = blend[k].Get();
        const PropMatPipeline pm{ao, prop.il.Get(), prop.vs.Get(), prop.ps.Get(), cbMat.Get(), wrap.Get(), blendOf, &textures,
                                 mat.srgbColourTextures, f.time, mat.uvScrollUnitSeconds};
        bool up = false;
        propBatch.clear();
        waterBatch.clear();
        if (world) {
            draw_ground(planes);
            st.props = propBatch.cull_into(props, models, kPlainTint, 1.0f, f.camera, farD, planes);
            up = propBatch.upload(dev.Get(), ctx.Get());
            if (up) propBatch.draw_materials(ctx.Get(), pm, 1, tris, plain);
        }
        for (const CineActorDraw& a : f.actors) {
            draw_actor(a, 1, f.time);
            ++st.actors;
        }
        if (f.floor) draw_floor(f, VP, farD);
        if (world) {
            common_state();
            waterBatch.cull_into(waterInst, waterMesh, castlemist::world::kFlatWaterTint, castlemist::world::kFlatWaterAlpha,
                                 f.camera, farD, planes);
            waterBatch.draw(dev.Get(), ctx.Get(), ao, tris);
            if (up) propBatch.draw_materials(ctx.Get(), pm, 2, tris, plain);
        }
        // Far ones first.
        std::vector<std::pair<float, const CineActorDraw*>> order;
        for (const CineActorDraw& a : f.actors) {
            float d2 = 0;
            for (int k = 0; k < 3; ++k) d2 += (a.world[12 + k] - f.camera.pos[k]) * (a.world[12 + k] - f.camera.pos[k]);
            order.emplace_back(d2, &a);
        }
        std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        common_state();
        for (const auto& [d2, a] : order) draw_actor(*a, 2, f.time);
        ID3D11ShaderResourceView* none = nullptr;
        ctx->VSSetShaderResources(1, 1, &none);
    }

    void full_screen(const Pipe& p, ID3D11Buffer* constants) {
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(p.vs.Get(), nullptr, 0);
        ctx->PSSetShader(p.ps.Get(), nullptr, 0);
        ctx->VSSetConstantBuffers(0, 1, &constants);
        ctx->PSSetConstantBuffers(0, 1, &constants);
        ctx->RSSetState(rs.Get());
    }

    void draw_floor(const CineFrame& f, const Mat4& VP, float farD) {
        FloorCB c{};
        c.viewProj = VP;
        std::memcpy(c.at, f.floor_at.data(), sizeof c.at);
        c.cell = std::max(f.floor_cell, 1e-3f);
        std::memcpy(c.cam, f.camera.pos, sizeof c.cam);
        c.reach = farD * 0.7f;
        write(cbFloor.Get(), &c, sizeof c);
        full_screen(floor, cbFloor.Get());
        ctx->OMSetBlendState(blend[static_cast<int>(WorldAlpha::Blend)].Get(), nullptr, 0xffffffff);
        ctx->OMSetDepthStencilState(dssRead.Get(), 0);
        ctx->Draw(6, 0);
        common_state();
    }
};

CineView::CineView() : d(std::make_unique<Impl>()) {}
CineView::~CineView() = default;

bool CineView::create() {
    d = std::make_unique<Impl>();
    if (d->make_device() && d->make_pipeline()) return true;
    d = std::make_unique<Impl>();
    return false;
}

bool CineView::lost() const { return d->gone; }

void CineView::close() { d = std::make_unique<Impl>(); }

void CineView::set_world(const castlemist::world::WorldScene& s) {
    if (!d->dev || d->gone) return;
    d->world = true;
    d->chunks.clear();
    d->props.clear();
    d->waterMesh.clear();
    d->waterInst.clear();
    d->swaps.reset(s);
    d->models.assign(d->swaps.size(), MeshGPU{});
    d->tried.assign(s.models.size(), 0);
    d->instOf.assign(s.models.size(), {});
    const auto& L = s.environment.light;
    MapEnvRig rig;  // its defaults: a mild daylight
    for (int k = 0; k < 3; ++k) {
        d->sunDir[k] = L.present ? -L.sunDir[k] : (k == 2 ? -1.0f : 0.4f);  // stored as the way it travels
        d->sunColor[k] = L.present ? L.sunColor[k] : rig.sunColor[k];
        d->fillColor[k] = L.present ? L.fillColor[k] : rig.fillColor[k];
    }
    d->sunIntensity = L.present ? L.sunIntensity : 1.0f;
    d->fillIntensity = L.present ? L.fillIntensity : 1.0f;
    if (s.terrain.present)
        for (size_t i = 0; i < s.terrain.chunks.size(); ++i) d->add_chunk(s.terrain, i);
    for (size_t i = 0; i < s.props.size(); ++i)
        d->add_prop(s.props[i].model, static_cast<uint32_t>(i), s.props[i].world, s.models.size(), &s.props[i]);
    // Trees and rocks the map scatters and gives a body: UINT32_MAX = no swap set of their own.
    for (const auto& z : s.zones.instances)
        if (z.source == castlemist::world::ZoneSource::Collider) d->add_prop(z.model, UINT32_MAX, z.world, s.models.size());
    if (s.water.hasPlane && std::isfinite(s.water.planeZ) && s.hasBounds) {
        PreparedModel q;
        const float x0 = std::min(s.bounds[0], s.bounds[2]), x1 = std::max(s.bounds[0], s.bounds[2]);
        const float y0 = std::min(s.bounds[1], s.bounds[3]), y1 = std::max(s.bounds[1], s.bounds[3]);
        for (const auto& [x, y] : {std::pair{x0, y0}, {x1, y0}, {x0, y1}, {x1, y1}})
            q.verts.push_back({x, y, s.water.planeZ, enc_n(0), enc_n(0), enc_n(-1), 255});
        q.indices = {0, 1, 2, 1, 3, 2};
        q.lodRanges.emplace_back(0u, 6u);
        q.center[0] = (x0 + x1) / 2; q.center[1] = (y0 + y1) / 2; q.center[2] = s.water.planeZ;
        q.radius = std::max(std::hypot(x1 - x0, y1 - y0) / 2, 1.0f);
        q.ok = true;
        MeshGPU m;
        if (upload_mesh(d->dev.Get(), q, m)) {
            d->waterMesh.push_back(std::move(m));
            InstCPU in;
            in.world = identity();
            place(in, d->waterMesh[0]);
            d->waterInst.push_back(in);
        }
    }
}

void CineView::add_models(const std::vector<WorldModelLoad>& batch) {
    if (!d->dev || d->gone) return;
    for (const WorldModelLoad& l : batch) {
        const uint32_t m = l.model;
        if (m >= d->tried.size() || d->tried[m]) continue;
        d->tried[m] = 1;
        if (!l.preview || l.preview->meshes.empty() || !l.prep || !upload_mesh(d->dev.Get(), *l.prep, d->models[m])) continue;
        take_materials(d->models[m], *l.preview, l.tinted);
        for (uint32_t slot : d->swaps.settle(m, *l.preview, l.hidden)) {
            d->models[slot] = d->models[m];
            const castlemist::world::PropSwap& change = d->swaps.changes(slot);
            swap_diffuses(d->models[slot], *l.preview, change.blit);
            recolour(d->models[slot], *l.preview, change.color);
            hide_parts(d->models[slot], change.hidden);
        }
        hide_parts(d->models[m], d->swaps.hidden(m));  // last: the slots above are copies of the whole model
        for (uint32_t pi : d->instOf[m]) {
            InstCPU& in = d->props[pi];
            place(in, d->models[m]);
            if (!in.ownLod) {
                bool fromFile[2];
                castlemist::exportgltf::model_lod_distances(l.preview->lodOverride, in.lodAt, fromFile);
                for (float& at : in.lodAt) at *= in.scale;
            }
            if (in.source != UINT32_MAX) in.mesh = d->swaps.slot_of(in.source, m);
        }
        ++d->st.models;
    }
}

void CineView::add_textures(const std::vector<std::shared_ptr<const CappedTexture>>& batch) {
    if (!d->dev || d->gone) return;
    for (const auto& t : batch)
        if (t) d->textures.add(d->dev.Get(), *t);
    d->st.textures = d->textures.ready();
}

void CineView::set_sky(const std::vector<WorldSkyImage>& modes) {
    if (!d->dev || d->gone) return;
    d->skySrv.Reset();
    for (const WorldSkyImage& m : modes) {
        if (m.width <= 0 || m.height <= 0 || m.rgba.size() < static_cast<size_t>(m.width) * m.height * 4) continue;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = static_cast<UINT>(m.width);
        td.Height = static_cast<UINT>(m.height);
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA sd{m.rgba.data(), static_cast<UINT>(m.width) * 4, 0};
        ComPtr<ID3D11Texture2D> t;
        if (FAILED(d->dev->CreateTexture2D(&td, &sd, &t)) ||
            FAILED(d->dev->CreateShaderResourceView(t.Get(), nullptr, &d->skySrv)))
            continue;
        std::memcpy(d->horizon, m.horizon, sizeof d->horizon);
        if (!m.hasHorizon) world_sky_horizon(m, 0.04f, d->horizon);
        return;
    }
}

int CineView::add_actor_model(const ModelPreview& model, const PreparedModel& prep) {
    if (!d->dev || d->gone) return -1;
    Impl::ActorMesh a;
    if (!upload_mesh(d->dev.Get(), prep, a.mesh)) return -1;
    take_materials(a.mesh, model);
    a.bones = static_cast<UINT>(model.joints.size());
    d->actorMeshes.push_back(std::move(a));
    return static_cast<int>(d->actorMeshes.size()) - 1;
}

bool CineView::render(const CineFrame& f, int width, int height, std::vector<uint8_t>& rgba) {
    constexpr int kMost = 8192;
    if (!d->dev || d->gone || width <= 0 || height <= 0 || width > kMost || height > kMost) return false;
    for (const float v : {f.camera.pos[0], f.camera.pos[1], f.camera.pos[2], f.camera.fwd[0], f.camera.fwd[1], f.camera.fwd[2],
                          f.camera.up[0], f.camera.up[1], f.camera.up[2], f.camera.fovY, f.camera.farDist})
        if (!std::isfinite(v)) return false;
    auto check = [&] {
        if (device_gone(d->dev.Get())) d->gone = true;
        return false;
    };
    if (!d->resize(width, height)) return check();
    d->draw(f);
    if (d->samples > 1)
        d->ctx->ResolveSubresource(d->resolved.Get(), 0, d->color.Get(), 0, DXGI_FORMAT_R8G8B8A8_UNORM);
    else
        d->ctx->CopyResource(d->resolved.Get(), d->color.Get());
    d->ctx->CopyResource(d->read.Get(), d->resolved.Get());
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(d->ctx->Map(d->read.Get(), 0, D3D11_MAP_READ, 0, &ms))) return check();
    if (device_gone(d->dev.Get())) {  // Map can go well all the same, with nothing in it
        d->ctx->Unmap(d->read.Get(), 0);
        return check();
    }
    rgba.resize(static_cast<size_t>(width) * height * 4);
    for (int y = 0; y < height; ++y) {
        uint8_t* row = rgba.data() + static_cast<size_t>(y) * width * 4;
        std::memcpy(row, static_cast<const uint8_t*>(ms.pData) + static_cast<size_t>(y) * ms.RowPitch, static_cast<size_t>(width) * 4);
        for (int x = 0; x < width; ++x) row[x * 4 + 3] = 255;
    }
    d->ctx->Unmap(d->read.Get(), 0);
    return true;
}

CineViewStats CineView::stats() const { return d->st; }

std::vector<float> actor_palette(const ModelPreview& model, int clip, double seconds, float weight, int before,
                                 double before_seconds) {
    if (model.joints.empty()) return {};
    PoseRig rig;
    rig.bones.reserve(model.joints.size());
    for (const ModelJoint& b : model.joints)
        rig.bones.push_back({b.name.c_str(), b.parent, b.localPos, b.localQuat, b.localScale, b.invWorld});
    auto pose = [&](int index, double t) {
        std::vector<float> out(model.joints.size() * 16, 0.0f);
        if (index >= 0 && static_cast<size_t>(index) < model.animClips.size()) {
            const castlemist::granny::Anim& a = model.animClips[static_cast<size_t>(index)];
            const auto byName = castlemist::granny::trackIndexByName(a);
            std::vector<castlemist::granny::PoseXform> x;
            const double end = a.duration > 0 ? a.duration : 0.0;
            castlemist::granny::composePose(rig.bones, &a, static_cast<float>(std::clamp(std::isfinite(t) ? t : 0.0, 0.0, end)),
                                            x, &byName);
            for (size_t i = 0; i < x.size(); ++i) castlemist::granny::skinMatrix(rig.bones[i], x[i], &out[i * 16]);
        }
        for (size_t i = 0; i < model.joints.size(); ++i) {
            bool good = out[i * 16 + 15] != 0.0f;
            for (int k = 0; k < 16; ++k) good = good && std::isfinite(out[i * 16 + k]);
            if (good) continue;
            for (int k = 0; k < 16; ++k) out[i * 16 + k] = k % 5 == 0 ? 1.0f : 0.0f;
        }
        return out;
    };
    std::vector<float> now = pose(clip, seconds);
    if (weight < 1.0f) {
        const float w = std::isfinite(weight) ? std::clamp(weight, 0.0f, 1.0f) : 1.0f;
        const std::vector<float> old = pose(before, before_seconds);
        for (size_t i = 0; i < now.size(); ++i) now[i] = old[i] + (now[i] - old[i]) * w;
    }
    return now;
}

} // namespace castlemist::render
