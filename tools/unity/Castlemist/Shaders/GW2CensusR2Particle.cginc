// castlemist: AMAT census round r2 (batches 16-20; amat_census/read/batch_16..20.md, ps read 2026-11-07), the particle families
// 200-299 (GW2Particle.cginc's fragParticle calls CM_CensusR2Particle for them). In GW2's gamma, the colour converted at the end.
// Constants _CxA.._CxH (named per family / _PtcSub below); the dye mask in _AddTex (the dye itself: shared:Dye forms (owner r4)). Routing: Editor/CastlemistCensusR2.cs. A billboard's uv1 / uv2 / uv0' are the particle's
// random / next-frame UVs; in GW2 the emitter's flag decides (gw2-proofs-materials.md). Where a spec reads them they are taken at uv0 unless said.
//
//  200 family 3 (the step, 19116 / 217998 / 1938409) variants, _PtcSub 0-10   201 family 2 (20760) variants, _PtcSub 0-1
//  202 family 10 straight (43014 / 24297) variants, _PtcSub 0-3                203 PF-PSTEP (1862040)   204 PF-STARS (3805092)

#ifndef CM_CENSUS_R2_PARTICLE_INCLUDED
#define CM_CENSUS_R2_PARTICLE_INCLUDED

half3 CM_R2PG(half3 c) { return IsGammaSpace() ? c : LinearToGammaSpace(max(c, 0)); }
half3 CM_R2PL(half3 c) { return IsGammaSpace() ? c : GammaToLinearSpace(max(c, 0)); }
half CM_R2PLum(half3 c) { return dot(c, half3(0.3, 0.59, 0.11)); }
// shared:Dye forms (owner r4): the call site of round r4's dye forms (1 sum, 2 sequential, 3 sequential two channels, 4 constant two
// channels with m = dyechan, 5 = 3 with dp3 rows); an identity until it is wired
// Census merge 2026-11-08: wired to the shared body (GW2Core CM_DyeG), the forms as CM_R2Dye (GW2CensusR2.cginc)
half3 CM_R2PDye(half3 c, half4 m, float form) { return form < 0.5 ? c : CM_DyeG(c, m, form > 1.5, form > 4.5 ? 0 : 1); }

// family 3's step: lerp(step(lum), step(a), a), each smooth01(sat((s x + s vc.a - s) / (1 - s)))
half CM_R2PStep3(half lum, half a, half vca)
{
    float s = _StepMin, k = 1.0 / max(1.0 - s, 1e-4), b = vca * s - s;
    return lerp(CM_Smooth01(saturate(k * (s * lum + b))), CM_Smooth01(saturate(k * (s * a + b))), a);
}
half CM_R2PStep1(half x, half vca)
{
    float s = _StepMin;
    return CM_Smooth01(saturate((s * x + s * vca - s) / max(1.0 - s, 1e-4)));
}

half4 CM_R2PFog(v2fP i, half4 c, bool toColour)
{
    c = saturate(c);
    fixed4 fc = toColour ? unity_FogColor : fixed4(0, 0, 0, 0);
    UNITY_APPLY_FOG_COLOR(i.fogCoord, c, fc);
    return c;
}

half4 CM_CensusR2Particle(v2fP i, half4 vc, half4 vcG, half soft, float t)
{
    float2 g0 = CM_FireG(i.uv01.xy);
    float sub = _PtcSub;
    if (_PtcShader < 200.5)
    {
        // 200: family 3 variants. T = CM_PtcTex (frame-blended with _FrameBlend); A = CM_R2PStep3(lum(T), T.a, vc.a) diffade (_AlphaScale)
        // soft; o = (2 a T.rgb vc.rgb, a T.a) unless said; fog of all four to black (the families' CM_PtcFog).
        //  0 2037983: T at uv0 + (perturb(uv1).rg x 2 - 1) difptrb, unscrolled (uv1 = the particle's random uv; the emitter's flag decides); _CxA.x difptrb
        //  1 1823023: distance colour: C = lerp(lerp(dpthcol, fog colour, scnefog), vc.rgb, k2) replaces vc.rgb; x smooth01(sat((k1 - 0.2) 5)),
        //    k = max(1 - smooth01(sat((d - 100 dpthval.x) / (100 (dpthval.y - .x)))), 0), d = the camera distance (GW2 units; UNPROVEN);
        //    _CxA dpthval, _CxB (dpthcol rgb gamma, scnefog)
        //  2 2190888: o.rgb dyed by the constant two channels (dyechan _CxA.xy, hsgldr rows), on the premultiplied colour
        //  3 2117561: T.rgb dyed first (two channels, dp3 rows, mask _AddTex(uv0).rg); the step on lum(dyed); o = (c a, T.a a), no vc.rgb
        //  4 2190885: c = two-channel sequential dye of T.rgb (mask _AddTex.rg), after the step on the undyed T
        //  5 1876092: c = sequential dye (4 ch, _AddTex) of 2 a T.rgb vc.rgb; o = (a lum4(T) c, a T.a); no soft (the C# turns it off)
        //  6 1932968: P = T x _LayerTex(uv0 + (_PerturbTex(uv0).rg - 0.5) 2 perturb) (uv1 / uv2 read at uv0); c = seq dye (2 P.rgb vc.rgb)
        //    lum4(P); a = step(lum P, P.a) diffade; o = (c a, P.a a); _CxA.x perturb
        //  7 2478837: T at uv0 + (perturb(uv0 + t (pspedu, pspedv)).rg x 2 - 1) perturb; c = sum dye (2 T vc, _AddTex uv0) lum4(T);
        //    o = (c a soft, 0); _CxA (pspedu, pspedv, perturb)
        //  8 454697: rgb x _CxA.rgb (2 repcolr, gamma)
        //  9 591311: 217998 without fog
        // 10 959517: T = T(uv0) x _MaskTex(uv0') (uv0' read at uv0), no soft (the C# turns it off)
        half4 T = CM_PtcTex(i);
        if (sub < 0.5) T = CM_FIRE_TEX(_MainTex, g0 + (CM_TEX(_PerturbTex, i.uv01.zw).rg * 2 - 1) * _CxA.x);
        else if (sub > 6.5 && sub < 7.5) T = CM_FIRE_TEX(_MainTex, g0 + (CM_FIRE_TEX(_PerturbTex, g0 + t * _CxA.xy).rg * 2 - 1) * _CxA.z);
        else if (sub > 5.5 && sub < 6.5) T *= CM_FIRE_TEX(_LayerTex, g0 + (CM_FIRE_TEX(_PerturbTex, g0).rg - 0.5) * 2 * _CxA.x);
        else if (sub > 9.5) T *= CM_FIRE_TEX(_MaskTex, g0);
        half3 Tg = CM_R2PG(T.rgb);
        half4 dm = CM_FIRE_TEX(_AddTex, g0);
        if (sub > 2.5 && sub < 3.5)
        {
            half3 c3 = CM_R2PDye(Tg, half4(dm.rg, 0, 0), 5);
            half a3 = CM_R2PStep3(CM_R2PLum(c3), T.a, vcG.a) * _AlphaScale;
            return CM_R2PFog(i, half4(CM_R2PL(c3) * a3, T.a * a3) * soft, false);
        }
        half a = CM_R2PStep3(CM_R2PLum(Tg), T.a, vcG.a) * _AlphaScale;
        half3 rgb;
        half oa = T.a * a;
        if (sub > 4.5 && sub < 5.5) rgb = a * saturate(4 * CM_R2PLum(Tg)) * CM_R2PDye(2 * a * Tg * vcG.rgb, dm, 2);
        else if (sub > 5.5 && sub < 6.5) rgb = a * saturate(4 * CM_R2PLum(Tg)) * CM_R2PDye(2 * Tg * vcG.rgb, dm, 2);
        else if (sub > 6.5 && sub < 7.5) { rgb = a * soft * saturate(4 * CM_R2PLum(Tg)) * CM_R2PDye(2 * Tg * vcG.rgb, dm, 1); oa = 0; }
        else if (sub > 3.5 && sub < 4.5) rgb = 2 * a * CM_R2PDye(Tg, half4(dm.rg, 0, 0), 3) * vcG.rgb;
        else if (sub > 0.5 && sub < 1.5)
        {
            float d = i.frameB.w;
            half k1 = max(1 - CM_Smooth01(saturate((d - 100 * _CxA.x) / max(100 * (_CxA.y - _CxA.x), 1e-4))), 0);
            half k2 = max(1 - CM_Smooth01(saturate((d - 100 * _CxA.z) / max(100 * (_CxA.w - _CxA.z), 1e-4))), 0);
            half3 fc = lerp(_CxB.rgb, CM_R2PG(unity_FogColor.rgb), _CxB.w);
            half3 C = lerp(fc, vcG.rgb, k2);
            half kk = CM_Smooth01(saturate((k1 - 0.2) * 5));
            half4 o1 = half4(CM_R2PL(2 * a * Tg * C), a * T.a) * soft * kk;
            o1 = saturate(o1);
            return o1;   // no fog term in its ps
        }
        else rgb = 2 * a * Tg * vcG.rgb;
        if (sub > 1.5 && sub < 2.5) rgb = CM_R2PDye(rgb, half4(_CxA.xy, 0, 0), 4);
        if (sub > 7.5 && sub < 8.5) rgb *= _CxA.rgb;
        half4 o = half4(CM_R2PL(rgb), oa);
        if (!(sub > 6.5 && sub < 7.5)) o *= soft;
        if (sub > 8.5 && sub < 9.5) return saturate(o);
        return CM_R2PFog(i, o, false);
    }
    if (_PtcShader < 201.5)
    {
        // 201: family 2 variants (One / InvSrcColor). a = soft T.a vc.a diffade; out (c diffade a, a), rgb fogged to black.
        //  0 2236617: c = two-channel sequential dye of 2 T vc.rgb (mask _AddTex(uv0).rg) x lum4(T)
        //  1 1862156: c = constant two-channel dye (dyechan _CxA.xy) of T.rgb (x 1)
        half4 T = CM_PtcTex(i);
        half3 Tg = CM_R2PG(T.rgb);
        half a = soft * T.a * vcG.a * _AlphaScale;
        half3 c = sub < 0.5 ? CM_R2PDye(2 * Tg * vcG.rgb, half4(CM_FIRE_TEX(_AddTex, g0).rg, 0, 0), 3) * saturate(4 * CM_R2PLum(Tg))
                            : CM_R2PDye(Tg, half4(_CxA.xy, 0, 0), 4);
        return CM_R2PFog(i, half4(CM_R2PL(c * _AlphaScale * a), a), false);
    }
    if (_PtcShader < 202.5)
    {
        // 202: family 10 straight variants (SrcAlpha / InvSrcAlpha or SrcAlpha / One; AlphaRef). A = step(src; stepmin, vc.a) x ...
        //  0 1998166: src T.a, x diffade; out (2 T vc.rgb, A), fog to black (SrcAlpha / One)
        //  1 959358: uvB = uv0 + difptrb perturb(uv0').rg (raw; uv0' read at uv0); G = _LayerTex(uvB); src T.a, x vc.r soft;
        //    rgb = T + glowcf.w (2 glowcf.rgb G + 0.001), fog to colour; _CxA (difptrb), _CxB glowcf (gamma rgb, w)
        //  2 3674495: src _MaskTex(uv0').a x vc.r fadedif; colour T at uv0 (difuscl, difvscl) + perturb (P(uv0) x 2 - 1) + frac(t (upanspd,
        //    vpanspd)); _CxA (difuscl, difvscl, upanspd, vpanspd), _CxB.x perturb
        //  3 2586624 / 2685148: T at uv0' + perturb (P(uv0) x 2 - 1) (uv0' read at uv0); src T.a x vc.r fadedif; _CxA.x perturb
        half4 T;
        half src, k = _AlphaScale;
        if (sub > 0.5 && sub < 1.5)
        {
            float2 uB = g0 + _CxA.x * CM_FIRE_TEX(_PerturbTex, g0).rg;
            T = CM_FIRE_TEX(_MainTex, uB);
            half3 G = CM_R2PG(CM_FIRE_TEX(_LayerTex, uB).rgb);
            half A1 = CM_R2PStep1(T.a, vcG.a) * vcG.r * soft;
            clip(A1 - _Cutoff);
            return CM_R2PFog(i, half4(CM_R2PL(CM_R2PG(T.rgb) + _CxB.w * (2 * _CxB.rgb * G + 0.001)), A1), true);
        }
        if (sub > 1.5 && sub < 2.5)
        {
            T = CM_FIRE_TEX(_MainTex, g0 * _CxA.xy + _CxB.x * (CM_FIRE_TEX(_PerturbTex, g0).rg * 2 - 1) + frac(t * _CxA.zw));
            src = CM_FIRE_TEX(_MaskTex, g0).a;
            k *= vcG.r;
        }
        else if (sub > 2.5)
        {
            T = CM_FIRE_TEX(_MainTex, g0 + _CxA.x * (CM_FIRE_TEX(_PerturbTex, g0).rg * 2 - 1));
            src = T.a;
            k *= vcG.r;
        }
        else { T = CM_PtcTex(i); src = T.a; }
        half A = CM_R2PStep1(src, vcG.a) * k * soft;
        clip(A - _Cutoff);
        if (sub < 0.5) return CM_R2PFog(i, half4(CM_R2PL(2 * CM_R2PG(T.rgb) * vcG.rgb), A), false);
        return CM_R2PFog(i, half4(T.rgb, A), true);
    }
    if (_PtcShader < 203.5)
    {
        // 203: PF-PSTEP 1862040 (One / InvSrcAlpha): A_c = family 3's step of mask(_MaskTex uv0).rgb with vc.a, x vc.r (v4.x / v4.w as vc.r /
        // vc.a: UNPROVEN); T = _MainTex at uv0 - viewTS pardist (the billboard's tangent view: 0 on a camera-facing quad, so uv0 here,
        // UNPROVEN); A *= T.a; out (T.rgb A.rgb soft, A.r soft), rgb fogged to black
        half3 M = CM_FIRE_TEX(_MaskTex, g0).rgb;
        float s = _StepMin;
        half3 A = CM_Smooth01(saturate((s * M + s * vcG.a - s) / max(1 - s, 1e-4))) * vcG.r;
        half4 T = CM_FIRE_TEX(_MainTex, g0);
        A *= T.a;
        return CM_R2PFog(i, half4(T.rgb * A * soft, A.r * soft), false);
    }
    if (_PtcShader < 204.5)
    {
        // 204: PF-STARS 3805092 (SrcAlpha / InvSrcAlpha): f = window(|N.V|; falloff) (a camera-facing quad: N.V = 1, UNPROVEN); a = T.a f soft
        // opacity, AlphaRef; q = screen uv startil.xy + t startil.zw + distort.xy (_PerturbTex(uv0 nrmlspd.xy + t nrmlspd.zw).rg x 2 - 1);
        // rgb = T.rgb + startnt |_LayerTex(q).r|^starpow (gamma), fog to colour (fogamt not ported).
        // _CxA startil, _CxB nrmlspd, _CxC (distort.xy, starpow, opacity), _CxD (startnt rgb gamma), _CxE (falloff.xy)
        half4 T = CM_FIRE_TEX(_MainTex, g0);
        float d = _CxE.y - _CxE.x;
        half f = CM_Smooth01(abs(d) > 1e-6 ? saturate((1 - _CxE.x) / d) : 1);
        half a = T.a * f * soft * _CxC.w;
        clip(a - _Cutoff);
        float2 su = i.screenPos.xy / max(i.screenPos.w, 1e-6);
        su.y = 1 - su.y;
        float2 q = su * _CxA.xy + t * _CxA.zw + _CxC.xy * (CM_FIRE_TEX(_PerturbTex, g0 * _CxB.xy + t * _CxB.zw).rg * 2 - 1);
        half st = pow(abs(CM_FIRE_TEX(_LayerTex, q).r), _CxC.z);
        return CM_R2PFog(i, half4(CM_R2PL(CM_R2PG(T.rgb) + _CxD.rgb * st), a), true);
    }
    return 0;
}

#endif
