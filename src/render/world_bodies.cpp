/// @file
/// @brief The bodies on a map and their round shadow (world_bodies.h).

#include "world_bodies.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "world_camera.h"

namespace castlemist::render {

using Microsoft::WRL::ComPtr;

namespace {
// The game lays a small dark picture on the ground (157438); the spot here is drawn by a formula like it.
constexpr const char* kShadow = R"(
cbuffer C : register(b0) {
    row_major float4x4 back;   // picture to a place on the far plane, from the camera
    float4 rect;               // where in the picture, -1..1
    float4 at;                 // from the camera; the radius
    float4 how;                // near, far, strength, how high and low it reaches
};
Texture2D<float> depth : register(t0);
struct V { float4 p : SV_Position; float2 ndc : TEXCOORD0; };
V VSMain(uint id : SV_VertexID) {
    V v;
    v.ndc = float2(id & 1 ? rect.z : rect.x, id & 2 ? rect.w : rect.y);
    v.p = float4(v.ndc, 0, 1);
    return v;
}
float4 PSMain(V v) : SV_Target {
    float d = depth.Load(int3(v.p.xy, 0));
    float4 far = mul(float4(v.ndc, 1, 1), back);
    float z = how.x * how.y / (how.y - d * (how.y - how.x));
    float3 to = far.xyz / far.w * (z / how.y) - at.xyz;
    float out_ = saturate(1 - length(to.xy) / at.w), off = saturate(1 - abs(to.z) / how.w);
    return float4(0, 0, 0, how.z * smoothstep(0, 0.8, out_) * smoothstep(0, 0.5, off));
}
)";
struct ShadowCB {
    float back[16], rect[4], at[4], how[4];
};
constexpr float kReach = 40.0f;   // inches over and under the feet
} // namespace

int WorldBodies::add(ID3D11Device* dev, WorldActors& actors, int w, int h, const WorldBodyModel& body, const GameVals& vals) {
    if (!dev || !body.model || !body.prep) return -1;
    if (!layer_) {
        auto layer = std::make_shared<ActorLayer>();
        if (!layer->create(dev)) return -1;
        layer_ = std::move(layer);
        if (actors.create(dev)) actors.resize(dev, w, h);   // refused: all looks draw them as Materials does
        actors.set_layer(layer_);
    }
    const int at = layer_->add(dev, *body.model, *body.prep);
    if (at >= 0 && body.parts && !body.model->gameMaterials.empty()) actors.add(dev, at, *body.parts, body.model, vals);
    return at;
}

void WorldBodies::clear(WorldActors& actors) {
    own_.clear(), others_.clear(), othersShadows_.clear();
    shadow_ = {};
    join(actors);
    layer_.reset();
    actors = WorldActors{};
    ++round_;
}

void WorldBodies::show(WorldActors& actors, std::vector<CineActorDraw> bodies, const WorldRoundShadow& shadow) {
    own_ = std::move(bodies);
    shadow_ = shadow;
    join(actors);
}

void WorldBodies::show_others(WorldActors& actors, std::vector<CineActorDraw> bodies, std::vector<WorldRoundShadow> shadows) {
    if (bodies.empty() && others_.empty()) return;
    others_ = std::move(bodies);
    othersShadows_ = std::move(shadows);
    join(actors);
}

void WorldBodies::join(WorldActors& actors) {
    shown_ = own_;
    shown_.insert(shown_.end(), others_.begin(), others_.end());
    if (!layer_) shown_.clear();
    std::erase_if(shown_, [&](const CineActorDraw& a) { return !layer_->has(a.model) || a.opacity <= 0; });
    actors.show(shown_);
}

bool WorldBodies::make_shadow(ID3D11Device* dev) {
    if (vs_ || shadowFailed_) return !shadowFailed_;
    shadowFailed_ = true;
    ComPtr<ID3DBlob> vs, ps, err;
    if (FAILED(D3DCompile(kShadow, std::strlen(kShadow), "world_bodies", nullptr, nullptr, "VSMain", "vs_5_0", 0, 0, &vs, &err)) ||
        FAILED(D3DCompile(kShadow, std::strlen(kShadow), "world_bodies", nullptr, nullptr, "PSMain", "ps_5_0", 0, 0, &ps, &err)) ||
        FAILED(dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &vs_)) ||
        FAILED(dev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &ps_)))
        return false;
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = sizeof(ShadowCB);
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    D3D11_BLEND_DESC bl{};
    auto& t = bl.RenderTarget[0];
    t.BlendEnable = TRUE;
    t.SrcBlend = D3D11_BLEND_SRC_ALPHA;
    t.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    t.SrcBlendAlpha = D3D11_BLEND_ZERO;
    t.DestBlendAlpha = D3D11_BLEND_ONE;
    t.BlendOp = t.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    const D3D11_DEPTH_STENCIL_DESC ds{};
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    if (FAILED(dev->CreateBuffer(&bd, nullptr, &cb_)) || FAILED(dev->CreateBlendState(&bl, &mix_)) ||
        FAILED(dev->CreateDepthStencilState(&ds, &noDepth_)) || FAILED(dev->CreateRasterizerState(&rd, &raster_)))
        return false;
    shadowFailed_ = false;
    return true;
}

void WorldBodies::draw_shadow(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* depth, const WorldCamera& cam, int w, int h) {
    if (shown_.empty() || !depth) return;
    const auto dark = [](const WorldRoundShadow& s) { return s.radius > 0 && s.strength > 0; };
    if (dark(shadow_) && make_shadow(dev)) draw_shadow(ctx, shadow_, depth, cam, w, h);
    for (const WorldRoundShadow& s : othersShadows_)
        if (dark(s) && make_shadow(dev)) draw_shadow(ctx, s, depth, cam, w, h);
}

void WorldBodies::draw_shadow(ID3D11DeviceContext* ctx, const WorldRoundShadow& shadow, ID3D11ShaderResourceView* depth, const WorldCamera& cam, int w,
                              int h) {
    const float aspect = static_cast<float>(w) / static_cast<float>(std::max(h, 1));
    ShadowCB c{};
    const Mat4 back = world_camera_sky_inv_viewproj(cam, aspect), forward = world_camera_viewproj(cam, aspect);
    std::memcpy(c.back, back.m, sizeof c.back);
    // Its box in the picture; with a corner behind the camera, the whole picture.
    float lo[2] = {1, 1}, hi[2] = {-1, -1};
    bool whole = false;
    for (int n = 0; n < 8; ++n) {
        const float p[4] = {shadow.at[0] + (n & 1 ? shadow.radius : -shadow.radius), shadow.at[1] + (n & 2 ? shadow.radius : -shadow.radius),
                            shadow.at[2] + (n & 4 ? kReach : -kReach), 1};
        float q[4] = {};
        for (int k = 0; k < 4; ++k)
            for (int r = 0; r < 4; ++r) q[k] += p[r] * forward.m[r * 4 + k];
        if (q[3] < world_camera_near(cam.farDist)) {
            whole = true;
            break;
        }
        for (int k = 0; k < 2; ++k) lo[k] = std::min(lo[k], q[k] / q[3]), hi[k] = std::max(hi[k], q[k] / q[3]);
    }
    if (whole) lo[0] = lo[1] = -1, hi[0] = hi[1] = 1;
    if (lo[0] >= 1 || lo[1] >= 1 || hi[0] <= -1 || hi[1] <= -1) return;
    for (int k = 0; k < 2; ++k) c.rect[k] = std::max(lo[k], -1.0f), c.rect[2 + k] = std::min(hi[k], 1.0f);
    for (int k = 0; k < 3; ++k) c.at[k] = shadow.at[k] - cam.pos[k];
    c.at[3] = shadow.radius;
    c.how[0] = world_camera_near(cam.farDist), c.how[1] = std::max(cam.farDist, 1.0f);
    c.how[2] = std::clamp(shadow.strength, 0.0f, 1.0f), c.how[3] = kReach;
    ctx->UpdateSubresource(cb_.Get(), 0, nullptr, &c, 0, 0);
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ctx->VSSetShader(vs_.Get(), nullptr, 0);
    ctx->PSSetShader(ps_.Get(), nullptr, 0);
    ctx->VSSetConstantBuffers(0, 1, cb_.GetAddressOf());
    ctx->PSSetConstantBuffers(0, 1, cb_.GetAddressOf());
    ctx->PSSetShaderResources(0, 1, &depth);
    ctx->RSSetState(raster_.Get());
    ctx->OMSetBlendState(mix_.Get(), nullptr, 0xffffffff);
    ctx->OMSetDepthStencilState(noDepth_.Get(), 0);
    ctx->Draw(4, 0);
    ID3D11ShaderResourceView* none = nullptr;
    ctx->PSSetShaderResources(0, 1, &none);
}

void WorldBodies::draw_plain(const ActorLayer::Frame& f, int pass) {
    if (!layer_) return;
    for (const CineActorDraw& a : shown_) layer_->draw(f, a, pass);
}

} // namespace castlemist::render
