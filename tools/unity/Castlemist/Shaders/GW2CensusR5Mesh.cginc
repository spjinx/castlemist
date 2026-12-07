// castlemist: AMAT census round r5, the census mesh modes 500-599 (_UseCensusFx, _CxMode; amat_census/read/batch_33..37.md, ps read
// 2026-11-07, integrated 2026-11-08). Included by GW2Core.cginc in the ForwardBase pass, before fragBaseInner, whose census block calls
// CensusR5Mesh for _CxMode 500-599. Unlit, in GW2's gamma (CM_VdG / CM_VdL), as the phase-1 modes; constants in _R5A.._R5D.
// Slots: t0 = _MainTex (the baseColor, sRGB: CM_VdG back to GW2's raw value); the other material slots are bound by C# (CastlemistCensusR5.cs)
// to the existing census textures, read raw (Data imports). Which exported extra is which material slot is UNPROVEN (no export of these
// AMATs: bound in the exporter's slot order).
// GW2's Time.z / Time.w are taken as sin t / cos t (the phase-1 convention of 54545, UNPROVEN).
//   500 pulse band  36c9 2485759 / 9c2d 1875309 (batch 33 / 37; One / InvSrcAlpha): n = t0(uv0 pscale + t (fscollu, fscollv)).g;
//                   y0 = uv0.y + perturb (n - 0.5); y = y0 + frac(t pulse); q = floor(y); e = clamp(|y|^esize, 0.2, 1);
//                   k = sat(2 e (1 - q) - 0.4) + sat(q floor(1 - y0 q)); c = k difcol k; r = ramp(|N.V|).rgb (t1, _FrRamp);
//                   out = (c r, 0.5 k r.r) x (1 - fog). 9c2d is difcol (1, 0, 0) (C#). The sequential dye (t2) is deferred
//                   (shared:dye-forms, owner r4). _R5A = (pscale, fscollu, fscollv, perturb), _R5B = (pulse, esize), _R5C = difcol
//   501 scroll glow f016 989102 (batch 34; opaque): p = perturb(g ptscrll.z + frac(t ptscrll.xy)).xy x 2 - 1 (t2, _PerturbTex);
//                   rgb = 2 C(g + frac(t mdscrll.xy) + p ptscrll.w).rgb pal glowcm.rgb glowcm.w pulse(0.4) (C = t1, _VdTex; pal = the
//                   palette at dyedot, _FireDye, white until exported). _R5A = ptscrll, _R5B = mdscrll, _R5C = glowcm
//   502 hue shift   dcce 2693475 (batch 34; One / InvSrcAlpha, premultiplied): the palette (_FireDye) to YIQ, hue turned by noise(u
//                   nsedist).r vc.r hueshif 2 pi, chroma x vc.g saturtn, all x vc.b value; e = smooth01(sat(10 mask(uv0).r)) m vc.a,
//                   m = mask(u + mskdist (perturb(u).xy x 2 - 1)).r, u = uv0 + t (scrollh, scrollv); out = (rgb, pal.a) e (1 - fog).
//                   I' = C sin h, Q' = C cos h with h = atan2(I, Q) (the spec's arg order is UNPROVEN: this keeps hueshif 0 the identity).
//                   t1 perturb (_PerturbTex), t2 mask (_MaskTex), t3 noise (_VdTex). _R5A = (hueshif, saturtn, value, mskdist),
//                   _R5B = (scrollh, scrollv, nsedist)
//   503 ramp rim    d97f 2508322 (batch 33; SrcAlpha / InvSrcAlpha, AlphaRef): r = t0(|N.V|).r; c = lerp(rimcol, (diffuse.rgb opacity,
//                   opacity), r); s = soft(depth); c += smooth01(sat((1 - s) / 0.7)) smooth01(min(s / 0.3, 1)) rimcol; a = c.a s; fog
//                   colour. The weighted dye (t1) is deferred (shared:dye-forms, owner r4). _R5A = rimcol, _R5B = (diffuse.rgb opacity,
//                   opacity), _R5C.x = depth (GW2 units). No depth texture: s = 1
//   504 three layers 4d4d 2660326 (batch 33; SrcAlpha / One, AlphaRef): A = t0(uv2) (the PS's v1.xy, UNPROVEN set), B = t1(uv1)
//                   (_VdTex), C = t2(uv0) (_MaskTex); x = 2 (A difacol + B difbcol + C difccol); a0 = lerp(C.a, lerp(B.a, A.a, A.a),
//                   B.a); a = ramp(|N.V|).r a0 (t3, _FrRamp); rgb = x sat(4 lum(x)) (1 - fog). The weighted dye (t4) is deferred
//                   (shared:dye-forms, owner r4). _R5A / _R5B / _R5C = difacol / difbcol / difccol

#ifndef CASTLEMIST_GW2_CENSUS_R5_MESH_INCLUDED
#define CASTLEMIST_GW2_CENSUS_R5_MESH_INCLUDED

// GW2's sat(1 - k (Time.z + 1) / 2 (Time.w + 1) / 2) flicker, Time.zw taken as (sin t, cos t) (UNPROVEN)
half CensusR5Pulse(half k, float t)
{
    return saturate(1.0 - k * 0.25 * (sin(t) + 1.0) * (cos(t) + 1.0));
}

half4 CensusR5Mesh(v2f i, float t, float2 g0, float sceneD, float dGap, float3 Nw, float3 Vw, fixed4 fogColor)
{
    half4 o = 0;
    half nv = saturate(abs(dot(Nw, Vw)));
    if (_CxMode < 500.5)
    {
        half n = CM_VdG(CM_FIRE_TEX(_MainTex, g0 * _R5A.x + t * _R5A.yz)).g;
        float y0 = n * _R5A.w - 0.5 * _R5A.w + g0.y;
        float y = y0 + frac(t * _R5B.x);
        float q = floor(y);
        half e = clamp(pow(abs(y), _R5B.y), 0.2, 1.0);
        half k = saturate(2 * e * (1 - q) - 0.4) + saturate(q * floor(1 - y0 * q));
        half3 c = k * _R5C.rgb * k;
        half3 r = CM_TEX(_FrRamp, float2(nv, 1 - nv)).rgb;
        o = half4(CM_VdL(c * r), 0.5 * k * r.r);
        UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
        return o;
    }
    if (_CxMode < 501.5)
    {
        float2 p = CM_FIRE_TEX(_PerturbTex, g0 * _R5A.z + frac(t * _R5A.xy)).xy * 2 - 1;
        half3 C = CM_FIRE_TEX(_VdTex, g0 + frac(t * _R5B.xy) + p * _R5A.w).rgb;
        half3 rgb = 2 * C * _FireDye.rgb * _R5C.rgb * _R5C.w * CensusR5Pulse(0.4, t);
        o = half4(CM_VdL(rgb), 1);
        UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
        return o;
    }
    if (_CxMode < 502.5)
    {
        float2 u = g0 + t * _R5B.xy;
        half m = CM_FIRE_TEX(_MaskTex, u + _R5A.w * (CM_FIRE_TEX(_PerturbTex, u).xy * 2 - 1)).r;
        half nz = CM_FIRE_TEX(_VdTex, u * _R5B.z).r;
        half4 P = _FireDye;
        half Y = dot(P.rgb, half3(0.3, 0.59, 0.11));
        half I = dot(P.rgb, half3(0.596, -0.275, -0.321));
        half Q = dot(P.rgb, half3(0.212, -0.523, 0.311));
        half h = atan2(I, Q) + nz * i.color.r * _R5A.x * 6.2831853;
        half C = sqrt(I * I + Q * Q) * i.color.g * _R5A.y;
        half k = i.color.b * _R5A.z;
        half Yk = Y * k, Ik = C * sin(h) * k, Qk = C * cos(h) * k;
        half3 rgb = half3(Yk + 0.956 * Ik + 0.621 * Qk, Yk - 0.272 * Ik - 0.647 * Qk, Yk - 1.106 * Ik + 1.703 * Qk);
        half e = CM_Smooth01(saturate(10 * CM_FIRE_TEX(_MaskTex, g0).r)) * m * i.color.a;
        o = half4(CM_VdL(max(rgb, 0)) * e, P.a * e);
        UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
        return o;
    }
    if (_CxMode < 503.5)
    {
        half r = CM_VdG(CM_FIRE_TEX(_MainTex, float2(nv, nv))).r;
        half4 c = lerp(_R5A, _R5B, r);
        half s = sceneD >= 0 && _R5C.x > 0 ? CM_Smooth01(saturate(dGap / _R5C.x)) : 1;
        c += CM_Smooth01(saturate((1 - s) / 0.7)) * CM_Smooth01(min(s / 0.3, 1)) * _R5A;
        half a = c.a * s;
        clip(a - _Cutoff);
        o = half4(CM_VdL(max(c.rgb, 0)), a);
        UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
        return o;
    }
    if (_CxMode < 504.5)
    {
        half4 A = CM_VdG(CM_TEX(_MainTex, i.uv23.xy));
        half4 B = CM_TEX(_VdTex, i.uv01.zw);
        half4 Cc = CM_TEX(_MaskTex, i.uv01.xy);
        half3 x = 2 * (A.rgb * _R5A.rgb + B.rgb * _R5B.rgb + Cc.rgb * _R5C.rgb);
        half a0 = lerp(Cc.a, lerp(B.a, A.a, A.a), B.a);
        half a = CM_TEX(_FrRamp, float2(nv, 1 - nv)).r * a0;
        clip(a - _Cutoff);
        half3 rgb = x * saturate(4 * dot(x, half3(0.3, 0.59, 0.11)));
        o = half4(CM_VdL(max(rgb, 0)), a);
        UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
        return o;
    }
    return o;
}

#endif
