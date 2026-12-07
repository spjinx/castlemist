// castlemist: AMAT census round r5, particle families 500-599 (amat_census/read/batch_33.md, ps read 2026-11-07; integrated 2026-11-08).
// Included by GW2Particle.cginc before fragParticle, which calls CensusR5Particle for _PtcShader 500-599 (the result then takes
// CM_PtcFog like every family). Constants in _PtcPert / _PtcColor / _PtcGlowA (named per family).
//   500 tension     B33-TENSION, a liquid blob's alpha skin whose edge band bends the normal (SrcAlpha / InvSrcAlpha, AlphaRef):
//                   f00c 958055 (soft over depdist), be13 1762748 (the deptest / depthe band: _PtcEdge, set by the generic setup),
//                   509c 1876825 (= f00c + a sequential dye, deferred: shared:dye-forms, owner r4). k = vc.a, f = nfallof, a = T.a:
//                   A = sat(1 - (k - f)); w = smooth01(sat((A + 3f - a) / 3f)) smooth01(sat((a - A) / 3f)); B = sat(1 - k);
//                   s2 = smooth01(sat((B + f - a) / 2f)); o = sat((a - B) 100); n = the normal map (t1, _LayerTex); m = n s2 - n w surften;
//                   N1 = normalize(m + (-0.326078, -0.326078, 1)), N2 = normalize(m + (0.003922, 0.003922, 1)) (GW2's literal tilts, UNPROVEN
//                   intent); sp = |N1.V|^speccp.w; alpha = (sp speccp.x + opacity) smooth01(o) soft, discard below AlphaRef;
//                   rgb = 2 T vc + sp speccp.rgb + env(reflect(-V, N2)) envcol. A billboard has no tangent frame: the normal map is read
//                   in the camera-facing frame (V = its z), as family 100; env = the reflection probe (GW2's own cube is not exported).
//                   _PtcPert = (nfallof, surften, opacity, 0), _PtcColor = speccp (gamma rgb, w the power), _PtcGlowA = envcol (gamma)

#ifndef CASTLEMIST_GW2_CENSUS_R5_PARTICLE_INCLUDED
#define CASTLEMIST_GW2_CENSUS_R5_PARTICLE_INCLUDED

half4 CensusR5Particle(v2fP i, half4 vc, half4 vcG, half soft, float t)
{
    half4 o = CM_PtcTex(i) * vc;
    if (_PtcShader < 500.5)
    {
        half4 T = CM_PtcTex(i);
        half k = vcG.a, f = max(_PtcPert.x, 1e-4), a = T.a;
        half A = saturate(1 - (k - f));
        half w = CM_Smooth01(saturate((A + 3 * f - a) / (3 * f))) * CM_Smooth01(saturate((a - A) / (3 * f)));
        half B = saturate(1 - k);
        half s2 = CM_Smooth01(saturate((B + f - a) / (2 * f)));
        half ob = saturate((a - B) * 100);
        float3 n = UnpackNormalmapRGorAG(CM_TEX(_LayerTex, i.uv01.xy));
        float3 m = n * s2 - n * w * _PtcPert.y;
        float3 N1 = normalize(m + float3(-0.326078, -0.326078, 1));
        float3 N2 = normalize(m + float3(0.003922, 0.003922, 1));
        half sp = pow(abs(N1.z), max(_PtcColor.w, 1e-3));
        half al = (sp * _PtcColor.x + _PtcPert.z) * CM_Smooth01(ob) * soft;
        clip(al - _Cutoff);
        // the reflection in the camera-facing frame (x right, y up, z toward the camera), to world
        float3 Rv = 2 * N2.z * N2 - float3(0, 0, 1);
        float3 Rw = normalize(Rv.x * UNITY_MATRIX_V[0].xyz + Rv.y * UNITY_MATRIX_V[1].xyz + Rv.z * UNITY_MATRIX_V[2].xyz);
        half3 env = DecodeHDR(UNITY_SAMPLE_TEXCUBE(unity_SpecCube0, Rw), unity_SpecCube0_HDR);
        half3 Tg = IsGammaSpace() ? T.rgb : LinearToGammaSpace(max(T.rgb, 0));
        half3 rgb = 2 * Tg * vcG.rgb + sp * _PtcColor.rgb;
        o = half4(CM_VdL(rgb) + env * CM_VdL(_PtcGlowA.rgb), al);
    }
    return o;
}

#endif
