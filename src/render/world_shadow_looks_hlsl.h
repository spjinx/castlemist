/// @file
/// @brief Where a live shadow's picture is looked at, in HLSL: the client's 18 places in a disc and how much each counts for
///        (docs/research/gw2-engine-last-picture.md, section 3). The sun's shadows and the lamps' use the same ones.
///
/// @warning Not a public header -- internal to `src/render/`.

#pragma once

/// kShadowLooks, and shadowLook(k, uv): look k, turned by an angle that hangs on the place @p uv, in points of the
/// picture; z: its share. Once in a source, however many of its parts ask for it.
#define CM_SHADOW_LOOKS_HLSL R"(
#ifndef CM_SHADOW_LOOKS
#define CM_SHADOW_LOOKS
static const float3 kShadowLooks[18] = {
    float3(-0.220147, 0.976896, 0.053378), float3(-0.735514, 0.693436, 0.053266), float3(-0.200476, 0.310353, 0.058720),
    float3(0.180822, 0.454146, 0.058061), float3(0.292754, 0.937414, 0.053604), float3(0.564255, 0.207879, 0.057283),
    float3(0.178031, 0.024583, 0.059398), float3(0.613912, -0.205936, 0.056920), float3(-0.385540, -0.070092, 0.058610),
    float3(0.962838, 0.378319, 0.052983), float3(-0.886362, 0.032122, 0.054663), float3(-0.466531, -0.741458, 0.054779),
    float3(0.006773, -0.574796, 0.057479), float3(-0.739828, -0.410584, 0.055091), float3(0.590785, -0.697557, 0.054370),
    float3(-0.081436, -0.963262, 0.053781), float3(1.000000, -0.100160, 0.053335), float3(0.622430, 0.680868, 0.054278)};
// Sine and cosine of the angle all looks at this place are turned by.
float2 shadowTurn(float2 uv) {
    float s, c;
    sincos(frac(sin(dot(uv, float2(25.9796, 156.466))) * 43758.547) * 12.566, s, c);
    return float2(s, c);
}
float3 shadowLook(int k, float2 turn) {
    float3 o = kShadowLooks[k];
    return float3(float2(o.x * turn.y - o.y * turn.x, o.y * turn.y + o.x * turn.x) * 1.723, o.z);
}
#endif
)"
