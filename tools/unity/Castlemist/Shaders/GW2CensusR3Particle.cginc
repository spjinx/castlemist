// castlemist: AMAT census round r3 (batches 21-25; amat_census/read/batch_NN.md, ps read 2026-11-07), the Castlemist/GW2 Particle side.
// Included by GW2Particle.cginc before fragParticle; its hook returns CensusR3Particle for _PtcShader 300-399 (fogged here).
//   300 prism-crystal variants (family 62, 1377175's ps): _PtcSub 300 1821528, 301 2117040, 302 2037893 / 2037981, 303 2140047
//   301 simple census sprites: _PtcSub 300 2599380, 301 909345, 302 2599957
// No texture property of its own: the existing particle slots (CastlemistCensusR3.cs binds them). GW2 maths in gamma. ModelColor (MC) is
// _PtcColor for family 301: (0.5, 0.5, 0.5, 1) at rest, 2 MC.rgb = 1 (UNPROVEN on effects).

#ifndef CASTLEMIST_GW2_CENSUS_R3_PARTICLE
#define CASTLEMIST_GW2_CENSUS_R3_PARTICLE

half4 CensusR3Particle(v2fP i, half4 vc, half4 vcG, half soft, float t)
{
    if (_PtcShader < 300.5)
    {
        // 300: 1377175's prism crystal (family 62) with the census deltas (ps 76 / 88 read 2026-11-07). Opaque; slots per sub (C#):
        // T _MainTex, normal _LayerTex (NormalMap import), parallax _MaskTex, prism _AddTex, glow _FlowTex, ramp _RampTex, palette _PerturbTex.
        // _PtcPert = (prsmspd, prsmfad, parptrb, pardist), _PtcColor = parcol, _PtcLitK = speccp, _CxA = priscol, _CxB = (glowcol, rmpofst),
        // _CxC = (glowmul, dyesat, parmult), _CxD.xy = dyedot, _CxE = 100 dpthval (GW2 units), _CxF = (dpthcol, scnefog.x)
        bool s0 = _PtcSub < 300.5, s1 = _PtcSub > 300.5 && _PtcSub < 301.5, sGlow = _PtcSub > 301.5;
        float2 g0 = CM_FireG(i.uv01.xy);
        half4 c = CM_TEX(_MainTex, i.uv01.xy);
        half3 cg = IsGammaSpace() ? c.rgb : LinearToGammaSpace(max(c.rgb, 0));
        float d = i.frameB.w;                                                                     // camera distance, GW2 units
        half F = 1;
        if (s0)
        {
            // 1821528: T = t0 vc (rgba); near fade A over dpthval.xy, G = smooth01(sat((A - 0.2) 5)), cut T.a G at 0.5; far fade F over .zw
            half4 Tv = half4(cg, c.a) * vcG;
            half A = max(0, 1 - CM_Smooth01(saturate((d - _CxE.x) / max(_CxE.y - _CxE.x, 1e-4))));
            half G = CM_Smooth01(saturate((A - 0.2) * 5));
            clip(Tv.a * G - 0.5);
            F = max(0, 1 - CM_Smooth01(saturate((d - _CxE.z) / max(_CxE.w - _CxE.z, 1e-4))));
            cg = Tv.rgb;
        }
        else if (s1 || sGlow)
        {
            clip(c.a - 0.5);                                                                      // T.a alone (no vc.a)
            cg *= vcG.rgb;                                                                        // 2 T vc.rgb as 1377175 (UNPROVEN for 2117040)
        }
        half3 C = 2 * cg;
        float2 nt2 = UnpackNormalmapRGorAG(CM_TEX(_LayerTex, i.uv01.xy)).xy;
        float2 n = float2(nt2.x, -nt2.y);
        float3 nt = normalize(float3(nt2, sqrt(max(1 - dot(nt2, nt2), 0))));
        float3 N = nt.x * UNITY_MATRIX_V[0].xyz + nt.y * UNITY_MATRIX_V[1].xyz + nt.z * UNITY_MATRIX_V[2].xyz;
        float3 L = _WorldSpaceLightPos0.xyz;
        L = dot(L, L) > 1e-8 ? normalize(L) : float3(0, 1, 0);
        float3 V = normalize(_WorldSpaceCameraPos - i.worldPos);
        float3 H = normalize(V + L);
        float3 Ng = float3(N.x, N.z, -N.y), Hg = float3(H.x, H.z, -H.y);
        half3 spec = pow(saturate(dot(Ng.xzy, Hg)), _PtcLitK.w) * _PtcLitK.rgb;                   // as family 62 (UNPROVEN axis swap)
        float3 pv = mul(UNITY_MATRIX_V, float4(i.worldPos, 1)).xyz / max(_UnityScale, 1e-6);
        float2 sdir = -pv.xy / sqrt(dot(pv, pv) + 1);
        float2 vt = float2(dot(V, UNITY_MATRIX_V[0].xyz), -dot(V, UNITY_MATRIX_V[1].xyz));
        half3 Par = CM_FIRE_TEX(_MaskTex, (sdir * 2 - 1) - (vt * 2 - 1) * _PtcPert.w + n * _PtcPert.z).rgb * _PtcColor.rgb;
        half3 rgb = C + 2 * Par + spec;
        if (!s0)
        {
            // the prism: 2117040 / 2037893 x 2 priscol (1377175: x prsmfad)
            float sn, cs;
            sincos(t * _PtcPert.x, sn, cs);
            float2 q = float2(sn * n.y - cs * n.x, -(cs * n.y + sn * n.x));
            float3 nv = float3(0, 0, -1);
            half fr = max(1 - pow(abs(nv.z + 1), 0.711497), 0);
            rgb += CM_FIRE_TEX(_AddTex, (q + nv.xy + 1) * 0.5).rgb * 2 * _CxA.rgb * fr;
        }
        if (s1)
        {
            // 2117040: + 2 glowmul t6(uv0).rgb vc.a; c = lerp(c, pal(t0 @ dyedot) c, dyesat) parmult (the palette: a runtime composite,
            // white when unbound, UNPROVEN)
            half3 Gl = CM_TEX(_FlowTex, i.uv01.xy).rgb;
            if (!IsGammaSpace()) Gl = LinearToGammaSpace(max(Gl, 0));
            rgb += 2 * _CxC.x * Gl * vcG.a;
            half3 pal = CM_TEX(_PerturbTex, float2(_CxD.x, 1 - _CxD.y)).rgb;
            if (!IsGammaSpace()) pal = LinearToGammaSpace(max(pal, 0));
            rgb = lerp(rgb, pal * rgb, _CxC.y) * _CxC.z;
        }
        else if (sGlow)
        {
            // 2037893 / 2037981: + 2 t5(uv0).rgb glowcol vc.a; 2140047 (_PtcSub 303): x the ramp at u = v = clamp(vc.a + rmpofst, .01, .99)
            half3 Gl = CM_TEX(_FlowTex, i.uv01.xy).rgb;
            if (!IsGammaSpace()) Gl = LinearToGammaSpace(max(Gl, 0));
            half3 g = 2 * Gl * _CxB.rgb * vcG.a;
            if (_PtcSub > 302.5)
            {
                float r = clamp(vcG.a + _CxB.w, 0.01, 0.99);
                half3 R = CM_TEX(_RampTex, float2(r, 1 - r)).rgb;
                if (!IsGammaSpace()) R = LinearToGammaSpace(max(R, 0));
                g *= R;
            }
            rgb += g;
        }
        half4 o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), 1);
        if (s0)
        {
            // 1821528 replaces GW2's fog: out = lerp(lerp(dpthcol, fogcol, scnefog.x), col, F)
            half3 dc = IsGammaSpace() ? _CxF.rgb : GammaToLinearSpace(max(_CxF.rgb, 0));
            o.rgb = lerp(lerp(dc, unity_FogColor.rgb, _CxF.w), o.rgb, F);
            return o;
        }
        return CM_PtcFog(i, o);
    }
    // 301: simple census sprites (gamma; colour converted at the end). MC = _PtcColor
    half4 T = CM_PtcTex(i);
    half3 Tg = IsGammaSpace() ? T.rgb : LinearToGammaSpace(max(T.rgb, 0));
    half a = T.a * vcG.a * soft;
    half3 rgb;
    if (_PtcSub < 300.5)
    {
        // 2599380 (batch 23; premultiplied): a = T.a vc.a soft(dfadevl); out (2 T.rgb MC vc.rgb a, a).
        // 2026-11-19: x vc.rgb. The batch-23 reading dropped it (UNPROVEN then); the shader facts (WP01 decoder) show
        // vertex colour xyzw feeding the colour. It is also how a placement's ModelColor reaches the sprite
        // (PropColors puts 2 MC in the start colour): Janthir Syntri's GlowCloud 2599381 is a faint violet haze
        // (ModelColor 18,13,43), drawn full white without it.
        rgb = 2 * Tg * _PtcColor.rgb * vcG.rgb * a;
    }
    else
    {
        // 909345 (301; = 19255 x 2 MC): rgb = 2 T vc 2 MC; 2599957 (302; = 1601524 pass 0): rgb = 2 T MC. a = T.a vc.a soft, AlphaRef
        clip(a - _Cutoff);
        rgb = _PtcSub < 301.5 ? 4 * Tg * vcG.rgb * _PtcColor.rgb : 2 * Tg * _PtcColor.rgb;
    }
    half4 o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), a);
    return CM_PtcFog(i, o);
}

#endif
