// castlemist: AMAT census round r2 (batches 16-20; amat_census/read/batch_16..20.md, ps read 2026-11-07), the census mesh
// effects _CxMode 200-299 (GW2Core.cginc's _UseCensusFx block calls CM_CensusR2 for them). Unlit, in GW2's gamma with the colour
// converted at the end; the constants are _CxA.._CxH (named per mode below) plus _R2A.._R2D; textures reuse the existing slots
// (no texture property is added). Routing: Editor/CastlemistCensusR2.cs. What the specs could not prove is marked UNPROVEN.
//
//  200 R2 generic effect mesh (the FxShaping / 57224 / 43744 / 45354 variants of batches 16-18): one configurable body
//  201 Fresnel mode 3 "F3x" (574526 + batch 16's options: mask perturb, perturbed rgb, lum boost, out modes, 2-channel dye)
//  202 B16-TRIRIM (1822664 / 1822665)         203 B16-SUNSHEET (2406928 / 2433118 mode 0, 2406929 / 2433117 mode 1)
//  204 B16-FLOWPERT (1761060, 3121320, 2659983; batch 18's 1301089 without the soft fade)
//  205 B16-NOISEDYE (2508306 / 2508307)       206 B19-cutglow (3805123)            207 B19-parascreen (3711325)
//  208 B17 triedge (2149778)
//  volume decals _VdMode 200-202: CM_CensusR2Decal below

#ifndef CM_CENSUS_R2_INCLUDED
#define CM_CENSUS_R2_INCLUDED

float4 _R2A, _R2B, _R2C, _R2D;

float2 CM_R2G(v2f i, float k) { return CM_FireG(CM_PickUV(i.uv01, i.uv23, k)); }   // GW2 uv (v down) of UV set k
bool CM_R2Bit(float f, float b) { return fmod(floor(f / b), 2) > 0.5; }
half CM_R2Lum(half3 c) { return dot(c, half3(0.3, 0.59, 0.11)); }
// GW2's step smooth01(sat((s (x + w) - s) / (1 - s))) and window smooth01(sat((x - lo) / (hi - lo)))
half CM_R2Step(half x, float s, float w) { return CM_Smooth01(saturate((s * (x + w) - s) / max(1 - s, 1e-4))); }
half CM_R2Win(half x, float lo, float hi) { float d = hi - lo; return CM_Smooth01(abs(d) > 1e-6 ? saturate((x - lo) / d) : (x > lo ? 1 : 0)); }

// shared:Dye forms (owner r4). The dye forms (batch 17 S3: 1 the sum without its saturate, 2 sequential, 3 sequential two channels
// (hsgldr), 4 constant two channels (m = dyechan), 5 = 3 with dp3 rows) are round r4's shared body: this is the call site, an identity
// until it is wired to r4's helpers (the forms and the masks are already passed). The rows are bound by r4's binder, by name.
// Census merge 2026-11-08: wired to the shared body (GW2Core CM_DyeG = r4's CM_R4DyeG): 1 the sum, 2-4 sequential (3 / 4 with
// m.ba = 0 from the caller), 5 sequential with the 3x3 (dp3) rows. GW2 gamma colour in and out; identity rows leave it undyed.
// (It was left an identity at 799162a: the forward fragment hit fxc's flow-control nesting limit; see the note at fragBaseInner.)
half3 CM_R2Dye(half3 c, half4 m, float form) { return form < 0.5 ? c : CM_DyeG(c, m, form > 1.5, form > 4.5 ? 0 : 1); }

// GW2's triplanar weights (|n| GW2 axes) and tap: planes (y, z), (x, z), (x, -y) of P (GW2 world units, z down)
float3 CM_R2TriW(float3 nGw)
{
    float3 w = max((abs(nGw) - 0.2) * 7, 0);
    return w / max(w.x + w.y + w.z, 1e-4);
}
#define CM_R2TRI(tex, P, s, o, w) ((w).x * CM_FIRE_TEX(tex, (P).yz * (s) + (o)) + (w).y * CM_FIRE_TEX(tex, (P).xz * (s) + (o)) \
                                 + (w).z * CM_FIRE_TEX(tex, float2((P).x, -(P).y) * (s) + (o)))

half4 CM_R2Out(v2f i, half3 rgbGamma, half a, bool fogCol, fixed4 fogColor)
{
    half4 o = half4(CM_VdL(max(rgbGamma, 0)), a);
    if (fogCol) { UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor); }
    else { UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0)); }
    return o;
}

// The census r2 volume decals, _VdMode 200-299 (GW2Core.cginc's _UseVolDecal block calls this after the box projection; g = the box
// uv, GW2 v down; inside = the box test). Constants _CxA.._CxH (free on a volume decal), textures in the existing slots.
//  200 958040 (_VdSub 0) / 1764886 (_VdSub 1): B01-PtbGlowStep sub 2 / 3. P = _VdTex(g).rg x 2 - 1 (1: swizzled (g, r) for the offset);
//      w = (|frac(1.7 P.x + t distspd) 2 - 1| - 0.5) distort; uv = g + P' w; C = _MainTex(uv), G = glow _EmissionMap(uv).rgb;
//      a = window(C.a; stepmin, stepmax) inside volcolo.w, AlphaRef; rgb = 2 C.rgb volcolo + 4 G glowcol, fog to colour. 1764886's scene
//      refraction (4 S C volcolo, S = the scene at the offset) has no grab in Castlemist/GW2: S = 0.5 grey (UNPROVEN), its VS rotation /
//      scale (v1.xyz) left out. _CxA (distort, distspd, stepmin, stepmax), _CxB volcolo, _CxC glowcol
//  201 2037894: 1195170 (mode 6) sub 1. S = t (uscroll, vscroll); Pm = _VdTex(g prtmsks + S); m = _MaskTex(g + Pm maskper).r;
//      A = window(m; stepmin, stepmax) diffade, AlphaRef; Pp = _VdTex(g prtpars + S); uc = parscal g - pardist V.xz + paraper Pp (the
//      view term negated against mode 6's V.xz mapping, UNPROVEN); rgb = 2 _MainTex(uc).rgb modcol, fog to colour.
//      _CxA (uscroll, vscroll, prtmsks, prtpars), _CxB (maskper, stepmin, stepmax, diffade), _CxC (parscal, pardist, paraper), _CxD modcol
//  202 1894373 B18-Tear (SrcAlpha / InvSrcAlpha). M = _MaskTex(g).rb; a = inside + galpha M.b - (1 - M.r), AlphaRef, unclamped; q =
//      (0.001 g - v0.xy) (intileu, intilev), td = v1.xy teardis, I = interior _VdTex(q + td - q td).rgb; D = decal _EmissionMap(g + v1.xy
//      pardist); c = lerp(D.rgb, textint I, sat(2 D.a)); swirl Sw = _SwB(|g - 0.5| + t sspeed, atan2 / pi).rgb a galpha M.b; rgb = c M.r^6
//      + Sw, fog to colour. v0.xy = 0, v1.xy = the view's V.xz (UNPROVEN, both VS outputs). _CxA (intileu, intilev, teardis, pardist),
//      _CxB (galpha, sspeed), _CxC textint (gamma)
half4 CM_CensusR2Decal(v2f i, float2 g, half inside, fixed4 fogColor)
{
    float t = _Time.y;
    float3 V = normalize(_WorldSpaceCameraPos - i.worldPos);
    float2 vxz = float2(V.x, V.z);
    if (_VdMode < 200.5)
    {
        float2 P = CM_FIRE_TEX(_VdTex, g).rg * 2 - 1;
        float w = (abs(frac(1.7 * P.x + t * _CxA.y) * 2 - 1) - 0.5) * _CxA.x;
        float2 uv = g + (_VdSub > 0.5 ? P.yx : P) * w;
        half4 C = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(uv.x, 1 - uv.y)));
        half3 G = CM_VdG(CM_FIRE_TEX(_EmissionMap, uv)).rgb;
        half a = CM_R2Win(C.a, _CxA.z, _CxA.w) * inside * _CxB.w;
        clip(a - _Cutoff);
        half3 rgb = (_VdSub > 0.5 ? 4 * 0.5 : 2) * C.rgb * _CxB.rgb + 4 * G * _CxC.rgb;
        return CM_R2Out(i, rgb, a, true, fogColor);
    }
    if (_VdMode < 201.5)
    {
        float2 S = t * _CxA.xy;
        float2 Pm = CM_FIRE_TEX(_VdTex, g * _CxA.z + S).rg * 2 - 1;
        half m = CM_FIRE_TEX(_MaskTex, g + Pm * _CxB.x).r;
        half A = CM_R2Win(m, _CxB.y, _CxB.z) * _CxB.w * inside;
        clip(A - _Cutoff);
        float2 Pp = CM_FIRE_TEX(_VdTex, g * _CxA.w + S).rg * 2 - 1;
        float2 uc = _CxC.x * g - _CxC.y * vxz + _CxC.z * Pp;
        half3 C = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(uc.x, 1 - uc.y))).rgb;
        return CM_R2Out(i, 2 * C * _CxD.rgb, A, true, fogColor);
    }
    if (_VdMode < 202.5)
    {
        half4 Mt = CM_FIRE_TEX(_MaskTex, g);
        half a = inside + _CxB.x * Mt.b - (1 - Mt.r);
        clip(a - _Cutoff);
        float2 q = (0.001 * g) * _CxA.xy, td = vxz * _CxA.z;
        half3 I = CM_VdG(CM_FIRE_TEX(_VdTex, q + td - q * td)).rgb;
        half4 D = CM_VdG(CM_FIRE_TEX(_EmissionMap, g + vxz * _CxA.w));
        half3 c = lerp(D.rgb, _CxC.rgb * I, saturate(2 * D.a));
        float2 p = g - 0.5;
        half3 Sw = CM_VdG(CM_FIRE_TEX(_SwB, float2(length(p) + t * _CxB.y, atan2(p.y, p.x) * 0.318310))).rgb * a * _CxB.x * Mt.b;
        half mr = Mt.r * Mt.r * Mt.r;
        return CM_R2Out(i, c * mr * mr + Sw, a, true, fogColor);
    }
    return 0;
}

half4 CM_CensusR2(v2f i, fixed facing, fixed4 fogColor, float sceneD)
{
    float t = _Time.y;
    float us = max(_UnityScale, 1e-6);
    float dGap = sceneD >= 0 ? (sceneD - i.screenPos.z) / us : 1e6;              // GW2 units between the pixel and the scene behind
    float3 Nw = normalize(i.worldNormal);
    float3 Vw = normalize(_WorldSpaceCameraPos - i.worldPos);
    float ndv = dot(Nw, Vw);
    float3 Pw = float3(i.worldPos.x, i.worldPos.z, -i.worldPos.y) / us;            // GW2 world (x, y, z down), GW2 units
    float3 NwG = float3(Nw.x, Nw.z, -Nw.y);
    // tangent-space view (x along the tangent, y the bitangent; GW2's viewTS: UNPROVEN signs, as GW2Core mode 7)
    float3 Tt = normalize(i.worldTangent.xyz + 1e-6), Bt = cross(Nw, Tt) * (i.worldTangent.w < 0 ? -1 : 1);
    float2 vTS = float2(dot(Vw, Tt), dot(Vw, Bt));

    // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner, GW2Core.cginc)
    if (_CxMode < 204.5)
    {
        if (_CxMode < 200.5)
        {
            // 200: the R2 generic effect mesh (batches 16-18). In GW2 uv / gamma:
            //   P  = perturb(_PerturbTex at uvP (sclu, sclv) + t (scru, scrv)).rg [x 2 - 1 with flag 1]
            //   T  = base(_MainTex at uvB + P basePtrb [x mask.r: flags 2 / 4] [x sat(1 - uvB.v): 32] [x uvB.u: 256])
            //   M  = mask(_MaskTex at uvM + P maskPtrb).ch (ch 4: none = 1); X = the layer (_DetailMod at uvX + P xPtrb)
            //   x  = T.a M [x mask(uvM).g: 8] [x vc.a: 16 (C x 2 vc.rgb) / 8192 (C x vc.rgb)] [T.a moved after the step: 64 + 16384]; step (_CxG.x): 1 GW2 step(x; s, w) gain, 2 window(x; lo, hi) gain,
            //        3 x step(stepmap _SwB(uvX + P xPtrb).g; s, w), 4 (1.5 x)^5 then 1, 5 the gain inside the step (2593548)
            //   a  = x ramp alpha (_FrRamp at |N.V| / signed) alphaScale soft(D)
            //   C  = T.rgb tint [x 2 vc.rgb] [x X per xMode] -> dye -> x sat(lum4K lum(T)) x palette x light x ramp.rgb
            //   out: 0 premultiplied (C a, a), 1 straight + AlphaRef cut, 2 opaque cut 0.5, 3 (C alphaScale, a) (rgb not x a), 4 (6 C a, a)
            // _CxA (uvB, uvP, uvM, uvX), _CxB perturb (sclu, sclv, scru, scrv), _CxC (basePtrb, maskPtrb, xPtrb, dyePtrb),
            // _CxD (alphaScale, softD GW2 units (0 off), rampMode (0 none, 1 |N.V| .r, 2 signed .r, 3 |N.V| rgba, 4 signed rgba), maskCh),
            // _CxE (tint rgb gamma, lum4K), _CxF (palMode 0 / 1 normalize / 2 + sat-add, dyesat, dyeadd, dyeForm), _CxG (stepMode,
            // stepmin, stepW, gain), _CxH (outMode, xMode, fog to colour, flags); _R2A (lightin, light, palette uv unused, 0), _R2B / _R2C
            // per xMode; the palette is a runtime composite: _R2D.rgb stands in (white, UNPROVEN)
            float fl = _CxH.w;
            float2 gB = CM_R2G(i, _CxA.x), gP = CM_R2G(i, _CxA.y), gM = CM_R2G(i, _CxA.z), gX = CM_R2G(i, _CxA.w);
            float2 P = CM_FIRE_TEX(_PerturbTex, gP * _CxB.xy + t * _CxB.zw).rg;
            if (CM_R2Bit(fl, 1)) P = P * 2 - 1;
            half4 M0 = CM_FIRE_TEX(_MaskTex, gM);                                               // the mask unperturbed
            float2 uB = gB + P * _CxC.x;
            if (CM_R2Bit(fl, 2)) uB = gB + P * _CxC.x * M0.r;
            if (CM_R2Bit(fl, 32)) uB = gB + P * _CxC.x * saturate(1 - gB.y);                   // 2983198: the perturb fades along v
            if (CM_R2Bit(fl, 256)) uB = gB + P * _CxC.x * gB.x;                                 // 63795: grows along u
            float2 uM = gM + P * _CxC.y;
            if (CM_R2Bit(fl, 2048))
            {
                // 1766918's warped scrolling mask: W = warp(uv0 + (0, t prtbspd)).rg raw; uvM = lerp(uv0, W, prtbstr) + (0, t maskspd)
                float2 W = CM_FIRE_TEX(_PerturbTex, gM + float2(0, t * _R2B.x)).rg;
                uM = lerp(gM, W, _R2B.y) + float2(0, t * _R2B.z);
            }
            half4 Mp = CM_FIRE_TEX(_MaskTex, uM);
            if (CM_R2Bit(fl, 4)) uB = gB + P * _CxC.x * Mp.r;                                  // 2028798: x the perturbed mask's r
            if (CM_R2Bit(fl, 4096))
            {
                // 1482469: zoom about (0.5, 1) by k = min(max(distscl / z, 1), minscl), z = the camera distance (GW2 units)
                float z = distance(_WorldSpaceCameraPos, i.worldPos) / us + 0.01;
                float k = min(max(_R2B.x / z, 1), _R2B.y);
                uB = float2(k * gB.x + (1 - k) * 0.5, k * gB.y + (1 - k));
            }
            half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(uB.x, 1 - uB.y)));
            half4 vcG = i.color;
            #if !defined(UNITY_COLORSPACE_GAMMA)
                vcG.rgb = LinearToGammaSpace(max(vcG.rgb, 0));
            #endif
            float ch = _CxD.w;
            half m = ch > 3.5 ? 1 : dot(Mp, half4(ch < 0.5, abs(ch - 1) < 0.5, abs(ch - 2) < 0.5, abs(ch - 3) < 0.5));
            half x = (CM_R2Bit(fl, 64) ? 1 : T.a) * m;
            if (CM_R2Bit(fl, 128)) x = Mp.a;                                                    // 1109610: the step source is the mask's alpha
            if (CM_R2Bit(fl, 8)) x *= M0.g;
            bool vc = CM_R2Bit(fl, 16) || CM_R2Bit(fl, 8192);
            if (vc) x *= vcG.a;
            float sm = _CxG.x;
            if (sm > 3.5 && sm < 4.5) { x = pow(max(1.5 * x, 0), 5); sm = 1; }                 // 1762269 (POW5)
            if (sm > 0.5 && sm < 1.5) x = CM_R2Step(x, _CxG.y, _CxG.z) * _CxG.w;
            else if (sm > 1.5 && sm < 2.5) x = CM_R2Win(x, _CxG.y, _CxG.z) * _CxG.w;
            else if (sm > 2.5 && sm < 3.5) x *= CM_R2Step(CM_FIRE_TEX(_SwB, gX + P * _CxC.z).g, _CxG.y, _CxG.z);
            else if (sm > 4.5) x = CM_Smooth01(saturate((_CxG.w * (_CxG.y * x + _CxG.y * _CxG.z) - _CxG.y) / max(1 - _CxG.y, 1e-4)));
            half4 R = 1;
            float rm = _CxD.z;
            if (rm > 0.5)
            {
                float f = (rm > 1.5 && rm < 2.5) || rm > 3.5 ? saturate(ndv * (facing > 0 ? 1 : -1)) : abs(ndv);
                R = CM_TEX_CLAMP(_FrRamp, f.xx);
            }
            half sf = sceneD >= 0 && _CxD.y > 0 ? CM_Smooth01(saturate(dGap / _CxD.y)) : 1;
            if (CM_R2Bit(fl, 4096)) x *= CM_R2Win(distance(_WorldSpaceCameraPos, i.worldPos) / us, _R2B.z, _R2B.w);   // 1482469: x win(z; disfade)
            if (CM_R2Bit(fl, 16384)) x *= T.a;                                                  // 1946797: T.a after the window
            half a = x * (rm > 0.5 ? (rm > 2.5 ? R.a : R.r) : 1) * _CxD.x * sf;

            half3 C = T.rgb * _CxE.rgb;
            if (CM_R2Bit(fl, 128)) C *= Mp.rgb;
            if (CM_R2Bit(fl, 16)) C *= 2 * vcG.rgb;
            if (CM_R2Bit(fl, 8192)) C *= vcG.rgb;                                              // the vertex colour without the x 2
            float xm = _CxH.y;
            half4 X = 0;
            if (xm > 0.5) X = CM_FIRE_TEX(_DetailMod, gX + P * _CxC.z);
            if (xm > 0.5 && xm < 1.5) C *= 2 * CM_VdG(X).rgb;                                  // 1: x 2 mod
            else if (xm > 1.5 && xm < 2.5) C *= 2 * CM_TEX_CLAMP(_RampTex, abs(ndv).xx).rgb;   // 2: x 2 a second (colour) ramp (53720)
            else if (xm > 2.5 && xm < 3.5)
            {
                // 3: 55274's premultiplied screen layer: c = T.rgb T.a, s = X.rgb X.a, C = c + s - c s (the alpha leaves T.a out: flag 64)
                half3 cc = T.rgb * T.a, s = CM_VdG(X).rgb * X.a;
                C = (cc + s - cc * s) * _CxE.rgb;
            }
            else if (xm > 3.5 && xm < 4.5)
            {
                // 4: 3252382's screen tile: S = _DetailMod at the screen uv (tileu, tilev) + t (scrollu, scrollv), GW2 v down; x colour and alpha
                float2 su = i.screenPos.xy / max(i.screenPos.w, 1e-6);
                half4 S = CM_FIRE_TEX(_DetailMod, float2(su.x, 1 - su.y) * _R2B.xy + t * _R2B.zw);
                C *= CM_VdG(S).rgb;
                a *= S.a;
            }
            half3 Tu = C;
            half4 dm = CM_TEX(_DyeMask, float2((gB + P * _CxC.w).x, 1 - (gB + P * _CxC.w).y));
            if (_CxF.w > 0.5)
            {
                if (_CxF.w > 3.5 && _CxF.w < 4.5) dm = half4(_R2A.zw, 0, 0);                   // constant two channels: dyechan
                C = CM_R2Dye(C, dm, _CxF.w);
            }
            if (_CxE.w > 0) C *= saturate(_CxE.w * CM_R2Lum(T.rgb));                            // lum4 of the undyed T (batch 17)
            if (_CxF.x > 0.5)
            {
                half3 p = normalize(max(_R2D.rgb, 0.001));
                if (_CxF.x > 1.5) { half l = CM_R2Lum(p); p = lerp(l.xxx, p, _CxF.y) + _CxF.z; }
                C *= p;
            }
            if (_R2A.y != 0)
            {
                // 2306244: c x (1 + 2 light sat(N.L lightin)); the main light's direction is read only (no light is added)
                float3 L = normalize(_WorldSpaceLightPos0.xyz + 1e-6);
                C *= 1 + 2 * _R2A.y * saturate(dot(Nw, L) * _R2A.x);
            }
            if (rm > 2.5) C *= R.rgb;
            if (xm > 4.5 && xm < 5.5) C += CM_VdG(X).rgb * X.a * _R2B.rgb * _R2B.w;              // 5: 1761221's additive detail (dtinter, dintens)
            bool fogCol = _CxH.z > 0.5;
            float om = _CxH.x;
            if (om > 0.5 && om < 1.5) { clip(a - _Cutoff); return CM_R2Out(i, C, a, fogCol, fogColor); }
            if (om > 1.5 && om < 2.5) { clip(a - 0.5); return CM_R2Out(i, C, 1, fogCol, fogColor); }
            if (om > 2.5 && om < 3.5) return CM_R2Out(i, C * _CxD.x, a, fogCol, fogColor);
            if (om > 3.5) return CM_R2Out(i, 6 * C * a, a, fogCol, fogColor);
            return CM_R2Out(i, C * a, a, fogCol, fogColor);
        }
        if (_CxMode < 201.5)
        {
            // 201: Fresnel mode 3 "F3x" (574526 + batch 16): P = _FrPerturb(uvP).rg x 2 - 1; Tp = base(uvB + P difptrb), T = base(uvB);
            // M = _FrMask(uvM + P mskptrb).rg; Mod = _DetailMod(uvD + P modptrb M.r).rgb (gamma); C = 2 (Tp | T).rgb Mod, dyed (two
            // channels, mask _DyeMask(uvY + P dyeptrb).rg), x sat(4 lum(Tp)) (lum boost); k = diffade M.g; out 0 (C a, a), a = Tp.a ramp.r k,
            // fog black; 1 (C, Tp.a) ramp.r k, all four fogged; 2 (C k, Tp.a ramp.r k); 3 (C ramp.rgb, Tp.a ramp.a) k; 4 straight (C, a) +
            // AlphaRef, fog to colour (2156256). x soft(D) on all four when D > 0.
            // _CxA uv (P, B, M, D), _CxB (difptrb, mskptrb, modptrb, dyeptrb), _CxC (diffade, softD, outMode, dyeForm 0 / 3 dp4 / 5 dp3),
            // _CxD (rgb from Tp, lum boost, uvY, 0)
            float2 gP = CM_R2G(i, _CxA.x), gB = CM_R2G(i, _CxA.y), gM = CM_R2G(i, _CxA.z), gD = CM_R2G(i, _CxA.w);
            float2 P = CM_FIRE_TEX(_FrPerturb, gP).rg * 2 - 1;
            half4 Tp = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2((gB + P * _CxB.x).x, 1 - (gB + P * _CxB.x).y)));
            half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(gB.x, 1 - gB.y)));
            half2 M = CM_FIRE_TEX(_FrMask, gM + P * _CxB.y).rg;
            half3 Mod = CM_VdG(CM_FIRE_TEX(_DetailMod, gD + P * _CxB.z * M.r)).rgb;
            half3 C = 2 * (_CxD.x > 0.5 ? Tp.rgb : T.rgb) * Mod;
            if (_CxC.w > 0.5)
            {
                float2 gY = CM_R2G(i, _CxD.z) + P * _CxB.w;
                C = CM_R2Dye(C, half4(CM_FIRE_TEX(_DyeMask, gY).rg, 0, 0), _CxC.w);
            }
            if (_CxD.y > 0.5) C *= saturate(4 * CM_R2Lum(Tp.rgb));
            half4 R = CM_TEX_CLAMP(_FrRamp, abs(ndv).xx);
            half k = _CxC.x * M.g;
            half sf = sceneD >= 0 && _CxC.y > 0 ? CM_Smooth01(saturate(dGap / _CxC.y)) : 1;
            float om = _CxC.z;
            if (om > 3.5)
            {
                half a4 = Tp.a * R.r * k * sf;
                clip(a4 - _Cutoff);
                return CM_R2Out(i, C, a4, true, fogColor);
            }
            half4 o4;
            if (om < 0.5) { half a0 = Tp.a * R.r * k; o4 = half4(C * a0, a0); }
            else if (om < 1.5) o4 = half4(C, Tp.a) * R.r * k;
            else if (om < 2.5) o4 = half4(C * k, Tp.a * R.r * k);
            else o4 = half4(C * R.rgb, Tp.a * R.a) * k;
            o4 *= sf;
            return CM_R2Out(i, o4.rgb, o4.a, false, fogColor);   // rgb fog to black (the alpha's own fog term is not ported)
        }
        if (_CxMode < 202.5)
        {
            // 202: B16-TRIRIM (1822664 / 1822665; opaque, AlphaRef 0.5, fog to colour). n the world normal (GW2 axes), P the world position;
            // F = tri(_FlowTex, (0, 0.75 t)) (.rg, + the blended .r as F.z: UNPROVEN, F.z = F.x here); G = tri(_MaskTex, 0.1 F.xy + (0, -0.5 t))
            // (.r, .a); V = the view vector (UNPROVEN: GW2's v2.w / v1.w / v4.w); e = max(1 - smooth01(sat((|n.V| - 0.7) / (0.2 + 0.1 F.z))), 0);
            // discard sat(2 T(uv0).a) e G.a 0.659754 (0.5 diffade + 0.5) < 0.5; rgb = colA + smooth01(sat((G.r e - 0.5) 4)) colB.
            // _CxA = colA (gamma), _CxB = colB, _CxC (scale 0.008 per GW2 unit, diffade)
            float3 w = CM_R2TriW(NwG);
            float sc = _CxC.x;
            half4 F = CM_R2TRI(_FlowTex, Pw, sc, float2(0, 0.75 * t), w);
            half4 G = CM_R2TRI(_MaskTex, Pw, sc, 0.1 * F.xy + float2(0, -0.5 * t), w);
            half e = max(1 - CM_Smooth01(saturate((abs(ndv) - 0.7) / (0.2 + 0.1 * F.x))), 0);
            half T = UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy).a;
            clip(saturate(2 * T) * e * G.a * 0.659754 * (0.5 * _CxC.y + 0.5) - 0.5);
            half s = CM_Smooth01(saturate((G.r * e - 0.5) * 4));
            return CM_R2Out(i, _CxA.rgb + s * _CxB.rgb, 1, true, fogColor);
        }
        if (_CxMode < 203.5)
        {
            // 203: B16-SUNSHEET (_VdSub 0: 2406928 / 2433118, straight + AlphaRef; 1: 2406929 / 2433117, premultiplied-like). The sun is the
            // main light's direction, read only (no light is added). hx = sat((|2 light sat(N.L)| - htstpmn) / (htstpmx - htstpmn));
            // P = _FrPerturb(uv0); s1 / s2 = linstep of noise (_SwB) .r / .a at uv0 + t flotim.xy / .zw + P nsefla / nseflb over step.xy / .zw;
            // k = smooth01(hx) + smooth01(s1); R = colour ramp _RampTex(k) rgba; C = R.rgb lerp(diffush, diffusl, k), dyed (sum, no sat;
            // _DyeMask at uv1); Q = flow _FlowTex(uv0 flbsc + (0, t prefltm)).rg x 2 - 1; D = diffuse _MainTex((uv1.u + t difscrl, uv1.v) +
            // Q preflow).r; M = _MaskTex(uv2 + Q mskflow); W = smooth01(s2) M D overlay(_DetailMod uv1) ramp6(_FrRamp |N.V|) diffade.
            // mode 0: discard R.a < AlphaRef, out (W.rgb C, R.a) fogged rgb; mode 1 (scalars .r): out (C, R.a) W, all four fogged.
            // _CxA (light, htstpmn, htstpmx, diffade), _CxB step, _CxC flotim, _CxD (nsefla, nseflb, difscrl, 0), _CxE diffush, _CxF diffusl,
            // _CxG (flbsc, prefltm, preflow, mskflow)
            float2 g0 = CM_R2G(i, 0), g1 = CM_R2G(i, 1), g2 = CM_R2G(i, 2);
            float3 L = normalize(_WorldSpaceLightPos0.xyz + 1e-6);
            half hx = saturate((abs(2 * _CxA.x * saturate(dot(Nw, L))) - _CxA.y) / max(_CxA.z - _CxA.y, 1e-4));
            float2 P = CM_FIRE_TEX(_FrPerturb, g0).rg * 2 - 1;
            half s1 = saturate((CM_FIRE_TEX(_SwB, g0 + t * _CxC.xy + P * _CxD.x).r - _CxB.x) / (max(_CxB.y, 0.001) - _CxB.x));
            half s2 = saturate((CM_FIRE_TEX(_SwB, g0 + t * _CxC.zw + P * _CxD.y).a - _CxB.z) / (max(_CxB.w, 0.001) - _CxB.z));
            half k = CM_Smooth01(hx) + CM_Smooth01(s1);
            half4 R = CM_TEX_CLAMP(_RampTex, float2(k, 1 - k));
            half3 C = R.rgb * lerp(_CxE.rgb, _CxF.rgb, k);
            C = CM_R2Dye(C, CM_FIRE_TEX(_DyeMask, g1), 1);
            float2 Q = CM_FIRE_TEX(_FlowTex, g0 * _CxG.x + float2(0, t * _CxG.y)).rg * 2 - 1;
            half D = CM_FIRE_TEX(_MainTex, float2(g1.x + t * _CxD.z, g1.y) + Q * _CxG.z).r;
            half4 M = CM_FIRE_TEX(_MaskTex, g2 + Q * _CxG.w);
            half4 Ov = CM_FIRE_TEX(_DetailMod, g1);
            half4 R6 = CM_TEX_CLAMP(_FrRamp, abs(ndv).xx);
            if (_VdSub < 0.5)
            {
                half3 W = CM_Smooth01(s2) * M.rgb * D * Ov.rgb * R6.rgb * _CxA.w;
                clip(R.a - _Cutoff);
                return CM_R2Out(i, W * C, R.a, false, fogColor);
            }
            half W1 = CM_Smooth01(s2) * M.r * D * Ov.r * R6.r * _CxA.w;
            return CM_R2Out(i, C * W1, R.a * W1, false, fogColor);
        }
        if (_CxMode < 204.5)
        {
            // 204: B16-FLOWPERT (premultiplied, fog to black): F = flow(_FlowTex uv0).rg x 2 - 1; p1 = frac(t perturb.z), p0 = frac(t perturb.z
            // + 0.5); N = lerp(N1, N0, |2 p1 - 1|), Nk = _PerturbTex(uv1 + F pk perturb.y).rg x 2 - 1; T = base(uv0 + N perturb.x); c = T.rgb
            // [x tint (3121320)] [dyed: sum, no sat, _DyeMask uv0 (2659983)]; a = T.a ramp(|N.V|).r diffade soft(dpthfad); out (c a, a).
            // _CxA perturb (x, y, z), _CxB (diffade, softD, dye, 0), _CxC tint (gamma)
            float2 g0 = CM_R2G(i, 0), g1 = CM_R2G(i, 1);
            float2 F = CM_FIRE_TEX(_FlowTex, g0).rg * 2 - 1;
            float p1 = frac(t * _CxA.z), p0 = frac(t * _CxA.z + 0.5);
            float2 N0 = CM_FIRE_TEX(_PerturbTex, g1 + F * p0 * _CxA.y).rg * 2 - 1;
            float2 N1 = CM_FIRE_TEX(_PerturbTex, g1 + F * p1 * _CxA.y).rg * 2 - 1;
            float2 N = lerp(N1, N0, abs(2 * p1 - 1));
            float2 u = g0 + N * _CxA.x;
            half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(u.x, 1 - u.y)));
            half3 c = T.rgb * _CxC.rgb;
            if (_CxB.z > 0.5) c = CM_R2Dye(c, CM_FIRE_TEX(_DyeMask, g0), 1);
            half sf = sceneD >= 0 && _CxB.y > 0 ? CM_Smooth01(saturate(dGap / _CxB.y)) : 1;
            half a = T.a * CM_TEX_CLAMP(_FrRamp, abs(ndv).xx).r * _CxB.x * sf;
            return CM_R2Out(i, c * a, a, false, fogColor);
        }
    }
    // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner, GW2Core.cginc)
    if (_CxMode < 208.5)
    {
        if (_CxMode < 205.5)
        {
            // 205: B16-NOISEDYE (2508306 / 2508307; straight + AlphaRef, fog to colour; the blend UNPROVEN). Transcribed from batch_16.md:
            // t0 base _MainTex, t1 glow layer _DetailMod, t2 perturb A _PerturbTex, t3 perturb B _FrPerturb, t4 mask _MaskTex, t5 emissive
            // _EmissionMap, t6 dye mask _DyeMask (uv1), t7 noise _DissolveTex. UVs: uv0, uv1, the two mask UVs uv2 / uv3 (UNPROVEN sets).
            // _CxA nsscrsc, _CxB (noisest.xy, stepodi.xy), _CxC scrptrd, _CxD (ptrbsca, distscl, maskscl.x, maskscl.y), _CxE perturb,
            // _CxF pertglo, _CxG scrmsk, _CxH (nsestpo.xyz, ripanim); _R2A (difbmul, mskbglo, mskaglo, mincol), _R2B (maskov.xy, glofade, diffade),
            // _R2C difcol (gamma), _R2D modtwox (gamma)
            float2 g0 = CM_R2G(i, 0), g1 = CM_R2G(i, 1), g2 = CM_R2G(i, 2), g3 = CM_R2G(i, 3);
            float2 nUV = frac(t * _CxA.xy) + _CxA.z * g0;
            float4 sc = frac(-t * _CxC);
            float2 PA = CM_FIRE_TEX(_PerturbTex, _CxD.x * g0 + sc.xy).rg * 2 - 1;
            float2 PB = CM_FIRE_TEX(_FrPerturb, _CxD.y * g0 + sc.zw).rg * 2 - 1;
            half N = CM_FIRE_TEX(_DissolveTex, nUV + PA * _CxE.x).r;
            half ns = CM_Smooth01(saturate((N - _CxB.x) / max(_CxB.y - _CxB.x, 1e-4)));
            half nx = max(ns, _CxH.x), ny = max(ns, _CxH.y), nz = max(ns, _CxH.z);
            float2 uvMA = g2 * _CxD.w + frac(t * _CxG.zw) + PA * _CxE.x + PB * _CxE.y;
            float2 uvMB = g3 * _CxD.z + frac(t * _CxG.xy) + PA * _CxE.z + PB * _CxE.w - 0.5 * (_CxE.z + _CxE.w);
            half2 MA = CM_FIRE_TEX(_MaskTex, uvMA).ba, MB = CM_FIRE_TEX(_MaskTex, uvMB).rg;
            float2 uvB = g1 + PB * _CxF.w + PA * _CxF.z, uvG = g1 + PB * _CxF.y + PA * _CxF.x;
            half4 B = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(uvB.x, 1 - uvB.y)));
            half4 G = CM_VdG(CM_FIRE_TEX(_DetailMod, uvB));
            half3 E = CM_VdG(CM_FIRE_TEX(_EmissionMap, uvG)).rgb;
            half mk = max(ny * MA.x, _R2B.y) * max(nz * MB.x, _R2B.x);
            half A = mk * B.a * _R2B.w;
            half g = ny * MA.y * MB.y * nz * nz;
            float ra = _CxH.w;
            half R = 2 * CM_Smooth01(saturate((lerp(2 * A * g, A, ra) - (1 - 2 * ra)) / max(3 * ra, 1e-4)));
            half w = min(R, A);
            half S = CM_Smooth01(saturate((w - _CxB.z) / max(_CxB.w - _CxB.z, 1e-4)));
            clip(w * S - _Cutoff);
            half3 C0 = B.rgb + G.a * (2 * _R2A.x * nx * G.rgb);
            half3 C1 = lerp(C0, _R2A.y * ny * MA.x * _R2C.rgb, ny * MA.y);
            half3 C2 = lerp(C1, _R2A.z * nz * MB.x * _R2C.rgb, MB.y * nz * nz);
            half3 C3 = min(2 * C2 * _R2D.rgb, _R2A.w) + E * _R2B.z;
            half3 D = CM_R2Dye(C3, CM_FIRE_TEX(_DyeMask, g1), 1);
            return CM_R2Out(i, D * S, w * S, true, fogColor);
        }
        if (_CxMode < 206.5)
        {
            // 206: B19-cutglow (3805123; opaque, unlit). P = _PerturbTex(uv1).rg x 2 - 1; M = _MaskTex(uv0'); G = glow _DetailMod(uv1' + P M.a
            // gloptrb).rgb; C = cutout _SwB(uv0' + P M.g cutptrb), discard C.r cutout < 0.5; Q = (_FrPerturb(uv1).rg x 2 - 1) M.r; D = _MainTex(
            // uv0 + Q prxptrb - viewTS pardist).rgb; e = step(C.g + sat(1 - edgeoff); stepmin, stepmax); rgb = D + G + 2 e edgecol M.b, fog.
            // uv0' / uv1' are the second TexTransforms of UV0 / UV1: read as uv2 / uv3 here (UNPROVEN).
            // _CxA (prxptrb, pardist, gloptrb, cutptrb), _CxB (cutout, stepmin, stepmax, edgeoff), _CxC edgecol (gamma)
            float2 g0 = CM_R2G(i, 0), g1 = CM_R2G(i, 1), g0b = CM_R2G(i, 2), g1b = CM_R2G(i, 3);
            float2 P = CM_FIRE_TEX(_PerturbTex, g1).rg * 2 - 1;
            half4 M = CM_FIRE_TEX(_MaskTex, g0b);
            half3 G = CM_VdG(CM_FIRE_TEX(_DetailMod, g1b + P * M.a * _CxA.z)).rgb;
            half4 Cc = CM_FIRE_TEX(_SwB, g0b + P * M.g * _CxA.w);
            clip(Cc.r * _CxB.x - 0.5);
            float2 Q = (CM_FIRE_TEX(_FrPerturb, g1).rg * 2 - 1) * M.r;
            float2 ud = g0 + Q * _CxA.x - vTS * _CxA.y;
            half3 D = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ud.x, 1 - ud.y))).rgb;
            half e = CM_R2Win(Cc.g + saturate(1 - _CxB.w), _CxB.y, _CxB.z);
            return CM_R2Out(i, D + G + 2 * e * _CxC.rgb * M.b, 1, true, fogColor);
        }
        if (_CxMode < 207.5)
        {
            // 207: B19-parascreen (3711325; opaque, unlit). r = (1 - sat(N.V))^max(rimpow, 1); P = _PerturbTex(uv0').rg x 2 - 1; A / B =
            // _MainTex / _DetailMod at uv1 + P difptrb / decptrb - viewTS pardist; c = 2 lerp(A, B, blend _MaskTex(uv1').r) mod(_SwB uv0).rgb;
            // rgb = c + rimc r (1 - c) (the normal map t4 is not read: the geometric normal stands in). uv0' / uv1' as uv2 / uv3 (UNPROVEN).
            // _CxA (difptrb, decptrb, pardist, rimpow), _CxB rimc (gamma)
            float2 g0 = CM_R2G(i, 0), g1 = CM_R2G(i, 1), g0b = CM_R2G(i, 2), g1b = CM_R2G(i, 3);
            half r = pow(max(1 - saturate(ndv), 1e-5), max(_CxA.w, 1));
            float2 P = CM_FIRE_TEX(_PerturbTex, g0b).rg * 2 - 1;
            float2 ua = g1 + P * _CxA.x - vTS * _CxA.z, ub = g1 + P * _CxA.y - vTS * _CxA.z;
            half3 A = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ua.x, 1 - ua.y))).rgb;
            half3 B = CM_VdG(CM_FIRE_TEX(_DetailMod, ub)).rgb;
            half3 c = 2 * lerp(A, B, CM_FIRE_TEX(_MaskTex, g1b).r) * CM_VdG(CM_FIRE_TEX(_SwB, g0)).rgb;
            return CM_R2Out(i, c + _CxB.rgb * r * (1 - c), 1, true, fogColor);
        }
        if (_CxMode < 208.5)
        {
            // 208: B17 triedge (2149778; One / One, fog to black). col = tri(_MainTex, P, texscal, uv0 + t scroll) txcolor; pp = uv0 +
            // (_PerturbTex(uv0 pscale + t pscroll).rg x 2 - 1) 0.104124; N = normal(_BumpMap pp) in the tangent frame; e = step((1 - sat(V.N))
            // ^fresnel; edgemin, edgemax); rgb = 2 col + 2 e egcolor; s = max(N_geo . H, 1e-4)^specpow 0.5, H = normalize(V + sun direction (main
            // light, read only)); out ((rgb diffade + 4 speccol sunColor s), diffade). P: GW2 world position (UNPROVEN: world vs model)
            // _CxA (scrollu, scrollv, pscrolu, pscrolv), _CxB (texscal, pscale, fresnel, specpow), _CxC (edgemin, edgemax, diffade),
            // _CxD txcolor, _CxE egcolor, _CxF speccol (all gamma)
            float2 g0 = CM_R2G(i, 0);
            float3 w = CM_R2TriW(NwG);
            half3 col = CM_VdG(CM_R2TRI(_MainTex, Pw, _CxB.x, g0 + t * _CxA.xy, w)).rgb * _CxD.rgb;
            float2 pp = g0 + (CM_FIRE_TEX(_PerturbTex, g0 * _CxB.y + t * _CxA.zw).rg * 2 - 1) * 0.104124;
            float3 nt = UnpackNormal(CM_FIRE_TEX(_BumpMap, pp));
            float3 N = normalize(nt.x * Tt + nt.y * Bt + nt.z * Nw);
            half e = CM_R2Win(pow(max(1 - saturate(dot(Vw, N)), 1e-5), _CxB.z), _CxC.x, _CxC.y);
            half3 rgb = 2 * col + 2 * e * _CxE.rgb;
            float3 H = normalize(Vw + normalize(_WorldSpaceLightPos0.xyz + 1e-6));
            half s = pow(max(dot(Nw, H), 1e-4), _CxB.w) * 0.5;
            half3 sun = _LightColor0.rgb;
            #if !defined(UNITY_COLORSPACE_GAMMA)
                sun = LinearToGammaSpace(max(sun, 0));
            #endif
            return CM_R2Out(i, rgb * _CxC.z + 4 * _CxF.rgb * sun * s, _CxC.z, false, fogColor);
        }
    }
    return 0;
}

#endif
