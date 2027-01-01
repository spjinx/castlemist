// castlemist: AMAT census round r8 (batches 50-55; amat_census/read/batch_5N.md, ps read 2026-11-07), the particle families
// 800-899 of "Castlemist/GW2 Particle". Included by GW2Particle.cginc before fragParticle, which hands every _PtcShader in
// [800, 900) to CensusR8Particle (it returns the final, fogged colour). Routing: Editor/CastlemistCensusR8.cs.
// Conventions as GW2Particle.cginc: g = GW2 UVs (v down), GW2 maths in gamma (CM_VdG / CM_VdL), coverage kept linear
// (CM_PtcCov), vc read as a parameter in gamma (vcG). Constants: _R8A.._R8C (new, r8) and _CxA.._CxH (per family).
// On a billboard GW2's uv1 / second UV sets are per-particle randoms here (GW2Particle.cginc's header): every family that
// the spec reads at "uv1" reads uv0 instead and says so (the emitter's flag decides, see gw2-proofs-materials.md).
//   800 r8 sprite variants (_R8Sub): 1 2155923 band fade; 2 728762 palette texel; 3-6 the three-octave noise (905467,
//       1823840, 1767248, 1195109); 7 1201684 distance window; 8 1998538 glow map; 9 665509 unlit flow ramp; 10 the lum4
//       sprites 2083334 / 2083333 / 2190884 / 2140535 / 1862117 (their SEQ2 dye: shared:dye forms (owner r4)); 11 1823021
//       distance tint; 12 1009033 raw perturb; 13 1823002 distance-ramped perturb; 14 1761637 rgb without T.a; 15 58330
//       perturbed fade; 16 2038769 layer multiply step; 17 1493042 u-scroll step; 18 591743 distance fade; 19 959284 fade
//       x fadedif; 20 the hsgldr sprites 1766915 / 1862146 / 2010185 (their dye: shared:dye forms (owner r4)); 21 575910 /
//       591319 flow tint options; 22 3567075 premultiplied perturb glow (its dye texel t4 not read: white)
//   801 1765282 view-space projected tile; 802 1001073 / 958021 pulse ramp; 803 2185833 glow dye (dye: shared:dye forms
//       (owner r4)); 804 3769529 dissolve edge; 805 1761769 scroll-pair lerp
#ifndef CASTLEMIST_GW2_CENSUS_R8_PARTICLE_INCLUDED
#define CASTLEMIST_GW2_CENSUS_R8_PARTICLE_INCLUDED

#ifndef CM_R8_UNIFORMS
#define CM_R8_UNIFORMS
float _R8Sub;
float4 _R8A, _R8B, _R8C;   // census r8 constants (per family / mode)
#endif

// GW2's smooth01(sat((x - a) / (b - a))); D3D's x / 0 gives the step x > a when b = a
float R8SStep(float x, float a, float b)
{
    float d = b - a;
    return abs(d) > 1e-6 ? CM_Smooth01(saturate((x - a) / d)) : (x > a ? 1 : 0);
}
float3 R8SStep3(float3 x, float a, float b) { return float3(R8SStep(x.r, a, b), R8SStep(x.g, a, b), R8SStep(x.b, a, b)); }
half R8Lum(half3 c) { return dot(c, half3(0.3, 0.59, 0.11)); }
// smooth01(sat((scene - z) / D)), D in Unity units; 1 without a depth texture
half R8PtcSoft(float4 screenPos, float D)
{
    if (_CameraDepthTexture_TexelSize.z <= 16 || D <= 0) return 1;
    float scene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE_PROJ(_CameraDepthTexture, UNITY_PROJ_COORD(screenPos)));
    return CM_Smooth01(saturate((scene - screenPos.z) / D));
}
// shared:dye forms: the SEQ2 / constant 2-channel (hsgldr a..f) dye on a gamma colour. Census phase 3: wired to r1's particle dye
// controls (CensusPtcDyeTab): _PtcDye 1 = sequential with the mask t1 at uv0 (r8's _MaskTex; only .rg matter, the hsgldr rows fill 1-2),
// 3 = the constant weights _PtcDyeK (dyechan); 0 = identity (the name kept for its call sites)
static float2 cm_R8DyeUV = 0;
half3 R8DyeDeferred(half3 c)
{
    half4 k = _PtcDye > 2.5 ? (half4)_PtcDyeK : CM_TEX(_MaskTex, cm_R8DyeUV);
    return _PtcDye > 0.5 ? CM_DyeG(c, k, true, 1) : c;
}
// a final colour without GW2's fog (the groups that write none): CM_PtcFog's gamma comp and clamp only
half4 R8PtcNoFog(half4 c) { return saturate(CM_GammaComp(c)); }

half4 CensusR8Particle(v2fP i, half4 vc, half4 vcG, half soft, float t)
{
    cm_R8DyeUV = i.uv01.xy;   // census phase 3: R8DyeDeferred's mask uv
    half3 x2 = unity_ColorSpaceDouble.rgb;
    float2 g0 = CM_FireG(i.uv01.xy);
    float us = max(_UnityScale, 1e-6);
    half4 o = 0;
    if (_PtcShader < 800.5)
    {
        int sub = (int)round(_R8Sub);
        if (sub == 1)
        {
            // 2155923 (batch 50 09d3; SrcAlpha / One, fog black): 339022's sibling: band = s max(1 - s^deppow, 0), s = soft(depdis); a = band T.a
            // vc.a; rgb = 2 T. GW2's scene-alpha (stencil-id low bit) discard is not ported. _R8A.x deppow
            half4 T = CM_PtcTex(i) * vc;
            half b = soft * max(1 - pow(max(soft, 1e-5), _R8A.x), 0);
            half a = b * T.a;
            clip(a - max(_Cutoff, 1e-5));
            o = half4(T.rgb * x2, a);
        }
        else if (sub == 2)
        {
            // 728762 (batch 50 35e1; One / InvSrcColor): rgb = 4 T U vc a, a = vc.a soft (T.a unused); U = one texel of t1 (_LayerTex) at the
            // constant uvcoord (_R8A.xy, GW2 uv; bilinear here, UNPROVEN against a point read)
            half4 T = CM_FIRE_TEX(_MainTex, g0);
            half3 U = CM_FIRE_TEX(_LayerTex, _R8A.xy).rgb;
            half a = vc.a * soft;
            o = half4(T.rgb * U * vc.rgb * x2 * x2 * CM_PtcCov(a), a);
        }
        else if (sub >= 3 && sub <= 6)
        {
            // the three-octave noise (batch 50 _PtcNoise3; t1 noise in _MaskTex): n = N((b + r1) / 2 + s).r N(b + r2 + s).g N(2 (b + r2.yx) + s).b,
            // b = uv0 uvscale (_R8A.xy), s = frac(t uvscrol) (_R8A.zw); r1 / r2 = the particle's randoms (uv1, v1.xy: UNPROVEN mapping)
            float2 s = frac(t * _R8A.zw), b = g0 * _R8A.xy;
            float2 r1 = i.uv01.zw, r2 = i.uv23.zw;
            half n = CM_FIRE_TEX(_MaskTex, (b + r1) * 0.5 + s).r * CM_FIRE_TEX(_MaskTex, b + r2 + s).g * CM_FIRE_TEX(_MaskTex, (b + r2.yx) * 2 + s).b;
            half4 T = CM_PtcTex(i);
            if (sub == 3)
            {
                // 905467 (family 4): a = n T.a vc.a soft, AlphaRef; rgb = 2 T vc; fog to colour
                half a = n * T.a * vc.a * soft;
                clip(a - _Cutoff);
                o = half4(T.rgb * vc.rgb * x2, a);
            }
            else if (sub <= 5)
            {
                // 1823840 (4, family 1) / 1767248 (5, alpha 0): a = soft n T.a vc.a; rgb = 2 T vc a; fog black
                half a = soft * n * T.a * vc.a;
                o = half4(T.rgb * vc.rgb * x2 * CM_PtcCov(a), sub == 5 ? 0 : a);
            }
            else
            {
                // 1195109 (6, family 2): (2 n T vc.rgb vc.a, n T.a vc.a) soft, all four x (1 - fog) (the alpha's fog not ported)
                o = half4(n * T.rgb * vc.rgb * x2 * CM_PtcCov(vc.a * soft), n * T.a * vc.a * soft);
            }
        }
        else if (sub == 7)
        {
            // 1201684 (batch 50 b1f0; One / InvSrcColor): rgb = 2 T vc f a, a = soft(deptest) T.a vc.a (alpha not x f); f = sstep(z; 500, 1100)
            // sstep(z; 3500, 2500), z the view depth in GW2 units (v0.z: UNPROVEN that it is the eye depth)
            float z = i.screenPos.z / us;
            half f = R8SStep(z, 500, 1100) * R8SStep(z, 3500, 2500);
            half4 T = CM_PtcTex(i);
            half a = soft * T.a * vc.a;
            o = half4(T.rgb * vc.rgb * x2 * f * CM_PtcCov(a), a);
        }
        else if (sub == 8)
        {
            // 1998538 (batch 50 bf47; One / One, fog black): rgb = band 2 T vc G glowcol glowint (no T.a), o.w = glowcol.w; band = the
            // deptest / depthe band (soft, _PtcEdge). GW2 reads T at uv1 (uv0 here), G = t1 (_LayerTex) at uv0.
            // _R8A glowcol (gamma), _R8B.x glowint
            half3 T = CM_VdG(CM_FIRE_TEX(_MainTex, g0)).rgb;
            half3 G = CM_VdG(CM_FIRE_TEX(_LayerTex, g0)).rgb;
            o = half4(CM_VdL(2 * T * vcG.rgb * G * _R8A.rgb * _R8B.x) * soft, _R8A.w);
        }
        else if (sub == 9)
        {
            // 665509 (batch 50 2eac): 665567's flow and colour (family 16 mode 6) with no light: T at uv0 + ageramp(vc.r, vc.g).rg flowpow
            // (flow(uv0 flowuvs) x 2 - 1); rgb = 2 ageramp(vc.r, vc.b) T a, a = T.a vc.a soft; alpha 0. _Flow (flowuvs, flowpow)
            float2 F = CM_FIRE_TEX(_FlowTex, g0 * _Flow.x).rg * 2 - 1;
            half2 R1 = CM_TEX_CLAMP(_LayerTex, vcG.rg).rg;
            half4 c = CM_FIRE_TEX(_MainTex, g0 + R1 * _Flow.y * F);
            half3 R2 = CM_TEX_CLAMP(_LayerTex, vcG.rb).rgb;                                        // ageramp, a gamma colour (raw)
            half a = c.a * vc.a * soft;
            o = half4(CM_VdL(2 * R2 * CM_VdG(c).rgb) * CM_PtcCov(a), 0);
        }
        else if (sub == 10)
        {
            // the lum4 sprites (batches 50 / 53): lum4 = sat(4 lum(T)) of the untinted T. _R8A.x: 0 2083334 / 2083333 (rgb = lum4 Dye(2 T vc),
            // a = soft T.a vc.a, premultiplied); 1 2190884 (rgb = 2 lum4 normalize(max(Dye(2 T vc), 0.001))); 2 2140535 ((2 lum4 Dye(T) vc,
            // T.a) vc.a, no soft); 3 1862117 ((Dye(T), T.a) vc.a). Dye = SEQ2 (mask t1 .rg, rows hsgldr a..f): shared:dye forms (owner r4)
            half4 T = CM_PtcTex(i);
            half3 Tg = CM_VdG(T).rgb;
            half l4 = saturate(4 * R8Lum(Tg));
            int m = (int)round(_R8A.x);
            if (m == 0 || m == 1)
            {
                half3 c = R8DyeDeferred(2 * Tg * vcG.rgb);
                half3 rgb = m == 0 ? l4 * c : 2 * l4 * normalize(max(c, 0.001));
                half a = soft * T.a * vc.a;
                o = half4(CM_VdL(rgb) * CM_PtcCov(a), a);
            }
            else
            {
                half3 c = R8DyeDeferred(Tg);
                half3 rgb = m == 2 ? 2 * l4 * c * vcG.rgb : c;
                o = half4(CM_VdL(rgb) * CM_PtcCov(vc.a), T.a * vc.a);
            }
        }
        else if (sub == 11)
        {
            // 1823021 (batch 50 102e; One / InvSrcColor): kx = 1 - sstep(z; 100 dpthval.z, 100 dpthval.w), ky = sstep(1 - sstep(z; 100 dpthval.x,
            // 100 dpthval.y); 0.2, 0.4), z = v1.z (the view depth in GW2 units: UNPROVEN); a = ky soft T.a vc.a; rgb = lerp(lerp(dpthcol, the fog
            // colour, scnefog), 2 T vc, kx) a; no other fog. _R8A dpthval, _R8B dpthcol (gamma), _R8C.x scnefog
            float z = i.screenPos.z / us;
            half kx = 1 - R8SStep(z, 100 * _R8A.z, 100 * _R8A.w);
            half ky = R8SStep(1 - R8SStep(z, 100 * _R8A.x, 100 * _R8A.y), 0.2, 0.4);
            half4 T = CM_PtcTex(i);
            half a = ky * soft * T.a * vc.a;
            half3 fogG = IsGammaSpace() ? unity_FogColor.rgb : LinearToGammaSpace(max(unity_FogColor.rgb, 0));
            half3 rgb = lerp(lerp(_R8B.rgb, fogG, _R8C.x), 2 * CM_VdG(T).rgb * vcG.rgb, kx);
            return R8PtcNoFog(half4(CM_VdL(rgb) * CM_PtcCov(a), a));
        }
        else if (sub == 12)
        {
            // 1009033 (batch 51 4f0a; stored blend One / One, reverse subtract: it darkens): C = T(uv0 + perturb(uv1).rg difptrb) vc, raw rg (not x 2 - 1);
            // rgb = 2 C C.a, alpha 0, no depth fade. The perturb is read at uv0 (GW2: uv1). _R8A.x difptrb
            half2 P = CM_FIRE_TEX(_PerturbTex, g0).rg;
            half4 C = CM_FIRE_TEX(_MainTex, g0 + P * _R8A.x) * vc;
            o = half4(C.rgb * x2 * CM_PtcCov(C.a), 0);
        }
        else if (sub == 13)
        {
            // 1823002 (batch 51 2ece; One / InvSrcColor): k = smooth01(sat((d - 1) / (2 difptrb fadedis - 1))), d the camera distance (GW2 units;
            // -v1.z UNPROVEN); rgb = 2 T(uv0 + k P) vc, P = perturb((u, v + t pscrlv) pscale) x 2 - 1; a = soft T(uv0).a vc.a (unperturbed).
            // _R8A (pscale, pscrlv, difptrb fadedis)
            float d = i.frameB.w;
            half k = CM_Smooth01(saturate((d - 1) / (2 * _R8A.z - 1)));
            float2 P = CM_FIRE_TEX(_PerturbTex, float2(g0.x, g0.y + t * _R8A.y) * _R8A.x).rg * 2 - 1;
            half3 C = CM_FIRE_TEX(_MainTex, g0 + k * P).rgb;
            half a = soft * CM_FIRE_TEX(_MainTex, g0).a * vc.a;
            o = half4(C * vc.rgb * x2 * CM_PtcCov(a), a);
        }
        else if (sub == 14)
        {
            // 1761637 (batch 54 f797; One / InvSrcColor, fog black): rgb = 2 T vc vc.a opacity (no T.a), a = T.a vc.a; no soft. _R8A.x opacity
            half4 T = CM_PtcTex(i);
            o = half4(T.rgb * vc.rgb * x2 * CM_PtcCov(vc.a * _R8A.x), T.a * vc.a);
        }
        else if (sub == 15)
        {
            // 58330 (batch 54 5fad; SrcAlpha / InvSrcAlpha, fog to colour): family 4 (x 2 vc, AlphaRef) at uv0 + 2 (perturb(uv1).rg - 0.5)
            // perturb mask(uv0).rg sat(1 - v); the perturb (t1) at uv0 (GW2: uv1), the mask t2 (_MaskTex). _R8A.x perturb
            float2 P = CM_FIRE_TEX(_PerturbTex, g0).rg;
            float2 M = CM_FIRE_TEX(_MaskTex, g0).rg;
            float2 g = g0 + 2 * (P - 0.5) * _R8A.x * M * saturate(1 - g0.y);
            half4 T = CM_FIRE_TEX(_MainTex, g) * vc;
            half a = T.a * soft;
            clip(a - _Cutoff);
            o = half4(T.rgb * x2, a);
        }
        else if (sub == 16 || sub == 17)
        {
            float s = _R8A.x, k = 1.0 / max(1.0 - s, 1e-4);
            if (sub == 16)
            {
                // 2038769 (batch 52 dfb0; One / InvSrcColor): T = B lerp(C, 1, K.r), B = t0, C = t1 (_LayerTex), K = t2 (_MaskTex .r) (B and K at
                // uv1: read at uv0); A = smooth01(sat((s T.a + s vc.a - s) / (1 - s))) vc.r fadedif; out (T A, A), no soft, no x 2.
                // _R8A (step, fadedif)
                half4 T = CM_FIRE_TEX(_MainTex, g0) * lerp(CM_FIRE_TEX(_LayerTex, g0), 1, CM_FIRE_TEX(_MaskTex, g0).r);
                half A = CM_Smooth01(saturate(k * (s * T.a + s * vcG.a - s))) * vcG.r * _R8A.y;
                o = half4(T.rgb * CM_PtcCov(A), A);
            }
            else
            {
                // 1493042 (batch 52 e44f; SrcAlpha / InvSrcAlpha, fog to colour): m = T(u, sat(v)).a; A = the step of m with vc.a x vc.r fadedif,
                // AlphaRef; rgb = T(u + t uvspeed, v) (no A, no vc, no soft). _R8A (step, fadedif, uvspeed)
                half m = CM_FIRE_TEX(_MainTex, float2(g0.x, saturate(g0.y))).a;
                half A = CM_Smooth01(saturate(k * (s * m + s * vcG.a - s))) * vcG.r * _R8A.y;
                clip(A - _Cutoff);
                o = half4(CM_FIRE_TEX(_MainTex, float2(g0.x + t * _R8A.z, g0.y)).rgb, A);
            }
        }
        else if (sub == 18)
        {
            // 591743 (batch 52 e789; One / InvSrcColor, no fog): k = 1 - sstep(d; fdistn, fdistf), d the camera distance (GW2 units; v0.z
            // UNPROVEN); c = T vc, a = soft c.a; out (2 c a k, a). _R8A (fdistn, fdistf)
            half k = 1 - R8SStep(i.frameB.w, _R8A.x, _R8A.y);
            half4 c = CM_PtcTex(i) * vc;
            half a = soft * c.a;
            return R8PtcNoFog(half4(c.rgb * x2 * CM_PtcCov(a) * k, a));
        }
        else if (sub == 19)
        {
            // 959284 (batch 52 61e6; SrcAlpha / InvSrcAlpha, fog to colour): 19255 x fadedif: a = soft T.a vc.a fadedif, AlphaRef; rgb = 2 T vc
            half4 c = CM_PtcTex(i) * vc;
            half a = soft * c.a * _R8A.x;
            clip(a - _Cutoff);
            o = half4(c.rgb * x2, a);
        }
        else if (sub == 20)
        {
            // the hsgldr sprites (batch 52): c = T vc (no x 2), A = c.a fadedif, no soft; _R8A.y: 0 1766915 (AlphaRef; (Dye(c), A), fog to colour),
            // 1 1862146 ((Dye(c) A, A)), 2 2010185 ((Dye(2 c) lum4(T) A, A)). Dye = shared:dye forms (owner r4). _R8A.x fadedif
            half4 T = CM_PtcTex(i);
            half3 c = CM_VdG(T).rgb * vcG.rgb;
            half A = T.a * vc.a * _R8A.x;
            int m = (int)round(_R8A.y);
            if (m == 0) { clip(A - _Cutoff); o = half4(CM_VdL(R8DyeDeferred(c)), A); }
            else if (m == 1) o = half4(CM_VdL(R8DyeDeferred(c)) * CM_PtcCov(A), A);
            else o = half4(CM_VdL(R8DyeDeferred(2 * c) * saturate(4 * R8Lum(CM_VdG(T).rgb))) * CM_PtcCov(A), A);
        }
        else if (sub == 21)
        {
            // 575910 / 591319 (batch 52 7cea / 921d; SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour): family 90's tint with k = |vc.r flowt|^flowp,
            // p = perturb(uv0).rg x 2 - 1 (t1, static) [+ flowd (F.gr x 2 - 1), F = t3 at (uv0 + frac(t (flowdu, flowdv))) flowds: 575910,
            // _R8C.x 1]; T = T(uv0 + k p); a = T.a mask(uv0).r vc.a (no soft); rgb = 2 T lerp(vcolori, vcoloro, sstep(vc.g; min, max)).
            // _R8A (flowt, flowp, min, max), _R8B (flowds, flowdu, flowdv, flowd), _PtcGlowA / B vcolori / vcoloro (gamma)
            half kf = pow(abs(vcG.r * _R8A.x), _R8A.y);
            float2 p = CM_FIRE_TEX(_PerturbTex, g0).rg * 2 - 1;
            if (_R8C.x > 0.5) p += _R8B.w * (CM_FIRE_TEX(_FlowTex, (g0 + frac(t * _R8B.yz)) * _R8B.x).gr * 2 - 1);
            half4 T = CM_FIRE_TEX(_MainTex, g0 + kf * p);
            half a = T.a * CM_FIRE_TEX(_MaskTex, g0).r * vc.a;
            clip(a - _Cutoff);
            half3 C = lerp(_PtcGlowA.rgb, _PtcGlowB.rgb, R8SStep(vcG.g, _R8A.z, _R8A.w));
            o = half4(T.rgb * CM_VdL(C) * x2, a);
        }
        else if (sub == 22)
        {
            // 3567075 (batch 51 1a39; One / InvSrcAlpha, no AlphaRef, fog black): family 15's perturbed glow (1654238) with the glow x Dt (one
            // texel of a dye palette t4 at dyedotb: not read, white; UNPROVEN point vs bilinear) and the output premultiplied: (c soft vc.a,
            // step vc.r soft); soft over dpthfad (_DepDist). _PtcPert (ptscale, ptamnt), _PtcPertSpeed (xspeed, yspeed, xadd, yadd)
            float2 off = t * _PtcPertSpeed.xy + _PtcPertSpeed.zw;
            float2 pr = CM_FIRE_TEX(_PerturbTex, g0 * _PtcPert.x + off).xy * 2 - 1;
            float2 g2 = g0 + CM_FIRE_TEX(_MaskTex, g0).xy * pr * vcG.b * _PtcPert.y;
            half4 c = CM_VdG(CM_FIRE_TEX(_MainTex, g2));
            half3 G = CM_VdG(CM_FIRE_TEX(_LayerTex, g2)).rgb;
            float s = _StepMin;
            half A = CM_Smooth01(saturate((s * c.a + s * vcG.a - s) / max(1 - s, 1e-4))) * vcG.r * soft;
            half4 gc = lerp(_PtcGlowA, _PtcGlowB, vcG.g);
            half3 rgb = c.rgb + (2 * G * gc.rgb + 0.001) * gc.a;
            o = half4(CM_VdL(rgb) * CM_PtcCov(soft * vc.a), A);
        }
        else o = CM_PtcTex(i) * vc;
    }
    else if (_PtcShader < 801.5)
    {
        // 801: 1765282 (batch 51 b0c4; SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour): a view-space tile about the model origin. e = (-d.x, d.y)
        // / 120, d = the origin - the pixel in view space (GW2 units; families 53 / 91's construction, UNPROVEN axes); n = t2 (_VdTex, raw rg) x 2 - 1;
        // F = t1 (_PerturbTex) at uv0 + e / normal.xy + frac(t normal.zw) + n distamt.y; C = t0 at F distamt.x + n distamt.z + e / macrouv.xy +
        // macrouv.zw + 0.5; k = sstep(vc.r; timing); fl = t4 (_FlowTex, raw) at ((u + ph + flow.w t), (v + ph)) flow.x, ph = v0.z (a particle
        // random here, UNPROVEN); M = t3(uv0 + fl flow.y k^flow.z).r t3(uv0).r (_MaskTex); W = t7 (_LayerTex) at e / framtil.xy + framtil.zw +
        // 0.7 fl; a = C.a vc.a M soft W.a; rgb = C W. _CxA macrouv, _CxB framtil, _CxC normal, _CxD distamt, _CxE timing, _CxF flow
        float2 d = mul((float3x3)UNITY_MATRIX_V, unity_ObjectToWorld._m03_m13_m23 - i.worldPos).xy / us;
        float2 e = float2(-d.x, d.y) / 120;
        float2 n = CM_FIRE_TEX(_VdTex, g0).rg * 2 - 1;
        float2 F = CM_FIRE_TEX(_PerturbTex, g0 + e / max(abs(_CxC.xy), 1e-4) * sign(_CxC.xy + 1e-9) + frac(t * _CxC.zw) + n * _CxD.y).rg * 2 - 1;
        float2 off = F * _CxD.x + n * _CxD.z;
        half4 C = CM_FIRE_TEX(_MainTex, off + e / max(abs(_CxA.xy), 1e-4) * sign(_CxA.xy + 1e-9) + _CxA.zw + 0.5);
        half k = R8SStep(vcG.r, _CxE.x, _CxE.y);
        float ph = i.uv23.x;
        float2 fl = CM_FIRE_TEX(_FlowTex, float2(g0.x + ph + _CxF.w * t, g0.y + ph) * _CxF.x).rg;
        half M = CM_FIRE_TEX(_MaskTex, g0 + fl * _CxF.y * pow(max(k, 1e-5), _CxF.z)).r * CM_FIRE_TEX(_MaskTex, g0).r;
        if (k <= 0) M = 0;
        half a0 = C.a * vc.a * M * soft;
        half4 W = CM_FIRE_TEX(_LayerTex, e / max(abs(_CxB.xy), 1e-4) * sign(_CxB.xy + 1e-9) + _CxB.zw + 0.7 * fl);
        half a = a0 * W.a;
        clip(a - _Cutoff);
        o = half4(C.rgb * W.rgb, a);
    }
    else if (_PtcShader < 802.5)
    {
        // 802: 1001073 / 958021 (batch 51 0014; SrcAlpha / One, AlphaRef, fog black): four perturb taps (t1 _PerturbTex) at q (GW2's second UV;
        // uv0 here, UNPROVEN) warp uv0; two tent pulses (pspeed, pwidth) sweep T.g, picked by the pulse mask (t2 _MaskTex at q + t pmaskan);
        // col = smooth01(sat((T - 0.3) / 0.6)) + pulse; R = the ramp (t3 _RampTex) at (col.r, col.g); out (col R.rgb soft24, R.a).
        // _R8A (perturb, dpersca, pspeed, pwidth), _R8B.x pmaskan
        float2 q = g0;
        float s = _R8A.y;
        float2 A = CM_FIRE_TEX(_PerturbTex, float2(q.x, q.y + 0.2 * t)).rg * 2 - 1;
        float2 C = CM_FIRE_TEX(_PerturbTex, float2(q.x + 0.5, 0.2 * t - q.y)).rg * 2 - 1;
        float2 B = CM_FIRE_TEX(_PerturbTex, float2((q.x + 0.2 * t) * s, q.y * s)).rg * 2 - 1;
        float2 D = CM_FIRE_TEX(_PerturbTex, float2((0.2 * t - q.x) * s, (q.y + 0.5) * s)).rg * 2 - 1;
        float2 uv = g0 + 2 * A * C * _R8A.x + 0.01 * B * D;
        half3 T = CM_VdG(CM_FIRE_TEX(_MainTex, uv)).rgb;
        float w = max(_R8A.w, 1e-4);
        float p1 = frac(t * _R8A.z + 0.5), p2 = frac(t * _R8A.z);
        float e1 = 1 - p1, e2 = 1 - p2;
        half tn1 = frac(CM_Smooth01(saturate((T.g - e1) / w))) + frac(CM_Smooth01(saturate((e1 + 2 * w - T.g) / w)));
        half tn2 = frac(CM_Smooth01(saturate((T.g - e2) / w))) + frac(CM_Smooth01(saturate((e2 + 2 * w - T.g) / w)));
        half P1 = 4 * p1 * (1 - p1) * tn1, P2 = 4 * p2 * (1 - p2) * tn2;
        half pulse = lerp(P2, P1, CM_FIRE_TEX(_MaskTex, q + t * _R8B.x).r);
        half3 col = CM_Smooth01(saturate((T - 0.3) / 0.6)) + pulse;
        half4 R = CM_FIRE_TEX(_RampTex, col.rg);
        clip(R.a - _Cutoff);
        o = half4(CM_VdL(col * CM_VdG(R).rgb) * soft, R.a);
    }
    else if (_PtcShader < 803.5)
    {
        // 803: 2185833 (batch 50 397f; SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour): uL = uv0 lscale; F = flow (t1 _FlowTex) at uL + t (flowu,
        // flowv), x 2 - 1; G = sstep(light (t3 _LayerTex) at uL + ltptrb F + t (scrligu, scrligv); ltstpmi, ltstpma) edgeglo; M = mask (t2
        // _MaskTex); c = Dye(sat(2 G glocol M + T)) (the constant dye: shared:dye forms (owner r4)); a = M.r vc.a soft (1 + 2 G.r c.r).
        // _CxA (lscale, flowu, flowv, ltptrb), _CxB (scrligu, scrligv, ltstpmi, ltstpma), _CxC glocol (gamma), _CxD.x edgeglo
        float2 uL = g0 * _CxA.x;
        float2 F = CM_FIRE_TEX(_FlowTex, uL + t * _CxA.yz).rg * 2 - 1;
        half3 G = R8SStep3(CM_VdG(CM_FIRE_TEX(_LayerTex, uL + _CxA.w * F + t * _CxB.xy)).rgb, _CxB.z, _CxB.w) * _CxD.x;
        half3 M = CM_FIRE_TEX(_MaskTex, g0).rgb;
        half3 c = R8DyeDeferred(saturate(2 * G * _CxC.rgb * M + CM_VdG(CM_FIRE_TEX(_MainTex, g0)).rgb));
        half a = M.r * vc.a * soft * (1 + 2 * G.r * c.r);
        clip(a - _Cutoff);
        o = half4(CM_VdL(c), a);
    }
    else if (_PtcShader < 804.5)
    {
        // 804: 3769529 (batch 50 3d58; SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour): a dissolve with an edge. soft = the near fade
        // (CM_PtcNearFade: depdis, depthpo); P = perturb (t2 _PerturbTex) at uv0 distscl perttil.xy + t perttil.zw; uM = uv0 + mskptrb P;
        // m = dissolve (t4 _AddTex .r), E = edge mask (t3 _MaskTex .rgb) at uM; e3 / e2 = smooth steps of E over maskedg.zw / .xy;
        // A = smooth01(sat((e3 - m) / (vc.a - m))) e3, a = A.r soft; k = sstep(noise (t0 _MainTex .r) x 2 - 1; normsmt); S = colour (t1
        // _LayerTex) at uv1 seertil.xy + t seertil.zw + P prtbamt (uv0 here); C = lerp(S, normcol, k) -> edge e2 -> dissolve edge.
        // _CxA perttil, _CxB seertil, _CxC normuv, _CxD maskedg, _CxE edgecol, _CxF (distscl.xy, mskptrb, prtbamt), _CxG (normsmt.xy,
        // dissmin, dissmax), _CxH normcol (gamma)
        float2 P = CM_FIRE_TEX(_PerturbTex, g0 * _CxF.xy * _CxA.xy + t * _CxA.zw).rg * 2 - 1;
        float2 uM = g0 + _CxF.z * P;
        half m = CM_FIRE_TEX(_AddTex, uM).r;
        half3 E = CM_FIRE_TEX(_MaskTex, uM).rgb;
        half3 e3 = R8SStep3(E, _CxD.z, _CxD.w), e2 = R8SStep3(E, _CxD.x, _CxD.y);
        half va = vc.a;
        float dm = va - m;
        half3 r5 = abs(dm) > 1e-5 ? CM_Smooth01(saturate((e3 - m) / dm)) : (half3)(e3 > m ? 1 : 0);
        float dq = m - e3.r;
        half q = abs(dq) > 1e-5 ? saturate((va - e3.r) / dq) : (va > e3.r ? 1 : 0);
        half3 A = r5 * e3;
        half a = A.r * soft;
        clip(a - _Cutoff);
        half k = R8SStep(CM_FIRE_TEX(_MainTex, g0 * _CxC.xy + frac(t * _CxC.zw) + uM).r * 2 - 1, _CxG.x, _CxG.y);
        half3 S = CM_VdG(CM_FIRE_TEX(_LayerTex, g0 * _CxB.xy + t * _CxB.zw + P * _CxF.w)).rgb;
        half3 C = lerp(S, _CxH.rgb, k);
        half3 ec = _CxE.rgb * _CxE.w;
        C = lerp(C, ec * e2, e2.r);
        half w = R8SStep(CM_Smooth01(q), _CxG.z, _CxG.w);
        C = lerp(C, ec * A, w);
        o = half4(CM_VdL(max(C * e3, 0)), a);
    }
    else if (_PtcShader < 805.5)
    {
        // 805: 1761769 (batch 50 2e72; One / InvSrcColor, fog black): L = two scrolled taps of t1 (_LayerTex) at uv0 uva.xy + frac(t uva.zw) and
        // uvb; M = t0; C = lerp(L tint, (0.988235, 0.8, 1, 1), M.r); a = C.a soft vc.a M.a; out (C vc a, a). _CxA uva, _CxB uvb, _CxC tint
        half4 L = CM_VdG(CM_FIRE_TEX(_LayerTex, g0 * _CxA.xy + frac(t * _CxA.zw))) + CM_VdG(CM_FIRE_TEX(_LayerTex, g0 * _CxB.xy + frac(t * _CxB.zw)));
        half4 M = CM_VdG(CM_FIRE_TEX(_MainTex, g0));
        half4 C = lerp(L * _CxC, half4(0.988235, 0.8, 1, 1), M.r);
        half a = C.a * soft * vc.a * M.a;
        o = half4(vc.rgb * CM_VdL(C.rgb) * CM_PtcCov(a), a);
    }
    else o = CM_PtcTex(i) * vc;
    return CM_PtcFog(i, o);
}

#endif // CASTLEMIST_GW2_CENSUS_R8_PARTICLE_INCLUDED
