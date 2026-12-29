---
id: gw2-exe-shaders
type: research
title: "gw2-exe-shaders"
topics:
  - materials-shaders
  - terrain-world
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation: []
samples: []
name: gw2-exe-shaders
description: "GW2 .exe embeds ~2275 bgfx shader blobs (material + engine camera/lighting/deferred/post/compute) beyond the 58 material AMATs — how they're ordered and where to find them"
metadata: 
  node_type: memory
  type: project
  originSessionId: e9b3137b-218c-47e1-adaa-a641e3b3299e
---

> Tidied 2026-12-29. Addresses are from the July 2026 build and are stale; [[gw2-render-asset-pipeline]] has newer ones.

**The Gw2-64 client .exe embeds ~2275 bgfx shader blobs in `.rdata`, far beyond the 58 material shaders** (2026-07-11,
`Gw2-64-disable-aslr.exe.i64`, imagebase 0x140000000). Magic scan: `56 53 48 0B` (VSH v11) = 1214, `46 53 48 0B` (FSH v11) =
1050, `43 53 48 0B` (CSH v11) = 11. They hold the engine's camera/lighting/deferred/post/compute shaders, which the material
AMATs do not have (see [[gw2-shaders-dxbc]]).

## Where they are

- `0x141932030 – ~0x141AB7BD0`: the **58 built-in MATERIAL AMAT packages** (`MATERIAL_SHADERS_BUILT_IN`), by shaderId 0-57 in
  the switch **`sub_1402F46E0`** (each case: `*a2=&blobPtr; *a3=byteSize; *a4=techniqueCount`; case 58 =
  MATERIAL_SHADER_CUSTOM asserts "must be loaded from a file"). Per-material VS/FS variants (`CameraPosition` strings at
  0x14193xxx).
- `~0x141AF6FD4 – 0x1420399xx`: the **ENGINE GRAPHICS set**, raw bgfx VSH/FSH blobs (NOT AMAT-wrapped, NO code xrefs; reached
  via base pointer + directory at load). Uniforms `ViewProjection`, `World`, `TexTransform0A/0B`. Includes **camera-only** VS
  (e.g. 0x141BE6A04 = 1 uniform `ViewProjection` Mat4@reg0 + 644-byte DXBC) = depth/shadow/z-prepass. String pools
  (Amat/Bgfx asserts @0x141D0xxxx) are mixed in.
- `0x14203ABE0 – 0x142054xxx`: **11 COMPUTE shaders**, each a full packfile `PF\x04 … COMP GRCS` ("ComputeShaderBinary"). The
  pattern `50 46 04 00 00 00 0C 00 43 4F 4D 50` finds exactly 11.

## How the engine finds them

- Asset level: `shaderId`. 0-57 → `sub_1402F46E0`; ≥ 58 from a dat AMAT's `BGFX` chunk via **`sub_140AA6DC0(shaderId,
  0x58464742 'BGFX', 3, &count)`** (BgfxShader.cpp; `sub_140BF94A0` builds the shader object → passes via `sub_140BFBFD0`).
- GPU level: lazy **`graphicsShaderCache[shaderId]`** per context (`BgfxDraw.cpp:146`, filler `sub_140AB04A0`, slot ptr
  `sub_140255150`).
- Blob → GPU: **`sub_140B5AD60` = bgfx `ShaderD3D11::create`** (renderer_d3d11.cpp). Blob layout: magic4 (first byte
  'V'/'F'/'C'), hashIn, hashOut@v≥6, uniform count u16, per uniform {nameLen u8, name, type u8, num u8, regIndex u16, regCount
  u16, texInfo u16@v≥8, texFmt u16@v≥10}, codeSize u32, DXBC code, numAttrs u8, attrs u16*, constBufSize u16. A **content
  hash** of the DXBC (`sub_140C17920`/`sub_140C18D60`, stored a1+164) is the shader's identity; then D3D11
  `CreateVertex/Pixel/ComputeShader` at device-vtable +96/+120/+144. Errors: "Failed to create {fragment,vertex,compute}
  shader. Hash %u." `regIndex` is a BYTE offset in the cbuffer.
- Lights: `GR_SHADER_MIN/MAX_POINT_AND_SPOT_VS_CONSTANTS` (BgfxDdi.cpp, `sub_140B00F40`, value 16..64 pow2) = point/spot light
  VS constant slots.

## The extractor and the directory (2026-07-11)

`tools/shaders/extract_exe_shaders.py` parses the PE directly (no IDA): scans `.rdata`+`.data` for the 3 magics, walks each
blob by the layout above, checks that VS/PS code begins with `DXBC`. Output `exe_shaders/`: `cso/NNNN_<T>_<hash>.cso` (raw DXBC,
D3DReflect loads them; cbuffers=0 because bgfx strips RDEF), `manifest.json` (type/version/hashes/region/role/uniforms),
`stage_candidates.json`, `README.md`. **2244 validated blobs**: material 1115 / engine 1094 / compute 35 (V 1209, F 1024,
C 11). Engine blobs carry NO names (release-stripped): pick one by its **uniform signature** + DXBC hash.

| stage | count | uniforms | e.g. |
|---|---|---|---|
| DEPTH/SHADOW VS | 27 | ViewProjection only | #1140 |
| **FORWARD SH-lit PS** | 20 | shRed/shGreen/shBlue + shSun/shSunColor/shSunData + WorldToShadowD + shadow sampler gSs15 | #1428/#1437 |
| SKY/atmosphere PS | 16 | FogColorFar, skypara, sunDir, sunClr | #1611 |
| **LightBuffer deferred-sample PS** | 87 | LightBuffer, ScreenDims, StippleDensity + light sampler gSs12 | #1274 |
| POST fullscreen PS | | ModelColor, fxclr | #1135 |
| **COMPUTE auto-exposure/tonemap** | 11 | ExposureControl #2215/#2218, Exposures #2217, HistParams #2221/#2222 (luminance histogram), FusionExponents #2223 (exposure fusion) | |

The forward SH-lit PS is the AUTHENTIC replacement for a hand-written light shader.

## The game's SH light, used in castlemist's light buffer (2026-07-11)

From the disassembly of #1428, per channel: `SH_ambient = dot(float4(N,1), sh{Red,Green,Blue})` (directional, NOT flat),
`sun = saturate(dot(float4(N,1), shSun))*shSunColor.rgb`, `color = SH_ambient + shadow*sun`.

- The light prepass uses this formula with an 80-byte cbuffer (5×float4: shRed,shGreen,shBlue,shSun,shSunColor), refilled each
  frame from the SAME rig the forward materials bind, so deferred and forward share one lighting model.
- Rig made brighter: DC .w 0.16/0.18/0.24 → 0.32/0.35/0.40, Y-gradient .y 0.06/0.07/0.09 → 0.10/0.11/0.13. The old values
  assumed a flat-grey light buffer and rendered deferred models near-black.
- Checked headless: boss 146006 (deferred) meanLum 40→63, max 69→129; jade-tech 291977 (mixed) neutral avg (57,57,61); rock
  291830 (forward) fine (its purple is its own texture: 291977's neutrality proves the rig is balanced).

**Highlight rolloff instead of a hard `saturate()`** in the post shader:
`hi=max(c-knee,0); c=min(c,knee)+(1-knee)*hi/((1-knee)+hi)`, knee=0.75; anything below the knee is unchanged. Test model fileId
904350 = baseId 480330 = MFT index 480329 (`GW2_AUTOLOAD` wants the MFT index; 480330 rendered EMPTY), the "Marjory & Kasmeer"
duo: ~18% of pixels were flat white → 9%, meanLum 92→89; boss 146006 (meanLum 63, blown 0%) and jade 291977 (meanLum 58, blown
0%) UNCHANGED. GW2_LIGHT=0.55 only cut it to 14%, so it was clipping, not just rig brightness.

**Open in July:** the same model rendered as SCATTERED fragments (winged crest + thin spike + bodies below), identical in Full
AND Shader mode, so a bind-pose/SKELETON (skinning) or multi-object placement issue, NOT the shaders (MODL v65, 1
permutation, SKEL v1 55KB, single skeleton). Optional: wire the real ExposureControl/HistParams COMPUTE shaders
(#2215/#2217/#2221-2223) for the game's auto-exposure; needs compute + UAV plumbing. Pixel-exact output is blocked by runtime
scene DATA (light buffer/SH/shadow maps), NOT by missing shaders.
