/// @file
/// @brief The sun's live shadows in the world shaders: a string of HLSL that CM_WORLD_SHADOWS_HLSL begins with.
///
/// @warning Not a public header -- internal to `src/render/`.

#pragma once

#include "world_shadow_looks_hlsl.h"

/// liveSun(map-space point): x, what the live pictures leave of the sun, and y, how much the baked picture still counts
/// for: sun = x + y * baked. (0, 1) without live shadows: an unbound buffer reads as zeros. The rule and its numbers are
/// the client's (docs/research/gw2-engine-last-picture.md, section 3); live_share (world_live_shadows.h) is the same on
/// the CPU.
#define CM_LIVE_SHADOWS_HLSL CM_SHADOW_LOOKS_HLSL R"(
cbuffer LiveShadows : register(b7) {
    float4 uLiveSun;       // xyz: toward the sun; w: 1 with live shadows
    float4 uLiveBall[2];   // what each picture covers: the middle of a ball and its radius
    float4 uLiveU[2];      // (P, 1) . U, V: the place in the picture; W: the depth from the sun
    float4 uLiveV[2];
    float4 uLiveW[2];
    float4 uLiveEye;       // the camera
    float4 uLiveMore;      // x: one point of a picture; y: shadowInfluence; zw: the slack of each picture
};
Texture2DArray<float> tLive : register(t18);
SamplerComparisonState sLive : register(s9);
float livePicture(float3 P, int i, float slack) {
    float4 p = float4(P, 1.0);
    float2 uv = float2(dot(p, uLiveU[i]), dot(p, uLiveV[i]));
    float2 turn = shadowTurn(float2((uv.x + i) * 0.5, uv.y));
    float d = saturate(dot(p, uLiveW[i])) - slack, lit = 0;
    [loop] for (int k = 0; k < 18; ++k) {
        float3 o = shadowLook(k, turn);
        lit += o.z * tLive.SampleCmpLevelZero(sLive, float3(uv + o.xy * uLiveMore.x, i), d);
    }
    return lit;
}
float2 liveSun(float3 P) {
    float2 left = float2(0, 1);
    [branch] if (uLiveSun.w != 0) {
        // The first picture whose ball, drawn out along the sun, has the place in it.
        float3 from = P - uLiveBall[0].xyz;
        float away = length(from - uLiveSun.xyz * dot(from, uLiveSun.xyz));
        int i = 0;
        if (away > uLiveBall[0].w) {
            from = P - uLiveBall[1].xyz;
            away = length(from - uLiveSun.xyz * dot(from, uLiveSun.xyz));
            i = away > uLiveBall[1].w ? 2 : 1;
        }
        [branch] if (i < 2) {
            float w = 1, half_ = uLiveBall[i].w * 0.5;
            if (dot(uLiveEye.xyz - uLiveBall[i].xyz, from) < 0) {   // past the middle, seen from the camera
                float t = saturate((away - half_) / half_);
                w = 1 - t * t * (3 - 2 * t);
            }
            left = float2(livePicture(P, i, i ? uLiveMore.w : uLiveMore.z), 0);
            [branch] if (w < 1) {
                if (i == 0) left.x = lerp(livePicture(P, 1, uLiveMore.w), left.x, w);   // the client takes the slack of the first
                else left = float2(left.x * w, 1 - w);
            }
        }
    }
    return left;
}
)"
