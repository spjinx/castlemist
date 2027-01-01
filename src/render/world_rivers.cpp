/// @file
/// @brief WorldView's rivers (world_rivers.h). What the game's shaders read is in docs/research/gw2-engine-map-parts.md §3.

#include "world_rivers.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/world/surface_rules.h"
#include "castlemist/world/world_scene.h"

#include "world_shadows_hlsl.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <unordered_set>

namespace castlemist::render {
namespace cw = castlemist::world;
using Microsoft::WRL::ComPtr;

namespace {

/// Lit as the sea of the Materials look (kWater, world_view_shaders.h), so the two match where they meet. The depth, the
/// tint and the ripples follow the game's river shaders (materials 980466, 1261910, 996093 and 1261907).
constexpr const char* kRiver = CM_WORLD_SHADOWS_HLSL R"(
cbuffer WorldCB : register(b0) {
    row_major float4x4 uViewProj;
    float3 uSunDir;     float uExposure;
    float3 uSunCol;     float uAoStrength;
    float3 uSkyCol;     float uFogStart;
    float3 uGroundCol;  float uFogEnd;
    float3 uFogCol;     float _pad0;
    float3 uCamPos;     float _pad1;
    float3 uAlbedo;     float _pad2;
    float3 uMatSunCol;  float _pad3;
    float3 uMatSkyCol;  float _pad4;
};
cbuffer RiverCB : register(b1) {
    float3 uLo; float uDepthMax;     // the box round the reach: its picture lies over it
    float3 uHi; int uStyle;          // 0 colour, 1 clear, 2 glowing, 3 plain, 4 colour without light
    float4 uMove01;                  // how far UV set 0 and 1 have moved
    float2 uMove2; float uOpacity; float uMirror;
    float3 uTint; float uTintShare;
    float4 uBody;                    // clear: the water's own colour and how thick it is; glowing: the glow
    int uHasColour; int uHasSecond; int uRipples; int uHasPicture;
};
Texture2D tColour  : register(t0);
Texture2D tSecond  : register(t1);
Texture2D tRipple0 : register(t2);
Texture2D tRipple1 : register(t3);
Texture2D tPicture : register(t4);
SamplerState sWrap  : register(s0);
SamplerState sClamp : register(s1);

struct VSIn {
    float3 pos : POSITION; float3 nrm : NORMAL; float3 side : TANGENT; float3 flow : BINORMAL;
    float2 uv : TEXCOORD0; float2 mix : TEXCOORD1;
};
struct VSOut {
    float4 pos : SV_POSITION; float3 wp : TEXCOORD0; float3 nrm : TEXCOORD1; float3 side : TEXCOORD2;
    float3 flow : TEXCOORD3; float4 uv : TEXCOORD4;
};
VSOut VSMain(VSIn i) {
    VSOut o;
    o.pos = mul(float4(i.pos, 1.0), uViewProj);
    o.wp = i.pos;
    o.nrm = i.nrm;
    o.side = i.side;
    o.flow = i.flow;
    o.uv = float4(i.uv, i.mix);
    return o;
}

float3 ripple(Texture2D t, float2 uv) { return t.Sample(sWrap, uv).xyz * 2.0 - 1.0; }

float4 PSMain(VSOut i) : SV_Target {
    // How much water is here: over the ground, or where the picture of the depth has it.
    float d = i.uv.z, edge = i.uv.w * 255.0;
    if (uHasPicture != 0 && edge > 0) {
        float2 p = (i.wp.xy - uLo.xy) / max(uHi.xy - uLo.xy, 1e-3);
        d *= min(tPicture.Sample(sClamp, float2(p.x, 1.0 - p.y)).r * uDepthMax, edge) / edge;
    }
    clip(d - 0.004);

    float2 uv0 = i.uv.xy + uMove01.xy, uv1 = i.uv.xy + uMove01.zw, uv2 = i.uv.xy + uMove2;
    float3 V = normalize(uCamPos - i.wp);
    float3 up = normalize(i.nrm);
    if (dot(up, V) < 0) up = -up;   // from behind a waterfall too
    float3 N = up;
    if (uRipples != 0) {
        float3 n = uStyle == 1 ? ripple(tRipple0, uv0) : ripple(tRipple0, uv2);
        if (uRipples > 1) n.xy += ripple(tRipple1, uv1).xy;
        N = normalize(n.x * i.side + n.y * i.flow + max(n.z, 0.2) * up);
    }
    float3 hemi = lerp(uGroundCol, uMatSkyCol, saturate(-N.z * 0.5 + 0.5));   // up is -Z
    float3 sun = uMatSunCol * worldSun(i.wp);
    float3 L = normalize(uSunDir);
    float3 light = (hemi + sun * saturate(dot(N, L))) * uExposure;
    float shine = pow(saturate(dot(N, normalize(L + V))), 96.0);
    float bend = pow(1.0 - saturate(dot(N, V)), 4.0);
    float3 col;
    float a;
    if (uStyle == 3) {
        col = uTint * (lerp(uGroundCol, uSkyCol, saturate(-up.z * 0.5 + 0.5)) + uSunCol * saturate(dot(up, L))) * uExposure;
        a = d * uOpacity;
    } else if (uStyle == 1) {
        float s = saturate(5.0 * d);
        a = s * s * (3.0 - 2.0 * s) * lerp(clamp(uBody.a, 0.3, 0.95), 1.0, bend);
        col = lerp(uBody.rgb * light, uFogCol, saturate(0.2 + 0.8 * bend) * 0.7) + sun * shine;
    } else if (uStyle == 2) {
        float4 c = tColour.Sample(sWrap, uv0);
        float solid = saturate(2.0 * c.a);
        float3 glow = uHasSecond != 0 ? tSecond.Sample(sWrap, uv1).rgb : c.rgb;
        col = c.rgb * light * solid + 2.0 * glow * uBody.rgb * (1.0 - solid);
        a = 1.0;
    } else {
        float3 c = uHasColour != 0 ? tColour.Sample(sWrap, uv0).rgb : float3(0.5, 0.55, 0.6);
        if (uStyle == 4) {
            float3 s = uHasSecond != 0 ? tSecond.Sample(sWrap, uv1).rgb : 0.5;
            col = c * lerp(1.0, 2.0 * s, uOpacity) * uTint * uMirror;
            a = d;
        } else {
            if (uHasSecond != 0) { float f = tSecond.Sample(sWrap, uv1).a; c += f * f; }   // the light lines on top
            float3 t = lerp(uTint, 1.0, d) * (uTint - uTintShare) + uTintShare;
            col = lerp(c * t * light, uFogCol, saturate((0.2 + 0.8 * bend) * uMirror) * 0.35) + sun * shine * 0.5;
            a = d * uOpacity;
        }
    }
    float f = saturate((distance(i.wp, uCamPos) - uFogStart) / max(1.0, uFogEnd - uFogStart));
    return float4(pow(saturate(lerp(col, uFogCol, f)), 1.0 / 2.2), a);
}
)";

struct RiverCB {
    float lo[3], depthMax;
    float hi[3];
    int style;
    float move01[4];
    float move2[2], opacity, mirror;
    float tint[3], tintShare;
    float body[4];
    int hasColour, hasSecond, ripples, hasPicture;
};
static_assert(sizeof(RiverCB) % 16 == 0, "constant buffers are 16-byte multiples");

bool in_view(const float c[3], float r, const WorldRivers::Frame& f) {
    float d2 = 0;
    for (int k = 0; k < 3; ++k) d2 += (c[k] - f.camPos[k]) * (c[k] - f.camPos[k]);
    if (d2 > (f.farD + r) * (f.farD + r)) return false;
    for (int p = 0; p < 6; ++p)
        if (f.planes[p][0] * c[0] + f.planes[p][1] * c[1] + f.planes[p][2] * c[2] + f.planes[p][3] < -r) return false;
    return true;
}

float moved(float rate, double seconds) {
    const double v = static_cast<double>(rate) * seconds;
    return static_cast<float>(v - std::floor(v));
}

float to_linear(float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); }

/// Sets the uniform @p name of @p u to @p v, over what the material says.
void set_uniform(const std::vector<GameShaderUniform>& u, std::vector<GameConstOverride>& to, const char* name, const float (&v)[4]) {
    for (const GameShaderUniform& x : u) {
        if (x.type == 0 || x.name != name) continue;
        std::erase_if(to, [&](const GameConstOverride& o) { return o.byteOff == x.byteOff; });
        GameConstOverride o;
        o.byteOff = x.byteOff;
        std::copy_n(v, 4, o.value);
        to.push_back(o);
    }
}

} // namespace

std::shared_ptr<ModelPreview> river_game_model(const cw::RiverShape& shape, const GameMaterial& c) {
    auto out = std::make_shared<ModelPreview>();
    const cw::RiverLook& k = shape.look;
    std::map<uint32_t, int> at;   // a texture file's place in the preview
    auto texture = [&](uint32_t id) {
        const auto [it, added] = at.try_emplace(id, static_cast<int>(out->textures.size()));
        if (added) {
            out->textures.emplace_back();
            out->textures.back().fileId = id;
        }
        return it->second;
    };
    for (size_t i = 0; i < shape.reaches.size(); ++i) {
        const cw::RiverReachShape& r = shape.reaches[i];
        ModelMeshCPU mesh;
        mesh.materialIndex = static_cast<uint32_t>(i);
        mesh.sourceIndex = static_cast<int>(i);
        mesh.indices = r.indices;
        mesh.vertices.reserve(r.vertices.size());
        for (const cw::RiverVertex& v : r.vertices) {
            GVertex g{};
            g.px = v.pos[0], g.py = v.pos[1], g.pz = v.pos[2];
            g.nx = v.normal[0], g.ny = v.normal[1], g.nz = v.normal[2];
            g.tx = v.side[0], g.ty = v.side[1], g.tz = v.side[2];
            g.bx = v.flow[0], g.by = v.flow[1], g.bz = v.flow[2];
            g.u = v.uv[0], g.v = v.uv[1];
            for (auto& set : g.uv1) set[0] = v.uv[0], set[1] = v.uv[1];
            g.col[0] = v.edge;   // the shaders' COLOR.z: the layout reads the bytes as B, G, R, A
            g.col[1] = g.col[2] = 255;
            g.col[3] = v.alpha;
            mesh.vertices.push_back(g);
        }
        out->meshes.push_back(std::move(mesh));

        ModelMaterialCPU m;
        m.index = static_cast<uint32_t>(i);
        for (int s = 0; s < 3; ++s) {
            ModelTexTransformCPU t;
            t.uvIndex = static_cast<uint8_t>(s);
            t.columns = t.rows = 1;
            t.count = 1;
            t.scroll[0] = k.scroll[s][0];
            t.scroll[1] = k.scroll[s][1];
            m.texTransforms.push_back(t);
        }
        out->materials.push_back(std::move(m));

        GameMaterial g = c;
        g.index = static_cast<uint32_t>(i);
        g.source.reset();
        for (GameSamplerCPU& s : g.samplers) {
            if (s.engineRole == 35 || s.engineRole == 36) {   // the scene behind the water: its depth and its picture
                s.global = s.engineRole == 35 ? 5 : 6;
                s.wrap = 0xA;
                continue;
            }
            if (s.global != 0 || s.gameTex < 0) continue;
            const int place = s.gameTex;
            uint32_t id = static_cast<size_t>(place) < k.textures.size() ? k.textures[static_cast<size_t>(place)] : 0;
            if (place == k.picturePlace) {
                id = r.depthPicture;
                s.wrap = 0xA;
            }
            s.gameTex = id ? texture(id) : -1;
            if (!id && place == k.picturePlace) s.global = 3;   // without a picture the game puts a white one there
        }
        const float share[4] = {k.tintShare, k.tintShare, k.tintShare, k.tintShare}, tint[4] = {k.tint[0], k.tint[1], k.tint[2], 1},
                    mirror[4] = {k.mirror, k.mirror, k.mirror, k.mirror}, opacity[4] = {k.opacity, k.opacity, k.opacity, k.opacity},
                    lo[4] = {r.lo[0], r.lo[1], r.lo[2], r.depthMax}, hi[4] = {r.hi[0], r.hi[1], r.hi[2], 0};
        for (const auto& [u, to] : {std::pair{&g.vsUniforms, &g.vsConsts}, std::pair{&g.psUniforms, &g.psConsts}}) {
            set_uniform(*u, *to, "rvrtntd", share);
            set_uniform(*u, *to, "rvrtint", tint);
            set_uniform(*u, *to, "rvrrefl", mirror);
            set_uniform(*u, *to, "rvropac", opacity);
            set_uniform(*u, *to, "rvrbmin", lo);
            set_uniform(*u, *to, "rvrbmax", hi);
        }
        out->gameMaterials.push_back(std::move(g));
    }
    return out;
}

std::vector<ShaderText> WorldRivers::shader_texts() {
    return {{kRiver, "VSMain", "vs_5_0"}, {kRiver, "PSMain", "ps_5_0"}};
}

bool WorldRivers::create(ID3D11Device* dev) {
    ComPtr<ID3DBlob> vsb, psb;
    if (FAILED(compile_shader(kRiver, "VSMain", "vs_5_0", &vsb)) || FAILED(compile_shader(kRiver, "PSMain", "ps_5_0", &psb)))
        return false;
    using V = cw::RiverVertex;
    static_assert(offsetof(V, edge) == offsetof(V, alpha) + 1, "the layout reads alpha and edge as one pair of bytes");
    const D3D11_INPUT_ELEMENT_DESC el[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(V, pos), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(V, normal), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TANGENT", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(V, side), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"BINORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(V, flow), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(V, uv), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 1, DXGI_FORMAT_R8G8_UNORM, 0, offsetof(V, alpha), D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    ComPtr<ID3D11VertexShader> vs;
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.ByteWidth = sizeof(RiverCB);
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &vs)) ||
        FAILED(dev->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &ps_)) ||
        FAILED(dev->CreateInputLayout(el, 6, vsb->GetBufferPointer(), vsb->GetBufferSize(), &il_)) ||
        FAILED(dev->CreateBuffer(&bd, nullptr, &cb_)))
        return false;
    vs_ = vs;   // last: set_world() and draw() ask for it
    return true;
}

void WorldRivers::set_world(ID3D11Device* dev, const cw::WorldScene& s) {
    rivers_.clear();
    shown_ = shownGame_ = failedGame_ = 0;
    bytes_ = 0;
    if (!vs_ || !dev) return;
    for (size_t i = 0; i < s.water.riverShapes.size(); ++i) {
        const cw::RiverShape& shape = s.water.riverShapes[i];
        if (!shape.ok()) continue;
        River r;
        r.source = static_cast<uint32_t>(i);
        std::vector<cw::RiverVertex> verts;
        std::vector<uint32_t> idx;
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        for (const cw::RiverReachShape& k : shape.reaches) {
            Reach p;
            p.first = static_cast<UINT>(idx.size());
            p.count = static_cast<UINT>(k.indices.size());
            p.depthMax = k.depthMax;
            p.picture = k.depthPicture;
            for (int c = 0; c < 3; ++c) {
                p.lo[c] = k.lo[c];
                p.hi[c] = k.hi[c];
                p.centre[c] = 0.5f * (k.lo[c] + k.hi[c]);
                lo[c] = std::min(lo[c], k.lo[c]);
                hi[c] = std::max(hi[c], k.hi[c]);
            }
            p.radius = 0.5f * std::hypot(k.hi[0] - k.lo[0], k.hi[1] - k.lo[1], k.hi[2] - k.lo[2]);
            const uint32_t base = static_cast<uint32_t>(verts.size());
            verts.insert(verts.end(), k.vertices.begin(), k.vertices.end());
            for (uint32_t v : k.indices) idx.push_back(base + v);
            r.reaches.push_back(p);
        }
        for (int c = 0; c < 3; ++c) r.centre[c] = 0.5f * (lo[c] + hi[c]);
        r.radius = 0.5f * std::hypot(hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]);
        D3D11_BUFFER_DESC bd{};
        bd.Usage = D3D11_USAGE_IMMUTABLE;
        bd.ByteWidth = static_cast<UINT>(verts.size() * sizeof(cw::RiverVertex));
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA sd{verts.data(), 0, 0};
        if (verts.empty() || idx.empty() || FAILED(dev->CreateBuffer(&bd, &sd, &r.vb))) continue;
        bytes_ += bd.ByteWidth;
        bd.ByteWidth = static_cast<UINT>(idx.size() * sizeof(uint32_t));
        bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        sd.pSysMem = idx.data();
        if (FAILED(dev->CreateBuffer(&bd, &sd, &r.ib))) continue;
        bytes_ += bd.ByteWidth;
        r.shape = shape;
        rivers_.push_back(std::move(r));
    }
    game_.reset(rivers_.size());
}

void WorldRivers::add_game(const WorldWaterGameLoad& l) {
    for (River& r : rivers_) {
        if (static_cast<int>(r.source) != l.river || r.gameGiven) continue;
        r.gameGiven = true;
        r.material = l.game;
        if (!l.game) ++failedGame_;
    }
}

int WorldRivers::prepare(ID3D11Device* dev, const GameVals& vals, double budgetMs) {
    const auto t0 = std::chrono::steady_clock::now();
    int waiting = 0;
    for (size_t i = 0; i < rivers_.size(); ++i) {
        River& r = rivers_[i];
        if (!r.gameGiven || r.gameBuilt || !r.material) continue;
        if (budgetMs > 0 && std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() >= budgetMs) {
            ++waiting;
            continue;
        }
        if (!gameTried_) {
            gameTried_ = true;
            gameOk_ = game_.create(dev);
        }
        r.gameBuilt = true;
        const uint32_t m = static_cast<uint32_t>(i);
        if (gameOk_) {
            r.preview = river_game_model(r.shape, *r.material);
            game_.add(m, r.preview);
            game_.build(dev, m, *r.preview, vals);
        }
        r.preview = std::make_shared<ModelPreview>();   // built: the pass only asks whether there is one
        r.material.reset();
        for (cw::RiverReachShape& k : r.shape.reaches) {   // on the card now
            k.vertices = {};
            k.indices = {};
        }
    }
    return waiting;
}

bool WorldRivers::any_game() const {
    return gameOk_ && std::any_of(rivers_.begin(), rivers_.end(), [](const River& r) { return r.gameBuilt; });
}

void WorldRivers::add_to_prepass(const Frame& f, std::vector<WorldGamePass::PrepassInst>& to) const {
    static const Mat4 here = identity();
    if (!gameOk_) return;
    for (size_t i = 0; i < rivers_.size(); ++i)
        if (rivers_[i].gameBuilt && in_view(rivers_[i].centre, rivers_[i].radius, f))
            to.push_back({static_cast<uint32_t>(i), &here, 0, nullptr, &game_});
}

int WorldRivers::draw(const Frame& f, size_t& tris) {
    shown_ = shownGame_ = 0;
    if (!vs_ || rivers_.empty()) return 0;
    order_.clear();
    std::vector<float> dist(rivers_.size());
    for (size_t i = 0; i < rivers_.size(); ++i) {
        const River& r = rivers_[i];
        if (!in_view(r.centre, r.radius, f)) continue;
        float d2 = 0;
        for (int k = 0; k < 3; ++k) d2 += (r.centre[k] - f.camPos[k]) * (r.centre[k] - f.camPos[k]);
        dist[i] = d2;
        order_.push_back(i);
    }
    std::sort(order_.begin(), order_.end(), [&](size_t a, size_t b) { return dist[a] > dist[b]; });
    int draws = 0;
    bool begun = false;
    game_.clear_light();
    if (f.light) game_.share_light(*f.light);
    for (size_t i : order_) {
        River& r = rivers_[i];
        ++shown_;
        const uint32_t m = static_cast<uint32_t>(i);
        if (f.look == Look::Game && f.game && r.gameBuilt && r.preview &&
            game_.state(m, r.preview.get(), *f.textures) == GameModelWorld::State::Ready) {
            if (!begun) game_.begin_frame(*f.game);
            begun = true;
            game_.set_scene(f.sceneColour, f.sceneDepth);
            game_.bind_common(f.ctx);
            f.ctx->RSSetState(f.rs);
            f.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            const Mat4 here = identity();
            draws += game_.draw_instance(f.dev, f.ctx, m, here, false, *f.textures, f.dss, f.dssNoWrite, tris);
            draws += game_.draw_instance(f.dev, f.ctx, m, here, true, *f.textures, f.dss, f.dssNoWrite, tris);
            ++shownGame_;
        } else {
            draws += draw_own(f, r, tris);
        }
    }
    game_.set_scene(nullptr, nullptr);
    ID3D11ShaderResourceView* none[16] = {};
    f.ctx->PSSetShaderResources(0, 16, none);
    f.ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    f.ctx->OMSetDepthStencilState(f.dss, 0);
    return draws;
}

int WorldRivers::draw_own(const Frame& f, const River& r, size_t& tris) {
    const cw::RiverLook& k = r.shape.look;
    RiverCB c{};
    const bool flat = f.look == Look::Flat;
    c.style = flat ? 3 : k.style == cw::RiverStyle::Glass ? 1 : k.style == cw::RiverStyle::Glow ? 2 : k.kind == 1 ? 4 : 0;
    for (int s = 0; s < 2; ++s)
        for (int j = 0; j < 2; ++j) c.move01[2 * s + j] = moved(k.scroll[s][j], f.clock);
    for (int j = 0; j < 2; ++j) c.move2[j] = moved(k.scroll[2][j], f.clock);
    c.opacity = flat ? cw::kFlatWaterAlpha : std::clamp(k.opacity, 0.0f, 1.0f);
    c.mirror = std::max(k.mirror, 0.0f);
    c.tintShare = k.tintShare;
    for (int j = 0; j < 3; ++j) c.tint[j] = flat ? cw::kFlatWaterTint[j] : f.srgb ? to_linear(k.tint[j]) : k.tint[j];

    // The first texture is the colour, the ones that hold directions are the ripples.
    ID3D11ShaderResourceView *colour = nullptr, *second = nullptr, *ripple[2] = {};
    if (!flat) {
        for (size_t j = 0; j < k.textures.size(); ++j) {
            const uint32_t id = k.textures[j];
            if (!id || static_cast<int>(j) == k.picturePlace) continue;
            if (f.textures->info(id).directions) {
                if (c.ripples < 2) ripple[c.ripples++] = f.textures->srv(id, false);
            } else if (j == 0 && c.style != 1) {
                colour = f.textures->srv(id, f.srgb && c.style != 4);
            } else if (!second && j > 0 && (c.style == 2 || !k.ownList)) {
                second = f.textures->srv(id, f.srgb && c.style != 4);
            }
        }
        for (int j = 0; j < c.ripples; ++j)
            if (!ripple[j]) c.ripples = j;
        const float* body = k.constant(c.style == 2 ? "glowcol" : "dpthcol");
        for (int j = 0; j < 4; ++j) c.body[j] = body ? body[j] : j < 3 ? 0.25f : 0.5f;
        if (f.srgb)
            for (int j = 0; j < 3; ++j) c.body[j] = to_linear(std::max(c.body[j], 0.0f));
    }
    c.hasColour = colour ? 1 : 0;
    c.hasSecond = second ? 1 : 0;

    f.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    f.ctx->IASetInputLayout(il_.Get());
    f.ctx->VSSetShader(vs_.Get(), nullptr, 0);
    f.ctx->PSSetShader(ps_.Get(), nullptr, 0);
    ID3D11Buffer* cbs[2] = {f.worldCb, cb_.Get()};
    f.ctx->VSSetConstantBuffers(0, 2, cbs);
    f.ctx->PSSetConstantBuffers(0, 2, cbs);
    ID3D11SamplerState* ss[2] = {f.wrap, f.clamp};
    f.ctx->PSSetSamplers(0, 2, ss);
    f.ctx->RSSetState(f.rs);
    f.ctx->OMSetBlendState(c.style == 2 ? nullptr : f.blend, nullptr, 0xffffffff);
    f.ctx->OMSetDepthStencilState(c.style == 2 ? f.dss : f.dssNoWrite, 0);
    const UINT stride = sizeof(cw::RiverVertex), offset = 0;
    f.ctx->IASetVertexBuffers(0, 1, r.vb.GetAddressOf(), &stride, &offset);
    f.ctx->IASetIndexBuffer(r.ib.Get(), DXGI_FORMAT_R32_UINT, 0);
    int draws = 0;
    for (const Reach& p : r.reaches) {
        if (!in_view(p.centre, p.radius, f)) continue;
        ID3D11ShaderResourceView* picture = p.picture ? f.textures->srv(p.picture, false) : nullptr;
        c.hasPicture = picture ? 1 : 0;
        std::copy_n(p.lo, 3, c.lo);
        std::copy_n(p.hi, 3, c.hi);
        c.depthMax = p.depthMax;
        D3D11_MAPPED_SUBRESOURCE ms;
        if (FAILED(f.ctx->Map(cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) break;
        std::memcpy(ms.pData, &c, sizeof c);
        f.ctx->Unmap(cb_.Get(), 0);
        ID3D11ShaderResourceView* srv[5] = {colour, second, ripple[0], ripple[1], picture};
        f.ctx->PSSetShaderResources(0, 5, srv);
        f.ctx->DrawIndexed(p.count, p.first, 0);
        tris += p.count / 3;
        ++draws;
    }
    return draws;
}

// ---- what the loaders ask for (castlemist/render/world_prep.h) ----

std::vector<uint32_t> world_river_texture_ids(const cw::WorldScene& s) {
    std::vector<uint32_t> out;
    std::unordered_set<uint32_t> seen;
    auto take = [&](uint32_t id) {
        if (id && seen.insert(id).second) out.push_back(id);
    };
    for (const cw::RiverShape& r : s.water.riverShapes) {
        if (!r.ok()) continue;
        for (uint32_t id : r.look.textures) take(id);
        for (const cw::RiverReachShape& k : r.reaches) take(k.depthPicture);
    }
    return out;
}

std::vector<WorldWaterGameLoad> world_river_game_loads(Gw2Dat& dat, const cw::WorldScene& s, const std::function<bool()>& stop) {
    std::vector<WorldWaterGameLoad> out;
    for (size_t i = 0; i < s.water.riverShapes.size(); ++i) {
        const cw::RiverShape& r = s.water.riverShapes[i];
        if (!r.ok()) continue;
        if (stop && stop()) break;
        WorldWaterGameLoad l;
        l.river = static_cast<int>(i);
        l.amatFileId = r.look.materialFileId;
        for (const WorldWaterGameLoad& o : out) {   // most rivers of a map share one material and its values
            const cw::RiverLook& k = s.water.riverShapes[static_cast<size_t>(o.river)].look;
            if (o.amatFileId == l.amatFileId && k.textures.size() == r.look.textures.size() &&
                std::equal(k.constants.begin(), k.constants.end(), r.look.constants.begin(), r.look.constants.end(),
                           [](const cw::RiverConstant& a, const cw::RiverConstant& b) {
                               return a.token == b.token && std::equal(a.value, a.value + 4, b.value);
                           })) {
                l.game = o.game;
                break;
            }
        }
        if (!l.game) {
            std::vector<uint32_t> tokens;
            std::vector<std::array<float, 4>> values;
            for (const cw::RiverConstant& k : r.look.constants) {
                tokens.push_back(k.token);
                values.push_back({k.value[0], k.value[1], k.value[2], k.value[3]});
            }
            try {
                l.game = trace_water_game_material(dat, l.amatFileId, r.look.textures.size(), tokens, values);
            } catch (...) {
                l.game.reset();   // it keeps the Materials look
            }
        }
        out.push_back(std::move(l));
    }
    return out;
}

} // namespace castlemist::render
