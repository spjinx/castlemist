// castlemist: AMAT census round r8 (batches 50-55; amat_census/read/batch_5N.md, ps read 2026-11-07), the census mesh modes
// _CxMode 800-899 of Castlemist/GW2 (the _UseCensusFx block). Included by GW2Core.cginc before fragBaseInner, which hands
// every _CxMode in [800, 900) to CensusR8Mesh. Routing: Editor/CastlemistCensusR8.cs. Unlit, GW2's maths in gamma (CM_VdG /
// CM_VdL), no Unity Light anywhere (the env terms read the reflection probe). Constants _CxA.._CxH (named per mode) and
// _R8A.._R8C / _R8Sub (new, r8). P = the pixel in GW2 world units (x, y, z down: Unity (x, z, -y) / _UnityScale); GW2's
// triplanar weights max((|n| - 0.2) 7, 0) / sum on the world normal; "tangent view" = the view vector in the mesh tangent
// frame (GW2's VS outputs were not read: UNPROVEN signs). uv0..uv3 = Unity UV0..3 (GW2's register-to-set mapping UNPROVEN).
//   800 1893468 edge parallax          801 2270033 / 1765236 parallax layers   802 RG-NOISE (_R8Sub 0 1998250, 1 1998237, 2 1891718)
//   803 888308 ramp-glow add           804 1820427 dual distort mask            805 3005983 day / night perturb
//   806 2292522 flow portal            807 3707750 ice (2999483 + constants)    808 2563815 / 2602174 tri layer
//   809 2139942 glow x vertex dissolve 810 1894451 masked dual perturb ramp     811 2591885 / 3373905 / 2591887 edge ramp (opaque)
//   812 3769094 / 757102 emblem        813 3707440 / 3699261 see-through        814 1110394 / 1194745 / 1195550 triplanar scroll
//   815 1944653 band ribbon            816 1710581 zoom flow                    817 1302463 / 1451381 / 1634402 hide (_R8Sub set)
//   818 1465262 band ramp              819 1730276 2x multiply ramp contrast    820 499158 multiply height fade
//   821 3676069 / 3676068 matcap       822 1601612 rep flow shell               823 2139024 rep rim
//   824 1676968 sparkle                825 3705383 shimmer normal               826 633419 / 633418 day / night modx swap
//   827 19939 rim glow forms (_R8Sub 0 218313, 1 218322, 2 591744)    828 3705369 / 3705368 up-facing tint
#ifndef CASTLEMIST_GW2_CENSUS_R8_INCLUDED
#define CASTLEMIST_GW2_CENSUS_R8_INCLUDED

#ifndef CM_R8_UNIFORMS
#define CM_R8_UNIFORMS
float _R8Sub;
float4 _R8A, _R8B, _R8C;   // census r8 constants (per family / mode)
#endif

// GW2's smooth01(sat((x - a) / (b - a))) (a step when b = a)
float R8MSStep(float x, float a, float b)
{
    float d = b - a;
    return abs(d) > 1e-6 ? CM_Smooth01(saturate((x - a) / d)) : (x > a ? 1 : 0);
}
// GW2's triplanar: w.x T(P.yz s + o) + w.y T(P.xz s + o) + w.z T((P.x, -P.y) s + o), GW2 UVs
#define R8_TRI(tex, P, w, s, o) ((w).x * CM_FIRE_TEX(tex, (P).yz * (s) + (o)) + (w).y * CM_FIRE_TEX(tex, (P).xz * (s) + (o)) \
                                + (w).z * CM_FIRE_TEX(tex, float2((P).x, -(P).y) * (s) + (o)))
// GW2's two-channel normal rebuild: (rg x 2 - 1, sqrt(max(1 - |xy|^2, 0)))
float3 R8Rebuild(float2 rg) { float2 n = rg * 2 - 1; return float3(n, sqrt(max(1 - dot(n, n), 0))); }
// the holo flicker sat(1 - 0.3 Time.z Time.w) (Time.zw read as sin / cos t: UNPROVEN, as phase 1)
half R8Flicker(float t) { return saturate(1 - 0.3 * sin(t) * cos(t)); }
// the reflection probe in gamma (GW2's cube stand-in)
half3 R8Probe(float3 dir, float lod)
{
    half3 E = DecodeHDR(UNITY_SAMPLE_TEXCUBE_LOD(unity_SpecCube0, dir, lod), unity_SpecCube0_HDR);
    return IsGammaSpace() ? E : LinearToGammaSpace(max(E, 0));
}

half4 CensusR8Mesh(v2f i, fixed4 fogColor)
{
    float t = _Time.y;
    float us = max(_UnityScale, 1e-6);
    float2 g0 = CM_FireG(i.uv01.xy), g1 = CM_FireG(i.uv01.zw), g2 = CM_FireG(i.uv23.xy), g3 = CM_FireG(i.uv23.zw);
    float sceneD = -1;
    if (_CameraDepthTexture_TexelSize.z > 16)
        sceneD = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE_PROJ(_CameraDepthTexture, UNITY_PROJ_COORD(i.screenPos)));
    float dGap = sceneD >= 0 ? (sceneD - i.screenPos.z) / us : 1e6;   // GW2 units between the pixel and the scene behind
    #define R8_SOFT(D) ((sceneD >= 0 && (D) > 0) ? CM_Smooth01(saturate(dGap / (D))) : 1)
    float3 Nw = normalize(i.worldNormal);
    float3 Vw = normalize(_WorldSpaceCameraPos - i.worldPos);
    float3 Pw = float3(i.worldPos.x, i.worldPos.z, -i.worldPos.y) / us;
    float3 Ow = CM_ObjOrigin(i);
    float3 Og = float3(Ow.x, Ow.z, -Ow.y) / us;                                                // modlpos, GW2 units (UNPROVEN: the object origin)
    float3 tw = max((abs(float3(Nw.x, Nw.z, -Nw.y)) - 0.2) * 7, 0);
    tw /= max(tw.x + tw.y + tw.z, 1e-4);
    float3 Tt = normalize(i.worldTangent.xyz + 1e-6), Bt = cross(Nw, Tt) * (i.worldTangent.w < 0 ? -1 : 1);
    float3 Vts = float3(dot(Vw, Tt), dot(Vw, Bt), dot(Vw, Nw));
    float NVa = abs(dot(Nw, Vw));
    half4 vcG = half4(IsGammaSpace() ? i.color.rgb : LinearToGammaSpace(max(i.color.rgb, 0)), i.color.a);
    float camDist = distance(_WorldSpaceCameraPos, i.worldPos) / us;
    int sub = (int)round(_R8Sub);
    half4 o = 0;
    // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner, GW2Core.cginc)
    if (_CxMode < 806.5)
    {
        if (_CxMode < 800.5)
        {
            // 800: 1893468 (batch 50 0951; SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour). uvB = uv2 + (k, 0.213) - k Vts.xy (1, 0.75), k = depa ismaya;
            // P0 = perturb (t2 _PerturbTex) at uv0 + t (ptrbu, ptrbv); D = t0 at uvB + P perturb, M = t1 (_MaskTex) at uv1 + P mpertur; the edge mask's
            // r (eroded by edgemin) cuts the alpha, its g (edgemax) the edge, coloured by the raw P0.g. _CxA (k, perturb, mpertur, opacity),
            // _CxB (ptrbu, ptrbv, edgemin, edgemax), _CxC modxcol
            float k = _CxA.x;
            float2 uvB = g2 + float2(k, 0.213) - k * Vts.xy * float2(1, 0.75);
            float2 P0 = CM_FIRE_TEX(_PerturbTex, g0 + t * _CxB.xy).rg, P = P0 * 2 - 1;
            half4 D = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(uvB.x + P.x * _CxA.y, 1 - (uvB.y + P.y * _CxA.y))));
            float2 um = g1 + P * _CxA.z;
            half4 M = CM_FIRE_TEX(_MaskTex, um);
            D.rgb *= M.rgb; D.a *= M.r;
            float e0 = _CxB.z + 1, e1 = 1 - _CxB.w;
            half E1 = saturate(1 - CM_FIRE_TEX(_MaskTex, saturate(e0 * g1 + P * _CxA.z - (0.5 * e0 - 0.5))).r);
            half a = D.a * _CxA.w - E1;
            clip(a - _Cutoff);
            half edge = saturate(E1 * CM_FIRE_TEX(_MaskTex, saturate(e1 * g1 + P * _CxA.z - (0.5 * e1 - 0.5))).g);
            o = half4(CM_VdL(lerp(2 * D.rgb * _CxC.rgb, P0.g, edge)), a);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
            return o;
        }
        if (_CxMode < 801.5)
        {
            // 801: 2270033 / 1765236 (batch 50 bfe6 / ded6; SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour): six parallax colour layers lerped by their
            // alpha (t0 _MainTex, t7 _VdTex, t3 _SwB, t4 _RampTex, t5 _FrRamp, t6 _FrMask), each at uv0 uvs.xy + (|d| frac(scrollr), 0) + uvs.zw - pv d,
            // pv = the tangent view (1, 0.75) (UNPROVEN); alpha k2 lerp(k1, 1, noise) shape(t1 _MaskTex .g) with the flow t8 (_FlowTex) and noise t9
            // (_PerturbTex). _CxA.._CxF uva..uvf, _CxG rgflwsc, _CxH (rgflwsp.xy, flowstr, open), _R8A (tint.w, scrollr, depa.x ismaya,
            // depa.y ismaya), _R8B scrb ismaya
            half k1 = CM_Smooth01(saturate((_R8A.x - 0.35) / 0.65)), k2 = CM_Smooth01(saturate(_R8A.x / 0.35));
            float2 F = CM_FIRE_TEX(_FlowTex, g0 * _CxG.xy + frac(t * _CxH.xy)).rg * 2 - 1;
            float2 Fp = lerp(F, g0 * _CxG.xy, 0.2);
            half nz = CM_FIRE_TEX(_PerturbTex, g0 * _CxG.xy + frac(t * _CxG.zw) + Fp).r;
            half a = k2 * lerp(k1, 1, nz) * CM_FIRE_TEX(_MaskTex, Fp * _CxH.z + (g0 - 0.5) * _CxH.w + 0.5).g;
            clip(a - _Cutoff);
            float fs = frac(_R8A.y);
            float2 pv = Vts.xy * float2(1, 0.75);
            #define R8_PLX(uvs, d) (g0 * (uvs).xy + float2(abs(d) * fs, 0) + (uvs).zw - pv * (d))
            float2 u0 = R8_PLX(_CxA, _R8A.z);
            half3 C = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(u0.x, 1 - u0.y))).rgb;
            half4 L;
            L = CM_VdG(CM_FIRE_TEX(_VdTex, R8_PLX(_CxB, _R8A.w)));   C = lerp(C, L.rgb, L.a);
            L = CM_VdG(CM_FIRE_TEX(_SwB, R8_PLX(_CxC, _R8B.x)));     C = lerp(C, L.rgb, L.a);
            L = CM_VdG(CM_FIRE_TEX(_RampTex, R8_PLX(_CxD, _R8B.y))); C = lerp(C, L.rgb, L.a);
            L = CM_VdG(CM_FIRE_TEX(_FrRamp, R8_PLX(_CxE, _R8B.z)));  C = lerp(C, L.rgb, L.a);
            L = CM_VdG(CM_FIRE_TEX(_FrMask, R8_PLX(_CxF, _R8B.w)));  C = lerp(C, L.rgb, L.a);
            #undef R8_PLX
            o = half4(CM_VdL(C), a);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
            return o;
        }
        if (_CxMode < 802.5)
        {
            // 802: RG-NOISE (batch 50 e548 / e626 / 045a): t0 diffuse (_MainTex), t1 ramp (_RampTex), t2 mask (_MaskTex), t3 noise (_VdTex .r), t4 perturb
            // (_PerturbTex). _CxA (prtscal, ptrbu, ptrbv, perturb), _CxB (noizscl, nozscrv, nizaddv, nintens), _CxC (difzscl, dfsscrv, dfsaddv,
            // maskscl), _CxD (mskscrv, mskaddv, frsnmin, frsnmax), _CxE modxcol, _CxF (tpscale, opacity), _CxH.x depdist (GW2 units)
            half sf = R8_SOFT(_CxH.x);
            if (sub == 2)
            {
                // 1891718 (045a; SrcAlpha / One, AlphaRef, fog black): T at uv2; a = ramp(|N.V|).r T.a soft; n = noise at uv1 + perturb(uv2 + t (ptrbu,
                // ptrbv)).rg perturb (raw, not x 2 - 1); rgb = 2 T lerp(nintens, 1, n) mask(uv0) modxcol
                half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(g2.x, 1 - g2.y)));
                half a = CM_TEX_CLAMP(_RampTex, float2(NVa, 1 - NVa)).r * T.a * sf;
                clip(a - _Cutoff);
                half n = CM_FIRE_TEX(_VdTex, g1 + CM_FIRE_TEX(_PerturbTex, g2 + t * _CxA.yz).rg * _CxA.w).r;
                half3 rgb = 2 * T.rgb * lerp(_CxB.w, 1, n) * CM_VdG(CM_FIRE_TEX(_MaskTex, g0)).rgb * _CxE.rgb;
                o = half4(CM_VdL(rgb), a);
                UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                return o;
            }
            half4 D, M;
            half n;
            if (sub == 1)
            {
                // 1998237 (e626): the taps triplanar in GW2 world units at tpscale (weights from the world normal: GW2 reads two normal registers,
                // UNPROVEN that both are the geometric one); x opacity
                float2 PT = R8_TRI(_PerturbTex, Pw, tw, _CxF.x, float2(_CxA.x + t * _CxA.y, _CxA.x + t * _CxA.z)).rg * 2 - 1;
                PT *= _CxA.w;
                n = R8_TRI(_VdTex, Pw, tw, _CxF.x, float2(_CxB.x, _CxB.x + t * _CxB.y + _CxB.z) + PT).r;
                D = CM_VdG(R8_TRI(_MainTex, Pw, tw, _CxF.x, float2(_CxC.x, _CxC.x + t * _CxC.y + _CxC.z) + PT));
                M = CM_VdG(CM_FIRE_TEX(_MaskTex, g0 * _CxC.w));
            }
            else
            {
                // 1998250 (e548; One / InvSrcAlpha, premultiplied, fog black on all four)
                float2 PT = (CM_FIRE_TEX(_PerturbTex, g1 * _CxA.x + t * _CxA.yz).rg * 2 - 1) * _CxA.w;
                n = CM_FIRE_TEX(_VdTex, g2 * _CxB.x + float2(0, t * _CxB.y + _CxB.z) + PT).r;
                float2 ud = g3 * _CxC.x + PT + float2(0, t * _CxC.y + _CxC.z);
                D = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ud.x, 1 - ud.y)));
                M = CM_VdG(CM_FIRE_TEX(_MaskTex, g0 * _CxC.w + PT + float2(0, t * _CxD.x + _CxD.y)));
            }
            half4 R = CM_Smooth01(saturate((CM_TEX_CLAMP(_RampTex, float2(NVa, 1 - NVa)) - _CxD.z) / max(_CxD.w - _CxD.z, 1e-4)));
            half4 w = D.a * R * M;
            half op = sub == 1 ? _CxF.y : 1;
            half3 rgb = 2 * lerp(_CxB.w, 1, n) * D.rgb * M.rgb * _CxE.rgb * w.rgb;
            o = half4(CM_VdL(rgb), w.r * w.a) * sf * op;
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
            return o;
        }
        if (_CxMode < 803.5)
        {
            // 803: 888308 (batch 50 6aa2; One / InvSrcColor, fog black): B = t2 (_VdTex) at uv0, C = t0 at uv1, M = t1 (_MaskTex) at uv2 .g, R = ramp t3
            // (_RampTex) by |N.V| .r; a = sat(2 B.a) R M opacity soft(depdist); rgb = (B + C) C.a a. _CxA (opacity, depdist)
            half4 B = CM_VdG(CM_FIRE_TEX(_VdTex, g0));
            half4 C = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(g1.x, 1 - g1.y)));
            half a = saturate(2 * B.a) * CM_TEX_CLAMP(_RampTex, float2(NVa, 1 - NVa)).r * CM_FIRE_TEX(_MaskTex, g2).g * _CxA.x * R8_SOFT(_CxA.y);
            o = half4(CM_VdL((B.rgb + C.rgb) * C.a) * a, a);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
            return o;
        }
        if (_CxMode < 804.5)
        {
            // 804: 1820427 (batch 50 75a6; One / InvSrcAlpha, alpha 0 -> additive): k = sstep(|N.V|; falloff) soft(depdist); two dual-scrolled distortions
            // of t1 (_VdTex) by "driver" (a clip-driven clock: _Time.y x _R8A.x here, UNPROVEN); B = t0 (.r weight, .g mask, raw); v = (t2(uv0 + B.r d1).r +
            // t2(uv0 + B.r d2).r) B.g (_MaskTex); out (v k vc tint.rgb tint.w, 0), fog black. _CxA.._CxD uva..uvd, _CxE (falloff.xy, distamt, dstamts),
            // _CxF tint, _CxH.x depdist
            float dr = t * _R8A.x;
            #define R8_S(u) (g0 * (u).xy + frac(dr * (u).zw))
            float d1 = ((2 * CM_FIRE_TEX(_VdTex, R8_S(_CxA)).r - 1) + (2 * CM_FIRE_TEX(_VdTex, R8_S(_CxB)).g - 1)) * _CxE.z;
            float d2 = ((2 * CM_FIRE_TEX(_VdTex, R8_S(_CxC)).g - 1) + (2 * CM_FIRE_TEX(_VdTex, R8_S(_CxD)).r - 1)) * _CxE.w;
            #undef R8_S
            half4 B = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy));
            half v = (CM_FIRE_TEX(_MaskTex, g0 + B.r * d1).r + CM_FIRE_TEX(_MaskTex, g0 + B.r * d2).r) * B.g;
            half k = R8MSStep(NVa, _CxE.x, _CxE.y) * R8_SOFT(_CxH.x);
            o = half4(CM_VdL(v * k * vcG.rgb * _CxF.rgb * _CxF.w), 0);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
            return o;
        }
        if (_CxMode < 805.5)
        {
            // 805: 3005983 (batch 50 511d; SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour): fn = sstep(camera distance; fadenea, fadeclo) (v1.x
            // UNPROVEN), soft(deptfad); P = perturb (t1 _PerturbTex) at uv1 norscal + 0.05 t (disscrx, disscry); uC = lerp(uvcut.xz, uvcut.yw, uv0);
            // B = t0(uC + 0.05 distpow P), A = t0(uC + 0.05 distpow dispow P); col = lerp(difncol, difcol, TimeOfDay) (_R8A.x, 1 = day: no global
            // TimeOfDay in Unity); a = fn s B.a col.a; rgb = 2 lerp(B, A, A.a) col. _CxA uvcut, _CxB (norscal, disscrx, disscry, distpow),
            // _CxC difcol, _CxD difncol, _CxE (dispow, fadenea, fadeclo, deptfad)
            float2 P = CM_FIRE_TEX(_PerturbTex, g1 * _CxB.x + 0.05 * t * _CxB.yz).rg * 2 - 1;
            float2 uC = lerp(_CxA.xz, _CxA.yw, g0);
            float2 uB = uC + P * 0.05 * _CxB.w, uA = uC + P * 0.05 * _CxB.w * _CxE.x;
            half4 B = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(uB.x, 1 - uB.y)));
            half4 A = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(uA.x, 1 - uA.y)));
            half4 col = lerp(_CxD, _CxC, saturate(_R8A.x));
            half a = R8MSStep(camDist, _CxE.y, _CxE.z) * R8_SOFT(_CxE.w) * B.a * col.a;
            clip(a - _Cutoff);
            o = half4(CM_VdL(2 * lerp(B.rgb, A.rgb, A.a) * col.rgb), a);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
            return o;
        }
        if (_CxMode < 806.5)
        {
            // 806: 2292522 (batch 50 f330; SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour): a flowing portal. f = sstep(|N.V|; 0.2, 0.6)
            // smooth01(sat(tinta.w / 0.75)); h = v0.z (the camera distance here, UNPROVEN); W = warp t1 (_PerturbTex); F from flow t5 (_VdTex); D = shape
            // t0 at (uv0 - 0.5) open + 0.05 F + 0.5; H = detail t3 (_MaskTex) at the flow t2 (_FlowTex) warp; mix = noise t4 (_SwB) + 0.3 (H.r - 0.5) +
            // 0.6 (2 D.b - 1) (unclamped); rgb = lerp(tintb, tinta, mix). _CxA tinta, _CxB tintb, _CxC flowspd, _CxD (flowspb.xy, open, depthfa)
            half f = R8MSStep(NVa, 0.2, 0.6) * CM_Smooth01(saturate(_CxA.w / 0.75));
            half a0 = f * R8_SOFT(_CxD.w) * CM_Smooth01(saturate((camDist - 50) / 350));
            float2 W = CM_FIRE_TEX(_PerturbTex, g0).rg * 2 - 1;
            float2 F1 = CM_FIRE_TEX(_VdTex, W * float2(1, 0.4) + frac(t * _CxD.xy)).rg * 2 - 1;
            float2 uA = W * float2(2, 0.5) + frac(t * _CxC.xy), uBt = W * float2(1, 0.1) + frac(t * _CxC.zw);
            float2 F = 0.6 * F1 + 0.6 * (CM_FIRE_TEX(_VdTex, uA).rg * 2 - 1);
            float2 ud = (g0 - 0.5) * _CxD.z + 0.05 * F + 0.5;
            half3 D = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ud.x, 1 - ud.y))).rgb;
            half m = D.g * (1 - D.r);
            half2 H = CM_FIRE_TEX(_MaskTex, (CM_FIRE_TEX(_FlowTex, uA).rg * 2 - 1) * 0.7 + uBt).rg;
            half a = m * lerp(H.g, 1, 0.95 * m * _CxA.w) * a0;
            clip(a - _Cutoff);
            half mx = CM_FIRE_TEX(_SwB, g0 + F).r + 0.3 * (H.r - 0.5) + 0.6 * (2 * D.b - 1);
            o = half4(CM_VdL(max(lerp(_CxB.rgb, _CxA.rgb, mx), 0)), a);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
            return o;
        }
    }
    // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner, GW2Core.cginc)
    if (_CxMode < 813.5)
    {
        if (_CxMode < 807.5)
        {
            // 807: 3707750 (batch 50 4be3; SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour): census mode 27's ice (2999483) with its colour constants
            // rgb = E _R8A.rgb + kx _R8B.rgb (0.5, 0.5, 0.8) / (0.02, 0.02, 0.25) in place of (0.95, 1.1, 1.2) / (0.2, 0.4, 0.6); the probe stands in for
            // GW2's cube. _CxA uva, _CxB uvb, _CxC uvc, _CxH.x depth
            float3 n1 = UnpackNormal(CM_FIRE_TEX(_BumpMap, g0 * _CxA.xy + frac(t * _CxA.zw)));
            float3 n2 = UnpackNormal(CM_FIRE_TEX(_BumpMap, g0 * _CxB.xy + frac(t * _CxB.zw)));
            float3 nt = normalize(n1 + n2);
            float3 N1 = normalize(nt.x * Tt + nt.y * Bt + nt.z * Nw);
            half4 M = CM_FIRE_TEX(_MaskTex, g0 * _CxC.xy + frac(t * _CxC.zw));
            float3 N2 = lerp(N1, Nw, 0.4 * M.r);
            half f = abs(dot(N1, Vw));
            half kx = CM_Smooth01(saturate((1 - f) / 0.9)), ky = CM_Smooth01(saturate((2 - f) / 1.3)), kz = CM_Smooth01(saturate((f - 0.1) / 0.4));
            half3 rgb = R8Probe(reflect(-Vw, N2), 0) * _R8A.rgb + kx * _R8B.rgb;
            half a = ky * kz * R8_SOFT(_CxH.x) * M.a * 0.5 * (rgb.r + 1);
            clip(a - _Cutoff);
            o = half4(CM_VdL(rgb), a);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
            return o;
        }
        if (_CxMode < 808.5)
        {
            // 808: 2563815 / 2602174 (batch 51 B51-TRILAYER; SrcAlpha / One, AlphaRef, fog black): A = t0 at uv2, B = t1 (_VdTex) at uv1, C = t2 (_SwB) at
            // uv0, R = ramp t3 (_RampTex) by |N.V| .r; al = lerp(C.a, lerp(B.a, A.a, A.a), B.a); rgb = 2 (A difacol + B difbcol + C difccol);
            // a = al R ripanim; out (rgb ripanim, a). _CxA difacol, _CxB difbcol, _CxC difccol, _CxD.x ripanim (1: 2563815)
            half4 A = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(g2.x, 1 - g2.y)));
            half4 B = CM_VdG(CM_FIRE_TEX(_VdTex, g1));
            half4 C = CM_VdG(CM_FIRE_TEX(_SwB, g0));
            half al = lerp(C.a, lerp(B.a, A.a, A.a), B.a);
            half a = al * CM_TEX_CLAMP(_RampTex, float2(NVa, 1 - NVa)).r * _CxD.x;
            clip(a - _Cutoff);
            o = half4(CM_VdL(2 * (A.rgb * _CxA.rgb + B.rgb * _CxB.rgb + C.rgb * _CxC.rgb) * _CxD.x), a);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
            return o;
        }
        if (_CxMode < 809.5)
        {
            // 809: 2139942 (batch 51 B51-GLOWCM; SrcAlpha / One, AlphaRef, fog black): uv = uv1 + (perturb t2 (_PerturbTex) at uv0 x 2 - 1) difptrb;
            // a = sat((2 vc.a - 1 + mask t3 (_MaskTex .g)) sat(2 T.a)) (the vertex alpha dissolves); rgb = 4 G (t1 _VdTex) glowcm.rgb glowcm.w T vc.
            // _CxA glowcm, _CxB.x difptrb
            float2 uv = g1 + (CM_FIRE_TEX(_PerturbTex, g0).rg * 2 - 1) * _CxB.x;
            half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(uv.x, 1 - uv.y)));
            half a = saturate((2 * i.color.a - 1 + CM_FIRE_TEX(_MaskTex, uv).g) * saturate(2 * T.a));
            clip(a - _Cutoff);
            half3 G = CM_VdG(CM_FIRE_TEX(_VdTex, uv)).rgb;
            o = half4(CM_VdL(4 * G * _CxA.rgb * _CxA.w * T.rgb * vcG.rgb), a);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
            return o;
        }
        if (_CxMode < 810.5)
        {
            // 810: 1894451 (batch 51 1131; One / InvSrcColor, fog black): P = perturb t1 (_PerturbTex) at uv1, m = mask t2 (_MaskTex) at uv2 .r;
            // T = t0(uv0 + P difptrb m), K = mask(uv2 + P traptrb m).b; c = (2 T modxcol, T.a K opacity vc.a) ramp(|N.V|) (rgba, _RampTex);
            // out (c c.a, c.a). _CxA (difptrb, traptrb, opacity), _CxB modxcol
            float2 P = CM_FIRE_TEX(_PerturbTex, g1).rg * 2 - 1;
            half m = CM_FIRE_TEX(_MaskTex, g2).r;
            float2 ut = g0 + P * _CxA.x * m;
            half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ut.x, 1 - ut.y)));
            half K = CM_FIRE_TEX(_MaskTex, g2 + P * _CxA.y * m).b;
            half4 c = half4(2 * T.rgb * _CxB.rgb, T.a * K * _CxA.z * i.color.a) * CM_VdG(CM_TEX_CLAMP(_RampTex, float2(NVa, 1 - NVa)));
            o = half4(CM_VdL(c.rgb) * c.a, c.a);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
            return o;
        }
        if (_CxMode < 811.5)
        {
            // 811: 2591885 / 3373905 / 2591887 (batch 51 B51-b; opaque, unlit): c = 2 t0(uv1 + (perturb t1 (_PerturbTex) at uv0 x 2 - 1) perturb) tint
            // +- ramp t2 (_RampTex) by |N.V| edge (2591887 subtracts: _CxB.w -1); fog to colour x fogamt. _CxA tint, _CxB (edge.rgb, sign),
            // _CxC (perturb, fogamt)
            float2 u = g1 + (CM_FIRE_TEX(_PerturbTex, g0).rg * 2 - 1) * _CxC.x;
            half3 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(u.x, 1 - u.y))).rgb;
            half3 c = 2 * T * _CxA.rgb + _CxB.w * CM_VdG(CM_TEX_CLAMP(_RampTex, float2(NVa, 1 - NVa))).rgb * _CxB.rgb;
            o = half4(CM_VdL(max(c, 0)), 1);
            half4 fo = o;
            UNITY_APPLY_FOG_COLOR(i.fogCoord, fo, fogColor);
            o.rgb = lerp(o.rgb, fo.rgb, saturate(_CxC.y));
            return o;
        }
        if (_CxMode < 812.5)
        {
            // 812: 3769094 / 757102 (batch 51 781b / eefd): C = t0(uv1 + (perturb t2 (_PerturbTex) at uv0 x 2 - 1) perturb); a = sat(2 C.a) emblcol.w,
            // AlphaRef; rgb = 2 C emblcol; fog to colour (3769094) or black (757102: _AdditiveFog). _CxA emblcol, _CxB.x perturb
            float2 u = g1 + (CM_FIRE_TEX(_PerturbTex, g0).rg * 2 - 1) * _CxB.x;
            half4 C = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(u.x, 1 - u.y)));
            half a = saturate(2 * C.a) * _CxA.w;
            clip(a - _Cutoff);
            o = half4(CM_VdL(2 * C.rgb * _CxA.rgb), a);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
            return o;
        }
        if (_CxMode < 813.5)
        {
            // 813: 3707440 / 3699261 (batch 51 B51-SEETHRU, batch 54 a3eb; opaque, unlit, fog to colour): N = rebuild(t1 (_VdTex) at uv0 normuv.xy +
            // frac(t normuv.zw)); e = sstep(|V.N|; edgectr.xy) with V the tangent view (UNPROVEN); S = see-through t2 (_SwB) at s seertil.xy + t seertil.zw
            // + prtbamt (perturb t3 (_PerturbTex) at s perttil.xy + t perttil.zw x 2 - 1), s = GW2's v2.xy (uv1 here, UNPROVEN); out lerp(S, edgecol, e)
            // + 0.001 t0. _CxA normuv, _CxB seertil, _CxC perttil, _CxD edgecol, _CxE (edgectr.xy, prtbamt)
            float3 N = R8Rebuild(CM_FIRE_TEX(_VdTex, g0 * _CxA.xy + frac(t * _CxA.zw)).rg);
            half e = R8MSStep(abs(dot(Vts, N)), _CxE.x, _CxE.y);
            float2 s = g1;
            float2 pp = CM_FIRE_TEX(_PerturbTex, s * _CxC.xy + t * _CxC.zw).rg * 2 - 1;
            half3 S = CM_VdG(CM_FIRE_TEX(_SwB, s * _CxB.xy + t * _CxB.zw + _CxE.z * pp)).rgb;
            half3 base = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy)).rgb;
            o = half4(CM_VdL(lerp(S, _CxD.rgb, e) + 0.001 * base), 1);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
            return o;
        }
    }
    // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner, GW2Core.cginc)
    if (_CxMode < 821.5)
    {
        if (_CxMode < 814.5)
        {
            // 814: 1110394 / 1194745 (reverse-subtract) / 1195550 (batch 52 B52-TRISCROLL; One / One, fog black): pr = triplanar perturb (t1 _PerturbTex)
            // at P 0.02 sclspd.y + (0, t sclspd.w); C = triplanar t0 at P 0.02 sclspd.x + (0.1 pr.x, 0.1 pr.y + t sclspd.z); k = max(1 - smooth01(sat((N.V
            // - 1) / (pr.x - 1))), 0); hz = sstep(the height above modlpos; fadeh.xy); out (C k hz opacity, 0); 1195550 (_CxB.w 1): rgb x mask t2
            // (_MaskTex) at uv0, alpha mask.a. _CxA sclspd, _CxB (fadeh.xy, opacity, mode)
            float2 pr = R8_TRI(_PerturbTex, Pw, tw, 0.02 * _CxA.y, float2(0, t * _CxA.w)).rg;
            half3 C = CM_VdG(R8_TRI(_MainTex, Pw, tw, 0.02 * _CxA.x, float2(0.1 * pr.x, 0.1 * pr.y + t * _CxA.z))).rgb;
            float dpr = pr.x - 1;
            half k = max(1 - CM_Smooth01(saturate(abs(dpr) > 1e-5 ? (dot(Nw, Vw) - 1) / dpr : 1)), 0);
            half hz = R8MSStep(-(Pw.z - Og.z), _CxB.x, _CxB.y);
            half3 rgb = C * k * hz * _CxB.z;
            half al = 0;
            if (_CxB.w > 0.5) { half4 M = CM_VdG(CM_FIRE_TEX(_MaskTex, g0)); rgb *= M.rgb; al = M.a; }
            o = half4(CM_VdL(rgb), al);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
            return o;
        }
        if (_CxMode < 815.5)
        {
            // 815: 1944653 (batch 52 B52-BAND; One / InvSrcAlpha, fog black on all four): y = noise t0 at uv0 pscale + t (fscollu, fscollv) .r perturb -
            // perturb / 2 + v; e = min(y, 1 - y); b = min(|2 e (1 + 0.01 thick)|^20, 1), b2 = b < 1 ? b : 0; Rp = ramp t1 (_RampTex) by |N.V| x vc.a;
            // out (b vc Rp, b2 Rp.r). _CxA (pscale, fscollu, fscollv, perturb), _CxB.x thick
            half nn = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(g0.x * _CxA.x + t * _CxA.y, 1 - (g0.y * _CxA.x + t * _CxA.z)))).r;
            float y = nn * _CxA.w - _CxA.w / 2 + g0.y;
            float e = min(y, 1 - y);
            half b = min(pow(abs(2 * e * (1 + 0.01 * _CxB.x)), 20), 1);
            half b2 = b < 1 ? b : 0;
            half3 Rp = CM_VdG(CM_TEX_CLAMP(_RampTex, float2(NVa, 1 - NVa))).rgb * i.color.a;
            o = half4(CM_VdL(b * vcG.rgb * Rp), b2 * Rp.r);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
            return o;
        }
        if (_CxMode < 816.5)
        {
            // 816: 1710581 (batch 53 B53-ZOOMFLOW; One / One, alpha 0, fog black): uvs = uv0 gloscl + perturb (t2 _PerturbTex at uvs pscale x 2 - 1);
            // O = goffset gloscl; two zoom phases of the glow t0 about O cross-faded (flow-map style); M = mask t1 (_MaskTex); rgb = (4 G M.rgb + M.a
            // glocol (0.3 |Time.z| + 0.3)) v1.w (the vertex alpha here, UNPROVEN; Time.z read as sin t). _CxA (gloscl.xy, goffset.xy), _CxB (gloscrl,
            // perturb, pscale), _CxC glocol
            float2 uvs = g0 * _CxA.xy;
            uvs += _CxB.y * (CM_FIRE_TEX(_PerturbTex, uvs * _CxB.z).rg * 2 - 1);
            float2 O = _CxA.zw * _CxA.xy, dl = O - uvs;
            float fA = frac(t * _CxB.x), fB = frac(t * _CxB.x + 0.5);
            float2 ua = dl * (fA + 0.75) + O, ub = dl * (fB + 0.75) + O;
            half3 A = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ua.x, 1 - ua.y))).rgb, B = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ub.x, 1 - ub.y))).rgb;
            half3 G = lerp(B, A, abs(2 * fB - 1));
            half4 M = CM_VdG(CM_FIRE_TEX(_MaskTex, g0));
            o = half4(CM_VdL((4 * G * M.rgb + M.a * _CxC.rgb * (0.3 * abs(sin(t)) + 0.3)) * i.color.a), 0);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
            return o;
        }
        if (_CxMode < 817.5)
        {
            // 817: 1302463 / 1451381 / 1634402 (batch 53 B53-HIDE sets 0 / 1 / 2, _R8Sub; opaque, unlit, no fog): clip lerp(sat(2 mask.a), K, hidepr) < 0.5
            // (t2 _MaskTex); D2 = triplanar distortion (t1 _PerturbTex .rg) at P k1 + (o1x, t o1y); n = the noise t0 .r at k2 (-P.y, -P.z) / (-P.x, -P.z)
            // / (-P.x, P.y) + s2 D2 + (0, t o2y); col = (n A + B) s + C; rim = smooth01(sat(1 - (N.V) / D2.x)); rgb = col + rim R (the per-set
            // literals, gamma). _CxA.x hidepr
            float K, k1, o1x, o1y, s2, o2y, k2, sc;
            float3 A, Bc, C, R;
            if (sub == 0) { K = 1; k1 = 0.015; o1x = 3; o1y = -0.15; s2 = 0.1; o2y = -0.4; k2 = 0.04; sc = 1.2;
                A = float3(0.145098, 0.525490, 1); Bc = float3(-0.447059, -0.282353, -0.282353); C = float3(0.447059, 0.282353, 0.282353); R = float3(0.390588, 0.729412, 0.738823); }
            else if (sub == 1) { K = 2; k1 = -0.04; o1x = 2; o1y = -0.02; s2 = 0.05; o2y = -0.06; k2 = 0.002; sc = 1.5;
                A = float3(-0.694118, 0.015686, 0.227451); Bc = float3(0.494118, -0.360784, -0.411765); C = float3(0.305882, 0.396078, 0.447059); R = float3(1.5, 0.982353, 0); }
            else { K = 2; k1 = -0.024; o1x = 2; o1y = -0.02; s2 = 0.05; o2y = -0.06; k2 = 0.002; sc = 1.5;
                A = float3(-0.337255, -0.670588, -0.588235); Bc = float3(-0.054902, 0.313725, 0.349019); C = float3(0.858824, 0.576471, 0.576471); R = float3(0.005882, 0.652941, 1.252941); }
            half mA = saturate(2 * CM_FIRE_TEX(_MaskTex, g0).a);
            clip(lerp(mA, K, _CxA.x) - 0.5);
            float2 D2 = R8_TRI(_PerturbTex, Pw, tw, k1, float2(o1x, t * o1y)).rg;
            float2 o2 = s2 * D2 + float2(0, t * o2y);
            half n = CM_FIRE_TEX(_MainTex, k2 * float2(-Pw.y, -Pw.z) + o2).r * tw.x + CM_FIRE_TEX(_MainTex, k2 * float2(-Pw.x, -Pw.z) + o2).r * tw.y
                   + CM_FIRE_TEX(_MainTex, k2 * float2(-Pw.x, Pw.y) + o2).r * tw.z;
            if (!IsGammaSpace()) n = LinearToGammaSpace(n.xxx).x;                                   // the noise (sRGB import) read as data
            half3 col = (n * A + Bc) * sc + C;
            half rim = CM_Smooth01(saturate(1 - dot(Nw, Vw) / max(D2.x, 1e-4)));
            return half4(CM_VdL(max(col + rim * R, 0)), 1);
        }
        if (_CxMode < 818.5)
        {
            // 818: 1465262 (batch 54 B54-BANDRAMP; SrcAlpha / One, AlphaRef, fog black): two bands sweep T.g (period 1 / 0.264045 s), mixed by t2 (_MaskTex)
            // at uv1 .r; c = smooth01(sat((T - min) / (max - min))) + k; R = the ramp t3 (_RampTex) at (c.r, c.g); out (c R soft20, R.a). Literal
            // transcription (intent UNPROVEN). _CxA min, _CxB max
            half3 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy)).rgb;
            float s = frac(0.264045 * t + 0.5), s2 = frac(0.264045 * t);
            #define R8_BB(o_) (frac(CM_Smooth01(saturate((T.g - (1.337078 - (o_))) * -5.933346))) + frac(CM_Smooth01(saturate((T.g - (1 - (o_))) * 5.933345))))
            half k1 = 4 * s * (1 - s) * R8_BB(s), k2 = (9 + s2) * (1 - s2) * R8_BB(s2);
            #undef R8_BB
            half k = CM_FIRE_TEX(_MaskTex, g1).r * (k1 - k2) + k2;
            half3 c = CM_Smooth01(saturate((T - _CxA.rgb) / max(_CxB.rgb - _CxA.rgb, 1e-4))) + k;
            half4 R = CM_VdG(CM_FIRE_TEX(_RampTex, c.rg));
            clip(R.a - _Cutoff);
            o = half4(CM_VdL(c * R.rgb) * R8_SOFT(20), R.a);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
            return o;
        }
        if (_CxMode < 819.5)
        {
            // 819: 1730276 (batch 54 5488; DstColor / SrcColor 2x multiply, fog to grey): c = 0.5 + ramp(|N.V|).r (T - 0.5) (_RampTex); out (lerp(c modfade,
            // 0.5, fog), 0.5 modfade). _CxA.x modfade
            half r = CM_TEX_CLAMP(_RampTex, float2(NVa, 1 - NVa)).r;
            half3 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy)).rgb;
            half4 c = half4((0.5 + r * (T - 0.5)) * _CxA.x, 0.5 * _CxA.x);
            #if !defined(UNITY_COLORSPACE_GAMMA)
                c.rgb = 0.5 * pow(max(2 * c.rgb, 0), 2.2);
            #endif
            UNITY_APPLY_FOG_COLOR(i.fogCoord, c, fixed4(0.5, 0.5, 0.5, 0.5));
            return c;
        }
        if (_CxMode < 820.5)
        {
            // 820: 499158 (batch 54 3ec7; DstColor / Zero multiply, fog to white): c = T + sat(z - modlpos.z) (GW2 z down: 1 a unit below the origin);
            // out (lerp(c, 1, fog), c.a)
            half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy));
            half4 c = T + saturate(Pw.z - Og.z);
            c.rgb = CM_VdL(saturate(c.rgb));
            UNITY_APPLY_FOG_COLOR(i.fogCoord, c, fixed4(1, 1, 1, 1));
            return c;
        }
        if (_CxMode < 821.5)
        {
            // 821: 3676069 / 3676068 (batch 54 B54-MATCAP; opaque, unlit, fog to colour; 3676068 clips sat(2 base.a) < 0.5: _CxA.x 1): d = modlpos - the
            // pixel in view space (GW2 units); P = perturb t1 (_PerturbTex .rgb) at 0.015 d + t (0.025, 0.1); env = the probe at P + v1 (the world normal
            // here, UNPROVEN); X = P + lerp(Nv, t2 (_VdTex) x 2 - 1, 0.05) (view space); M = the matcap t0 at 0.4 reflect(-V, X).xy (literal, no + 0.5);
            // rgb = M.r (0.3 + 0.7 env) + M.g + 0.01 base (t3 _SwB)
            half4 base = CM_VdG(CM_FIRE_TEX(_SwB, g0));
            if (_CxA.x > 0.5) clip(saturate(2 * base.a) - 0.5);
            float2 d = mul((float3x3)UNITY_MATRIX_V, Ow - i.worldPos).xy / us;
            float3 P = CM_FIRE_TEX(_PerturbTex, 0.015 * d + t * float2(0.025, 0.1)).rgb;
            half env = R8Probe(normalize(P + Nw), 0).r;
            float3 Nv = mul((float3x3)UNITY_MATRIX_V, Nw), Vv = mul((float3x3)UNITY_MATRIX_V, Vw);
            float3 X = P + lerp(Nv, CM_FIRE_TEX(_VdTex, g0).rgb * 2 - 1, 0.05);
            float2 uv = 0.4 * reflect(-Vv, X).xy;
            half2 M = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(uv.x, 1 - uv.y))).rg;
            o = half4(CM_VdL(M.r * (0.3 + 0.7 * env) + M.g + 0.01 * base.rgb), 1);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
            return o;
        }
    }
    // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner, GW2Core.cginc)
    if (_CxMode < 828.5)
    {
        if (_CxMode < 822.5)
        {
            // 822: 1601612 (batch 55 B55-REPFLOW; premultiplied, One / InvSrcAlpha UNPROVEN, fog black): o = triplanar flow (t2 _FlowTex .rg) at P 0.007961 +
            // (0, 0.109223 t), + (0, -0.5 t); Col = triplanar t1 (_SwB) at P 0.04 + o; r = max(1 - |V.N|^0.6, 0); rgb = Col (2 D repcolr.w + r repcolr);
            // a = sat(2 D.a) soft17 flicker hf repfade, hf = smooth01(sat((|P.z| - 1) / 23)) with P.z the height above modlpos (UNPROVEN: model z).
            // P = GW2 world (UNPROVEN world vs model). _CxA repcolr, _CxB.x repfade
            float2 fo = R8_TRI(_FlowTex, Pw, tw, 0.007961, float2(0, 0.109223 * t)).rg + float2(0, -0.5 * t);
            half3 Col = CM_VdG(R8_TRI(_SwB, Pw, tw, 0.04, fo)).rgb;
            half r = max(1 - pow(max(NVa, 1e-5), 0.6), 0);
            half4 D = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy));
            half3 rgb = Col * (2 * D.rgb * _CxA.w + r * _CxA.rgb);
            half hf = CM_Smooth01(saturate((abs(Pw.z - Og.z) - 1) / 23));
            half a = saturate(2 * D.a) * R8_SOFT(17) * R8Flicker(t) * hf * _CxB.x;
            o = half4(CM_VdL(rgb) * a, a);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
            return o;
        }
        if (_CxMode < 823.5)
        {
            // 823: 2139024 (batch 55 B55-REPRIM; SrcAlpha / InvSrcAlpha UNPROVEN, AlphaRef, fog to colour): a = soft17 sat(2 t0.a) repfade; N = the normal
            // map t1 (_BumpMap) in the tangent frame; f = (1 - sat(V.N))^0.8, k = min(smooth01(sat((f - 0.533915) 6.450032)), 1); rgb = lerp(repcolr,
            // sat(repcolr + 0.2), k). _CxA repcolr, _CxB.x repfade
            half4 T = UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy);
            half a = R8_SOFT(17) * saturate(2 * T.a) * _CxB.x;
            clip(a - _Cutoff);
            float3 nt = UnpackNormal(CM_FIRE_TEX(_BumpMap, g0));
            float3 N = normalize(nt.x * Tt + nt.y * Bt + nt.z * Nw);
            half f = pow(max(1 - saturate(dot(Vw, N)), 1e-5), 0.8);
            half k = min(CM_Smooth01(saturate((f - 0.533915) * 6.450032)), 1);
            o = half4(CM_VdL(lerp(_CxA.rgb, saturate(_CxA.rgb + 0.2), k)), a);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
            return o;
        }
        if (_CxMode < 824.5)
        {
            // 824: 1676968 (batch 55 d8de; AlphaRef, fog to colour): rgb = T + G (1 - min(50 |frac(x) - frac(t speed)|, 1)), x = normalize(v1).(1, 1, 1)
            // sparkly + G.a, G = t1 (_VdTex) at uv1, v1 = the view vector in GW2 axes here (UNPROVEN: view or normal); a = T.a. _CxA (sparkly, speed)
            half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy));
            clip(T.a - _Cutoff);
            half4 G = CM_VdG(CM_FIRE_TEX(_VdTex, g1));
            float3 vg = float3(Vw.x, Vw.z, -Vw.y);
            float x = dot(vg, float3(1, 1, 1)) * _CxA.x + G.a;
            half f = 1 - min(abs(frac(x) - frac(t * _CxA.y)) * 50, 1);
            o = half4(CM_VdL(T.rgb + G.rgb * f), T.a);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
            return o;
        }
        if (_CxMode < 825.5)
        {
            // 825: 3705383 (batch 55 44fa; AlphaRef, fog to colour): n = (t1 (_VdTex, raw) at uv1 uvscrol.xy + t uvscrol.zw x 2 - 1) t2 (_MaskTex) +
            // (0, 0, 1); f = smooth01(min((|n^.(0.57735, 0.57735, 0.57735)| + 1) 0.833333, 1)); out T f. _CxA uvscrol
            float3 n = (CM_FIRE_TEX(_VdTex, g1 * _CxA.xy + t * _CxA.zw).rgb * 2 - 1) * CM_FIRE_TEX(_MaskTex, g0).rgb + float3(0, 0, 1);
            half f = CM_Smooth01(min((abs(dot(normalize(n), float3(0.57735, 0.57735, 0.57735))) + 1) * 0.833333, 1));
            half4 T = UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy) * f;
            clip(T.a - _Cutoff);
            o = T;
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
            return o;
        }
        if (_CxMode < 826.5)
        {
            // 826: 633419 / 633418 (batch 54 6481 / 551a; opaque, unlit, fog to colour; 633418 clips sat(2 T.a) < 0.5: _CxB.x 1): rgb = lerp(2 T modxcol, T,
            // round(sat(TimeOfDay))) (_R8A.x; no Unity TimeOfDay: 1 = day). _CxA modxcol
            half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy));
            if (_CxB.x > 0.5) clip(saturate(2 * T.a) - 0.5);
            o = half4(CM_VdL(lerp(2 * T.rgb * _CxA.rgb, T.rgb, round(saturate(_R8A.x)))), 1);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
            return o;
        }
        if (_CxMode < 827.5)
        {
            // 827: 19939's rim glow forms (batches 50 / 53; One / InvSrcColor, fog black): rim = max(1 - |N.V|^0.6, 0); c = rim ghotint + 2 T ghotint.w;
            // a = sat(2 T.a) soft17 flicker x [dfade]. _R8Sub 0 218313 / 1 218322: + the glow layer G = sat(mask t2 (_MaskTex) .rg + gloover), P =
            // perturb t3 (_PerturbTex) at uv1, L = glow t1 (_VdTex) at uv0 + P G.g gloptrb, x glofade G.r; c += 2 L (1 - c); 0 x dfade, 1 x 57320's
            // height fade (not ported: 1). 2 591744: no layer, x (1 - smooth01(sat(camera distance / 30000))) (its compiled distance fog).
            // _CxA ghotint, _CxB (gloover, gloptrb, glofade, dfade)
            half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy));
            half rim = max(1 - pow(max(NVa, 1e-5), 0.6), 0);
            half3 c = rim * _CxA.rgb + 2 * T.rgb * _CxA.w;
            half a = saturate(2 * T.a) * R8_SOFT(17) * R8Flicker(t);
            if (sub <= 1)
            {
                half2 G = saturate(CM_FIRE_TEX(_MaskTex, g0).rg + _CxB.x);
                float2 P = CM_FIRE_TEX(_PerturbTex, g1).rg * 2 - 1;
                half3 L = CM_VdG(CM_FIRE_TEX(_VdTex, g0 + P * G.g * _CxB.y)).rgb * _CxB.z * G.r;
                c = c + 2 * L * (1 - c);
                if (sub == 0) a *= _CxB.w;
            }
            o = half4(CM_VdL(max(c, 0)) * a, a);
            if (sub == 2) o *= 1 - CM_Smooth01(saturate(camDist / 30000));
            else { UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0)); }   // braces: the fog macro is two statements on PC (fxc: unbound variable)
            return o;
        }
        if (_CxMode < 828.5)
        {
            // 828: 3705369 / 3705368 (batch 52 B52-UPTINT; opaque, unlit; 3705368 clips sat(2 D.a) < 0.5: _CxA.z 1): N = the normal map (t1 _BumpMap) in the
            // tangent frame; up = GW2's -N.z (Unity's N.y); s = sstep(up; lghtrng.xy); out D s fxtint, fogged by Unity's fog (GW2 lerps to a CONSTANT
            // `fog` uniform: UNPROVEN where it is set). _CxA (lghtrng.xy, clip), _CxB fxtint
            half4 D = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy));
            if (_CxA.z > 0.5) clip(saturate(2 * D.a) - 0.5);
            float3 nt = UnpackNormal(CM_FIRE_TEX(_BumpMap, g0));
            float3 N = normalize(nt.x * Tt + nt.y * Bt + nt.z * Nw);
            half s = R8MSStep(N.y, _CxA.x, _CxA.y);
            o = half4(CM_VdL(D.rgb * s * _CxB.rgb), 1);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
            return o;
        }
    }
    // CENSUS-R8-NEXT
    #undef R8_SOFT
    return o;
}

#endif // CASTLEMIST_GW2_CENSUS_R8_INCLUDED
