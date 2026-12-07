// castlemist: AMAT census round r3 (batch 21; amat_census/read/batch_21.md, ps read 2026-11-07), the Castlemist/GW2 Distort side.
// Included by GW2 Distort.shader before frag; three hooks there call it when _R3DMode is 300-399:
//   CensusR3DistortColour  after the colour (offset / grab) chain: 302 3375820 (modxcol -> t3 x 2), 304 1053008 (view-reflection offset, palette)
//   CensusR3GlassDecalAdd  inside the glass decal's lit term: 300 2393830 / 301 2595983 / 302 3375820 (glow), 303 1633088 (rim)
//   CensusR3DistortPost    before the AlphaRef clip: 305 2598341 / 306 2141364 (the subsurface glass body, whole), 307 59157 / 82527
//                          (tangent-space spec), 308 2261255 (spec x mask.rgb), 309 1894297 (alpha x modxcol.w), 310 3769536 (alpha x mask2.g)
// No texture property of its own: t3 / glow maps ride _RampTex / _DistortTex2 (free on these routes). _R3DA / _R3DB / _R3DC per mode
// (CastlemistCensusR3.cs). The sun is Unity's main directional light, unshadowed; GW2's light buffer is Ambient() + sun N.L (UNPROVEN).

#ifndef CASTLEMIST_GW2_CENSUS_R3_DISTORT
#define CASTLEMIST_GW2_CENSUS_R3_DISTORT

float _R3DMode;
float4 _R3DA, _R3DB, _R3DC;

half3 CensusR3Lin(half3 g) { return IsGammaSpace() ? g : GammaToLinearSpace(max(g, 0)); }

float3 CensusR3SunDir(float3 worldPos)
{
    float3 L = _WorldSpaceLightPos0.xyz - worldPos * _WorldSpaceLightPos0.w;
    return dot(L, L) > 1e-8 ? normalize(L) : float3(0, 1, 0);
}

// GW2's tangent-space view (x, y in GW2 uv: v down), UNPROVEN sign of y
float2 CensusR3ViewTSD(v2f i, float3 wn, float3 v)
{
    float3 wt = i.worldTangent.xyz;
    if (dot(wt, wt) < 1e-8 || abs(i.worldTangent.w) < 0.5) return 0;
    wt = normalize(wt);
    float3 wb = cross(wn, wt) * i.worldTangent.w;
    return float2(dot(v, wt), -dot(v, wb));
}

// A GW2 uv offset (v down) applied to a Unity uv
float2 CensusR3Off(float2 uv, float2 g) { return uv + float2(g.x, -g.y); }

void CensusR3DistortColour(v2f i, float2 suv, float3 v, float3 wn, float3 nt, inout half3 col)
{
    if (_R3DMode > 301.5 && _R3DMode < 302.5)
    {
        // 3375820 (batch 21): 74113 + glow, with modxcol replaced by t3(uv1).rgb (x 2): _Tint is white, the map multiplies here
        col *= UNITY_SAMPLE_TEX2D_SAMPLER(_RampTex, _DistortTex, i.uv01.zw).rgb * unity_ColorSpaceDouble.rgb;
    }
    else if (_R3DMode > 303.5 && _R3DMode < 304.5)
    {
        // 1053008 (batch 21): 55669 with off = the view reflection.xy x distort (no distort map; VS read: o5 = reflect(-V, N) in view
        // space) and the tint pal(t0 @ dyedot) modxcol 2, grab x tint x 2. The palette is the material's t0 (_MainTex) at dyedot (_R3DA.xy)
        half3 pal = UNITY_SAMPLE_TEX2D_SAMPLER(_MainTex, _DistortTex, float2(_R3DA.x, 1 - _R3DA.y)).rgb;
        col = Grab(suv, i.viewReflect * _Distort, i.grabPos.z) * pal * _Tint.rgb * unity_ColorSpaceDouble.rgb;
    }
}

half3 CensusR3GlassDecalAdd(v2f i, float3 N, float3 v, float3 L, half3 sun)
{
    if (_R3DMode < 299.5 || _R3DMode > 303.5) return 0;
    if (_R3DMode < 302.5)
    {
        // 2393830 (300): + 2 glofade t2(uv1).rgb; 2595983 (301): the glow at uv0 + gloptrb t3(uv1).rg (raw, no x 2 - 1);
        // 3375820 (302): as 300. Glow map _DistortTex2 (_DistortUV2), t3 _RampTex. _R3DA = (glofade, gloptrb)
        float2 ug = UVSet(i, _DistortUV2);
        if (_R3DMode > 300.5 && _R3DMode < 301.5)
            ug = CensusR3Off(i.uv01.xy, _R3DA.y * UNITY_SAMPLE_TEX2D_SAMPLER(_RampTex, _DistortTex, i.uv01.zw).rg);
        return 2 * _R3DA.x * UNITY_SAMPLE_TEX2D_SAMPLER(_DistortTex2, _DistortTex, ug).rgb;
    }
    // 1633088 (303): e = smooth01(sat((Nv.V - 0.75) / (rim - 0.75))) rimcp.rgb (Nv the vertex normal); + e sun (1 - sat(N.V))^(rimcp.x e)
    // (the exponent is literal: rimcp.x times the step, UNPROVEN intent). _R3DA = rimcp (gamma), _R3DB.x = rim
    float3 nv = normalize(i.worldNormal);
    half3 e = Smooth01(saturate((dot(nv, v) - 0.75) / (abs(_R3DB.x - 0.75) > 1e-5 ? _R3DB.x - 0.75 : 1e-5))) * CensusR3Lin(_R3DA.rgb);
    half fr = max(1 - saturate(dot(N, v)), 1e-5);
    return e * sun * pow(fr.xxx, _R3DA.x * e);
}

void CensusR3DistortPost(v2f i, float2 suv, float3 v, float3 wn, float3 nt, inout half3 col, inout half a)
{
    if (_R3DMode > 304.5 && _R3DMode < 306.5)
    {
        // 2598341 (305) / 2141364 (306; + 2 glofade t4(uv1).rgb in D): the subsurface glass body (opaque; _Glass 0, everything here).
        // t0 the normal (_DistortTex), t1 the decal T (_MainTex, _MainUV), t2 the subsurface S (_MaskTex, _MaskUV), t3 the mask m (_RampTex,
        // .g), t4 the glow (_DistortTex2). _R3DA = (pardist, glofade)
        float3 N = ToWorld(i, wn, nt);
        float3 n = Raw(nt);
        float3 L = CensusR3SunDir(i.worldPos);
        half3 sun = _LightColor0.rgb * _SunScale;
        float fres = 1 - saturate(dot(N, v));
        float fp = 0.8 * pow(max(fres, 1e-5), 1.5) + 0.2;
        float fp2 = fp * fp;
        half3 G = UNITY_SAMPLE_SCREENSPACE_TEXTURE(_CastlemistGrab, saturate(suv + (n.xy * _Distort + _Distort))).rgb * _Tint.rgb;   // no depth test
        float trans = saturate(0.25 * (1.0 + dot(N, -L)) * (1.0 + dot(v, -L)));
        half3 c = lerp(G * (1 - 0.3 * fp2 * fp2), saturate(G * sun * 1.5), trans);
        half4 T = UNITY_SAMPLE_TEX2D_SAMPLER(_MainTex, _DistortTex, UVSet(i, _MainUV));
        float2 us = UVSet(i, _MaskUV);
        float2 vt = CensusR3ViewTSD(i, wn, v);
        half3 S = UNITY_SAMPLE_TEX2D_SAMPLER(_MaskTex, _DistortTex, CensusR3Off(us, -vt * _R3DA.x + 0.01833 * n.xy)).rgb;
        half s = UNITY_SAMPLE_TEX2D_SAMPLER(_MaskTex, _DistortTex, us).r;
        half m = UNITY_SAMPLE_TEX2D_SAMPLER(_RampTex, _DistortTex, i.uv01.xy).g;
        half3 Lb = Ambient(i.worldPos, N, v) + sun * saturate(dot(N, L));                 // GW2's light buffer (UNPROVEN stand-in)
        half3 lit = T.rgb * Lb;
        if (_R3DMode > 305.5) lit += 2 * _R3DA.y * UNITY_SAMPLE_TEX2D_SAMPLER(_DistortTex2, _DistortTex, i.uv01.zw).rgb;
        half3 D = lerp(lit, S, s);
        c = lerp(c, D, saturate(s * m + saturate(2 * T.a)));
        half r = min(1.0, 1.0 - saturate(2 * T.a) + saturate(2 * (T.a - 0.5)));
        c = lerp(c, Probe(reflect(-v, N)), fp * r);
        c += pow(saturate(dot(N, normalize(v + L))), 256) * sun * r;
        col = c;
        a = 1;
    }
    else if (_R3DMode > 306.5 && _R3DMode < 308.5)
    {
        // 59157 / 82527 (307) / 2261255 (308, x mask.rgb): + sat(n . H_ts)^speccp.w sun speccp.rgb, n the distort normal (_R3DA = speccp, gamma)
        float3 N = ToWorld(i, wn, nt);
        float3 L = CensusR3SunDir(i.worldPos);
        half3 sp = pow(saturate(dot(N, normalize(v + L))), max(_R3DA.w, 1e-4)) * _LightColor0.rgb * _SunScale * CensusR3Lin(_R3DA.rgb);
        if (_R3DMode > 307.5) sp *= UNITY_SAMPLE_TEX2D_SAMPLER(_MaskTex, _DistortTex, UVSet(i, _MaskUV)).rgb;
        col += sp;
    }
    else if (_R3DMode > 308.5 && _R3DMode < 309.5)
        a *= _Tint.a;                                                                         // 1894297: x modxcol.w
    else if (_R3DMode > 309.5 && _R3DMode < 310.5)
        a *= UNITY_SAMPLE_TEX2D_SAMPLER(_RampTex, _DistortTex, i.uv01.zw).g;                   // 3769536: x t2(uv1).g
}

#endif
