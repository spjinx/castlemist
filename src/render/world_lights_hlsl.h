/// @file
/// @brief The map's lights in the world shaders: a string of HLSL that goes in front of a shader's source.
///
/// @warning Not a public header -- internal to `src/render/`.

#pragma once

/// worldLights(SV_Position, unit normal): the light the surface at that pixel gets, in the units of the sun's and the
/// sky's. The place is worked out from the pixel and SV_Position.w (the view depth), so no shader needs to pass it on.
/// The falloff and the cone are the game's own (docs/research/gw2-map-lighting.md). The array sizes are
/// kMaxWorldLights (world_lights.h).
#define CM_WORLD_LIGHTS_HLSL R"(
cbuffer WorldLights : register(b4) {
    float4 uLightEye;       // xyz: the camera; w: how many lights
    float4 uLightRay;       // the way through the picture's top left corner, one unit deep,
    float4 uLightRayX;      // and what one pixel to the right
    float4 uLightRayY;      // and one down adds to it
    float4 uLightPos[48];   // w: where the light ends
    float4 uLightCol[48];   // w: 1 / (end - start of the falloff)
    float4 uLightCone[48];  // saturate(dot(from the light, xyz) + w); 0, 0, 0, 1 shines all around
};
float3 worldLights(float4 sv, float3 N) {
    float3 sum = 0;
    float3 P = uLightEye.xyz + (uLightRay.xyz + sv.x * uLightRayX.xyz + sv.y * uLightRayY.xyz) * sv.w;
    int n = (int)uLightEye.w;
    [loop] for (int k = 0; k < n; ++k) {
        float3 L = uLightPos[k].xyz - P;
        float d2 = dot(L, L), end = uLightPos[k].w;
        [branch] if (d2 < end * end) {
            float d = max(sqrt(d2), 1e-3);
            L /= d;
            sum += uLightCol[k].rgb * (saturate((end - d) * uLightCol[k].w) * saturate(dot(N, L)) *
                                       saturate(dot(-L, uLightCone[k].xyz) + uLightCone[k].w));
        }
    }
    return sum;
}
)"
