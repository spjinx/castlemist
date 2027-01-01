/// @file
/// @brief HLSL for WorldView (adapted from the main window's old mesh-only map view shader).
///
/// @warning Not a public header -- internal to `src/render/`.

#pragma once

#include <cstring>
#include <string>
#include <string_view>

#include "world_lights_hlsl.h"
#include "world_shadows_hlsl.h"

namespace castlemist::render::world_shaders {

/// @brief Terrain, untextured (the AO look): map-space TerrainVtx (no instance
///        stream; its (s, t) is not read), one albedo per draw.
///
/// The shading is the fly view's: hemisphere ambient (sky-facing is -Z, GW2's
/// up), one sun, baked AO, distance fog, gamma-encoded into a UNORM target.
inline constexpr const char* kTerrain = R"(
cbuffer WorldCB : register(b0) {
    row_major float4x4 uViewProj;
    float3 uSunDir;     float uExposure;
    float3 uSunCol;     float uAoStrength;
    float3 uSkyCol;     float uFogStart;
    float3 uGroundCol;  float uFogEnd;
    float3 uFogCol;     float _pad0;
    float3 uCamPos;     float _pad1;
    float3 uAlbedo;     float _pad2;
};

struct VSIn {
    float3 pos : POSITION;   // map space
    float4 nao : NORMAL;     // xyz = normal*0.5+0.5, w = baked AO (R8G8B8A8_UNORM)
};
struct VSOut {
    float4 pos : SV_POSITION;
    float3 nrm : NORMAL;
    float2 aod : TEXCOORD0;  // x = AO, y = distance to camera
};

VSOut VSMain(VSIn i) {
    VSOut o;
    o.pos = mul(float4(i.pos, 1.0), uViewProj);
    o.nrm = i.nao.xyz * 2.0 - 1.0;
    o.aod = float2(i.nao.w, distance(i.pos, uCamPos));
    return o;
}

float4 PSMain(VSOut i) : SV_Target {
    float3 N = normalize(i.nrm);
    float ao = lerp(1.0, i.aod.x, uAoStrength);
    // Up is -Z, so a sky-facing normal has N.z = -1.
    float3 hemi = lerp(uGroundCol, uSkyCol, saturate(-N.z * 0.5 + 0.5));
    float  ndl  = saturate(dot(N, uSunDir));
    float3 col  = uAlbedo * (hemi + uSunCol * ndl) * ao * uExposure;
    float f = saturate((i.aod.y - uFogStart) / max(1.0, uFogEnd - uFogStart));
    col = lerp(col, uFogCol, f);
    return float4(pow(saturate(col), 1.0 / 2.2), 1.0);
}
)";

/// @brief Terrain, textured: the lo-res terrain PS's blend (note §1.2, as
///        castlemist::world::terrain_blend transcribes it, line for line) with
///        the note's lighting in forward form (§1.4).
///
/// Reads world_view.cpp's 20-byte TerrainVtx: kTerrain's position and
/// normal+AO, plus the chunk coordinate (s, t) as UNORM16 (s from the west,
/// t from the north). Slots: t0-t3 color, colorb, colorc, colord (sRGB view
/// when srgbColourTextures); t4 blend page, t5 modx page; t6-t9 the normal
/// maps (a missing one is bound flat). s0 wraps (ground), s1 clamps (pages).
inline constexpr const char* kTerrainMat = CM_WORLD_LIGHTS_HLSL CM_WORLD_SHADOWS_HLSL R"(
cbuffer WorldCB : register(b0) {
    row_major float4x4 uViewProj;
    float3 uSunDir;     float uExposure;
    float3 uSunCol;     float uAoStrength;
    float3 uSkyCol;     float uFogStart;
    float3 uGroundCol;  float uFogEnd;
    float3 uFogCol;     float _pad0;
    float3 uCamPos;     float _pad1;
    float3 uAlbedo;     float _pad2;
    float3 uMatSunCol;  float _pad3;   // calibrated light (detail/light_calib.h)
    float3 uMatSkyCol;  float _pad4;
};
cbuffer ChunkCB : register(b1) {
    float2 uPickerOffset; float uPickerScale; float uGroundRepeats;
    float4 uPresent;      // 1 where colour slot k binds a texture (terrain_blend's present[k])
    float uNormalMaps;    // terrainNormalMaps
    float uSpecPower;     // terrainSpecPower
    float uAlbedoOnly;    // capture_chunk_albedo: the linear albedo, no light, fog or gamma
    float uGroundRepeats0; // repeats of colour slot 0 and its normal (the third UV set on a few shaders)
    float2 uGroundMove0; float2 _pad5;   // how far slot 0 has flowed (ground_scroll)
};

Texture2D tColor0 : register(t0);
Texture2D tColor1 : register(t1);
Texture2D tColor2 : register(t2);
Texture2D tColor3 : register(t3);
Texture2D tBlend  : register(t4);
Texture2D tModx   : register(t5);
Texture2D tNormal0 : register(t6);
Texture2D tNormal1 : register(t7);
Texture2D tNormal2 : register(t8);
Texture2D tNormal3 : register(t9);
SamplerState sWrap  : register(s0);
SamplerState sClamp : register(s1);

struct VSIn {
    float3 pos : POSITION;   // map space
    float4 nao : NORMAL;     // xyz = normal*0.5+0.5, w = baked AO
    float2 st  : TEXCOORD0;  // chunk coordinate: s from the west, t from the north
};
struct VSOut {
    float4 pos  : SV_POSITION;
    float3 nrm  : NORMAL;
    float3 wp   : TEXCOORD0;
    float2 page : TEXCOORD1;  // page_uv
    float2 grnd : TEXCOORD2;  // ground_uv of slots 1-3
    float  ao   : TEXCOORD3;
    float2 grnd0 : TEXCOORD4; // ground_uv of slot 0
};

VSOut VSMain(VSIn i) {
    VSOut o;
    o.pos  = mul(float4(i.pos, 1.0), uViewProj);
    o.nrm  = i.nao.xyz * 2.0 - 1.0;
    o.wp   = i.pos;
    o.page = uPickerOffset + uPickerScale * i.st;
    // ground_uv: the pattern is centred on the chunk; only frac(repeats / 2) shows with wrap.
    o.grnd = i.st * uGroundRepeats - frac(uGroundRepeats * 0.5);
    o.grnd0 = i.st * uGroundRepeats0 - frac(uGroundRepeats0 * 0.5) + uGroundMove0;
    o.ao   = i.nao.w;
    return o;
}

float4 PSMain(VSOut i) : SV_Target {
    float4 pk = tBlend.Sample(sClamp, i.page);
    float4 mx = tModx.Sample(sClamp, i.page);
    float4 g[4];
    g[0] = tColor0.Sample(sWrap, i.grnd0);
    g[1] = tColor1.Sample(sWrap, i.grnd);
    g[2] = tColor2.Sample(sWrap, i.grnd);
    g[3] = tColor3.Sample(sWrap, i.grnd);

    // terrain_blend: picker R weights ground[3], G ground[2], B ground[1], A ground[0].
    float4 w = float4(pk.a, pk.b, pk.g, pk.r);
    bool any = false;
    [unroll] for (int k = 0; k < 4; ++k) {
        if (uPresent[k] == 0) w[k] = 0;
        if (w[k] != 0) any = true;
    }
    if (!any) {
        int s = 0;
        if (uPresent[0] == 0) {
            if (uPresent[1] != 0) s = 1;
            else if (uPresent[2] != 0) s = 2;
            else if (uPresent[3] != 0) s = 3;
        }
        w = float4(s == 0, s == 1, s == 2, s == 3) * (1.0 / 255.0);
    }
    float4 kw;
    float d = 0;
    [unroll] for (int k1 = 0; k1 < 4; ++k1) {
        kw[k1] = w[k1] * (g[k1].a + 0.01);
        d += kw[k1];
    }
    kw /= d;
    float3 a = kw[0] * g[0].rgb + kw[1] * g[1].rgb + kw[2] * g[2].rgb + kw[3] * g[3].rgb;
    float lum = 0.30 * a.r + 0.59 * a.g + 0.11 * a.b;
    float3 alb = 2.0 * mx.r * (lum + (a - lum) * (2.0 * mx.g));
    if (uAlbedoOnly != 0) return float4(alb, 1.0);

    // nrm = the same weights over the normal maps (RGBA; a = specular mask).
    float4 nm = kw[0] * tNormal0.Sample(sWrap, i.grnd0) + kw[1] * tNormal1.Sample(sWrap, i.grnd) +
                kw[2] * tNormal2.Sample(sWrap, i.grnd) + kw[3] * tNormal3.Sample(sWrap, i.grnd);
    float3 Ng = normalize(i.nrm);
    float3 N = Ng;
    if (uNormalMaps != 0) {
        // Tangent +X (east), bitangent -Y (increasing t, south), Gram-Schmidt on Ng.
        float3 T = normalize(float3(1, 0, 0) - Ng * Ng.x);
        float3 B = float3(0, -1, 0) - Ng * dot(Ng, float3(0, -1, 0));
        B = normalize(B - T * dot(T, B));
        float3 tn = normalize(nm.xyz * 2.0 - 1.0);
        N = normalize(T * tn.x + B * tn.y + Ng * tn.z);
    }
    float3 V = normalize(uCamPos - i.wp);
    float3 H = normalize(uSunDir + V);
    float ao = lerp(1.0, i.ao, uAoStrength);
    // L.rgb: the calibrated hemisphere + sun (up is -Z; ruling P6); L.a: the sun specular.
    float3 hemi = lerp(uGroundCol, uMatSkyCol, saturate(-N.z * 0.5 + 0.5));
    float3 sunCol = uMatSunCol * worldSun(i.wp);
    float3 Lrgb = max((hemi + sunCol * saturate(dot(N, uSunDir))) * ao + worldLights(i.pos, N), 0.0) * uExposure;
    float  La   = pow(saturate(dot(N, H)), uSpecPower);
    float  fres = pow(1.0 - saturate(dot(N, V)), 8.0);
    // shSunColor.w taken as 1 (UNPROVEN).
    float3 col = alb * Lrgb + nm.a * 0.854902 * sunCol * La + saturate(2.0 * mx.b - 1.0) * 0.239216 * sunCol * fres;
    float f = saturate((distance(i.wp, uCamPos) - uFogStart) / max(1.0, uFogEnd - uFogStart));
    col = lerp(col, uFogCol, f);
    return float4(pow(saturate(col), 1.0 / 2.2), 1.0);
}
)";

/// @brief Props, collision and water: model-space MapVtx (slot 0) plus a
///        per-instance stream (slot 1) of three world columns and a tint.
///
/// The constant buffer is kTerrain's (uAlbedo unused: the tint comes per
/// instance); tint.a is the output alpha, 1 for opaque layers.
inline constexpr const char* kInstanced = R"(
cbuffer WorldCB : register(b0) {
    row_major float4x4 uViewProj;
    float3 uSunDir;     float uExposure;
    float3 uSunCol;     float uAoStrength;
    float3 uSkyCol;     float uFogStart;
    float3 uGroundCol;  float uFogEnd;
    float3 uFogCol;     float _pad0;
    float3 uCamPos;     float _pad1;
    float3 uAlbedo;     float _pad2;
};

struct VSIn {
    float3 pos : POSITION;   // model space
    float4 nao : NORMAL;     // xyz = normal*0.5+0.5, w = baked AO
    float4 r0  : TEXCOORD0;  // world columns: map = (dot(p,r0), dot(p,r1), dot(p,r2))
    float4 r1  : TEXCOORD1;
    float4 r2  : TEXCOORD2;
    float4 tint: TEXCOORD3;  // rgb albedo, a = alpha
};
struct VSOut {
    float4 pos : SV_POSITION;
    float3 nrm : NORMAL;
    float2 aod : TEXCOORD0;  // x = AO, y = distance to camera
    float4 tint: TEXCOORD1;
};

VSOut VSMain(VSIn i) {
    float4 p = float4(i.pos, 1.0);
    float3 wp = float3(dot(p, i.r0), dot(p, i.r1), dot(p, i.r2));
    float3 n  = i.nao.xyz * 2.0 - 1.0;
    // As the fly view: the world columns rotate the normal too (exact for
    // uniform scale; the normalize absorbs the scale).
    float3 wn = float3(dot(n, i.r0.xyz), dot(n, i.r1.xyz), dot(n, i.r2.xyz));
    VSOut o;
    o.pos  = mul(float4(wp, 1.0), uViewProj);
    o.nrm  = wn;
    o.aod  = float2(i.nao.w, distance(wp, uCamPos));
    o.tint = i.tint;
    return o;
}

float4 PSMain(VSOut i) : SV_Target {
    float3 N = normalize(i.nrm);
    float ao = lerp(1.0, i.aod.x, uAoStrength);
    float3 hemi = lerp(uGroundCol, uSkyCol, saturate(-N.z * 0.5 + 0.5));   // up is -Z
    float  ndl  = saturate(dot(N, uSunDir));
    float3 col  = i.tint.rgb * (hemi + uSunCol * ndl) * ao * uExposure;
    float f = saturate((i.aod.y - uFogStart) / max(1.0, uFogEnd - uFogStart));
    col = lerp(col, uFogCol, f);
    return float4(pow(saturate(col), 1.0 / 2.2), i.tint.a);
}
)";

/// @brief Props, textured (spec PropMaterialPass): kInstanced's streams with
///        MatVtx's two UV sets, one diffuse per draw.
///
/// Shading: the diffuse rgb (sRGB view when srgbColourTextures) x AO x
/// (hemi + sun) with the calibrated light uMatSunCol / uMatSkyCol (ruling P6,
/// detail/light_calib.h; the ground term and exposure as kInstanced), then
/// fog. ModelMaterialCPU::tint is not applied (model_preview's guess). Slot t0
/// is the diffuse, s0 wraps. MatCB (b1) per draw: uUvSet picks uv0 or uv1,
/// uUvTurn and uUvOffset move it (tex_transform_rows), uAlphaMode is the WorldAlpha:
///  0 opaque; 1 clip (discard below alpha 0.25); 2 blend (out alpha = diffuse
///  alpha); 3, 4 additive (rgb faded by fog toward black); 5 premultiplied
///  (fog toward fogCol x alpha); 6, 7 multiply / 2x (castlemist's choice: the
///  layer's own colour, unlit, gamma-encoded like the target, fogged toward the
///  neutral 1 or 0.5). uTextured is always 1: untextured sub-ranges draw with
///  kInstanced, so the AO look stays byte-identical to Geometry.
inline constexpr const char* kPropMat = CM_WORLD_LIGHTS_HLSL CM_WORLD_SHADOWS_HLSL R"(
cbuffer WorldCB : register(b0) {
    row_major float4x4 uViewProj;
    float3 uSunDir;     float uExposure;
    float3 uSunCol;     float uAoStrength;
    float3 uSkyCol;     float uFogStart;
    float3 uGroundCol;  float uFogEnd;
    float3 uFogCol;     float _pad0;
    float3 uCamPos;     float _pad1;
    float3 uAlbedo;     float _pad2;
    float3 uMatSunCol;  float _pad3;   // calibrated light (detail/light_calib.h)
    float3 uMatSkyCol;  float _pad4;
};
cbuffer MatCB : register(b1) {
    float2 uUvOffset; float uUvSet; float uAlphaMode;
    float uTextured;  float3 uTint;   // uTextured: always 1, see above (2 on a plant that takes its colour); uTint: the placement's colour, linear
    float4 uUvTurn;
};
float2 MoveUv(float2 uv) { return float2(dot(uUvTurn.xy, uv), dot(uUvTurn.zw, uv)) + uUvOffset; }

Texture2D tDiffuse : register(t0);
SamplerState sWrap : register(s0);

struct VSIn {
    float3 pos : POSITION;   // model space
    float4 nao : NORMAL;     // xyz = normal*0.5+0.5, w = baked AO
    float2 uv0 : TEXCOORD4;
    float2 uv1 : TEXCOORD5;
    float4 r0  : TEXCOORD0;  // world columns
    float4 r1  : TEXCOORD1;
    float4 r2  : TEXCOORD2;
    float4 tint: TEXCOORD3;
};
struct VSOut {
    float4 pos : SV_POSITION;
    float3 nrm : NORMAL;
    float2 aod : TEXCOORD0;  // x = AO, y = distance to camera
    float4 tint: TEXCOORD1;
    float2 uv  : TEXCOORD2;
    float3 wp  : WORLDPOS;
};

VSOut VSMain(VSIn i) {
    float4 p = float4(i.pos, 1.0);
    float3 wp = float3(dot(p, i.r0), dot(p, i.r1), dot(p, i.r2));
    float3 n  = i.nao.xyz * 2.0 - 1.0;
    float3 wn = float3(dot(n, i.r0.xyz), dot(n, i.r1.xyz), dot(n, i.r2.xyz));
    VSOut o;
    o.pos  = mul(float4(wp, 1.0), uViewProj);
    o.nrm  = wn;
    o.aod  = float2(i.nao.w, distance(wp, uCamPos));
    o.wp   = wp;
    o.tint = i.tint;
    o.uv   = MoveUv(uUvSet != 0 ? i.uv1 : i.uv0);
    return o;
}

float4 PSMain(VSOut i) : SV_Target {
    float4 d = tDiffuse.Sample(sWrap, i.uv);
    if (uAlphaMode == 1 && d.a < 0.25) discard;
    float f = saturate((i.aod.y - uFogStart) / max(1.0, uFogEnd - uFogStart));
    if (uAlphaMode == 9) {
        // A normal map as light and shade: the light along its bumps less the light on the flat, half =
        // no change (AMAT 157432's pixel shader). u and v run along the surface as the texture does.
        float2 xy = d.rg * 2.0 - 1.0, ux = ddx(i.uv), uy = ddy(i.uv);
        float3 px = ddx(i.wp), py = ddy(i.wp), n = normalize(i.nrm);
        float turn = ux.x * uy.y - ux.y * uy.x < 0 ? -1.0 : 1.0;
        float3 T = (px * uy.y - py * ux.y) * turn, B = (py * ux.x - px * uy.x) * turn;
        T -= n * dot(n, T);
        B -= n * dot(n, B);
        float3 sun = float3(dot(T, uSunDir) * rsqrt(max(dot(T, T), 1e-20)), dot(B, uSunDir) * rsqrt(max(dot(B, B), 1e-20)), dot(n, uSunDir));
        float lit = dot(float3(xy, sqrt(max(0.0, 1.0 - dot(xy, xy)))), sun) - sun.z + 0.5;
        return float4(lerp(saturate(lit), 0.5, f).xxx, 1.0);
    }
    d.rgb *= uTint;
    if (uAlphaMode >= 6) {   // multiply (DstColor / Zero) or 2x (DstColor / SrcColor)
        float n = (uAlphaMode == 7) ? 0.5 : 1.0;
        return float4(lerp(pow(saturate(d.rgb), 1.0 / 2.2), n.xxx, f), 1.0);
    }
    float3 N = normalize(i.nrm);
    float ao = lerp(1.0, i.aod.x, uAoStrength);
    float3 hemi = lerp(uGroundCol, uMatSkyCol, saturate(-N.z * 0.5 + 0.5));   // up is -Z
    float  ndl  = saturate(dot(N, uSunDir));
    float3 col  = d.rgb * max((hemi + uMatSunCol * worldSun(i.wp) * ndl) * ao + worldLights(i.pos, N), 0.0) * uExposure;
    if (uAlphaMode == 3 || uAlphaMode == 4) col *= 1.0 - f;
    else if (uAlphaMode == 5) col = lerp(col, uFogCol * d.a, f);
    else col = lerp(col, uFogCol, f);
    float a = (uAlphaMode >= 2) ? d.a : 1.0;
    return float4(pow(saturate(col), 1.0 / 2.2), a);
}
)";

/// @brief Skinned props (spec SkinnedPropPass): kPropMat's streams plus the
///        SkinVtx stream (slot 2: bone indices UINT16x4, weights UNORM8x4),
///        posed by one palette per (model, clip).
///
/// This is the vertex half only; prop_skinned_source() appends kPropMat's
/// PSMain and kInstanced's PSMain (renamed PSAo) verbatim, so a skinned prop
/// shades exactly as a static one in both the textured and the AO look.
///
/// Palette: `StructuredBuffer<float4x4>` at VS t1 (t0 is the PS diffuse),
/// 16 floats per bone from granny::skinMatrix: row-major, row-vector
/// (p' = p P, translation in the last row). A structured buffer's float4x4
/// loads column-major, so the matrix read is P transposed and mul(M, p)
/// is p P. SkinCB (b2) gives the bucket's base and bone count, and for props
/// that turn to the camera the step from one instance's palette to the next. Weights: an
/// index >= the bone count drops its weight; a sum below 1e-3 is identity
/// (an unskinned mesh); otherwise they are renormalised (Task 7 rounds each
/// one to 1/255, so they sum to 254..256/255).
inline constexpr const char* kPropSkinned = CM_WORLD_LIGHTS_HLSL CM_WORLD_SHADOWS_HLSL R"(
cbuffer WorldCB : register(b0) {
    row_major float4x4 uViewProj;
    float3 uSunDir;     float uExposure;
    float3 uSunCol;     float uAoStrength;
    float3 uSkyCol;     float uFogStart;
    float3 uGroundCol;  float uFogEnd;
    float3 uFogCol;     float _pad0;
    float3 uCamPos;     float _pad1;
    float3 uAlbedo;     float _pad2;
    float3 uMatSunCol;  float _pad3;   // calibrated light (detail/light_calib.h)
    float3 uMatSkyCol;  float _pad4;
};
cbuffer MatCB : register(b1) {
    float2 uUvOffset; float uUvSet; float uAlphaMode;
    float uTextured;  float3 uTint;
    float4 uUvTurn;
};
float2 MoveUv(float2 uv) { return float2(dot(uUvTurn.xy, uv), dot(uUvTurn.zw, uv)) + uUvOffset; }
cbuffer SkinCB : register(b2) {
    uint uPaletteBase; uint uBoneCount; uint uInstanceStep; uint _spad;
};

StructuredBuffer<float4x4> uPalette : register(t1);
Texture2D tDiffuse : register(t0);
SamplerState sWrap : register(s0);

struct VSIn {
    float3 pos : POSITION;   // model space, bind pose
    float4 nao : NORMAL;     // xyz = normal*0.5+0.5, w = baked AO
    float2 uv0 : TEXCOORD4;
    float2 uv1 : TEXCOORD5;
    float4 r0  : TEXCOORD0;  // world columns
    float4 r1  : TEXCOORD1;
    float4 r2  : TEXCOORD2;
    float4 tint: TEXCOORD3;
    uint4  bone: BLENDINDICES;
    float4 wt  : BLENDWEIGHT;
    uint   inst: SV_InstanceID;
};
struct VSOut {
    float4 pos : SV_POSITION;
    float3 nrm : NORMAL;
    float2 aod : TEXCOORD0;  // x = AO, y = distance to camera
    float4 tint: TEXCOORD1;
    float2 uv  : TEXCOORD2;
    float3 wp  : WORLDPOS;
};

VSOut VSMain(VSIn i) {
    float4 w = i.wt;
    uint first = uPaletteBase + i.inst * uInstanceStep;
    [unroll] for (int k = 0; k < 4; ++k)
        if (i.bone[k] >= uBoneCount) w[k] = 0;
    float s = w.x + w.y + w.z + w.w;
    float3 sp = i.pos;
    float3 n  = i.nao.xyz * 2.0 - 1.0;
    if (s >= 1e-3) {
        w /= s;
        float3 ap = 0, an = 0;
        [unroll] for (int k2 = 0; k2 < 4; ++k2) {
            if (w[k2] == 0) continue;
            float4x4 M = uPalette[first + i.bone[k2]];   // P transposed: mul(M, v) = v P
            ap += w[k2] * mul(M, float4(sp, 1.0)).xyz;
            an += w[k2] * mul((float3x3)M, n);
        }
        sp = ap;
        n  = an;
    }
    float4 p = float4(sp, 1.0);
    float3 wp = float3(dot(p, i.r0), dot(p, i.r1), dot(p, i.r2));
    float3 wn = float3(dot(n, i.r0.xyz), dot(n, i.r1.xyz), dot(n, i.r2.xyz));
    VSOut o;
    o.pos  = mul(float4(wp, 1.0), uViewProj);
    o.nrm  = wn;
    o.aod  = float2(i.nao.w, distance(wp, uCamPos));
    o.wp   = wp;
    o.tint = i.tint;
    o.uv   = MoveUv(uUvSet != 0 ? i.uv1 : i.uv0);
    return o;
}
)";

/// @brief The water plane from its env preset (spec WaterPass, note §6): a
///        reconstruction from the stored fields, not the game's shader (which
///        needs scene depth, a scene-colour copy and a reflection target).
///
/// VS: the water quad's MapVtx positions are map space already (one identity
/// instance), so only POSITION is read. PS:
///  - depth: tHeight (t1, R32F map-wide terrain z, clamp sampler s1) at the
///    pixel's xy; outside the grid the terrain is the plane (depth 0).
///    mixD = saturate((terrainZ - planeZ) / depthAttenuation) (water_depth_mix).
///  - base = lerp(shallow, deep, mixD); the colours are water_colour()'s bytes
///    / 255, decoded sRGB -> linear when uSrgb (srgbColourTextures, as the
///    colour textures).
///  - bump: two samples of tBump (t0, UNORM, wrap s0) at uv_k = M_k xy + off_k,
///    M_k and off_k from water_bump_uv on the CPU (off_k frac'd), xy*2-1;
///    N = normalize(float3((n0.xy + n1.xy) * uBumpAmount, -1)) (up is -Z), uBumpAmount =
///    water_bump_strength(bumpAmount, waterBumpStrengthScale) (ruling P10); no
///    bump texture: N = (0, 0, -1).
///  - fresnel = pow(1 - saturate(N.V), surfaceFresnel).
///  - rgb = base (hemi + sun) + sunCol pow(saturate(N.H), waterSpecPower), with
///    the calibrated light uMatSunCol / uMatSkyCol of the other textured passes
///    (ruling P6, detail/light_calib.h); hemi and the ground term as kPropMat.
///    Then fog and gamma as every pass; alpha = lerp(0.45, 1, fresnel).
inline constexpr const char* kWater = CM_WORLD_SHADOWS_HLSL R"(
cbuffer WorldCB : register(b0) {
    row_major float4x4 uViewProj;
    float3 uSunDir;     float uExposure;
    float3 uSunCol;     float uAoStrength;
    float3 uSkyCol;     float uFogStart;
    float3 uGroundCol;  float uFogEnd;
    float3 uFogCol;     float _pad0;
    float3 uCamPos;     float _pad1;
    float3 uAlbedo;     float _pad2;
    float3 uMatSunCol;  float _pad3;   // calibrated light (detail/light_calib.h)
    float3 uMatSkyCol;  float _pad4;
};
cbuffer WaterCB : register(b1) {
    float2 uHeightOrigin; float2 uHeightStep;   // map xy of texel (0,0) (west, north); map units per texel (x, -y)
    float2 uHeightSize;   float uSoftEdge; float uDepthAtt;
    float4 uShallow;      // rgb, w = uSrgb
    float4 uDeep;         // rgb, w = surfaceFresnel
    float4 uBumpM0;       // uv0 = (dot(m.xy, xy), dot(m.zw, xy)) + off.xy
    float4 uBumpM1;
    float4 uBumpOff;      // off0.xy, off1.xy
    float uBumpAmount; float uSpecPower; float uHasBump; float uHasHeight;
};

Texture2D tBump   : register(t0);
Texture2D tHeight : register(t1);
SamplerState sWrap  : register(s0);
SamplerState sClamp : register(s1);

struct VSIn { float3 pos : POSITION; };
struct VSOut {
    float4 pos : SV_POSITION;
    float3 wp  : TEXCOORD0;
};

VSOut VSMain(VSIn i) {
    VSOut o;
    o.pos = mul(float4(i.pos, 1.0), uViewProj);
    o.wp  = i.pos;
    return o;
}

float3 srgb_to_linear(float3 c) {
    return (c <= 0.04045) ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

float4 PSMain(VSOut i) : SV_Target {
    float2 xy = i.wp.xy;
    float z = i.wp.z, terrainZ = z;   // the water is flat: its height is the pixel's
    if (uHasHeight != 0) {
        float2 g = float2(xy.x - uHeightOrigin.x, uHeightOrigin.y - xy.y) / uHeightStep;
        if (all(g >= 0) && all(g <= uHeightSize - 1))
            terrainZ = tHeight.SampleLevel(sClamp, (g + 0.5) / uHeightSize, 0).r;
    }
    float mixD = uDepthAtt > 0 ? saturate((terrainZ - z) / uDepthAtt) : 0;
    float edge = uSoftEdge != 0 && uHasHeight != 0 ? saturate((terrainZ - z) / max(uDepthAtt, 1.0)) : 1.0;
    float3 sh = uShallow.rgb, dp = uDeep.rgb;
    if (uShallow.w != 0) { sh = srgb_to_linear(sh); dp = srgb_to_linear(dp); }
    float3 base = lerp(sh, dp, mixD);

    float3 N = float3(0, 0, -1);
    if (uHasBump != 0) {
        float2 uv0 = float2(dot(uBumpM0.xy, xy), dot(uBumpM0.zw, xy)) + uBumpOff.xy;
        float2 uv1 = float2(dot(uBumpM1.xy, xy), dot(uBumpM1.zw, xy)) + uBumpOff.zw;
        float2 n0 = tBump.Sample(sWrap, uv0).xy * 2.0 - 1.0;
        float2 n1 = tBump.Sample(sWrap, uv1).xy * 2.0 - 1.0;
        N = normalize(float3((n0 + n1) * uBumpAmount, -1.0));
    }
    float3 V = normalize(uCamPos - i.wp);
    float3 L = normalize(uSunDir);
    float3 H = normalize(L + V);
    float fresnel = pow(max(1.0 - saturate(dot(N, V)), 1e-6), max(uDeep.w, 0.0));   // max: no pow(0, 0) NaN
    float3 hemi = lerp(uGroundCol, uMatSkyCol, saturate(-N.z * 0.5 + 0.5));   // up is -Z
    float3 sunCol = uMatSunCol * worldSun(i.wp);
    float3 sun  = sunCol * saturate(dot(N, L));
    float3 col  = base * (hemi + sun) * uExposure + sunCol * pow(saturate(dot(N, H)), uSpecPower);
    float f = saturate((distance(i.wp, uCamPos) - uFogStart) / max(1.0, uFogEnd - uFogStart));
    col = lerp(col, uFogCol, f);
    return float4(pow(saturate(col), 1.0 / 2.2), lerp(0.45, 1.0, fresnel) * edge);
}
)";

/// @brief In-game water's frame helpers (map-game-look-plan.md §7): one
///        full-screen triangle (VSMain, no input layout). PSZeroAlpha (drawn
///        with an alpha-only write mask) clears the frame's alpha before it is
///        copied for the water shader's scene colour (role 36), whose alpha
///        PS 3 reads as a stencil id: frac(a * 63.83) <= 0.5 lets the shore
///        churn draw there (what the game writes into it is UNPROVEN; 0 lets
///        it draw everywhere). PSLinearDepth resolves the D3D depth buffer to
///        view depth / far (role 35), the quantity PS 3's refraction test and
///        shore fade read (world_ingame.h game_water_linear_depth).
inline constexpr const char* kWaterResolve = R"(
cbuffer ResolveCB : register(b0) {
    float uNear; float uFar; float2 _pad;
};
Texture2D<float> tDepth : register(t0);

float4 VSMain(uint id : SV_VertexID) : SV_POSITION {
    float2 t = float2((id << 1) & 2, id & 2);   // (0,0) (2,0) (0,2): covers the screen
    return float4(t * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
}

float4 PSZeroAlpha(float4 pos : SV_POSITION) : SV_Target {
    return float4(0.0, 0.0, 0.0, 0.0);
}

float PSLinearDepth(float4 pos : SV_POSITION) : SV_Target {
    float d = tDepth.Load(int3(int2(pos.xy), 0));
    return uNear / (uFar - d * (uFar - uNear));
}
)";

/// @brief The sky background (spec amendment "Shader view and sky"): one
///        full-screen triangle drawn first, no depth. Each pixel's NDC point
///        on the far plane goes through the camera's inverse view-projection
///        (camera at the origin, world_camera_sky_inv_viewproj) to a map
///        direction, then to Unity axes (x, -z, y; world/frame.cpp) and into
///        the equirect as render_equirect lays it out: u = 0.5 - atan2(z, x)
///        / 2pi, v = acos(y) / pi. The texels are display values, written as
///        they are (no gamma: the bake already is what the export shows).
///        Below the horizon the bake has no data of its own (the hemicube is
///        the upper half; render_equirect smears the horizon row down), so
///        castlemist's choice: it fades to the horizon's mean colour (the
///        fog colour) within ~7 degrees under the horizon.
///
///        PSPlace, on a map with zones: the picture changes with the place,
///        so it comes as the map's picture sets alone and their stars
///        (WorldSkyImage::sets) and gets the client's brightness, sun glow,
///        haze and star formula here (docs/research/gw2-sky.md §5, §8.5; the
///        same as sky_bake.cpp's approx_radiance).
inline constexpr const char* kSky = R"(
cbuffer SkyCB : register(b0) {
    row_major float4x4 uInvViewProj;
    float4 uHorizon;   // world_sky_horizon of this mode, display values
};
Texture2D    tSky : register(t0);
SamplerState sSky : register(s0);

struct VSOut {
    float4 pos : SV_POSITION;
    float2 ndc : TEXCOORD0;
};

VSOut VSMain(uint id : SV_VertexID) {
    float2 t = float2((id << 1) & 2, id & 2);   // (0,0) (2,0) (0,2): covers the screen
    VSOut o;
    o.ndc = t * float2(2.0, -2.0) + float2(-1.0, 1.0);
    o.pos = float4(o.ndc, 0.0, 1.0);
    return o;
}

float4 PSMain(VSOut i) : SV_Target {
    const float kPi = 3.14159265358979;
    float4 w = mul(float4(i.ndc, 1.0, 1.0), uInvViewProj);
    float3 m = normalize(w.xyz / w.w);
    float3 u = float3(m.x, -m.z, m.y);
    float2 uv = float2(0.5 - atan2(u.z, u.x) / (2.0 * kPi), acos(clamp(u.y, -1.0, 1.0)) / kPi);
    float3 c = tSky.SampleLevel(sSky, uv, 0).rgb;
    return float4(lerp(c, uHorizon.rgb, saturate(-u.y * 8.0)), 1.0);
}

cbuffer PlaceCB : register(b1) {
    float4 uSets;         // how much of picture set 0 to 3
    float4 uFog;          // the haze's colour; w: its density
    float4 uSun;          // the sun's colour; w: how strongly it glows
    float4 uSunDir;       // the way its light travels, map axes; w: the sky's brightness
    float4 uAmbient[3];   // the light from around, per colour
    float4 uBand;         // where the haze ends over the horizon, and how softly; the stars' density
};
Texture2D tSet0 : register(t1);
Texture2D tSet1 : register(t2);
Texture2D tSet2 : register(t3);
Texture2D tSet3 : register(t4);
Texture2D tStars : register(t5);

float HazeAt(float up) {
    float f = saturate((up - uBand.x) / uBand.y);
    return (1 - f * f * (3 - 2 * f)) * uFog.w;
}
float4 PSPlace(VSOut i) : SV_Target {
    const float kPi = 3.14159265358979;
    float4 w = mul(float4(i.ndc, 1.0, 1.0), uInvViewProj);
    float3 m = normalize(w.xyz / w.w);
    float3 u = float3(m.x, -m.z, m.y);
    float2 uv = float2(0.5 - atan2(u.z, u.x) / (2.0 * kPi), acos(clamp(u.y, -1.0, 1.0)) / kPi);
    float3 T = 0;
    if (uSets.x > 0) T += uSets.x * tSet0.SampleLevel(sSky, uv, 0).rgb;
    if (uSets.y > 0) T += uSets.y * tSet1.SampleLevel(sSky, uv, 0).rgb;
    if (uSets.z > 0) T += uSets.z * tSet2.SampleLevel(sSky, uv, 0).rgb;
    if (uSets.w > 0) T += uSets.w * tSet3.SampleLevel(sSky, uv, 0).rgb;
    T *= uSunDir.w;
    float3 n = -m;
    float s = dot(uSunDir.xyz, n) * 0.25 + 0.75;
    float g = ((1 - n.z) + uSunDir.z * n.z) * s * s;
    float3 C = lerp(float3(dot(float4(m, 1), uAmbient[0]), dot(float4(m, 1), uAmbient[1]), dot(float4(m, 1), uAmbient[2])), uSun.rgb, g);
    float l = dot(T, float3(0.3, 0.59, 0.11));
    float3 X = C * T + l * l * (T + C - 2 * C * T);
    float3 c = T + uSun.w * (lerp(0.5 * X + 0.5 * T, X, g) - T);
    c = lerp(c, uFog.rgb, HazeAt(max(-m.z, 0)));
    if (uBand.z > 0) {
        float3 star = tStars.SampleLevel(sSky, uv, 0).rgb;
        c += 2 * star * star * uBand.z * (1 - HazeAt(abs(m.z)));
    }
    return float4(lerp(saturate(c), uHorizon.rgb, saturate(-u.y * 8.0)), 1.0);
}
)";

/// @brief The foliage pass's vertex half (spec D6 "Draw"): kInstanced's
///        streams with the per-instance float4 carrying the fade (x) instead
///        of a tint, and bayer4x4 (world_foliage_grid.h's table) for the
///        screen-door discard. foliage_source() appends a pixel shader copied
///        from kInstanced (AO look) or kPropMat (textured) with the discard
///        as its first line. The AO look's albedo is the props' (kFoliageTint
///        = world_view.cpp's kPropTint). Depth writes stay on; no sorting.
inline constexpr const char* kFoliageHead = CM_WORLD_LIGHTS_HLSL CM_WORLD_SHADOWS_HLSL R"(
cbuffer WorldCB : register(b0) {
    row_major float4x4 uViewProj;
    float3 uSunDir;     float uExposure;
    float3 uSunCol;     float uAoStrength;
    float3 uSkyCol;     float uFogStart;
    float3 uGroundCol;  float uFogEnd;
    float3 uFogCol;     float _pad0;
    float3 uCamPos;     float _pad1;
    float3 uAlbedo;     float _pad2;
    float3 uMatSunCol;  float _pad3;   // calibrated light (detail/light_calib.h)
    float3 uMatSkyCol;  float _pad4;
};
cbuffer MatCB : register(b1) {
    float2 uUvOffset; float uUvSet; float uAlphaMode;
    float uTextured;  float3 uTint;
    float4 uUvTurn;
};
float2 MoveUv(float2 uv) { return float2(dot(uUvTurn.xy, uv), dot(uUvTurn.zw, uv)) + uUvOffset; }

Texture2D tDiffuse : register(t0);
SamplerState sWrap : register(s0);

static const float3 kFoliageTint = float3(0.78, 0.76, 0.72);
static const float kBayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};

// (M[py & 3][px & 3] + 0.5) / 16 at the pixel SV_Position.xy names.
float bayer4x4(float2 pix) {
    uint2 q = uint2(pix) & 3;
    return (kBayer[q.y * 4 + q.x] + 0.5) / 16.0;
}

struct VSIn {
    float3 pos : POSITION;   // model space
    float4 nao : NORMAL;     // xyz = normal*0.5+0.5, w = baked AO
#ifdef FOLIAGE_TEXTURED
    float2 uv0 : TEXCOORD4;
    float2 uv1 : TEXCOORD5;
#endif
    float4 r0  : TEXCOORD0;  // world columns
    float4 r1  : TEXCOORD1;
    float4 r2  : TEXCOORD2;
    float4 inst: TEXCOORD3;  // x = fade (+ 2: yzw is for every material), yzw = the plant's colour, linear
};
struct VSOut {
    float4 pos : SV_POSITION;
    float3 nrm : NORMAL;
    float2 aod : TEXCOORD0;  // x = AO, y = distance to camera
    float4 tint: TEXCOORD1;
    float2 uv  : TEXCOORD2;
    float3 wp  : WORLDPOS;
    float  fade: TEXCOORD3;
};

VSOut VSMain(VSIn i) {
    float4 p = float4(i.pos, 1.0);
    float3 wp = float3(dot(p, i.r0), dot(p, i.r1), dot(p, i.r2));
    float3 n  = i.nao.xyz * 2.0 - 1.0;
    float3 wn = float3(dot(n, i.r0.xyz), dot(n, i.r1.xyz), dot(n, i.r2.xyz));
    VSOut o;
    o.pos  = mul(float4(wp, 1.0), uViewProj);
    o.nrm  = wn;
    o.aod  = float2(i.nao.w, distance(wp, uCamPos));
    o.wp   = wp;
    bool all = i.inst.x > 1.5;
#ifdef FOLIAGE_TEXTURED
    o.tint = float4(all || uTextured > 1.5 ? i.inst.yzw : float3(1, 1, 1), 1.0);
    o.uv   = MoveUv(uUvSet != 0 ? i.uv1 : i.uv0);
#else
    o.tint = float4(kFoliageTint, 1.0);
    o.uv   = float2(0, 0);
#endif
    o.fade = i.inst.x - (all ? 2.0 : 0.0);
    return o;
}
)";

/// @brief The foliage shader: kFoliageHead, then the PSMain of kPropMat
///        (@p textured) or kInstanced, verbatim except for the screen-door
///        discard (`fade < bayer4x4(SV_Position.xy)`) as its first statement.
///        Empty if a source lost its PSMain.
inline std::string foliage_source(bool textured) {
    const std::string ps(textured ? kPropMat : kInstanced);
    const size_t at = ps.find("float4 PSMain(");
    if (at == std::string::npos) return {};
    std::string body = ps.substr(at);
    const size_t brace = body.find('{');
    if (brace == std::string::npos) return {};
    body.insert(brace + 1, "\n    if (i.fade < bayer4x4(i.pos.xy)) discard;");
    if (textured) {   // the plant's colour (world/zone_tint.h) multiplies the texture, as the game's shaders do
        constexpr std::string_view sample = "tDiffuse.Sample(sWrap, i.uv);";
        const size_t s = body.find(sample);
        if (s == std::string::npos) return {};
        body.insert(s + sample.size(), "\n    d.rgb *= i.tint.rgb;");
    }
    return std::string(textured ? "#define FOLIAGE_TEXTURED 1\n" : "") + kFoliageHead + body;
}

/// @brief In-game animated props in the light pre-pass (map-game-look-plan.md
///        §8): the main window's kNormalGBuffer VS (detail/shaders.h) with the
///        game skinned VS's blend (four uint indices, four weights, not
///        renormalised) over a palette of row-vector matrices pose * World,
///        so a smooth-skinned submesh lays the normals its colour pass is lit
///        by. Same CB at b0 (uMVP = ViewProjection here; uModel unused) and
///        the same output as VSNrm, so kNormalGBuffer's PSNrm follows it.
inline constexpr const char* kNormalGBufferSkin = R"(
cbuffer CB : register(b0) {
    row_major float4x4 uMVP; row_major float4x4 uModel;
    float3 uLightDir; float uHasTex;
    float4 _cbTint;
    float4 _cbFlags;
    float  _cbExposure; float _cbLightMode; float uCutout; float _cbPad;
};
cbuffer Bones : register(b1) { row_major float4x4 uBones[255]; };
struct VIn  { float3 pos:POSITION; float3 nrm:NORMAL; float2 uv:TEXCOORD0; uint4 bi:BLENDINDICES; float4 bw:BLENDWEIGHT; };
struct VOut { float4 pos:SV_POSITION; float3 wn:TEXCOORD0; float2 uv:TEXCOORD1; };
VOut VSNrmSkin(VIn i){
    VOut o;
    float3 wp = 0, wn = 0;
    [unroll] for (int k = 0; k < 4; ++k) {
        float4x4 M = uBones[min(i.bi[k], 254u)];
        wp += i.bw[k] * mul(float4(i.pos, 1.0), M).xyz;
        wn += i.bw[k] * mul(float4(i.nrm, 0.0), M).xyz;
    }
    o.pos = mul(float4(wp, 1.0), uMVP);
    o.wn  = normalize(wn + float3(0, 0, 1e-6));
    o.uv  = i.uv;
    return o;
}
)";

/// @brief How many copies kNormalGBufferInst draws in one call.
inline constexpr int kNormalInstances = 512;

/// @brief Many copies of one submesh in the light pre-pass: kNormalGBuffer's VS (detail/shaders.h) with
///        its two matrices from a list at b1, one pair per instance, worked out the same way.
inline constexpr const char* kNormalGBufferInst = R"(
cbuffer Copies : register(b1) { row_major float4x4 uCopy[1024]; };   // uMVP, uModel of each
struct VIn  { float3 pos:POSITION; float3 nrm:NORMAL; float3 tan:TANGENT; float3 bit:BITANGENT; float2 uv:TEXCOORD0; uint id:SV_InstanceID; };
struct VOut { float4 pos:SV_POSITION; float3 wn:TEXCOORD0; float2 uv:TEXCOORD1; };
VOut VSNrmInst(VIn i){
    VOut o;
    o.pos = mul(float4(i.pos, 1.0), uCopy[i.id * 2]);
    o.wn  = normalize(mul(float4(i.nrm, 0.0), uCopy[i.id * 2 + 1]).xyz);
    o.uv  = i.uv;
    return o;
}
)";

/// @brief kNormalGBuffer's PSNrm for a surface whose own normal pass cannot be drawn, in a pre-pass where the
///        alpha is the gloss: 32 of 128, a stand-in of ours, the game's most usual number.
inline constexpr const char* kNormalStandIn = R"(
cbuffer CB : register(b0) {
    row_major float4x4 uMVP; row_major float4x4 uModel;
    float3 uLightDir; float uHasTex;
    float4 _cbTint; float4 _cbFlags;
    float2 _cbUnused; float uCutout; float uCutoff;
};
Texture2D tDiffuse : register(t0);
SamplerState sDiffuse : register(s0);
struct VOut { float4 pos:SV_POSITION; float3 wn:TEXCOORD0; float2 uv:TEXCOORD1; };
float4 PSNrmGloss(VOut i) : SV_Target {
    if (uHasTex > 0.5 && uCutout > 0.5) clip(saturate(tDiffuse.Sample(sDiffuse, i.uv).a * 2.0) - 0.5);
    return float4(normalize(i.wn) * 0.5 + 0.5, 32.0 / 128.0);
}
)";

/// @brief kPropSkinned's whole source: its VS, then kPropMat's PSMain
///        (textured) and kInstanced's PSMain as PSAo (the AO look), each
///        copied from its own shader so the two cannot drift apart.
inline std::string prop_skinned_source() {
    auto ps_of = [](const char* src) {
        const std::string s(src);
        const size_t at = s.find("float4 PSMain(");
        return at == std::string::npos ? std::string() : s.substr(at);
    };
    std::string ao = ps_of(kInstanced);
    if (!ao.empty()) ao.replace(0, std::strlen("float4 PSMain"), "float4 PSAo");
    return std::string(kPropSkinned) + ps_of(kPropMat) + ao;
}

/// @brief The chosen prop model's green (WorldView::set_highlight): @p src's PSMain
///        (kPropMat or prop_skinned_source, textured) or PSAo (the AO look; kInstanced
///        names it PSMain), kept whole and wrapped, so cut-outs, fog and light stay the
///        prop's own. The wrapper PSPick turns its colour to grey and tints it with the
///        instance tint. An additive layer keeps no base glow; a multiply layer is left
///        as it is (it only darkens what is already green under it).
inline constexpr const char* kPickTextured = R"(
float4 PSPick(VSOut i) : SV_Target {
    float4 c = PSMain(i);
    if (uAlphaMode >= 6) return c;
    float lum = dot(c.rgb, float3(0.3, 0.59, 0.11));
    float base = (uAlphaMode == 3 || uAlphaMode == 4) ? 0.0 : (uAlphaMode == 5) ? 0.4 * c.a : 0.4;
    return float4(saturate(i.tint.rgb * (base + 0.9 * lum)), c.a);
}
)";
inline constexpr const char* kPickAo = R"(
float4 PSPickAo(VSOut i) : SV_Target {
    float4 c = AO_ENTRY(i);
    float lum = dot(c.rgb, float3(0.3, 0.59, 0.11));
    return float4(saturate(i.tint.rgb * (0.4 + 0.9 * lum)), 1.0);
}
)";
/// @p src with PSPick appended (textured) or PSPickAo over its AO entry @p ao.
inline std::string pick_source(const std::string& src, const char* ao) {
    if (!ao) return src + kPickTextured;
    return "#define AO_ENTRY " + std::string(ao) + "\n" + src + kPickAo;
}

} // namespace castlemist::render::world_shaders
