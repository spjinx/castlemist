---
id: gw2-engine-uniform-values
type: research
title: "gw2-engine-uniform-values"
topics:
  - materials-shaders
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation: []
samples: []
name: gw2-engine-uniform-values
description: "Measured values of GW2's engine-global shader uniforms (ScreenDims, LightBuffer, SH rig) — component ORDER matters and getting it wrong renders dark and flat"
metadata: 
  node_type: memory
  type: reference
  originSessionId: 8359fe52-6089-4655-b01c-f68be06b878e
  modified: 2026-07-29T04:30:41.618Z
---

Measured from `sample1.rdc` (1344x756 frame). These are the engine-filled bgfx
uniforms every material cbuffer expects; the component order is load-bearing.

- **`ScreenDims` = (1/w, 1/h, w, h)** — reciprocals FIRST. eid 1650 cb0[3] =
  `(0.000744, 0.001323, 1344, 756)`. Deferred materials fetch their lighting with
  `uv = (screenPos.xy + TexelOffset.x) * ScreenDims.xy`, so `.xy` must be the
  reciprocals. Passing `(w, h, 1/w, 1/h)` makes every pixel sample one clamped corner
  texel of the light buffer — the model renders dark and FLAT (no directional
  shading at all). This was a real bug in castlemist.
  **z and w are (near, far)** in every pixel shader that reads them: they turn texture
  role 35 into a distance with them ([[gw2-amat-draw-state]], "Texture role 35"). The pass
  measured above reads x and y alone, as every shader without role 35 does.
- **`TexelOffset` = 0** on D3D11 (pixel centres already at the half-texel; it is the
  D3D9-era half-pixel fixup).
- **`LightBuffer` = (0.25, 4.0, 1/128, 128)** — a VECTOR, not a scalar to broadcast.
  `.x` light-buffer encode, `.y` decode, `.z` = 1/`.w`, **`.w` = specular power scale**
  (`pow(NdotH, gloss * .w)`). Broadcasting one value wrecks the specular exponent.
  castlemist stores its light buffer display-referred instead of pre-divided by 4, so
  only `.y` becomes 1.0 there; the other three keep the game's values.
- **SH lighting rig** (same model in the deferred light pass, sample1 ps 8641
  cb0[50..54], and in forward materials, AMAT 135429 ps 4 cb0[1..6]):
  ```
  colour = dot(float4(N,1), sh{Red,Green,Blue})            // directional SH ambient
         + saturate(dot(float4(N,1), shSun)) * shSunColor  // sun, x shadow
  alpha  = max(shadow,0.5) * pow(dot(N, normalize(V+L)), gloss*128) * 0.5
  ```
  Calibrate against the game's own decoded light buffer (RT 6826, x4):
  **p1 0.32 / p50 0.98 / p90 1.06 / max 1.28** — a lit surface sits near 1.0 and the
  buffer never falls below ~0.32, so shadow sides keep material detail.
- **`CharLightCurve` = (0, 0.5, 1, 0)**, engine global `chrltcr`: what the skin and hair
  shaders make of a light level of 0, 0.5 and 1. In AMAT 16082 PS 29 (cb0[16]) the base
  colour is multiplied by `curve(light) + 0.25 * h * h`, h = N.sun / 2 + 1/2. With the curve
  at zero at most a quarter of the base colour is left, and the back light, whose colour
  hardly depends on the base (`0.3 + 0.35 * tint`, times 1.5), makes the skin grey.
  The value is the client's start value (2026-12-17 build, RVA 0xA6D424, constant at
  0x1C11E60). A map's character lighting replaces it (RVA 0xC71693, 0xC71DB7), by default
  with (0.5, 0.65, 1) or (0.62, 0.76, 1); cinematics start with (0, 0.5, 0.9) (RVA 0xA5A822).
- **`Time` = (s, sin(2 pi s), sin(2 pi s / 3), sin(2 pi s / 10))**, engine global `grtime`: the
  seconds, and waves of 1, 3 and 10 seconds. **PROVEN** in the client (2026-12-17 build):
  the engine keeps a table from constant name to number (RVA 0x1C0FC20; `grtime` is 0x5C, `grscrnd`
  0x5A), and the switch that fills a draw's constants makes the vector at RVA 0xAB8A23:
  `t = fmod(s, 100000)`, `a = t * 6.2831855`, then `t, sin(a), sin(a / 3), sin(a / 10)`. `s` is the system
  time in 100 ns steps, modulo 288,000,000,000 (8 hours), divided by 10,000,000 (RVA 0xAB5C16).
  The shaders fit: over all 173,112 shaders of the archive's 2,865 AMATs (2026-12-29) every scroll
  reads `x`; `y`, `z` and `w` are only read as `c + 1`, `c + 2`, `|c|`, or scaled and multiplied
  together. No vertex shader reads them. A sylvari's glow breathes by `w`.
  In castlemist: `game_time` (`src/render/detail/game_uniforms.h`), for Shader, Game 1:1 and the
  Map Window. The Unity shaders still take sine and cosine of `_Time.y` for `z` and `w`.
- **`LightCount` = 0** offline → no local point/spot lights, lit purely by the global
  env rig. **`WorldToShadowD` = 0** + a WHITE `gSs15` collapses the shadow chain to
  1.0 (fully lit), which is the right answer with no shadow-caster pass.
- The final composite is a **plain copy** — `mul r0, r0, 0.999985`, no tonemap
  operator (eid 6379). Every colour target is 8-bit UNORM; the only float surface is
  the R32_FLOAT linear depth. Dynamic range comes from the 0.25/4.0 light-buffer
  range compression, not from an HDR pipeline.

See [[gw2-amat-shader-roles]], [[gw2-frame-pass-order]], [[gw2-map-lighting]].
