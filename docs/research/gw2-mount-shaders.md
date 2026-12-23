---
id: gw2-mount-shaders
type: research
topics:
  - particles
  - visual-effects
  - materials-shaders
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation: []
samples: []
title: GW2 mount shaders -- the Heavenly Thunder Nian warclaw (model 3106876)
date: 2026-11-07
description: Instruction-level reads of the warclaw's unported AMATs (fur 1875310, eye 2344197, particles 2109997 / 1913772 / 2069688), the saddle check (2069382), and the proposed Castlemist/GW2 blocks and per-material values.
---

# GW2 mount shaders: the Heavenly Thunder Nian warclaw

Model fileId 3106876 (mount skin 560). Musa's fur dyes: ch1 Abyssal Sun 1682, ch2 Midnight Fire 482,
ch3 Abyssal Sun 1682, ch4 Sunfire Lava 1538.

**Why the Unity copy looked wrong.** The export gave every one of these materials the "default profile"
(`AMAT ... is not in the shader table, channels read generically`). Three things that make the nian look
like itself were never ported:

- the fur's **scrolling, perturbed glow coloured by dye channel 4**;
- the eye's **mask-as-glow**;
- the particles' **dye-channel-4 colouring of their red vertex/constant colours**.

## How these were read

`gw2dat_cli amat --dat <dat> --template dumps/packfile/gw2_packfile.json --file-id <amat> --out-dir <d>`
picks the colour pass. bgfx header parsed as in `game_shader.cpp::parse_bgfx`: the uniform `reg` is a byte
offset, so cb0 register = reg / 16. DXBC disassembled with d3dcompiler_47 `D3DDisassemble`.

Texture order t0..tN: `gw2dat_cli model --file-id 3106876` → materials[].textures; the AMAT samplers map
`textureIndex i → slot i` for i < 33.

Constants come from the export's materials.json `gw2Vectors`. Its materials[] index equals the glb material
index.

Scratch: `<session scratchpad>/ms/<amat>/{ps,vs}_N.bgfxsh{,.asm,.uni}`, `ms/model.json`.

| AMAT | selected VS / PS | samplers (textureIndex→slot) | render state | export preset |
|---|---|---|---|---|
| 1875310 fur | vs 0 / ps 96 (172 instr) | 0-7, 33→13 (env cube), 34→14 (light buffer), 37→15 (shadow) | opaque, alpha-test prepass | Cutout 0.25, cull Back |
| 2344197 eye | vs 0 / ps 96 (different variant, 180 instr) | same | same | Cutout 0.25 |
| 2069382 saddle | vs 0 / ps 68 | 0-4, 33→13, 34→14 | opaque | Opaque |
| 2109997 lightning (+ the 3 streaks) | vs 3 / ps 31 | 0,1,2, 35→12 (scene depth) | transparent | SrcAlpha / InvSrcAlpha |
| 1913772 glow sprites | vs 0 / ps 12 | 0,1,2, 35→12 | transparent | Additive |
| 2069688 eye-glow sprites | vs 3 / ps 31 (different binary from 2109997's ps 31) | 0, 35→12 | transparent | Soft Additive |

Engine-provided inputs and the Unity stand-ins:

| GW2 input | where | Unity stand-in |
|---|---|---|
| `Time` (s, UNPROVEN units; the fire ports use `_Time.y` the same way) | fur glow scroll, particle perturb/flow scroll | `_Time.y` |
| `LightBuffer` t14 (deferred diffuse light, .y scale, .a = spec visibility) | fur, eye, saddle | Unity's own lighting (CM lit path) |
| env cube t13 (role 33) | reflection along R (mip from gloss and distance) and irradiance along N | reflection probe (`unity_SpecCube0`); `_EnvCube` only for unlit FX |
| shadow map t15 (role 37, VSM) | fur, eye | Unity shadows |
| scene depth t12 (role 35) | particle soft fade / depth band | `_CameraDepthTexture`. On avatars it is often missing: treat as "very far", as the viewer does (`kRoleSceneDepth`) |
| fog (VS o6 / o2) | all | Unity fog |
| `BacklightColor` / `BacklightDirection` (used here as the key light: N·L and the half vector) | fur, eye, saddle | `_LightColor0` / main light dir |
| `fxclr` | not used by any of these | -- |

## Dye rows (hsmnt*) for Musa's dyes

`dye_shader_rows(dye_matrix(fur shift))`, rows output R, G, B, each `(r, g, b, offset)` on 0..1 gamma
colour. The export bakes the dyes into the diffuse but writes identity hsmnt values to materials.json, so
these have to be supplied:

```
ch1 / ch3  Abyssal Sun  R (2.03711, 0.08256, 1.84915, -1.42969)  G (1.84915, 2.03711, 0.08256, -1.42969)  B (0.08256, 1.84915, 2.03711, -1.42969)
ch2  Midnight Fire      R (0.50375, 0.18921, 0.32265, -0.30269)  G (0.32265, 0.50375, 0.18921, -0.30269)  B (0.18921, 0.32265, 0.50375, -0.30269)
ch4  Sunfire Lava       R (1.90060, -0.69899, 0.71879, 0.09583)  G (0.71880, 1.90060, -0.69899, 0.09583)  B (-0.69899, 0.71880, 1.90060, 0.09583)
```

Key consequence: everything glowing on this mount is red data run through **channel 4**.

| red input | Sunfire Lava (ch4) output |
|---|---|
| (1, 0, 0) | (1.996, 0.815, -0.603) → saturates to bright orange-yellow |
| (0.25, 0, 0) | (0.57, 0.28, -0.08) → orange |

Undyed (identity rows) the same data stays red, which is why the viewer shows a red nian without dyes. The
earlier Unity attempt dyed the particles through ch1 (Abyssal Sun, giving gold); **the shaders use ch4.**

Row orientation (RGB↔BGR reversal): **PROVEN (checked again 2026-12-22).** Two checks, both in
[gw2-shader-dyes.md](gw2-shader-dyes.md): the test `shader_dye.rows_reproduce_apply_dye` runs the shader's
own formula on the rows and gets the colour `apply_dye()` gives (the function checked against the API's
swatches), to within 1/255, for three colours; and the headless render of the Springer with the dye Sky is
the same blue in Full (CPU `apply_dye`), Shader (the rows) and Game 1:1. A reversed order would swap red
and blue, which no blue dye survives.

## 1. Fur: AMAT 1875310, ps 96 (PRIORITY)

Textures (material texture list order = slot):

| slot | fileId (mats 5-10 / mat 11) | role token | UV | exported file (`Mat_1875310{,_N} - …`) |
|---|---|---|---|---|
| t0 | 2685493 / 2685509 | diffuse | UV0 | `BaseColor.png` (dyes already baked) |
| t1 | 2597413 / 2597409 | normal | UV0 | `Normal.png` |
| t2 | 2685495 / 2685511 | specular | UV0 | `specular.png` |
| t3 | 1875321 | glow | **UV2** | `EmissionMap.png` (the vertical ramp) |
| t4 | 3106868 / 3106872 | mask | UV0 | `mask.png`: **R = glow gate, G = glow-perturb gate** |
| t5 | 1758736 (mat 5: flat placeholder (128,128,254)) / 1875323 | perturb | **UV1** | `perturb.png` / `Distortion.png` |
| t6 | 13368 | backlight | UV0 | 4x4 white placeholder (not written) |
| t7 | 3106870 / 3106874 | dyemask | UV0 | `dyemask.png` (R,G,B,A = ch1-4) |

The VS has `o0.xy = TexTransform0(TEXCOORD0)`, `o0.zw = TexTransform1(TEXCOORD1)` and
`o1.xy = TexTransform2(TEXCOORD2)`. The MODL has no texTransforms, so all three are identity: raw UV0, UV1
and UV2.

Uniforms (cb0 register):

| uniform | register | uniform | register |
|---|---|---|---|
| LightBuffer | 0 | hsmnta..c | 12-14 (ch1 R, G, B) |
| StencilId | 1 | hsmntd..f | 15-17 (ch2) |
| ScreenDims | 2 | hsmntg..i | 18-20 (ch3) |
| Time | 3 | hsmntl..n | 21-23 (ch4) |
| WorldToShadowD | 4 | gloover | 24 |
| shSunColor | 5 | gloptrb | 25 |
| shSunData | 6 | gscrolu | 26 |
| BacklightColor | 7 | glowsca | 27 |
| BacklightDirection | 8 | gscrolv | 28 |
| TexelOffset | 9 | glowpow | 29 |
| | | glofade | 30 |
| | | envcp | 31 |
| | | blint | 32 |

Translation (GW2 UV convention, v down):

```hlsl
float4 D = t0(uv0);                                    // dyed diffuse; D.a = coverage AND gloss
clip(saturate(2*D.a) - 0.5);                           // alpha test at a = 0.25 (the export's 0.25 cutoff)

// --- the glow (added unlit at the end) ---
float2 p   = t5(uv1).xy * 2 - 1;                       // signed perturb, UV1
float4 M   = t4(uv0);                                  // mask
float gate = saturate(M.r + gloover);                  // R = where it glows
p *= saturate(M.g);                                    // G = where the glow wobbles
float2 g   = uv2 * glowsca + Time * float2(gscrolu, gscrolv) + p * gloptrb;
float3 G   = t3(g).rgb;                                // the scrolling glow ramp, UV2
float  k   = pow(abs(G.r), glowpow);
float3 tint = float3(dot(float2(k,1), hsmntl.xw), dot(float2(k,1), hsmntm.xw), dot(float2(k,1), hsmntn.xw));
                                                       // = dye CHANNEL 4 applied to (k, 0, 0): red -> the dye's colour
float3 glow = saturate(gate * (4 * glofade) * G * tint);

// --- the diffuse dye (sequential; already baked into the exported BaseColor) ---
float4 K = t7(uv0);
float3 c0 = D.rgb;
float3 c1 = lerp(c0, rows1(c0), K.r);
float3 c2 = lerp(c1, rows2(c0), K.g);                  // ch2 reads the UNDYED colour
float3 c3 = lerp(c2, rows3(c2), K.b);                  // ch3 and ch4 read the colour after ch2
float3 C  = lerp(c3, rows4(c2), K.a);
float gloss = saturate(2*D.a - 1);

// --- lighting (engine) ---
float4 L = LightBuffer_tex(screen) * LightBuffer.y;    // deferred diffuse light
float3 lit = C * L.rgb;
float3 N = TBN(t1.xy*2-1);  float3 V = view;  float3 R = reflect(-V, N);
float  nearf = smooth(saturate((2000 - dist) / 2000));             // 1 within 2000 units, 0 at 4000
float3 env = (cube(R, mip = max(1 - nearf*gloss, 0)*4).rgb / a)^2 * envcp.rgb;
lit = lerp(lit, env, gloss * envcp.w);                 // envcp.w = 0.5 here
float shadow = VSM(t15, ...);
float4 S = t2(uv0);                                    // specular: rgb colour, a = exponent/128
float3 Ssun = S.rgb * shSunColor.rgb;
lit += (Ssun*shadow + Ssun) * shSunColor.rgb * L.a;
float  amb_k = 0.65 + 0.35*gloss;
float3 I = cube(N, mip = 6 - 3*nearf).rgb * 0.8;       // irradiance
float3 amb = lerp(C * I * amb_k, I * amb_k, 0.25) * blint;   // blint = 1.3
float  bl  = t6(uv0).g;                                 // 1 here
float3 col = BacklightColor * saturate(dot(N, BacklightDirection)) * amb * bl
           + glow + lit
           + 0.5 * pow(max(dot(N, normalize(V + BacklightDirection)), 1e-4), max(S.a*128, 1))
               * BacklightColor * (S.rgb * blint * bl);
out.rgb = col * (1 - fog.w) + fog.rgb;
```

**The essence:** the lava is not in the diffuse. It is the glow ramp (`EmissionMap.png`, UV2), scrolled by
`Time × (gscrolu, gscrolv)` and wobbled by the perturb (UV1, gated by mask G), then gated by **mask R**. It is
coloured by **dye channel 4** applied to `pow(ramp.r, glowpow)`, and boosted ×4·glofade. With Sunfire Lava
that gives bright orange to yellow lines that sweep along the cracks. The body itself is the dyed diffuse:
near-black under Abyssal Sun, lit and reflected (envcp.w 0.5 × gloss from the diffuse alpha).

**Unity block.** Reuse the existing emission block, extended with three switches and floats. There are no new
textures, so the 64-texture limit is not touched. Proposed `_GlowMode 1` ("GW2 1875310 dyed glow scroll"):

```
euv  = CM_FireG(uv2) * _GlowScale + _Time.y * _GlowScroll.xy + CM_Perturb(uv01,uv23) * saturate(m.g) * _EmissionPtrb   // GW2 space
G    = CM_FIRE_TEX(_EmissionMap, euv).rgb
gate = saturate(m.r + _GloOver)            // m = _EmissionMask at _EmissionMaskUV (mask.png, UV0)
tint = (_Dye4R.x, _Dye4G.x, _Dye4B.x) * pow(abs(G.r), _GlowPow) + (_Dye4R.w, _Dye4G.w, _Dye4B.w)
emission += saturate(gate * 4 * _GloFade * G * tint) * _EmissionStrength   // _EmissionStrength 1 = GW2
```

- `_Dye4R/G/B` already exist (the `_UseDye` block). The glow reads them even with `_UseDye 0`, because the
  diffuse dye is already baked.
- Do the scroll and perturb in GW2 space (`CM_FireG` / `CM_FIRE_TEX`, as the fire ports do), so the v sign
  is right. UNPROVEN until seen moving.
- Lighting: the existing lit path, with the reflection tint = envcp.rgb and the reflection amount =
  `saturate(2a-1) × envcp.w`. Use the legacy-spec layer convention: specular RGB = colour, A = exponent/128,
  ×0.5 and ×blint.

Per-material values (glb material → mesh):

| material (mesh) | _GloOver | _EmissionPtrb (gloptrb) | _GlowScroll (gscrolu, gscrolv) | _GlowScale | _GlowPow | _GloFade | envcp | blint |
|---|---|---|---|---|---|---|---|---|
| Mat_1875310 (nian_7, tail) | 0 | 0 (flat perturb) | (0.1, 0.05) | 1 | 0.8 | 1 | (1,1,1,0.5) | 1.3 |
| Mat_1875310_2 (nian_6), _3 (nian_5) | 0 | 1 | (0.1, 0.75) | 1 | 1 | 1 | (1,1,1,0.5) | 1.3 |
| Mat_1875310_4 (nian_3), _5 (nian_2) | 0 | 1 | (0.2, 0.75) | 1 | 1 | 1 | (1,1,1,0.5) | 1.3 |
| Mat_1875310_6 (nian_1 + cheek_8; diffuse 2685509, mask 3106872, dyemask 3106874) | 0 | 1 | (0.2, 0.75) | 1 | 1 | 1 | (1,1,1,0.5) | 1.3 |

All of them:

- `_EmissionMap` = `<mat> - EmissionMap.png`, `_EmissionMapUV 2`.
- `_EmissionMask` = `<mat> - mask.png` (linear), `_EmissionMaskUV 0`.
- `_PerturbTex` = `<mat> - perturb.png`, `_PerturbUV 1`, `_PerturbSigned 1`, `_UV1FromUV4 1`. Unity's
  uv4 = GW2 UV1 in this export: TEXCOORD_4 = UV1, TEXCOORD_3 = UV0.
- `_EmissionColor` white.
- `_Dye4R/G/B` = the ch4 rows above.
- Remove every hand-tuned glow (`GlowColor.png`, `_UVAnim2`, the gold `_EmissionColor`): they stand in for
  this block.

Diffuse: keep the exported dyed `BaseColor`. The bake (`shader_dye.cpp::bake`) lerps every channel from the
undyed colour, while the PS chains ch3/ch4 on the post-ch2 colour. Here that differs only where the ch3 and
ch4 masks overlap ch1/ch2 (UNPROVEN size). The exact chain would need the undyed diffuse plus a sequential
`_UseDye` mode; the existing CM_Dye averages k/sum, the eye/saddle form below.

## 2. Eye: AMAT 2344197, ps 96 (variant)

Same family with a different layout:

- The hsmnt registers are grouped per output row: cb0[11..14] = R rows of ch1-4 (a, d, g, l), [15..18] = G
  (b, e, h, m), [19..22] = B (c, f, i, n).
- gloover 23, gloptrb 24, glofade 25, envcp 26, blint 27.
- No glow scroll, glowsca or glowpow.

Textures:

| slot | fileId | role | file |
|---|---|---|---|
| t0 | 2685493 | diffuse | `Mat_2344197 - BaseColor.png` (undyed red; its dyemask is the 665437 zero placeholder) |
| t3 | **3106868 = the mask file**, as the glow (UV0) | glow | `Mat_2344197 - mask.png` |
| t4 | 3106868 | mask | |
| t5 | 1758736 | perturb, UV1 | flat placeholder |
| t7 | 665437 | dyemask | all 0 → undyed |

```hlsl
float4 K = t7(uv0); float s = dot(K,1); float4 w = K / s;          // AVERAGED dye (the springer/saddle form)
float3 d = float3(dot(rowsR·(c,1), w), dot(rowsG·(c,1), w), dot(rowsB·(c,1), w));
C = lerp(d, c, 1 - min(s,1));                                     // s = 0 here -> C = D.rgb
... lighting as the fur ...
float2 p = (t5(uv1).xy*2-1) * saturate(t4(uv0).g + gloover);
float3 Gl = t3(uv0 + p*gloptrb).rgb;                              // the mask texture's colour
Gl = lerp(dyeAvg(Gl), Gl, 1 - min(s,1)) * glofade * 2;            // s = 0 -> Gl
col += Gl * saturate(t4(uv0).r + gloover);
```

**The essence:** the eye glows with the mask texture's own RGB (white in the eye region) ×2, gated by mask R.
That is the white-hot eye in the Shader view. Values: gloover 0, gloptrb 0.165, glofade 1,
envcp (1,1,1,0.15), blint 1.3.

Unity: the existing emission block is enough:

- `_EmissionMap` = `Mat_2344197 - mask.png` at UV0 (`_EmissionMapUV 0`).
- `_EmissionMask` = the same file, channel R.
- `_EmissionColor` white, `_EmissionStrength 2`.
- `_EmissionPtrb 0` (flat perturb).
- Base colour stays the undyed `BaseColor`.
- Undo the earlier hand set-up (dark `_Color`, orange emission).

## 3. Saddle: AMAT 2069382, ps 68 (check only)

12 hsmnt rows (grouped per output row, as the eye), envcp, blint. Samples:

| slot | role |
|---|---|
| t0 | diffuse (alpha test) |
| t4 | dyemask, averaged dye |
| t1 | normal |
| t2 | specular |
| t3 | backlight .g |
| t13 | env cube |
| t14 | light buffer |

This is the springer/cape ps 68 form that `_UseDye` already ports (CM_Dye averaged), plus the legacy-spec
lighting. `shader_profiles.cpp` lists 2069382 under **legacy-spec** ("same layer set, not disassembled");
this read confirms that profile covers it. The export bakes its dyes into the diffuse. Nothing missing
except that its rows are identity in materials.json, which doesn't matter while the bake is used.

## 4. Lightning sprites and the 3 streaks: AMAT 2109997, ps 31

Textures:

| slot | fileId | role | file |
|---|---|---|---|
| t0 | 2236941 (mat 0) / 2236943 (mat 3) | diffuse, lightning | `Mat_2109997{,_2} - BaseColor.png` |
| t1 | 959860 | perturb | `perturb.png` |
| t2 | 643053 | dyemask | 4x4 placeholder **(0,0,0,255)**: only ch4 weighs |

Uniforms:

| uniform | register | uniform | register |
|---|---|---|---|
| ScreenDims | 0 | pspedv | 6 |
| Time | 1 | perturb | 7 |
| TexelOffset | 2 | hsmnta..n | 8-19 (per channel, as the fur) |
| diffade | 4 | step | 20 |
| pspedu | 5 | depfade | 21 |

VS 3: `o0.xy = TexTransform0(TEXCOORD0)`, `o1 = COLOR` (the particle colour).

```hlsl
float2 p  = t1(uv0 + Time*float2(pspedu, pspedv)).xy*2 - 1;
float4 T  = t0(uv0 + p*perturb.x);
float3 c  = 2 * T.rgb * vc.rgb;                         // vc = the particle colour (red: the dye weight)
float4 K  = (0,0,0,1);                                  // dyemask placeholder
c = lerp(c, rows1(c), K.r); ... ; c = rowsseq ... ;     // sequential as the fur -> with K = (0,0,0,1): c = rows4(2 T.rgb vc.rgb)
float lum = dot(T.rgb, float3(0.3,0.59,0.11));
c *= saturate(4*lum);
float s = step.x;
float xl = smooth(saturate((s*lum  + s*vc.a - s)/(1-s)));
float xa = smooth(saturate((s*T.a  + s*vc.a - s)/(1-s)));
float A  = lerp(xl, xa, T.a);                           // = family 3's step
out.rgb = A * c * diffade;
out.a   = T.a * A*A * diffade;
out *= smooth(saturate((sceneDepth - depth) / depfade)) * (1 - fog.w);
```

Values:

| material | diffade | pspedu/v | perturb | step | depfade |
|---|---|---|---|---|---|
| Mat_2109997 (mat 0) | 0.5 | 0.1 / 0.1 | 0.2 | 0.8611 | 50 |
| Mat_2109997_2 (mat 3) | 1.0 | 0.2 / 0.2 | 0.05 | 0.7222 | 12.44 |

Blend: renderState 103161856 is One / InvSrcAlpha (premultiplied; PROVEN 2026-12-22, see
[gw2-mount-shader-families.md](gw2-mount-shader-families.md), "Render state words"). The export's Transparent
preset is the premultiplied one, so it fits; SrcAlpha / InvSrcAlpha, as this line said before, was wrong.

**The essence:** GW2 particle family 3 (step), plus a scrolled perturb, plus **dye channel 4** on
`2·T·vc`, gated by `saturate(4·lum)`. With red vertex colour that is `2·T.r·vc.r × (1.90, 0.72, -0.70) +
0.096`: yellow-orange lightning.

Unity:

- Family 3 with the existing perturb option (`_PerturbTex`, `_PtcPert` / `_BasePtrb`, scroll).
- Plus a new particle option `_PtcDye4 1` with `_Dye4R/G/B` (three vectors, no texture): `rgb =
  rows4(2·T·vc.rgb) · saturate(4·lum(T))`.
- Keep the particles' colour gradients as the **raw GW2 red** (`colorBegin/End` from the sidecar). Do **not**
  pre-dye them on the CPU: the dye is affine and saturating, so baking it into the gradient is wrong.
  Revert the earlier ch1 recolour (pdye2.cs).
- The 3 streaks use the same material (gltfMaterial 0 = Mat_2109997). Their anchor colours are ARGB red
  (0xBBFF0000…), so the trails need the same ch4 dye. A TrailRenderer on Legacy Additive can't do it; use
  the GW2 Particle shader on the trail material with `_PtcDye4`, or pre-multiply `rows4((2·T.r·r, 0, 0))`
  by T.r if a fixed tint is acceptable. UNPROVEN either way.

## 5. Glow sprites: AMAT 1913772, ps 12 (family 5 "flow" + dye + a depth band)

Textures:

| slot | fileId | role | file |
|---|---|---|---|
| t0 | 543107 | flow, UV1 token | `Mat_1913772 - flow.png` |
| t1 | 57817 | diffuse | `Mat_1913772 - BaseColor.png` |
| t2 | 643053 | dyemask placeholder (0,0,0,1) | |

Uniforms: ScreenDims 0, Time 1, AlphaRef 2, TexelOffset 3, endcl 5, startcl 6, flow 7, deptest 8,
depthe 9, stepcol 10, hsmnta..n 11-22.

VS 0: `o0.xy = TexTransform1(TEXCOORD1)` (per-particle random), `o0.zw = TexTransform0(TEXCOORD0)`.

```hlsl
float x  = saturate((sceneDepth - depth) / deptest.x);  float s = smooth(x);
float band = smooth(saturate(2*s*(1-s) / depthe.x));    // NOT a soft fade: a band that peaks where the sprite
                                                        // is ~half of deptest in front of geometry and is 0 far in front
float kf = pow(abs(vc.r), flow.z) * flow.y;             // vc.r = flow amount, vc.g / vc.b = step range, vc.a = opacity
float2 f = t0((uv0 + rand.x + float2(Time*flow.w, 0)) * flow.x).xy*2 - 1;   // flow.png
float4 T = t1(uv0 + f*kf);
float a  = smooth(saturate((T.a - vc.g)/(vc.b - vc.g))) * vc.a;
clip(a*band - AlphaRef);
float w  = smooth(saturate((a*band - stepcol.x)/(stepcol.y - stepcol.x)));
float3 c = 2 * T.rgb * lerp(endcl, startcl, w);         // endcl = startcl = (1,0,0): red data
c = rows4(c);                                           // dyemask placeholder -> ch4 only
c *= saturate(4*dot(T.rgb, float3(0.3,0.59,0.11)));
out = float4(c * (1-fog.w), a*band);                    // Additive
```

Values: endcl = startcl = (1,0,0,1); flow (1, 1, 1, 0.02); deptest 20; depthe 1; stepcol (0,1).

**The essence:** family 5's flow, coloured by **ch4 on the red start/end colours**, alpha-shaped by
`depthe`/`deptest` into a contact band.

Unity:

- Family 5 (already chosen, `_Flow/_FlowStart/_FlowEnd/_FlowStep` set) + `_PtcDye4`.
- Restore `_FlowStart/_FlowEnd` to the raw red (1,0,0). The earlier "gold" edit replaced them.
- The band: UNPROVEN reading. On an avatar without scene depth the "very far" stand-in gives s = 1 →
  band 0 → the sprites vanish. Use band = 1 (plain soft) until it's seen against the game.

## 6. Eye-glow sprites: AMAT 2069688, ps 31 (procedural disc)

Textures: t0 = 643053 (dyemask placeholder (0,0,0,1)). **No colour texture: the sprite is computed.**
Uniforms: ScreenDims 0, TexelOffset 1, gradpwr 3, hsmnta..n 4-15, depfade 16.

```hlsl
float2 q = abs(uv0*2 - 1);
float  g = pow(max(1 - dot(q,q), 0), gradpwr);           // gradpwr 1: a soft round disc
float3 c = rows4(g * vc.rgb);                            // ch4 (no x2 here)
c *= min(4*g, 1);
float  a = smooth(saturate((sceneDepth - depth)/depfade)) * g * vc.a;   // depfade 1
out = float4(c * a * (1 - fog.w), a);                    // Soft Additive
```

**The essence:** a procedural round glow dyed through ch4. Unity drew it as a solid square because it has
no texture. Unity: a new tiny particle family "radial glow" (`_PtcShader` next free value):
`g = pow(max(1-|2uv-1|², 0), _PtcGradPow)`, plus `_PtcDye4`. No texture needed; the earlier stand-in of
Mat_1913772's disc can be dropped.

## 7. Mat_709206 (20 "Glo" systems)

Already ported: **GW2 Distort**, a refraction/heat-haze shader with no colour (distort 0.05, depdist 17).
They were switched off in GW2Mount as "untextured red squares". They are the heat shimmer and should draw
through GW2 Distort (MaterialContext.ParticleDistortion), not be hidden. Outside this read's scope to verify
in Unity.

## UNPROVEN / to check against the viewer's dyed Shader view

- The hsmnt row orientation for Musa's dyes (ch4 on red → orange expected).
- `Time` units and the v-sign of gscrolv / pspedv in Unity's flipped UVs.
- 1913772's depth band reading, and what stands in for it without scene depth.
- The exact blend factors of the particle presets versus their renderStates.
- The bake-vs-chain difference of the fur's ch3/ch4 diffuse dye.
