/// @file
/// @brief The light buffer with corners, lift, shine and shadows (world_game_light.h). The rules and numbers were read in the
///        client's shaders and are written out here in our own words (docs/research/gw2-engine-last-picture.md).

#include "world_game_light.h"

#include <algorithm>
#include <cmath>

#include "detail/math.h"
#include "world_camera.h"
#include "world_live_shadows.h"
#include "world_shadows.h"
#include "world_shadows_hlsl.h"

namespace castlemist::render {

using Microsoft::WRL::ComPtr;

namespace {

struct LightCB {
    float sh[3][4], sun[4], sunColor[4];
    float ray[4], rayX[4], rayY[4], eye[4];
    float nearDist, farDist, encode, shine;
    float corner[4];   // amount, brighten, contrast, sunScale
    float size[4];     // the picture's, then the corners'
    float step[4];     // xy: one pixel across or down in the corners' picture; z: a screen height at distance 1; w: corners on
    float touch[4];    // toward the sun, across and up in half pictures at distance 1, and ahead; w: contact shadows on
};
static_assert(sizeof(LightCB) == 14 * 16);

constexpr const char* kLight = CM_SCREEN_PASS_HLSL CM_WORLD_SHADOWS_HLSL R"(
cbuffer LightCB : register(b0) {
    float4 uSh[3]; float4 uSun; float4 uSunColor;
    float4 uRay; float4 uRayX; float4 uRayY; float4 uEye;
    float uNear; float uFar; float uEncode; float uShine;
    float4 uCorner;
    float4 uSize;
    float4 uStep;
    float4 uTouch;
};
Texture2D t0 : register(t0);
Texture2D t1 : register(t1);
Texture2D t2 : register(t2);
SamplerState sClamp : register(s0);

float Distance(float d) { return uNear * uFar / (uFar - d * (uFar - uNear)); }
int3 Pixel(float2 uv) { return int3(clamp(int2(uv * uSize.xy), 0, int2(uSize.xy) - 1), 0); }
// From the camera to what pixel p of the picture shows.
float3 Place(int3 p, float distance) { return (uRay.xyz + (p.x + 0.5) * uRayX.xyz + (p.y + 0.5) * uRayY.xyz) * distance; }

// t0 normals, t1 depth. x: how much of the light gets into this corner, y: the distance over the far plane.
float4 PSCorners(Screen i) : SV_Target {
    int3 p = Pixel(i.uv);
    float d = t1.Load(p).r;
    float3 n = t0.Load(p).rgb * 2 - 1;
    float len = length(n), z = Distance(d);
    if (len < 0.1 || d >= 1) return float4(1, z / uFar, 0, 0);
    n /= len;
    float3 at = Place(p, z);
    float reach = 0.03 * uStep.z * z, reach2 = reach * reach;
    float radius = 1 / uSize.y, grow = max((0.03 - radius) / 12, 0);
    float all = 0, up = 0;
    [loop] for (int k = 0; k < 12; ++k) {
        radius += grow;
        float s, c;
        sincos((k + 1) * 2.6166, s, c);
        int3 q = Pixel(i.uv + float2(c, s) * radius);
        float3 v = Place(q, Distance(t1.Load(q).r)) - at;
        float v2 = dot(v, v);
        if (v2 <= 0) continue;
        float3 to = v / sqrt(v2);
        float near = Smooth(min(5 * v2 / reach2, 1));
        float hides = max(dot(to, n) - 0.4, 0) * max(1 - v2 / reach2, 0) * near * near;
        all += hides;
        up += hides * Smooth((1 - to.z) * 0.5);   // z grows down
    }
    float2 left = 1 - pow(max(float2(all, up) / 3 * Smooth((z - 20) * 0.025), 1e-6), uCorner.z);
    float facing = saturate(dot(n, -normalize(at)));
    float open = left.y + (0.25 + 0.75 * facing * facing) * (left.x - left.y);
    return float4(saturate(open), z / uFar, 0, 0);
}

// t0 the corners: smoothed along uStep.xy, not over an edge in distance.
float4 PSBlur(Screen i) : SV_Target {
    static const float2 kLooks[4] = {float2(-3.404, 0.155872), float2(-1.458429, 0.267542), float2(1.458429, 0.267542), float2(3.404, 0.155872)};
    float2 mid = t0.SampleLevel(sClamp, i.uv, 0).xy;
    float sum = mid.x * 0.153170, weight = 0.153170;
    [unroll] for (int k = 0; k < 4; ++k) {
        float2 s = t0.SampleLevel(sClamp, i.uv + kLooks[k].x * uStep.xy, 0).xy;
        float w = kLooks[k].y * (1 - Smooth(abs(s.y - mid.y) / (0.0001 + 0.0099 * mid.y)));
        sum += s.x * w;
        weight += w;
    }
    return float4(sum / weight, mid.y, 0, 0);
}

// The corners at a pixel of the picture: of the four around it those at its own distance.
float Corner(float2 uv, float depth) {
    float mid = t2.SampleLevel(sClamp, uv, 0).x, sum = 0, weight = 0;
    [unroll] for (int k = 0; k < 4; ++k) {
        float2 s = t2.SampleLevel(sClamp, uv + float2(k & 1 ? 0.9 : -0.9, k & 2 ? 0.9 : -0.9) / uSize.zw, 0).xy;
        float w = 1 - Smooth(abs(s.y - depth) / (0.00005 + 0.00095 * depth));
        sum += s.x * w;
        weight += w;
    }
    return lerp(mid, sum / max(weight, 1e-5), min(weight, 1));
}

// What small things close by leave of the sun: up to ten steps of 8.75 pixels toward it, past what the picture shows.
// p: the pixel, d: its depth, z: its distance.
float Touch(int2 p, float2 uv, float d, float z) {
    float3 from = float3(uv.x * 2 - 1, 1 - uv.y * 2, d);
    float3 there = float3(from.xy, 1) * z + uTouch.xyz * 10000;
    float side = there.z < 0 ? -1 : 1;
    there.z = side * max(abs(there.z), 1e-3);
    float3 way = float3(there.xy / there.z, uFar / (uFar - uNear) * (1 - uNear / there.z)) - from;
    float pixels = length(way.xy * 0.5 * uSize.xy);
    float noise = frac(frac(dot(p + 0.5, float2(0.067111, 0.005837))) * 52.982918);
    way *= side * min(8.75, pixels * 0.1) / max(pixels, 1e-4) * (0.8 + 0.2 * noise);   // no further than to the light
    float2 hides = lerp(float2(0.07, 1), float2(0.6, 10), Smooth((z - 700) / 300));
    [loop] for (int k = 1; k <= 10; ++k) {
        float3 q = from + way * k;
        int2 at = int2((q.xy * float2(0.5, -0.5) + 0.5) * uSize.xy);
        if (any(at < 0) || any(at >= int2(uSize.xy))) break;
        float behind = Distance(q.z) - Distance(t1.Load(int3(at, 0)).r);
        if (behind >= hides.x && behind <= hides.y) return k * 0.1;
    }
    return 1;
}

// t0 normals and gloss, t1 depth, t2 the corners.
float4 PSLight(Screen i) : SV_Target {
    int3 p = int3(i.pos.xy, 0);
    float4 g = t0.Load(p);
    float3 n = g.rgb * 2 - 1;
    float len = length(n);
    if (len < 0.1) return float4(uSh[0].w, uSh[1].w, uSh[2].w, 0) * uEncode;   // no surface of the game's here
    n /= len;
    float d = t1.Load(p).r, z = Distance(d);
    float3 at = Place(p, z);
    float hidden = uStep.w != 0 ? Corner(i.uv, z / uFar) - 1 : 0;
    float4 n4 = float4(n, 1);
    float3 ambient = max(float3(dot(n4, uSh[0]), dot(n4, uSh[1]), dot(n4, uSh[2])), uCorner.y != 0 || uStep.w != 0 ? 0 : -1e30);
    if (uCorner.y != 0) ambient = lerp(ambient, sqrt(saturate(ambient)), uCorner.y);
    ambient *= max(1 + hidden * uCorner.x, 0);
    float open = max(1 + hidden * uCorner.x * uCorner.w, 0);
    float sun = saturate(dot(n4, uSun)), lit = worldLit(uEye.xyz + at);
    [branch] if (uTouch.w != 0 && lit > 0 && dot(n, at) <= 0) lit = min(lit, Touch(p.xy, i.uv, d, z));
    lit = sunLeft(lit);
    float shine = pow(sun, 8) * uSunColor.w * lit;
    if (uShine != 0) {
        float3 h = normalize(normalize(uSun.xyz + float3(0, 0, 1e-9)) - normalize(at));
        shine = 0.5 * pow(max(dot(n, h), 1e-4), g.a * 128) * open * max(lit, 0.5);
    }
    return float4(ambient + uSunColor.rgb * sun * lit * open, shine) * uEncode;
}
)";

} // namespace

std::vector<ShaderText> WorldGameLight::shader_texts() {
    return {{kLight, "VSScreen", "vs_5_0"}, {kLight, "PSCorners", "ps_5_0"}, {kLight, "PSBlur", "ps_5_0"}, {kLight, "PSLight", "ps_5_0"}};
}

bool WorldGameLight::ready(ID3D11Device* dev, int w, int h) {
    if (made_ != dev) {
        reset();
        made_ = dev;
        UINT can = 0;
        constexpr UINT need = D3D11_FORMAT_SUPPORT_SHADER_SAMPLE | D3D11_FORMAT_SUPPORT_RENDER_TARGET;
        if (FAILED(dev->CheckFormatSupport(cornerFormat_, &can)) || (can & need) != need) cornerFormat_ = DXGI_FORMAT_R16G16_FLOAT;
        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        failed_ = !pass_.create(dev, kLight, sizeof(LightCB)) || !pass_.pixel(dev, kLight, "PSCorners", psCorners_) ||
                  !pass_.pixel(dev, kLight, "PSBlur", psBlur_) || !pass_.pixel(dev, kLight, "PSLight", psLight_) ||
                  FAILED(dev->CreateSamplerState(&sd, &shadow_));
    }
    return !failed_ && half_[0].fit(dev, (w + 1) / 2, (h + 1) / 2, cornerFormat_) && half_[1].fit(dev, (w + 1) / 2, (h + 1) / 2, cornerFormat_);
}

int WorldGameLight::draw(const Frame& f) {
    drawn_ = false;
    if (!f.target || !f.normals || !f.depth || !ready(f.dev, f.w, f.h)) return 0;
    LightCB c{};
    static constexpr const char* kNames[] = {"shRed", "shGreen", "shBlue", "shSun", "shSunColor"};
    float* const to[] = {c.sh[0], c.sh[1], c.sh[2], c.sun, c.sunColor};
    for (size_t i = 0; i < 5; ++i)
        if (const auto it = f.vals->find(kNames[i]); it != f.vals->end()) std::copy_n(it->second.data(), std::min<size_t>(it->second.size(), 4), to[i]);
    Vec3 fwd, right, up;
    world_camera_basis(*f.cam, fwd, right, up);
    const float ty = std::tan(0.5f * f.cam->fovY), tx = ty * static_cast<float>(f.w) / static_cast<float>(f.h);
    const float r[3] = {right.x, right.y, right.z}, u[3] = {up.x, up.y, up.z}, d[3] = {fwd.x, fwd.y, fwd.z};
    for (int k = 0; k < 3; ++k) {
        c.eye[k] = f.cam->pos[k];
        c.ray[k] = d[k] - r[k] * tx + u[k] * ty;
        c.rayX[k] = r[k] * 2 * tx / static_cast<float>(f.w);
        c.rayY[k] = -u[k] * 2 * ty / static_cast<float>(f.h);
    }
    c.farDist = std::max(f.cam->farDist, 1.0f);
    c.nearDist = world_camera_near(f.cam->farDist);
    c.encode = f.encode;
    c.shine = f.steps & kStepShine ? 1.0f : 0.0f;
    const bool corners = (f.steps & kStepCorners) != 0;
    c.corner[0] = f.corners.amount;
    c.corner[1] = f.steps & kStepLift ? f.corners.brighten : 0.0f;
    c.corner[2] = f.corners.contrast;
    c.corner[3] = f.corners.sunScale;
    c.size[0] = static_cast<float>(f.w);
    c.size[1] = static_cast<float>(f.h);
    c.size[2] = static_cast<float>(half_[0].w);
    c.size[3] = static_cast<float>(half_[0].h);
    if (f.steps & kStepTouch) {
        const Vec3 s = norm({c.sun[0], c.sun[1], c.sun[2]});
        c.touch[0] = dot(s, right) / tx;
        c.touch[1] = dot(s, up) / ty;
        c.touch[2] = dot(s, fwd);
        c.touch[3] = 1;
    }
    c.step[2] = 2 * ty;
    c.step[3] = corners ? 1.0f : 0.0f;
    int draws = 0;
    pass_.begin(f.ctx, false);
    if (corners) {
        pass_.draw(f.ctx, psCorners_.Get(), half_[0], {f.normals, f.depth}, &c);
        for (int k = 0; k < 2; ++k) {   // across, then down
            c.step[0] = k ? 0.0f : 1 / c.size[2];
            c.step[1] = k ? 1 / c.size[3] : 0.0f;
            pass_.draw(f.ctx, psBlur_.Get(), half_[1 - k], {half_[k].srv.Get()}, &c);
        }
        draws += 3;
        drawn_ = true;
    }
    f.ctx->PSSetSamplers(kWorldShadowsSampler, 1, shadow_.GetAddressOf());
    if (f.live) f.live->bind_sampler(f.ctx);
    pass_.draw(f.ctx, psLight_.Get(), f.target, f.w, f.h, {f.normals, f.depth, corners ? half_[0].srv.Get() : nullptr}, &c);
    pass_.end(f.ctx);
    return draws + 1;
}

} // namespace castlemist::render
