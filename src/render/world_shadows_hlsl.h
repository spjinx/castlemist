/// @file
/// @brief The sun's shadows in the world shaders, the map's baked one and the live ones before it: a string of HLSL that
///        goes in front of a shader's source.
///
/// @warning Not a public header -- internal to `src/render/`.

#pragma once

#include "world_live_shadows_hlsl.h"

/// worldSun(map-space point): what is left of the sun there, 1 (all) without any shadow: an unbound buffer reads as
/// zeros. worldLit and sunLeft are its two halves: how much of the place the sun sees, and what the hour's strength of
/// shadows makes of that. The test and its numbers are the client's (docs/research/gw2-map-shadows.md, "How the client draws it");
/// world_shadow_lit (render/world_shadow_map.h) is the same on the CPU. Two things are ours: the 3 x 3 average is
/// made here and not when the picture is loaded, and where one pixel of the view covers several of the picture a
/// smaller, averaged copy is read, so far shadows do not flicker.
#define CM_WORLD_SHADOWS_HLSL CM_LIVE_SHADOWS_HLSL R"(
cbuffer WorldShadows : register(b5) {
    float4 uShadowU;       // (P, 1) . U, V: the place in the picture, 0..1 from the top left
    float4 uShadowV;
    float4 uShadowW;       // (P, 1) . W: the depth, 0..1 from the sun
    float4 uShadowSize;    // the picture's width and height; z: shadowInfluence; w: 1 with a shadow map
    float4 uShadowEye;     // xyz: the camera; w: picture pixels one view pixel covers, per unit of distance
    float4 uShadowSmall;   // x: 1 with the averaged copy; y: picture pixels to one of its own
};
Texture2D<float>  tShadowDepth : register(t16);
Texture2D<float2> tShadowSmall : register(t17);   // depth, depth squared
SamplerState sShadow : register(s8);

float shadowLit(float2 m, float var, float d) {
    var = min(max(var, 0.0) + 5e-6, 1.0);
    float p = var / (var + (m.x - d) * (m.x - d));
    return max(saturate((p - 0.4) * 1.666667), d < m.x ? 1.0 : 0.0);
}
bool worldShadows() { return uShadowSize.w != 0 || uLiveSun.w != 0; }
float worldLit(float3 P) {
    float2 live = liveSun(P);
    float s = 1.0;
    [branch] if (uShadowSize.w != 0 && live.y > 0) {
        float4 p = float4(P, 1.0);
        float2 uv = float2(dot(p, uShadowU), dot(p, uShadowV));
        float d = dot(p, uShadowW);
        [branch] if (all(uv >= 0) && all(uv <= 1)) {
            float covers = distance(P, uShadowEye.xyz) * uShadowEye.w;
            float coarse = uShadowSmall.x * saturate(covers - 1.0);
            s = 0;
            [branch] if (coarse < 1) {
                // 3 x 3 pixels, 1 2 1 each way, linear between their centres: 4 x 4 pixels in four gathers.
                float2 t = uv * uShadowSize.xy - 0.5, b = floor(t), f = t - b;
                float4 wx = float4(1 - f.x, 2 - f.x, 1 + f.x, f.x) * 0.25;
                float4 wy = float4(1 - f.y, 2 - f.y, 1 + f.y, f.y) * 0.25;
                float4 g[4], w[4];
                [unroll] for (int k = 0; k < 4; ++k) {
                    int2 q = int2(k & 1, k >> 1) * 2;
                    g[k] = tShadowDepth.GatherRed(sShadow, (b + q) / uShadowSize.xy);
                    w[k] = float4(wx[q.x] * wy[q.y + 1], wx[q.x + 1] * wy[q.y + 1], wx[q.x + 1] * wy[q.y], wx[q.x] * wy[q.y]);
                }
                float m = dot(g[0], w[0]) + dot(g[1], w[1]) + dot(g[2], w[2]) + dot(g[3], w[3]), var = 0;
                [unroll] for (int j = 0; j < 4; ++j) var += dot((g[j] - m) * (g[j] - m), w[j]);
                s = shadowLit(m, var, d);
            }
            [branch] if (coarse > 0) {
                float2 m2 = tShadowSmall.SampleLevel(sShadow, uv, log2(max(covers / uShadowSmall.y, 1.0)));
                s = lerp(s, shadowLit(m2.x, m2.y - m2.x * m2.x, d), coarse);
            }
        }
    }
    return live.x + live.y * s;
}
float sunLeft(float s) {
    float inf = uShadowSize.w != 0 ? uShadowSize.z : uLiveMore.y;
    return worldShadows() ? (inf >= 0 ? (1 - inf) * s : 1 - (1 - s) * (1 + inf)) : 1.0;
}
float worldSun(float3 P) { return sunLeft(worldLit(P)); }
)"
