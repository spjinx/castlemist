// castlemist: AMAT census round r7 (batches 44-49, amat_census/read/batch_NN.md, ps read 2026-11-07): the particle families 700-799
// (CastlemistCensusR7.cs routes them). Included by GW2Particle.cginc before fragParticle; one dispatch line there. Worked in GW2's
// gamma (CM_VdG / vcG, CM_VdL at the end) and UVs (CM_FireG / CM_FIRE_TEX). Constants reuse the particle shader's float4 slots
// (named per family below); textures the existing ones. raw = true: the result is final (no CM_PtcFog). UNPROVEN as marked.

#ifndef CASTLEMIST_GW2_CENSUS_R7_PARTICLE_INCLUDED
#define CASTLEMIST_GW2_CENSUS_R7_PARTICLE_INCLUDED

half R7PStep(half x, float lo, float hi) { float d = hi - lo; return CM_Smooth01(abs(d) > 1e-6 ? saturate((x - lo) / d) : (x > lo ? 1 : 0)); }

// GW2's screen uv (v down)
float2 R7PScreen(v2fP i) { float2 s = i.screenPos.xy / max(i.screenPos.w, 1e-6); return float2(s.x, 1 - s.y); }

half4 CensusR7Particle(v2fP i, half4 vc, half4 vcG, half soft, float t, out bool raw)
{
    raw = false;
    float2 g0 = CM_FireG(i.uv01.xy), g1 = CM_FireG(i.uv01.zw), g2 = CM_FireG(i.uv23.xy);
    float f = _PtcShader;
    if (f < 700.5)
    {
        // 700: family 4 (fade) variants. _PtcSub:
        //  0 = 43025 (batch 44 3caf; SrcAlpha / InvSrcAlpha): a = T.a vc.a soft, rgb = T vc.rgb (1 + S); S (GW2's VSM lit fraction) read as
        //      1 (UNPROVEN: no particle shadow here)
        //  1 = 515981 (52ba; opaque): 44558 with the cut on sat(2 T.a) vc.a < 0.5; rgb = 2 T vc
        //  2 = 59136 (1920; opaque, frame-blended): rgb = 2 X lerp(0.5, vc, k), k = the mask t1 .g (_MaskTex) at both frames; cut X.a vc.a
        //  3 = 1507969 (0339): T vc (2, 2, 2, 1) x TimeOfDay.x (read as 1 = day, UNPROVEN), AlphaRef
        //  4 = 1762774 (batch 45 c231): a = T.a vc.a mask(uv1).r (_MaskTex at the particle's uv1, UNPROVEN stream), no soft; rgb = 2 T vc
        //  5 = 2503202 (ab12): a = soft T.a vc.a ramp(N.V).r; a billboard has no normal: the ramp (_MaskTex) at u = 1 (UNPROVEN)
        //  6 = 3806530 (batch 48 da82): 991036's band + perturbed tap (_PerturbTex, _PtcPert.x, _PtcPertSpeed.xy) for the alpha (t0.r);
        //      colour 2 t2 (_LayerTex) at the view-space offset from the object origin x projuv.xy 0.001 + t projuv.zw (_PtcRotB) x vc
        //  7 = 3707517 (5693): 19092's soft x a camera-distance window (camdist, GW2 units: _PtcRot; the particle's camera distance
        //      frameB.w); rgb = 2 T vc
        half4 T = CM_VdG(CM_PtcTex(i));
        half3 c2 = 2 * T.rgb * vcG.rgb;
        if (_PtcSub < 0.5)
        {
            half a = T.a * vc.a * soft;
            clip(a - _Cutoff);
            return half4(CM_VdL(2 * T.rgb * vcG.rgb), a);
        }
        if (_PtcSub < 1.5) { clip(saturate(2 * T.a) * vc.a - 0.5); return half4(CM_VdL(c2), 1); }
        if (_PtcSub < 2.5)
        {
            clip(T.a * vc.a - 0.5);
            half k = CM_TEX(_MaskTex, i.uv01.xy).g;
            if (_FrameBlend > 0.5 && i.frameB.z > 0) k = lerp(k, CM_TEX(_MaskTex, i.frameB.xy).g, i.frameB.z);
            return half4(CM_VdL(2 * T.rgb * lerp(0.5, vcG.rgb, k)), 1);
        }
        if (_PtcSub < 3.5)
        {
            half4 c = T * vcG * half4(2, 2, 2, 1);
            clip(c.a - _Cutoff);
            return half4(CM_VdL(c.rgb), c.a);
        }
        if (_PtcSub < 4.5)
        {
            half a = T.a * vc.a * CM_TEX(_MaskTex, i.uv01.zw).r;
            clip(a - _Cutoff);
            return half4(CM_VdL(c2), a);
        }
        if (_PtcSub < 5.5)
        {
            half a = soft * T.a * vc.a * CM_TEX_CLAMP(_MaskTex, float2(1, 0)).r;
            clip(a - _Cutoff);
            return half4(CM_VdL(c2), a);
        }
        if (_PtcSub < 6.5)
        {
            half a = soft * CM_PtcPertTex(i, t).r * vc.a;
            clip(a - _Cutoff);
            float us = max(_UnityScale, 1e-6);
            float3 org = mul(unity_ObjectToWorld, float4(0, 0, 0, 1)).xyz;
            float2 dV = mul((float3x3)UNITY_MATRIX_V, org - i.worldPos).xy / us;
            half3 C = CM_VdG(CM_FIRE_TEX(_LayerTex, dV * _PtcRotB.xy * 0.001 + t * _PtcRotB.zw)).rgb;
            return half4(CM_VdL(2 * C * vcG.rgb), a);
        }
        half d = i.frameB.w;
        half k = R7PStep(d, _PtcRot.x, _PtcRot.y) * R7PStep(d, _PtcRot.z, _PtcRot.w);
        half a = T.a * vc.a * soft * k;
        clip(a - _Cutoff);
        return half4(CM_VdL(c2), a);
    }
    if (f < 701.5)
    {
        // 701: 224394 (batch 44 78df): family 22's 2x multiply as lerp(0.5, 2 T vc.rgb, T.a vc.a) (50353: 0.498 + 2 T vc.rgb vc.a),
        // fogged toward 0.5; DstColor / SrcColor
        half4 T = CM_VdG(CM_TEX(_MainTex, i.uv01.xy));
        half4 m = half4(lerp(0.5, 2 * T.rgb * vcG.rgb, T.a * vc.a), 1);
        if (!IsGammaSpace()) m.rgb = 0.5 * pow(max(2 * m.rgb, 0), 2.2);
        UNITY_APPLY_FOG_COLOR(i.fogCoord, m, fixed4(0.5, 0.5, 0.5, 0.5));
        raw = true;
        return m;
    }
    if (f < 702.5)
    {
        // 702: family 1 (soft, 54360 / 959526) variants, premultiplied, fog to black. The blend colour C = the ramp (_LayerTex) at (blndcol,
        // GW2 v 1). _PtcRot (blndcol, blndmin, blndmax, glwover). _PtcSub:
        //  0 = 2292503 (batch 47 9f70): 680919's two perturb taps (_PerturbTex; _PtcPert perturb, pscale, anim) x the mask .rg (_MaskTex,
        //      raw); rgb = 2 T vc soft vc.a (no T.a), a = T.a vc.a soft
        //  1 = 1996483 / 1996484 (8ac9 / ecf3): rgb = 4 C vc T a;  2 = 1996482 (f286): vc.rgb -> C: rgb = 2 C T a;
        //  3 = 2069377 (83ba): a = band T.a C.a glwover, rgb = 2 T C a (no vertex colour);  4 = 2069378 (1de0): u = smooth((blndcol -
        //      blndmin) / (blndmax - blndmin)), X = 2 ramp(u) vc T, a = X.a soft, rgb = 2 X a
        if (_PtcSub < 0.5)
        {
            float2 pa = UnpackNormalmapRGorAG(CM_FIRE_TEX(_PerturbTex, float2(g0.x, g0.y + t * _PtcPert.z) * _PtcPert.y)).xy;
            float2 pb = UnpackNormalmapRGorAG(CM_FIRE_TEX(_PerturbTex, float2(g0.x + 0.5, t * _PtcPert.z - g0.y) * _PtcPert.y)).xy;
            half2 mk = CM_TEX(_MaskTex, i.uv01.xy).rg;
            half4 T = CM_VdG(CM_FIRE_TEX(_MainTex, g0 + _PtcPert.x * 2 * pa * pb * mk));
            half a = T.a * vc.a * soft;
            return half4(CM_VdL(2 * T.rgb * vcG.rgb * soft * vc.a), a);
        }
        half4 T = CM_VdG(CM_PtcTex(i));
        float u = _PtcSub > 3.5 ? R7PStep(_PtcRot.x, _PtcRot.y, _PtcRot.z) : _PtcRot.x;
        half4 C = CM_VdG(CM_TEX_CLAMP(_LayerTex, float2(saturate(u), 0)));
        half a;
        half3 rgb;
        if (_PtcSub < 1.5) { a = T.a * vc.a * soft; rgb = 4 * C.rgb * vcG.rgb * T.rgb * a; }
        else if (_PtcSub < 2.5) { a = T.a * vc.a * soft; rgb = 2 * C.rgb * T.rgb * a; }
        else if (_PtcSub < 3.5) { a = soft * T.a * C.a * _PtcRot.w; rgb = 2 * T.rgb * C.rgb * a; }
        else { half4 X = 2 * C * vcG * T; a = X.a * soft; rgb = 2 * X.rgb * a; }
        return half4(CM_VdL(rgb), a);
    }
    if (f < 703.5)
    {
        // 703: B47-SKYWIN, a sprite showing a screen-tiled background (t3, _LayerTex at the screen uv zotile + the perturbed offset)
        // through itself, plus a masked overlay (t4 _AddTex x movrb x the mask t2 _MaskTex). Step on t0.r (_MainTex) against vc.a (x vc.r)
        // x fadedif. GW2's v1.xy offset is unread (0, UNPROVEN); 7e6c / 7bad read t2 at v1.xy: uv0 here. _PtcSub 0 = 3707651 (a021),
        // 1 = 3769345 (8228: no vc), 2 = 3707652 (3a60: x band (_PtcEdge) t4.a), 3 = 3804795 (7e6c: colora / b / c by vc.r), 4 =
        // 3806559 (7bad: + the ramp, maskcol for t4). _PtcRot (zotile, bpscale, bgovrb, movrb), _PtcRotB (step, fadedif), _PtcColor
        // backcol, _PtcGlowA colora, _PtcGlowB colorb, _PtcLitK colorc, _PtcMlt colorr, _PtcDistAmt maskcol
        float s = _PtcRotB.x;
        half r0 = CM_FIRE_TEX(_MainTex, g0).r;
        half x = _PtcSub > 0.5 && _PtcSub < 1.5 ? CM_Smooth01(saturate(s * r0 / max(1 - s, 1e-4))) * s
                                                : CM_Smooth01(saturate((s * r0 + s * vcG.a - s) / max(1 - s, 1e-4))) * vcG.r;
        half4 A4 = CM_VdG(CM_FIRE_TEX(_AddTex, g0));
        half a = x * _PtcRotB.y;
        if (_PtcSub > 1.5 && _PtcSub < 2.5) a *= soft * A4.a;
        clip(a - _Cutoff);
        float2 p = CM_FIRE_TEX(_PerturbTex, g1).rg * 2 - 1;
        half3 m = CM_VdG(CM_FIRE_TEX(_MaskTex, g0)).rgb;
        float2 sc = R7PScreen(i) * _PtcRot.x;
        half3 rgb;
        if (_PtcSub < 2.5)
        {
            half3 B = CM_VdG(CM_FIRE_TEX(_LayerTex, sc + p * (1 - m.rg) * _PtcRot.y + g0)).rgb;
            rgb = 2 * B * _PtcColor.rgb * _PtcRot.z + A4.rgb * A4.a * _PtcRot.w * m;
        }
        else
        {
            half3 C = lerp(lerp(_PtcGlowA.rgb, _PtcGlowB.rgb, R7PStep(vcG.r, _PtcMlt.x, _PtcMlt.y)), _PtcLitK.rgb, R7PStep(vcG.r, _PtcMlt.z, _PtcMlt.w));
            float2 off = (1 - m.rg) * _PtcRot.y * p;
            if (_PtcSub < 3.5) rgb = 2 * C * CM_VdG(CM_FIRE_TEX(_LayerTex, sc + off)).rgb * _PtcRot.z + A4.rgb * A4.a * _PtcRot.w * m;
            else rgb = (CM_VdG(CM_FIRE_TEX(_LayerTex, sc + off + g0)).rgb + C) * _PtcRot.z + _PtcDistAmt.rgb * _PtcDistAmt.a * _PtcRot.w * m;
        }
        return half4(CM_VdL(rgb), a);
    }
    if (f < 704.5)
    {
        // 704: 2778577 (batch 45 566e, B45-NOISESTEP; SrcAlpha / InvSrcAlpha, AlphaRef, fog colour): t0 diffuse (uv2, _MainTex), t1 mask
        // (uv1 .r, _MaskTex), t2 noise colour (uv0 .rgb, _LayerTex), t3 noise mask (uv1 .r, _AddTex), t4 noise amount (uv1 .r,
        // _PerturbTex) (the particle uv1 / uv2 streams UNPROVEN). _StepMin step, _AlphaScale fadedif, _PtcPert (NoiseCa, noiseba, noiseam,
        // apowcol), _PtcColor modxcol (gamma), _PtcMlt.x ColorMA
        half3 P = CM_FIRE_TEX(_LayerTex, g0).rgb - 1;
        half mk = (1 + CM_FIRE_TEX(_AddTex, g1).r * P.r) * CM_FIRE_TEX(_MaskTex, g1).r;
        float s = _StepMin;
        half x = CM_Smooth01(saturate((s * mk + s * vcG.a - s) / max(1 - s, 1e-4))) * vcG.r;
        half a = x * _AlphaScale;
        clip(a - _Cutoff);
        half3 Q = P * lerp(CM_FIRE_TEX(_PerturbTex, g1).r, 1, _PtcPert.x);
        half pw = pow(abs(vcG.a), _PtcPert.w);
        half3 N = (1 + abs(pw - 1) * _PtcPert.y * Q) * (1 + _PtcPert.z * Q);
        half3 C = CM_VdG(CM_FIRE_TEX(_MainTex, g2)).rgb;
        half3 X = lerp(C * _PtcColor.rgb, C * lerp(_PtcColor.rgb, 1, pw), _PtcMlt.x);
        return half4(CM_VdL(max(N * X, 0)), a);
    }
    if (f < 705.5)
    {
        // 705: B45-FLAREFADE (SrcAlpha / One, AlphaRef; GW2 has no fog, the additive fog to black stays): a lens-flare element faded toward
        // the screen edge by its world anchor lfworld (_PtcRot.xyz, Unity world, converted from GW2 units by the importer; the map frame
        // UNPROVEN) over fadeban (_PtcRotB.xy). 1498571 (9024) frame-blended (_FrameBlend 1), 1383306 (9a7b) not
        float4 p = mul(UNITY_MATRIX_VP, float4(_PtcRot.xyz, 1));
        float2 n = p.xy / max(abs(p.w), 1e-6);
        half fe = 1 - R7PStep(max(abs(n.x), abs(n.y)), _PtcRotB.x, _PtcRotB.y);
        half4 r = fe * CM_PtcTex(i) * vc;
        clip(r.a - _Cutoff);
        return r;
    }
    if (f < 706.5)
    {
        // 706: 1764851 (batch 49 3218, "TimeFlip"; SrcAlpha / InvSrcAlpha, AlphaRef, fog colour): a crssm (cols, rows, fps) clock flipbook
        // (u steps per frame, v per crssm.x frames), no crossfade; C = t0 vc, a = C.a soft17, rgb = 2 C. _PtcRot crssm
        float2 cr = max(_PtcRot.xy, 1e-4);
        float2 cell = 1 / cr;
        float2 uv = g0 * cell + float2(floor(frac(t * _PtcRot.z) * cr.x) * cell.x, floor(frac(t * _PtcRot.z / cr.y) * cr.y) * cell.y);
        half4 C = CM_VdG(CM_FIRE_TEX(_MainTex, uv)) * vcG;
        half a = C.a * soft;
        clip(a - _Cutoff);
        return half4(CM_VdL(2 * C.rgb), a);
    }
    if (f < 707.5)
    {
        // 707: 339332 (batch 49 dd1d, "StepCube"; SrcAlpha / InvSrcAlpha, AlphaRef, fog colour): family 10's step on t0 (uv1, _MainTex .r)
        // x vc.r fadedif; rgb = the cube (the reflection probe) at the normal map t2 (_BumpMap, uv0) scaled by sat(1 - t3) pscale (t3
        // _MaskTex at uv1) minus GW2's v1 (read as the view direction, UNPROVEN) squared x cubecol. _StepMin step, _AlphaScale fadedif,
        // _PtcRot.x pscale, _PtcColor cubecol
        float s = _StepMin;
        half a = CM_Smooth01(saturate((CM_FIRE_TEX(_MainTex, g1).r * s + vcG.a * s - s) / max(1 - s, 1e-4))) * vcG.r * _AlphaScale;
        clip(a - _Cutoff);
        half2 nr = CM_FIRE_TEX(_BumpMap, g0).rg * 2 - 1;
        half3 nT = half3(nr, sqrt(saturate(1 - dot(nr, nr))));
        half3 k = saturate(1 - CM_FIRE_TEX(_MaskTex, g1).rgb) * _PtcRot.x;
        float3 dView = nT * k - float3(0, 0, 1);
        float3 dir = mul((float3x3)UNITY_MATRIX_I_V, float3(dView.x, dView.y, -dView.z));
        half3 E = DecodeHDR(UNITY_SAMPLE_TEXCUBE_LOD(unity_SpecCube0, dir, 0), unity_SpecCube0_HDR);
        return half4(E * CM_VdL(_PtcColor.rgb), a);
    }
    if (f < 708.5)
    {
        // 708: 3707331 (batch 46 4759, B46-SCRTINT; AlphaRef, fog colour): family 60's flash-texel clock (flasht; x = floor(f cols), as the
        // code) picks a distortion texel (t3, _LayerTex) that scales the noise push (t0, _PerturbTex) of the colour (t2, _MainTex); tint
        // lerp(acolor, bcolor, the screen tile t1 (_MaskTex)) x vc. _PtcRot flasht, _PtcRotB distspd, _PtcMlt tiling, _PtcGlowA acolor,
        // _PtcGlowB bcolor, _PtcPert.x distsz
        float2 cr = max(_PtcRot.xy, 1e-4);
        float nn = cr.x * cr.y;
        float fr = frac(floor(_PtcRot.z) / nn + t * _PtcRot.w / nn);
        float2 d = CM_FIRE_TEX(_LayerTex, float2(floor(fr * cr.x), floor(fr * cr.y)) / cr + 1 / cr).rg * _PtcPert.x;
        float2 w = CM_FIRE_TEX(_PerturbTex, g0 * _PtcRotB.xy + t * _PtcRotB.w).rg;
        half4 C = CM_VdG(CM_FIRE_TEX(_MainTex, g0 + w * d));
        half4 K = lerp(_PtcGlowA, _PtcGlowB, CM_FIRE_TEX(_MaskTex, R7PScreen(i) * _PtcMlt.xy + t * _PtcMlt.zw).r) * vcG;
        half a = K.a * C.a;
        clip(a - _Cutoff);
        return half4(CM_VdL(C.rgb * K.rgb), a);
    }
    return CM_PtcTex(i) * vc;
}

#endif // CASTLEMIST_GW2_CENSUS_R7_PARTICLE_INCLUDED
