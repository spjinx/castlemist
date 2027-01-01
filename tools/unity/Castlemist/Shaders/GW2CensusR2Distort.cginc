// castlemist: AMAT census round r2 (batches 18-20; amat_census/read/batch_18..20.md, ps read 2026-11-07), GW2 Distort modes
// _FlowRamp.x 200-299 (frag calls CM_CensusR2Distort first for them). The maths runs in GW2's gamma (the grab and the vertex colour
// converted in, the result out), as modes 7 / 10 / 11 / 26 do. Constants _R2A.._R2D (the dyes: shared:Dye forms (owner r4)); textures reuse the existing
// slots; _Tint (a Color) reaches the shader linearised: R2G takes it back to GW2's gamma. Routing: Editor/CastlemistCensusR2.cs. UNPROVEN where marked.
//
//  200 the soft particle refractions (709206 / 729279 shape) with colour / dye / glow options     201 the 959502 shape (mode 26 family)
//  202 the chromatic refraction (mode 3) variants of batch 19                                     203 D-DG dual-grab fresnel (53719, 681502)
//  204 D-SCAN scan-line overlay (1485013)    205 D-PCL perturbed colour lerp (977535)    206 D19-fadectrl (3331546)
//  207 D19-flowstep (1761602)

#ifndef CM_CENSUS_R2_DISTORT_INCLUDED
#define CM_CENSUS_R2_DISTORT_INCLUDED

float4 _R2A, _R2B, _R2C, _R2D;

half3 R2G(half3 c) { return IsGammaSpace() ? c : LinearToGammaSpace(max(c, 0)); }
half3 R2L(half3 c) { return IsGammaSpace() ? c : GammaToLinearSpace(max(c, 0)); }
half R2Lum(half3 c) { return dot(c, half3(0.3, 0.59, 0.11)); }
float2 R2U(float2 gw2Offset) { return float2(gw2Offset.x, -gw2Offset.y); }   // a GW2 uv offset (v down) in Unity uv
#define R2TEX(tex, uv) UNITY_SAMPLE_TEX2D_SAMPLER(tex, _DistortTex, uv)
// shared:Dye forms (owner r4): the call site of round r4's dye forms (1 sequential, 2 sum, 3 constant two channels with m = dyechan);
// an identity until it is wired (the Distort shader has no dye rows yet: r4's binder adds them)
half3 R2Dye(half3 c, half4 m, float form) { return c; }
// GW2's YIQ hue turn (GW2Particle.cginc 3331524): h += dh, chroma x cs, all x val
half3 R2Yiq(half3 c, half dh, half cs, half val)
{
    half Y = dot(c, half3(0.299, 0.587, 0.114)), I = dot(c, half3(0.596, -0.275, -0.321)), Q = dot(c, half3(0.212, -0.523, 0.311));
    half h = atan2(Q, I) + dh, ch = sqrt(I * I + Q * Q) * cs;
    I = ch * cos(h); Q = ch * sin(h);
    return half3(Y + 0.956 * I + 0.621 * Q, Y - 0.272 * I - 0.647 * Q, Y - 1.107 * I + 1.704 * Q) * val;
}
half R2Soft(float2 suv, float z)
{
    if (_SoftFade < 0.5) return 1;
    float scene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE(_CameraDepthTexture, suv));
    return Smooth01(saturate((scene - z) / max(_DepDist, 1e-4)));
}
half R2Win(half x, float lo, float hi) { float d = hi - lo; return Smooth01(abs(d) > 1e-6 ? saturate((x - lo) / d) : (x > lo ? 1 : 0)); }
half3 R2Win3(half3 x, float lo, float hi) { return half3(R2Win(x.r, lo, hi), R2Win(x.g, lo, hi), R2Win(x.b, lo, hi)); }

fixed4 R2DOut(v2f i, half3 rgbGamma, half a, bool fogOn)
{
    fixed4 c = fixed4(R2L(rgbGamma), a);
    if (fogOn && !CM_ApplyGW2Haze(c, i.worldPos))
    {
        if (_AdditiveFog > 0.5) { UNITY_APPLY_FOG_COLOR(i.fogCoord, c, fixed4(0, 0, 0, 0)); }
        else { UNITY_APPLY_FOG(i.fogCoord, c); }
    }
    return c;
}

fixed4 CM_CensusR2Distort(v2f i, fixed facing)
{
    float2 suv = i.grabPos.xy / i.grabPos.w;
    float z = i.grabPos.z;
    float t = _Time.y;
    float3 v = normalize(_WorldSpaceCameraPos - i.worldPos);
    float3 wn = normalize(i.worldNormal) * (facing > 0 ? 1.0 : -1.0);
    float2 u0 = UVSet(i, 0), u1 = UVSet(i, 1), u2 = UVSet(i, 2), u3 = UVSet(i, 3);
    half4 vg = half4(R2G(i.color.rgb), i.color.a);
    float fx = _FlowRamp.x;
    bool fogOn = _R2D.w < 0.5;   // _R2D.w 1: the ps has no fog term
    if (fx < 200.5)
    {
        // 200 (709206 / 729279 shape, batch 20 S1): off = (distort(uv0).rg x 2 - 1) distort [x the view reflection: _R2A.z]; G = the grab (no
        // foreground test); a = mask(uv0).ch (_MaskChannel; 3 = the distort map's own alpha when _MaskTex is the same map) vc.a soft (_DepDist).
        // _R2A.x colour: 0 2 G vc.rgb, 1 G - vc.rgb (724105), 2 2 lerp(lum G, G, saturat) vc.rgb (919288; _R2B.z), 3 4 G lerp(lum P, P, dyesat)
        // vc.r (2671674; P the runtime palette: white stand-in _R2C.rgb, UNPROVEN; dyesat _R2B.x), 4 2 G DyeSeq(vc.rgb, _MainTex(uv0)) (1861599);
        // _R2A.y dye on the colour: 1 sequential (_MainTex uv0), 2 sum (_MainTex uv0), 3 constant (dyechan _R2B.xy);
        // _R2A.w 1 the light glow (2185832): q = (uv0 + d ltptrb) lscale + t (scrligu, scrligv) (GW2 uv), s = window(_DistortTex2(q).rgb;
        // ltstpmi, ltstpma) edgeglo, c = C + 2 s glocol C^2 (before the dye), a x (1 + 2 s.r c.r); _R2C (ltstpmi, ltstpma, edgeglo, ltptrb),
        // _R2D.xyz (lscale, scrligu, scrligv), _CubeCol glocol
        half4 Dm = UNITY_SAMPLE_TEX2D(_DistortTex, u0);
        float2 d = Dm.rg * 2 - 1;
        float2 off = d * _Distort;
        if (_R2A.z > 0.5) off *= i.viewReflect;
        half3 G = R2G(Grab(suv, off, z));
        half4 M = R2TEX(_MaskTex, u0);
        float ch = _MaskChannel;
        half a = dot(M, half4(ch < 0.5, abs(ch - 1) < 0.5, abs(ch - 2) < 0.5, ch > 2.5)) * i.color.a * R2Soft(suv, z);
        float cm = _R2A.x;
        half3 C;
        if (cm < 0.5) C = 2 * G * vg.rgb;
        else if (cm < 1.5) C = G - vg.rgb;
        else if (cm < 2.5) C = 2 * lerp(R2Lum(G).xxx, G, _R2B.z) * vg.rgb;
        else if (cm < 3.5) { half3 P = _R2C.rgb; C = 4 * G * lerp(R2Lum(P).xxx, P, _R2B.x) * vg.r; }
        else C = 2 * G * R2Dye(vg.rgb, R2TEX(_MainTex, u0), 1);
        if (_R2A.w > 0.5)
        {
            float2 g0 = float2(u0.x, 1 - u0.y);
            float2 q = (g0 + d * _R2C.w) * _R2D.x + t * _R2D.yz;
            half3 s = R2Win3(R2TEX(_DistortTex2, float2(q.x, 1 - q.y)).rgb, _R2C.x, _R2C.y) * _R2C.z;
            C = C + 2 * s * _CubeCol.rgb * C * C;
            C = R2Dye(C, half4(_R2B.xy, 0, 0), _R2A.y);
            a *= 1 + 2 * s.r * C.r;
        }
        else if (_R2A.y > 0.5) C = R2Dye(C, _R2A.y > 2.5 ? half4(_R2B.xy, 0, 0) : R2TEX(_MainTex, u0), _R2A.y);
        clip(a - _Cutoff);
        return R2DOut(i, max(C, 0), a, fogOn);
    }
    if (fx < 201.5)
    {
        // 201 (959502 shape = mode 26 without fdpwr, plus distred; batches 18-20): VC = the vertex colour (_R2A.x 0) or the constant _Tint
        // (1: 1946705 / 1998235 / 2044241 / 2146420; gamma); D = distort(uv0).rg x 2 - 1; M = mask(uv0 + D mpertur [flow warp]).rg [x
        // mask2 (_DistortTex2 at uv1 + D bpertur).rg]; sf = soft; a = smooth01(sat(4 M.r)) sf [x smooth01(sat(VC.a / fdpwr)) when fdpwr > 0];
        // k = |VC.a|^dispow distort; off = D M k sf edge sat(1 - z distred); rgb = 2 G lerp(0.5, VC.rgb, M.r VC.a).
        // _R2A.x 2 = D-HUE 2268725 / 3 = D19-hsv 2270253 (below). _R2B (dispow, fdpwr, distred per Unity unit, mpertur), _R2C (bpertur,
        // mask2 on, flow (1946708: the mask tap at uv0 + flow (0.8 F + 0.4 uv0), F = _RampTex(2 uv0 + frac(t (0.2, 0.15))) x 2 - 1), opaque)
        float sub = _R2A.x;
        half4 VC = sub > 0.5 && sub < 1.5 ? half4(R2G(_Tint.rgb), _Tint.a) : vg;
        half sf = R2Soft(suv, z);
        float2 e = max(1 - abs(suv * 2 - 1), 0);
        float fd = saturate(1 - z * _R2B.z);
        if (sub > 1.5)
        {
            // 2 D-HUE (2268725): s = uv0 + t (scrollh, scrollv); D = distort(s); n = noise _RampTex(s nsedist).r; m0 = smooth01(sat(10 M(uv0).r));
            // M2 = M(uv0 + D mskdist).rg; a = m0 M2.r soft smooth01(sat(vc.a / fdpwr)); P = the palette (white stand-in _CubeCol.rgb,
            // UNPROVEN) turned in YIQ by 2 pi n vc.r hueshif, chroma x vc.g saturtn, x vc.b value; rgb = 2 G P'.
            // 3 D19-hsv (2270253): N = distort(uv0 + t scroll).rg x 2 - 1; M = M(uv0 + N mskdist).rg; a = smooth01(sat(10 M(uv0).r)) M.r soft
            // smooth01(sat(vc.a / fdpwr)); C = sum dye (_MainTex(uv0) colour x R2G(_Tint.rgb), mask _DistortTex2 uv0); hue noise _RampTex((uv0 + t
            // scroll) nsedist).g; rgb = 2 G YIQ(C).
            // _R2C (scrollh, scrollv, mskdist, nsedist), _R2D (hueshif, saturtn, value, -)
            float2 g0 = float2(u0.x, 1 - u0.y);
            float2 gs = g0 + t * _R2C.xy;
            float2 D = UNITY_SAMPLE_TEX2D(_DistortTex, float2(gs.x, 1 - gs.y)).rg * 2 - 1;
            half m0 = Smooth01(saturate(10 * R2TEX(_MaskTex, u0).r));
            half2 M2 = R2TEX(_MaskTex, u0 + R2U(D * _R2C.z)).rg;
            half a = m0 * M2.r * sf * Smooth01(saturate(i.color.a / max(_R2B.y, 1e-4)));
            float va = abs(i.color.a);
            float k = (va > 0 ? pow(va, _R2B.x) : 0) * _Distort;
            half3 S = R2G(Grab(suv, D * M2 * k * sf * e, z));
            float2 gn = gs * _R2C.w;
            half3 C;
            if (sub < 2.5)
            {
                half n = R2TEX(_RampTex, float2(gn.x, 1 - gn.y)).r;
                C = 2 * S * R2Yiq(_CubeCol.rgb, 6.2831 * n * vg.r * _R2D.x, vg.g * _R2D.y, vg.b * _R2D.z);
            }
            else
            {
                half n = R2TEX(_RampTex, float2(gn.x, 1 - gn.y)).g;
                half3 Tc = R2Dye(R2G(R2TEX(_MainTex, u0).rgb) * R2G(_Tint.rgb), R2TEX(_DistortTex2, u0), 2);
                C = 2 * S * R2Yiq(Tc, 6.2831 * n * vg.r * _R2D.x, vg.g * _R2D.y, vg.b * _R2D.z);
            }
            clip(a - _Cutoff);
            return R2DOut(i, max(C, 0), a, fogOn);
        }
        float2 D = UNITY_SAMPLE_TEX2D(_DistortTex, u0).rg * 2 - 1;
        float2 um = u0 + R2U(D * _R2B.w);
        if (_R2C.z != 0)
        {
            float2 g0 = float2(u0.x, 1 - u0.y);
            float2 gf = 2 * g0 + frac(t * float2(0.2, 0.15));
            float2 F = R2TEX(_RampTex, float2(gf.x, 1 - gf.y)).rg * 2 - 1;
            um = u0 + R2U(_R2C.z * (0.8 * F + 0.4 * g0));
        }
        half2 M = R2TEX(_MaskTex, um).rg;
        if (_R2C.y > 0.5) M *= R2TEX(_DistortTex2, u1 + R2U(D * _R2C.x)).rg;
        half a = Smooth01(saturate(4 * M.r)) * sf;
        if (_R2B.y > 0) a *= Smooth01(saturate(VC.a / _R2B.y));
        float va = abs(VC.a);
        float k = (va > 0 ? pow(va, _R2B.x) : 0) * _Distort;
        half3 S = R2G(Grab(suv, D * M * k * sf * e * fd, z));
        half3 C = 2 * S * lerp(0.5, VC.rgb, M.r * VC.a);
        if (_R2C.w > 0.5) return R2DOut(i, max(C, 0), 1, fogOn);   // 1765051: opaque (its rotation of the offset by the VS v2.xy: identity, UNPROVEN)
        clip(a - _Cutoff);
        return R2DOut(i, max(C, 0), a, fogOn);
    }
    if (fx < 202.5)
    {
        // 202: the chromatic refraction (797215 / 1946875, mode 3) variants of batch 19 S1 / S2. k: _R2A.y 0 = 1, 1 = vc.a, 2 = vc.b, 3 = _Tint.a;
        // n = (distort(uv0).rg x 2 - 1) distort k vR; G = (grab(n + k (ru, rv)).r, .. (gu, gv)).g, .. (bu, bv)).b) (_CubeCol.xy / .zw,
        // _StepCol.xy); camfade = max(1 - smooth01(sat(camDist / _R2B.w)), 0) (_R2B.w 0: off); _R2A.x sub:
        //  0 2478898: a = _MainTex(uv0).a vc.a mask.r soft camfade; rgb = G (raw)
        //  1 2306242 / 2374819 / 2475829: = 1946875 x the palette p = lerp(l, normalize(max(P, 0.001)), dyesat) + dyeadd (P white stand-in,
        //    UNPROVEN); _R2B.xy (dyesat, dyeadd)
        //  2 1998586: k = color.w; mask at uv0' + flow.x (_DistortTex2(uv1).rg x 2 - 1) + (offsetu, offsetv) (uv0' as uv2: UNPROVEN);
        //    a = mask.r color.w soft camfade; rgb = 2 G color.rgb; _R2C (flow.x, offsetu, offsetv)
        //  3 2261267: 2 x ramp(|N.V|).r (_RampTex) on the alpha
        //  4 2375034: k = vc.b; T' = _MainTex(uv0) (vc.r, vc.r, vc.r, vc.a); a = mask.r T'.a soft camfade; C = sum dye (2 T'.rgb, _DistortTex2
        //    uv0); rgb = lerp(2 C G, C, vc.g)       5 2329257: 4 with a x sat(1 - vc.b)
        float sub = _R2A.x, km = _R2A.y;
        half k = km < 0.5 ? 1 : km < 1.5 ? i.color.a : km < 2.5 ? vg.b : _Tint.a;
        float2 n = (UNITY_SAMPLE_TEX2D(_DistortTex, u0).rg * 2 - 1) * _Distort * k * i.viewReflect;
        half3 G = R2G(half3(Grab(suv, n + k * _CubeCol.xy, z).r, Grab(suv, n + k * _CubeCol.zw, z).g, Grab(suv, n + k * _StepCol.xy, z).b));
        half cf = _R2B.w > 0 ? max(1 - Smooth01(saturate(distance(_WorldSpaceCameraPos, i.worldPos) / _R2B.w)), 0) : 1;
        half sf = R2Soft(suv, z) * cf;
        half3 C;
        half a;
        if (sub < 0.5)
        {
            a = R2TEX(_MainTex, u0).a * i.color.a * R2TEX(_MaskTex, u0).r * sf;
            C = G;
        }
        else if (sub < 1.5)
        {
            half3 p = normalize(max(_R2D.rgb, 0.001));
            half l = R2Lum(p);
            p = lerp(l.xxx, p, _R2B.x) + _R2B.y;
            C = G * p * vg.rgb * 2;
            a = R2TEX(_MaskTex, u0).r * i.color.a * sf;
        }
        else if (sub < 3.5)
        {
            float2 F = R2TEX(_DistortTex2, u1).rg * 2 - 1;
            float2 um = u2 + R2U(_R2C.x * F + _R2C.yz);
            a = R2TEX(_MaskTex, um).r * _Tint.a * sf;
            float nv = abs(dot(wn, v));
            if (sub > 2.5) a *= R2TEX(_RampTex, float2(nv, 1 - nv)).r;   // GW2 reads (n, n), v down
            C = 2 * G * R2G(_Tint.rgb);
        }
        else
        {
            half4 T = R2TEX(_MainTex, u0);
            T.rgb = R2G(T.rgb) * vg.r;
            T.a *= i.color.a;
            a = R2TEX(_MaskTex, u0).r * T.a * sf;
            if (sub > 4.5) a *= saturate(1 - vg.b);
            half3 Cd = R2Dye(2 * T.rgb, R2TEX(_DistortTex2, u0), 2);
            C = lerp(2 * Cd * G, Cd, vg.g);
        }
        clip(a - _Cutoff);
        return R2DOut(i, max(C, 0), a, fogOn);
    }
    if (fx < 203.5)
    {
        // 203 D-DG (opaque, no foreground test). _R2A.x 0 = 53719: n2 = normal(_DistortTex2 uv1); f = max(1 - |n2 . vTS|^disfren, 0) (vTS
        // the tangent-space view: UNPROVEN); GA = grab((n2.xy distort + distort) vR disrevs), GB = grab((D(uv0) distort + distort) vR);
        // rgb = lerp(GB, GA, f). 1 = 681502: f = |1 + nz|^0.75 (nz = the view-space normal z: 1 - N.V in Unity's sign, UNPROVEN); m =
        // mask(uv1).r; GA = grab(-(n2 distort + distort) m) (n2 at uv2), GB = grab((D distort + distort) m); rgb = 2 lerp(GB, GA, f) tint
        // (_MainTex uv3). _R2B (disrevs, disfren)
        float2 D = UNITY_SAMPLE_TEX2D(_DistortTex, u0).rg * 2 - 1;
        half3 C;
        if (_R2A.x < 0.5)
        {
            float2 n2r = R2TEX(_DistortTex2, u1).rg * 2 - 1;
            float3 n2 = float3(n2r, sqrt(saturate(1 - dot(n2r, n2r))));
            float3 wt = normalize(i.worldTangent.xyz + 1e-6), wb = cross(wn, wt) * (i.worldTangent.w < 0 ? -1 : 1);
            float3 vts = float3(dot(v, wt), -dot(v, wb), dot(v, wn));
            half f = max(1 - pow(abs(dot(n2, vts)), _R2B.y), 0);
            half3 GA = Grab(suv, (n2.xy * _Distort + _Distort) * i.viewReflect * _R2B.x, z);
            half3 GB = Grab(suv, (D * _Distort + _Distort) * i.viewReflect, z);
            C = R2G(lerp(GB, GA, f));
        }
        else
        {
            half m = R2TEX(_MaskTex, u1).r;
            float2 n2r = R2TEX(_DistortTex2, u2).rg * 2 - 1;
            half f = pow(max(1 - saturate(dot(wn, v)), 1e-5), 0.75);
            half3 GA = Grab(suv, -(n2r * _Distort + _Distort) * m, z);
            half3 GB = Grab(suv, (D * _Distort + _Distort) * m, z);
            C = 2 * R2G(lerp(GB, GA, f)) * R2G(R2TEX(_MainTex, u3).rgb);
        }
        return R2DOut(i, max(C, 0), 1, fogOn);
    }
    if (fx < 204.5)
    {
        // 204 D-SCAN (1485013; opaque): off = ((D(uv0) distort + distort) vR) mask(uv1).r, with the foreground test; p = (_RampTex(2 uv2
        // perturb.z - t perturb.xy).rg x 2 - 1) + (_RampTex(uv2 perturb.z + t perturb.xy).rg x 2 - 1), pp = p perturb.w; A = pattern
        // _MainTex(uv1 + pp).rgb; S = scanlines _DistortTex2(uv3 + pp slpertr).rgb scanlb; rgb = G + os (2 window(A; step.xy) difcol + 2 A S
        // slcol) (uv2 / uv3 for GW2's v1.xy / v1.zw: UNPROVEN). _R2B perturb, _R2C (step.x, step.y, slpertr, scanlb), _R2D.x os,
        // _CubeCol difcol, _StepCol slcol (gamma)
        float2 D = UNITY_SAMPLE_TEX2D(_DistortTex, u0).rg * 2 - 1;
        half3 G = R2G(Grab(suv, (D * _Distort + _Distort) * i.viewReflect * R2TEX(_MaskTex, u1).r, z));
        float2 g2 = float2(u2.x, 1 - u2.y), g1 = float2(u1.x, 1 - u1.y), g3 = float2(u3.x, 1 - u3.y);
        float2 qa = 2 * g2 * _R2B.z - t * _R2B.xy, qb = g2 * _R2B.z + t * _R2B.xy;
        float2 p = (R2TEX(_RampTex, float2(qa.x, 1 - qa.y)).rg * 2 - 1) + (R2TEX(_RampTex, float2(qb.x, 1 - qb.y)).rg * 2 - 1);
        float2 pp = p * _R2B.w;
        float2 ua = g1 + pp, us3 = g3 + pp * _R2C.z;
        half3 A = R2TEX(_MainTex, float2(ua.x, 1 - ua.y)).rgb;
        half3 S = R2TEX(_DistortTex2, float2(us3.x, 1 - us3.y)).rgb * _R2C.w;
        half3 C = G + _R2D.x * (2 * R2Win3(A, _R2C.x, _R2C.y) * _CubeCol.rgb + 2 * A * S * _StepCol.rgb);
        return R2DOut(i, max(C, 0), 1, fogOn);
    }
    if (fx < 205.5)
    {
        // 205 D-PCL (977535; opaque, no foreground test, no vR): P = _DistortTex2(uv0 perturb.x + t perturb.zw).rg x 2 - 1; m = mask(uv0 + P
        // percol).a; off = D (1 + perturb.y P) distort.xy mask(uv0).rg; rgb = 2 G lerp(0.498, discol, m). _R2B perturb, _R2C (distort.x,
        // distort.y, percol), _CubeCol discol (gamma)
        float2 g0 = float2(u0.x, 1 - u0.y);
        float2 gp = g0 * _R2B.x + t * _R2B.zw;
        float2 P = R2TEX(_DistortTex2, float2(gp.x, 1 - gp.y)).rg * 2 - 1;
        half m = R2TEX(_MaskTex, u0 + R2U(P * _R2C.z)).a;
        float2 D = UNITY_SAMPLE_TEX2D(_DistortTex, u0).rg * 2 - 1;
        float2 off = D * (1 + _R2B.y * P) * _R2C.xy * R2TEX(_MaskTex, u0).rg;
        half3 C = 2 * R2G(Grab(suv, off, z)) * lerp(0.498, _CubeCol.rgb, m);
        return R2DOut(i, max(C, 0), 1, fogOn);
    }
    if (fx < 206.5)
    {
        // 206 D19-fadectrl (3331546): e = (window(dv; fadctrl.xy), window(dv; fadctrl.zw)), dv = GW2's v2.x fade driver (UNPROVEN: the vertex
        // red stands in); m = smooth01(sat(5 (mask(uv0).rg - e))); a = m.x m.y, AlphaRef; d = (D(uv0).rg x 2 - 1) distort; f = sat(1 - v1.z)
        // (a VS term, UNPROVEN: 0 here); off = d + f (f - d); T = _MainTex(uv0) color; rgb = lerp(G, T.rgb colmult, T.a colmult).
        // _R2B fadctrl, _R2C.x colmult, _Tint color (gamma)
        half dv = vg.r;
        half2 e = half2(R2Win(dv, _R2B.x, _R2B.y), R2Win(dv, _R2B.z, _R2B.w));
        half2 m = Smooth01(saturate(5 * (R2TEX(_MaskTex, u0).rg - e)));
        half a = m.x * m.y;
        clip(a - _Cutoff);
        float2 d = (UNITY_SAMPLE_TEX2D(_DistortTex, u0).rg * 2 - 1) * _Distort;
        half3 G = R2G(Grab(suv, d, z));
        half4 T = R2TEX(_MainTex, u0);
        T.rgb = R2G(T.rgb) * R2G(_Tint.rgb);
        T.a *= _Tint.a;
        return R2DOut(i, lerp(G, T.rgb * _R2C.x, saturate(T.a * _R2C.x)), a, fogOn);
    }
    if (fx < 207.5)
    {
        // 207 D19-flowstep (1761602): k = |vc.r|^flow.z flow.y; F = flow _DistortTex2((uv0'.x + ph + t flow.w, uv0'.y + ph) flow.x).rg x 2 - 1
        // (ph = GW2's per-particle v0.x: 0 here, uv0' = uv0: UNPROVEN); u = uv0' + F k; T = _MainTex(u); D = (_DistortTex(u).rg x 2 - 1) distort;
        // s = window(T.a; vc.g, vc.b) vc.a; sf = soft; a = T.r s sf sf camfade (10000 GW2 units, _R2A.w); c = window(s sf; stepcol.xy);
        // C = lerp(endcl, startcl, c); rgb = 2 (2 T.rgb C) chroma(D vR + the six offsets). _R2B flow, _R2C.xy stepcol, _Tint endcl,
        // _R2D.rgb startcl (gamma)
        float2 g0 = float2(u0.x, 1 - u0.y);
        float k = pow(abs(vg.r), _R2B.z) * _R2B.y;
        float2 gf = float2(g0.x + t * _R2B.w, g0.y) * _R2B.x;
        float2 F = R2TEX(_DistortTex2, float2(gf.x, 1 - gf.y)).rg * 2 - 1;
        float2 gu = g0 + F * k;
        float2 uu = float2(gu.x, 1 - gu.y);
        half4 T = R2TEX(_MainTex, uu);
        T.rgb = R2G(T.rgb);
        float2 D = (UNITY_SAMPLE_TEX2D(_DistortTex, uu).rg * 2 - 1) * _Distort;
        half s = R2Win(T.a, vg.g, vg.b) * i.color.a;
        half sf = R2Soft(suv, z);
        half cf = _R2A.w > 0 ? max(1 - Smooth01(saturate(distance(_WorldSpaceCameraPos, i.worldPos) / _R2A.w)), 0) : 1;
        half a = T.r * s * sf * sf * cf;
        clip(a - _Cutoff);
        half c = R2Win(s * sf, _R2C.x, _R2C.y);
        half3 C = lerp(R2G(_Tint.rgb), _R2D.rgb, c);
        float2 n = D * i.viewReflect;
        half3 G = R2G(half3(Grab(suv, n + _CubeCol.xy, z).r, Grab(suv, n + _CubeCol.zw, z).g, Grab(suv, n + _StepCol.xy, z).b));
        return R2DOut(i, 2 * (2 * T.rgb * C) * G, a, fogOn);
    }
    return fixed4(0, 0, 0, 0);
}

#endif
