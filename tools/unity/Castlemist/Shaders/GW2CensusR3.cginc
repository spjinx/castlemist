// castlemist: AMAT census round r3 (batches 21-25; amat_census/read/batch_NN.md, ps read 2026-11-07), the Castlemist/GW2 side.
// Included by GW2Core.cginc just before fragBaseInner; reached from two hooks there:
//   the census mesh block (_UseCensusFx): _CxMode 300-399 -> CensusR3Mesh
//   the volume decal block (_UseVolDecal): _VdMode 300-399 -> CensusR3VolDecal
// No texture property or keyword of its own: every mode reads the existing slots and _CxA.._CxH / _Vd* constants (CastlemistCensusR3.cs
// names each). GW2 maths in gamma, the colour converted at the end. ModelColor (MC) is _CxH: (0.5, 0.5, 0.5, 1) at rest, so 2 MC.rgb = 1
// (the map props' neutral 0x80, PropColors.cs); its runtime value on effects is UNPROVEN (batch 22 / 23 specs).
// Everything a spec could not prove is marked UNPROVEN.

#ifndef CASTLEMIST_GW2_CENSUS_R3
#define CASTLEMIST_GW2_CENSUS_R3

// shared:dye-forms (owner r4). The dye of the r3 voldecals (batch 24: 2306713 / 1932984 sequential, 2565294 / 2659968 sum) is not built
// here; this stand-in leaves the colour undyed until r4's CM_DyeSeq / sum forms are wired in (mask = the dye mask texel).
// Census merge 2026-11-08: wired to the shared dye body (GW2Core CM_DyeG = r4's CM_R4DyeG; rows bound in CensusR3Mesh): 302 / 303
// the sequential form, 304 / 305 the sum ("CM_Dye" in the spec, without GW2Core CM_Dye's saturate). Identity rows leave it undyed.
half3 CensusR3DyeStub(half3 c, half4 mask) { return CM_DyeG(c, mask, _VdMode < 303.5, 1); }

half CensusR3Lum(half3 c) { return dot(c, half3(0.3, 0.59, 0.11)); }

// GW2's tangent-space view vector (x, y in GW2 uv: v down); UNPROVEN sign of y (the mesh tangent frame, mirrored UVs not handled)
float2 CensusR3ViewTS(v2f i, float3 Vw)
{
    float3 wt = i.worldTangent.xyz;
    if (dot(wt, wt) < 1e-8) return 0;
    wt = normalize(wt);
    float3 wn = normalize(i.worldNormal);
    float3 wb = cross(wn, wt) * (i.worldTangent.w < 0 ? -1.0 : 1.0);
    return float2(dot(Vw, wt), -dot(Vw, wb));
}

half CensusR3Soft(float dGap, float d) { return d > 0 ? CM_Smooth01(saturate(dGap / d)) : 1; }

// The census r3 mesh effects (_CxMode 300+), unlit.
half4 CensusR3Mesh(v2f i, fixed4 fogColor)
{
    float t = _Time.y;
    float us = max(_UnityScale, 1e-6);
    float2 g0 = CM_FireG(i.uv01.xy), g1 = CM_FireG(i.uv01.zw), g2 = CM_FireG(i.uv23.xy);
    float sceneD = -1;
    if (_CameraDepthTexture_TexelSize.z > 16)
        sceneD = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE_PROJ(_CameraDepthTexture, UNITY_PROJ_COORD(i.screenPos)));
    float dGap = sceneD >= 0 ? (sceneD - i.screenPos.z) / us : 1e6;   // GW2 units between the pixel and the scene behind
    float3 Nw = normalize(i.worldNormal);
    float3 Vw = normalize(_WorldSpaceCameraPos - i.worldPos);
    half4 MC = _CxH;
    half4 vc = i.color;   // a mesh's vertex colour as stored: GW2's (gamma) values
    half4 o = 0;
    // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner, GW2Core.cginc)
    if (_CxMode < 305.5)
    {
        if (_CxMode < 300.5)
        {
            // 300: 757435 (batch 22, SrcAlpha / One, fog to black): fx-parallax-layer (842652) with a second signed offset map.
            // uv = uv2 - Vts pardist + (t2(uv1).rg x 2 - 1) ptrbb + (t1(uv0).rg x 2 - 1) perturb; T = t0(uv); discard T.a < AlphaRef;
            // out (T.rgb opacity, T.a). The register -> uv set mapping (v1.xy uv2, v0.zw uv1, v0.xy uv0) is UNPROVEN.
            // t0 _MainTex, t1 _PerturbTex, t2 _FlowTex; _CxA = (pardist, perturb, ptrbb, opacity)
            float2 vt = CensusR3ViewTS(i, Vw);
            float2 p1 = CM_FIRE_TEX(_PerturbTex, g0).rg * 2 - 1;
            float2 p2 = CM_FIRE_TEX(_FlowTex, g1).rg * 2 - 1;
            float2 u = g2 - vt * _CxA.x + p2 * _CxA.z + p1 * _CxA.y;
            half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(u.x, 1 - u.y)));
            clip(T.a - _Cutoff);
            o = half4(CM_VdL(T.rgb * _CxA.w), T.a);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
            return o;
        }
        if (_CxMode < 301.5)
        {
            // 301: 75582 (_CxA.x 1: soft 17) / 89673 (0: no soft) (batch 22, One / InvSrcColor, fog to black): 19092's soft sprite on a mesh
            // with ModelColor for vc.rgb: a = T.a vc.a soft; out (2 T.rgb MC a, a)
            half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy));
            half a = T.a * vc.a * (_CxA.x > 0.5 ? CensusR3Soft(dGap, 17) : 1);
            o = half4(CM_VdL(2 * T.rgb * MC.rgb * a), a);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
            return o;
        }
        if (_CxMode < 302.5)
        {
            // 302: 1955465 (batch 22, SrcAlpha / InvSrcAlpha, fog to colour): 45720 (family 4) x 2 MC on a mesh. GW2 blends two frames by
            // v1.x (a particle's AnimBlend); a mesh has one: uv0 only (UNPROVEN). T = t0 vc; a = T.a soft(17), AlphaRef; out (4 T.rgb MC, a)
            half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy)) * vc;
            half a = T.a * CensusR3Soft(dGap, 17);
            clip(a - _Cutoff);
            o = half4(CM_VdL(4 * T.rgb * MC.rgb), a);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
            return o;
        }
        if (_CxMode < 303.5)
        {
            // 303: 2039026 (batch 22, SrcAlpha / InvSrcAlpha, no fog): out (lerp(T.rgb, lum T, desat), T.a MC.w), discard < AlphaRef. GW2's
            // desat is ModelColor.x (_CxA.x), whose rest value is UNPROVEN: 0 (undesaturated) here
            half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy));
            half a = T.a * MC.a;
            clip(a - _Cutoff);
            return half4(CM_VdL(lerp(T.rgb, CensusR3Lum(T.rgb).xxx, _CxA.x)), a);
        }
        if (_CxMode < 304.5)
        {
            // 304: 157368 (batch 22, SrcAlpha / InvSrcAlpha, no fog): c = lerp(t0(uv0), t1(uv1), t1.a) (all four); out (c.rgb, 2 c.a MC.w),
            // AlphaRef. t1 _VdTex
            half4 A = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy));
            half4 B = CM_VdG(CM_TEX(_VdTex, i.uv01.zw));
            half4 c = lerp(A, B, B.a);
            half a = 2 * c.a * MC.a;
            clip(a - _Cutoff);
            return half4(CM_VdL(c.rgb), a);
        }
        if (_CxMode < 305.5)
        {
            // 305: 1999173 (batch 22, One / One, no fog): p = t1(uv0.x, uv0.y + 0.1 t).rg x 2 - 1; uv = uv0 + p (0.5 - 0.25 sin t);
            // out (t0(uv).r (0.356863, 0.168627, 0.788235) control.x MC.rgb, 0.309804). control.x (_CxA.x) is a runtime value: 1 (UNPROVEN)
            float2 p = CM_FIRE_TEX(_PerturbTex, float2(g0.x, g0.y + 0.1 * t)).rg * 2 - 1;
            float2 u = g0 + p * (0.5 - 0.25 * sin(t));
            half r = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(u.x, 1 - u.y))).r;
            return half4(CM_VdL(r * half3(0.356863, 0.168627, 0.788235) * _CxA.x * 2 * MC.rgb), 0.309804);
        }
    }
    // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner, GW2Core.cginc)
    if (_CxMode < 310.5)
    {
        if (_CxMode < 306.5)
        {
            // 306: B22-REVEAL (batch 22; 42915 / 44366 rep, unlit, no fog): a noise wipe of the base by amount (consta.x, or MC.w for 46146).
            // T = t0(uv0), M = t1 (_MaskTex, uv2), N = t2 (_VdTex, uv1) (register -> uv set UNPROVEN); w = smooth01(sat((N.r 0.8 + amount -
            // 0.8) 5)) M.r. _CxA = (mode, amount, grain, amount from MC.w). Modes: 0 per channel (One / InvSrcColor; 42940 / 42953 / 44518),
            // 1 alpha (SrcAlpha / InvSrcAlpha; 42915 / 44366 / 44752 / 46146), 2 multiply (DstColor / Zero; 43249), 3 2x multiply (DstColor /
            // SrcColor; 43038 / 965616 / 44695). 44695 / 44752's bicubic taps are bilinear here
            half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy));
            half4 M = CM_TEX(_MaskTex, i.uv23.xy);
            half4 Nz = CM_TEX(_VdTex, i.uv01.zw);
            bool fromMC = _CxA.w > 0.5;
            half amount = fromMC ? MC.a : _CxA.y;
            half3 C = 2 * T.rgb * MC.rgb;
            if (_CxA.x < 0.5)
            {
                half3 w3 = CM_Smooth01(saturate((Nz.rgb * 0.8 + amount - 0.8) * 5)) * M.rgb * MC.a;
                return half4(CM_VdL(w3 * C), T.a);
            }
            half w = CM_Smooth01(saturate((Nz.r * 0.8 + amount - 0.8) * 5)) * M.r;
            if (_CxA.x < 1.5)
            {
                half a = fromMC ? w : w * MC.a;
                clip(a - _Cutoff);
                return half4(CM_VdL(C), a);
            }
            if (_CxA.x < 2.5)
                return half4(CM_VdL(lerp(1, C, w * MC.a)), lerp(1, T.a, w * MC.a));
            half4 m = lerp(0.5, half4(C, T.a), w * MC.a);
            if (_CxA.z > 0.5)
            {
                // 965616's grain: a 30 fps screen hash in [0.8, 1]; GW2's hash frac(p (21.5351, 14.3137) ... 95.4337) is approximated (UNPROVEN)
                float2 scr = i.screenPos.xy / max(i.screenPos.w, 1e-6) * _ScreenParams.xy;
                float2 s = frac(scr * 2 + frac(floor(30 * t) / 30)) * float2(5.3983, 5.4427);
                half n = 0;
                [unroll] for (int k = 0; k < 4; ++k)
                {
                    float2 sk = s + k * float2(0.3711, 0.6113);
                    sk += dot(sk, sk.yx + float2(21.5351, 14.3137));
                    n += frac(sk.x * sk.y * 95.4337);
                }
                m = 0.2 + 0.8 * (0.8 + 0.05 * n) * m;
            }
            #if !defined(UNITY_COLORSPACE_GAMMA)
                m.rgb = 0.5 * pow(max(2 * m.rgb, 0), 2.2);
            #endif
            return m;
        }
        if (_CxMode < 307.5)
        {
            // 307: B23-SCR (batch 23): t0 at the screen uv x control.x (_CxA.x, a runtime value: 1, UNPROVEN), rgb x MC. _CxA.y: 0 2709084
            // (out T (1 - f), alpha fogged too; blend UNPROVEN), 1 2247724 (discard control T.a < AlphaRef, fog to black), 2 2140704 (as 1,
            // fog to colour)
            float2 scr = i.screenPos.xy / max(i.screenPos.w, 1e-6);
            half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, scr)) * _CxA.x;
            T.rgb *= 2 * MC.rgb;
            if (_CxA.y < 0.5)
            {
                half4 c = half4(CM_VdL(T.rgb), T.a);
                UNITY_APPLY_FOG_COLOR(i.fogCoord, c, fixed4(0, 0, 0, 0));   // GW2 fogs the alpha too (x (1 - f)): not ported
                return c;
            }
            clip(T.a - _Cutoff);
            o = half4(CM_VdL(T.rgb), T.a);
            fixed4 fc = _CxA.y < 1.5 ? fixed4(0, 0, 0, 0) : fogColor;
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fc);
            return o;
        }
        if (_CxMode < 308.5)
        {
            // 308: B24-ENVDISSOLVE 1676077 (batch 24; One / InvSrcAlpha premultiplied, UNPROVEN). t0 _MainTex, t1 _BumpMap (normal), t2 the cube
            // (_EnvCube, GW2 axes), t3 _FlowTex (add normal), t4 _MaskTex, t5 _PerturbTex. _CxA = (anscale, anspeed, addnorm, pscale),
            // _CxB = (pspeed, perturb, maskani, bref), _CxC = envcr, _CxD = glowcol
            float2 uA = g1 + _CxA.x * (_CxA.x - g1); uA.y += t * _CxA.y;
            float2 uN = g0 + (CM_FIRE_TEX(_FlowTex, uA).rg * 2 - 1) * _CxA.z;
            float2 uP = g1 + _CxA.w * (_CxA.w - g1); uP.y += t * _CxB.x;
            float2 P = CM_FIRE_TEX(_PerturbTex, uP).rg * 2 - 1;
            float k = saturate(1 - g1.y) * _CxB.y;
            float2 pk = P * k;
            float3 tn = UnpackNormal(CM_FIRE_TEX(_BumpMap, uN + pk));
            float3 wt = i.worldTangent.xyz;
            float3 N = Nw;
            if (dot(wt, wt) > 1e-8)
            {
                wt = normalize(wt);
                float3 wb = cross(Nw, wt) * (i.worldTangent.w < 0 ? -1.0 : 1.0);
                N = normalize(tn.x * wt + tn.y * wb + tn.z * Nw);
            }
            half4 e = UNITY_SAMPLE_TEXCUBE_SAMPLER(_EnvCube, _trilinear_repeat, CM_ToGW2(reflect(-Vw, N)));
            half3 E = e.rgb / max(e.a, 1e-4); E *= E;
            half4 C = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(g0.x + pk.x, 1 - (g0.y + pk.y))));
            half m = CM_FIRE_TEX(_MaskTex, g0 + pk).r;
            half3 rgb = lerp(E * _CxC.rgb, C.rgb, _CxB.w);
            half ma = _CxB.z;
            half ed = m < ma + 0.05 ? ma : (m > ma + 0.05 ? 1 : 0);   // literal (see the spec)
            rgb += 2 * saturate(1 - ed) * _CxD.rgb;
            half a = (m > ma ? 1 : 0) * C.a * CensusR3Soft(dGap, 30);
            o = half4(CM_VdL(rgb * a), a);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
            return o;
        }
        if (_CxMode < 309.5)
        {
            // 309: B25-curlmask modes 0 (1983295: SrcAlpha / InvSrcAlpha) / 1 (1983281: opaque, cut sat(2 T.a) at 0.5; _CxF.w). Triplanar in GW2
            // world units (v1.yzw: world or object position UNPROVEN; world here). Slots: t0 palette (_MainTex, read at dyedot / dyedotb: a
            // runtime composite, white when unbound, UNPROVEN), t2 mask perturb (_PerturbTex), t3 base (_VdTex), t4 flow (_FlowTex), t5 mask
            // (_MaskTex), t6 fade (_RampTex), mask colour (_SwB), curl (_DissolveTex); the rim uses the vertex normal (GW2: the t1 normal, its
            // two-phase flow not ported). _CxA = (curlscl, curlspd.xy, curlstr), _CxB = (maskscl, fadepow, flowspd, baseopc), _CxC = (rimpowr,
            // rimstr, mskprtb, mskpowr), _CxD = (mskpscl, mskpspd.xy, mskscal), _CxE = (dyedot.xy, dyedotb.xy), _CxF = (fstdyem, scddyem, dfade, mode)
            float3 Pg = float3(i.worldPos.x, i.worldPos.z, -i.worldPos.y) / us;
            float3 tw = max((abs(float3(Nw.x, Nw.z, -Nw.y)) - 0.2) * 7, 0);
            tw /= max(tw.x + tw.y + tw.z, 1e-4);
            float2 cs = t * _CxA.yz;
            float2 cv = (CM_FIRE_TEX(_DissolveTex, Pg.yz * _CxA.x + cs).rg * 2 - 1) * tw.x + (CM_FIRE_TEX(_DissolveTex, Pg.xz * _CxA.x + cs).rg * 2 - 1) * tw.y
                      + (CM_FIRE_TEX(_DissolveTex, float2(Pg.x, -Pg.y) * _CxA.x + cs).rg * 2 - 1) * tw.z;
            cv *= _CxA.w;
            float2 mo = float2(cv.x + 0.25 * t, cv.y);
            half3 Mc = CM_FIRE_TEX(_SwB, Pg.yz * _CxB.x + mo).rgb * tw.x + CM_FIRE_TEX(_SwB, Pg.xz * _CxB.x + mo).rgb * tw.y
                     + CM_FIRE_TEX(_SwB, float2(Pg.x, -Pg.y) * _CxB.x + mo).rgb * tw.z;
            float2 F = (CM_FIRE_TEX(_FlowTex, g0).rg * 2 - 1) * 0.5;
            float ph1 = frac(t * _CxB.z), ph2 = frac(t * _CxB.z + 0.5);
            half4 T3 = lerp(CM_VdG(CM_FIRE_TEX(_VdTex, g0 + F * ph2)), CM_VdG(CM_FIRE_TEX(_VdTex, g0 + F * ph1)), abs(2 * ph2 - 1));
            half a;
            if (_CxF.w > 0.5)
            {
                clip(saturate(2 * T3.a) - 0.5);
                a = 1;
            }
            else
            {
                half f = pow(max(CM_FIRE_TEX(_RampTex, g1).r, 1e-5), _CxB.y);
                half a1 = saturate(f + Mc.r);
                a = f * saturate(2 * T3.a) * a1 * CensusR3Soft(dGap, _CxF.z);
                clip(a - _Cutoff);
            }
            half rim = max(1 - pow(abs(dot(Vw, Nw)), _CxC.x), 0);
            half3 C = pow(max(Mc, 0), 1.3) + rim * _CxC.y;
            float2 P2 = (CM_FIRE_TEX(_PerturbTex, g0 * _CxD.x + t * _CxD.yz).rg * 2 - 1) * _CxC.z;
            half3 G = 2 * pow(max(CM_FIRE_TEX(_MaskTex, g0 * _CxD.w + P2).r, 1e-5), _CxC.w) * CM_VdG(CM_FIRE_TEX(_VdTex, 6 * g0 + P2)).rgb;
            half k = 2 * G.r;
            half3 B = saturate(T3.rgb * saturate(1 - C) * _CxB.w * (1 - saturate(C * k))) + C * (1 - saturate(k));
            half3 pa = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(_CxE.x, 1 - _CxE.y))).rgb;
            half3 pb = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(_CxE.z, 1 - _CxE.w))).rgb;
            half3 rgb = saturate(B * pa * _CxF.x + 2 * G * C * pb * _CxF.y);
            o = half4(CM_VdL(rgb), a);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
            return o;
        }
        if (_CxMode < 310.5)
        {
            // 310: 3772449 (batch 21, SrcAlpha / InvSrcAlpha, fog to colour): parallax + step + an edge glow. uvT = uv0 + paraper t1(uv1).rg (raw) -
            // Vts pardist; T = t0(uvT); r = ramp(|N.V|).r; m = t2(uv2 + mskptrb t3(uv3).rg).r (TEXCOORD1.xy / .zw read as uv2 / uv3: UNPROVEN);
            // a = step(T.a r m; stepmin, stepcol.w) stepcol.x, AlphaRef; rgb = lerp(edgeglo, T.rgb, smooth01(sat((m - edgemin) / (edgemax - edgemin)))).
            // t1 _FlowTex, t2 _MaskTex, t3 _PerturbTex, t4 _RampTex. _CxA = (paraper, pardist, mskptrb, stepmin), _CxB = stepcol,
            // _CxC = edgeglo, _CxD = (edgemin, edgemax)
            float2 vt = CensusR3ViewTS(i, Vw);
            float2 uT = g0 + _CxA.x * CM_FIRE_TEX(_FlowTex, g1).rg - vt * _CxA.y;
            half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(uT.x, 1 - uT.y)));
            half r = CM_TEX(_RampTex, abs(dot(Nw, Vw)).xx).r;
            float2 g3 = CM_FireG(i.uv23.zw);
            half m = CM_FIRE_TEX(_MaskTex, g2 + _CxA.z * CM_FIRE_TEX(_PerturbTex, g3).rg).r;
            float s = _CxA.w;
            half a = CM_Smooth01(saturate((s * T.a * r * m + s * _CxB.w - s) / max(1 - s, 1e-4))) * _CxB.x;
            clip(a - _Cutoff);
            half3 rgb = lerp(_CxC.rgb, T.rgb, CM_Smooth01(saturate((m - _CxD.x) / max(_CxD.y - _CxD.x, 1e-4))));
            o = half4(CM_VdL(rgb), a);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
            return o;
        }
    }
    return o;
}

// The census r3 volume decals (_VdMode 300+): q the scene point in the box (GW2's p, [-0.5, 0.5] inside), inside the box test, uv its
// Unity uv. GW2 in gamma.
half4 CensusR3VolDecal(v2f i, float3 q, half inside, float2 uv, fixed4 fogColor)
{
    half4 MC = _CxH;
    half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, uv));
    float sm = _VdStepmin.x;
    half4 o;
    if (_VdMode < 300.5)
    {
        // 300: 106446 (batch 22, SrcAlpha / One, fog to black): mode 7 without the Time pulse, 2 MC for volcolo.rgb, AlphaRef.
        // a = inside T.a volcolo.a; out (2 T.rgb MC, a)
        half a = inside * T.a * _VdVolcolo.a;
        clip(a - _Cutoff);
        o = half4(CM_VdL(2 * T.rgb * MC.rgb), a);
        UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
        return o;
    }
    if (_VdMode < 301.5)
    {
        // 301: 157437 (batch 22, DstColor / Zero, fog to white): a sphere falloff f = (1 - smooth01(sat((|p| - 0.95) 20))) MC.w (GW2's
        // x sat(1 - v4.z), a VS fade, is not ported: UNPROVEN); out lerp(1, T, f)
        half f = (1 - CM_Smooth01(saturate((length(q) - 0.95) * 20))) * MC.a;
        o = lerp(1, T, f);
        o.rgb = CM_VdL(o.rgb);
        UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(1, 1, 1, 1));
        return o;
    }
    if (_VdMode < 303.5)
    {
        // 302: 2306713 (batch 24, SrcAlpha / InvSrcAlpha, fog to black): mode 3 (53350): c = T volcolo, a = c.a inside, AlphaRef;
        // rgb = dye(2 c.rgb, t1). 303: 1932984: alpha = mode 8's step of c.a (stepmin, stepcol) x inside, fog to colour.
        // The sequential dye: CensusR3DyeStub (census merge: the shared dye body)
        half4 c = T * _VdVolcolo;
        half a = _VdMode < 302.5 ? c.a * inside
                                 : CM_Smooth01(saturate((sm * c.a + _VdStepcol.w * sm - sm) / max(1 - sm, 1e-4))) * _VdStepcol.x * inside;
        clip(a - _Cutoff);
        o = half4(CM_VdL(CensusR3DyeStub(2 * c.rgb, CM_TEX(_VdTex, uv))), a);
        fixed4 fc = _VdMode < 302.5 ? fixed4(0, 0, 0, 0) : fogColor;
        UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fc);
        return o;
    }
    if (_VdMode < 304.5)
    {
        // 304: 2565294 (batch 24, DstColor / SrcColor UNPROVEN, fog to grey): c = T.rgb volcolo.rgb; s = mode 8's step of T.a x inside (no
        // volcolo.w); out 0.5 + s (dye(2 c) - 0.5, -0.5). The sum dye with its mask at the box mesh's uv0 (UNPROVEN): shared:dye-forms (owner r4)
        half s = CM_Smooth01(saturate((sm * T.a + _VdStepcol.w * sm - sm) / max(1 - sm, 1e-4))) * _VdStepcol.x * inside;
        half3 cd = CensusR3DyeStub(2 * T.rgb * _VdVolcolo.rgb, CM_TEX(_VdTex, i.uv01.xy));
        half4 om = 0.5 + s * half4(cd - 0.5, -0.5);
        #if !defined(UNITY_COLORSPACE_GAMMA)
            om.rgb = 0.5 * pow(max(2 * om.rgb, 0), 2.2);
        #endif
        UNITY_APPLY_FOG_COLOR(i.fogCoord, om, fixed4(0.5, 0.5, 0.5, 0.5));
        return om;
    }
    if (_VdMode < 305.5)
    {
        // 305: B24-StepGlowDye 2659968 (batch 24; additive UNPROVEN, fog to black, no AlphaRef): s = smooth01(sat((T.a - stepmin) / (stepmax -
        // stepmin))) inside volcolo.w; c = s 4 t1.rgb glowcol.rgb (t1 _MaskTex, gamma); rgb = dye(c, t2 at the box mesh's uv0); a = glowcol.w.
        // The sum dye: shared:dye-forms (owner r4). glowcol in _SwColor
        half s = CM_Smooth01(saturate((T.a - _VdStepmin.x) / max(_VdStepmin.y - _VdStepmin.x, 1e-4))) * inside * _VdVolcolo.w;
        half3 c = s * 4 * CM_VdG(CM_TEX(_MaskTex, uv)).rgb * _SwColor.rgb;
        o = half4(CM_VdL(CensusR3DyeStub(c, CM_TEX(_VdTex, i.uv01.xy))), _SwColor.a);
        UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
        return o;
    }
    if (_VdMode < 306.5)
    {
        // 306: B24-SunSpec 959533 (batch 24, SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour). t0 _MainTex, t1 _MaskTex (.g), t2 _BumpMap (maps.normal), t3 _VdTex (spec colour rgb, exponent scale a). s1 = step(t1.g; step.zw), s2 = step(T.a; step.xy); a = s1 s2
        // volcolo.w inside; n = (t2.rg x 2 - 1, z rebuilt); N' = n (0.5, -0.5, 0.5) + (0, 0, -1); dif = sat(sun . N') sun 2 T.rgb volcolo.rgb;
        // H = n (0.25, -0.25, 0.25) - (V.x, V.y, -V.z); spec = sat(sun . H)^(t3.a speccp.w) t3.rgb speccp.rgb 2 speccp.w. GW2 uses its sun
        // direction unrotated in the box's frame and V = the box-space view (v0): both UNPROVEN; here the Unity sun and view in the box's
        // object axes. _VdStepcol = step, _SwColor = speccp
        float4 st = _VdStepcol;
        half s1 = CM_Smooth01(saturate((CM_TEX(_MaskTex, uv).g - st.z) / max(st.w - st.z, 1e-4)));
        half s2 = CM_Smooth01(saturate((T.a - st.x) / max(st.y - st.x, 1e-4)));
        half a = s1 * s2 * _VdVolcolo.w * inside;
        clip(a - _Cutoff);
        float3 nu = UnpackNormal(CM_TEX(_BumpMap, uv));                                     // maps.normal (NormalMap import): GW2's raw rg x 2 - 1 back
        float2 nr = float2(nu.x, -nu.y);
        float3 n = float3(nr, sqrt(saturate(1 - dot(nr, nr))));
        float3 Lw = _WorldSpaceLightPos0.xyz;
        Lw = dot(Lw, Lw) > 1e-8 ? normalize(Lw) : float3(0, 1, 0);
        float3 L = normalize(mul((float3x3)unity_WorldToObject, Lw));
        float3 V = normalize(mul((float3x3)unity_WorldToObject, _WorldSpaceCameraPos - i.worldPos));
        float3 Np = n * float3(0.5, -0.5, 0.5) + float3(0, 0, -1);
        half3 sun = CM_VdG(half4(_LightColor0.rgb, 1)).rgb;
        half3 dif = saturate(dot(L, Np)) * sun * 2 * T.rgb * _VdVolcolo.rgb;
        float3 H = n * float3(0.25, -0.25, 0.25) - float3(V.x, V.y, -V.z);
        half4 S = CM_VdG(CM_TEX(_VdTex, uv));
        half3 spec = pow(saturate(dot(L, H)), max(S.a * _SwColor.w, 1e-4)) * S.rgb * _SwColor.rgb * 2 * _SwColor.w;
        o = half4(CM_VdL(dif + spec), a);
        UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
        return o;
    }
    return half4(0, 0, 0, 0);
}

#endif
