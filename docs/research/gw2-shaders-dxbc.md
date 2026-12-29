---
id: gw2-shaders-dxbc
type: research
title: "gw2-shaders-dxbc"
topics:
  - materials-shaders
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation: []
samples: []
name: gw2-shaders-dxbc
description: GW2 bgfx DXBC shaders ARE in gw2.dat (AMAT files) and load in D3D11 — how to find/extract them
metadata: 
  node_type: memory
  type: project
  originSessionId: a0542a2f-d255-494d-a715-cbd001d71151
---

How the game's own shaders were found, loaded and made to draw offline (2026-07). Tools: `tools/shaders/`
(`parse_bgfx_shaders.py`, `SHADER_PIPELINE.md`), the test viewer `tools/viewer/gw2gsviewer.cpp`, and castlemist's
Shader mode ([[castlemist-app]]). Later notes go further: [[gw2-uniform-hash]] (names, samplers, constants),
[[gw2-amat-draw-state]] and [[gw2-amat-effect-selection]] (which effect and state).

## Where the shaders are

**GW2 DXBC shaders are stored in gw2.dat** (not only the .exe), inside **AMAT packfiles** (container `AMAT`,
chunks `GRMT` v6 + `BGFX` v1). Confirmed 2026-07-08.

**Tracing rule:** a model material's `filename` decodes to a texture fileId → its **baseId B**; the AMAT is at
**baseId B−1**. Example: model 143917 mat0 filename = fileId 14165 → texture baseId 19897 → **baseId 19896 = AMAT**
(414 KB) with 141 DXBC shaders (98 VSH + 43 FSH). A material's assets have consecutive baseIds: the AMAT, then its
textures.

**BGFX chunk:** `AmatMaterialV*.shaders[]` → `AmatShaderV*` → `dx11Shader` / `pbrShader` = `AmatShaderBinaryV*`
{ `data` = bgfx VSH/FSH blob (contains the DXBC), `constants`[], `samplers`[] = AmatSamplerConstant
(textureIndex → textureSlot, the texture ROLE map), `bindings`[] }.

**bgfx shader blob** (v11, also in the 58 built-in AMATGRMT blobs of the .exe): magic 'VSH'/'FSH'/'CSH' + ver u8;
hashIn u32; hashOut u32 (v ≥ 6); count u16; per uniform {nameLen u8, name, type u8 (bit4 = frag, bit5 = sampler,
low = UniformType 0 Sampler / 2 Vec4 / 3 Mat3 / 4 Mat4), num u8, regIdx u16, regCnt u16, texInfo u16 (v ≥ 8),
texFmt u16 (v ≥ 10)}; codeSize u32; code = DXBC; attrCnt u8; attrs u16*; constBufSize u16. bgfx STRIPS the DXBC's
RDEF chunk (so D3DReflect shows cbuffers = 0 and boundResources = 0) but keeps ISGN + its own uniform table.

**Two material systems:** the built-in McMaterial (shaderId < 58, assert `shader < MATERIAL_SHADERS_BUILT_IN` at
McMaterial.cpp:1529; the 58 blobs are in .rdata @0x141932030+, table sub_1402F46E0) and Amat/bgfx (AMAT files in the
dat). A model's materialId (14/29/57/85/106 for 143917) is NOT the shaderId (85 and 106 exceed 58) but an id the
engine maps. filename decode = game sub_140DAB4A0 (see [[gw2mcp-server]]).

## Loading them

**They load and run.** `CreateVertexShader` / `CreatePixelShader` accept the extracted DXBC. The VS input is
POSITION, NORMAL, TANGENT, BITANGENT, TEXCOORD0, TEXCOORD1, **exactly our vertex**. VS uniforms: ViewProjection
(Mat4, reg 16), World (Mat4, reg 80), CameraPosition, TexTransform0A/0B/1A/1B.

- **A uniform's `reg` IS the byte offset** in the cbuffer (NOT reg*16, as first read); matrices are transposed. The
  cbuffer must be as large as the furthest uniform: bgfx's constBufSize 260 is less than the DXBC's CB0[25] = 400 B
  and cut off TexTransform.
- **Checked against the bgfx source (2026-07):** the blob parse is byte-exact (`renderer_d3d11.cpp`,
  ShaderD3D11::create); `setShaderUniform` does `memcpy(&scratch[regIndex], val, numRegs*16)`, so byte offsets are
  right; the transpose is right. GW2's fork has the same `BGFX_STATE_*` bits as vanilla.
- **AMAT `renderState` (`AmatEffectV1` qword @8) is the bgfx state word, but PARTIAL, blend only:** opaque = 0x0,
  transparent = 0x…6565000 = blend (5,6,5,6) with the write mask **and** depth-test bits 0. The engine ORs in a base
  state, so a full literal decode would make everything invisible: use the blend fields, full colour write, default
  depth. Fields: srcRGB @12, dstRGB @16, srcA @20, dstA @24 (5/6 = SRC_ALPHA/INV_SRC_ALPHA), equation bits 28-33
  (ADD/SUB/REVSUB/MIN/MAX), AlphaToCoverage bit 35, WRITE_Z bit 38 (0x40'00000000). D3D11 needs *_COLOR factors
  turned into *_ALPHA in the alpha channel (`kBgfxBlendFactor[14][2]`).
- `AmatSamplerBind` holds only token / textureIndex / textureSlot, no wrap or filter flags.
- **UV sets:** all 8 (FVF TEXCOORD0-7, bits 8-15 = F32, 16-23 = F16; a set is present if either bit is set, never
  both). With every TEXCOORD on UV0, and later with only 3 sets, detail and decal layers were scrambled; fixed on
  jade-tech lamp 291977 (fileId 3005990, 9 submeshes, 6 materials; the Greek-key border of the brass end cap). Rock 291830 (one UV set) did not change.

## Which effect

`extractAmat` (CLI `gw2dat_cli amat --index <amatBaseId> --template … --out-dir <d>`) first took
techniques[0].passes[0].effects[0] (AMAT 19896: VS 7 + PS 3), then the colour pass = the PS with most samplers over
all techniques and passes. An AMAT holds **one effect per render pass** (`shaderPassFlags` 0x1 = opaque, 0x4001 =
transparent with a blend state, 0x5 = other), and that rule lands on the OPAQUE one. Known cosmetic bug: its
isPixelShader flag reads all true.

What was tried to pick the transparent effect: `sortLayer > 0` (291977 has 0 on every material); then
**`materialFlags` bit 0** (its jade materials 0 and 3 carry 0x0a09, the four opaque ones 0x0a08), which showed the
flower crest behind the lenses but made the jade rods SEE-THROUGH, which the owner called wrong; reverted to
`sortLayer > 0`. That gate was itself wrong later: `sortOrder` / `sortLayer` never gates blending, see
[[gw2-amat-effect-selection]].

291977's "jagged / masked" look is the shader's own alpha test, and its black jade tubes are CORRECT (a broken,
unpowered machine).

## Material constants

`AmatShaderBinaryV*.constants[]` is an ordered token list; a MODL `ModelConstantDataV*` = {name (token32), value
float4, constantFlags}. Pairing tokens with the non-global uniforms **in order** is UNRELIABLE: unused constants are
stripped from the DXBC (291977's PS: 29 tokens, 20 uniforms), and the jade came out RED. Not a hash either (tried
crc32, fnv1a, fnv1, djb2, sdbm, murmur3 with seeds 0..256, jenkins). **Solved 2026-07-12:** the MODL token is the
uniform's own name in the base-23 Token code, so constants bind by name ([[gw2-uniform-hash]]). `GW2_CONSTDBG` and
`GW2_MATDBG=1` log the binding and the selection.

## Lighting offline

GW2 is **deferred**; the shaders run, but offline their light inputs are missing. A first look at 291982 and 291977
was solid WHITE: `o0.xyz = texSample*factor + v2`, v2 = the VS fog / ambient term
(fogColor*(1-fogFactor)+base, CB0[25]). Two causes were found:

1. A display fault: material PS write o0.w from an often unbound mask, so the PNG was transparent and LOOKED white.
   Force alpha 255 on write (this cost hours of wrong diagnosis).
2. The lighting itself. Two PS families (cb0[N] = the uniform at byte N*16):
   - **Forward SH-lit** (world props, rock 291830 PS 2): cb0[1..3] shRed/shGreen/shBlue, float4 = (Lx, Ly, Lz,
     **DC**), ambient = dp4(worldNormal4, channel); cb0[4] shSun = (sunDir, 0); cb0[5] shSunColor; cb0[6] shSunData
     (.xyz = sun direction for the specular, .w = shadow control → 0); cb0[7] AlphaRef. t0 diffuse, t1 normal,
     t2 alpha mask, **t15 shadow map (white = unshadowed)**.
     `color = albedo*(ambient + shSunColor*sat(N·shSun)*shadow) + spec`; all zero = BLACK. Daylight rig: shSun =
     norm(.45, .8, .4), shSunColor (1.25, 1.16, 1.0), sh* = (0, ~.1, 0, ~.3-.46).
   - **Light pre-pass** (billboard 291982 PS 0): `albedo * t14.rgb`, the screen-space light buffer (`gSs14`), scaled
     by `LightBuffer` cb0[0].y (0 → black; set 1). Offline first a white 1×1.

   The exact light of a map needs the live globals (`PostLightShSunColor` / `PostLightShSunDir`; `LightBuffer.cpp`
   sub_140C03220 = LightBuffer::Render, G-buffer m_depth + m_normalSpec, sun + point + spot).

A PS sampler with `textureIndex >= mat.textures.size()` is a GLOBAL engine texture. **Slot 13 is the env cube**
(`dcl_resource_texturecube`, reflection + irradiance, ×1.5): a white 2D texture there gives mirror-white metals, so a
neutral grey 1×1×6 cube is bound (`GW2_ENVCUBE`, default 64). The slot is hard-coded, because RDEF is stripped.

**Stipple discard = "empty model".** Some deferred PS (291976 mat0, some of 291977; uniforms StencilId /
StippleDensity / **fxclr** / envcol / speccp, stipple texture at slot 12) start with
`discard if |fxclr.x - ceil(max(|fxclr.x-fxclr.w| - stipple, 0))| - 0.5 < 0`. `fxclr` is the fade; 0 = faded out =
EVERY pixel gone. Set fxclr (1,1,1,1), StippleDensity 0, StencilId 0. It was never an FVF fault (0x70081 / 0x30081
parse fine). 291976's one env-cube material stays dark (needs t14, t13, detail t4).

**Bloom** in gw2gsviewer is off by default (`BLOOM=1` turns it on): its bright pass (`max(rgb) > 0.32`) made plain
steel (471720) and buckles (562804) glow; the game blooms only emissive / HDR > 1. The viewer opens an orbit window;
`--shot out.png` renders one frame.

### LIGHT PRE-PASS RECONSTRUCTED in castlemist (2026-07)

Shader mode rebuilds the light buffer the deferred PS samples: a **world-normal G-buffer** (RGBA8, N*0.5+0.5) with
the very same camera and vertices as the material pass, then a fullscreen pass into RGBA16F:
`.rgb = ambient + sunColor*saturate(dot(N,sunDir))`, `.a = pow(ndl,8)*sunColor.a` (a stand-in for the specular).
Every slot that wants the light buffer gets it instead of flat grey (110). Defaults: sunDir norm(.45,.8,.4), sunColor
≈ (.95,.90,.80), ambient ≈ .22. `GW2_LIGHTPREPASS=0` or the "Light" button goes back to the flat one, `GW2_LIGHT`
scales the sun, `GW2_AMBIENT` sets the floor. Verified: Deimos 146006's arms go from a flat pale "lamp" to a lit
volume. NOT exact per map.

- **Depth range:** `radius*0.02 : radius*40` (1:2000) gave z-fighting; now `zn = max(camDist-radius*1.5,
  radius*0.05)`, `zf = camDist+radius*3`, the same in both passes.
- Blended submeshes sample the light buffer and do not write the normals.
- **Billboard 291982** is a stack of EXACTLY coplanar masked planes: a depth tie, so no depth fix helps. The game
  likely draws ONE (a flipbook or LOD choice not copied here).

**Debug:** `GW2_ORBIT="yaw,pitch"` and `GW2_ZOOM=factor` frame a detail headlessly.
