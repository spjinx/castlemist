/// @file
/// @brief The map's lights in WorldView (world_lights.h).

#include "world_lights.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "world_camera.h"
#include "world_lights_hlsl.h"

namespace castlemist::render {

using Microsoft::WRL::ComPtr;
using world::light_curve;
using world::light_curve_index;

namespace {

constexpr float kPi = 3.14159265f;
// Limits against damaged files. Real maps: at most 2,409 placed lights, reach 10,000.
constexpr size_t kMaxPlaced = 20000, kMaxCarried = 20000;
constexpr float kMaxReach = 50000, kMaxPlace = 1e7f;
constexpr float kFadeScore = 0.4f;   ///< pick_lights: how far above the first light left out one shines in full

bool finite3(const float v[3]) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }
bool at_a_place(const float v[3]) {
    return finite3(v) && std::fabs(v[0]) < kMaxPlace && std::fabs(v[1]) < kMaxPlace && std::fabs(v[2]) < kMaxPlace;
}

/// The two distances made safe: the end within reach and at least a little past the start. False: it reaches nothing.
bool safe_reach(float& from, float& to) {
    if (!std::isfinite(from) || !std::isfinite(to) || !(to > 0)) return false;
    to = std::min(to, kMaxReach);
    from = std::clamp(from, 0.0f, to);
    return true;
}
float per_reach(const ShownLight& l) { return 1.0f / std::max(l.farDistance - l.nearDistance, 1e-3f); }

void cone_of(const ShownLight& l, float out[4]) {
    out[0] = out[1] = out[2] = 0;
    out[3] = 1;
    if (!l.spot) return;
    const float edge = std::cos(l.outer), k = 1.0f / std::max(std::cos(l.inner) - edge, 1e-4f);
    for (int i = 0; i < 3; ++i) out[i] = l.dir[i] * k;
    out[3] = -edge * k;
}

float smooth(float t) { return (3 - 2 * t) * t * t; }
/// The wandering flicker's wave: up and down once per unit, eased.
float wander_wave(float x) {
    x = std::fabs(x);
    return smooth(std::fabs(2 * (x - std::floor(x)) - 1));
}

float wander(const LightCurve& c, float dt, LightFlicker& f) {
    const float spread = std::clamp(c.phase, 1e-4f, 1.0f);
    float step = dt * c.gust;
    if (!(step >= 1e-6f)) return f.value;
    const float low = std::fabs(f.value) + 0.01f;
    step *= (1 - low) * spread + low;
    f.walked += step;
    f.since += step;
    if (f.rate < f.since) {
        f.lastRate = f.rate;
        f.seed = static_cast<uint32_t>(static_cast<uint64_t>(f.seed) * 48271u % 2147483647u);
        if (f.seed == 0) f.seed = 123459876u;
        f.rate = static_cast<float>(static_cast<double>(f.seed) / 2147483647.0) + 0.2f;
        f.since = 0;
    }
    const float t = f.rate > 0 ? smooth(std::clamp(f.since / f.rate, 0.0f, 1.0f)) : 1.0f;
    const float a = wander_wave(f.walked * f.lastRate), b = wander_wave(f.walked * f.rate);
    f.value = a + (b - a) * t;
    return f.value;
}

/// The curve's value now: its shape over the period, small noise, and gusts.
float curve_now(const LightCurve& c, double time, float dt, LightFlicker& f) {
    const float x = c.phase > 0 ? static_cast<float>(std::fmod(time + c.offset, static_cast<double>(c.phase)) / c.phase) : 0.0f;
    const float base = light_curve(light_curve_index(c.curveType), x < 0 ? x + 1 : x);
    const float a = x * kPi;
    const float noise = std::sin(2 * a) * std::cos(a + 0.7f) * c.noise * 0.5f;
    float gust = 0;
    if (c.gust != 0) {
        const float g = f.gust, q = g * 1.357f + 1.8f;
        float r = -((std::sin(q) * std::cos(g) + std::cos(g - 1) * 0.73692f) * 1.357f + std::cos(q) * std::sin(g)) / 6;
        if (r < 0) r *= -0.5f;
        r = std::min(r, 0.01f);
        f.gust = std::fmod(g + dt * c.gustFreq * r, 2000 * kPi);   // 1.357 x 2000 pi is a whole number of turns too
        const float h = f.gust;
        gust = (std::cos(h * 1.357f + 1.8f) * std::cos(h) + std::sin(1 - h) + 3) / 6 * c.gust;
    }
    return base + noise + gust;
}

struct LightsCB {
    float eye[4], ray[4], rayX[4], rayY[4];
    float pos[kMaxWorldLights][4], col[kMaxWorldLights][4], cone[kMaxWorldLights][4];
};
static_assert(kMaxWorldLights == 48, "the arrays in world_lights_hlsl.h");
static_assert(sizeof(LightsCB) == 64 + 48 * 48);

/// Adds the lights to the game's light buffer (kLightAccum fills it with the sky and the sun first). The game draws a
/// ball or a cone for each light with the same sum per pixel; its shine (alpha) stays 0, as for the game's point lights.
constexpr const char* kLightPass = CM_WORLD_LIGHTS_HLSL R"(
cbuffer LightPass : register(b0) { float uNear; float uFar; float uEncode; float uPad; };
Texture2D tNormal : register(t0);
Texture2D<float> tDepth : register(t1);
float4 VSMain(uint id : SV_VertexID) : SV_Position {
    float2 t = float2((id << 1) & 2, id & 2);
    return float4(t * float2(2, -2) + float2(-1, 1), 0, 1);
}
float4 PSMain(float4 sv : SV_Position) : SV_Target {
    int3 at = int3(sv.xy, 0);
    float3 n = tNormal.Load(at).rgb * 2.0 - 1.0;
    if (dot(n, n) < 0.01) discard;   // the sky
    float depth = uNear * uFar / (uFar - tDepth.Load(at) * (uFar - uNear));
    return float4(worldLights(float4(sv.xy, 0, depth), normalize(n)) * uEncode, 0);
}
)";

} // namespace

// ---- the maths ---------------------------------------------------------------

float light_strength(const LightState& s, const LightCurve* c, double time, float dt, LightFlicker& f) {
    float v = s.intensity + 1;
    if (c && !s.steady)
        v = (c->curveType & 0x40000u) ? wander(*c, dt, f) * c->amplitude + s.intensity
                                      : (curve_now(*c, time, dt, f) + s.intensity) * c->amplitude;
    return std::isfinite(v) ? std::clamp(v, 0.0f, world::kMaxLightStrength) : 0.0f;
}

void light_at(const ShownLight& l, const float p[3], const float n[3], float rgb[3]) {
    const float v[3] = {l.pos[0] - p[0], l.pos[1] - p[1], l.pos[2] - p[2]};
    const float d = std::max(std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]), 1e-3f);
    float cone[4], facing = 0, inCone = 0;
    cone_of(l, cone);
    for (int k = 0; k < 3; ++k) {
        facing += v[k] / d * n[k];
        inCone -= v[k] / d * cone[k];
    }
    const auto sat = [](float x) { return std::clamp(x, 0.0f, 1.0f); };
    const float s = sat((l.farDistance - d) * per_reach(l)) * sat(facing) * sat(inCone + cone[3]);
    for (int k = 0; k < 3; ++k) rgb[k] = l.color[k] * s;
}

float light_score(const ShownLight& l, const float eye[3]) {
    const float half = 0.5f * (l.farDistance - l.nearDistance);
    const float d = std::hypot(l.pos[0] - eye[0], l.pos[1] - eye[1], l.pos[2] - eye[2]);
    return 3 * (std::min(1.0f, (l.color[0] + l.color[1] + l.color[2]) / 3) + std::min(1.0f, half * 0.000125f)) +
           8 * (1 - std::clamp((d - half) / 12000, 0.0f, 1.0f));
}

std::vector<LightPick> pick_lights(const std::vector<ShownLight>& lights, const float eye[3], const float planes[6][4], size_t most) {
    std::vector<LightPick> out;
    for (size_t i = 0; i < lights.size(); ++i) {
        const ShownLight& l = lights[i];
        if (!(l.color[0] + l.color[1] + l.color[2] > 0.002f)) continue;
        bool in = true;
        for (int k = 0; k < 6 && in; ++k)
            in = planes[k][0] * l.pos[0] + planes[k][1] * l.pos[1] + planes[k][2] * l.pos[2] + planes[k][3] >= -l.farDistance;
        if (in) out.push_back({static_cast<uint32_t>(i), light_score(l, eye), 1});
    }
    const auto better = [](const LightPick& a, const LightPick& b) { return a.score != b.score ? a.score > b.score : a.light < b.light; };
    if (out.size() > most) {
        std::partial_sort(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(most) + 1, out.end(), better);
        const float cut = out[most].score;
        out.resize(most);
        for (LightPick& p : out) p.fade = std::clamp((p.score - cut) / kFadeScore, 0.0f, 1.0f);
    } else {
        std::sort(out.begin(), out.end(), better);
    }
    return out;
}

// ---- the lights --------------------------------------------------------------

void WorldLights::reset() {
    placed_.clear();
    curves_.clear();
    carried_.clear();
    shown_ = 0;
    flickers_ = false;
    clock_ = -1;
    made_ = nullptr;   // the next device may have the same address
}

void WorldLights::set_placed(const castlemist::model::Extractor::MapLights& in) {
    placed_.clear();
    curves_ = in.curves;
    for (size_t i = 0; i < in.lights.size() && placed_.size() < kMaxPlaced;) {
        const auto& first = in.lights[i];
        size_t n = 1;   // a group's records: one light's two states
        while (i + n < in.lights.size() && first.groupIndex >= 0 && in.lights[i + n].groupIndex == first.groupIndex) ++n;
        Placed p;
        bool any = false;
        for (size_t s = 0; s < 2; ++s) {
            const auto& r = in.lights[i + std::min(s, n - 1)];
            LightState& o = p.state[s];
            castlemist::model::lightColorFromStored(r.color, o.color);
            o.nearDistance = r.nearDistance;
            o.farDistance = r.farDistance;
            o.steady = (r.flags & 2) != 0;
            o.intensity = std::isfinite(r.intensity) && safe_reach(o.nearDistance, o.farDistance) ? r.intensity : -1.0f;
        }
        i += n;
        if (!at_a_place(first.position)) continue;
        std::memcpy(p.at.pos, first.position, sizeof p.at.pos);
        p.at.spot = first.spot;
        if (first.spot) {
            const float* d = first.direction;
            const float len = std::hypot(d[0], d[1], d[2]);
            if (!finite3(d) || !(len > 1e-3f) || !std::isfinite(first.innerAngle) || !std::isfinite(first.outerAngle)) continue;
            for (int k = 0; k < 3; ++k) p.at.dir[k] = d[k] / len;
            p.at.outer = std::clamp(first.outerAngle, 0.01f, kPi);
            p.at.inner = std::clamp(first.innerAngle, 0.0f, p.at.outer);
        }
        if (first.curve >= 0 && static_cast<size_t>(first.curve) < curves_.size()) {
            const LightCurve& c = curves_[static_cast<size_t>(first.curve)];
            const float all[] = {c.gust, c.gustFreq, c.noise, c.phase, c.offset, c.amplitude};
            if (std::all_of(std::begin(all), std::end(all), [](float v) { return std::isfinite(v); })) p.curve = first.curve;
        }
        for (int s = 0; s < 2; ++s) {
            p.mean[s] = world::light_mean_strength(p.state[s].intensity, p.state[s].steady, p.curve >= 0 ? &curves_[static_cast<size_t>(p.curve)] : nullptr);
            any |= p.mean[s] > 0;
        }
        if (!any) continue;
        p.flicker.seed = static_cast<uint32_t>(placed_.size() * 7919 + 1);
        placed_.push_back(p);
    }
}

void WorldLights::add(uint32_t m, const std::vector<EffectLightCPU>& lights, const std::vector<Mat4>& placements) {
    std::erase_if(carried_, [m](const Carried& c) { return c.model == m; });
    for (const EffectLightCPU& in : lights) {
        ShownLight l;
        l.nearDistance = in.nearDistance;
        l.farDistance = in.farDistance;
        if (!(in.intensity > 0) || !finite3(in.color) || !finite3(in.pos) || !safe_reach(l.nearDistance, l.farDistance)) continue;
        for (int k = 0; k < 3; ++k) l.color[k] = in.color[k] * std::min(in.intensity, world::kMaxLightStrength);
        for (const Mat4& w : placements) {
            if (carried_.size() >= kMaxCarried) return;
            const Vec3 p = transformPoint({in.pos[0], in.pos[1], in.pos[2]}, w);
            l.pos[0] = p.x; l.pos[1] = p.y; l.pos[2] = p.z;   // the reach does not grow with the prop
            if (at_a_place(l.pos)) carried_.push_back({m, l});
        }
    }
}

// ---- drawing -----------------------------------------------------------------

bool WorldLights::create(ID3D11Device* dev) {
    if (made_ == dev) return !failed_;
    made_ = dev;
    failed_ = true;
    ComPtr<ID3DBlob> vs, ps, err;
    if (FAILED(D3DCompile(kLightPass, std::strlen(kLightPass), "world_lights", nullptr, nullptr, "VSMain", "vs_5_0", 0, 0, &vs, &err)) ||
        FAILED(D3DCompile(kLightPass, std::strlen(kLightPass), "world_lights", nullptr, nullptr, "PSMain", "ps_5_0", 0, 0, &ps, &err)) ||
        FAILED(dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &vs_)) ||
        FAILED(dev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &ps_)))
        return false;
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.ByteWidth = sizeof(LightsCB);
    if (FAILED(dev->CreateBuffer(&bd, nullptr, &cb_))) return false;
    bd.ByteWidth = 16;
    if (FAILED(dev->CreateBuffer(&bd, nullptr, &passCb_))) return false;
    D3D11_BLEND_DESC bl{};
    auto& t = bl.RenderTarget[0];
    t.BlendEnable = TRUE;
    t.SrcBlend = t.DestBlend = t.SrcBlendAlpha = t.DestBlendAlpha = D3D11_BLEND_ONE;
    t.BlendOp = t.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(dev->CreateBlendState(&bl, &add_))) return false;
    failed_ = false;
    return true;
}

void WorldLights::begin(const Frame& f) {
    shown_ = 0;
    flickers_ = false;
    if (!f.on || (placed_.empty() && carried_.empty())) return;
    const float dt = clock_ < 0 ? 0.0f : static_cast<float>(std::clamp(f.clock - clock_, 0.0, 0.1));
    clock_ = f.clock;
    if (!create(f.dev)) return;
    const int state = f.night ? 1 : 0;
    all_.clear();
    from_.clear();
    for (size_t i = 0; i < placed_.size(); ++i) {
        const Placed& p = placed_[i];
        if (!(p.mean[state] > 0)) continue;
        ShownLight l = p.at;
        const LightState& s = p.state[state];
        for (int k = 0; k < 3; ++k) l.color[k] = s.color[k] * p.mean[state];
        l.nearDistance = s.nearDistance;
        l.farDistance = s.farDistance;
        all_.push_back(l);
        from_.push_back(static_cast<int>(i));
    }
    if (f.props)
        for (const Carried& c : carried_) {
            all_.push_back(c.light);
            from_.push_back(-1);
        }
    const std::vector<LightPick> picks = pick_lights(all_, f.cam->pos, f.planes, kMaxWorldLights);
    LightsCB c{};
    for (const LightPick& pick : picks) {
        ShownLight& l = all_[pick.light];
        if (const int i = from_[pick.light]; i >= 0) {
            Placed& p = placed_[static_cast<size_t>(i)];
            const LightState& s = p.state[state];
            const LightCurve* curve = p.curve >= 0 ? &curves_[static_cast<size_t>(p.curve)] : nullptr;
            const float now = light_strength(s, curve, f.clock, dt, p.flicker);
            for (int k = 0; k < 3; ++k) l.color[k] = s.color[k] * now;
            flickers_ |= curve && !s.steady && (light_curve_index(curve->curveType) > 0 || (curve->curveType & 0x40000u) || curve->gust != 0 || curve->noise != 0);
        }
        const size_t n = static_cast<size_t>(shown_++);
        for (int k = 0; k < 3; ++k) {
            c.pos[n][k] = l.pos[k];
            c.col[n][k] = l.color[k] * pick.fade;
        }
        c.pos[n][3] = l.farDistance;
        c.col[n][3] = per_reach(l);
        cone_of(l, c.cone[n]);
    }
    Vec3 fwd, right, up;
    world_camera_basis(*f.cam, fwd, right, up);
    const float ty = std::tan(0.5f * f.cam->fovY), tx = ty * static_cast<float>(f.w) / static_cast<float>(std::max(1, f.h));
    const float r[3] = {right.x, right.y, right.z}, u[3] = {up.x, up.y, up.z}, d[3] = {fwd.x, fwd.y, fwd.z};
    for (int k = 0; k < 3; ++k) {
        c.eye[k] = f.cam->pos[k];
        c.ray[k] = d[k] - r[k] * tx + u[k] * ty;
        c.rayX[k] = r[k] * 2 * tx / static_cast<float>(std::max(1, f.w));
        c.rayY[k] = -u[k] * 2 * ty / static_cast<float>(std::max(1, f.h));
    }
    c.eye[3] = static_cast<float>(shown_);
    far_ = std::max(f.cam->farDist, 1.0f);
    near_ = world_camera_near(f.cam->farDist);
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(f.ctx->Map(cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) { shown_ = 0; return; }
    std::memcpy(ms.pData, &c, sizeof c);
    f.ctx->Unmap(cb_.Get(), 0);
}

void WorldLights::bind(ID3D11DeviceContext* ctx, bool lit) {
    // A slot without a buffer reads as zeros: no lights.
    ID3D11Buffer* b = shown_ > 0 && lit ? cb_.Get() : nullptr;
    ctx->PSSetConstantBuffers(kWorldLightsSlot, 1, &b);
}

void WorldLights::add_to_light_buffer(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* target, ID3D11ShaderResourceView* normals,
                                      ID3D11ShaderResourceView* depth, float encode) {
    if (shown_ == 0 || !target || !normals || !depth) return;
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(ctx->Map(passCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return;
    const float pass[4] = {near_, far_, encode, 0};
    std::memcpy(ms.pData, pass, sizeof pass);
    ctx->Unmap(passCb_.Get(), 0);
    ctx->OMSetRenderTargets(1, &target, nullptr);   // the depth is read now
    ctx->OMSetBlendState(add_.Get(), nullptr, 0xffffffff);
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vs_.Get(), nullptr, 0);
    ctx->PSSetShader(ps_.Get(), nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, passCb_.GetAddressOf());
    bind(ctx, true);
    ID3D11ShaderResourceView* in[2] = {normals, depth};
    ctx->PSSetShaderResources(0, 2, in);
    ctx->Draw(3, 0);
    in[0] = in[1] = nullptr;
    ctx->PSSetShaderResources(0, 2, in);
    ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
}

} // namespace castlemist::render
