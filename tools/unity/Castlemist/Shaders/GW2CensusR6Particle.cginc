// castlemist: AMAT census round r6 (batches 38-43; amat_census/read/batch_NN.md, ps read 2026-11-07), Castlemist/GW2 Particle's
// families 600-699. Included by GW2Particle.cginc before fragParticle; the routing is CastlemistCensusR6.cs. Gamma inside, the
// colour converted at the end; the caller fogs (CM_PtcFog).
//   600  1861861 (batch 38 b1ec, One / InvSrcColor): family 1 soft (17) + a colour lookup at the sprite's own rg: x = 4 T.rgb
//        lut(T.rg).rgb vc.rgb (lut = _VdTex, GW2 UV), L = sat(6 lum(T)), A = T.a vc.a soft; out (L Dye(x) A, A). The sequential
//        dye (mask t2): _PtcDye 1 (census phase 3)
//   601  2659982 / 3441915 (batch 38 3562 / 6c95, One / InvSrcColor, no soft): c = T vc, x = 2 c.rgb; out (x sat(4 lum(x)) c.a, c.a).
//        out (Dye(x) sat(4 lum(x)) c.a, c.a): the weighted dye (mask t1 / t0), _PtcDye 2 (census phase 3)

#ifndef CASTLEMIST_GW2_CENSUS_R6_PARTICLE_INCLUDED
#define CASTLEMIST_GW2_CENSUS_R6_PARTICLE_INCLUDED

half4 CensusR6Particle(v2fP i, half4 vc, half soft, float t)
{
    half4 T = CM_PtcGamma(CM_PtcTex(i));
    half4 vg = CM_PtcGamma(vc);
    half3 rgb;
    half a;
    if (_PtcShader < 600.5)
    {
        half3 lut = CM_PtcGamma(CM_FIRE_TEX(_VdTex, T.rg)).rgb;
        a = T.a * vc.a * soft;
        // census phase 3: the sequential dye (mask t2 = _SwB) on x = 4 T lut vc, before L (CM_PtcDyeL in gamma here; 0 = off)
        half3 xg = 4.0 * T.rgb * lut * vg.rgb;
        half3 xd = IsGammaSpace() ? CM_PtcDyeL(i, xg, 0, false) : LinearToGammaSpace(max(CM_PtcDyeL(i, GammaToLinearSpace(max(xg, 0)), 0, false), 0));
        rgb = saturate(6.0 * dot(T.rgb, half3(0.3, 0.59, 0.11))) * xd * a;
    }
    else
    {
        half4 c = T * vg;
        half3 x = 2.0 * c.rgb;
        a = c.a;
        // census phase 3: the weighted dye of x (mask _SwB), x sat(4 lum(x)) of the undyed x (`_DyeLumSrc` 1)
        half3 xd = IsGammaSpace() ? CM_PtcDyeL(i, x, 0, false) : LinearToGammaSpace(max(CM_PtcDyeL(i, GammaToLinearSpace(max(x, 0)), 0, false), 0));
        rgb = xd * saturate(4.0 * dot(x, half3(0.3, 0.59, 0.11))) * c.a;
    }
    if (!IsGammaSpace()) rgb = GammaToLinearSpace(max(rgb, 0));
    return half4(rgb, a);
}

#endif
