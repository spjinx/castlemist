/// @file
/// @brief The see-through shapes over the world (world_change_look.h).

#include "world_change_look.h"

#include "detail/shader_compile.h"
#include "world_props.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace castlemist::render {
namespace cw = castlemist::world;

namespace {

constexpr const char* kShape = R"(
cbuffer WorldCB : register(b0) {
    row_major float4x4 uViewProj;
    float3 uSunDir;     float uExposure;
    float3 uSunCol;     float uAoStrength;
    float3 uSkyCol;     float uFogStart;
    float3 uGroundCol;  float uFogEnd;
    float3 uFogCol;     float _pad0;
    float3 uCamPos;     float _pad1;
};
struct VSIn {
    float3 pos : POSITION;
    float4 nao : NORMAL;
    float4 r0  : TEXCOORD0;
    float4 r1  : TEXCOORD1;
    float4 r2  : TEXCOORD2;
    float4 tint: TEXCOORD3;   // the colour, and how solid it is
};
struct VSOut {
    float4 pos : SV_POSITION;
    float3 nrm : NORMAL;
    float3 wp  : TEXCOORD0;
    float4 tint: TEXCOORD1;
};
VSOut VSMain(VSIn i) {
    float4 p = float4(i.pos, 1.0);
    VSOut o;
    o.wp  = float3(dot(p, i.r0), dot(p, i.r1), dot(p, i.r2));
    float3 n = i.nao.xyz * 2.0 - 1.0;
    o.nrm = float3(dot(n, i.r0.xyz), dot(n, i.r1.xyz), dot(n, i.r2.xyz));
    o.pos = mul(float4(o.wp, 1.0), uViewProj);
    o.tint = i.tint;
    return o;
}
float4 PSMain(VSOut i) : SV_Target {
    float3 N = normalize(i.nrm + float3(0, 0, 1e-6));
    float3 V = normalize(uCamPos - i.wp);
    float edge = pow(1.0 - abs(dot(N, V)), 2.5);         // where it turns away: its outline
    float light = 0.72 + 0.28 * saturate(-N.z * 0.5 + 0.5);   // up is -Z
    float3 col = lerp(i.tint.rgb * light, saturate(i.tint.rgb * 1.15 + 0.1), edge);
    return float4(col, lerp(i.tint.a, max(i.tint.a, 0.92), edge));
}
)";

/// A box from -1 to 1. Its sides share no corner, so each has the normal of its own.
cw::CollisionMesh box_mesh() {
    cw::CollisionMesh m;
    for (int axis = 0; axis < 3; ++axis)
        for (const float side : {-1.0f, 1.0f}) {
            const auto first = static_cast<uint32_t>(m.verts.size() / 3);
            for (const auto& [u, v] : {std::pair{-1.0f, -1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f}}) {
                float p[3];
                p[axis] = side;
                p[(axis + 1) % 3] = side * u;
                p[(axis + 2) % 3] = v;
                m.verts.insert(m.verts.end(), p, p + 3);
            }
            for (const uint32_t k : {0u, 1u, 2u, 0u, 2u, 3u}) m.indices.push_back(first + k);
        }
    return m;
}

} // namespace

void ChangeLook::set(std::shared_ptr<const Shapes> shapes) {
    shapes_ = std::move(shapes);
    placed_ = false;
    if (on()) return;
    groups_.clear();
    meshes_.clear();
}

bool ChangeLook::make(ID3D11Device* dev) {
    if (raster_) return true;
    if (failed_) return false;
    failed_ = true;   // until all of it is there
    const D3D11_INPUT_ELEMENT_DESC el[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"TEXCOORD", 2, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"TEXCOORD", 3, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 48, D3D11_INPUT_PER_INSTANCE_DATA, 1},
    };
    Microsoft::WRL::ComPtr<ID3DBlob> v, p;
    if (FAILED(compile_shader(kShape, "VSMain", "vs_5_0", &v)) || FAILED(compile_shader(kShape, "PSMain", "ps_5_0", &p)) ||
        FAILED(dev->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &vs_)) ||
        FAILED(dev->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &ps_)) ||
        FAILED(dev->CreateInputLayout(el, ARRAYSIZE(el), v->GetBufferPointer(), v->GetBufferSize(), &il_)))
        return false;
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;   // no winding assumption, as everywhere in this view
    rd.DepthClipEnable = TRUE;
    rd.DepthBias = -16;              // it wins over the same surface drawn before
    rd.SlopeScaledDepthBias = -1.0f;
    if (FAILED(dev->CreateRasterizerState(&rd, &raster_))) return false;
    failed_ = false;
    return true;
}

void ChangeLook::place_all(ID3D11Device* dev, const std::vector<InstCPU>& props) {
    // Again while models are still coming in.
    const bool again = placed_;
    if (again && waiting_ == 0) return;
    if (!again) {
        groups_.clear();
        meshes_.clear();
    }
    placed_ = true;
    std::vector<uint32_t> at;   // scene prop -> props
    for (uint32_t i = 0; i < props.size(); ++i) {
        if (props[i].source >= at.size()) at.resize(props[i].source + size_t{1}, UINT32_MAX);
        at[props[i].source] = i;
    }
    std::map<const void*, int> mesh_of;
    const auto mesh = [&](const void* key, auto&& prepared) {
        const auto [it, fresh] = mesh_of.try_emplace(key, -1);
        if (!fresh) return it->second;
        MeshGPU m;
        if (const PreparedModel* p = prepared(); p && p->ok && upload_mesh(dev, *p, m)) {
            it->second = static_cast<int>(meshes_.size());
            meshes_.push_back(std::move(m));
        }
        return it->second;
    };
    waiting_ = 0;
    for (Group& g : groups_) g.props.clear();
    for (const WorldChangeShape& s : *shapes_) {
        const float solid = std::clamp(s.solid, 0.0f, 0.99f);   // at 1 the batch would not blend
        const auto have = std::ranges::find_if(groups_, [&](const Group& g) { return g.color == s.color && g.solid == solid; });
        Group& g = have != groups_.end() ? *have : groups_.emplace_back(Group{s.color, solid, {}, {}});
        if (s.prop >= 0) {
            const auto prop = static_cast<size_t>(s.prop);
            if (prop >= at.size() || at[prop] == UINT32_MAX) continue;
            const InstCPU& in = props[at[prop]];
            if (!in.ready) ++waiting_;
            g.props.push_back(in);
            g.props.back().hide = false;   // it shows with its layer off too
            continue;
        }
        if (again) continue;
        PreparedModel made;
        const int m = s.model  ? mesh(s.model.get(), [&] { return s.model.get(); })
                      : s.mesh ? mesh(s.mesh.get(), [&] { made = prepare_collision_mesh(*s.mesh); return &made; })
                               : mesh(nullptr, [&] { made = prepare_collision_mesh(box_mesh()); return &made; });
        if (m < 0 || !finite16(s.world.data())) continue;
        InstCPU in;
        in.mesh = static_cast<uint32_t>(m);
        in.world = colmajor_to_rowvec(s.world.data());
        in.scale = max_column_length(in.world.m);
        place(in, meshes_[in.mesh]);
        in.ready = true;
        g.own.push_back(in);
    }
}

int ChangeLook::paint(ID3D11Device* dev, ID3D11DeviceContext* ctx, const std::vector<InstCPU>& props, const std::vector<MeshGPU>& models,
                      const WorldCamera& cam, float farD, const float planes[6][4], ID3D11BlendState* blend, ID3D11DepthStencilState* noWrite,
                      ID3D11DepthStencilState* normal, size_t& tris) {
    if (!on() || !make(dev)) return 0;
    place_all(dev, props);
    batch_.clear();
    own_.clear();
    int seen = 0;
    for (const Group& g : groups_) {
        seen += batch_.cull_into(g.props, models, g.color.data(), g.solid, cam, farD, planes);
        seen += own_.cull_into(g.own, meshes_, g.color.data(), g.solid, cam, farD, planes);
    }
    if (seen == 0) return 0;
    ctx->RSSetState(raster_.Get());
    const InstPipeline pl{il_.Get(), vs_.Get(), ps_.Get(), blend, noWrite, normal};
    return batch_.draw(dev, ctx, pl, tris) + own_.draw(dev, ctx, pl, tris);
}

} // namespace castlemist::render
