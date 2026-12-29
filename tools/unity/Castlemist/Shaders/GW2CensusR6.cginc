// castlemist: AMAT census round r6 (batches 38-43; amat_census/read/batch_NN.md, ps read 2026-11-07), Castlemist/GW2's forward
// passes. Included by GW2Core.cginc inside its forward block (v2f, CMSurface and the shared samplers are declared there); the
// routing is CastlemistCensusR6.cs. Enum values 600-699 (_CxMode, _R6Lit, _R6HoloMode). No Unity light is added anywhere: every
// "light" below is the existing main light (_LightColor0, _WorldSpaceLightPos0) or a shader-only term.
//
// Shared bodies owned by r6 (other rounds wire their groups through these interfaces):
//   projector  CensusR6Surface -> CensusR6Projector. _R6Proj 1; the projector map is _ParallaxTex (its _ST, uv set _ParallaxUV);
//              _R6ProjFall = (prjfall.x, prjfall.y, shine lerp 1 / 0 (512092 keeps its own shine), 0). GW2 77238 / 69792 / 69634 /
//              512093: f = (0.5 - 0.5 Nw.z / |Nw|)^2 (GW2 z down = Unity +y up), w = smooth01(sat((f - x) / (y - x))) sat(2 P.a);
//              albedo = lerp(albedo, P.rgb, w); shine (specMask) = lerp(shine, sat(2 P.a - 1), w). Sets cm_R6ProjW for the wrap.
//   sun wrap   _R6Lit 600 (72125 / 58654 / 57685 / 60319 / 19093 WRAP, batch 29 / 32 / 42 / 43 TW + FOL, batch 39 SSS, batch 08 / 24 / 40
//              B08-translucent), 601 (+ batch 42 _WrapFalloff8). w = sat(((N.Ls + 1) / 2)((V'.Ls + 1) / 2)), V' = the pixel - the camera
//              (UNPROVEN sign: GW2's TBN .w), Ls = toward the sun (the main light); 601: w0 = |product|, wrap = sat(w0)(1 - min(w0^8, 1)).
//              rgb += A M wrap sunC sat(A M + S) (A = the albedo; M = _R6B.rgb x, when _R6A.x, the subsurface map _OffsetTex at uv
//              set _R6A.y; S = Unity's shadow attenuation); specColor x (1 - sat(w0)) when _R6A.z;
//              x (1 - projector w) when _R6A.w (1019546). _R6B.rgb: the constant M (or M's tint), linear. Census phase 3: _R6C.x
//              no shadow factor (SW-A), _R6C.y the geometric normal (SW-B), _R6D = (sssmin, sssmax, 1) `_WrapRemap` (3185819).
//   hair       _R6Lit 602 (B38-HAIR 2564225, 16128 family: 499161, 104626, 3372504, 3600789, 3627408). Surface: 2x2 Bayer dither clip
//              (0.35 / 0.55 / 0.65 / 0.45, faded to 0.5 by sat((dist - 100) / 150) GW2 units) when _R6B.x, hard sat(2a) < 0.5 cut when
//              _R6B.y; haircol (_R6A.rgb, gamma) overlay x screen tint masked by _MaskTex.r (t3) when _R6B.z. Light: two Kajiya-Kay lobes
//              on the main light (shift (s - 0.125) 0.6223 + (0.4272, 0.3127), s = sat(2a - 1)); _R6C = (lobe 1 weight 0.749, lobe 2
//              weight 0.192, exponent 1 (128; 104626 256), exponent 2 (32)); _R6D.rgb = lobe 1 tint (gamma; 104626 (0.776, 0.537,
//              0.525)), _R6D.w 1 = the (1 - N.V)^2 hl^2 (0.2314, 0.2, 0.1686) sheen. The strand runs along the mesh's bitangent and
//              GW2's shift map (t2) is not read: UNPROVEN (GW2 builds the strand from the normal map's Y-up frame).
//   ice        B43-ICE (batches 43 / 53 / 55). Unlit _CxMode 600: rgb = T _CxA.rgb + 3 sat(Nts.V')^4 T _CxB.rgb + R _CxC.rgb (gamma),
//              T = _CxD.x ? _CxD.z x _MainTex.rgb : 1, V' = normalize(tangent view xy, 0.55), R = _CxD.y > 0 ? max(1 - |V.N|^_CxD.y, 0) :
//              1 - sat(V.N). 16058 mode 0: A (0.204, 0.290, 0.337), B (0.055, 0.149, 0.212), C (0.831, 1.009, 1.3), D (1, 0, 1);
//              16061 mode 1: A (0.773, 0.902, 1), B 0, C (0.671, 0.765, 0.957), D (0, 1.5); batch 55 mode 3 (3074833): A 0.337254,
//              B 0, C 1.3 rimcolr, D (1, 0, 1); batch 53 7c5c / 4b83: A ghotint, C rimcol, D (0, 1.5); 5922: D (1, 1.5, 2), A ghotint.
//              Lit _R6Lit 610 (16059 mode 2): c = lerp(c, 2 probe (0.2 D + 0.3), s / 2) + max(1 - |V.N|^_R6D.x, 0) _R6C.rgb (gamma
//              rim colour; 16059 (0.612, 0.902, 1.153), batch 55 ccb8 / 1b04 2 rimcol); 611 (batch 55 43b0 mode 4): c = lerp(c, probe,
//              max(2s - 1, 0)) + the rim + (1 - sat(V.N))^3 max(S, 0.5)(1 - min(2s, 1)) 0.098 sunC. s = sat(2 D.a - 1).
//   holo       _UseHolo + _R6HoloMode (1709900 family). 600: B39-SCANHOLO (757308 / 947510, One / InvSrcColor): rim = max(1 - |V.n|^
//              rimcp.w, 0) rimcp.rgb; C = (D.rgb + rimfade rim)(V.N) 0.65 + 0.2; S = triplanar _HoloScan.r (x, y) / _HoloDetail.r (z)
//              at the object position (GW2 units) x 0.001 slscale + (0, t slscrll); a = sat(2 D.a) smooth01(sat((|p.z| - 1) / 23))
//              sat(1 - 0.3 sin t cos t) soft(17) S opacity; out (C a, a). _R6A = rimcp, _R6B = (rimfade, slscale, slscrll, opacity).
//              (GW2's Time.zw read as sin / cos t: UNPROVEN, as the rim glow.) Other 1709900 variants add modes 601+. Census phase 3:
//              600's options _R6C.x (N.V shade), _R6C.y (diffuse factor), _R6D (height fade); 900 = B52-REPHOLO (2602178).

#ifndef CASTLEMIST_GW2_CENSUS_R6_INCLUDED
#define CASTLEMIST_GW2_CENSUS_R6_INCLUDED

float _R6Proj, _R6Lit, _R6HoloMode;
float4 _R6ProjFall, _R6A, _R6B, _R6C, _R6D;

static half cm_R6ProjW = 0;   // the projector's weight at this pixel (CensusR6Projector)

half CM_R6Lum(half3 c) { return dot(c, half3(0.3, 0.59, 0.11)); }

// The projector layer (shared body; see the header).
void CensusR6Projector(v2f i, inout CMSurface s)
{
    float2 puv = TRANSFORM_TEX(CM_PickUV(i.uv01, i.uv23, _ParallaxUV), _ParallaxTex);
    half4 P = CM_TEX(_ParallaxTex, puv);
    float3 n = normalize(s.normal);
    float f = 0.5 + 0.5 * n.y;
    f *= f;
    half w = CM_Smooth01(CM_LinStep(f, _R6ProjFall.x, _R6ProjFall.y)) * saturate(2.0 * P.a);
    s.albedo = lerp(s.albedo, P.rgb, w);
    if (_R6ProjFall.z > 0.5) s.specMask = lerp(s.specMask, saturate(2.0 * P.a - 1.0), w);
    cm_R6ProjW = w;
}

// B38-HAIR's surface part (see the header).
void CensusR6HairSurface(v2f i, inout CMSurface s)
{
    half a2 = saturate(2.0 * s.baseAlpha);
    if (_R6B.x > 0.5)
    {
        float2 px = floor(i.pos.xy);
        float k = 2.0 * frac(px.x * 0.5) + 4.0 * frac(px.y * 0.5);   // 0..3
        half thr = k < 0.5 ? 0.35 : k < 1.5 ? 0.55 : k < 2.5 ? 0.65 : 0.45;
        float dG = length(_WorldSpaceCameraPos - i.worldPos) / max(_UnityScale, 1e-6);
        thr = lerp(thr, 0.5, saturate((dG - 100.0) / 150.0));
        clip(a2 - thr);
    }
    if (_R6B.y > 0.5) clip(a2 - 0.5);
    if (_R6B.z > 0.5)
    {
        half3 D = CM_VdG(half4(s.albedo, 1)).rgb;
        half l = CM_R6Lum(D);
        half3 hc = _R6A.rgb;
        half3 o = l < 0.5 ? 2.0 * l * hc : 1.0 - 2.0 * (1.0 - l) * (1.0 - hc);
        half3 h = 2.0 * l * (o + hc - o * hc);
        half m = CM_TEX(_MaskTex, CM_PickUV(i.uv01, i.uv23, _MaskUV)).r;
        s.albedo = CM_VdL(lerp(D, h, m));
    }
}

// The hook at the end of CM_Surface (GW2Core.cginc).
void CensusR6Surface(v2f i, inout CMSurface s)
{
    if (_R6Proj > 0.5) CensusR6Projector(i, s);
    else if (_UseColorLayers > 0.5) cm_R6ProjW = cm_LayerProjW;   // GW2ColorLayers.cginc drew the projector
    if (abs(_R6Lit - 602) < 0.5) CensusR6HairSurface(i, s);
}

// The sun wrap's weight: x = the subsurface wrap, y = the spec damp (1 - sat(w0)).
half2 CensusR6WrapW(float3 N, float3 viewDir)
{
    float3 Ls = normalize(_WorldSpaceLightPos0.xyz);
    float w0 = ((dot(N, Ls) + 1.0) * 0.5) * ((dot(-viewDir, Ls) + 1.0) * 0.5);
    half ws = saturate(abs(w0));
    half wrap = _R6Lit > 600.5 ? ws * (1.0 - min(pow(abs(w0), 8.0), 1.0)) : saturate(w0);
    return half2(wrap, 1.0 - ws);
}

// Before Unity's BRDF (GW2Core.cginc fragBaseInner): options that change the specular colour.
void CensusR6LitPre(v2f i, CMSurface s, float3 viewDir, inout half3 specColor)
{
    if (_R6Lit < 601.5 && _R6A.z > 0.5) specColor *= CensusR6WrapW(s.normal, viewDir).y;
}

half3 CM_R6Probe(float3 dir, half mip)
{
    half4 e = UNITY_SAMPLE_TEXCUBE_LOD(unity_SpecCube0, dir, mip);
    return DecodeHDR(e, unity_SpecCube0_HDR);
}

// After Unity's BRDF (GW2Core.cginc fragBaseInner): the r6 lit add-ons. diffColor = the BRDF's diffuse colour, atten = the main
// light's shadow attenuation (GW2's VSM S stands in as it).
void CensusR6LitPost(v2f i, CMSurface s, float3 viewDir, half3 diffColor, half atten, inout half4 c)
{
    float3 N = s.normal;
    half3 sunC = _LightColor0.rgb;
    float3 Ls = normalize(_WorldSpaceLightPos0.xyz);
    half sh = saturate(2.0 * s.baseAlpha - 1.0);
    if (_R6Lit < 601.5)
    {
        // the sun wrap (600 / 601)
        half3 M = _R6B.rgb;
        if (_R6A.x > 0.5) M *= CM_TEX(_OffsetTex, CM_PickUV(i.uv01, i.uv23, _R6A.y)).rgb;
        half3 AM = s.albedo * M;
        if (_R6A.w > 0.5) AM *= 1.0 - cm_R6ProjW;
        // census phase 3 (selects only): _R6C.y 1 = SW-B / SLD / 4f0a's geometric normal; _R6C.x 1 = SW-A (batch 31 11fe): no shadow
        // factor; _R6D.z 1 = `_WrapRemap` (batch 37 4f0a 3185819): W x smooth01(sat((W sat(AM + S) - sssmin) / (sssmax - sssmin))),
        // per channel as written (UNPROVEN). _R6C / _R6D are the hair / ice vectors, zero on a wrap material unless set here.
        half3 W = AM * CensusR6WrapW(_R6C.y > 0.5 ? normalize(i.worldNormal) : N, viewDir).x * sunC;
        half3 Wk = _R6C.x > 0.5 ? W : W * saturate(AM + atten);
        half3 Wr = W * CM_Smooth01(saturate((Wk - _R6D.x) / max(_R6D.y - _R6D.x, 1e-4)));
        c.rgb += _R6D.z > 0.5 ? Wr : Wk;
        return;
    }
    if (_R6Lit < 602.5)
    {
        // B38-HAIR's light (602)
        float3 tg = i.worldTangent.xyz;
        float3 ng = normalize(i.worldNormal);
        tg = dot(tg, tg) > 1e-8 ? normalize(tg) : float3(1, 0, 0);
        float3 bt = cross(ng, tg) * (i.worldTangent.w < 0 ? -1.0 : 1.0);
        float3 Tw = bt - dot(bt, N) * N;
        Tw = dot(Tw, Tw) > 1e-8 ? normalize(Tw) : bt;
        float2 a = (sh - 0.125) * 0.6223 + float2(0.4272, 0.3127);
        float3 T1 = normalize(a.x * N + Tw), T2 = normalize(a.y * N + Tw);
        float3 H = normalize(viewDir + Ls);
        float d1 = dot(T1, H), d2 = dot(T2, H);
        half e1 = pow(sqrt(saturate(1.0 - d1 * d1)), max(_R6C.z, 1.0)) * CM_Smooth01(saturate(d1 + 1.0));
        half e2 = pow(sqrt(saturate(1.0 - d2 * d2)), max(_R6C.w, 1.0)) * CM_Smooth01(saturate(d2 + 1.0));
        c.rgb += sunC * atten * (_R6C.x * sh * e1 * CM_VdL(_R6D.rgb) + _R6C.y * sh * e2);
        if (_R6D.w > 0.5)
        {
            half nv = saturate(dot(N, viewDir));
            half hl = dot(N, Ls) * 0.5 + 0.5;
            c.rgb += (1.0 - nv) * (1.0 - nv) * hl * hl * CM_VdL(half3(0.2314, 0.2, 0.1686)) * max(atten, 0.5);
        }
        return;
    }
    if (_R6Lit > 609.5 && _R6Lit < 611.5)
    {
        // B43-ICE lit (610 mode 2, 611 mode 4)
        half vn = dot(viewDir, N);
        half m = max(2.0 * sh - 1.0, 0);
        half3 E = CM_R6Probe(reflect(-viewDir, N), 6.0 * (1.0 - m));
        if (_R6Lit < 610.5)
            c.rgb = lerp(c.rgb, 2.0 * E * (0.2 * s.albedo + 0.3), sh * 0.5);
        else
        {
            half g = min(2.0 * sh, 1.0);
            half f = 1.0 - saturate(vn);
            c.rgb = lerp(c.rgb, E, m) + f * f * f * max(atten, 0.5) * (1.0 - g) * 0.098039 * sunC;
        }
        c.rgb += CM_VdL(max(1.0 - pow(abs(vn), _R6D.x), 0) * _R6C.rgb);
        return;
    }
}

// The hook in the census mesh block (GW2Core.cginc fragBaseInner, _UseCensusFx): _CxMode 600-699, unlit, gamma inside.
half4 CensusR6Mesh(v2f i, float3 viewDir, CMSurface s)
{
    float3 ng = normalize(i.worldNormal);
    float3 N = s.normal;
    if (_CxMode < 600.5)
    {
        // 600: B43-ICE unlit (see the header)
        float3 t = i.worldTangent.xyz;
        t = dot(t, t) > 1e-8 ? normalize(t) : float3(1, 0, 0);
        float3 b = cross(ng, t) * (i.worldTangent.w < 0 ? -1.0 : 1.0);
        float3 Vp = normalize(float3(dot(t, viewDir), dot(b, viewDir), 0.55));
        float3 Nts = float3(dot(N, t), dot(N, b), dot(N, ng));
        half3 T = 1;
        if (_CxD.x > 0.5) T = _CxD.z * CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, TRANSFORM_TEX(CM_PickUV(i.uv01, i.uv23, _MainTexUV), _MainTex))).rgb;
        half vn = dot(viewDir, N);
        half R = _CxD.y > 0 ? max(1.0 - pow(abs(vn), _CxD.y), 0) : 1.0 - saturate(vn);
        half g = 3.0 * pow(saturate(dot(Nts, Vp)), 4.0);
        half4 o = half4(CM_VdL(T * _CxA.rgb + g * T * _CxB.rgb + R * _CxC.rgb), 1);
        UNITY_APPLY_FOG_COLOR(i.fogCoord, o, unity_FogColor);
        return o;
    }
    if (_CxMode < 601.5)
    {
        // 601: 2659967 (62aa) / 2660226 (d7d6), batch 38 (SrcAlpha / One, AlphaRef, fog to black): r = ramp(|N.V|).r (t1, _FrRamp);
        // a = D.a r _CxB.z (repfade); x = 2 D.rgb _CxA.rgb (modxcol / repcolr, gamma); rgb = Dye(x) sat(_CxB.x lum(_CxB.y ? x : D)).
        // 2660226's dye is the weighted CM_Dye (_UseDye); 2659967's the sequential one (census phase 3)
        half4 D = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, TRANSFORM_TEX(CM_PickUV(i.uv01, i.uv23, _MainTexUV), _MainTex)));
        half r = CM_TEX_CLAMP(_FrRamp, abs(dot(ng, viewDir)).xx).r;
        half a = D.a * r * _CxB.z;
        clip(a - _Cutoff);
        half3 x = 2.0 * D.rgb * _CxA.rgb;
        half3 dx = x;
        // census phase 3: _CxB.w 2 = 2659967's sequential dye (mask _DyeMask), 1 = 2660226's weighted CM_Dye
        if (_CxB.w > 0.5) dx = _CxB.w > 1.5 ? CM_DyeG(x, CM_TEX(_DyeMask, CM_PickUV(i.uv01, i.uv23, _DyeMaskUV)), true, 1)
                                            : CM_VdG(half4(CM_Dye(CM_VdL(x), i.uv01, i.uv23), 1)).rgb;
        half4 o = half4(CM_VdL(dx * saturate(_CxB.x * CM_R6Lum(_CxB.y > 0.5 ? x : D.rgb))), a);
        UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
        return o;
    }
    return 0;
}

// The hook in _UseHolo (GW2Core.cginc fragBaseInner): _R6HoloMode 600+; premultiplied, before fog (as CM_Holo).
half4 CensusR6Holo(v2f i, float3 viewDir, CMSurface s)
{
    // 600: B39-SCANHOLO (see the header)
    float unit = 1.0 / max(_UnityScale, 1e-6), t = _Time.y;
    float3 p = CM_ToGW2(CM_ObjPos(i)) * unit;
    float3 nv = CM_ToGW2(CM_ObjNormal(i, normalize(i.worldNormal)));
    half4 D = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, TRANSFORM_TEX(CM_PickUV(i.uv01, i.uv23, _MainTexUV), _MainTex)));
    float3 vG = CM_ToGW2(viewDir);
    half vr = abs(dot(vG, nv));
    half3 rim = max(1.0 - (vr > 0 ? pow(vr, _R6A.w) : 0), 0) * _R6A.rgb;
    // census phase 3 (batch 52's B39-SCANHOLO deltas fbbd 643373 / d9f8 620274 / 4a74 1730008; selects only): _R6C.x 1 = C (N.V) without
    // the 0.65 / 0.2; _R6C.y = the diffuse factor (2 holtint.w; 0 = 1)
    half3 C0 = ((_R6C.y > 0 ? _R6C.y : 1.0) * D.rgb + _R6B.x * rim) * dot(viewDir, s.normal);
    half3 C = _R6C.x > 0.5 ? C0 : C0 * 0.65 + 0.2;
    // _R6HoloMode 900 = B52-REPHOLO (batch 52 2262 2602178): F = smooth01(sat((V.N - 0.25) 1.455238)) smooth01(1 - sat(-N.z_gw2)) repfade;
    // C = 1.4 D repcolr F + 0.4 repcolr; no scan / opacity (_R6A = repcolr, _R6B.x = repfade)
    bool rep = _R6HoloMode > 899.5;
    half F = CM_Smooth01(saturate((dot(viewDir, s.normal) - 0.25) * 1.455238)) * CM_Smooth01(1.0 - saturate(s.normal.y)) * _R6B.x;
    C = rep ? 1.4 * D.rgb * _R6A.rgb * F + 0.4 * _R6A.rgb : C;
    float3 w = max((abs(nv) - 0.2) * 7.0, 0);
    w /= max(w.x + w.y + w.z, 1e-5);
    float sc = 0.001 * _R6B.y;
    float2 o = float2(0, t * _R6B.z);
    half S = CM_VOID_TEX(_HoloScan, p.yz * sc + o).r * w.x + CM_VOID_TEX(_HoloScan, p.xz * sc + o).r * w.y
           + CM_VOID_TEX(_HoloDetail, float2(p.x, -p.y) * sc + o).r * w.z;
    half hf = CM_Smooth01(saturate((abs(p.z) - 1.0) / 23.0));
    half fl = saturate(1.0 - 0.3 * sin(t) * cos(t));
    // the height fade hz (_R6D.z 1): smooth01(sat((P.z - modlpos.z - _R6D.x) / _R6D.y)), P - modlpos = the object position (UNPROVEN:
    // GW2's v1 is world or object, modlpos read as the object origin); the C# folds each group's ffades / ffadeht / fadezst / fadist in
    half hz = _R6D.z > 0.5 ? CM_Smooth01(saturate((p.z - _R6D.x) / (abs(_R6D.y) > 1e-6 ? _R6D.y : 1e-6))) : 1.0;
    half a = saturate(2.0 * D.a) * hf * fl * CM_SoftFade(i.screenPos) * (rep ? 1.0 : S * _R6B.w) * hz;
    return half4(CM_VdL(max(C, 0) * a), a);
}

#endif
