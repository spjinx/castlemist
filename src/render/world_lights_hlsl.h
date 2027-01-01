/// @file
/// @brief The map's lights in the world shaders: a string of HLSL that goes in front of a shader's source.
///
/// @warning Not a public header -- internal to `src/render/`.

#pragma once

#include "world_shadow_looks_hlsl.h"

/// worldLights(SV_Position, unit normal): the light the surface at that pixel gets, in the units of the sun's and the
/// sky's; below 0 where a light takes light away. The place is worked out from the pixel and SV_Position.w (the view
/// depth), so no shader needs to pass it on. lampsAt also gives the shine of the spots, for a gloss of 0 or more.
/// Falloff, cone, picture, shine and shadow are the game's own (docs/research/gw2-map-lighting.md). The array sizes are
/// kMaxWorldLights (world_lights.h); the numbers of the shadow are those of world_lamp_shadows.h.
#define CM_WORLD_LIGHTS_HLSL CM_SHADOW_LOOKS_HLSL R"(
cbuffer WorldLights : register(b4) {
    float4 uLightEye;       // xyz: the camera; w: how many lights
    float4 uLightRay;       // the way through the picture's top left corner, one unit deep,
    float4 uLightRayX;      // and what one pixel to the right
    float4 uLightRayY;      // and one down adds to it
    float4 uLightPos[90];   // w: where the light ends
    float4 uLightCol[90];   // w: 1 / (end - start of the falloff)
    float4 uLightDir[90];   // a spot's way; w: its picture, -1 for none
    float4 uLightCone[90];  // saturate(saturate(dot(from the light, way)) * x + y); z: 1 / tan(half angle); w: 1 for a spot, 2 and more: with shadow w - 2
    float4 uLightShade;     // how much of each shadow there is
};
Texture2DArray tLightPictures : register(t19);
SamplerState sLightPicture : register(s10);
Texture2DArray<float> tLampShades : register(t20);
SamplerComparisonState sLampShade : register(s11);
// Where the light that goes along from (unit) passes the light's picture, 0 to 1.
float2 lightSpread(int k, float3 from) {
    float3 f = uLightDir[k].xyz;
    float3 r = normalize(cross(abs(f.y) < 0.95 ? float3(0, 1, 0) : float3(0, 0, -1), f)), u = cross(f, r);
    float2 at = float2(dot(from, r), -dot(from, u)) * (uLightCone[k].z / max(dot(from, f), 1e-4));
    return at * 0.5 + 0.5;
}
// What the shadow of spot k leaves of its light, d away from it.
float lampShade(int k, float3 from, float d, float2 uv) {
    int i = (int)uLightCone[k].w - 2;
    float end = uLightPos[k].w, start = max(min(max(10, end / 1024), end - 0.1), 0.01);
    float deep = end / (end - start) * (1 - 1.003 * start / max(dot(from, uLightDir[k].xyz) * d, 1e-3)), lit = 0;
    float2 turn = shadowTurn(uv);
    [loop] for (int j = 0; j < 18; ++j) {
        float3 o = shadowLook(j, turn);
        lit += o.z * tLampShades.SampleCmpLevelZero(sLampShade, float3(uv + o.xy / 512, i), deep);
    }
    return 1 + uLightShade[i] * (lit - 1);
}
float3 lampsAt(float3 P, float3 N, float gloss, out float shine) {
    float3 sum = 0;
    shine = 0;
    int n = (int)uLightEye.w;
    [loop] for (int k = 0; k < n; ++k) {
        float3 L = uLightPos[k].xyz - P;
        float d2 = dot(L, L), end = uLightPos[k].w;
        [branch] if (d2 < end * end) {
            float d = max(sqrt(d2), 1e-3);
            L /= d;
            float4 cone = uLightCone[k];
            float s = saturate((end - d) * uLightCol[k].w) * saturate(dot(N, L)) *
                      saturate(saturate(dot(-L, uLightDir[k].xyz)) * cone.x + cone.y);
            [branch] if (s > 0) {
                float4 c = float4(uLightCol[k].rgb, 1);
                [branch] if (uLightDir[k].w >= 0 || cone.w > 1) {
                    float2 uv = lightSpread(k, -L);
                    if (uLightDir[k].w >= 0) c *= tLightPictures.SampleLevel(sLightPicture, float3(uv, uLightDir[k].w), 0);
                    [branch] if (cone.w > 1) c *= lampShade(k, -L, d, uv);
                }
                sum += c.rgb * s;
                if (gloss >= 0)
                    shine += min(cone.w, 1) * s * c.a * 0.5 * pow(max(dot(N, normalize(L + normalize(uLightEye.xyz - P))), 1e-4), gloss * 128);
            }
        }
    }
    return sum;
}
float3 lightPlace(float4 sv) {
    return uLightEye.xyz + (uLightRay.xyz + sv.x * uLightRayX.xyz + sv.y * uLightRayY.xyz) * sv.w;
}
float3 worldLights(float4 sv, float3 N) {
    float none;
    return lampsAt(lightPlace(sv), N, -1, none);
}
)"
