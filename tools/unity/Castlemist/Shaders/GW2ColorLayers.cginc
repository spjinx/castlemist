// castlemist: a map object's colour textures, added up as its GW2 pixel shader does (models[].colorLayers of the world
// manifest; docs/research/gw2-map-layers.md). Included by GW2Core.cginc before CM_Colour; Editor/CastlemistColorLayers.cs
// fills the properties. The Map Window's Materials look runs the same sum (src/render/world_layers.cpp, layer_colour).
//
//   c = layer 0; for each next layer: c = lerp(c, layer, saturate(w)); then sRGB to linear, once, at the end.
//   layer = rgb x colour x (1 + fade (2 mod - 1)) for each mod x the placement's colour, for the layers that take it
//   w     = strength x curve(channel) for each weight x smooth01(((1 + up) / 2)^2 from fall.x to fall.y), up = the world normal's y
//
// GW2 samples undecoded numbers. The colour maps are imported as sRGB here (one import, shared with everything else that draws
// them), so a sample is put back to its stored number first; both directions are the exact sRGB curve. Alpha is never decoded.
// All of it is behind uniform branches: no keyword, so no shader variant, and the textures share one inline sampler.
#ifndef CASTLEMIST_GW2_COLOR_LAYERS_INCLUDED
#define CASTLEMIST_GW2_COLOR_LAYERS_INCLUDED

float _UseColorLayers;   // how many layers (0: off, the material draws its base colour and blocks as before)
float _UseLayerTex;      // how many of the eight textures below are bound
// The textures are other blocks' slots, all off while this one is on (the shader is at Unity's 64-texture limit).
#define CM_LAYERTEX1 _InteriorTex
#define CM_LAYERTEX2 _DetailMod
#define CM_LAYERTEX3 _ParallaxTex
#define CM_LAYERTEX4 _ScreenTex
#define CM_LAYERTEX5 _InteriorAddTex
#define CM_LAYERTEX6 _VoidNoise
#define CM_LAYERTEX7 _TarMask
#define CM_LAYERTEX8 _TarRamp
// textures 1-4 and 5-8: UV set, UV scale (about GW2's origin, the top left), 1 = imported as sRGB
float4 _LayerUVA, _LayerUVB, _LayerScaleA, _LayerScaleB, _LayerSrgbA, _LayerSrgbB;
// per layer: A = (slot, strength, faces up, takes the placement's colour); B = (fall.x, fall.y, weights, mods);
// W = the weights, each slot + 16 channel + 64 curve; M = (slot, fade, slot, fade); C = (colour, stored numbers; w: 1 carries
// its shine (alpha) as well, 2 is the projector a sun wrap skips, 3 both). Slot 0 = _MainTex, n = CM_LAYERTEX<n>.
float4 _Layer0A, _Layer0B, _Layer0W, _Layer0M, _Layer0C;
float4 _Layer1A, _Layer1B, _Layer1W, _Layer1M, _Layer1C;
float4 _Layer2A, _Layer2B, _Layer2W, _Layer2M, _Layer2C;
float4 _Layer3A, _Layer3B, _Layer3W, _Layer3M, _Layer3C;
float4 _LayerShine;      // x: 1 + the slot whose blue the shine is multiplied by (0: none)

static float cm_LayerUp = 0;                          // the world normal's y, set before CM_Colour
static float cm_LayerShineMul = 1, cm_LayerShineAdd = 0;   // the shine: s x Mul + Add
static float cm_LayerProjW = 0;                       // the projector layer's weight

// Linear to stored (sRGB) numbers and back; over 1 as Unity's own colour properties (power 2.2).
float3 CM_ToStored(float3 c)
{
    #if defined(UNITY_COLORSPACE_GAMMA)
        return c;
    #else
        c = max(c, 0);
        return c <= 0.0031308 ? 12.92 * c : (c < 1.0 ? 1.055 * pow(c, 1.0 / 2.4) - 0.055 : pow(c, 1.0 / 2.2));
    #endif
}
float3 CM_FromStored(float3 c)
{
    c = max(c, 0);
    #if defined(UNITY_COLORSPACE_GAMMA)
        return c;
    #else
        return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
    #endif
}

float CM_LayerCurve(float x, float curve)
{
    if (curve < 0.5) return saturate(2.0 * x);
    if (curve < 1.5) return x;
    if (curve < 2.5) return 1.0 - x;
    if (curve < 3.5) return saturate(2.0 * x - 1.0);
    return saturate(2.0 - 2.0 * x);
}

void CM_AddLayer(inout float3 c, bool first, float4 s[9], float4 A, float4 B, float4 W, float4 M, float4 C, float3 tint)
{
    float w = A.y;
    if (A.z > 0.5)
    {
        float up = 0.5 + 0.5 * cm_LayerUp;
        float t = saturate((up * up - B.x) / max(B.y - B.x, 1e-5));
        w *= t * t * (3.0 - 2.0 * t);
    }
    [unroll] for (int k = 0; k < 4; ++k)
        if (k < B.z)
        {
            uint p = (uint)(W[k] + 0.5);
            w *= CM_LayerCurve(s[min(p & 15, 8)][(p >> 4) & 3], (float)(p >> 6));
        }
    w = saturate(w);
    float4 t0 = s[min((uint)(A.x + 0.5), 8)];
    float3 rgb = t0.rgb * C.rgb;
    if (B.w > 0.5) rgb *= 1.0 + M.y * (2.0 * s[min((uint)(M.x + 0.5), 8)].rgb - 1.0);
    if (B.w > 1.5) rgb *= 1.0 + M.w * (2.0 * s[min((uint)(M.z + 0.5), 8)].rgb - 1.0);
    if (A.w > 0.5) rgb *= tint;
    if (first) { c = rgb; return; }
    c = lerp(c, rgb, w);
    if (C.w > 1.5) cm_LayerProjW = w;
    if (abs(C.w - 1.0) < 0.5 || C.w > 2.5)
    {
        cm_LayerShineMul *= 1.0 - w;
        cm_LayerShineAdd = lerp(cm_LayerShineAdd, saturate(2.0 * t0.a - 1.0), w);
    }
}

#define CM_LAYER_TEX(n, tex, uvs, scales, srgbs, ch) \
    if (_UseLayerTex > n - 0.5) \
    { \
        float2 at = CM_PickUV(uv01, uv23, uvs.ch) * scales.ch + float2(0, 1.0 - scales.ch); \
        s[n] = CM_TEX(tex, at); \
        if (srgbs.ch > 0.5) s[n].rgb = CM_ToStored(s[n].rgb); \
    }

// The object's colour, linear. base: _MainTex's sample. tint: the placement's (or the user's) colour, linear.
float3 CM_ColorLayers(float4 base, float4 uv01, float4 uv23, float3 tint)
{
    float4 s[9];
    s[0] = float4(CM_ToStored(base.rgb), base.a);
    [unroll] for (int k = 1; k < 9; ++k) s[k] = 0;
    CM_LAYER_TEX(1, CM_LAYERTEX1, _LayerUVA, _LayerScaleA, _LayerSrgbA, x)
    CM_LAYER_TEX(2, CM_LAYERTEX2, _LayerUVA, _LayerScaleA, _LayerSrgbA, y)
    CM_LAYER_TEX(3, CM_LAYERTEX3, _LayerUVA, _LayerScaleA, _LayerSrgbA, z)
    CM_LAYER_TEX(4, CM_LAYERTEX4, _LayerUVA, _LayerScaleA, _LayerSrgbA, w)
    if (_UseLayerTex > 4.5)
    {
        CM_LAYER_TEX(5, CM_LAYERTEX5, _LayerUVB, _LayerScaleB, _LayerSrgbB, x)
        CM_LAYER_TEX(6, CM_LAYERTEX6, _LayerUVB, _LayerScaleB, _LayerSrgbB, y)
        CM_LAYER_TEX(7, CM_LAYERTEX7, _LayerUVB, _LayerScaleB, _LayerSrgbB, z)
        CM_LAYER_TEX(8, CM_LAYERTEX8, _LayerUVB, _LayerScaleB, _LayerSrgbB, w)
    }
    tint = CM_ToStored(tint);
    float3 c = 0;
    CM_AddLayer(c, true, s, _Layer0A, _Layer0B, _Layer0W, _Layer0M, _Layer0C, tint);
    if (_UseColorLayers > 1.5) CM_AddLayer(c, false, s, _Layer1A, _Layer1B, _Layer1W, _Layer1M, _Layer1C, tint);
    if (_UseColorLayers > 2.5) CM_AddLayer(c, false, s, _Layer2A, _Layer2B, _Layer2W, _Layer2M, _Layer2C, tint);
    if (_UseColorLayers > 3.5) CM_AddLayer(c, false, s, _Layer3A, _Layer3B, _Layer3W, _Layer3M, _Layer3C, tint);
    if (_LayerShine.x > 0.5)
    {
        float m = s[min((uint)(_LayerShine.x - 0.5), 8)].b;
        cm_LayerShineMul *= m;
        cm_LayerShineAdd *= m;
    }
    return CM_FromStored(c);
}

#endif
