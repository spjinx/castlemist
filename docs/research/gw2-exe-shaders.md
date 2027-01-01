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

> Tidied 2026-12-29. Addresses below the first section are from the July 2026 build and are stale;
> [[gw2-render-asset-pipeline]] has newer ones.

## Read again 2026-12-29 (what castlemist shows)

`src/extract/exe_shaders.cpp` finds the shaders by form alone, for Tools > Shaders in the program and
`gw2dat_cli exe-shaders`: no address, section name or version, so an update does not break it. Gw2-64.exe of 43,203,976
bytes. The counts were checked with a second reader in Python over the same file.

- **2,211 D3D11 blobs, 1,113 different**: 378 vertex, 724 pixel, 11 compute. 39 more are the OpenGL / Vulkan forms of bgfx's
  own shaders (GLSL text or SPIR-V). The 2,212th `DXBC` is a constant in code.
- "Different" = kind, uniform table, code or vertex attributes differ. The two hashes, the constant buffer size and the blob's
  version may differ for one and the same shader. 22 codes come with more than one table of names or attributes.
- **Nearly all of them are inside whole AMAT packfiles**: 191 in the program, 2,175 of the 2,211 blobs. This **corrects** the
  July reading below ("raw blobs, NOT AMAT-wrapped"): sky, water, shadow, SMAA and tone mapping shaders are in AMATs too, just
  not in the 58 of the materials. Chunks: `GRMT` v6 + `BGFX` v1 (172), v3 (14), and 5 old ones with `DX9S`. Loose are
  25: bgfx's clear, and a few small ones for 2D drawing. The 11 compute ones are in the `COMP` packfiles.
- **The blob has a zero byte between the code and the attribute count.** All have it; the OpenGL texts end there. The July layout below misses it.
- A tight check needs three things: a uniform table whose names are printable, a DXBC container whose chunks add up, and that
  zero byte. The magic alone also hits a string.
- **177 of the 1,113 are in the archive's materials too**, in 1,595 of its 2,865 AMAT files, byte for byte (uniforms, code and
  attributes). All 177 come from the program's own AMATs. The most common is a pixel shader without any uniform (513 files).
- Their own names prove a use for about a third: 747 say nothing (`ModelColor`, `ss0`, `control`: the materials' own). The table from
  name to use is `kRules` in that file: `wtrprm*` water, `skypar*` sky, `cldPar*` clouds, `fldprt*` particle fields,
  `TonemappingControl` / `ssToneMapLUT` / `FilmicParams*` tone mapping, `HistParams*` / `Exposures` / `FusionExponents` exposure,
  `Dof*` depth of field, `ssEdgesTex` / `ssAreaTex` / `ssSearchTex` edge smoothing (SMAA's names), and so on.
- **The passes say more.** Those AMATs keep the technique, pass and effect tables, so each shader has its pass names (`base`,
  `blend`, `depthshadow`, `lodfade`, ...), its partner, its blending and its texture slot names. 729 of the 747 get a use from
  these (`kPassRules`, `kSlotRules`); 18 are left: 8 loose 2D ones, 5 compute ones and 5 vertex ones. 186 of the 191 read
  with the packfile template; 7,668 different passes. Shown in the window as "from the names in the game's own materials".
- **PNG files**: three. 1120 x 976 (332,324 bytes, the start picture) and two 256 x 256 icons in the resources.

## Pictures of them (2026-12-29)

`src/render/shader_picture.cpp` runs each one as it is on a D3D11 device of its own, with made-up inputs
(`shader_standins.cpp` the shapes and textures, `shader_standin_values.cpp` the values by name). Eight sets of values are tried,
until one shows enough. Of the 1,113: **1,043 show something with structure, 70 are flat by nature** (one color, one number, or
only depth), 0 show nothing and 0 fail (RTX 4090; Windows' software device: one compute shader more writes nothing).
706 of the 724 pixel shaders are drawn with a partner of the program's own.

What had to be right before they showed something:

- **Engine texture slots** (a sampler whose texture index is below 256 and beyond the material's own): 16 wind noise, 33
  environment cube, 34 light buffer, 35 scene depth, 36 scene color, 37 shadow map or peeled depth, 38 the offset between two
  eyes (black is right), 39 near shadow map, 40 radiance, 41 to 45 the G-buffer. Read from what the shaders do with them, not
  from the engine's code.
- **Depth is linear for some**: shaders with `WorldViewProjectionInv` (decals) or `ClipSpaceToShadowMap*` take the distance;
  those with `ClipToWorld*`, `ClipToView`, `InvProjection` take the depth buffer's own value.
- The scene color's alpha (slot 36) is a mark: a pixel with 1 there is cut out. By name (`ssColor`) it is a plain picture.
- `BlurParams.w` is a brightness; `LightPointPos.w` a radius; `LightSpotDir.w` a range; `gr_u_screenDims.zw` near and far;
  `HistParams` works with -6, 0.15, 1 and the pixel count.
- With bones (`grbones`) the bones carry the place in the world, also when `World` is declared.
- **Two pairs do not fit**: `CDF6A67E` reads an input from another register than its vertex shader writes, and the partner of
  `919833A9` writes no position. The game cannot draw with them as they are.
- Two tone mapping shaders kept their source names: `VertexShaderPBRToneMapping`, `PixelShaderPBRToneMapping`.

## The July reading

**The Gw2-64 client .exe embeds ~2275 bgfx shader blobs in `.rdata`, far beyond the 58 material shaders** (2026-07-11,
`Gw2-64-disable-aslr.exe.i64`, imagebase 0x140000000). Magic scan: `56 53 48 0B` (VSH v11) = 1214, `46 53 48 0B` (FSH v11) =
1050, `43 53 48 0B` (CSH v11) = 11. They hold the engine's camera/lighting/deferred/post/compute shaders, which the material
AMATs do not have (see [[gw2-shaders-dxbc]]).

## Where they are

- `0x141932030 – ~0x141AB7BD0`: the **58 built-in MATERIAL AMAT packages** (`MATERIAL_SHADERS_BUILT_IN`), by shaderId 0-57 in
  the switch **`sub_1402F46E0`** (each case: `*a2=&blobPtr; *a3=byteSize; *a4=techniqueCount`; case 58 =
  MATERIAL_SHADER_CUSTOM asserts "must be loaded from a file"). Per-material VS/FS variants (`CameraPosition` strings at
  0x14193xxx).
- `~0x141AF6FD4 – 0x1420399xx`: the **ENGINE GRAPHICS set**, bgfx VSH/FSH blobs (read then as NOT AMAT-wrapped: wrong, see above; NO code xrefs; reached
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
