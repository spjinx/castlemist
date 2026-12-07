// castlemist: AMAT census round r4 (batches 26-31, ps read 2026-11-07; amat_census/read/batch_26..31.md,
// amat_census/integrate_r4.md). Included by GW2Core.cginc inside the forward-pass guards, after CM_Dye.
// Two shared bodies live here (INTEGRATE_NOTES "Shared bodies"; this round owns both):
//
//   dye forms   CM_R4Dye(lin, uv01, uv23): _UseDye with _R4DyeForm 400 (sequential, CM_DyeSeq: batch 17 S3 form 2,
//               R3 / R4 applied to the channel-2 colour) or 401 (weighted sum without the final saturate, the census
//               "transposed" form); _R4DyeK selects the mask channels ((1, 1, 0, 0): the hsgldr glider / Dye2 form);
//               _R4DyeOpt.x 1 drops the rows' offset (.w; the 3x3 dp3 form). _R4DyeForm 0 keeps GW2Core's CM_Dye.
//               The rows are the existing _Dye1R.._Dye4B (hsmnt a..n, hsgldr a..f, hsarmr: bound by name in C#).
//   ripple-on-lit / rise
//               CM_R4RippleSurface(i, viewDir, baseAlpha): 3670906's ripple maths as an add-on on a lit body (B26-RIPLIT
//               == batch 27-29 "B14" == batch 31 RIP == batch 30 L-RISE): clips sat(2 T.a) dn < 0.5 and leaves the unlit
//               emission in cm_R4Emit (added in fragBase after the lighting, before the fog). _R4Rip 400 = the full
//               ripple, 401 = L-RISE's simple form (2075806: no noise / triplanar, edge 0.1).
//
// Every term not traced line by line in the specs is marked UNPROVEN. No light is added anywhere (shader-only colour).

#ifndef CASTLEMIST_GW2_CENSUS_R4_INCLUDED
#define CASTLEMIST_GW2_CENSUS_R4_INCLUDED

half _R4DyeForm;
float4 _R4DyeK, _R4DyeOpt;
half _R4Rip, _R4RipAnim;
float4 _R4RipA, _R4RipF, _R4RipN, _R4RipO, _R4RipC;
float4 _R4RipLo, _R4RipHi, _R4TrLo, _R4TrHi;

static half3 cm_R4Emit = 0;

// One channel's three rows on (c, w) (w = 0: the 3x3 form, no offset). Census merge 2026-11-08: the same maths as round r1's
// CM_DyeRowsW / CM_DyeG (GW2Core.cginc, census batches 11-15), so these two forward to them (one body for both rounds).
half3 CM_R4Rows(half3 c, float4 r, float4 g, float4 b, half w) { return CM_DyeRowsW(c, r, g, b, w); }

// The census dye forms on GW2's 0..1 gamma colour c with the mask weights k (already channel-selected): form 400 sequential (batch 17
// S3 form 2: c1 = lerp(c, R1(c), m.r); c2 = lerp(c1, R2(c), m.g); c3 = lerp(c2, R3(c2), m.b); c4 = lerp(c3, R4(c2), m.a); whether R3 / R4
// read c or c2 differs between the batch 17 and batch 26 wording, UNPROVEN, batch 17's is taken), 401 the weighted sum (CM_Dye's maths
// without its final saturate). = CM_DyeG with seq = (form 400).
half3 CM_R4DyeG(half3 c, half4 k, float form, half w) { return CM_DyeG(c, k, form < 400.5, w); }

// The _UseDye block in the census forms (_R4DyeForm 400 / 401): the mask _DyeMask at _DyeMaskUV, x _R4DyeK
half3 CM_R4Dye(half3 lin, float4 uv01, float4 uv23)
{
    half4 k = CM_TEX(_DyeMask, CM_PickUV(uv01, uv23, _DyeMaskUV)) * _R4DyeK;
    half3 c = lin;
    #if !defined(UNITY_COLORSPACE_GAMMA)
        c = LinearToGammaSpace(max(lin, 0));
    #endif
    c = CM_R4DyeG(c, k, _R4DyeForm, _R4DyeOpt.x > 0.5 ? 0 : 1);
    #if !defined(UNITY_COLORSPACE_GAMMA)
        c = GammaToLinearSpace(max(c, 0));
    #endif
    return c;
}

// Census phase 3: the post-light dye forms (_UseDye with _R4DyeForm 900-902; CM_Surface skips its albedo dye for them). fragBase runs this
// on the final lit colour (+ emission, + cm_R4Emit) before the fog: 900 = batch 36 369f / 93b3 `_DyePostLight` (the weighted / transposed
// sum, mask _DyeMask); 901 = batch 36 7db8 / 67ba `_GuildRecolor` (two affine rows sets hsgldr a..f, sequential, mask .rg x _R4DyeK);
// 902 = batch 34 86ac `_LitPostDye` (the same with the constant weights _R4DyeK = dyechan, no mask). UNPROVEN: GW2 dyes its whole output,
// Unity's added lights (ForwardAdd) are not dyed.
half3 CM_R9PostDye(half3 lin, float4 uv01, float4 uv23)
{
    half4 k = _R4DyeForm > 901.5 ? (half4)_R4DyeK : CM_TEX(_DyeMask, CM_PickUV(uv01, uv23, _DyeMaskUV)) * _R4DyeK;
    half3 c = lin;
    #if !defined(UNITY_COLORSPACE_GAMMA)
        c = LinearToGammaSpace(max(lin, 0));
    #endif
    c = CM_DyeG(c, k, _R4DyeForm > 900.5, 1);
    #if !defined(UNITY_COLORSPACE_GAMMA)
        c = GammaToLinearSpace(max(c, 0));
    #endif
    return c;
}

// Channel 4's dye of pure red, D4 = M4 (1, 0, 0, 1) (the ripple dye colours of batches 27 / 28, "RIPDYE")
half3 CM_R4D4() { return half3(_Dye4R.x + _Dye4R.w, _Dye4G.x + _Dye4G.w, _Dye4B.x + _Dye4B.w); }

// Ripple-on-lit / rise (see the header). Properties:
//   _R4RipA = (minscl, maxscl, prtbrip, triplanar-as-normals), _R4RipAnim = ripanim (clip-animated)        _R4RipF = sclspdf (x unused, yz noise scroll, w noise scale)
//   _R4RipN = sclspdn (x triplanar scale, yz scroll)      _R4RipO = (rim scale, noise raw, height sign, edge)
//   _R4RipC = (colour mode, GW2 units per object unit, triplanar scale factor, no-hole cut)
//   _R4RipLo / _R4RipHi: the sweep colour RC = lerp(lo, hi, T.r); _R4TrLo / _R4TrHi: the band colour TC = lerp(lo, hi, T.r), TC.a
//   lerps the band between 2 p RC and 2 sm TC. Colour modes: 0 the four vectors (literal or uniform sets), 1 RIPDYE A, 2 RIPDYE B,
//   3 RIPDYE C (k = D4; A uses R1 / R4 of (1, .4549, .4549)). Maps: the noise _SfFlow (rg, at uv0), the triplanar tile _SfTile.
// rim scale: 1 = 1 - (1 - N.V)^4 (rim4); 0.8 = batch 31's rim08 1 - (0.2 + 0.8 (1 - N.V)^4) and batch 28's _RippleRim 0.8 (equal);
// < 0: the constant -x (no N.V term).
// height sign: +1 = (512 minscl - z) / (512 (minscl + maxscl)) (3670906 / B14 / RIP); -1 = / (512 (maxscl - minscl)). Census phase 3
// (2026-11-08): every L-RISE / B22-RIPPLE / baked-rise shader of batches 22 / 30 / 48 / 54 (26 hashes, 2029156's 3bd1 included) computes
// `mul r, minscl, -512; mad r, maxscl, 512, -r` = 512 (maxscl + minscl) in its dxbc: batch 30's "- minscl" was a misread, so the C# now
// writes +1 for all of them (-1 is kept as an option, no AMAT uses it).
// One triplanar tap in GW2's gamma. Census phase 3: _R4RipA.w 1 = `_RippleTexNormal` (batch 37 3144 1876409, batch 38 b5ba 1876408):
// the tap decoded as a tangent normal (rg 2 - 1, sqrt(1 - |rg|^2)) before the blend (X.r = the blended n.x).
half3 CM_R4TriTap(float2 uv)
{
    half3 T = CM_FIRE_TEX(_SfTile, uv).rgb;
    #if !defined(UNITY_COLORSPACE_GAMMA)
        half3 Tg = LinearToGammaSpace(T);                        // as the 3670906 port reads it
    #else
        half3 Tg = T;
    #endif
    half2 n = Tg.rg * 2 - 1;                                   // the stored bytes (the map imports as colour)
    return _R4RipA.w > 0.5 ? half3(n, sqrt(saturate(1 - dot(n, n)))) : Tg;
}

void CM_R4RippleSurface(v2f i, float3 viewDir, half baseAlpha)
{
    cm_R4Emit = 0;
    float t = _Time.y;
    float3 N = normalize(i.worldNormal);
    half nv = saturate(dot(N, viewDir));
    // census phase 3: _R4RipO.x < 0 is a rim of the constant -x with no N.V term (batch 48 f774 2056403 "rim = 1", `_RiseNoRim`)
    half rim = _R4RipO.x < 0 ? -_R4RipO.x : _R4RipO.x * (1 - pow(1 - nv, 4));
    float3 ob = CM_ObjPos(i) * max(_R4RipC.y, 1e-6);
    float3 P = float3(ob.x, ob.z, -ob.y);                       // GW2 model axes (z down), as the 3670906 port; object vs world UNPROVEN
    float minscl = _R4RipA.x, maxscl = _R4RipA.y;
    float den = 512 * (maxscl + _R4RipO.z * minscl);
    float q0 = (512 * minscl - P.z) / (abs(den) > 1e-6 ? den : 1e-6);
    // the body's holes test (a body without one: dn alone). Census phase 3: _R4RipC.w 1 = `_RiseCutNoHole` (batch 54 b4c2 / 7a59 / 3ede /
    // 2513, batch 48 0805: prepassTextureCutout false, the clip is on the rise band only even when the body is alpha-tested)
    half a2 = _AlphaTest > 0.5 && _R4RipC.w < 0.5 ? saturate(2 * baseAlpha) : 1;
    half3 rip = 0;
    if (_R4Rip > 400.5)
    {
        // 401, L-RISE simple (2075806, batch 30): q = smooth01(sat(q0)) - ripanim; edge 0.1; no noise / triplanar
        float q = CM_Smooth01(saturate(q0)) - _R4RipAnim;
        half X = saturate(13.333333 * q), Y = CM_Smooth01(saturate(-13.333333 * (q - 0.1))), Z = CM_Smooth01(saturate(3.333333 * (q + 0.25)));
        clip(a2 * Y - 0.5);
        half e1 = CM_Smooth01(min(CM_Smooth01(X) * Y * rim, 1)), e2 = CM_Smooth01(min(0.5 * Z * Y, 1));
        rip = 2 * e1 * lerp(_R4RipLo.rgb, _R4RipHi.rgb, e1) + 2 * e2 * lerp(_R4TrLo.rgb, _R4TrHi.rgb, e2);
    }
    else
    {
        float2 g0 = CM_FireG(i.uv01.xy);
        float2 nz = CM_FIRE_TEX(_SfFlow, g0 + t * _R4RipF.yz).rg;
        if (_R4RipO.y < 0.5) nz = nz * 2 - 1;                    // c690 / 1229 / 2124189: raw (the noise map unsigned)
        nz *= _R4RipF.w;
        float h = saturate(q0 + _R4RipA.z * nz.y);
        float x = h * h * (3 - 2 * h) - _R4RipAnim;
        float edge = _R4RipO.w > 0 ? _R4RipO.w : 0.15;
        half up = CM_Smooth01(saturate(x * 13.333333)), dn = CM_Smooth01(saturate((edge - x) * 13.333333));
        half lo = CM_Smooth01(saturate((x + 0.25) * 3.333333));
        clip(a2 * dn - 0.5);                                     // the body's holes test x dn: the mesh dissolves above the line
        half K = up * dn * rim;
        float2 off = t * _R4RipN.yz + nz;
        float sc = _R4RipN.x * (_R4RipC.z != 0 ? _R4RipC.z : 1); // 2191508's 0.01 sclspdn.x would go here (R-FADE not ported)
        float3 w3 = max((abs(float3(N.x, N.z, N.y)) - 0.2) * 7, 0);
        w3 /= max(w3.x + w3.y + w3.z, 1e-5);
        half3 T = CM_R4TriTap(float2(P.y, P.z) * sc + off) * w3.x
                + CM_R4TriTap(float2(P.x, P.z) * sc + off) * w3.y
                + CM_R4TriTap(float2(P.x, -P.y) * sc + off) * w3.z;
        half p = CM_Smooth01(saturate(K / max(2 * T.r, 1e-4)));
        half sm = CM_Smooth01(saturate(lo * dn / max(4 * T.r, 1e-4)));
        half3 RC, TC; half TCa = 1;
        int cm = (int)round(_R4RipC.x);
        if (cm == 0)
        {
            RC = lerp(_R4RipLo.rgb, _R4RipHi.rgb, T.r);
            half4 tc = lerp(_R4TrLo, _R4TrHi, T.r);
            TC = tc.rgb; TCa = tc.a;
        }
        else
        {
            half3 k = CM_R4D4();
            if (cm == 1)        // RIPDYE A (ac75 2191504): band lerp(k, R1(1,.4549,.4549)), sweep lerp(k, R4(1,.4549,.4549))
            {
                half3 c0 = half3(1, 0.4549, 0.4549);
                TC = lerp(k, CM_R4Rows(c0, _Dye1R, _Dye1G, _Dye1B, 1), T.r);
                RC = lerp(k, CM_R4Rows(c0, _Dye4R, _Dye4G, _Dye4B, 1), T.r);
            }
            else if (cm == 2)   // RIPDYE B (ffa5, d909; batch 28 _RippleDyeCol 1): band lerp(k, sat(k + 0.5)), sweep k (1 - 0.5 T.r)
            {
                TC = lerp(k, saturate(k + 0.5), T.r);
                RC = k * (1 - 0.5 * T.r);
            }
            else                // RIPDYE C (5f11): k for both (GW2 saturates sat(4 band k): the form is UNPROVEN)
            {
                TC = k; RC = k;
            }
        }
        half3 E = lerp(2 * p * RC, 2 * sm * TC, TCa);
        rip = (1 - p) * sm * E + 1.5 * saturate(2 * K * T) * RC;
    }
    #if !defined(UNITY_COLORSPACE_GAMMA)
        rip = GammaToLinearSpace(max(rip, 0));
    #endif
    cm_R4Emit = rip;
}

// Census r4 mesh effects (_UseCensusFx with _CxMode 400-499), unlit, in GW2's gamma, the colour converted at the end; the caller fogs.
//   400: FX-ROTRING 3107323 (batch 30 b933; SrcAlpha / InvSrcAlpha, AlphaRef): uv' = (uvoffst.zw uv + uvoffst.xy) about the centre,
//        rotated per tap by t x rota / rotb; a = (sum_c t0(rot(t rota.c)).c x t1(rot(t rotb.x)).B + t1(rot(t rotb.y)).G
//        + t1(rot(t rotb.x)).G) x lerp(t2.R, t2.G, mltblnd.y); rgb = DyeSeq(color.rgb mltblnd.x, t3). t0 _MainTex, t1 _MaskTex,
//        t2 _VdTex (uv0), t3 _DyeMask (uv0). _CxA = rota, _CxB = (rotb.x, rotb.y, mltblnd.x, mltblnd.y), _CxC = uvoffst, _CxD = color.
//        Whether the rotation turns clockwise in GW2's v-down uv is UNPROVEN (the sense of rota).
float2 CM_R4Rot(float2 p, float a) { float s, c; sincos(a, s, c); return float2(p.x * c - p.y * s, p.x * s + p.y * c) + 0.5; }
half4 CM_R4Mesh(v2f i)
{
    float t = _Time.y;
    float2 g0 = CM_FireG(i.uv01.xy);
    half4 o = 0;
    if (_CxMode < 400.5)
    {
        float2 p = float2(_CxC.z * g0.x + _CxC.x, _CxC.w * g0.y + _CxC.y) - 0.5;
        half a0 = CM_VdG(CM_FIRE_TEX(_MainTex, CM_R4Rot(p, t * _CxA.x))).r + CM_VdG(CM_FIRE_TEX(_MainTex, CM_R4Rot(p, t * _CxA.y))).g
                + CM_VdG(CM_FIRE_TEX(_MainTex, CM_R4Rot(p, t * _CxA.z))).b + CM_FIRE_TEX(_MainTex, CM_R4Rot(p, t * _CxA.w)).a;
        half4 bx = CM_VdG(CM_FIRE_TEX(_MaskTex, CM_R4Rot(p, t * _CxB.x)));
        half a1 = CM_VdG(CM_FIRE_TEX(_MaskTex, CM_R4Rot(p, t * _CxB.y))).g + bx.g;
        half4 mk = CM_VdG(CM_FIRE_TEX(_VdTex, g0));
        half a = (a0 * bx.b + a1) * lerp(mk.r, mk.g, _CxB.w) * _CxD.w;
        clip(a - _Cutoff);
        half4 k = CM_FIRE_TEX(_DyeMask, g0) * _R4DyeK;
        half3 c = CM_R4DyeG(_CxD.rgb * _CxB.z, k, 400, 1);
        o = half4(CM_VdL(c), saturate(a));
    }
    return o;
}

#endif // CASTLEMIST_GW2_CENSUS_R4_INCLUDED
