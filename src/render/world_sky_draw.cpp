/// @file
/// @brief The moving sky's Direct3D half (world_sky_draw.h). The card shaders
///        are the game's, read from their compiled form and written out again
///        (docs/research/gw2-sky.md §9, §10 and gw2-sky-motion.md).

#include "world_sky_draw.h"

#include "detail/math.h"
#include "world_camera.h"

#include <d3dcompiler.h>

#include <cmath>
#include <cstring>
#include <iterator>
#include <utility>
#include <vector>

namespace castlemist::render {

using Microsoft::WRL::ComPtr;

namespace {

constexpr const char* kLayers = R"(
cbuffer LayerCB : register(b0) {
    row_major float4x4 uViewProj;   // of a camera at the origin
    float4 uCorner[4];
    float4 uUv01[4];
    float4 uUv2[4];
    float4 uTransform[6];
    float4 uFog, uSunDir, uSunColor;
    float4 uSh[3];
    float4 uSkyParA, uSkyParB;
    float4 uTime;                   // clock, day weight, the night's and the day's texture there
    float4 uCell, uNextCell, uFlip;
    float4 uM[12];
};
Texture2D t0 : register(t0);
Texture2D t1 : register(t1);
Texture2D t2 : register(t2);
Texture2D t3 : register(t3);
Texture2D t4 : register(t4);
SamplerState sWrap : register(s0);
SamplerState sClamp : register(s1);

struct V {
    float4 pos : SV_POSITION;
    float4 uv01 : TEXCOORD0;
    float2 uv2 : TEXCOORD1;
    float3 at : TEXCOORD2;
    float ahead : TEXCOORD3;
};
float2 Moved(float2 uv, int set) {
    float4 p = float4(uv, 1, 1);
    return float2(dot(p, uTransform[2 * set]), dot(p, uTransform[2 * set + 1]));
}
V VSMain(uint id : SV_VertexID) {
    V o;
    float4 w = mul(float4(uCorner[id].xyz, 1), uViewProj);
    o.pos = float4(w.xy, 0, w.w);   // the sky has no near and no far plane
    o.uv01 = float4(Moved(uUv01[id].xy, 0), Moved(uUv01[id].zw, 1));
    o.uv2 = Moved(uUv2[id].xy, 2);
    o.at = uCorner[id].xyz;
    o.ahead = w.w;
    return o;
}

// The sun's glow on a layer, w its strength.
float3 Glow(float3 T, float3 v, float w) {
    float s = dot(uSunDir.xyz, v) * 0.25 + 0.75;
    float g = ((1 - v.z) + uSunDir.z * v.z) * s * s;
    float4 n = float4(-v, 1);
    float3 ambient = float3(dot(n, uSh[0]), dot(n, uSh[1]), dot(n, uSh[2]));
    float3 C = lerp(ambient, uSunColor.rgb, g);
    float lum = dot(T, float3(0.3, 0.59, 0.11));
    float3 X = C * T + lum * lum * (T + C - 2 * C * T);
    float3 M = 0.5 * X + 0.5 * T;
    return T + w * (lerp(M, X, g) - T);
}
// A card's haze toward the horizon, its strength and its density; the colour comes out times the alpha.
float4 CardOut(float3 rgb, float a, float3 at) {
    float e = saturate(-normalize(at).z);
    float f = saturate((e - uSkyParA.x) / uSkyParA.y);
    float h = saturate((1 - f * f * (3 - 2 * f)) * uSkyParA.z + uSkyParA.w);
    a = saturate(a * uSkyParB.x);
    return float4(max(lerp(rgb, uFog.rgb, h) * uSkyParB.y, 0) * a, a);
}

float4 PSCard(V i) : SV_Target {
    float4 n = t0.Sample(sClamp, i.uv01.xy), d = t1.Sample(sClamp, i.uv01.zw);
    float4 T = float4(lerp(n.rgb, d.rgb, uTime.y), lerp(n.a * uTime.z, d.a * uTime.w, uTime.y));
    return CardOut(Glow(T.rgb, normalize(i.at), uSunColor.w), T.a, i.at);
}

float4 PSCloud(V i) : SV_Target {
    // uM[0]: tiles, drift, depth. uM[1]: density, brightness, haze, fog by distance. uM[2]: its two distances, its two strengths.
    float2 p = i.uv01.xy;
    float r = min(length(p) / 0.5, 1);
    float3 n = -normalize(i.at);
    float2 uv = p * uM[0].x + uM[0].yz;
    float a0 = t0.Sample(sWrap, uv).a;
    float4 T = t0.Sample(sWrap, uv + (a0 - 0.5) * uM[0].w * n.xy);
    float3 c = Glow(T.rgb, n, uSunColor.w);
    float fz = uM[1].w > 0 ? saturate((i.ahead - uM[2].x) / (uM[2].y - uM[2].x)) : 1;
    float fog = min((1 - fz) * (uM[2].z - uM[2].w) + uM[2].w, fz) * uM[1].z;
    float a = saturate((1 - r * r * r * r) * uM[1].x * T.a);
    return float4(max(lerp(c, uFog.rgb, fog) * uM[1].y, 0) * a, a);
}

// {scale, offset} of a UV set that c moves: c.x its speed, c.y how often its size runs from c.z to c.w and back.
float2 Run(float4 c) {
    float2 t = frac(uTime.x * c.yx);
    return float2(abs(t.x * 2 - 1) * (c.w - c.z) + c.z, t.y);
}
float2 InCell(float2 uv, float4 cell) { return lerp(cell.xz, cell.yw, uv); }

// uM: colorl, colorh, fireduv, flowspd, flowuv, flowbuv, firedfl, ramprmp, firesfl, opacity.
float4 Flow(V i, bool cells) {
    float2 a = i.uv01.zw, b = i.uv01.xy;   // the shader's v0.xy is UV set 1, its v0.zw set 0
    float2 r = Run(uM[4]);
    float2 flow = t2.Sample(sWrap, float2(a.x * r.x, a.y * r.x + r.y)).xy * 2 - 1;
    r = Run(uM[5]);
    flow += t3.Sample(sWrap, float2(a.x * r.x, a.y * r.x + r.y)).xy * 2 - 1;
    r = Run(uM[2]);
    float2 base = float2(a.x * r.x, a.y * r.x + r.y);
    float p1 = frac(uM[3].x * uTime.x - 0.5), p2 = frac(uM[3].x * uTime.x);
    float w = abs(p2 * 2 - 1);
    float2 fd = flow * uM[6].x;
    float n = lerp(t1.Sample(sWrap, fd * p2 + base).g, t1.Sample(sWrap, fd * p1 + base).g, w);
    float k = saturate((n + 0.05) * 2.03593);
    k = k * k * (3 - 2 * k);
    float4 c = float4(lerp(uM[0].rgb, uM[1].rgb, n) * k * 3.24, k * 1.8);
    float2 fm = flow * (t4.Sample(sWrap, b).r * (uM[7].y - uM[7].x) + uM[7].x) * uM[8].x;
    float mask;
    if (cells) {
        float2 uv = lerp(fm * p2 + b, fm * p1 + b, w);
        mask = lerp(t0.Sample(sWrap, InCell(uv, uCell)).g, t0.Sample(sWrap, InCell(uv, uNextCell)).g, uFlip.x);
    } else {
        mask = lerp(t0.Sample(sWrap, fm * p2 + b).g, t0.Sample(sWrap, fm * p1 + b).g, w);
    }
    c *= mask * uM[9].x;
    return CardOut(c.rgb, c.a, i.at);
}
float4 PSFlow(V i) : SV_Target { return Flow(i, false); }
float4 PSFlowCells(V i) : SV_Target { return Flow(i, true); }

// uM: norpan, norscaa, norapow, norscab, norbpow, alphaov, difclbd, difclad, difcolb, difcola.
float4 PSRipple(V i) : SV_Target {
    float4 pan = uM[0] * 0.1 * uTime.x;
    float2 a = t1.Sample(sWrap, (pan.xy + i.uv01.zw) * uM[1].x).xy * 2 - 1;
    float2 b = t2.Sample(sWrap, (pan.zw + i.uv2) * uM[3].x).xy * 2 - 1;
    float4 T = t0.Sample(sWrap, i.uv01.xy + a * uM[2].x * 0.05 + b * uM[4].x * 0.05);
    float lum = dot(T.rgb, float3(0.3, 0.59, 0.11));
    float3 day = lerp(uM[6].rgb, uM[7].rgb, saturate(1 - lum)), night = lerp(uM[8].rgb, uM[9].rgb, saturate(1 - lum));
    return CardOut(T.rgb * lerp(day, night, saturate(1 - uTime.y)) * 2, T.a * (lum + uM[5].x), i.at);
}

float4 PSCells(V i) : SV_Target {
    float2 uv = i.uv01.xy;
    float4 T = lerp(t0.Sample(sWrap, InCell(uv, uCell)), t0.Sample(sWrap, InCell(uv, uNextCell)), uFlip.x);
    return CardOut(T.rgb, T.a, i.at);
}

// The marks light rays start from.
Texture2D<float> tDepth : register(t5);
float Mark(float4 c, V i) {
    clip(dot(c.rgb, 0.33334) - 0.6);
    clip(tDepth.Load(int3(i.pos.xy, 0)) - 1);   // something stands before the sky
    return 1;
}
float PSCardMark(V i) : SV_Target { return Mark(PSCard(i), i); }
float PSFlowMark(V i) : SV_Target { return Mark(PSFlow(i), i); }
float PSFlowCellsMark(V i) : SV_Target { return Mark(PSFlowCells(i), i); }
float PSRippleMark(V i) : SV_Target { return Mark(PSRipple(i), i); }
float PSCellsMark(V i) : SV_Target { return Mark(PSCells(i), i); }
)";

constexpr UINT kMostQuads = 32;
constexpr const char* kFlares = R"(
cbuffer FlareCB : register(b0) {
    row_major float4x4 uViewProj;   // of a camera at the origin
    float4 uAt;                     // where the light is; w: how many quads
    float4 uDisc[2];
    float4 uFade;                   // xy: the fade band
    float4 uPos[128];               // w: the blend to the next frame
    float4 uUv[128];
    float4 uColor[32];
};
Texture2D tFlare : register(t0);
Texture2D<float> tDepth : register(t1);
SamplerState sFlare : register(s1);

struct V {
    float4 pos : SV_POSITION;
    float4 uv : TEXCOORD0;
    float4 color : TEXCOORD1;
    float blend : TEXCOORD2;
};
// How much of the light's disc nothing hides, of what is on the screen: the client counts pixels with two
// occlusion queries; this looks at 61 places of the disc.
float InSight() {
    uint w, h;
    tDepth.GetDimensions(w, h);
    float on = 0, seen = 0;
    [loop] for (int k = 0; k < 61; ++k) {
        float r = sqrt((k + 0.5) / 61.0), a = k * 2.39996323;
        float4 p = mul(float4(uAt.xyz + r * (cos(a) * uDisc[0].xyz + sin(a) * uDisc[1].xyz), 1), uViewProj);
        if (p.w <= 0) continue;
        float2 n = p.xy / p.w;
        if (any(abs(n) >= 1)) continue;
        on += 1;
        seen += tDepth.Load(int3((n * float2(0.5, -0.5) + 0.5) * float2(w, h), 0)) >= 1;
    }
    return on > 0 ? seen / on : 0;
}
V VSMain(uint id : SV_VertexID, uint quad : SV_InstanceID) {
    V o;
    uint i = quad * 4 + id;
    float4 w = mul(float4(uPos[i].xyz, 1), uViewProj);
    o.pos = float4(w.xy, 0, w.w);
    o.uv = uUv[i];
    o.blend = uPos[i].w;
    float4 l = mul(float4(uAt.xyz, 1), uViewProj);
    float2 n = abs(l.xy / l.w);
    float edge = 1 - saturate((max(n.x, n.y) - uFade.x) / (uFade.y - uFade.x));
    o.color = uColor[quad] * float4(1, 1, 1, InSight()) * edge;
    return o;
}
float4 PSMain(V i) : SV_Target {
    float4 c = lerp(tFlare.Sample(sFlare, i.uv.xy), tFlare.Sample(sFlare, i.uv.zw), i.blend) * i.color;
    return float4(c.rgb * saturate(c.a), 0);
}
)";

struct LayerCB {
    Mat4 viewProj;
    SkyLayerValues v;
};
static_assert(sizeof(SkyLayerValues) == 16 * (4 + 4 + 4 + 6 + 3 + 3 + 2 + 1 + 3 + 12));
struct FlareCB {
    Mat4 viewProj;
    float at[4], disc[2][4], fade[4];
    float pos[kMostQuads * 4][4], uv[kMostQuads * 4][4], color[kMostQuads][4];
};
static_assert(sizeof(FlareCB) % 16 == 0);

Mat4 sky_view_proj(const WorldSkyDraw::Frame& f) {
    WorldCamera at0 = *f.cam;
    at0.pos[0] = at0.pos[1] = at0.pos[2] = 0;
    return world_camera_viewproj(at0, f.aspect);
}

bool compile(const char* source, const char* entry, const char* target, ComPtr<ID3DBlob>& out) {
    ComPtr<ID3DBlob> err;
    return SUCCEEDED(D3DCompile(source, std::strlen(source), "world_sky", nullptr, nullptr, entry, target, 0, 0, &out, &err));
}

template <class T>
bool write(ID3D11DeviceContext* ctx, ID3D11Buffer* b, const T& v) {
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(ctx->Map(b, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return false;
    std::memcpy(ms.pData, &v, sizeof v);
    ctx->Unmap(b, 0);
    return true;
}

int slot_of(int mode) { return mode == kWorldSkyDusk ? 2 : mode == 0 || mode == 1 ? mode : -1; }

} // namespace

bool WorldSkyDraw::create(ID3D11Device* dev) {
    if (made_ == dev) return !failed_;
    made_ = dev;
    markPs_ = {};
    failed_ = true;
    static const char* const kEntry[] = {"PSCard", "PSFlow", "PSFlowCells", "PSRipple", "PSCells", "PSCloud"};
    static_assert(std::size(kEntry) == static_cast<size_t>(SkyLayerKind::Count));
    ComPtr<ID3DBlob> b;
    if (!compile(kLayers, "VSMain", "vs_5_0", b) ||
        FAILED(dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &vs_)))
        return false;
    for (size_t k = 0; k < ps_.size(); ++k)
        if (!compile(kLayers, kEntry[k], "ps_5_0", b) ||
            FAILED(dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &ps_[k])))
            return false;
    if (!compile(kFlares, "VSMain", "vs_5_0", b) ||
        FAILED(dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &flareVs_)) ||
        !compile(kFlares, "PSMain", "ps_5_0", b) ||
        FAILED(dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &flarePs_)))
        return false;
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.ByteWidth = sizeof(LayerCB);
    if (FAILED(dev->CreateBuffer(&bd, nullptr, &cb_))) return false;
    bd.ByteWidth = sizeof(FlareCB);
    if (FAILED(dev->CreateBuffer(&bd, nullptr, &flareCb_))) return false;
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(dev->CreateSamplerState(&sd, &wrap_))) return false;
    sd.AddressU = sd.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    if (FAILED(dev->CreateSamplerState(&sd, &clamp_))) return false;
    D3D11_BLEND_DESC bl{};   // the shaders give the colour times the alpha
    auto& t = bl.RenderTarget[0];
    t.BlendEnable = TRUE;
    t.SrcBlend = D3D11_BLEND_ONE;
    t.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    t.SrcBlendAlpha = D3D11_BLEND_ZERO;
    t.DestBlendAlpha = D3D11_BLEND_ONE;
    t.BlendOp = t.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(dev->CreateBlendState(&bl, &over_))) return false;
    t.DestBlend = D3D11_BLEND_ONE;
    if (FAILED(dev->CreateBlendState(&bl, &add_))) return false;
    failed_ = false;
    return true;
}

void WorldSkyDraw::set(ID3D11Device* dev, ID3D11DeviceContext* ctx, std::shared_ptr<const WorldSkyLive> live) {
    tex_.clear();
    bytes_ = 0;
    live_ = std::move(live);
    made_ = nullptr;   // a new device may have the old one's address
    if (!live_ || !dev || !ctx) return;
    bool any = false;
    for (int mode : {0, 1, kWorldSkyDusk}) any = any || this->live(mode) || live_->has_flares(mode) || live_->has_rays(mode);
    if (!any || !create(dev)) return;
    for (const auto& [id, img] : live_->textures) {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = static_cast<UINT>(img->width);
        td.Height = static_cast<UINT>(img->height);
        td.ArraySize = 1;   // MipLevels 0: all of them
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
        ComPtr<ID3D11Texture2D> t;
        ComPtr<ID3D11ShaderResourceView> v;
        if (FAILED(dev->CreateTexture2D(&td, nullptr, &t)) || FAILED(dev->CreateShaderResourceView(t.Get(), nullptr, &v))) continue;
        ctx->UpdateSubresource(t.Get(), 0, nullptr, img->rgba.data(), td.Width * 4, 0);
        ctx->GenerateMips(v.Get());
        tex_.emplace(id, std::move(v));
        bytes_ += static_cast<size_t>(td.Width) * td.Height * 4 * 4 / 3;   // with its smaller sizes
    }
}

bool WorldSkyDraw::live(int mode) const {
    const int s = slot_of(mode);
    return live_ && s >= 0 && live_->live[static_cast<size_t>(s)];
}

bool WorldSkyDraw::runs(int mode, int flareMode, const SkyPlace* here) const {
    const int s = slot_of(mode);
    return live_ && s >= 0 && !failed_ && ((here ? live_->runs_at(mode, *here) : live_->runs[static_cast<size_t>(s)]) || live_->flares_run(flareMode, here));
}

ID3D11ShaderResourceView* WorldSkyDraw::srv(uint32_t id) const {
    const auto it = tex_.find(id);
    return it == tex_.end() ? nullptr : it->second.Get();
}

int WorldSkyDraw::draw_layers(const Frame& f) {
    if (!live(f.mode) || !create(f.dev)) return 0;
    const std::vector<SkyLayer> layers = live_->layers(f.mode, f.clock, f.cam->pos, f.ground, f.here);
    if (layers.empty()) return 0;
    LayerCB c{};
    c.viewProj = sky_view_proj(f);
    f.ctx->IASetInputLayout(nullptr);
    f.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    f.ctx->VSSetShader(vs_.Get(), nullptr, 0);
    f.ctx->VSSetConstantBuffers(0, 1, cb_.GetAddressOf());
    f.ctx->PSSetConstantBuffers(0, 1, cb_.GetAddressOf());
    ID3D11SamplerState* samplers[2] = {wrap_.Get(), clamp_.Get()};
    f.ctx->PSSetSamplers(0, 2, samplers);
    f.ctx->OMSetDepthStencilState(f.noDepth, 0);
    f.ctx->OMSetBlendState(over_.Get(), nullptr, 0xffffffff);
    f.ctx->RSSetState(f.raster);
    int draws = 0;
    for (const SkyLayer& l : layers) {
        c.v = l.v;
        if (!write(f.ctx, cb_.Get(), c)) break;
        ID3D11ShaderResourceView* t[5];
        for (int k = 0; k < 5; ++k) t[k] = srv(l.textures[k]);
        f.ctx->PSSetShaderResources(0, 5, t);
        f.ctx->PSSetShader(ps_[static_cast<size_t>(l.kind)].Get(), nullptr, 0);
        f.ctx->Draw(4, 0);
        ++draws;
    }
    ID3D11ShaderResourceView* none[5] = {};
    f.ctx->PSSetShaderResources(0, 5, none);
    f.ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    f.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    return draws;
}

std::vector<SkyLayer> WorldSkyDraw::marked(const Frame& f) const {
    if (!live_ || slot_of(f.mode) < 0) return {};
    std::vector<SkyLayer> out = live_->layers(f.mode, f.clock, f.cam->pos, f.ground, f.here);
    std::erase_if(out, [](const SkyLayer& l) { return !l.marked; });
    return out;
}

bool WorldSkyDraw::on_screen(const Frame& f, const SkyLayer& card, float at[2]) {
    const Mat4 m = sky_view_proj(f);
    float p[3] = {}, clip[4];
    for (const auto& corner : card.v.corner)
        for (int k = 0; k < 3; ++k) p[k] += corner[k] / 4;
    for (int k = 0; k < 4; ++k) clip[k] = p[0] * m.m[k] + p[1] * m.m[4 + k] + p[2] * m.m[8 + k] + m.m[12 + k];
    if (!(clip[3] > 1e-6f)) return false;
    at[0] = clip[0] / clip[3] * 0.5f + 0.5f;
    at[1] = 0.5f - clip[1] / clip[3] * 0.5f;
    return true;
}

int WorldSkyDraw::draw_marks(const Frame& f, const std::vector<SkyLayer>& cards, ID3D11ShaderResourceView* depth) {
    if (cards.empty() || !depth || !create(f.dev)) return 0;
    static const char* const kEntry[] = {"PSCardMark", "PSFlowMark", "PSFlowCellsMark", "PSRippleMark", "PSCellsMark"};
    LayerCB c{};
    c.viewProj = sky_view_proj(f);
    f.ctx->IASetInputLayout(nullptr);
    f.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    f.ctx->VSSetShader(vs_.Get(), nullptr, 0);
    f.ctx->VSSetConstantBuffers(0, 1, cb_.GetAddressOf());
    f.ctx->PSSetConstantBuffers(0, 1, cb_.GetAddressOf());
    ID3D11SamplerState* samplers[2] = {wrap_.Get(), clamp_.Get()};
    f.ctx->PSSetSamplers(0, 2, samplers);
    f.ctx->OMSetDepthStencilState(f.noDepth, 0);
    f.ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    f.ctx->RSSetState(f.raster);
    int draws = 0;
    for (const SkyLayer& l : cards) {
        const auto kind = static_cast<size_t>(l.kind);
        if (kind >= std::size(kEntry)) continue;
        if (!markPs_[kind]) {
            ComPtr<ID3DBlob> b;
            if (!compile(kLayers, kEntry[kind], "ps_5_0", b) ||
                FAILED(f.dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &markPs_[kind])))
                continue;
        }
        c.v = l.v;
        if (!write(f.ctx, cb_.Get(), c)) break;
        ID3D11ShaderResourceView* t[6];
        for (int k = 0; k < 5; ++k) t[k] = srv(l.textures[k]);
        t[5] = depth;
        f.ctx->PSSetShaderResources(0, 6, t);
        f.ctx->PSSetShader(markPs_[kind].Get(), nullptr, 0);
        f.ctx->Draw(4, 0);
        ++draws;
    }
    ID3D11ShaderResourceView* none[6] = {};
    f.ctx->PSSetShaderResources(0, 6, none);
    f.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    return draws;
}

int WorldSkyDraw::draw_flares(const Frame& f, ID3D11ShaderResourceView* depth) {
    if (!live_ || !depth || !live_->has_flares(f.mode) || !create(f.dev)) return 0;
    Vec3 fwd, right, up;
    world_camera_basis(*f.cam, fwd, right, up);
    const float F[3] = {fwd.x, fwd.y, fwd.z}, R[3] = {right.x, right.y, right.z}, U[3] = {up.x, up.y, up.z};
    int draws = 0;
    FlareCB c{};
    c.viewProj = sky_view_proj(f);
    for (const SkyFlareDraw& l : live_->flares(f.mode, f.clock, f.cam->pos, F, R, U, f.here)) {
        ID3D11ShaderResourceView* t[2] = {srv(l.texture), depth};
        const UINT quads = std::min(static_cast<UINT>(l.quads.size()), kMostQuads);
        if (!t[0] || quads == 0) continue;
        std::memcpy(c.at, l.at, sizeof l.at);
        for (int k = 0; k < 2; ++k) std::memcpy(c.disc[k], l.disc[k], sizeof l.disc[k]);
        std::memcpy(c.fade, l.fadeBand, sizeof l.fadeBand);
        for (UINT q = 0; q < quads; ++q) {
            for (UINT i = 0; i < 4; ++i) {
                std::memcpy(c.pos[q * 4 + i], l.quads[q].corner[i], 3 * sizeof(float));
                c.pos[q * 4 + i][3] = l.quads[q].blend;
                std::memcpy(c.uv[q * 4 + i], l.quads[q].uv[i], 4 * sizeof(float));
            }
            std::memcpy(c.color[q], l.quads[q].color, 4 * sizeof(float));
        }
        if (!write(f.ctx, flareCb_.Get(), c)) break;
        if (!draws) {
            f.ctx->IASetInputLayout(nullptr);
            f.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
            f.ctx->VSSetShader(flareVs_.Get(), nullptr, 0);
            f.ctx->VSSetConstantBuffers(0, 1, flareCb_.GetAddressOf());
            f.ctx->PSSetShader(flarePs_.Get(), nullptr, 0);
            f.ctx->PSSetSamplers(1, 1, clamp_.GetAddressOf());
            f.ctx->OMSetDepthStencilState(f.noDepth, 0);
            f.ctx->OMSetBlendState(add_.Get(), nullptr, 0xffffffff);
            f.ctx->RSSetState(f.raster);
        }
        f.ctx->VSSetShaderResources(1, 1, &t[1]);
        f.ctx->PSSetShaderResources(0, 1, &t[0]);
        f.ctx->DrawInstanced(4, quads, 0, 0);
        ++draws;
    }
    if (draws) {
        ID3D11ShaderResourceView* none = nullptr;
        f.ctx->VSSetShaderResources(1, 1, &none);
        f.ctx->PSSetShaderResources(0, 1, &none);
        f.ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
        f.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    }
    return draws;
}

} // namespace castlemist::render
