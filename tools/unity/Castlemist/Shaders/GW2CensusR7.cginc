// castlemist: AMAT census round r7 (batches 44-49, amat_census/read/batch_NN.md, ps read 2026-11-07). Included by GW2Core.cginc
// before CM_Fire / CM_Surface. Three entry points, each reached from a one-line hook in GW2Core.cginc:
//   CensusR7Mesh      the census mesh block (_UseCensusFx), _CxMode 700-799; constants in _CxA.._CxH / _SwColor, sub-variant _VdSub
//   CensusR7Decal     the volume decal block (_UseVolDecal), _VdMode 700-799
//   CensusR7VoidSurface  the void (2577357, _UseVoid) options of this round's void family (_R7Void), called by CM_Surface
// Everything is worked in GW2's gamma (CM_VdG on colour maps, CM_VdL at the end) and GW2's UV convention (v down, CM_FIRE_TEX).
// Texture slots are the existing ones (no new texture property: Castlemist/GW2 is at 63 of 64). What the specs could not
// prove is marked UNPROVEN.

#ifndef CASTLEMIST_GW2_CENSUS_R7_INCLUDED
#define CASTLEMIST_GW2_CENSUS_R7_INCLUDED

// The void family options (owner of the shared "Void 2577357" body, round r7; see CensusR7VoidSurface).
half _R7Void;          // 0 off; 1 = 2602785's reveal (b1e8, batch 47); 2 = 3375858's lit void + dissolve (3079, batch 48)
// _R7VoidNoiseR (declared before CM_Void in GW2Core.cginc) 1: the bottom layer's noise is _VoidNoise.r (2602785), 0 = .g (2577357)
float4 _R7VoidA, _R7VoidB, _R7VoidC, _R7VoidD, _R7VoidE, _R7VoidF;

// GW2's 0.2 / 7 triplanar over the planes (P.y, P.z), (P.x, P.z), (P.x, -P.y) (the holo / TriFresnel helper), with weights tw in scope
#define R7TRI(tex, P, s, o) (tw.x * CM_FIRE_TEX(tex, (P).yz * (s) + (o)) + tw.y * CM_FIRE_TEX(tex, (P).xz * (s) + (o)) \
                           + tw.z * CM_FIRE_TEX(tex, float2((P).x, -(P).y) * (s) + (o)))
#define R7TRIG(tex, P, s, o) (tw.x * CM_VdG(CM_FIRE_TEX(tex, (P).yz * (s) + (o))) + tw.y * CM_VdG(CM_FIRE_TEX(tex, (P).xz * (s) + (o))) \
                            + tw.z * CM_VdG(CM_FIRE_TEX(tex, float2((P).x, -(P).y) * (s) + (o))))
// A void layer's uv: CM_VoidUV + the flow map's push (CM_VoidFlowUV), without 2577357's nrmlstr normal offset (batches 47 / 48)
#define R7VOIDUV(flowTex, uv, V, p, sc) (CM_VoidUV(uv, V, p, sc) + (CM_VOID_TEX(flowTex, CM_VoidFlowUV(uv, V, p)).xy * 2.0 - 1.0) * (p).w)

half R7Step(half x, float lo, float hi) { float d = hi - lo; return CM_Smooth01(abs(d) > 1e-6 ? saturate((x - lo) / d) : (x > lo ? 1 : 0)); }

// The world normal with the normal map (_BumpMap at uv0) through the mesh's tangent frame
float3 R7MappedN(v2f i)
{
    float3 n = normalize(i.worldNormal);
    float3 tg = i.worldTangent.xyz;
    if (dot(tg, tg) < 1e-8) return n;
    tg = normalize(tg);
    float3 b = cross(n, tg) * i.worldTangent.w;
    half3 tn = UnpackNormal(CM_TEX(_BumpMap, i.uv01.xy));
    return normalize(tn.x * tg + tn.y * b + tn.z * n);
}

// The tangent-space view vector in GW2's convention (y flipped, as CM_Void)
float3 R7ViewTS(v2f i, float3 Vw)
{
    float3 n = normalize(i.worldNormal);
    float3 tg = i.worldTangent.xyz;
    tg = dot(tg, tg) > 1e-8 ? normalize(tg) : float3(1, 0, 0);
    float3 b = cross(n, tg) * i.worldTangent.w;
    return normalize(float3(dot(tg, Vw), -dot(b, Vw), dot(n, Vw)));
}

// GW2's weighted 4-channel dye (DYE-W / SUMdye, = CM_Dye's maths) on a gamma colour with the mask k given; rows _Dye1R.._Dye4B
half3 R7SumDye(half3 c, half4 k)
{
    half sum = k.r + k.g + k.b + k.a;
    if (sum <= 0) return c;
    half3 d = (CM_DyeRows(c, _Dye1R, _Dye1G, _Dye1B) * k.r + CM_DyeRows(c, _Dye2R, _Dye2G, _Dye2B) * k.g
             + CM_DyeRows(c, _Dye3R, _Dye3G, _Dye3B) * k.b + CM_DyeRows(c, _Dye4R, _Dye4G, _Dye4B) * k.a) / sum;
    return lerp(d, c, 1.0 - min(sum, 1.0));
}

// The reflection probe at a world direction (GW2's engine cube stand-in), linear
half3 R7Probe(float3 dir) { return DecodeHDR(UNITY_SAMPLE_TEXCUBE_LOD(unity_SpecCube0, dir, 0), unity_SpecCube0_HDR); }

// The view-space offset modlpos - pixel in GW2 units (GW2's View(modlpos).xy - View(pixel).xy; axes UNPROVEN, as _CxMode 1)
float2 R7ViewDelta(v2f i, float us) { return mul((float3x3)UNITY_MATRIX_V, CM_ObjOrigin(i) - i.worldPos).xy / us; }

half4 R7Fog(v2f i, half4 o, bool toColour)
{
    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, toColour ? unity_FogColor : fixed4(0, 0, 0, 0));
    return o;
}

// ---------------------------------------------------------------------------------------------------------------------------------
// The census mesh effects of batches 44-49 (_CxMode 700-799). Called with the census block's locals: t = _Time.y, us = _UnityScale,
// sceneD / dGap (the scene depth, the GW2-unit gap behind the pixel; dGap 1e6 without a depth texture), Pw (GW2 world, GW2 units),
// Nw / Vw (world normal / view), tw (GW2 triplanar weights of Nw).
half4 CensusR7Mesh(v2f i, float t, float us, float sceneD, float dGap, float3 Pw, float3 Nw, float3 Vw, float3 tw)
{
    float2 g0 = CM_FireG(i.uv01.xy), g1 = CM_FireG(i.uv01.zw), g2 = CM_FireG(i.uv23.xy);
    half nv = dot(Nw, Vw);
    half anv = abs(nv);
    float3 nG = float3(Nw.x, Nw.z, -Nw.y), vG = float3(Vw.x, Vw.z, -Vw.y);   // GW2 axes (z down)
    half4 o = 0;
    float m = _CxMode;
    // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner, GW2Core.cginc)
    if (m < 706.5)
    {
        if (m < 700.5)
        {
            // 700: rim glow without soft / pulse / height (One / InvSrcColor, fog to black). _VdSub 0 = 76913 (batch 44 598f): rim =
            // sat(1 - |N.V|^0.6), rgb = T + rim _SwColor (the literal ModelColor (0.298, 0.741, 1)); 1 = 3376105 (batch 49 c252): rim =
            // max(1 - |N.V|, 0), rgb = rim color (no T.rgb). a = sat(2 T.a), out (rgb a, a)
            half4 T = CM_VdG(CM_FIRE_TEX(_MainTex, g0));
            half a = saturate(2 * T.a);
            half3 rgb = _VdSub < 0.5 ? T.rgb + _SwColor.rgb * saturate(1 - pow(max(anv, 1e-4), 0.6)) : max(1 - anv, 0) * _SwColor.rgb;
            return R7Fog(i, half4(CM_VdL(rgb * a), a), false);
        }
        if (m < 701.5)
        {
            // 701: batch 44's / 45's old unlit shaders (no material constants; slot binding UNPROVEN, by order)
            half4 T = CM_VdG(CM_FIRE_TEX(_MainTex, g0));
            if (_VdSub < 0.5)
            {
                // 228435 (f128; One / InvSrcColor, fog to black): c = ramp(signed N.V) T, rgb = 2 c t1(uv1)
                half4 c = CM_VdG(CM_FIRE_TEX(_RampTex, saturate(nv).xx)) * T;
                return R7Fog(i, half4(CM_VdL(2 * c.rgb * CM_VdG(CM_FIRE_TEX(_DetailMod, g1)).rgb), c.a), false);
            }
            if (_VdSub < 1.5)
            {
                // 194278 (1381; SrcAlpha / InvSrcAlpha): a = t2.r, AlphaRef; rgb = t1(uv1 + 0.165 (2 t0.rg - 1)); fog colour
                half a = CM_FIRE_TEX(_MaskTex, g0).r;
                clip(a - _Cutoff);
                float2 p = CM_FIRE_TEX(_FrPerturb, g0).rg * 2 - 1;
                return R7Fog(i, half4(CM_VdL(CM_VdG(CM_FIRE_TEX(_MainTex, g1 + 0.165 * p)).rgb), a), true);
            }
            if (_VdSub < 2.5) return R7Fog(i, half4(CM_VdL(2 * T.rgb * CM_VdG(CM_FIRE_TEX(_DetailMod, g1)).rgb), 1), true);   // 635765 (e7dd), opaque
            if (_VdSub < 3.5) { clip(T.a - _Cutoff); return R7Fog(i, half4(CM_VdL(T.rgb), T.a), false); }               // 195092 (0a7b), SrcAlpha / One
            half4 r = T * CM_VdG(CM_FIRE_TEX(_MaskTex, g1));                                                          // 49891 (2fb9), One / One
            return R7Fog(i, half4(CM_VdL(r.rgb), r.a), false);
        }
        if (m < 702.5)
        {
            // 702: B44-LAVARAMP (SrcAlpha / One, fog to black): 681335 (_VdSub 0), 1108507 (1). Four taps of the signed noise (t1,
            // _FrPerturb) perturb the colour (t0); two travelling bright bands (mask t2, _MaskTex) and a remap step index the ramp (t3,
            // _RampTex): 0 at (u.r, u.g) clamped, 1 at (u.r, 0.1 t). x soft over 24. _CxA (perturb a, perturb b, remap lo, remap scale)
            float2 p = g1;
            float2 n1 = CM_FIRE_TEX(_FrPerturb, float2(p.x + 0.5, 0.2 * t - p.y)).rg * 2 - 1;
            float2 n3 = CM_FIRE_TEX(_FrPerturb, float2(p.x, p.y + 0.2 * t)).rg * 2 - 1;
            float2 n2 = CM_FIRE_TEX(_FrPerturb, 16 * float2(0.2 * t - p.x, p.y + 0.5)).rg * 2 - 1;
            float2 n4 = CM_FIRE_TEX(_FrPerturb, 16 * float2(p.x + 0.2 * t, p.y)).rg * 2 - 1;
            half3 C = CM_VdG(CM_FIRE_TEX(_MainTex, g0 + _CxA.x * n2 * n4 + _CxA.y * n1 * n3)).rgb;
            half M = CM_FIRE_TEX(_MaskTex, p + 0.1 * t).r;
            float pA = frac(0.5 * t + 0.5), pB = frac(0.5 * t);
            half bA = frac(CM_Smooth01(saturate((1.24 - pA - C.g) * 8.3333))) + frac(CM_Smooth01(saturate((C.g - 1 + pA) * 8.3333)));
            half bB = frac(CM_Smooth01(saturate((1.24 - pB - C.g) * 8.3333))) + frac(CM_Smooth01(saturate((C.g - 1 + pB) * 8.3333)));
            half k = lerp(4 * pB * (1 - pB) * bB, 4 * pA * (1 - pA) * bA, M);
            half3 u = CM_Smooth01(saturate((C - _CxA.z) * _CxA.w)) + k;
            half4 R = _VdSub < 0.5 ? CM_VdG(CM_TEX_CLAMP(_RampTex, float2(saturate(u.r), 1 - saturate(u.g))))
                                   : CM_VdG(CM_FIRE_TEX(_RampTex, float2(u.r, 0.1 * t)));
            clip(R.a - _Cutoff);
            half soft = CM_Smooth01(saturate(dGap / 24));
            return R7Fog(i, half4(CM_VdL(u * R.rgb * soft), R.a), false);
        }
        if (m < 703.5)
        {
            // 703: B44-TRIPLANAR on GW2 world positions (object vs world UNPROVEN): _VdSub 1 = 959403 (1b85; SrcAlpha / InvSrcAlpha), 2 =
            // 959652 (0567; opaque), 3 = 1126783 (6072; opaque), 4 = 3804165 (batch 49 0fc9, "TriRimDissolve", 6072's maths with
            // uniforms). t0 _MainTex, t1 _FrPerturb, t2 _MaskTex (the clip alpha), t3 _VdTex (6072 / 0fc9 colour)
            if (_VdSub > 1.5) clip(saturate(2 * CM_FIRE_TEX(_MaskTex, g0).a) - 0.5);
            if (_VdSub < 1.5)
            {
                float2 pt = R7TRI(_FrPerturb, Pw, 0.06, float2(0, 1.25 * t)).rg;
                half4 C = R7TRIG(_MainTex, Pw, 0.04, 0.1 * pt + float2(0, -0.5 * t));
                half x = saturate((1 - nv) / max(1 - pt.x, 1e-4));
                C *= max(1 - CM_Smooth01(x), 0);
                clip(C.a - _Cutoff);
                return R7Fog(i, half4(CM_VdL(C.rgb), C.a), true);
            }
            if (_VdSub < 2.5)
            {
                float2 pt = R7TRI(_FrPerturb, Pw, 0.08, float2(0, 0.3 * t)).rg;
                half3 C = R7TRIG(_MainTex, Pw, 0.03, 0.1 * pt + float2(0, -0.1 * t)).rgb;
                half rim = CM_Smooth01(saturate(1 - nv / max(pt.x, 1e-4)));
                return R7Fog(i, half4(CM_VdL(C + rim * half3(0.427451, 0.282353, 0.462745)), 1), true);
            }
            float sP = _VdSub < 3.5 ? 0.01 : 0.01 * _CxA.x, sH = _VdSub < 3.5 ? 0.05 : 0.01 * _CxA.w, sC = _VdSub < 3.5 ? 0.05 : 0.02 * _CxB.x;
            float vP = _VdSub < 3.5 ? -0.1 * t : t * _CxA.y;
            float2 pt = R7TRI(_FrPerturb, Pw, sP, float2(0, vP)).rg * 2 - 1;
            pt += _VdSub < 3.5 ? float2(0, -0.1 * t) : float2(0, t * _CxA.z);
            half h = R7TRI(_MainTex, Pw, sH, pt).r;
            half3 C = R7TRIG(_VdTex, Pw, sC, _VdSub < 3.5 ? float2(0.02, 0.01) * t : t * _CxB.yz).rgb;
            half s1 = CM_Smooth01(saturate((nv - 1.35) / min(h - 1.35, -1e-4)));
            half e = CM_Smooth01(saturate((nv - 1.5 * h) / (abs(0.2 - 1.5 * h) > 1e-4 ? 0.2 - 1.5 * h : 1e-4)));
            half3 rgb;
            if (_VdSub < 3.5)
            {
                half3 A = lerp(C, half3(0.023529, 0.043137, 0.054902), s1);
                half3 G = e * C * half3(0.862744, 1.239216, 4.0);
                rgb = A + G - A * G;
            }
            else
            {
                half3 A = lerp(C, _SwColor.rgb, s1);   // dcolor
                half3 R = 2 * e * C * _CxC.rgb;        // rimcolo
                rgb = A + 2 * R - 2 * R * A;
            }
            return R7Fog(i, half4(CM_VdL(rgb), 1), true);
        }
        if (m < 704.5)
        {
            // 704: B45-CONSTRIM (opaque, unlit, fog colour; literal colours): _VdSub 0 = 16060 (cbf3), 1 = 216951 (49eb). v1 view, v2 normal
            // (UNPROVEN, consistent): GW2-axis N / V. Discard sat(2 T.a) < 0.5
            half4 T = CM_VdG(CM_FIRE_TEX(_MainTex, g0));
            clip(saturate(2 * T.a) - 0.5);
            half3 rgb;
            if (_VdSub < 0.5)
            {
                float3 Ld = normalize(float3(nG.x, nG.y, 0.55));
                half d = pow(saturate(dot(vG, Ld)), 4);
                half r = 1 - saturate(nv);
                rgb = T.rgb * half3(0.250980, 0.384314, 0.454902) * 3 * T.a * d + r * r * half3(0.466667, 0.564706, 0.717647);
            }
            else rgb = T.rgb * half3(0.784314, 1.262746, 1.576470) + max(1 - sqrt(anv), 0) * half3(0.611764, 0.901960, 1.152942);
            return R7Fog(i, half4(CM_VdL(rgb), 1), true);
        }
        if (m < 705.5)   // 705: 25626 (B45-NVRAMP; opaque): rgb = t0 at (N.V, N.V); fog colour
            return R7Fog(i, half4(CM_VdL(CM_VdG(CM_FIRE_TEX(_MainTex, saturate(nv).xx)).rgb), 1), true);
        if (m < 706.5)
        {
            // 706: 185229 (B45-ENVADD; One / One, fog to black): the probe (GW2's engine cube, squared: the probe is linear already) at
            // reflect(-V, N) x the tint map t1 (_MainTex). The normal map t0 (_BumpMap) and the VS distance term k (= 1) UNPROVEN
            float3 Nm = R7MappedN(i);
            half4 T = CM_FIRE_TEX(_MainTex, g0);
            return R7Fog(i, half4(R7Probe(reflect(-Vw, Nm)) * T.rgb, T.a), false);
        }
    }
    // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner, GW2Core.cginc)
    if (m < 713.5)
    {
        if (m < 707.5)
        {
            // 707: 1998487 "TriEdge" (batch 49 3125; One / InvSrcAlpha, fog to black) -- the TriFresnel extension (round r7 owns it): a world
            // triplanar perturb (t1, _FrPerturb .rg; GW2 units, scale 0.02 sclspd.y, v + t sclspd.w) offsets a triplanar colour (t0, _MainTex,
            // 0.02 sclspd.x, + (0.1 P.x, 0.1 P.y + t sclspd.z)); the edge e = 1 - smooth(sat((|N.V|^edgthik - 1) / (P.x - 1))) x the mask
            // sat(2 t2.a) (_MaskTex) x a height fade above the model origin (fadeh; GW2 z down: height = -(z - modlpos.z), UNPROVEN sign) x
            // opacity x soft(depdist). rgb = sat(2 M k C color), a = sat(M k C.r).
            // _CxA sclspd, _CxB (edgthik, depdist, fadeh.x, fadeh.y), _CxC.y opacity, _SwColor color
            float2 P = R7TRI(_FrPerturb, Pw, 0.02 * _CxA.y, float2(0, t * _CxA.w)).rg;
            half3 C = R7TRIG(_MainTex, Pw, 0.02 * _CxA.x, float2(0.1 * P.x, 0.1 * P.y + t * _CxA.z)).rgb;
            half pe = pow(max(anv, 1e-5), _CxB.x);
            half e = 1 - CM_Smooth01(saturate((pe - 1) / min(P.x - 1, -1e-4)));
            half M = saturate(2 * CM_FIRE_TEX(_MaskTex, g0).a);
            float hgt = -(Pw.z - (-CM_ObjOrigin(i).y / us));
            half hf = R7Step(hgt, _CxB.z, _CxB.w) * _CxC.y;
            half soft = sceneD >= 0 && _CxB.y > 0 ? CM_Smooth01(saturate(dGap / _CxB.y)) : 1;
            half k = e * M * hf * soft;
            return R7Fog(i, half4(CM_VdL(saturate(2 * M * k * C * _SwColor.rgb)), saturate(M * k * C.r)), false);
        }
        if (m < 708.5)
        {
            // 708: rim glow's alpha tail (57320: soft, the 0.3 sin cos pulse, |height| over 23) on a normal-mapped facing fade (One /
            // InvSrcColor, fog to black). _VdSub 0 = 674708 (batch 47 2868, B47-REPFADE): + a noisy rise (t2 _VdTex .b at uv1 + t anim); 1 =
            // 2211967 (batch 49 f43a, "UpFadeGlow"). Height = the object y (GW2 units; GW2's v1.z - modlpos.z read as -y, UNPROVEN).
            // _SwColor (repcolr / colr, w the band), _CxA (repfade / fader, perturb, fadeupd, fadeupw), _CxB (anim, 0, 0, depdist)
            float3 Nm = R7MappedN(i);
            half vn = dot(Vw, Nm);
            half nz = -Nm.y;   // GW2 N.z (z down)
            half4 T = CM_VdG(CM_FIRE_TEX(_MainTex, g0));
            float h = CM_ObjPos(i).y;
            half up = _VdSub < 0.5 ? CM_Smooth01(1 - saturate(-nz)) : CM_Smooth01(1 - saturate(nz));
            half w = CM_Smooth01(saturate((vn - 0.25) * 1.455238)) * up * _CxA.x;
            half3 C = 0.65 * (2 * w * T.rgb * _SwColor.rgb) + 0.2;
            half soft = sceneD >= 0 ? CM_Smooth01(saturate(dGap / max(_CxB.w, 1e-4))) : 1;
            half a = saturate(2 * T.a) * soft * saturate(1 - 0.3 * sin(t) * cos(t)) * CM_Smooth01(saturate((abs(h) - 1) / 23));
            float b = min(36 - 72 * _SwColor.w, 1);
            a *= R7Step(-h, b, -72 * _SwColor.w);
            if (_VdSub < 0.5)
                a *= CM_Smooth01(saturate((CM_FIRE_TEX(_VdTex, g1 + t * _CxB.x).b * _CxA.y - h + _CxA.z) / (abs(_CxA.w) > 1e-4 ? _CxA.w : 1e-4)));
            return R7Fog(i, half4(CM_VdL(C * a), a), false);
        }
        if (m < 709.5)
        {
            // 709: 2672202 (batch 47 8418, B47-ZOOMGLOW; additive, alpha 0, fog to black): two zoom phases of t0 toward goffset, crossfaded;
            // + the glow colour x mask t1.a x the 0.3 |sin t| + 0.3 pulse (Time.z read as sin t, UNPROVEN); x the vertex alpha (UNPROVEN) x
            // soft(dfade). _CxA (gloscrl, scale, amglow, perturb), _CxB (goffset.xy, gloscl.xy), _CxC.x dfade, _SwColor glocol (w igover)
            float q = frac(t * _CxA.x + 0.5);
            float p0 = frac(t * _CxA.x) + _CxA.y, p1 = q + _CxA.y;
            float2 G = _CxB.xy * _CxB.zw;
            float2 d = G - (_CxA.w * (CM_FIRE_TEX(_FrPerturb, g0).rg * 2 - 1) + g0 * _CxB.zw);
            half3 A = CM_VdG(CM_FIRE_TEX(_MainTex, d * p0 + G)).rgb, B = CM_VdG(CM_FIRE_TEX(_MainTex, d * p1 + G)).rgb;
            half3 c = lerp(B, A, abs(2 * q - 1)) * _CxA.z;
            half4 M = CM_VdG(CM_FIRE_TEX(_MaskTex, g0));
            half3 rgb = 2 * c * M.rgb + 2 * _SwColor.rgb * _SwColor.w * M.a * (0.3 * abs(sin(t)) + 0.3);
            rgb *= i.color.a * (sceneD >= 0 && _CxC.x > 0 ? CM_Smooth01(saturate(dGap / _CxC.x)) : 1);
            return R7Fog(i, half4(CM_VdL(rgb), 0), false);
        }
        if (m < 710.5)
        {
            // 710: 1996480 (batch 47 1800, B47-RIMBAND; SrcAlpha / InvSrcAlpha UNPROVEN, fog colour): a fresnel ramp (t1, _FrRamp at |N.V|)
            // between rima (_SwColor) and the blend colour C = (ramp t2 (_RampTex) at (blndcol, GW2 v 1) x texmod, texmod), a depth band in
            // rima, + two scrolled t0.a taps x C x soft. _CxA uva, _CxB uvb, _CxC (depth, texmod, blndcol)
            half f = sceneD >= 0 && _CxC.x > 0 ? CM_Smooth01(saturate(dGap / _CxC.x)) : 1;
            half band = CM_Smooth01(saturate((1 - f) / 0.7)) * CM_Smooth01(min(3.333 * f, 1));
            half r = CM_FIRE_TEX(_FrRamp, anv.xx).r;
            half4 C = half4(CM_VdG(CM_TEX_CLAMP(_RampTex, float2(_CxC.z, 0))).rgb * _CxC.y, _CxC.y);
            half4 B = lerp(_SwColor, C, r) + band * _SwColor;
            B.a *= f;
            half s = CM_FIRE_TEX(_MainTex, g0 * _CxA.xy + frac(t * _CxA.zw)).a + CM_FIRE_TEX(_MainTex, g0 * _CxB.xy + frac(t * _CxB.zw)).a;
            half4 r4 = B + f * s * C;
            clip(r4.a - _Cutoff);
            return R7Fog(i, half4(CM_VdL(r4.rgb), r4.a), true);
        }
        if (m < 711.5)
        {
            // 711: 1996481 (batch 47 9303; = 1761213 with a ramp tint; fog to black): T = t0 at v1.xy (read as uv2, UNPROVEN); a = T.a
            // ramp(|N.V|).r (t1, _FrRamp), AlphaRef; n = t3 (_VdTex) at uv1 + P perturb, P = t4 (_FrPerturb) raw at v1.xy + t (ptrbu, ptrbv);
            // rgb = 2 T lerp(nintens, 1, n) t2(uv0) (_MaskTex) C, C = the ramp t5 (_RampTex) at (blndcol, GW2 v 1).
            // _CxA (ptrbu, ptrbv, perturb, nintens), _CxC.z blndcol
            half4 T = CM_VdG(CM_FIRE_TEX(_MainTex, g2));
            half a = T.a * CM_FIRE_TEX(_FrRamp, anv.xx).r;
            clip(a - _Cutoff);
            float2 P = CM_FIRE_TEX(_FrPerturb, g2 + t * _CxA.xy).rg;
            half k = lerp(_CxA.w, 1, CM_FIRE_TEX(_VdTex, g1 + P * _CxA.z).r);
            half3 C = CM_VdG(CM_TEX_CLAMP(_RampTex, float2(_CxC.z, 0))).rgb;
            return R7Fog(i, half4(CM_VdL(2 * T.rgb * k * CM_VdG(CM_FIRE_TEX(_MaskTex, g0)).rgb * C), a), false);
        }
        if (m < 712.5)
        {
            // 712: 1766540 (batch 49 269b, "FlowRampCut"; opaque, fog colour): GW2's two-phase flow of t0 (uv1) by t1 (_FlowTex at uv0),
            // discard t3 (_MaskTex at v1.xy, read as uv2) < 0.5 pushed by the colour; rgb = 2 C ramp t2 (_RampTex) at (t colorsp, C.r).
            // _CxA (flowspd, flow, pedge, colorsp)
            float2 F = CM_FIRE_TEX(_FlowTex, g0).rg * 2 - 1;
            float p0 = frac(t * _CxA.x), p1 = frac(t * _CxA.x + 0.5);
            half3 C = lerp(CM_VdG(CM_FIRE_TEX(_MainTex, g1 + p0 * F * _CxA.y)).rgb, CM_VdG(CM_FIRE_TEX(_MainTex, g1 + p1 * F * _CxA.y)).rgb, abs(2 * p0 - 1));
            clip(CM_FIRE_TEX(_MaskTex, g2 + (C.rg * 2 - 1) * _CxA.z).r - 0.5);
            return R7Fog(i, half4(CM_VdL(2 * C * CM_VdG(CM_FIRE_TEX(_RampTex, float2(t * _CxA.w, C.r))).rgb), 1), true);
        }
        if (m < 713.5)
        {
            // 713: 2037985 (batch 49 ae61, "FlickerNoise"; One / InvSrcAlpha, alpha 0): fl = frac(sin 2t flicker) frac(sin(t frequen)); n =
            // smooth(sat(2 (t2 (_VdTex at uv0 nscale) fl - 0.5))); C = t0 at v1.xy (uv2, UNPROVEN) + (t1 (_FrPerturb, uv1) x 2 - 1) perturb;
            // rgb = 2 n color C; GW2's fog x fogmod: plain fog to black here. _CxA (flicker, frequen, nscale, perturb), _SwColor color
            half fl = frac(sin(2 * t) * _CxA.x) * frac(sin(t * _CxA.y));
            half3 n = CM_Smooth01(saturate(2 * (CM_FIRE_TEX(_VdTex, g0 * _CxA.z).rgb * fl - 0.5)));
            half3 C = CM_VdG(CM_FIRE_TEX(_MainTex, g2 + (CM_FIRE_TEX(_FrPerturb, g1).rg * 2 - 1) * _CxA.w)).rgb;
            return R7Fog(i, half4(CM_VdL(2 * n * _SwColor.rgb * C), 0), false);
        }
    }
    // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner, GW2Core.cginc)
    if (m < 720.5)
    {
        if (m < 714.5)
        {
            // 714: "Sparkle" (One / InvSrcColor): _VdSub 0 = 591285 (bd95, no fog), 1 = 591258 (b53d, fog to black on rgb). S = 5 t2 (_VdTex)
            // + t3 (_SwB) scrolled at uv0 ssize; C = t0 (uv1 + fanim (t1 (_FrPerturb) - 0.5)) (GW2's mip bias texbias not ported); rgb = S C
            // t4 (_MaskTex) fade dcolor.rgb dcolor.a, a = dcolor.a. _CxA (spkspd, ssize, fanim, fade), _SwColor dcolor
            float2 s = g0 * _CxA.y;
            half3 S = 5 * CM_FIRE_TEX(_VdTex, s + float2(0, t * _CxA.x)).rgb + CM_FIRE_TEX(_SwB, s + float2(0, 2 * t * _CxA.x)).rgb;
            half3 C = CM_VdG(CM_FIRE_TEX(_MainTex, g1 + _CxA.z * (CM_FIRE_TEX(_FrPerturb, g0).rg - 0.5))).rgb;
            half4 r = half4(CM_VdL(S * C * CM_VdG(CM_FIRE_TEX(_MaskTex, g0)).rgb * _CxA.w * _SwColor.rgb * _SwColor.a), _SwColor.a);
            return _VdSub > 0.5 ? R7Fog(i, r, false) : r;
        }
        if (m < 715.5)
        {
            // 715: 3646776 (batch 49 2d3e, fresnel ramp RGBA; One / InvSrcAlpha, fog to black): R = the ramp t1 (_FrRamp) at |N.V|; out
            // (2 T dcolor R.rgb, T.a R.r R.a). _SwColor dcolor
            half4 T = CM_VdG(CM_FIRE_TEX(_MainTex, g0));
            half4 R = CM_VdG(CM_FIRE_TEX(_FrRamp, anv.xx));
            return R7Fog(i, half4(CM_VdL(2 * T.rgb * _SwColor.rgb * R.rgb), T.a * R.r * R.a), false);
        }
        if (m < 716.5)
        {
            // 716: 591742 (batch 46 f316, B46-PULSE3; premultiplied, fog to black): the product t0 (uv1, _MainTex) t2 (uv2, _MaskTex) t1 (uv0,
            // _VdTex) x a double-frequency pulse P; c = (rgb P, 1 + pulsesc) addcol 2 soft(depdist); out (c.rgb c.a, c.a).
            // _CxA (pulsesp, pulsesc, depdist), _SwColor addcol
            float q = frac(t * _CxA.x), q2 = frac(1.5 * t * _CxA.x);
            half P = 1 + _CxA.y * (4 * q * (1 - q) * 2 * q2 * (1 - q2) - 1);
            half fade = sceneD >= 0 && _CxA.z > 0 ? CM_Smooth01(saturate(dGap / _CxA.z)) : 1;
            half4 c = half4(CM_VdG(CM_FIRE_TEX(_MainTex, g1)).rgb * CM_VdG(CM_FIRE_TEX(_MaskTex, g2)).rgb * CM_VdG(CM_FIRE_TEX(_VdTex, g0)).rgb * P,
                            1 + _CxA.y) * _SwColor * 2 * fade;
            return R7Fog(i, half4(CM_VdL(c.rgb * c.a), c.a), false);
        }
        if (m < 717.5)
        {
            // 717: 1767754 (batch 46 89be, B46-VIEWSPRITE; no fog): t0 at (View(modlpos) - View(pixel)).xy 0.001 + (0.5, 0.524793) (the
            // literal UNPROVEN, view axes as _CxMode 1); a = smooth(sat((T.a addcolr.a - smstmin) / (smstmax - smstmin))), AlphaRef.
            // _SwColor addcolr, _CxA (smstmin, smstmax)
            half4 T = CM_VdG(CM_FIRE_TEX(_MainTex, R7ViewDelta(i, us) * 0.001 + float2(0.5, 0.524793)));
            half a = R7Step(T.a * _SwColor.a, _CxA.x, _CxA.y);
            clip(a - _Cutoff);
            return half4(CM_VdL(T.rgb * _SwColor.rgb), a);
        }
        if (m < 718.5)
        {
            // 718: 3806811 (batch 46 f403, B46-SEER; opaque): a whole-mesh show / hide by alpstp; a view-projected macro (t0) around the model
            // (cntrpos not ported) + the view normal x macnorm, its edge toward edgcolr by N.V; a screen-tiled overlay (t1, _VdTex) at uv0
            // seertil + t + prjnorm N.xy mixed by M.a - |S.r|^1.5; GW2's fog x fogamt: plain fog colour. v0 / v2 as V / N (UNPROVEN).
            // _CxA macrouv, _CxB seertil, _CxC (alpstp.x, alpstp.y, macnorm, prjnorm), _CxD (edgefal.x, edgefal.y), _SwColor edgcolr
            clip(R7Step(1, _CxC.x, _CxC.y) - 0.5);
            half e = R7Step(nv, _CxD.x, _CxD.y);
            float2 nV = mul((float3x3)UNITY_MATRIX_V, Nw).xy;
            float2 q = R7ViewDelta(i, us) * _CxA.xy * 0.001 + nV * _CxC.z + _CxA.zw;
            half4 M = CM_VdG(CM_FIRE_TEX(_MainTex, q));
            half3 c = lerp(M.rgb, _SwColor.rgb, e);
            half3 S = CM_VdG(CM_FIRE_TEX(_VdTex, g0 * _CxB.xy + t * _CxB.zw + _CxC.w * nV)).rgb;
            c = lerp(S, c, saturate(M.a - pow(abs(S.r), 1.5)));
            return R7Fog(i, half4(CM_VdL(c), 1), true);
        }
        if (m < 719.5)
        {
            // 719: 2666793 (batch 46 e985, B46-PIXSCROLL; no fog): pixel-quantised scroll layers t0 / t1 (_SwB) / t2 (_VdTex) with near-black
            // keyed through, the edge colours by t3.b (_MaskTex), an alpha step on t3.r against the vertex alpha (v1.w read as i.color.a,
            // UNPROVEN). _CxA ascroll, _CxB bscroll, _CxC (tiling, numpixl, smthstp), _CxD (alprngl, alprngh), _CxE blackbk, _CxF aedge,
            // _CxG bedge
            float np = max(_CxC.y, 1);
            float2 g = g0 * _CxC.x;
            #define R7Q(s) (floor(frac(t * (s)) * np) / np)
            half4 B = CM_VdG(CM_FIRE_TEX(_VdTex, g + R7Q(_CxB.xy)));
            half mk = CM_FIRE_TEX(_MaskTex, g + R7Q(_CxB.zw)).r;
            half kB = B.r + B.g + B.b < 0.1 ? 1 : 0.1;
            half4 C = lerp(B, _CxE, kB);
            half4 A2 = CM_VdG(CM_FIRE_TEX(_SwB, g + R7Q(_CxA.zw)));
            C = lerp(A2, C, A2.r + A2.g + A2.b < 0.1 ? 1 : 0.1);
            half4 A1 = CM_VdG(CM_FIRE_TEX(_MainTex, g + R7Q(_CxA.xy)));
            C = lerp(A1, C, A1.r + A1.g + A1.b < 0.1 ? 1 : 0.1);
            #undef R7Q
            C = lerp(C, lerp(_CxF, _CxG, kB), CM_FIRE_TEX(_MaskTex, g0).b);
            half va = i.color.a;
            half s = CM_Smooth01(saturate((mk - saturate(1 - va)) / max(_CxC.z, 1e-4)));
            half a = C.a * R7Step(s * va, _CxD.x, _CxD.y);
            clip(a - _Cutoff);
            return half4(CM_VdL(C.rgb), a);
        }
        if (m < 720.5)
        {
            // 720: B46-FLOWRAMP (fog to black; blend UNPROVEN): _VdSub 0 = 2247103 (9b8e), 1 = 2242293 (b97b: the mask x its alpha stepped
            // by stepmax against the vertex alpha; add on the alpha only). Two chained flow maps (t2 _FlowTex, t3 _FrPerturb) push an
            // intensity (t0 at uv1) into a 3-colour ramp x 2 vc; the mask t1 (_MaskTex) x soft(depfade) x vc.a x diffade.
            // _CxA (ascale, ascrolu, ascrolv, bflow), _CxB (bscale, bscrolu, bscrolv, dflow), _CxC (dscale, dscrolu, dscrolv, diffpow),
            // _CxD (mflow, depfade, diffade, add), _CxE colrmid, _CxF colrlow, _CxG colrhig, _CxH.x stepmax
            half4 vc = CM_VdG(i.color);
            float2 pA = CM_FIRE_TEX(_FlowTex, g0 * _CxA.x + t * _CxA.zy).rg * 2 - 1;                   // u by ascrolv, v by ascrolu (as GW2)
            float2 pB = CM_FIRE_TEX(_FrPerturb, (g0 + pA * _CxA.w) * _CxB.x + t * _CxB.yz).rg * 2 - 1;
            half d = pow(abs(CM_FIRE_TEX(_MainTex, g1 * _CxC.x + t * _CxC.yz + pB * _CxB.w).r), _CxC.w);
            half4 M = CM_FIRE_TEX(_MaskTex, g0 + pB * _CxD.x);
            half3 C = saturate(saturate(4 * d * (1 - d)) * _CxE.rgb + saturate(2 * max(0.5 - d, 0) * _CxF.rgb)) + 2 * saturate(d - 0.5) * _CxG.rgb;
            C = 2 * C * vc.rgb;
            half soft = sceneD >= 0 && _CxD.y > 0 ? CM_Smooth01(saturate(dGap / _CxD.y)) : 1;
            half3 W;
            if (_VdSub < 0.5) W = M.rgb * vc.a;
            else
            {
                half s0 = min(saturate(1 - vc.a), saturate(_CxH.x - 0.01));
                W = CM_Smooth01(saturate((2 * M.rgb * M.a - s0) / max(_CxH.x - s0, 1e-4))) * vc.a;
            }
            W *= soft * _CxD.z;
            half4 r = _VdSub < 0.5 ? half4(2 * C * W * _CxD.w, W.r * _CxD.w) : half4(2 * C * W, W.r * _CxD.w);
            return R7Fog(i, half4(CM_VdL(r.rgb), r.a), false);
        }
    }
    if (m > 729.5 && m < 733.5)
    {
        // 730-733: the void family's unlit opaque layers (round r7 owns the void body): three noise layers (_VoidNoise; bottom .r with
        // flow _VoidFlowB, mid .b and top .g with flow _VoidFlow) at CM_VoidUV + the flow push without 2577357's normal offset, the
        // tangent view as CM_Void. _VoidBot.. as 2577357 (botmult / midmult / topmult in .z of the scrolls). Fog colour.
        //   730 = 2055649 (batch 47 9899): 12 max(bot, mid) top x the palette texel t0 at dyedot (_CxA.xy).
        //   731 = 2286749 (990d) / 3771082 (2107, its B14 ripple is shared:ripple (owner r4)): v = overlay(bot, mid), k = 20 v top;
        //         rgb = k lerp(SUMdye(diffb; t4 _VdTex), SUMdye(diffa; t3 _MaskTex), sat(k)). _CxB diffa, _CxC diffb.
        //   732 = 2485640 (856f; its ripple shared, as 731): s = sat(20 v top); the dyed colours lerped by s (diff / diffab, diffbb / diffb).
        //   733 = B48-VOIDDYE: _VdSub 0 = 2485853 (53d7): k = sat(20 v top); 1 = 2286372 (3b84): k = 20 v top, rgb x k. Its DyeSeq
        //         palettes: CM_DyeG sequential (census phase 3). _CxB diff / diffa, _CxC diffb, _CxD diffab, _CxE diffbb
        float3 vts = R7ViewTS(i, Vw);
        float2 V = vts.xy;
        half bot = CM_VOID_TEX(_VoidNoise, R7VOIDUV(_VoidFlowB, g0, V, _VoidBot, _VoidBotScroll.xy)).r * _VoidBotScroll.z;
        half mid = CM_VOID_TEX(_VoidNoise, R7VOIDUV(_VoidFlow, g0, V, _VoidMid, _VoidMidScroll.xy)).b * _VoidMidScroll.z;
        half top = CM_VOID_TEX(_VoidNoise, R7VOIDUV(_VoidFlow, g0, V, _VoidTop, _VoidTopScroll.xy)).g * _VoidTopScroll.z;
        half3 rgb;
        if (m < 730.5) rgb = 12 * max(bot, mid) * top * CM_VdG(CM_FIRE_TEX(_MainTex, _CxA.xy)).rgb;
        else
        {
            half v = bot < 0.5 ? 2 * bot * mid : 1 - 2 * (1 - bot) * (1 - mid);
            half k = 20 * v * top;
            half4 mA = CM_FIRE_TEX(_MaskTex, g0), mB = CM_FIRE_TEX(_VdTex, g0);
            if (m < 731.5) rgb = k * lerp(R7SumDye(_CxC.rgb, mB), R7SumDye(_CxB.rgb, mA), saturate(k));
            else if (m < 732.5)
            {
                half s = saturate(k);
                rgb = lerp(R7SumDye(lerp(_CxE.rgb, _CxC.rgb, s), mB), R7SumDye(lerp(_CxB.rgb, _CxD.rgb, s), mA), s);
            }
            // census phase 3: 733's DyeSeq palettes (batch 48 53d7 / 3b84: A = DyeSeq(.., mask t3 _MaskTex), B = DyeSeq(.., mask t4 _VdTex))
            else if (_VdSub < 0.5) { half s = saturate(k); rgb = lerp(CM_DyeG(lerp(_CxE.rgb, _CxC.rgb, s), mB, true, 1), CM_DyeG(lerp(_CxB.rgb, _CxD.rgb, s), mA, true, 1), s); }
            else rgb = k * lerp(CM_DyeG(_CxC.rgb, mB, true, 1), CM_DyeG(_CxB.rgb, mA, true, 1), saturate(k));
        }
        // census phase 3: + the r4 ripple / rise band (cm_R4Emit, 0 unless _R4Rip; CM_Surface ran its clip): 2107 3771082, 856f 2485640, 3b84 2286372
        return R7Fog(i, half4(CM_VdL(max(rgb, 0)) + cm_R4Emit, 1), true);
    }
    return o;
}

// ---------------------------------------------------------------------------------------------------------------------------------
// The volume decals of batches 45 / 46 (_VdMode 700-799). scenePos = the reconstructed scene point (world), inside / uvd (GW2 box uv,
// v down) / uv (Unity) as the voldecal prelude.
half4 CensusR7Decal(v2f i, float3 scenePos, half inside, float2 uvd, float2 uv)
{
    float t = _Time.y;
    float2 g = uvd;
    float2 W = float2(scenePos.x, scenePos.z) / max(_UnityScale, 1e-6);
    float2 wg = float2(W.x, -W.y);   // GW2 (Wg.x, -Wg.y), as mode 12
    float vm = _VdMode;
    // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner, GW2Core.cginc)
    if (vm < 704.5)
    {
        if (vm < 700.5)
        {
            // 700: 53350 (mode 3) variants: _VdSub 0 = 157440 (batch 46 63c2: rgb x 1), 1 = 757251 (b0d1: no fog)
            half4 ca = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, uv)) * _VdVolcolo;
            half aa = ca.a * inside;
            clip(aa - _Cutoff);
            half4 oa = half4(CM_VdL((_VdSub < 0.5 ? 1 : 2) * ca.rgb), aa);
            return _VdSub < 0.5 ? R7Fog(i, oa, true) : oa;
        }
        if (vm < 701.5)
        {
            // 701: 525825 (batch 46 fdbd) = 48765 (mode 2's 2x multiply) with k x the mask t1 (_VdTex .r)
            half3 cm = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, uv)).rgb;
            half k = inside * _VdVolcolo.w * CM_TEX(_VdTex, uv).r;
            half4 om = 0.5 + k * half4(2 * cm * _VdVolcolo.rgb - 0.5, -0.5);
            #if !defined(UNITY_COLORSPACE_GAMMA)
                om.rgb = 0.5 * pow(max(2 * om.rgb, 0), 2.2);
            #endif
            UNITY_APPLY_FOG_COLOR(i.fogCoord, om, fixed4(0.5, 0.5, 0.5, 0.5));
            return om;
        }
        if (vm < 702.5)
        {
            // 702: 54720 (mode 7) variants (fog to black): _VdSub 0 = 2332198 (batch 46 2b91): rgb x volfade, pulse amplitude pulsint (the
            // Time.zw pulse read as sin / cos t, as mode 7); 1 = 1761480 (684b): no pulse, c = lerp(T, glwcol, t1.r glwamnt^2) (_VdTex),
            // premultiplied (rgb x a). _VdAdmult (pulsint, volfade, glwamnt), _SwColor glwcol
            half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, uv));
            half a = T.a * _VdVolcolo.w * inside;
            half3 rgb;
            if (_VdSub < 0.5)
            {
                half pulse = saturate(1 - _VdAdmult.x * ((sin(t) + 1) * 0.5) * ((cos(t) + 1) * 0.5));
                rgb = 2 * T.rgb * _VdAdmult.y * _VdVolcolo.rgb * pulse * inside;
            }
            else rgb = 2 * lerp(T.rgb, _SwColor.rgb, CM_TEX(_VdTex, uv).r * _VdAdmult.z * _VdAdmult.z) * _VdVolcolo.rgb * a;
            clip(a - 1.0 / 255);
            return R7Fog(i, half4(CM_VdL(rgb), a), false);
        }
        if (vm < 703.5)
        {
            // 703: 757103 (batch 46 fa30) = 54170 (mode 8) with the step on sat(2 T.a) volcolo.a over smostep (z the min, x the offset, y the
            // scale); rgb = 2 T volcolo (not x inside), a = x inside, AlphaRef; fog colour. _VdStepmin.x smostep.z, _VdStepcol (smostep.y,
            // 0, 0, smostep.x)
            half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, uv));
            half A = saturate(2 * T.a) * _VdVolcolo.w;
            float z = _VdStepmin.x;
            half x = CM_Smooth01(saturate((A * z + _VdStepcol.w * z - z) / max(1 - z, 1e-4))) * _VdStepcol.x;
            half a = x * inside;
            clip(a - _Cutoff);
            return R7Fog(i, half4(CM_VdL(2 * T.rgb * _VdVolcolo.rgb), a), true);
        }
        if (vm < 704.5)
        {
            // 704: 1761203 (batch 45 5ae0) = 544825 (mode 10) fogged to the fog colour (mode 10: to black)
            float2 ps = g + t * _PxScroll.xy;
            float2 p10 = CM_TEX(_VdTex, float2(ps.x, 1 - ps.y)).rg * 2 - 1;
            float2 uc = g + 2 * _PxScroll.z * p10.yx;
            half4 c10 = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(uc.x, 1 - uc.y))) * _VdVolcolo;
            half a10 = c10.a * inside;
            clip(a10 - _Cutoff);
            half pulse = CM_Smooth01(saturate((sin(t) + 1) * 0.5));
            return R7Fog(i, half4(CM_VdL(4 * pulse * c10.rgb), a10), true);
        }
    }
    // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner, GW2Core.cginc)
    if (vm < 709.5)
    {
        if (vm < 705.5)
        {
            // 705: 588206 (batch 45 37db, B45-CAPTURE; SrcAlpha / One, no fog): a capture-progress ring; control.xy is runtime-driven
            // (UNPROVEN). t1 the mask (_VdTex .rgb). _SwColor owncolr, _PxAdd capcolr, _VdAdmult.xy control
            half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, uv));
            half a = T.a * inside;
            clip(a - _Cutoff);
            half3 M = CM_TEX(_VdTex, uv).rgb;
            half z = saturate(1 - M.b);
            half kx = saturate((_VdAdmult.x * (2 - M.b) - M.r) / (z + 0.1));
            half ky = saturate((_VdAdmult.y * (1 - M.b) - M.g) / (z + 0.05));
            return half4(CM_VdL(T.rgb * lerp(_SwColor.rgb, _PxAdd.rgb, kx * (1 - ky))), a);
        }
        if (vm < 706.5)
        {
            // 706: 1998377 (batch 45 1fb9, B45-LAYERS3; SrcAlpha / InvSrcAlpha, AlphaRef, fog colour): three layers (t0 _MainTex, t1 _SwB,
            // t2 _RampTex) at g L.x + t L.yz + F L.w, F the world flow (t3 _VdTex at (Wg.x, -Wg.y) sclflow 2 + 1); screened by their alphas;
            // a x the mask t4 (_MaskTex .r) inside volcolo.a. _PxScroll layeron, _PxPar layertw, _PxAdd layerth, _VdUvscale.xy sclflow
            float2 F = CM_FIRE_TEX(_VdTex, wg * _VdUvscale.xy * 2 + 1).rg * 2 - 1;
            half4 L0 = CM_VdG(CM_FIRE_TEX(_MainTex, g * _PxScroll.x + t * _PxScroll.yz + F * _PxScroll.w));
            half4 L1 = CM_VdG(CM_FIRE_TEX(_SwB, g * _PxPar.x + t * _PxPar.yz + F * _PxPar.w));
            half4 L2 = CM_VdG(CM_FIRE_TEX(_RampTex, g * _PxAdd.x + t * _PxAdd.yz + F * _PxAdd.w));
            half y = saturate(L2.a - (L1.a + L0.a)), z = saturate(L1.a - L0.a);
            half a = (L0.a + y + z) * CM_FIRE_TEX(_MaskTex, g).r * inside * _VdVolcolo.w;
            clip(a - _Cutoff);
            return R7Fog(i, half4(CM_VdL(2 * _VdVolcolo.rgb * (L0.rgb + saturate(y * L2.rgb) + saturate(z * L1.rgb))), a), true);
        }
        if (vm < 707.5)
        {
            // 707: 957855 (batch 45 b1d4, B45-RAMPGLOW; SrcAlpha / InvSrcAlpha, AlphaRef, fog colour): t0 diffuse (world, _MainTex), t1 mask
            // (_MaskTex: r alpha, a the ramp gate, rgb the glow mask), t2 glow (world, _SwB), t3 perturb (_VdTex), two taps blended across v.
            // _PxScroll (ptscale.xy, scrollp.xy), _PxPar (gpertur, gstepl, gsteph, rampon), _PxAdd glowc, _VdUvscale (scaleuv.xy, perturb),
            // _VdStepmin (stepl, steph)
            float2 P0 = CM_FIRE_TEX(_VdTex, g * _PxScroll.xy + t * _PxScroll.zw).rg * 2 - 1;
            float2 P1 = CM_FIRE_TEX(_VdTex, float2(g.x * _PxScroll.x + t * _PxScroll.z + 0.33, g.y * _PxScroll.y - t * _PxScroll.w)).rg * 2 - 1;
            float2 P = lerp(P0, P1, (clamp(8 * (2 * g.y - 1), -1, 1) + 1) * 0.5);
            half3 G = CM_Smooth01(saturate((2 * saturate(CM_FIRE_TEX(_MaskTex, g + _PxPar.x * P).rgb - 0.5) - _PxPar.y) / max(_PxPar.z - _PxPar.y, 1e-4)));
            float2 w = wg * _VdUvscale.xy;
            half4 C = CM_VdG(CM_FIRE_TEX(_MainTex, w)) * _VdVolcolo;
            half3 Gl = 8 * CM_VdG(CM_FIRE_TEX(_SwB, w + _VdUvscale.z * P)).rgb * _PxAdd.rgb;
            half4 K = CM_FIRE_TEX(_MaskTex, g);
            half a = R7Step(saturate(2 * K.r) * inside * C.a, _VdStepmin.x, _VdStepmin.y);
            if (K.a <= _PxPar.w) a = 0;
            clip(a - _Cutoff);
            return R7Fog(i, half4(CM_VdL(G * Gl + 2 * C.rgb), a), true);
        }
        if (vm < 708.5)
        {
            // 708: 757183 (batch 46 e877; a dual-scroll 2x multiply, DstColor / SrcColor UNPROVEN): two scrolled, perturbed mod layers (t0
            // _MainTex, t1 _SwB) weighted by the perturbed mask t2 (_MaskTex .g / .r), perturb t3 (_VdTex); fog toward grey.
            // _PxScroll modxscr, _PxPar modxsp, _PxAdd (ptrbscr.xy, ptrbscl, masptrb), _SwColor modxcol, _VdUvscale modbcol
            float2 p = CM_FIRE_TEX(_VdTex, g * _PxAdd.z + frac(t * _PxAdd.xy)).rg * 2 - 1;
            half2 M = CM_FIRE_TEX(_MaskTex, g + p * _PxAdd.w).rg;
            half kx = inside * _SwColor.w * M.g, kb = inside * _VdUvscale.w * M.r;
            float2 uA = g * _PxPar.x + frac(t * _PxScroll.xy) + p * _PxPar.y;
            float2 uB = g * _PxPar.z + frac(t * _PxScroll.zw) + p * _PxPar.w;
            half3 mx = 0.5 + kx * (2 * CM_VdG(CM_FIRE_TEX(_MainTex, uB)).rgb * _SwColor.rgb - 0.5);
            half4 B = CM_VdG(CM_FIRE_TEX(_SwB, uA));
            half4 mb = 0.5 + kb * (half4(2 * B.rgb * _VdUvscale.rgb, B.a) - 0.5);
            half4 om = half4(mx * mb.rgb, mb.a);   // GW2 writes 2 c, fogged toward 0.5: here c, the 2x multiply blend doubles it
            #if !defined(UNITY_COLORSPACE_GAMMA)
                om.rgb = 0.5 * pow(max(2 * om.rgb, 0), 2.2);
            #endif
            UNITY_APPLY_FOG_COLOR(i.fogCoord, om, fixed4(0.5, 0.5, 0.5, 0.5));
            return om;
        }
        if (vm < 709.5)
        {
            // 709: 1761013 (batch 46 f929; zooming rings, additive, alpha 0, fog to black): t0 zoomed about the centre at the phases
            // frac(rate.x + 0.5) and frac(rate) (per-channel weights; rate animated by clips, UNPROVEN). _VdAdmult rate
            float2 p = g - 0.5;
            float ph0 = frac(_VdAdmult.x + 0.5);
            float3 ph = frac(_VdAdmult.xyz);
            #define R7W(f) (CM_Smooth01(min(2 * (f), 1)) * CM_Smooth01(min((1 - (f)) / 0.3, 1)))
            #define R7S(f) ((pow(max(f, 0), 1.5) + 0.1) * 10)
            half3 A = CM_VdG(CM_FIRE_TEX(_MainTex, p * R7S(ph0) + 0.5)).rgb * R7W(ph0);
            half3 B = CM_VdG(CM_FIRE_TEX(_MainTex, p * R7S(ph.x) + 0.5)).rgb * half3(R7W(ph.x), R7W(ph.y), R7W(ph.z));
            #undef R7W
            #undef R7S
            return R7Fog(i, half4(CM_VdL((A + B) * inside * _VdVolcolo.rgb * _VdVolcolo.w), 0), false);
        }
    }
    return 0;
}

// ---------------------------------------------------------------------------------------------------------------------------------
// The void family's surface options (round r7 owns the void body 2577357; other rounds' deferred void groups (batches 28, 38) wire
// here). Called by CM_Surface after the colour, with cm_Void (CM_Void's emissive colour, linear) already filled:
//   _R7Void 1 = 2602785 (batch 47 b1e8, _VoidReveal): a view-space macro flow (t6 = _VoidFlowB) and noise (t7 = _VoidNoise .r) drive two
//     depth windows; discard sat(2 t0.a) c < 0.5 (c from the world tile t10 = _MaskTex at d wstileb); the void shows where m = sat(P swirl
//     + y1), else the depth colour dpthcol + 2 V0 (1 - dpthcol) (V0 read as the void colour, UNPROVEN) toward the fog colour by scnefog.
//     The surface becomes all emission (albedo 0, UNPROVEN). _R7VoidA macrouv, _R7VoidB flow, _R7VoidC 100 dpthval distmod,
//     _R7VoidD (flowamt.x, flowamt.y, swirl, scnefog), _R7VoidE.xy wstileb, _R7VoidF dpthcol
//   _R7Void 2 = 3375858 (batch 48 3079, _VoidLit + _VoidDissolve): the void x the mask t10 (_MaskTex) is added to the albedo (lit),
//     not the emission; discard t11 (_DissolveTex .r) + dissolv < 0.5; the edge E = sat(max(1 - |d + disssiz|^disscon, 0) disscol
//     glowstr) + t2 (_EmissionMap, unperturbed) is the unlit add. _R7VoidA (dissolv, disssiz, disscon, glowstr), _R7VoidF disscol
//   _R7VoidNoiseR 1: the bottom layer's noise channel .r (2602785) in CM_Void
void CensusR7VoidSurface(v2f i, float3 viewDir, inout half3 albedo)
{
    if (_R7Void < 1.5)
    {
        float us = max(_UnityScale, 1e-6);
        float t = _Time.y;
        float2 d = R7ViewDelta(i, us) * 0.001;
        float2 base = _R7VoidA.xy * d + _R7VoidB.xy;
        float2 F = CM_VOID_TEX(_VoidFlowB, base + frac(t * _R7VoidB.zw)).rg * 2 - 1;
        half P = CM_VOID_TEX(_VoidNoise, 0.2 * (base - F) + F + frac(t * _R7VoidA.zw) + base).r;
        float z = -mul(UNITY_MATRIX_V, float4(i.worldPos, 1)).z / us;   // view depth, GW2 units
        half y1 = 1 - R7Step(z + P * _R7VoidD.y, _R7VoidC.z, _R7VoidC.w);
        half w1 = 1 - R7Step(z + P * _R7VoidD.x, _R7VoidC.x, _R7VoidC.y);
        half c = CM_Smooth01(saturate((w1 * CM_VOID_TEX(_MaskTex, d * _R7VoidE.xy).r - 0.2) * 5));
        clip(saturate(2 * UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy).a) * c - 0.5);
        half mv = saturate(P * _R7VoidD.z + y1);
        half3 V0 = cm_Void;
        half3 Dc = _R7VoidF.rgb + 2 * V0 * (1 - _R7VoidF.rgb);
        Dc = lerp(Dc, unity_FogColor.rgb, _R7VoidD.w);
        cm_Void = lerp(Dc, cm_Void, mv);
        albedo = 0;
    }
    else
    {
        half dd = CM_TEX(_DissolveTex, i.uv01.xy).r + _R7VoidA.x;
        clip(dd - 0.5);
        half3 E = saturate(max(1 - pow(abs(dd + _R7VoidA.y), _R7VoidA.z), 0) * _R7VoidF.rgb * _R7VoidA.w);
        albedo += cm_Void * CM_TEX(_MaskTex, i.uv01.xy).rgb;
        cm_Void = saturate(E + CM_TEX(_EmissionMap, i.uv01.xy).rgb);
    }
}

#endif // CASTLEMIST_GW2_CENSUS_R7_INCLUDED
