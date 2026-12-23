---
id: gw2-mount-shader-families
type: research
topics:
  - materials-shaders
  - textures
  - equipment
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation: []
samples: []
title: GW2 mount-skin shader families -- phase 1 of the mount AMAT port
date: 2026-11-07
description: Every unported mount-skin AMAT (147 from the census) decompiled, grouped into 43 shader families, read at instruction level per family, and mapped onto the Castlemist über-shader (existing switches, missing modes, texture budget, implementation order).
---

# GW2 mount-skin shader families (phase 1)

This is research only: no shader, C#, C++ or Unity asset was changed. Inputs:

- `docs/research/gw2-mount-shader-census.md`: 213 mount AMATs, 147 of them unported (100 mesh, 47 particle).
- `docs/research/gw2-mount-shaders.md`: the worked example (the nian warclaw), whose method and engine-input
  table this doc reuses. Its sections 1-6 (1875310, 2344197, 2069382, 2109997, 1913772, 2069688) are not
  repeated here; the family sections point to them.
- The über-shader as it stands in a working Unity project's `Assets\Castlemist\Shaders\` (ahead
  of the repo copy): `GW2.shader` + `GW2Core.cginc` (meshes, **55 of 64** texture properties used),
  `GW2 Particle.shader` + `GW2Particle.cginc` (particles, 10 texture properties), `GW2 Distort.shader` (7).

**Nothing below is checked against the game's look.** Each formula is a reading of the DXBC. "Covered"
means the existing switches compute the same terms; it does not mean the result has been compared with the
client. Readings that rest on an assumption are marked UNPROVEN in their sections.

## Method

1. **Decompile.** For each of the 147 unported census rows (kinds mesh and particle; "unused-material" rows
   skipped) run `gw2dat_cli amat --dat <Gw2.dat> --template dumps/packfile/gw2_packfile.json --file-id N
   --out-dir D`. It picks the colour pass and writes `ps_N` / `vs_N` `.bgfxsh`. The bgfx header is parsed as
   in `game_shader.cpp::parse_bgfx` (the uniform `reg` is a byte offset, so cb0 register = reg / 16). The DXBC
   is disassembled with d3dcompiler_47 `D3DDisassemble`.
2. **Material context.** For up to three models per AMAT, `gw2dat_cli model` gives the material's textures
   (role from `materialRoles`, UV set) and its constants. The constant names are decoded from the token32
   (base-23 Token, `docs/research/gw2-uniform-hash.md`). See the token caveat below.
3. **Group.** First by PS bytecode hash, then by a normalised listing (register numbers, literals and
   swizzles stripped). Only 2 pairs merge this way (2508306 = 2508307, 2449464 = 3188517): **GW2 compiles a
   separate pixel shader for nearly every material permutation**. So the families are semantic: the custom
   uniform set (names other than the engine's and the hsmnt rows), the sampler roles, and the selected
   technique. Then one representative per family (the member with the most skins) was read at instruction
   level, and every other member was diffed against it (normalised listing, uniforms, samplers).
4. **Map** each part of each family onto the existing Castlemist switches, and propose a precise new mode
   for each missing part.

Scratch (session scratchpad `amatfam/`): `d/<amat>/{amat.json, ps_N.bgfxsh{,.asm,.uni}, vs_N…}`,
`records.json` (per AMAT: selection, samplers, renderState, material instances with texture roles and decoded
constants), `feat.txt` (the per-AMAT signature listing used for grouping), `families2.json` (final
membership), `sections/` (the family reads below), `p916/dyemasks.txt` (placeholder dyemask measurements).

## Results in brief

- **146 of 147 decompiled.** One failure: **46230** (mesh, 1 skin). `amat` selects no colour pass for it
  (psIndex -1 of 40 shaders). Its material has no textures and only a `dcolor` constant (0.43, 0.60, 0.71),
  so it is probably a flat-colour pass that the tool's selection does not handle. Not read.
- **43 families**: 15 lit mesh (M01-M15), 11 unlit mesh FX (X01-X11), 17 particle (P01-P17).
- **17 AMATs are covered by the existing switches** (with the export's baked dye). **129 need at least one new
  mode or option.** Most of these are small additions to an existing block, not new shaders.
- **No family needs a new shader.** M12 (jade) is the only one where a separate shader would be cleaner.
- **Texture budget:** the proposals add **1** texture property to `GW2.shader` (`_SssTex`, 55 → 56), or at
  worst 63 if no slot is reused for M10, M12 and X01. They add 1 to `GW2 Particle` (`_DyeMask`, 10 → 11) and 1
  to `GW2 Distort` (`_DyeMask`, 7 → 8).

Covered AMATs: 1749831, 2015391, 1983561, 2123482 (M01, once the exporter gives them the legacy-spec
profile); 3023060, 2344197 (M02, plain emission; 2344197 only while undyed); 1875310, 2665504 (M03,
`_GlowMode 1`); 2281194 (M15); 2010220 (X01, `_FireMode 0` with the colours folded on import); 2329258 (X06);
2323863 (X07); 2069688, 2332253 (P03, family 32 + `_PtcDye4`); 1821458 (P06, GW2 Distort); 1875571 (P10,
family 62 + `_PtcDye4`, drawn opaque, cut 0.5); 1862573 (P11, family 16 `_PtcLitMode 2` + `_PtcDye4` with
the selected channel's rows).

## Findings that apply to many families

1. **Two dye forms.** Two layouts of the 12 hsmnt rows appear, and each has its own formula:
   - **Per channel** (hsmnta..c = ch1 R, G, B, …): the **sequential** chain. ch1 and ch2 dye the undyed colour;
     ch3 and ch4 dye the colour after ch2. This is the fur's chain (gw2-mount-shaders.md section 1). Checked by
     instruction on 1749831, 1983561, 1996486, 2075813 and others.
   - **Per output row** (R rows of ch1-4, then G, then B): the **averaged** form, `CM_Dye`'s k / sum. Examples:
     2163247, 2261384, 2665504, 2237384.

   `CM_Dye` today is the averaged form only. Every section names its members' form.
2. **The glow is mostly dyed through channel 4.** That covers 152 skin-uses in M02 alone, plus M04, M09 and
   M11: `rows4(G)` on the whole glow RGB, not `rows4(k, 0, 0)` as in 1875310. Some glows are dyed by the
   dyemask instead (1862457; 2344197 when dyed).
3. **Particle dyes are not always channel 4.** Most particle dyemasks are 4×4 single-channel placeholders
   (measured with `gw2dat_cli texture`):
   - 643053 and 27338 are (0,0,0,1): ch4;
   - 1861727 is ch2;
   - 1861669 is ch1;
   - 2191786 is a 256² map with A = 1 everywhere: ch4 over all;
   - 3018119 and 3018121 are real per-texel ch2/ch3 masks (P13).

   So the importer must fill the dye rows of **the channel the placeholder selects**, and `_PtcDye4` must
   not assume channel 4.

   `_PtcDye4` also differs from GW2 in two ways:
   - it dyes the finished, premultiplied output, while GW2 dyes the `2·T·vc` colour before coverage, often
     followed by a `saturate(4·lum)` gate;
   - it weights the row offset by `sat(a)·max(g)`, while GW2 adds the offset unconditionally.
4. **Dye rows must be supplied.** The export bakes the body dye into BaseColor but writes identity hsmnt rows
   to materials.json. Every live dye (glows, particles, ramps, the X-family colours) needs the skin's rows
   (`dye_shader_rows(dye_matrix(...))`) per channel. Several stored rows are red placeholders, not identity.
5. **Constant names are lossy.** In the Token alphabet `a` is digit 0, and j, q and z are missing. So a name
   ending in `a` decodes without it: `uva` → `uv`, `rima` → `rim`, `colora` → `color`, `ptrbsca` → `ptrbsc`,
   `glowsca` → `glowsc`, `diffa` → `diff`, `hsmnta` → `hsmnt`. Names with a z (zotile, zodpert) cannot round-trip
   either. One 1964227 constant decodes to the empty string. The game has the same collision: an encoded
   `uva` is the same token as `uv`.

   Importer mappings should therefore match a shader uniform by **encoding its name and comparing tokens**,
   not by comparing decoded strings. The encoder's j/q/z aliases (j → k, q → v, z → x) are inferred from the
   AMATs' serialized constant tokens, and Castlemist's inverse `tokenEncode32` (gw2bgfx `gr_token.h`) takes
   only an already representable spelling, returning 0 for `zotile` or `prjfall`. So fold the uniform name
   with `canonicalTokenName23` (`gw2model.hpp`) first, then encode it or compare it with the decoded name;
   that is what the Shader view, Game 1:1 and the shader recipe do. The Unity census's `CN()` tries the same
   folded spelling in `gw2` and `gw2Vectors`. This is a matching rule, not a bug in `constant_token_name`
   itself, which reproduces the client's `Token::Decode`.
6. **Blend states.** The renderState blend sits in bits 12-15 (source) and 16-19 (destination), with bgfx
   factor codes (2 One, 4 InvSrcColor, 5 SrcAlpha, 6 InvSrcAlpha). This gives:

   | renderState | blend |
   |---|---|
   | 69476352 (0x4242000) | One / InvSrcColor |
   | 103161856 (0x6262000) | One / InvSrcAlpha |
   | 1099617947648 (0x10006565000) | SrcAlpha / InvSrcAlpha, alpha ref 1 |
   | 1099550576640 (0x10002525000) | SrcAlpha / One, alpha ref 1 |
   | 0 | opaque |

   **Render state words: PROVEN (2026-12-22).** The word is a bgfx state word, and the client ORs it into the
   draw state as it is (`state = depthState | cull | effect.renderState | ...`, read in the client's mesh
   draw loop: [gw2-amat-draw-state.md](gw2-amat-draw-state.md), "Draw state"). bgfx keeps the blend in bits
   12..27, four bits each: source colour, destination colour, source alpha, destination alpha; the alpha
   reference value is in bits 40..47. All four words use the same factors for colour and alpha, and the two
   large ones carry alpha ref 1 (a value, not a flag bit). Checked three ways: the viewer's decoder
   (`render_state_label`, `src/extract/material_view.cpp`) and the export's (`decode_blend`,
   `src/exportgltf/blend_mode.cpp`) give the table above, a test pins the four words
   (`material_view.mount_render_states`), and a count over every material file of the archive
   (2,865 files, 76,216 effects) finds only 9 different words, each with valid factor codes: 0 (50,524
   effects), 1099617947648 (13,116), 103161856 (4,840), 69476352 (4,104), 1099550576640 (2,096),
   One / One with reverse subtract 0x122222000 (632), One / One 0x2222000 (440), DstColor / SrcColor
   0x3939000 (416) and DstColor / Zero 0x1919000 (48).
7. **The engine lit core.** It is the same in every lit mesh family: light buffer, VSM shadow, env cube with
   `envcp`, legacy specular (rgb colour, a = exponent / 128), backlight × `blint`. As in the worked example,
   Unity's lit path stands in for it. Only the material-specific layers on top are new.
8. **`_FireMode`'s enum in GW2.shader is stale.** It lists modes 0-3, but GW2Core implements 4 (2351649) and
   5 (2477493).

## Family table

Skins = the sum of the census "skins" of the members. A skin that uses several member AMATs counts once per
AMAT, so these are skin-uses, not distinct skins.

| family | representative | members | kind | skins | status |
|---|---|---|---|---|---|
| M01 legacy-spec dyed lit | 1749831 | 1749831, 2015391, 1983561, 2123482, 2015524, 2127817, 2261384 | mesh | 178 | covered by existing switches (4 of 7, with the baked dye and the legacy-spec profile); needs new mode `_DyeMode 1` (live dye), `_SpecMode 1` (2015524, 2127817); 2261384 needs its runtime decal (UNPROVEN) |
| M02 glow mask (gloover/gloptrb/glofade) | 2163247 | 2163247, 1862458, 1876608, 2344197, 2083619, 1862457, 3023060, 2197952, 1876850 | mesh | 187 | needs new mode `_GlowMode 2` (7 of 9); 3023060, 2344197 covered (plain emission); 2197952 also `_InteriorMode 4` |
| M03 scrolling glow (glowsca/gscrol/glowpow) | 2237384 | 1875310, 2665504, 2237384, 1964311, 2075813 | mesh | 54 | 1875310, 2665504 covered (`_GlowMode 1`); needs new modes `_UseSurfFlow`, `_GlowColMode`, `_GlowMode 5` |
| M04 flow glow (flowspd) | 2069558 | 2069558, 1876826, 2069557, 2329403, 2127968, 2191779, 1964491 | mesh | 19 | needs new modes `_UseSurfFlow`, `_GlowMode 2`, `_UseParallaxMul`, `_AlphaFresnel`, `_SpecMode 1` (approx.) |
| M05 rim + subsurface (rimcp ssscol) | 2123481 | 2123481, 3365873 | mesh | 108 | needs new modes `_UseSss 1`, `_SelfLitAlpha`, `_CutoutMode 1` (3365873) |
| M06 decal + env fresnel (envcol envptrb frespow) | 1750285 | 1750285, 2069541, 2419175, 2156028, 2056412, 2329310 | mesh | 77 | needs new modes `_InteriorMode 4`, `_DyeMode 1`, `_UseSss 1` (2156028: + ramp, back-scatter) |
| M07 fur shells | 2179689 | 2179689, 2237342 | mesh | 45 | needs new mode `_UseFur` (+ `_SelfLitAlpha`, `_UseSss`) |
| M08 dyed glow + blend (fadeglo glwdye blndcol) | 1996486 | 1996486, 2323964, 2127693, 14603 | mesh | 42 | needs new mode `_GlowMode 4` |
| M09 parallax decal (pardist decptrb) | 1947434 | 1947434, 2329375, 1875572, 2286538, 3107176 | mesh | 46 | parallax window covered (`_UseInterior` 0); needs new modes `_InteriorDye`, `_UseSss 2` (+`_SssTex`), `_GlowMode 2`, `_DyeMode 1` |
| M10 zodiac (uvsst rimpow) | 1875166 | 1875166, 2069648, 2419037 | mesh | 28 | needs new mode `_GlowMode 3` (zodiac) |
| M11 stepped cutout glow (stepfad stepmin) | 2677853 | 2677853, 2449464, 3188517 | mesh | 8 | needs new modes `_CutoutStep`, `_GlowMode 2` |
| M12 jade interior | 2472137 | 2472137, 2672262 | mesh | 20 | needs new mode `_UseJade` (a separate shader would be cleaner) |
| M13 clearcoat | 3123752 | 3123752 | mesh | 2 | needs new mode `_UseClearCoat` |
| M14 contour ramp (conmax conmin) | 1996485 | 1996485, 2191595 | mesh | 4 | needs new mode `_UseIriRamp` |
| M15 lit singletons | 2123480 | 2306900, 2192104, 1876595, 2281194, 2123480, 1190410 | mesh | 11 | 2281194 covered; others need small modes (`_EmberNoise`, `_UseStorm`, `_VoidMode 3`, `_UseProjFlow 1`); 1190410 approximated by the lit path (UNPROVEN) |
| X01 fire mesh | 1875134 | 2213110, 2213111, 2306901, 1875134, 2700400, 2010220, 2109951, 2344196 | mesh | 36 | 2010220 covered (`_FireMode 0`); needs new modes `_FireMode 6`, `_FireMode 4` extension |
| X02 holo-like | 1977922 | 1977922, 2281193 | mesh | 9 | covered by `_UseHolo` except new option `_HoloMode` / `_HoloColScale` |
| X03 layered flow (bot/mid/top) | 2286748 | 2286748, 2286749, 2485853 | mesh | 17 | needs new modes `_VoidMode 1`, `_VoidMode 2` |
| X04 three-diffuse ramp (difacol) | 2563815 | 2563815, 2660326 | mesh | 18 | needs new mode `_UseTriLayer` |
| X05 zodiac screen (zotile) | 2563814 | 2563814, 2576522 | mesh | 16 | needs new mode `_UseScreenBg` |
| X06 perturb ramp (diffade/difptrb) | 2329258 | 2329258, 2419094, 1634261, 2038683, 2789610, 2485852, 2332256 | mesh | 18 | 2329258 covered; needs new options `_DyeLumGate`, `_FrMode 5`, `_FrMode 3` extension, `_FrMode 6` |
| X07 repcolr ramp | 2323863 | 2323863, 2660226 | mesh | 13 | 2323863 covered; 2660226 needs `_DyeLumGate` |
| X08 pulse (esize) | 1875309 | 1875309, 2485759 | mesh | 7 | needs new mode `_UsePulseBand` (+ `_DyeMode 1`) |
| X09 blend/fresnel FX | 1996481 | 1996480, 1996481, 2508322 | mesh | 50 | needs new mode `_UseBlendPalette` |
| X10 ripple | 2508306 | 2508306, 2508307 | mesh | 4 | needs new mode `_UseRippleMask` |
| X11 curl flow fresnel | 1964227 | 1964227 | mesh | 16 | needs new mode `_UseSpectral` |
| P01 basic dyed soft (depfade) | 1861600 | 1861600, 1861601, 2286642, 2659965, 2453946, 1862456, 1891695 | particle | 253 | families 1 / 2 / 4 exist; needs new option `_PtcDye` / `_PtcDyeLum` (+`_DyeMask`) |
| P02 step (step diffade) | 1861654 | 1861654, 2056070, 2109997 | particle | 54 | family 3 exists; needs `_PtcDye`, `_PtcStepDye` |
| P03 radial glow (gradpwr) | 2069688 | 2069688, 2332253 | particle | 50 | covered by existing switches (family 32 + `_PtcDye4`; exact with `_PtcDye 1`) |
| P04 flow (flow startcl endcl) | 1913772 | 1913772, 1862572, 2286641, 1861863, 2190875, 2376891, 2659963, 2406930, 2162656, 2056109 | particle | 105 | family 5 exists; needs `_PtcDye`, `_PtcFlowCol`, `_PtcTod` |
| P05 flow lit (ambint minlum) | 2191674 | 2191674, 2127754 | particle | 20 | family 5 + `_PtcLitMode 19` exist; needs `_PtcDye` |
| P06 distort | 1861599 | 1861599, 1821458, 2329257 | particle | 43 | 1821458 covered (GW2 Distort); needs new `_DistDye`, chromatic split mode |
| P07 blend ramp (blndcol) | 1996483 | 1996483, 1996484, 2069378, 2069377 | mesh + particle | 56 | family 1 exists; needs new option `_PtcRampTint` / `_PtcBlend` |
| P08 fire particle (colorh colorl scale speed) | 2191675 | 2191675, 2109950, 1875133, 2376964 | particle | 44 | needs new mode `_FireMode 7` (+ `_PtcDye`) |
| P09 macro flow (macrouv modlpos) | 1862574 | 1862574, 1749691 | particle | 25 | needs new family `_PtcShader 57` |
| P10 parallax/prism | 2127753 | 2127753, 1875571 | particle | 23 | 1875571 covered (family 62 + `_PtcDye4`); 2127753 needs `_PtcLitMode 20` |
| P11 lit sprite (shRed..) | 1862573 | 1862573, 866174 | particle | 14 | 1862573 covered (family 16 mode 2 + `_PtcDye4`); 866174 needs `_PtcLitMode 21` |
| P12 sheen (nfallof surften) | 1876825 | 1876825, 958055 | particle | 3 | needs new option on family 81 (sheen surface) |
| P13 flow tint (vcolori) | 1876122 | 1876122 | particle | 2 | family 90 exists; needs per-texel `_PtcDye` (+`_DyeMask`) |
| P14 perturb glow step (glodif zotile) | 2191510 | 2191510 | particle | 1 | needs new option on family 8 (nebula step) |
| P15 scroll abc | 2498640 | 2498640 | particle | 1 | needs new family `_PtcShader 58` |
| P16 motion flip (backa frnta) | 3796559 | 3796559 | particle | 1 | needs new family `_PtcShader 59` |
| P17 age flipbook | 3780649 | 3780649 | particle | 1 | needs new family `_PtcShader 56` (read in the P04 section) |

Membership changes made after the reads (the sections still describe these AMATs where they were read):

- 1190410: M08 → M15. It has a character-style lit core.
- 2329310: M05 → M06. It is the fresnel-decal shader.
- 1876850: M09 → M02. It is a glow mask with no parallax.
- 2069377 (a mesh): X09 → P07. It has the blndcol / deptest band.
- 3780649: P04 → P17. It is an age flipbook, not a flow shader; read inside the P04 section.

## Proposed modes (unified names)

The sections were read in parallel, and some readers chose the same number for different modes. **This table
is the binding numbering.** Where a section uses another name, the "section name" column gives it.

| mode / option | shader | families (skin-uses) | new textures | section name, if different |
|---|---|---|---|---|
| `_DyeMode 1` sequential dye (`CM_DyeSeq`) | GW2 | M01 178, M06 77, M09 46, X01 36, X03 17, X02 9, X08 7 (live dye only; the bake stands in until then) | 0 | |
| `_GlowMode 2` glow dyed, `_GlowDye` 0 none / 1 ch4 / 2 averaged / 3 sequential, + gloover and the mask-G perturb gate | GW2 | M02 187, M09 46, M04 19, M11 8 | 0 | |
| `_UseSss` 1 grazing subsurface / 2 back-scatter, + `_SssTex` | GW2 | M05 108, M06 77, M09 46, M07 45 | **1** (`_SssTex`) | |
| `_SelfLitAlpha` (the colour added unlit where alpha > 0.5) | GW2 | M05 108, M07 45 | 0 | `_SelfIllumAlpha` (M05) |
| `_InteriorMode 4` fresnel decal | GW2 | M06 77, M02 (2197952) 17 | 0 | |
| `_InteriorDye` (dye the interior/decal layer by channel 3 or 4) | GW2 | M09 46 | 0 | |
| `_UseSurfFlow` two-phase flow of the UV0 maps (gated by mask.B where present) | GW2 | M03 (2237384, 1964311) 28, M04 19 | 0 (`_FlowTex`) | `_FlowWarp` / `_GlowFlow` (M03) |
| `_GlowColMode` glocol tint on `_GlowMode 1` | GW2 | M03 (2237384) 27 | 0 | |
| `_UseFur` 8-step fur-height march (shared march helper with `_UseJade`) | GW2 | M07 45 | 0 (`_OffsetTex`, `_MaskTex`) | |
| `_GlowMode 4` pulse glow (`_GlwDye`, `_BlndCol`, `_FadeGlo`, `CM_GW2Pulse`) | GW2 | M08 42 | 0 (`_RampTex`) | |
| `_GlowMode 3` zodiac (screen starfield, dyed ch2/ch3/ch4) | GW2 | M10 28 | 0 by reuse (else 2) | |
| `_UseScreenBg` zodiac screen background (family 8 on a mesh) | GW2 | X05 16 | 0 (`_ScreenTex`) | |
| `_GlowMode 5` pulsed mask pair | GW2 | M03 (2075813) 1 | 0 | `_GlowMode 3` (M03) |
| `_SpecMode 1` metal reflect (reflamt / reflclr / spcblnd / spcamt) | GW2 | M01 (2015524, 2127817) 8, M04 (ps105) 4 | 0 | |
| `_CutoutStep` (stepmin..stepfad on the diffuse alpha × cutout) | GW2 | M11 8 | 0 | |
| `_CutoutMode 1` fur dither | GW2 | M05 (3365873) 8 | 0 | |
| `_UseParallaxMul`, `_AlphaFresnel` | GW2 | M04 19 | 0 | |
| `_UseJade` (or a separate shader) | GW2 | M12 20 | 0 by heavy reuse (else up to 4) | |
| `_UseIriRamp` contrast ramp | GW2 | M14 4 | 0 (`_TarRamp`) | |
| `_UseClearCoat` | GW2 | M13 2 | 0 (`_PerturbTex`, `_MaskTex`) | |
| `_EmberNoise`, `_UseStorm`, `_UseProjFlow 1` noise opacity | GW2 | M15 singletons, 1-3 each | 0 | |
| `_FireMode 6` dyed luminance flame; `_FireMode 4` extension (inner rim, dye, contact fade) | GW2 | X01 36 | 0 (1 if 2700400's dyemaskb gets its own slot) | "4b" (X01) |
| `_HoloMode` / `_HoloColScale` | GW2 | X02 9 | 0 | |
| `_VoidMode 1` dyed noise stack / 2 parallax noise shell / 3 molten layers | GW2 | X03 17, M15 (1876595) 2 | 0 | M15 calls molten layers `_VoidMode 1` |
| `_UseTriLayer` three tinted layers | GW2 | X04 18 | 0 | |
| `_DyeLumGate` (× saturate(4·lum)) | GW2 | X06 1, X07 2 | 0 | |
| `_FrMode 5` ramp colour, `_FrMode 6` noise two-colour, `_FrMode 3` extension | GW2 | X06 17 | 0 | |
| `_UsePulseBand` | GW2 | X08 7 | 0 | |
| `_UseBlendPalette` (`_BpMode` 0 rim / 1 noise glow / 2 band) | GW2 | X09 50 | 0 | |
| `_UseRippleMask` | GW2 | X10 4 | 0 | |
| `_UseSpectral` | GW2 | X11 16 | 0 (`_HoloScan`, `_HoloFlow`) | |
| `_PtcDye` 0 off / 1 ch4 exact / 2 sequential / 3 averaged, + `_PtcDyeLum`, + `_DyeMask` | Particle | P01 253, P04 105, P02 54, P08 44, P09 25, P05 20, P10 18, P13 2, P14-P16 3 | **1** (`_DyeMask`) | `_PtcDye4 2` (P10-P16), `_PtcDyeMask` / `_PtcDyeTex` (P13) |
| `_PtcRampTint` + `_PtcBlend` | Particle | P07 56 | 0 (`_RampTex`) | |
| `_PtcStepDye` (where the step value enters the dye) | Particle | P02 54 | 0 | |
| `_FireMode 7` dyed noise fire | Particle | P08 44 | 0 | `_FireMode 6` (P08) |
| `_DistDye` + chromatic split mode | Distort | P06 38 | **1** (`_DyeMask`) | "mode 27" (P06): use the next free Distort mode |
| `_PtcFlowCol`, `_PtcTod` | Particle | P04 21 | 0 | |
| `_PtcShader 57` macro flow screen | Particle | P09 25 | 0 | "new family" (P09) |
| `_PtcLitMode 20` parallax subsurface | Particle | P10 (2127753) 18 | 0 | |
| `_PtcLitMode 21` two-tone | Particle | P11 (866174) 1 | 0 | |
| family 81 option "sheen surface" | Particle | P12 3 | 0 (`_EnvCube`) | |
| family 8 option "nebula step" (`_PtcStepLum 2`) | Particle | P14 1 | 0 (`_AddTex`) | |
| `_PtcShader 56` age flipbook | Particle | P17 1 | 0 | `_PtcShader 56` (P04) |
| `_PtcShader 58` triple scroll | Particle | P15 1 | 0 | "new family" (P15) |
| `_PtcShader 59` eroded smoke | Particle | P16 1 | 0 | "new family" (P16) |

Free numbers were checked against the AV2024 shaders on 2026-11-07:

- `_GlowMode` uses 0 and 1.
- `_InteriorMode` uses 0-3.
- `_FireMode` uses 0-5.
- `_FrMode` uses 0-4.
- `_PtcShader` 56-59 are free (55 and 60 are used).
- `_PtcLitMode` goes up to 19.

## Implementation plan

Ordered by the skin-uses each step unlocks. The texture cap shapes the grouping:

- **GW2.shader** (55/64) gets one new map, `_SssTex`. Every other new mode reuses an existing sampler. Ideally a
  family's maps share slots that the family itself never uses: emission, interior, screen, holo, void and fire
  are never active together on a mount body. Fill the 8 slots left after `_SssTex` only if a reuse proves
  impossible (M10, M12, X01).
- **GW2 Particle** (10/64) and **GW2 Distort** (7) have room: one `_DyeMask` each.

**Step 0. Plumbing, no shader change** (unblocks every dyed look):

- the importer fills `_Dye1R.._Dye4B` / `_PtcDye4*` from the skin's dye rows, per channel;
- a table maps each placeholder dyemask to its channel (finding 3);
- constants are matched by token (finding 5);
- the exporter adds the M01 / M02 lit bodies to the legacy-spec profile in `shader_profiles.cpp`, as it
  already does for 2069382; the profile also needs `fadeglo` (dropped today, M08).

| step | shader | adds | families | skin-uses (approx.) | textures |
|---|---|---|---|---|---|
| 1 | Particle | `_PtcDye` / `_PtcDyeLum` / `_DyeMask` (moving the dye before coverage) | P01, P02, P04, P05, P08, P09, P10, P13-P16 | ~525 | Particle +1 |
| 2 | GW2 | `_GlowMode 2` glow dyed (+ gloover, mask-G gate), `_DyeMode 1` sequential | M02, M09, M04, M11; then live dye for M01, M06, M09, X01-X03, X08 | 260 (+ live dye) | 0 |
| 3 | GW2 | `_UseSss` 1 / 2 + `_SssTex`, `_SelfLitAlpha` | M05, M06, M09, M07 | 276 | GW2 +1 (56/64) |
| 4 | GW2 | `_InteriorMode 4` fresnel decal, `_InteriorDye` | M06, M02 (2197952), M09 | 140 | 0 |
| 5 | Particle | `_PtcRampTint`, `_PtcStepDye`, `_FireMode 7`, `_PtcFlowCol` / `_PtcTod` | P07, P02, P08, P04 | 175 | 0 |
| 6 | GW2 | `_UseBlendPalette` | X09 | 50 | 0 |
| 7 | GW2 | `_UseFur` (+ the shared 8-step march helper) | M07 | 45 | 0 |
| 8 | GW2 | `_GlowMode 4` pulse glow | M08 | 42 | 0 |
| 9 | Distort | `_DistDye`, chromatic split | P06 | 38 | Distort +1 |
| 10 | GW2 | `_FireMode 6`, `_FireMode 4` extension | X01 | 36 | 0 (maybe 1) |
| 11 | GW2 | `_UseSurfFlow`, `_GlowColMode`, `_UseParallaxMul`, `_AlphaFresnel`, `_SpecMode 1` | M03, M04, M01 (metal) | ~55 | 0 |
| 12 | GW2 | `_GlowMode 3` zodiac + `_UseScreenBg` (one shared starfield slot) | M10, X05 | 44 | 0 (worst 2) |
| 13 | Particle | `_PtcShader 57`, `_PtcLitMode 20` | P09, P10 | 43 | 0 |
| 14 | GW2 | `_UseJade` (march helper from step 7) | M12 | 20 | 0 (worst 4) |
| 15 | GW2 | `_UseTriLayer`, `_VoidMode 1-3`, `_FrMode 3/5/6`, `_DyeLumGate`, `_UseSpectral` | X04, X03, X06, X07, X11, M15 | ~70 | 0 |
| 16 | GW2 | `_CutoutStep`, `_CutoutMode 1`, `_HoloMode`, `_UsePulseBand`, `_UseRippleMask`, `_UseIriRamp`, `_UseClearCoat`, `_EmberNoise`, `_UseStorm`, `_UseProjFlow 1` | M11, M05, X02, X08, X10, M14, M13, M15 | ~45 | 0 |
| 17 | Particle | `_PtcLitMode 21`, family 81 / 8 options, `_PtcShader 56` / 58 / 59 | P11, P12, P14-P17 | ~8 | 0 |

**Worst-case GW2.shader texture count:** 55 + `_SssTex` + X01's dyemaskb + M10's two maps + M12's four maps
= 63 of 64, if none of those maps reuse a slot. The reuse plans in the sections keep it at 56.

Verification per step, the same as the worked example: the viewer's dyed Shader view
(`GW2_DYES=...`) and in-game footage of a skin from the family. Until then every mode stays UNPROVEN.

## Open / UNPROVEN (cross-family)

- The hsmnt row orientation (RGB↔BGR), as in the worked example.
- Whether the client overwrites the stored hsmnt rows with the skin's dye rows for every one of these
  materials, including the particles.
- The `Time` vector layout (`.x` seconds; `.zw` read as sin / cos pulses by several families).
- The v sign of the scrolls in Unity's flipped UVs.
- Runtime-bound textures, such as 2261384's fileId-0 decal.
- Runtime-driven constants (blndcol is 0 as stored in X09 / P07, probably clip-animated).
- The renderState blend decoding (finding 6).
- 46230: why no colour pass is selected.

# Families

## M01 Legacy-spec dyed lit body

Representative **1749831** (ps 68 / vs 0, 119 instr). Members: 1749831, 2015391, 1983561, 2123482, 2015524,
2127817, 2261384. Kind: mesh, opaque (renderState 0, alpha-test prepass). Skins: **178**.

This is the plain dyed mount body (Springer/Raptor base, 151 skins). It is the same layer set as the saddle
2069382 (gw2-mount-shaders.md section 3). The one difference: the diffuse dye here is the **sequential** chain,
not the averaged one.

Textures (1749831; slot = texture index, every map on UV0):

| slot | role | example fileId |
|---|---|---|
| t0 | diffuse (a = coverage and gloss) | 1749832 |
| t1 | normal (RG, z rebuilt) | 1749355 |
| t2 | specular (rgb colour, a = exponent/128) | 1749357 |
| t3 | backlight (.g) | 13368 (white placeholder) |
| t4 | dyemask (RGBA = ch1-4) | 1749834 |
| t13 / t14 | engine env cube / light buffer | |

Uniforms (cb0 register): LightBuffer 0, StencilId 1, ScreenDims 2, shSunColor 3, BacklightColor 4,
BacklightDirection 5, TexelOffset 6, hsmnta..c 9-11 (ch1 R,G,B), hsmntd..f 12-14 (ch2), hsmntg..i 15-17 (ch3),
hsmntl..n 18-20 (ch4), envcp 21, blint 22.

### What it computes

```hlsl
float4 D = t0(uv0);
clip(saturate(2*D.a) - 0.5);                       // alpha test at a = 0.25
float4 K = t4(uv0);
float3 c0 = D.rgb;
float3 c1 = lerp(c0, rows1(c0), K.r);
float3 c2 = lerp(c1, rows2(c0), K.g);              // ch2 reads the UNDYED colour
float3 c3 = lerp(c2, rows3(c2), K.b);              // ch3 / ch4 read the post-ch2 colour
float3 C  = lerp(c3, rows4(c2), K.a);              // = the fur's chain (gw2-mount-shaders.md section 1)
float gloss = saturate(2*D.a - 1);
// engine lit core, as 1875310 without the shadow map and without the glow:
//   C * LightBuffer.rgb; env reflection lerp(.., (cube(R)/a)^2 * envcp.rgb, gloss*envcp.w);
//   + 2*S.rgb*shSunColor*L.a; + BacklightColor*sat(N.Lb)*irradiance*amb*blint*t3.g;
//   + 0.5*pow(N.H, max(S.a*128,1))*BacklightColor*S.rgb*blint*t3.g
out.rgb = col*(1-fog.w) + fog.rgb;
```

### Members

- **2015391** (ps 83, 1 skin): the same without the alpha test (no `discard`).
- **1983561** (ps 88, 14 skins): + **mod 2x** (t3 = `mod`, **UV1**: `C *= 2*mod.rgb`, after the dye). Also
  + an `shSun` half-Lambert, `((N·(-x,-y,z)sun)/2+0.5)^2 * 0.25`, added to the light buffer, and a sun
  half-vector specular. Textures: t0 diffuse, t1 normal, t2 specular, t3 mod (UV1), t4 backlight, t5 dyemask.
- **2123482** (ps 83, 3 skins): 1983561 without dyes (no hsmnt, no dyemask; t3 = modtwox UV1). No alpha test.
- **2015524** (ps 88, 4) and **2127817** (ps 88, 4): a **"metal reflection" lighting variant**.
  - Textures: t0 diffuse, **t1 dyemask, t2 normal**, t3 backlight, t4 specular, plus the shadow map t15.
  - Constants: `spcblnd spcamt reflclr reflamt` instead of envcp.
  - Spec colour = `lerp(C, S.rgb*sunColor*(1+shadow), spcblnd)`; exponent = `S.a*spcamt` (not ×128).
  - Reflection: `lit = lerp(C*L, lerp(C, env^2, reflclr), reflamt)`. Neither is gated by the diffuse gloss.
  - 2015524's diffuse dye is sequential. 2127817's is averaged (hsmnt grouped per output row).
- **2261384** (ps 73, 1 skin): the averaged dye, then a decal at **t3 = texture index 3, UV1, whose fileId
  is 0** (nothing in the MODL: a runtime texture). It does `C = lerp(C, decal.rgb, sat(2 decal.a))`, plus an
  emissive `decal.rgb * max(2 sat(2a-1) - 1, 0) * sat(1 - TimeOfDay.x)` (a night glow). It discards where
  `max(2 sat(2 decal.a - 1) - 1, 0) < 0.5`. A backlight shadow map (t6) replaces the VSM. UNPROVEN: what
  the engine binds at fileId 0. If it is black, the whole mesh is discarded.

### Castlemist coverage

| part | covered by |
|---|---|
| diffuse, alpha test 0.25 | `_MainTex`, `_AlphaTest` / `_Cutoff` 0.25 (export preset Cutout) |
| normal | `_UseNormalMap` |
| specular rgb / exponent, envcp, gloss | Unity lit path + packed map from the exporter's **legacy-spec** profile (`specular.A` → smoothness, shine → reflection mask). The exporter has to add these AMATs to the legacy-spec list (`shader_profiles.cpp`), as 2069382 is |
| dye | baked into BaseColor by the export (`shader_dye.cpp::bake`, which lerps every channel from the undyed colour). Live `_UseDye` is **averaged**, so it is exact only for 2127817 / 2261384 |
| mod 2x (1983561, 2123482) | `_UseDetailMod`, `_DetailModUV 1` |
| backlight / irradiance / blint / sun spec | Unity lighting (stand-in) |
| 2015524 / 2127817 metal reflection | approximated: `_ReflectionStrength` = reflamt, `_Metallic` ≈ spcblnd, `_Glossiness` from `S.a*spcamt` |
| 2261384 runtime decal / night glow | not covered |

**MISSING: `_DyeMode` 1 "sequential" (no new textures).** It is needed only for live dyeing (dye swaps
without a re-export) and for the exact ch3/ch4 chain:

```hlsl
// CM_Dye, _DyeMode 1 (GW2 ps 68 / 96 per-channel layout), in gamma:
half3 c0 = c;
half3 c1 = lerp(c0, CM_DyeRows(c0, _Dye1R, _Dye1G, _Dye1B), k.r);
half3 c2 = lerp(c1, CM_DyeRows(c0, _Dye2R, _Dye2G, _Dye2B), k.g);
half3 c3 = lerp(c2, CM_DyeRows(c2, _Dye3R, _Dye3G, _Dye3B), k.b);
c = saturate(lerp(c3, CM_DyeRows(c2, _Dye4R, _Dye4G, _Dye4B), k.a));
```

Optional, low priority (8 skins): **`_SpecMode` 1 "metal reflect"** for 2015524 / 2127817 (no textures). In
the forward-base pass: `refl = probe(R)`; `C' = lerp(C*diffuseLight, lerp(C, refl, reflclr), reflamt)`;
specular colour `lerp(C, S.rgb, spcblnd)`, power `S.a*spcamt`. Floats: `_ReflClr _ReflAmt _SpcBlnd _SpcAmt`.

### Per-material constants

| uniform | source | example |
|---|---|---|
| hsmnt* | the dye rows of the skin's chosen dyes (`dye_shader_rows`); materials.json carries identity | identity |
| envcp | gw2Vectors | (1,1,1,1) on 1749831; 1983561 one material has w = 0 (no reflection); 2123482 w = 0.25 |
| blint | gw2Vectors | 1.3 (1983561 mat 6: 1.0) |
| spcblnd, spcamt, reflclr, reflamt (2015524 / 2127817) | gw2Vectors | 2015524 mat 5: 0.979, 16, 0.074, 0.917; 2127817: 0, 32, 0.2, 1.1 |

### UNPROVEN

- Which dyemask layout implies sequential versus averaged was checked by instructions on 1749831, 1983561 and
  2261384 only. For 2015391, 2015524 and 2127817 it is inferred from the hsmnt register grouping.
- The legacy-spec lit stand-in (Unity BRDF) versus GW2's light buffer, blint and backlight: not compared with
  the game.
- 2261384's fileId-0 texture and TimeOfDay semantics.

## M02 Glow mask (gloover / gloptrb / glofade)

Representative **2163247** (ps 96 / vs 0, 165 instr). Members: 2163247, 1862458, 1876608, 2344197, 2083619,
1862457, 3023060, 2197952. Kind: mesh, opaque (renderState 0, alpha-test prepass). Skins: **186**.

This is the ps 96 family the nian eye (2344197) belongs to. It is the M01 lit body (plus the VSM shadow map),
with an unlit, perturbed glow added, gated by mask R. Members differ in **how the glow is dyed**:

| glow dye | members | skins |
|---|---|---|
| dye channel 4 on the glow RGB: `rows4(G)` | 2163247, 1862458, 1876608, 2083619, 2197952 | 152 |
| averaged by the dyemask: `dyeAvg(G)` | 2344197 | 24 |
| sequential by the dyemask: `dyeSeq(G)` | 1862457 | 9 |
| none: `G` | 3023060 | 1 |

Textures (2163247; slot = texture index):

| slot | role | UV |
|---|---|---|
| t0 | diffuse (a = coverage, gloss) | UV0 |
| t1 | normal | UV0 |
| t2 | specular (rgb, a = exponent/128) | UV0 |
| t3 | glow | UV0 |
| t4 | mask (R = glow gate, G = glow-perturb gate) | UV0 |
| t5 | perturb (signed RG) | **UV1** |
| t6 | backlight (.g) | UV0 |
| t7 | dyemask | UV0 |
| t13 / t14 / t15 | env cube, light buffer, VSM shadow | |

Uniforms (2163247, cb0): LightBuffer 0, StencilId 1, ScreenDims 2, WorldToShadowD 3, shSunColor 4,
shSunData 5, BacklightColor 6, BacklightDirection 7, TexelOffset 8, hsmnt grouped per output row (a,d,g,l 11-14
= R rows of ch1-4; b,e,h,m 15-18 = G; c,f,i,n 19-22 = B), gloover 23, gloptrb 24, glofade 25, envcp 26,
blint 27. The per-channel members (1862458, 1876608, 1862457, 3023060) have a,b,c 11-13 … l,m,n 20-22 instead.

### What it computes

```hlsl
float4 D = t0(uv0);  clip(saturate(2*D.a) - 0.5);
float4 K = t7(uv0); float s = dot(K,1); float4 w = K / s;
float3 C = lerp(dyeAvg(D.rgb, w), D.rgb, 1 - min(s,1));   // AVERAGED diffuse dye (2163247, 2083619, 2344197, 2197952)
                                                          // sequential chain (as M01) for 1862458, 1876608, 1862457, 3023060
// ... engine lit core, as 1875310 (light buffer, envcp reflection x gloss, VSM-shadowed sun spec, backlight) ...
float2 p  = t5(uv1).xy*2 - 1;
float2 M  = saturate(t4(uv0).rg + gloover);
float3 G  = t3(uv0 + p * M.g * gloptrb).rgb;              // the glow map's own colour, perturbed
float3 Gd = float3(dot(float4(G,1), hsmntl), dot(float4(G,1), hsmntm), dot(float4(G,1), hsmntn));  // dye CHANNEL 4 on G (affine)
col += Gd * 2 * glofade * M.r;                            // no saturate; added before fog
out.rgb = col*(1-fog.w) + fog.rgb;
```

The fur's mode-1 glow tints `pow(G.r, glowpow)` red through ch4 and scrolls on UV2. This family instead dyes
the **whole glow RGB** through ch4. It does not scroll, and it reads the glow on UV0.

### Members

- **1862458** (29 skins): the same glow (ch4). Sequential diffuse dye. Constants vary per material (one
  model has gloover 0.14).
- **1876608** (24): the same as 1862458.
- **2083619** (22): the same as 2163247 (averaged diffuse, ch4 glow).
- **2344197** (24, the nian eye): glow `lerp(dyeAvg(G, w), G, 1 - min(s,1)) * 2 glofade * M.r`. It is dyed by
  the **dyemask weights**, so undyed where the dyemask is 0 (the eye's 665437 placeholder). It is fully read in
  gw2-mount-shaders.md section 2.
- **1862457** (9): the glow dyed by the **sequential** dyemask chain (`dyeSeq(G, K)`), × 2 glofade × M.r.
- **3023060** (ps 89, 1): no dye on the glow (`G * glofade * M.r`, then ×2). No alpha test (no discard).
  Sequential diffuse dye.
- **2197952** (ps 86, 17): the ch4 glow (hsmntl/m/n at 15, 19, 23), averaged diffuse dye, plus two parts that
  M06 also has:
  - a **fresnel second colour**: `f = max(1 - 1.7 (N·V)^frespow, 0)`; `D.rgb = lerp(D.rgb, decal(uv0).rgb,
    sat(f + decal.a))`, before the dye. Here t9 = decal, UV0.
  - a **sun subsurface** term: `C * sss(uv0).rgb * k * shSunColor * sat(C*sss + shadow)`, where k =
    `sat(0.5 * (V·(-L)+1)/2 * (Vdir·L + 1))`, L = shSunData. Here t8 = subsurface.
  - Textures: t0 diffuse, t1 normal, t2 spec, t3 glow, t4 mask, t5 perturb (UV1), t6 backlight, t7 dyemask,
    t8 subsurface, t9 decal.

### Castlemist coverage

| part | covered by |
|---|---|
| lit body, alpha test, normal, spec, reflection | as M01 (legacy-spec profile; Unity lit path) |
| diffuse dye | baked in the export; live: `_UseDye` (averaged) exact for the averaged members, M01's proposed `_DyeMode 1` for the sequential ones |
| glow map, UV0, perturb UV1 × gloptrb, gate mask.R + gloover | `_UseEmission` plain mode (`_EmissionMap`, `_EmissionMask` channel R, `_PerturbTex` `_PerturbUV 1` `_PerturbSigned 1`, `_EmissionPtrb` = gloptrb, `_EmissionStrength` = 2 glofade). Missing from plain mode: **gloover** and the **perturb gate mask.G** |
| 3023060's undyed glow | covered by the plain mode (gloover 0) |
| 2344197 with the zero dyemask | covered by the plain mode (as gw2-mount-shaders.md section 2) |
| ch4 glow (152 skins) | **MISSING** |
| dyemask-dyed glow (2344197 dyed, 1862457) | **MISSING** |
| 2197952 fresnel colour + sun subsurface | **MISSING** (the proposed M06 fresnel-decal mode; subsurface: see M05/M06) |

**Proposed `_GlowMode 2` "glow dyed" (no new textures).** It extends CM_Emission next to mode 1:

```hlsl
// _GlowMode 2: GW2 ps 96 glow-mask (2163247 family). GW2 space; _GlowDye 0 none, 1 ch4, 2 dyemask averaged, 3 dyemask sequential
half4 m  = CM_TEX(_EmissionMask, CM_PickUV(uv01, uv23, _EmissionMaskUV));
half2 M  = saturate(m.rg + _GloOver);
float2 u = CM_PickUV(uv01, uv23, _EmissionMapUV);
if (_EmissionPtrb != 0) u += CM_Perturb(uv01, uv23) * M.g * _EmissionPtrb;     // the perturb gated by mask G
half3 G  = LinearToGammaSpace(max(CM_TEX(_EmissionMap, u).rgb, 0));           // gamma, as GW2
half3 Gd = G;
if (_GlowDye == 1) Gd = CM_DyeRows(G, _Dye4R, _Dye4G, _Dye4B);
else if (_GlowDye >= 2) Gd = CM_DyeGamma(G, CM_TEX(_DyeMask, CM_PickUV(uv01, uv23, _DyeMaskUV)), _GlowDye == 3);  // CM_Dye's core on a gamma colour
r += GammaToLinearSpace(max(Gd * 2 * _GloFade * M.r, 0)) * _EmissionColor.rgb * _EmissionStrength;   // _EmissionStrength 1 = GW2
```

- `_Dye4R/G/B` and `_DyeMask` already exist. The glow reads them even when `_UseDye` is 0 (the diffuse dye is
  baked).
- New floats: `_GlowDye`. `_GloOver` and `_GloFade` already exist (mode 1).
- Factor `CM_Dye`'s body into `CM_DyeGamma(c, k, sequential)` so the glow and the diffuse share it.

### Per-material constants

| uniform | Unity | source | examples |
|---|---|---|---|
| gloover | `_GloOver` | gw2Vectors | 0 (1862458 on model 1875164: 0.14; 2197952: 0.1) |
| gloptrb | `_EmissionPtrb` | gw2Vectors | 0.02 (2163247), 0.165 (2344197, 2083619), 0 (1862457) |
| glofade | `_GloFade` | gw2Vectors | 1, 0.5, 0.64 |
| envcp | reflection tint / amount | gw2Vectors | 2163247 (0.635, 0.557, 0.741, 1.0); 2344197 w = 0 |
| blint | ambient/backlight scale | gw2Vectors | 1.3 (1862458 one material 0.48) |
| hsmntl/m/n (ch4) | `_Dye4R/G/B` | dye rows of the skin's 4th dye | |
| hsmnt* all (2344197, 1862457) | `_Dye1..4` | dye rows | |
| frespow (2197952) | M06's fresnel power | gw2Vectors | 0.7 / 1.0 |

### UNPROVEN

- The ch4 tint on the glow has not been seen against the game for any dye. With the identity rows (undyed) it
  is the glow map's own colour.
- Gamma handling: GW2 adds the glow in gamma before fog. Converting the glow alone to linear differs from
  GW2's sum (the same caveat as mode 1).
- 2197952's subsurface reading (the view and sun dot products) comes from the instruction order only.

## M03 Scrolling dyed glow (glowsca / gscrolu / gscrolv / glowpow)

Representative **1875310** (ps 96 / vs 0, 171 instr; the nian fur, already read in gw2-mount-shaders.md
section 1). Members: 1875310, 2665504, 2237384, 1964311, 2075813. Kind: mesh, opaque (renderState 0,
alpha-test prepass). Skins: **54**.

The highest-skin member is 2237384 (27 skins). 1875310 stays the representative because it is fully read and
already ported as `_GlowMode 1`. 2237384 is read below as the family's second form.

Textures and uniforms of 1875310: gw2-mount-shaders.md section 1 (t3 glow UV2, t4 mask R gate / G perturb gate,
t5 perturb UV1, t7 dyemask; gloover 24, gloptrb 25, gscrolu 26, glowsca 27, gscrolv 28, glowpow 29,
glofade 30, envcp 31, blint 32).

### What it computes (1875310)

```hlsl
float2 p   = t5(uv1).xy*2 - 1;
float4 M   = t4(uv0);
float2 g   = uv2*glowsca + Time*float2(gscrolu, gscrolv) + p*saturate(M.g)*gloptrb;
float3 G   = t3(g).rgb;
float  k   = pow(abs(G.r), glowpow);
float3 tint = rows4(float3(k,0,0));                    // dye CHANNEL 4 on red
float3 glow = saturate(saturate(M.r + gloover) * 4*glofade * G * tint);
// + sequential diffuse dye (M01) and the engine lit core
```

### Members

- **2665504** (ps 96, 9 skins): the 1875310 glow, instruction for instruction (`4 glofade`, ch4 on `(k,0,0)`,
  saturate). The **UV routing** differs (VS: v0.xy = TexTransform3(UV3), v0.zw = UV0, v1.xy = UV1,
  v1.zw = UV2):
  - diffuse, normal and spec on UV0;
  - **mask, dyemask and mod on UV3**;
  - perturb UV1, glow UV2.
  - Textures: t0 diffuse, t1 normal, t2 spec, t3 glow (1875321, the fur's ramp), t4 mask, t5 perturb, t6
    backlight, t7 dyemask, t8 **modtwox** (`C *= 2*mod`, UV3).
  - The diffuse dye is **averaged** (hsmnt grouped).
  - Note: the export's role list labels slot 4 "normal @uv3". The shader samples slot 4 as the mask (.r gate,
    .g perturb gate). Check the export's slot roles.
- **2237384** (ps 88, 27 skins): a **flow-warped body** plus a glocol glow.

  ```hlsl
  float4 Mf = t4(uv0);                                     // mask: R glow gate, G perturb gate, B flow gate
  float2 f  = (t8(uv0).xy*2 - 1) * Mf.b * 0.15;            // t8 = flow
  float  p0 = frac(Time*flowspd), p1 = frac(Time*flowspd - 0.5);
  float2 uA = uv0 + f*p1, uB = uv0 + f*p0;  float w = abs(2*p0 - 1);
  // EVERY UV0 map (diffuse t0, dyemask t7, spec t2, normal t1, mask t4) is sampled at uA and uB and lerped by w
  float4 M  = lerp(t4(uB), t4(uA), w);
  float2 p  = t5(uv1).xy*2 - 1;
  float  G  = t3(uv2*glowsca + Time*float2(gscrolu, gscrolv) + p*saturate(M.g)*gloptrb).r;
  float  k  = pow(abs(G), glowpow);
  float3 glow = saturate(2 * M.r * glofade * rows4(2*k*glocol.rgb));   // ch4 on (2k glocol); no gloover
  ```

  The diffuse dye is averaged. glocol = (1,0,0) on every material read, so the glow is again "ch4 on red",
  but scaled as `2·rows4(2k,0,0)·glofade·M.r` rather than mode 1's `4·glofade·G·rows4(k,0,0)·gate`.
- **1964311** (ps 96, 1 skin): mode 1's glow (4 glofade, ch4 on `(k,0,0)`), but its UV is **uv0 + a two-phase
  flow** instead of the UV2 scroll:
  - `uA/uB = uv0 + t8(uv0).xy*0.15*phase + p*sat(M.g)*gloptrb`;
  - the two glow taps are lerped by `|2p0-1|`;
  - k comes from the second tap's .r.
  - The flow is not gated by the mask, there is no glowsca or gscrol, and the dye is sequential.
- **2075813** (ps 96, 1 skin): **two scrolled masks with a pulse** gate the glow:
  - mA = t4(uv0·mskascl + t(mskaxsp, mskaysp)) and mB = t5(uv0·mskbscl + t(mskbxsp, mskbysp));
  - a pulse `q = glwhigh + (glwlow - glwhigh)·Time.zw`;
  - `gate = sat(a + b - a·b)·gloover`, with a = mA.rg·q.x and b = mB.rg·q.y (a screen blend; here gloover is a
    multiplier);
  - `G = t3(uv0 + perturb(uv1)·gate.y·gloptrb)`;
  - `glow = sat(2·gate.x·2·glofade·(dot(G, hsmntl.xyz), dot(G, hsmntm.xyz), dot(G, hsmntn.xyz)))`: ch4
    **without the offset w**;
  - the diffuse dye is sequential.
  - Textures: t0 diffuse, t1 normal, t2 spec, t3 glow, t4 maskA, t5 maskB, t6 perturb (UV1), t7 backlight,
    t8 dyemask.

### Castlemist coverage

| part | covered by |
|---|---|
| 1875310 glow | `_GlowMode 1` (existing) |
| 2665504 | `_GlowMode 1` with `_EmissionMaskUV 3`, `_EmissionMapUV 2`, `_PerturbUV 1`; `_UseDetailMod` (`_DetailModUV 3`); dye baked or `_UseDye` (`_DyeMaskUV 3`) → **covered by existing switches** |
| 2237384 glocol glow | **MISSING**: a `_GlowMode 1` sub-option |
| 2237384 flow-warped body | **MISSING** |
| 1964311 flow on the glow UV | **MISSING** (the same flow helper) |
| 2075813 two pulsing scrolled masks | **MISSING** (1 skin) |
| lit body, dye | as M01 |

Proposed additions (no new texture properties):

1. **`_GlowFlow` (float) and `CM_FlowPhases`.** The flow map is the existing `_FlowTex`, unused on lit
   bodies.

   ```hlsl
   // two-phase flow (GW2 flowspd): returns the two offset UVs and the blend
   void CM_FlowPhases(float2 uv, float gate, out float2 uA, out float2 uB, out float w) {
       float2 f = (CM_TEX(_FlowTex, uv).xy*2 - 1) * gate * 0.15;
       float p0 = frac(_Time.y*_FlowSpd), p1 = frac(_Time.y*_FlowSpd - 0.5);
       uA = uv + f*p1; uB = uv + f*p0; w = abs(2*p0 - 1);
   }
   ```

   - `_FlowWarp 1` (2237384): the colour, dyemask, packed, normal and emission-mask samples become
     `lerp(T(uB), T(uA), w)`, with gate = mask.b. That costs two taps per map. GW2 does the same.
   - `_GlowFlow 1` (1964311): only the emission UV goes through it (gate 1), and it replaces the UV2 scroll.
   - In GW2 space (v down), as mode 1.
2. **`_GlowMode 1` + `_GlowColMode 1` "glocol"** (2237384): `G = glow(g).r; k = pow(G, _GlowPow); glow =
   saturate(2 * m.r * _GloFade * rows4(2*k*_GloCol.rgb))`. New property `_GloCol` (Vector).
3. **2075813 (1 skin): `_GlowMode 3` "pulsed mask pair"**.
   - Mask B is `_MaskTex` (free on lit bodies).
   - Floats `_MskA` (scl, xsp, ysp), `_MskB` and `_GlwRange` (high, low).
   - The pulse uses Time.zw as sin/cos, as the existing rim-glow and volume-decal ports read them (UNPROVEN).
   - ch4 without the offset: `(dot(G,_Dye4R.xyz), dot(G,_Dye4G.xyz), dot(G,_Dye4B.xyz))`.
   - Defer this one.

### Per-material constants

| uniform | Unity | source | examples |
|---|---|---|---|
| gloover, gloptrb, gscrolu, gscrolv, glowsca (exported as `glowsc`: the token name is 6 letters), glowpow, glofade | `_GloOver`, `_EmissionPtrb`, `_GlowScroll`, `_GlowScale`, `_GlowPow`, `_GloFade` | gw2Vectors | 1875310 mat 6: 0, 2, (0.03, 0.8), 1, 2, 1. 2665504: 0, 1, (0.1, 0.75), 1, 4, 0.9. 2237384: 0, 0.02, (-0.05, 0), 0.08, 1, 1 / 0.028, (0.055, 0.014), 0.284, 3 |
| flowspd | `_FlowSpd` (new) | gw2Vectors | 0.5 (2237384, 1964311) |
| glocol | `_GloCol` (new) | gw2Vectors | (1, 0, 0, 1) |
| mskascl…mskbysp, glwhigh, glwlow (2075813) | new | gw2Vectors | 1, -0.03, 0.03; 0.3, 0.01, -0.05; 0.3, 0.29 |
| hsmntl/m/n | `_Dye4R/G/B` | dye rows | |
| envcp, blint | lit | gw2Vectors | 2665504 envcp w 0.5 |

### UNPROVEN

- The flow-phase direction and v sign in Unity UVs. 0.15 is a literal in the shader.
- `glowsc` versus `glowsca`: the records decode the constant token as "glowsc", while the bgfx uniform is
  "glowsca". The importer must map one to the other (the token name is truncated, UNPROVEN as the same value).
- Whether the export routes 2665504's slot 4 (mask, UV3) correctly. Its roles say "normal @uv3".

## M04 flow glow (flowspd)

Representative **2069558** (ps 57 / vs 0, 206 instr). Members: 2069558, 1876826, 2069557, 2329403, 2127968,
2191779, 1964491. Kind mesh; opaque except 2069557 (transparent, renderState 1099617947648, AlphaRef). Skins:
7 + 1 + 1 + 3 + 1 + 5 + 1 = **19**. Two sub-forms: **M04a** flow-mapped surface + dyed glow (2069558, 1876826,
2069557, 2329403, 2127968) and **M04b** parallax-flow crystal (2191779, 1964491).

Textures (2069558; all at UV0):

| slot | role |
|---|---|
| t0 | diffuse (a: coverage + gloss) |
| t1 | normal (RG) |
| t2 | specular (rgb; no exponent: speccp.w) |
| t3 | perturb (RG) |
| t4 | glow (rgb) |
| t5 | backlight (.g) |
| t6 | flow (RG) |
| t7 | mask (r = glow gate, g = glow-perturb gate) |
| t8 | dyemask |
| t13 / t14 / t15 | engine |

Uniforms (cb0): engine 0-9 incl. **Time 3**; hsmnt per output row (R a,d,g,l 12,14,15,16; G 17-20; B 21-24);
**flowspd 13, gloptrb 25, glofade 26, rimcp 27, speccp 28, envcp 29, blint 30**.

### What it computes (M04a, 2069558)

```hlsl
// two-phase flow map on the SURFACE (diffuse, normal, specular)
float2 f  = (t6(uv0).xy*2-1) * 0.15;
float  p0 = frac(Time*flowspd.x - 0.5), p1 = frac(Time*flowspd.x), w = abs(2*p1 - 1);
#define FLOW(T) lerp(T(uv0 + f*p1), T(uv0 + f*p0), w)
float4 D = FLOW(t0);  clip(saturate(2*D.a) - 0.5);
float3 S = FLOW(t2).rgb * speccp.rgb;               // spec colour = map x speccp; exponent speccp.w
float3 N = normalize(TBN(FLOW(t1n)));               // the two normals lerped the same way
float3 C = dyeAvg(D.rgb, t8(uv0));                  // averaged dye
float  gl = saturate(2*D.a - 1);
float4 L = LightBuffer*LightBuffer.y;
float3 lit = lerp(C*L.rgb, (cube(R)/a)^2*envcp.rgb, gl*envcp.w) + (sh*S + S)*shSunColor.rgb*shSunColor.rgb*L.a;
lit += rimcp.rgb*shSunColor.rgb*shSunColor.w*pow(1-saturate(dot(N,V)), rimcp.w);   // ungated rim
// the glow: perturbed (scrolling 1 UV/s), gated, dyed with CHANNEL 4 on its full RGB
float2 p  = (t3(uv0 + Time).xy*2-1) * t7(uv0).g;
float3 G  = t4(uv0 + p*gloptrb.x).rgb;
lit += 2*glofade.x * rows4(G) * t7(uv0).r;          // rows4(G) = (hsmntl·(G,1), hsmntm·(G,1), hsmntn·(G,1))
// + engine ambient / backlight / highlight 0.5 pow(N.H, speccp.w) BacklightColor speccp.rgb shSunColor blint bl
```

### Members

- **1876826** (1 skin): the roles swap: the *perturb* (t3 at uv0 + 0.1 Time, x mask(t7).r, x gloptrb) moves
  the surface UV; the *flow* (two-phase, flowspd) moves the **glow t4 and a glow dyemask t8**; the glow is dyed
  ch3 by K.r then ch4 by K.g (sequential), x `0.35 + 0.1((Time.z+1)/2 + (Time.w+1)/2)` (a slow pulse; Time.zw
  UNPROVEN as sin/cos), x 2 x glofade x 2.
- **2069557** (1 skin, transparent; ps 1 / vs 8): 2069558 with the shader lighting itself (shRed/Green/Blue SH +
  shSun, no light buffer), and alpha `saturate(1 - |N.V|·fresnel.x) · opacity.x · smooth(soft depth / depfade)`,
  discard below AlphaRef.
- **2329403** (3 skins), **2127968** (1; ps 105): flow-mapped diffuse/normal/specular as 2069558, the glow as
  1947434 (perturb t6 at UV1 x sat(mask.g + gloover), gate sat(mask.r + gloover), rows4(G) x 2 glofade); a
  **metal spec model**: `S' = S + spcblnd·(2·C·S - S)` (spec tinted by the albedo), spec `(S'(sh+1) + specmin)·spcamt·2`,
  exponent S.a·spcpow; reflection `lerp(E·envcp, E·C + reflclr(C - E·C), refblnd)` at amount
  `gl·reflamt + specmin`; rim `(lerp(gl, C, rimcol.x) + gl)·2·rimcp.rgb·pow(1-N.V, rimcp.w)`. The env normal is
  lerped vertex→mapped by envcp.w.
- **2191779** (5 skins), **1964491** (1; ps 92) = **M04b**: the diffuse is sampled twice through tangent-space
  view parallax (`uv - Vt·pardisb` and `uv - Vt·pardist`), each two-phase flow-mapped (flowspd 0 on 2191779:
  static), multiplied together (`D·D'`); the specular t2 the same; averaged dye on 2D; a translucency
  `saturate(2·2D.r·ssstint)`-tinted back-scatter by the sun direction; env with envptrb normal perturb and
  envcp tint (amount gl·envcp.w); rim `(E·gl·envcp.w + rimcp.rgb)·pow(1-N.V, rimcp.w)`; highlight speccp. No
  glow.

### Castlemist coverage

| part | covered by | notes |
|---|---|---|
| diffuse, cut, normal, averaged dye | `_MainTex`, `_AlphaTest`, `_UseNormalMap`, `_UseDye` | |
| **two-phase flow map on diffuse/normal/spec** | **MISSING** | `_UseSurfFlow` (below); `_FlowTex` reused |
| spec x speccp | `_SpecularTint` = speccp.rgb (approx.) | exponent → smoothness (UNPROVEN mapping) |
| reflection gl x envcp.w, tint envcp | `_ReflectionTint`, `_ReflectionStrength` | |
| rim | `_UseRim` | |
| glow: perturbed (scrolled), mask.g-gated perturb, mask.r gate | emission block: `_EmissionMap` glow, `_EmissionMask` mask (R), `_PerturbTex` perturb + `_PerturbScroll (1,1)`, `_EmissionPtrb` gloptrb | the perturb x mask.**g** gate exists only in `_GlowMode 1` |
| glow colour = **rows4(G) x 2 glofade** | **MISSING** | `_GlowMode 2` (below); shared with M09 and 2329403 |
| 1876826 flow on the glow + ch3/ch4 glow dye + pulse | **MISSING** | 1 skin: `_GlowMode 2` + `_SurfFlowTarget 1` (flow the emission UV), pulse not ported |
| 2069557 fresnel-faded transparent | `_UseRamp`-like alpha? no: **MISSING** small | `_AlphaFresnel` = saturate(1 - |N.V| fresnel.x) x opacity (0 textures); soft fade = `_SoftFade` |
| metal model (2329403, 2127968) | lit path, `_Metallic` ≈ refblnd x gloss, `_SpecularTint` | approximation, UNPROVEN |
| M04b view parallax x2 on the diffuse | **MISSING** | `_UseParallaxMul` (below) |

**Proposed (no new textures):**

```hlsl
// _UseSurfFlow 1 (GW2 2069558 / 2329403 / 2191779): _FlowTex at _MainTexUV, _SurfFlowSpeed = flowspd.x
float2 f  = (CM_TEX(_FlowTex, uv).xy*2-1) * 0.15;
float  p1 = frac(_Time.y*_SurfFlowSpeed), p0 = frac(_Time.y*_SurfFlowSpeed - 0.5), w = abs(2*p1 - 1);
// every map on that UV (base, normal, packed) = lerp(T(uv + f*p1), T(uv + f*p0), w)   (3 extra taps of each)

// _GlowMode 2 (GW2 2069558 / 1947434 / 2329403 glow): in the emission block
float2 p = CM_Perturb(uv) * saturate(m.g + _GloOver) * _EmissionPtrb;      // m = _EmissionMask at its UV
half3 G  = CM_TEX(_EmissionMap, euv + p).rgb;                              // gamma
half3 e  = CM_DyeRows(G, _Dye4R, _Dye4G, _Dye4B) * 2 * _GloFade * saturate(m.r + _GloOver);
emission += e * _EmissionStrength;                                          // to linear in a linear project

// _UseParallaxMul 1 (M04b): D = T(uv - viewTS*_ParDistB) * T(uv - viewTS*_ParDist), each optionally surf-flowed
```

### Per-material constants (gw2Vectors)

| uniform | → | examples (2069558 / 2191779 / 2329403) |
|---|---|---|
| flowspd.x | `_SurfFlowSpeed` (new) | 0.444, 0.0, 0.25 |
| gloptrb.x | `_EmissionPtrb` | 0.005, 0.0 |
| glofade.x | `_GloFade` | 1.0, 0.0 (2329403: glow off) |
| gloover (2329403) | `_GloOver` | 0 |
| speccp | `_SpecularTint` rgb / exponent w | (0.110,0.110,0.102,32), (1,1,1,64) |
| envcp | `_ReflectionTint` rgb / `_ReflectionStrength` w | (0.348..,1), (1,1,1,0.35) |
| rimcp | `_RimColor` / `_RimPower` | (0.348,0.348,0.348,2), (0.75,0.75,0.75,4) |
| pardist / pardisb (M04b) | `_ParDist` / `_ParDistB` (new) | 0.1 / 0.3; -0.1 / 0.3 |
| ssstint (M04b) | `_SssColor` | (0.75,0.75,0.75), (0.908,0.922,0.615) |
| specmin, spcblnd, spcamt, spcpow, reflclr, refblnd, reflamt, rimcol (ps 105) | approximations only | (0.3, 0.5, 4, 512, 0.3, 1, 1.2, 1) |
| fresnel, opacity, depfade (2069557) | `_AlphaFresnel` (new), `_AlphaScale`, `_DepDist` | 1, 1, 1 |
| hsmntl/m/n | `_Dye4R/G/B` (glow) | dye rows |

### UNPROVEN

- the 0.15 flow scale and phase convention against the game's motion; GW2 `Time` = `_Time.y`.
- speccp.w → Unity smoothness; the ps 105 metal model → Unity metallic.
- 1876826's pulse (Time.zw).

## M05 rim + subsurface (rimcp ssscol)

Representative **2123481** (ps 78 / vs 0, 177 instr). Members: 2123481, 3365873 (2329310 moved to M06: it is the
fresnel-decal shader). Kind mesh, opaque (renderState 0, alpha-test prepass). Skins: 100 + 8 = **108**.

Textures (2123481; VS: `v0.xy = TexTransform1(UV1)`, `v0.zw = TexTransform0(UV0)`; no texTransforms on these
models, so raw UVs):

| slot | role | UV |
|---|---|---|
| t0 | diffuse (a: coverage + glow/gloss) | UV0 |
| t1 | normal (RG) | UV0 |
| t2 | specular (rgb colour, a = exponent / 128) | UV0 |
| t3 | backlight (.g) | UV0 |
| t4 | dyemask | **UV1** |
| t5 | modtwox | **UV1** |
| t13 / t14 / t15 | env cube / light buffer / VSM shadow (engine) | |

Uniforms (cb0): LightBuffer 0, StencilId 1, ScreenDims 2, WorldToShadowD 3, **shSun 4** (engine: a sun
direction xyz + w, UNPROVEN), shSunColor 5, shSunData 6, BacklightColor 7, BacklightDirection 8, TexelOffset 9;
hsmnt grouped per output row: R rows a,d,g,l 12-15, G rows b,e,h,m 16-19, B rows c,f,i,n 20-23; **rimcp 24,
ssscol 25, blint 26**.

### What it computes

```hlsl
float4 D = t0(uv0);
clip(saturate(2*D.a) - 0.5);                         // cut at a = 0.25
float4 K = t4(uv1); float s = dot(K,1);
float3 d = float3(dot(rowsR·(D.rgb,1), K/s), dot(rowsG·(D.rgb,1), K/s), dot(rowsB·(D.rgb,1), K/s));
float3 C = lerp(d, D.rgb, 1 - min(s,1));             // AVERAGED dye (CM_Dye form)
float  gl = saturate(2*D.a - 1);                     // "gloss" = alpha above one half
C = 2 * C * t5(uv1).rgb;                             // modtwox at UV1, after the dye
float sh = max(VSM(t15), 0.5);                        // engine shadow, floored at 0.5
float3 N = TBN(t1.xy*2-1), V = view;
float wrap = sq(0.5*dot(float4(N,1), shSun) + 0.5);  // half-Lambert-squared on the engine sun vector
float3 sss = 2*C*ssscol.rgb * wrap * sq(1 - saturate(dot(N,V))) * sh;   // grazing-angle subsurface
float4 L = LightBuffer(screen) * LightBuffer.y;
float3 lit = C*L.rgb + sss;
float4 S = t2(uv0);
lit += 2*S.rgb*shSunColor.rgb * L.a;
float3 rim = saturate(1 - lum(S.rgb)) * rimcp.rgb * sh * shSunColor.rgb * shSunColor.w
           * pow(1 - saturate(dot(N,V)), rimcp.w);  // rim, gated by (1 - specular luminance)
lit += rim;
lit += gl * C;                                        // alpha > 0.5: the dyed colour added UNLIT (self-illumination)
float k = 0.65 + 0.35*gl;
float3 I = cube(N, mip 6 - 3*nearf).rgb * 0.8;
float3 amb = lerp(C*I*k, I*k, 0.25) * blint.x * t3(uv0).g;
col = BacklightColor*saturate(dot(N,BacklightDirection))*amb + lit
    + 0.5*pow(max(dot(N, normalize(V+BacklightDirection)),1e-4), max(S.a*128, 2)) * BacklightColor
      * S.rgb*shSunColor.rgb*blint.x*t3(uv0).g;
out.rgb = col*(1-fog.w) + fog.rgb;
```

No environment reflection term (no envcp) in this variant: the alpha-above-half "gloss" is spent on the
`gl * C` self-illumination instead. UNPROVEN that this is meant as a glow (it is literal in the DXBC).

### Members

- **3365873** (ps 78, 8 skins; textures + t6 fur (UV1), t7 dither (screen), t8 gradient (**UV2**)): identical
  lighting, dye, mod, sss and rim. Only the alpha test differs: a **dithered fur cut**
  ```hlsl
  float a = saturate(2*D.a) * (t6(uv1).r < t8(uv2).r ? 0 : 1);   // fur strand vs gradient (length) test
  clip((a > t7(pixelPos + TexelOffset).r * 0.996) ? 1 : -1);     // ordered-dither threshold (t7 sampled
                                                                 // at raw pixel coords, unnormalised)
  ```
  Constants are rimcp (0,0,0,10) / ssscol (1,1,1,0) on the fur materials (rim and sss off), (0.41,0.41,0.41,4) /
  (0.24,0.24,0.24,1) on the body.

### Castlemist coverage

| part | covered by | notes |
|---|---|---|
| diffuse + cut at 0.25 | `_MainTex`, `_AlphaTest` `_Cutoff` 0.25 (export preset) | the export cuts on raw alpha; GW2 cuts on saturate(2a) at 0.5 = a 0.25: same |
| averaged dye (dyemask UV1) | `_UseDye`, `_DyeMaskUV 1`, `_Dye1-4R/G/B` | CM_Dye is this exact averaged form; or keep the export's baked BaseColor (dyes baked) |
| modtwox at UV1 | `_UseDetailMod`, `_DetailModUV 1` | GW2 applies it after the dye; Castlemist's colour block applies mod inside CM_Colour, i.e. **before** CM_Dye. With the baked BaseColor it does not matter; with `_UseDye` the dye rows see 2·mod·D instead of D (UNPROVEN size of the difference) |
| normal map | `_UseNormalMap` | |
| specular colour + exponent | lit path (Unity BRDF) | Castlemist has no legacy-spec (rgb colour, a = exponent/128) lobe: stood in by the Unity BRDF, as for 2069382 |
| rim | `_UseRim` (`_RimColor` = rimcp.rgb, `_RimPower` = rimcp.w) | **gate missing**: GW2 multiplies by saturate(1 - lum(spec.rgb)) and the shadow. Proposed: `_RimUseMask` mode 2 = "1 - luminance of `_PackedMap`/spec map" (0 textures; or accept ungated) |
| sss wrap term | **MISSING** | new option `_UseSss` (below) |
| alpha>0.5 self-illumination | **MISSING** | new option `_SelfIllumAlpha` (below) |
| fur dither cut (3365873) | **MISSING** | new `_CutoutMode 1` (below) |
| env cube / light buffer / VSM / backlight | Unity lighting, probes, shadows | as the worked example's engine table |

**Proposed new mesh options (GW2.shader, no new textures):**

```hlsl
// _UseSss 1 (GW2 mount "ssscol" grazing subsurface; 2123481 / 1750285 forms):
//   _SssColor = ssscol.rgb; _SssAlbedo 1 = x 2 albedo (M05), 0 = plain (M06)
float wrap = sq(0.5*dot(N, _WorldSpaceLightPos0.xyz) + 0.5);          // shSun stand-in: main light, w = 0 (UNPROVEN)
float3 sss = _SssColor.rgb * (_SssAlbedo > 0.5 ? 2*albedo : 1) * wrap * sq(1 - saturate(dot(N,V))) * shadowAtten;
c.rgb += sss * _LightColor0.rgb;                                    // GW2 has no light colour here; UNPROVEN scaling

// _SelfIllumAlpha 1: emission += albedo * saturate(2*baseAlpha - 1)   (needs the raw base alpha, which the
//   alpha test keeps in s.baseAlpha)

// _CutoutMode 1 (3365873 fur): discard where _CutoutTex.r(at _CutoutUV) < _MaskTex.r(at _MaskUV)
//   (fur at UV1 in _CutoutTex, gradient at UV2 in _MaskTex), then a screen-space dither of saturate(2a):
//   clip(saturate(2*a) - CM_Bayer4x4(screenPos))   // the engine dither texture is not exported: a Bayer matrix stands in
```

### Per-material constants (materials.json gw2Vectors)

| uniform | → | 2123481 examples |
|---|---|---|
| rimcp | `_RimColor` rgb, `_RimPower` w | (0.106,0.106,0.110,4), (0.353,0.353,0.353,4) |
| ssscol | `_SssColor` | (0.514,0.443,0.443,1), (0.608,0.475,0.475,1) |
| blint | ambient scale x (no Castlemist equivalent; Unity's ambient) | 0.167, 1.3 |
| hsmnt* | `_Dye1-4R/G/B` from the skin's dyes (`dye_shader_rows`); materials.json has identity rows | |

### UNPROVEN

- shSun's meaning (sun direction + offset) and its main-light stand-in.
- `gl * C` as intended self-illumination.
- the dither texture's addressing (unnormalised pixel coords) and the Bayer stand-in.
- mod-before-dye order difference when `_UseDye` is used instead of the baked BaseColor.

## M06 decal + env fresnel (envcol envptrb frespow)

Representative **1750285** (ps 76 / vs 0, 191 instr). Members: 1750285, 2069541, 2419175, 2156028, 2056412,
**+ 2329310** (moved here from M05). Kind mesh, opaque (renderState 0, alpha-test prepass). Skins:
41 + 27 + 2 + 5 + 1 + 1 = **77**.

Textures (1750285; VS: `v0.xy = TexTransform0(UV0)`, `v0.zw = TexTransform1(UV1)`):

| slot | role | UV |
|---|---|---|
| t0 | diffuse (a: coverage + gloss) | UV0 |
| t1 | decal (rgb colour, a coverage) | **UV1** |
| t2 | normal (RG) | UV0 |
| t3 | specular (rgb, a = exponent / 256 here) | UV0 |
| t4 | backlight (.g) | UV0 |
| t5 | dyemask | UV0 |
| t13 / t14 / t15 | engine env cube / light buffer / VSM | |

Uniforms (cb0): engine 0-9 (shSun 4), **frespow 12**, hsmnt per channel (a,b,c = ch1 13-15, d,e,f 16-18,
g,h,i 19-21, l,m,n 22-24), **rimcp 25, envptrb 26, envcol 27, ssscol 28, blint 29**.

### What it computes

```hlsl
float4 D = t0(uv0); clip(saturate(2*D.a) - 0.5);
float3 N = TBN(t2.xy*2-1), V = view;
float  fr = max(1 - 1.7*pow(abs(dot(N,V)), frespow.x), 0);   // grazing-angle weight
float4 Dc = t1(uv1);
float3 c  = lerp(D.rgb, Dc.rgb, saturate(fr + Dc.a));        // the DECAL colour at its coverage AND at grazing angles
float  gl = saturate(2*D.a - 1);
float4 K = t5(uv0);                                          // SEQUENTIAL dye (the fur's chain)
float3 c1 = lerp(c, rows1(c), K.r); float3 c2 = lerp(c1, rows2(c), K.g);
float3 c3 = lerp(c2, rows3(c2), K.b); float3 C = lerp(c3, rows4(c2), K.a);
float sh = max(VSM(t15), 0.5);
float3 sss = ssscol.rgb * sq(0.5*dot(float4(N,1),shSun)+0.5) * sq(1-saturate(dot(N,V))) * sh;   // no albedo
float4 L = LightBuffer*LightBuffer.y;
float3 lit = C*L.rgb + sss;
float3 Ne = lerp(Nvertex, N, envptrb.x);                     // env normal perturb
float3 E  = (cube(reflect(-V,Ne), mip = max(1 - nearf*gl,0)*4).rgb / a)^2 * envcol.rgb;
lit = lerp(lit, E, gl * envptrb.x);                          // reflection: amount gloss x envptrb.x
float4 S = t3(uv0);
lit += 2*S.rgb*shSunColor.rgb*L.a;
lit += saturate(1-lum(S.rgb))*rimcp.rgb*sh*shSunColor.rgb*shSunColor.w*pow(1-saturate(dot(N,V)), rimcp.w);
amb = lerp(C*I*k, I*k, 0.25)*blint.x*t4(uv0).g;   k = 0.65+0.35*gl     // as 1875310
col = BacklightColor*saturate(dot(N,BacklightDirection))*amb + lit
    + 0.5*pow(N.H, max(S.a*256,1))*BacklightColor*S.rgb*shSunColor.rgb*blint.x*t4(uv0).g;
```

**The essence:** a lit dyed body whose second ("decal") colour, at UV1, takes over both where the decal's
alpha says and at grazing angles (a fresnel sheen of the decal colour), dyed together with the body; a tinted
gloss reflection; the grazing subsurface tint; the spec-gated rim.

### Members

- **2069541** (27 skins): identical, but the **averaged** dye (hsmnt grouped per output row, cb0 12, 14-24;
  frespow at 13). Same constants set.
- **2419175** (2 skins; ps 78): + modtwox t3 at UV1 applied after the dye (x 2); decal moved to t6 (UV1); rim
  **not** gated by spec luminance nor shadow (`rimcp.rgb*shSunColor.rgb*shSunColor.w*pow`); averaged dye.
- **2156028** (5 skins; + t6 subsurface UV0, t7 ramp, t8 mask UV1, `voffset`): before the decal, a **view
  ramp**: `c = lerp(D.rgb, ramp(t7, (dot(N,V), t8(uv1).r + voffset)).rgb, t8(uv1).g)`; and a back-scatter
  term `sat(C*SS + sh) * C*SS * saturate(0.5*((dot(N,V)+1)/2)*(dot(N,L)+1)) * shSunColor` with SS = t6(uv0)
  (the M09 translucency form, below). Sequential dye.
- **2056412** (1 skin; + t6 fademask, t7 fademaskflow, Time, TimeOfDay, timespd, fadeflw): a **night-time
  reveal**: k = smooth01(saturate((1 - TimeOfDay - timespd.x)/(1 - timespd.x))); a triplanar world-space
  pattern (t6, flowed by t7 x fadeflw, scrolled by Time) is stepped by k into a glow coloured
  `rows1((0.647,0.165,0.165) x step)` (dye channel 1) and also eats into the alpha-test. Rest as 1750285.
- **2329310** (1 skin): the fresnel decal (t6 at UV1) and averaged dye; `envcr` replaces envptrb/envcol
  (reflection tint envcr.rgb, amount gl x envcr.w, no env normal perturb); subsurface map t3 x ssscol; **no rim**.

### Castlemist coverage

| part | covered by | notes |
|---|---|---|
| diffuse, cut 0.25 | `_MainTex`, `_AlphaTest` | |
| decal over diffuse by coverage | `_UseInterior` `_InteriorMode 2` (`_InteriorTex` at `_InteriorUV 1`) | mode 2 is lerp(c, layer, layer.a x w) |
| + the fresnel term on the decal | **MISSING** | `_InteriorMode 4` (below) |
| sequential dye (1750285, 2156028, 2056412) | **MISSING** mode | `_DyeMode 1` (below); averaged (2069541, 2419175, 2329310) = `_UseDye` as is. Or keep the export's baked BaseColor: but the bake does not see the decal, which GW2 dyes after the mix, so `_UseDye` with the undyed diffuse is needed for the decal to dye |
| modtwox (2419175) | `_UseDetailMod`, `_DetailModUV 1` | order vs dye as M05 |
| reflection gl x envptrb.x, tint envcol | lit path: `_ReflectionTint` = envcol, `_ReflectionStrength` = envptrb.x, reflection mask = gloss | the env-normal perturb (lerp vertex→mapped normal by envptrb.x) not ported (UNPROVEN visible) |
| sss | **MISSING**: `_UseSss` (M05) with `_SssAlbedo 0` | |
| rim (spec-luminance gated) | `_UseRim` + proposed gate (M05) | 2419175 ungated |
| view ramp (2156028) | partly: `_UseTar`'s ramp idea (`_TarRamp` u = N.V, v = mask + voffset) is lit-additive, not a colour lerp | new `_InteriorMode 5` "ramp layer" (below), reusing `_TarRamp`, `_TarMask` |
| back-scatter subsurface (2156028) | **MISSING** | `_UseSss` mode 2 (M09) |
| night reveal (2056412) | **MISSING** | 1 skin: not proposed; leave as the base look |

**Proposed (no new textures):**

```hlsl
// _InteriorMode 4 "fresnel decal" (GW2 1750285 family): the decal at its UV, no parallax (_ParDist 0)
float fr = max(1 - 1.7*pow(abs(ndv), _DecalFresPow), 0);    // ndv = dot(N mapped, V); _DecalFresPow = frespow.x
c.rgb = lerp(c.rgb, interior.rgb, saturate(fr + interior.a));

// _InteriorMode 5 "ramp layer" (2156028): r = _TarRamp at (dot(N,V), _TarMask.r(_TarMaskUV) + _TarVOffset);
c.rgb = lerp(c.rgb, r.rgb, _TarMask.g)                       // before mode-4's decal (two layers: needs both
                                                             // modes at once: a separate float _UseRampLayer is cleaner)

// _DyeMode 1 "sequential" (1750285, 1875310, 1947434): K = dyemask;
c1 = lerp(c, rows1(c), K.r); c2 = lerp(c1, rows2(c), K.g); c3 = lerp(c2, rows3(c2), K.b); C = lerp(c3, rows4(c2), K.a);
```

### Per-material constants (gw2Vectors)

| uniform | → | examples (1750285 / 2069541) |
|---|---|---|
| frespow.x | `_DecalFresPow` (new float) | 1.0, 0.56 |
| envptrb.x | `_ReflectionStrength` | 0.6, 0.3, 1.0 |
| envcol.rgb | `_ReflectionTint` | (0.953,0.796,0.702), (0.517,0.418,0.334) |
| rimcp | `_RimColor` / `_RimPower` | (0.463,0.455,0.494,30), (0.259,0.259,0.259,4) |
| ssscol | `_SssColor` | (0.337,0.337,0.616), (0.294,0.294,0.298) |
| voffset (2156028) | `_TarVOffset` | 0 |
| envcr (2329310) | `_ReflectionTint` rgb, `_ReflectionStrength` w | (1,1,1,1) |
| blint.x | none (Unity ambient) | 1.3, 0.4, 0.2 |
| hsmnt* | `_Dye1-4R/G/B` from dye rows | identity in materials.json |

### UNPROVEN

- that the decal-at-grazing-angle reads as a sheen in game (only the formula is read).
- the env-normal perturb's visibility; the sss stand-in for shSun.
- 2056412's TimeOfDay semantics (1 = day assumed).

## M07 Fur (parallax-marched fur layer, not shells)

Representative **2179689** (ps 96 / vs 3, 285 instr). Members: 2179689 (23 skins), 2237342 (ps 2 / vs 6, 321 instr, 22 skins). Kind mesh, **45 skins**. renderState 0: opaque, alpha-test prepass (cut at diffuse a = 0.25).

Note on the name: there are no shells. GW2 marches a fur height map 8 steps along the tangent-space view vector in one pass (relief / parallax mapping), then colours by the height reached.

VS 3: `v0.xy = TexTransform1(UV1)`, `v0.zw = TexTransform0(UV0)`; `v1.x` = camera distance; `v1.yzw` = the view vector in tangent space (T.V, B.V, N.V), normalised; v2..v4 = TBN rows (.w = view vector), v5 = shadow coords, v6 = fog.

Textures (2179689 mat 3 of model 2179730; GW2 token roles):

| slot | role | UV |
|---|---|---|
| t0 | diffuse (a: coverage, gloss, self-lit) | UV0, and the marched UV |
| t1 | normal (xy, z rebuilt) | marched UV |
| t2 | specular (rgb colour, a exponent/128) | UV0 and marched UV |
| t3 | backlight (.g) | UV0 |
| t4 | dyemask (averaged dye) | marched UV |
| t5 | modtwox | UV1 |
| t6 | fur (R = height) | UV0 x density, marched |
| t7 | furmask (R = where the fur is, x length) | UV0 |
| t8 / t9 (2237342 only) | glowmask / sssmask | UV0 |
| t13 / t14 / t15 | env cube / light buffer / shadow (engine) | |

Uniforms (cb0, 2179689): LightBuffer 0, StencilId 1, ScreenDims 2, WorldToShadowD 3, shSun 4 (sun direction), shSunColor 5, shSunData 6, BacklightColor 7, BacklightDirection 8, TexelOffset 9; dye rows grouped per output row: R rows 12, 23, 24, 25 (a, d, g, l = ch1-4), G rows 26-29 (b, e, h, m), B rows 30-33 (c, f, i, n); density 13, lengtha 14, furlow 15, furhigh 16, balance 17, stepmin 18, stepmax 19, furrmbs 20, furrmpw 21, rimtint 22, rimcp 34, spcblnc 35, spstpmn 36, spstpmx 37, ssscol 38, blint 39. 2237342: the same up to 33, then fadeglo 34, rimcp 35, spcblnc 36, spstpmn 37, spstpmx 38, envcp 39, ssscol 40, blint 41.

What it computes (2179689):

```hlsl
// --- relief march of the fur height ---
float2 g  = uv0 * density;                       // fur UV
float  m  = t7(uv0).r;                           // furmask
float  k  = m * lengtha * 0.1;
[unroll] for (i = 0; i < 8; i++) g += (t6(g).r - 0.5) * k * viewTS.xy;   // viewTS = v1.yz
float  h  = abs(t6(g).r);                        // final height
float2 gd = g / density;                         // back in UV0 space: the parallax-offset UV
float  y  = smoothstep01(saturate((pow(h, balance) - stepmin) / (stepmax - stepmin)));
float  s  = smoothstep01(saturate((pow(h, spcblnc) - spstpmn) / (spstpmx - spstpmn)));

// --- fur colour ---
float4 D  = t0(gd);
float4 F  = float4(2 * D.rgb * lerp(furlow.rgb, furhigh.rgb, y), lerp(D.a, furhigh.w, y));
float3 n  = float3(t1(gd).xy*2-1, z rebuilt);                       // tangent-space normal
float  r  = furrmbs + (1 - furrmbs) * pow(1 - saturate(dot(n, viewTS)), furrmpw);   // fur rim
float3 T  = 1 + r * (4 * r * pow(h, balance) * rimtint.rgb - 1);
F.rgb     = F.rgb * (F.rgb * T);                 // NOTE: the fur colour is squared here (as read)
float4 C0 = lerp(t0(uv0), F, m);                 // the unmarched diffuse outside the furmask
clip(saturate(2*C0.a) - 0.5);
float4 S  = lerp(t2(uv0), float4(2 * s * t2(gd).rgb, t2(gd).a), m);   // spec stepped by the height

// --- dye (averaged, the CM_Dye form) at the marched UV ---
float4 K = t4(gd);  float3 C = lerp(dyeAvg(C0.rgb, K), C0.rgb, 1 - min(dot(K,1), 1));
float gloss = saturate(2*C0.a - 1);
C *= 2 * t5(uv1).rgb;                            // modtwox, UV1

// --- lighting (the engine lit core as 1875310, plus extra terms) ---
float3 sss = 2 * C * ssscol.rgb * pow(dot(N, shSun.xyz)*0.5 + 0.5, 2) * pow(1 - saturate(N.V), 2) * shadow;
float3 rim = saturate(1 - lum(S.rgb)) * rimcp.rgb * max(shadow, 0.5) * shSunColor.rgb * shSunColor.w
             * pow(1 - saturate(N.V), rimcp.w);
float3 lit = C * LightBuffer.rgb + sss + 2 * S.rgb * shSunColor.rgb * LightBuffer.a + rim
           + gloss * C;                          // unlit self-illumination where diffuse a > 0.5
// + the engine's cube ambient x blint x backlight.g, the backlight N.L term and 0.5 pow(N.H, S.a*128) spec
```

**The essence:** a parallax "fur" layer. The fur height map, tiled `density` times, is marched 8 steps along the view (depth `lengtha x 0.1 x furmask`). The height reached picks `lerp(furlow, furhigh)` (x2 on the diffuse, stepped by `balance / stepmin / stepmax`), lifts the specular (stepped by `spcblnc / spstpmn / spstpmx`) and drives a view rim tinted by `rimtint`. Outside the furmask it is the plain dyed diffuse.

Members:
- **2237342** (ps 2): the same march and fur colour. Differences: (1) the mod x2 is applied **before** the dye (dye of `2 C mod`); (2) the subsurface is x `sssmask(uv0).rgb` (t9); (3) an env reflection `lerp(lit, (cube(R)/a)^2 * envcp.rgb, gloss * envcp.w)` (mip 4(1 - nearf gloss)); (4) the `gloss * C` self-lit term becomes a glow: `G = t8(uv0).rgb` (glowmask), dyed averaged, `glow = 2 * fadeglo.x * saturate(G.r * dyeAvg(G) + C * gloss)`.

Castlemist coverage:

| part | switch |
|---|---|
| diffuse, alpha test 0.25 | `_MainTex`, `_AlphaTest`, `_Cutoff` 0.25 |
| normal | `_UseNormalMap` (but read at the marched UV: MISSING offset) |
| mod x2 at UV1 | `_UseDetailMod`, `_DetailModUV` 1 |
| averaged dye | `_UseDye` (CM_Dye averaged); the export bakes the dye, so it is only needed for an undyed base |
| legacy spec / env (envcp) | the lit path with the legacy-spec convention (as M01) |
| rim (rimcp) | `_UseRim` (`_RimColor` = rimcp.rgb, `_RimPower` = rimcp.w); its `x (1 - lum spec)` factor MISSING (minor) |
| self-lit `gloss x C`; 2237342's glow | emission block (`_EmissionMap` = glowmask, `_EmissionStrength` = 2 fadeglo) covers the glowmask; the `+ C x gloss` part MISSING (no switch uses the diffuse alpha as an emission gate) |
| subsurface (ssscol) | MISSING (the subsurface wrap term proposed for M05) |
| **fur march** | MISSING |

Proposed new mode **`_UseFur` ("GW2 fur parallax")**, in the colour block before every sample that uses the base UV. **0 new textures**: the fur height reuses `_OffsetTex`, the furmask reuses `_MaskTex` (neither block is used by these materials).

```hlsl
// props: _FurDensity, _FurLength (lengtha), _FurLow, _FurHigh (rgba), _FurBalance (balance, stepmin, stepmax),
//        _FurRim (furrmbs, furrmpw), _FurRimTint, _FurSpec (spcblnc, spstpmn, spstpmx)
float3 vT = normalize(viewDirTangent);          // GW2 v down: flip vT.y in Unity's UV space (UNPROVEN sign)
float  m  = SAMPLE(_MaskTex, uv0).r;
float2 g  = uv0 * _FurDensity;  float k = m * _FurLength * 0.1;
[unroll] for (int i = 0; i < 8; i++) g += (SAMPLE(_OffsetTex, g).r - 0.5) * k * vT.xy;
float  h  = abs(SAMPLE(_OffsetTex, g).r);  float2 gd = g / _FurDensity;
float  y  = smoothstep01(saturate((pow(h,_FurBalance.x) - _FurBalance.y) / (_FurBalance.z - _FurBalance.y)));
float4 D  = SAMPLE(_MainTex, gd);
float4 F  = float4(2*D.rgb*lerp(_FurLow.rgb,_FurHigh.rgb,y), lerp(D.a,_FurHigh.a,y));
float3 nT = UnpackNormal(SAMPLE(_BumpMap, gd));
float  r  = _FurRim.x + (1-_FurRim.x) * pow(1 - saturate(dot(nT, vT)), _FurRim.y);
F.rgb    *= F.rgb * (1 + r * (4 * r * pow(h,_FurBalance.x) * _FurRimTint.rgb - 1));
base      = lerp(SAMPLE(_MainTex, uv0), F, m);  // normal, dye mask and packed/spec read at lerp(uv0, gd, m)
specMask *= lerp(1, 2*smoothstep01(saturate((pow(h,_FurSpec.x)-_FurSpec.y)/(_FurSpec.z-_FurSpec.y))), m);
```

Plus two small shared options: **`_SelfLitAlpha`** (emission += `saturate(2a - 1) x albedo x _SelfLitStrength`: GW2's `gloss x C`; 1 for 2179689, `2 fadeglo` for 2237342, together with the dyed glowmask in `_EmissionMap`) and the **subsurface wrap** term (M05). Cost: 9 taps of `_OffsetTex`.

Per-material constants (materials.json gw2Vectors): density, length (`lengtha` in the shader), furlow, furhigh, balance, stepmin, stepmax, furrmbs, furrmpw, rimtint, rimcp, spcblnc, spstpmn, spstpmx, ssscol, blint; 2237342 also fadeglo, envcp. Examples:
- 2179689 mat 3 (model 2179730): density 9, length 0.25, furlow 0.514, furhigh 0.506, balance 0.528, stepmin 0.025, stepmax 1, furrmbs 0.25, furrmpw 0.361, rimtint 0.639, rimcp (0.278, 0.278, 0.278, 1), spcblnc 0.5, spstpmn 0.5, spstpmx 0.86, ssscol 0, blint 0.5.
- 2179689 (model 2329246 mat 1): density 14, length 1, furlow 0, furhigh 0.537, furrmbs -1, furrmpw 0.182, rimtint (1, 0, 0), rimcp (0.213, 0.213, 0.213, 7), ssscol 0.608, blint 1.3.
- 2237342 mat 0 (model 2237365): density 7, length 0.15, furlow 0.451, furhigh 0.78, balance 0.5, rimtint 0.561, fadeglo 0.75, rimcp (0.302, 0.302, 0.302, 4), envcp (0.592, 0.588, 0.592, 1), ssscol 0.78, blint 1.3.
- Dye rows: identity in the stored constants. The exporter bakes the dye into BaseColor; the marched fur colour samples that same baked map at `gd`, so the bake still serves.

UNPROVEN:
- The sign of the tangent view in Unity's UV space (GW2 v down) for the march direction.
- `F.rgb * F.rgb * T` (the fur colour squared): read as written; perhaps a deliberate root darkening.
- The `gloss x C` term on 2179689 is read as added after lighting (it is outside the light-buffer multiply).
- Whether Unity needs all 8 steps (not checked).

## M08 Pulsing dyed glow (fadeglo / glwdye / blndcol)

Representative **1996486** (ps 68 / vs 0, 143 instr). Members: 1996486, 2323964, 2127693, 14603, plus 1190410
(a different lit core; **suggest moving it to M15**, see below). Kind: mesh, opaque (renderState 0). Skins:
**44** (42 without 1190410).

The M01 lit body (no shadow map) plus an unlit glow. The glow pulses on Time.zw, can be dyed by ch4 (glwdye),
and can get a colour from a ramp ("blend") picked by blndcol.

Textures (1996486; UV0 throughout):

| slot | role | example |
|---|---|---|
| t0 | diffuse | 1996505 |
| t1 | normal | 1996507 |
| t2 | specular | 1996509 |
| t3 | backlight | 958179 |
| t4 | dyemask | 1996511 |
| t5 | glow (RGBA) | 1996513 |
| t6 | blend (a colour ramp, sampled at (blndcol, 1)) | 1996489 (shared) |
| t13 / t14 | env cube, light buffer | |

Uniforms (cb0): LightBuffer 0, StencilId 1, ScreenDims 2, Time 3, shSunColor 4, BacklightColor 5,
BacklightDirection 6, TexelOffset 7, hsmnt per channel 10-21 (ch4 = 19-21), glwdye 22, blndcol 23,
fadeglo 24, envcp 25, blint 26.

### What it computes

```hlsl
float4 D = t0(uv0); clip(saturate(2*D.a) - 0.5);
float pulse = saturate(1 - 0.45 * ((Time.w + 1)/2) * (Time.z + 1));   // GW2 Time.zw; 1 .. 0.1
float4 G  = t5(uv0);
float3 Gd = lerp(G.rgb, rows4(G.rgb), glwdye);                         // ch4 on the glow, by glwdye
float3 B  = t6(float2(blndcol, 1)).rgb * G.a;                          // a ramp colour where the glow's alpha is
float3 glow = (Gd + 2*B) * pulse * fadeglo
            * (dot(G.rgb, float3(0.3,0.59,0.11)) + G.r + G.a);         // brightness weight
float3 C = dyeSeq(D.rgb, t4(uv0));                                     // sequential diffuse dye (M01)
// ... engine lit core as M01 ...
col = lit + 2*glow;   (glow added before the backlight terms, x 2)
out.rgb = col*(1-fog.w) + fog.rgb;
```

### Members

- **2323964** (5 skins): the same glow (ch4 at hsmntl/m/n = cb 13, 17, 21). Averaged diffuse dye.
- **2127693** (3): no blend ramp and no brightness weight: `glow = lerp(G, rows4(G), glwdye) * pulse *
  fadeglo`, ×2. Sequential diffuse dye. Textures t0-t5 (no t6).
- **14603** (ps 83, 16 skins): no dye anywhere and no alpha test: `glow = t3(uv0).rgb * pulse * fadeglo`, ×2.
  It adds the VSM shadow map. Textures: t0 diffuse, t1 normal, t2 spec, t3 glow, t4 backlight.
- **1190410** (ps 60, 2 skins): **not this family's lit core.**
  - Diffuse × 2·repcolr, overlay-blended with the light buffer through a `CharLightCurve` remap.
  - `+ glow(t2)·fadeglo·2` (no pulse, no dye).
  - `+ 0.2·env(R)²·(0.75 + 0.25(1-N·V)²)`.
  - `+ a pow(·,50)·0.698 sun glint` that fades over distance (`1 - sat(dist/360)`).
  - Textures t0 diffuse, t1 normal, t2 glow. Its glow is the plain emission block. Move it to M15 (lit
    singletons).

### Castlemist coverage

| part | covered by |
|---|---|
| lit body, alpha test, spec, reflection | as M01 |
| diffuse dye | baked; live `_UseDye` exact for 2323964, M01's `_DyeMode 1` for the rest |
| glow × fadeglo × 2 | plain emission (`_EmissionMap` = glow, `_EmissionStrength` = 2 fadeglo). The importer's `Glow()` reads **glofade** only, so it needs `fadeglo` too |
| pulse (Time.zw) | **MISSING** |
| ch4 dye on the glow by glwdye | **MISSING** (M02's `_GlowMode 2` / `_GlowDye 1`, here lerped by glwdye) |
| blend ramp + brightness weight | **MISSING** |

**Proposed `_GlowMode 4` "pulse glow" (no new textures).** The blend ramp goes in `_RampTex`, which is free on
lit bodies (it is the unlit view-angle ramp).

```hlsl
// _GlowMode 4: GW2 1996486 / 2323964 / 2127693 / 14603 (ps 68 / 83 fadeglo). Gamma.
float pulse = saturate(1 - 0.45 * ((cos(_Time.y) + 1)/2) * (sin(_Time.y) + 1));   // Time.zw as sin / cos: UNPROVEN
half4 G  = CM_TEX(_EmissionMap, CM_PickUV(uv01, uv23, _EmissionMapUV));  G.rgb = LinearToGammaSpace(G.rgb);
half3 Gd = lerp(G.rgb, CM_DyeRows(G.rgb, _Dye4R, _Dye4G, _Dye4B), _GlwDye);
half  wgt = 1;
if (_GlowBlend > 0.5) {
    Gd += 2 * CM_TEX(_RampTex, float2(_BlndCol, 0)).rgb * G.a;     // GW2 (blndcol, 1) in v-down = Unity v 0
    wgt = dot(G.rgb, half3(0.3, 0.59, 0.11)) + G.r + G.a;
}
r += GammaToLinearSpace(max(2 * Gd * pulse * _FadeGlo * wgt, 0)) * _EmissionStrength;
```

New floats: `_GlwDye`, `_GlowBlend`, `_BlndCol`, `_FadeGlo` (or reuse `_GloFade`). Use one shared pulse helper,
`CM_GW2Pulse(k)` = `saturate(1 - k ((Time.w+1)/2)(Time.z+1))`. The rim glow (0.3) and the volume decal (0.6) can
use it too.

### Per-material constants

| uniform | Unity | source | examples |
|---|---|---|---|
| fadeglo | `_FadeGlo` / `_GloFade` | gw2Vectors | 0.5 / 1 (1996486), 0.78 (2127693, 14603) |
| glwdye | `_GlwDye` | gw2Vectors | 0 (1996486), 1 (2323964 mat 15, 2127693) |
| blndcol | `_BlndCol` | gw2Vectors | 0 (all read) |
| hsmntl/m/n | `_Dye4R/G/B` | dye rows | |
| envcp, blint | lit | gw2Vectors | 1996486 envcp (1,1,1,0.26), blint 0.12. 14603 envcp (0.792, 0.094, 0.969, 0.66): a purple reflection tint |
| repcolr (1190410) | `_Color` = 2 repcolr | gw2Vectors | 0.502 grey → ×1 |

### UNPROVEN

- Time.zw as sin/cos of time, and the period. The pulse floor is 0.1, not 0.
- The blend ramp's v (GW2 samples v = 1) in Unity's flipped UV, and whether 1996489 is a 1-D strip.
- 1190410's CharLightCurve overlay is not stood in by anything. It is a character-style lit core.

## M09 parallax decal (pardist decptrb)

Representative **1947434** (ps 91 / vs 0, 210 instr). Members: 1947434, 2329375, 1875572, 2286538, 3107176,
1876850. Kind mesh, opaque (renderState 0). Skins: 20 + 2 + 10 + 10 + 4 + 1 = **47**.

Textures (1947434; VS: `v0.xy = UV0`, `v0.zw = UV1`; v3.yz = the tangent-space view vector):

| slot | role | UV |
|---|---|---|
| t0 | diffuse (a: coverage + gloss) | UV0 |
| t1 | normal (RG) | UV0 |
| t2 | specular (rgb, a = exponent / 128) | UV0 |
| t3 | glow | UV0 (perturbed) |
| t4 | glowmask (r gate, g perturb gate) | UV0 |
| t5 | glowperturb | **UV1** |
| t6 | backlight (.g) | UV0 |
| t7 | dyemask | UV0 |
| t8 | decal: the parallax layer (rgb) + its own alpha at UV0 = the window mask | UV0 (offset) |
| t9 | subsurface colour | UV0 |
| t13 / t14 / t15 | engine | |

Uniforms (cb0): LightBuffer 0, StencilId 1, ScreenDims 2, WorldToShadowD 3, shSunColor 4, shSunData 5,
BacklightColor 6, BacklightDirection 7, TexelOffset 8; **decptrb 11, pardist 12**; hsmnt per channel: g,h,i (ch3)
13-15, a,b,c (ch1) 16-18, d,e,f (ch2) 19-21, l,m,n (ch4) 22-24; **gloover 25, gloptrb 26, glofade 27, envcp 28,
blint 29**.

### What it computes

```hlsl
float4 D = t0(uv0); clip(saturate(2*D.a) - 0.5);
float4 K = t7(uv0);                                        // SEQUENTIAL dye (fur chain)
float3 C = seqDye(D.rgb, K);
float  gl = saturate(2*D.a - 1);
float2 n  = t1(uv0).xy*2 - 1;
float2 du = uv0 - Vt.yz*pardist.x + n*decptrb.x;           // parallax + normal-perturbed window layer
float3 Ly = rows3(t8(du).rgb);                             // the layer, dyed with CHANNEL 3
C = lerp(Ly, C, t8(uv0).a);                                // decal alpha (unshifted) = where the surface is solid;
                                                           // elsewhere the layer shows "under" it
float4 L = LightBuffer*LightBuffer.y;
float3 lit = lerp(C*L.rgb, (cube(R)/a)^2*envcp.rgb, gl*envcp.w);
// translucency / back-scatter
float  k  = saturate(0.5 * (dot(-sunDir, V) + 1) * (dot(Nvertex, -sunDir) + 1) / 2);   // sunDir = shSunData.xyz
float4 S  = t2(uv0);
lit += (1-k)*S.rgb*shSunColor.rgb*(sh+1)*shSunColor.rgb*L.a;                        // spec, faded by k
float3 SS = t9(uv0).rgb;
lit += saturate(C*SS + sh) * C*SS * k * shSunColor.rgb;                              // sss
// glow (= _GlowMode 2 proposed in M04)
float2 p  = (t5(uv1).xy*2-1) * saturate(t4(uv0).g + gloover.x);
float3 G  = t3(uv0 + p*gloptrb.x).rgb;
lit += 2*glofade.x*rows4(G) * saturate(t4(uv0).r + gloover.x);
// + engine ambient / backlight / highlight (S.a*128) as 1875310
```

**The essence:** a "window" body: where the decal map's own alpha (at the unshifted UV) is 0, a parallax-shifted,
normal-wobbled copy of the decal map shows through, dyed by channel 3 (1947434) or channel 4 (the 1875572 group),
under a dyed lit shell, with a perturbed ch4-dyed glow and a sun back-scatter.

### Members

- **2329375** (2 skins, + t10 flow, flowspd): the diffuse, normal, decal (layer and mask) and specular and the
  glow taps all two-phase flow-mapped (`_UseSurfFlow` of M04); glow as 1947434.
- **1875572** (10), **2286538** (10), **3107176** (4) (ps 91, + `BacklightShadowInfluence`, a backlight shadow
  map t7/t8 (role 32, engine), `envcr` replaces envcp): no glow; the parallax layer is dyed with **channel 4**;
  subsurface t4; 3107176 adds modtwox t7 at UV1 and has the decal/dyemask at UV1, subsurface at UV2; the alpha test
  moves to the end (same cut). shSun used for the back-scatter direction.
- **1876850** (1 skin; ps 61): **no parallax layer**: the M02-style glow (perturb UV1 x sat(glowmask.g + gloover),
  gate sat(glowmask.r + gloover), x glofade) with speccp / envcr and the backlight shadow. Structurally an M02
  member (suggested reassignment).

### Castlemist coverage

| part | covered by | notes |
|---|---|---|
| parallax window layer | `_UseInterior` `_InteriorMode 0` (interior behind colour): `_InteriorTex` = decal, `_InteriorUV 0`, `_ParDist` = pardist, `_InteriorNormalShift` = decptrb; w = `_MaskTex` = the same decal file, `_MaskChannel 3` (A), `_MaskUV 0` | matches lerp(layer, colour, w) with the shift `uv - viewTS pardist + n.xy shift` (sign of viewTS vs GW2's v3.yz UNPROVEN) |
| layer dyed ch3 / ch4 | **MISSING** | `_InteriorDye` (0 off, 1-4 channel): `interior.rgb = CM_DyeRows(interior.rgb, _DyeNR, _DyeNG, _DyeNB)` in gamma, before the mix |
| sequential dye of the body | **MISSING** mode | `_DyeMode 1` (M06). Note Castlemist dyes after CM_Colour, i.e. the interior would be dyed again by the body dye; the dye must apply to the body colour **before** the interior mix (or skip pixels by w) |
| reflection, tint envcp / envcr | lit path `_ReflectionTint`, `_ReflectionStrength` | |
| back-scatter sss + spec fade | **MISSING** | `_UseSss` mode 2 (below); subsurface map: reuse `_ScreenTex` or `_DetailMod`? Prefer a new `_SssTex` only if no free slot (1 texture) |
| glow | emission block + `_GlowMode 2` (M04) | 1875572 group has none |
| flow (2329375) | `_UseSurfFlow` (M04) | |
| modtwox (3107176) | `_UseDetailMod` | |
| backlight shadow map | Unity shadows | engine |

```hlsl
// _UseSss 2 "back-scatter" (1947434, 2156028, 1875572): SS = _SssTex (or white), L = main light dir
float k = saturate(0.5*(dot(L, V) + 1) * (dot(Nvertex, L) + 1) / 2);     // GW2 uses -sunDir and V (UNPROVEN sign)
c.rgb += saturate(albedo*SS + shadow) * albedo*SS * k * _LightColor0.rgb;
specular *= (1 - k);
```

Texture budget: `_SssTex` = **1 new texture** (the subsurface map, 3 families use it: M06's 2156028, M09, M04b via
ssstint without a map). Everything else reuses existing samplers.

### Per-material constants (gw2Vectors)

| uniform | → | examples |
|---|---|---|
| pardist.x | `_ParDist` | 0.2, 0.14, 0.321 |
| decptrb.x | `_InteriorNormalShift` | 0.165, 0.14, 0.5, 0.45 |
| gloover / gloptrb / glofade | `_GloOver` / `_EmissionPtrb` / `_GloFade` | 0 / 0.58 / 1; 2329375: 0 / 0.165 / 1 or 2.5 |
| envcp / envcr | `_ReflectionTint` rgb, `_ReflectionStrength` w | (0.867,0.863,0.878,1); envcr (1,1,1,0.1), (1,1,1,1) |
| flowspd (2329375) | `_SurfFlowSpeed` | 0.5, 0 |
| speccp (1876850) | `_SpecularTint` | (1,1,1,16) |
| blint.x | none | 1.3, 1.0, 0.3 |
| hsmntg..i / hsmntl..n | `_InteriorDye` channel rows | dye rows |

### UNPROVEN

- the parallax sign / scale against Unity's tangent frame.
- the back-scatter direction (shSunData vs main light) and whether the spec fade by k is visible.
- the engine's backlight-shadow influence (ignored).

## M10 Zodiac (screen-space starfield behind a lit, dyed body)

Representative **1875166** (ps 26 / vs 0, 202 instr). Members: 1875166 (15 skins), 2069648 (ps 26, 202 instr, 10 skins), 2419037 (ps 26, 211 instr, 3 skins). Kind mesh, **28 skins**. renderState 0: opaque, alpha-test prepass (cut at diffuse a = 0.25).

VS 0: `v0.xy = TexTransform0(UV0)`, `v0.zw = TexTransform1(UV1)`; `v1.x` camera distance, `v1.yzw` tangent-space view; v7 = SV_Position (screen pixel).

Textures (1875166 mat 6 / 7 of model 1875188):

| slot | role | UV |
|---|---|---|
| t0 | diffuse (a: coverage + gloss) | UV0 |
| t1 | normal (xy) | UV0 |
| t2 | specular (rgb, a exponent/128) | UV0 |
| t3 | glow | UV0 + perturb x gloptrb |
| t4 | mask: R glow gate, G glow-perturb gate, **B body (1) vs zodiac window (0)** | UV0 |
| t5 | perturb (signed RG) | UV1 (two taps: plain, and scrolled for the zodiac) |
| t6 | backlight (.g) | UV0 |
| t7 | zodiac (the starfield, RGB) | **screen space** |
| t8 | rim (RGB colour, A x rimpow = rim exponent) | UV0 |
| t9 | dyemask | UV0 |
| t13 / t14 / t15 | env cube / light buffer / shadow | |

Uniforms (cb0, 1875166): LightBuffer 0, StencilId 1, ScreenDims 2, Time 3, WorldToShadowD 4, shSunColor 5, shSunData 6, BacklightColor 7, BacklightDirection 8, TexelOffset 9; hsmnta..n 12-23 per channel (ch1 12-14, ch2 15-17, ch3 18-20, ch4 21-23); uvsst 24, perturb 25, gloptrb 26, glofade 27, rimpow 28, envcp 29, blint 30. 2069648 / 2419037: pardist 26, gloptrb 27, glofade 28, rimpow 29, envcp 30, blint 31 (2419037's hsmnt are grouped per output row: R 12-15, G 16-19, B 20-23).

What it computes (1875166):

```hlsl
float4 D = t0(uv0);  clip(saturate(2*D.a) - 0.5);
float3 M = saturate(t4(uv0).rgb);
// --- body: diffuse x mask.B, SEQUENTIAL dye (the fur form) ---
float3 c = D.rgb * M.b;  float4 K = t9(uv0);
float3 c1 = lerp(c,  rows1(c),  K.r);
float3 c2 = lerp(c1, rows2(c),  K.g);
float3 c3 = lerp(c2, rows3(c2), K.b);
float3 C  = lerp(c3, rows4(c2), K.a);
float gloss = saturate(2*D.a - 1);
// engine lit core (as 1875310): C x LightBuffer, env reflection lerp(.., (cube(R)/a)^2 envcp.rgb, gloss envcp.w),
// sun spec, cube ambient x blint x backlight.g, the ambient also x M.b

// --- glow (ch4-dyed, perturbed) ---
float2 p  = (t5(uv1).xy*2-1) * M.g;
float3 G  = t3(uv0 + p*gloptrb).rgb;
float3 glow = rows4(G) * 2 * glofade * M.r;                       // dye CHANNEL 4 on the glow RGB

// --- zodiac window (where mask.B = 0) ---
float2 q  = frac(Time * uvsst.xy) + uvsst.z * uv1;               // scrolled perturb UV
float2 pz = (t5(q).xy*2-1) * perturb.x;
float2 s  = (SV_Position.xy + TexelOffset) * ScreenDims.xy;      // 0..1 screen UV
float2 z  = s * uvsst.w + pz - viewTS.xy * 0.1;                  // 2069648 / 2419037: - viewTS.xy * pardist
glow += rows2(t7(z).rgb) * (1 - M.b);                            // dye CHANNEL 2 on the stars

// --- rim, toward a ch3-dyed rim colour ---
float4 Rm = t8(uv0);
float  f  = pow(1 - saturate(dot(N, V)), max(rimpow.x * Rm.a, 1));
glow = lerp(glow, rows3(Rm.rgb), f);
out  = lit + glow;  // fogged
```

**The essence:** the body is the dyed diffuse x mask.B, lit as usual. Where mask.B is 0 the body goes black and a **screen-space starfield** (the zodiac map, tiled `uvsst.w` times across the screen, wobbled by a scrolling perturb, shifted against the view) shows through, coloured by **dye channel 2**. The glow map is coloured by **dye channel 4**, and the whole unlit layer is pulled toward a **ch3-dyed rim colour** at grazing angles.

Members:
- **2069648**: identical except the zodiac's view shift is `pardist.x` instead of the literal 0.1 (pardist 0 on the read material: no shift).
- **2419037**: as 2069648, plus the body dye is the **averaged** CM_Dye form (`lerp(dyeAvg(c), c, 1 - min(sum K, 1))`, c = D x M.b) instead of the sequential chain; dye rows grouped per output row.

Castlemist coverage:

| part | switch |
|---|---|
| diffuse, alpha test 0.25, normal, legacy spec, env (envcp) | `_MainTex`, `_AlphaTest`, `_UseNormalMap`, lit path (as M01) |
| body dye | baked by the export (`x M.b` is NOT in the bake: MISSING, a mask-channel multiply on the albedo) |
| glow map x mask R, perturb (UV1) x gloptrb gated by mask G | emission block: `_EmissionMap`, `_EmissionMask` R, `_PerturbTex` UV1 signed, `_EmissionPtrb`; the G gate exists only in `_GlowMode 1` |
| ch4 dye on the glow RGB | MISSING (`_GlowMode 1` dyes `pow(G.r)` only; needs an affine ch4 on RGB) |
| zodiac screen layer | MISSING |
| rim toward a dyed rim map | MISSING (`_UseRim` is a lit colour x power, not a lerp of the emission toward a map) |

Proposed new mode **`_GlowMode 3` "GW2 zodiac"** (emission block; the `_GlowMode 2` slot is left for M02's "ch4 dyed glow RGB" if that fork proposes it):

```hlsl
// props: _ZodiacUVSS (uvsst: scroll xy, perturb uv scale z, screen tiles w), _ZodiacPtrb (perturb.x), _ZodiacPar (0.1 or pardist),
//        _RimPowMul (rimpow.x); dye rows _Dye2*, _Dye3*, _Dye4* (exist)
float3 M   = saturate(SAMPLE(_EmissionMask, uv0).rgb);
albedo    *= M.b;                                            // the body window (also on the ambient)
float2 p   = CM_Perturb(uv1) * M.g;
float3 G   = SAMPLE(_EmissionMap, uv0 + p*_EmissionPtrb).rgb;
float3 e   = Dye4Affine(G) * 2 * _GloFade * M.r;
float2 q   = frac(_Time.y * _ZodiacUVSS.xy) + _ZodiacUVSS.z * uv1;
float2 s   = screenUV;                                       // ComputeScreenPos / w; per eye in VR (UNPROVEN look)
float2 z   = s * _ZodiacUVSS.w + CM_PerturbAt(q) * _ZodiacPtrb - viewTS.xy * _ZodiacPar;
e         += Dye2Affine(SAMPLE(_ScreenTex, z).rgb) * (1 - M.b);
float4 Rm  = SAMPLE(_InteriorTex, uv0);
e          = lerp(e, Dye3Affine(Rm.rgb), pow(1 - saturate(dot(N, V)), max(_RimPowMul * Rm.a, 1)));
emission  += e * _EmissionStrength;
```

Textures: **0 new** by reuse: zodiac in `_ScreenTex` (the screen-layer block's texture, unused here), rim map in `_InteriorTex` (unused here); otherwise 2 new. Unity's `screenUV` in single-pass stereo is per eye: the starfield tiles per eye (UNPROVEN as a VR look).

Per-material constants (gw2Vectors): uvsst, perturb, (pardist), gloptrb, glofade, rimpow, envcp, blint; dye rows ch2, ch3, ch4 (hsmntd-f, g-i, l-n) from the player's dyes (identity in the stored constants: they must be supplied as for the warclaw). Examples: 1875166 mat 5: uvsst (0, 0.1, 1, 3), perturb 0.05, gloptrb 0.165, glofade 1, rimpow 1, envcp (0.867, 0.867, 0.867, 1), blint 1.3; mats 6/7: uvsst (0.005, 0.005, 0.005, 4), perturb 0, gloptrb 0, envcp (1, 1, 1, 0). 2069648: uvsst (0.005, 0.005, 0.005, 4), pardist 0, gloptrb 0.165, envcp w 0.139, blint 1.33. 2419037: uvsst (0, 0.1, 1, 3), pardist 0.1.

UNPROVEN:
- Which dye channel the player's zodiac colour sits on is read from the registers (ch2 stars, ch3 rim, ch4 glow); not checked against a dyed screenshot.
- The screen-space starfield on a VR display (per-eye tiling) has no game reference.
- `x M.b` on the ambient: read; its visual weight not checked.

## M11 Stepped cutout + ch4 glow (the glow-mask body with a dissolving cutout)

Representative **2677853** (ps 79 / vs 7, 116 instr). Members: 2677853 (6 skins), 3188517 (ps 96 / vs 0, 176 instr, 1 skin), 2449464 (ps 96, 176 instr, 1 skin). Kind mesh, **8 skins**. renderState 0: opaque, alpha-test prepass.

VS 7 (2677853): `v0.xy = TexTransform2(UV2)`, `v0.zw = TexTransform0(UV0)`, `v1.xy = TexTransform1(UV1)`. 3188517 / 2449464 (vs 0 with four transforms): `v0.xy = UV2`, `v0.zw = UV0`, `v1.xy = UV3`, `v1.zw = UV1`.

Textures (2677853 mat 10 of model 2677874; token roles):

| slot | role | UV (2677853) | UV (3188517) |
|---|---|---|---|
| t0 | diffuse (a: step source + gloss) | UV0 | UV0 |
| t1 | normal | UV0 | UV0 |
| t2 | specular (rgb) | UV0 | UV0 |
| t3 | glow | UV2 + perturb | UV0 + perturb |
| t4 | glowmask (R gate, G perturb gate) | UV2 | UV0 |
| t5 | perturb (signed) | UV1 | UV1 |
| t6 | dyemask (averaged) | UV2 | 3188517: t7 at UV3; 2449464: UV0 |
| t7 | cutout (R) | UV0 | t8 at UV2 |
| t8 | modtwox | UV2 | t9 at UV2 |
| t13 / t14 (+ t15 shadow, t6 backlight on ps 96) | env cube / light buffer | | |

Uniforms (cb0, 2677853): LightBuffer 0, StencilId 1, ScreenDims 2, shSunColor 3, TexelOffset 4; hsmnt grouped per output row: R rows 7-10 (a, d, g, l), G rows 11-14 (b, e, h, m), B rows 15-18 (c, f, i, n); gloover 19, gloptrb 20, glofade 21, stepmin 22, stepfad 23, envcp 24. 3188517: shifted (hsmnt 11-22, gloover 23, gloptrb 24, glofade 25, stepmin 26, stepfad 27, envcp 28, blint 29) plus the engine shadow / backlight registers.

What it computes (2677853):

```hlsl
float4 D = t0(uv0);
float  A = smoothstep01(saturate((saturate(2*D.a) - stepmin) / (stepfad - stepmin)));
clip(t7(uv0).r * A - 0.5);                         // the cutout map x the stepped diffuse alpha
float3 C = dyeAvg(D.rgb, t6(uv2));                  // averaged (CM_Dye form)
C *= 2 * t8(uv2).rgb;                               // modtwox
float gloss = saturate(2*D.a - 1) * envcp.w;
float3 E = (cube(normalize(N*0.54545 + Vdir)) / a)^2;   // ps 79: env along N + V (a "light-wrapped" cube read)
float4 L = LightBuffer(screen) * LightBuffer.y;
float3 col = lerp(C * L.rgb, E * envcp.rgb, gloss) + 2 * t2(uv0).rgb * shSunColor.rgb * shSunColor.rgb * L.a;
// --- the glow: the M02 / eye form, dyed by CHANNEL 4 ---
float2 m = saturate(t4(uv2).rg + gloover);
float2 p = (t5(uv1).xy*2-1) * m.g;
float3 G = t3(uv2 + p*gloptrb).rgb;
col += rows4(G) * 2 * glofade * m.r;
out = fog(col);
```

**The essence:** the glow-mask body (as M02 / the eye), with a ch4-dyed glow, whose silhouette is a **dissolve**: the diffuse alpha is stepped by `stepmin..stepfad` and multiplied by a cutout map, cut at 0.5. `stepmin` / `stepfad` are the dissolve controls (a clip could animate them: none seen in the constants, UNPROVEN).

Members:
- **3188517** (ps 96): the full engine core (VSM shadow, backlight, cube ambient x blint, N.H spec; as 1875310); maps on other UVs (table). Same step, cutout, averaged dye, ch4 glow.
- **2449464** (ps 96): as 3188517, dyemask at UV0, perturb at UV1; its glow / glowmask / perturb slots hold the placeholder 83376, so the glow is the placeholder's colour (likely none in practice). envcp 0.

Castlemist coverage:

| part | switch |
|---|---|
| diffuse, normal, lit, env (envcp), spec | lit path (as M01) |
| averaged dye | export bake / `_UseDye` |
| mod x2 at UV2 | `_UseDetailMod`, `_DetailModUV` 2 |
| cutout map | `_UseCutout` (`_CutoutTex`, `_CutoutUV`, `_CutoutChannel` R): but it cuts `map x _CutoutScale < 0.5`, without the diffuse-alpha step: MISSING the step factor |
| glow x mask R, perturb x mask G, gloover | emission block (`_EmissionMask`, `_PerturbTex`, `_EmissionPtrb`, `_GloOver`, G gate as `_GlowMode 1`) |
| ch4 affine dye on the glow RGB | MISSING (the same need as M10 / M02: a `_GlowMode` that runs `_Dye4R/G/B` on the glow RGB) |

Proposed: one small option on the cutout block, **`_CutoutStep`** (0 new textures):

```hlsl
// props: _CutoutStepRange (stepmin, stepfad)
float a = smoothstep01(saturate((saturate(2*baseAlpha) - _CutoutStepRange.x) / (_CutoutStepRange.y - _CutoutStepRange.x)));
clip(SAMPLE(_CutoutTex, uvC)[_CutoutChannel] * a - 0.5);     // every pass, as _UseCutout
```

and the shared **ch4-dyed glow** emission mode (`emission += Dye4Affine(G.rgb) * 2 * _GloFade * saturate(mask.r + _GloOver)`), which the glow-mask family needs as well. The ps 79 env read along `normalize(0.545 N + V)` is an engine detail: the reflection probe stands in.

Per-material constants (gw2Vectors): gloover, gloptrb, glofade, stepmin, stepfad, envcp, (blint); ch4 dye rows (hsmntl/m/n) from the player's dyes. Examples: 2677853 mat 10: gloover 0.14, gloptrb 0.015, glofade 1, stepmin 0, stepfad 1, envcp (1, 1, 1, 1); mats 12 / 13 envcp w 0. 3188517 mat 7: gloover 0.306, gloptrb 0.04, glofade 0.444, stepmin 0, stepfad 1, envcp (0.867, 0.867, 0.867, 1), blint 0.3. 2449464: gloptrb 0.165, glofade 0.5, stepmin 0.1, stepfad 1, envcp 0, blint 0.1. Note the stored hsmntm / hsmntn on 2677853 are (0,0,0,0): ch4 G and B rows zero, so undyed the glow is red only (as the nian particles).

UNPROVEN:
- Whether stepmin / stepfad are animated (a dissolve-in): not seen in the material constants; a model clip may drive them.
- The ps 79 env direction `normalize(0.545 N + V)` reading.

## M12 Jade interior (flowed parallax interior, ramp-lit, translucent sun)

Representative **2472137** (ps 79 / vs 0, 329 instr). Members: 2472137 (15 skins), 2672262 (ps 106 / vs 0, 374 instr, 5 skins). Kind mesh, **20 skins**. renderState 0: opaque, no discard. Castlemist's README lists 2472137 as "still unsupported (jade-interior)".

VS 0 (2472137): `v0.xy = TexTransform0(UV0)`, `v0.zw = TexTransform1(UV1)`; `v1.xyz` = object-space position (o1 = POSITION); `v2.xyz` = tangent-space view; v3..v5 = TBN rows (.w view vector; v5.xyz also the triplanar normal); v6 fog; v7 screen. 2672262 adds `v1.xy = TexTransform2(UV2)` and moves the position.

Textures (2472137, model 2563852 mat 13; token roles):

| slot | role | UV |
|---|---|---|
| t0 | diffuse (a = jade amount: 1 interior, 0 opaque surface) | UV0 |
| t1 | normal | UV0 |
| t2 | addnormal (detail normal) | UV1 x addnscl |
| t3 | spec (rgb colour, a x specpwr = exponent) | UV0 |
| t4 | envmask (rgb) | UV0 |
| t5 | sssthickness (.a) | UV0 |
| t6 | parallaxheig (R) | flowed interior UV (from UV1) |
| t7 | parallaxcolo: a 1D ramp (u = height step, v = 0.5) | ramp |
| t8 | parallaxflow (RG), triplanar on the object position | object space |
| t13 / t14 | env cube / light buffer (no shadow map, no backlight) | |

Uniforms (cb0, 2472137): LightBuffer 0, StencilId 1, ScreenDims 2, Time 3, shSunColor 4, shSunData 5 (sun direction), TexelOffset 6; addnscl 9, inthght 10, intflsc 11, intflsp 12, intflow 13, intscru 14, intscrv 15, intscle 16, intltst 17, intmodx 18, inrmpmn 19, inrmpmx 20, glowstr 21, intfrpw 22, intfrcl 23, sssstr 24, mtlness 25, envstr 26, specpwr 27, specstr 28. No dye on 2472137.

What it computes (2472137):

```hlsl
// --- interior UV: triplanar flow on the object position, scrolled, scaled ---
float3 w  = max((abs(nObj) - 0.2) * 7, 0);  w /= w.x + w.y + w.z;
float  s  = intflsc * 0.01;  float  ft = Time * intflsp;
float2 f  = t8(pos.yz*s + float2(0, ft)).xy * w.x + t8(pos.xz*s + float2(0, ft)).xy * w.y
          + t8(float2(pos.x, -pos.y)*s + float2(0, ft)).xy * w.z;
f = f * intflow * 2 - 1;                                      // (as read: scale, then x 2 - 1)
float2 g  = (f + uv1 + Time * float2(intscru, intscrv)) * intscle;
// --- 8-step relief march of the interior height (as the fur, M07), then a half-step back ---
float k = inthght * 0.1;  [unroll 8] g += (t6(g).r - 0.5) * k * viewTS.xy;   // one step uses -0.125 (as read)
float h = t6(g_mid).r;
float x = smoothstep01(saturate((h - inrmpmn) / (inrmpmx - inrmpmn)));
float3 P = t7(float2(min(x,1), 0.5)).rgb;                    // interior colour ramp
float3 glowC = P * glowstr * intmodx.rgb * 2;
// --- normals: base (UV0) + detail addnormal (UV1 x addnscl), reoriented blend ---
float3 N = blendRNM(t1(uv0), t2(uv1 * addnscl));
float  fr = min(pow(saturate(dot(viewTS, N)), intfrpw), 1);
float3 I  = screen(glowC * fr, intfrcl.rgb * (1 - fr));       // a + b - a b
// --- translucent sun (wrapped transmission through the thickness) ---
float3 L = normalize(-sunDir);
float  t = saturate(dot(N, L + 0.3 N)) * saturate(dot(V, -(sunDir + 0.3 N)));   // as read
float3 sss = P * sssstr * t*t * t5(uv0).a;
float4 D = t0(uv0);
float3 col = (I * D.a + sss) * D.a;
// --- env: cube along R, mip from mtlness and a fresnel ((1 - N.V)^5 forms), smoothed, x envstr x envmask ---
col += envTerm(mtlness, envstr) * t4(uv0).rgb;
// --- surface: lit where D.a = 0, interior light where D.a = 1 ---
float3 Pst = smoothstep01(saturate((t7(float2(x', 0.5)).rgb * intltst - 0.0569) * 12.26));   // x' = smoothstep(sat(h/2))
float3 base = lerp(D.rgb, Pst * min(sqrt(sunWrap) * 0.738, 1) * envFresnel, D.a);
float3 spec = t3(uv0).rgb * specstr * pow(saturate(N.H), specpwr * t3(uv0).a) * t4(uv0).rgb * 2 * shSunColor.rgb * LightBuffer.a;
out = fog(base * LightBuffer.rgb + spec + col);
```

**The essence:** jade. Under a lit surface (where the diffuse alpha is 0) a deep interior is seen: a height map is marched along the view (8 steps, `inthght`) at a UV that drifts by a triplanar object-space flow (`intflow`, `intflsc`, `intflsp`) and a scroll (`intscru/v`), scaled by `intscle`. The height picks a colour from a 1D ramp (`inrmpmn..inrmpmx`), shown as a glow (`glowstr x intmodx`) mixed with `intfrcl` by a view fresnel (`intfrpw`), lit through from behind by the sun (`sssstr x thickness`), plus an env reflection (`envstr`, `mtlness`, envmask) and a sharp spec (`specpwr`, `specstr`).

Members:
- **2672262** (ps 106): the **dyeable** jade. One `jade` map (t1, UV2 and the interior UV) replaces the height and the colour ramp: the march alternates its R and G channels (UNPROVEN reading of the swizzles), its other channel is a mask at UV2. The colour ramp is procedural: `J = dyeAvg(coldye.rgb, dyemask(uv0))` (the player's dye on the constant `coldye`), ramp = `lerp(1.5 lum(inrmcol) J, 1.5 lum(inrmcoh) J, x)`; `intmodx` and `intfrcl` enter as `2 lum(.) J`; the surface uses the diffuse's luminance; `sssmult` scales the thickness. Same flow, march, fresnel, translucency, env and spec structure.

Castlemist coverage:

| part | switch |
|---|---|
| surface diffuse, normal, spec, env | lit path; the detail addnormal: `_UseTar`'s `_TarAddNormal` only inside the tar block (MISSING as a general option) |
| interior | `_UseInterior` is a single view-shifted texture (`- viewTS x _ParDist`), no march, no flow, no ramp: MISSING |
| triplanar object-space flow | MISSING (the holo block has a triplanar sampler, `CM_` helpers can be reused) |
| translucent sun | MISSING (shared in spirit with the subsurface wrap of M05, but a transmission form) |
| fresnel screen mix, ramp glow | MISSING |

Proposed new block **`_UseJade`** ("GW2 jade interior", 2472137 / 2672262). 0 new textures by reuse, else up to 4:

| GW2 map | reuse |
|---|---|
| parallaxheig / jade (2672262) | `_OffsetTex` |
| parallaxcolo ramp | `_RampTex` (linear) |
| parallaxflow | `_FlowTex` |
| addnormal | `_TarAddNormal` (+ `_TarAddNormalUV`) |
| sssthickness | `_MaskTex` (`_MaskChannel` A) |
| envmask | `_PackedMap` (as the reflection mask) or `_CutoutTex` |
| spec | `_DetailMod`-free slot: `_InteriorTex` |

```hlsl
// props: _JadeFlow (intflsc, intflsp, intflow, intscle), _JadeScroll (intscru, intscrv), _JadeHeight (inthght),
//        _JadeRamp (inrmpmn, inrmpmx, intltst), _JadeGlow (glowstr, intfrpw, sssstr, sssmult), _JadeModx, _JadeFrcl,
//        _JadeEnv (mtlness, envstr, specpwr, specstr), _JadeDye (0 ramp texture 2472137, 1 dyed 2672262), _JadeColL/_JadeColH (inrmcol/inrmcoh), _JadeColDye (coldye)
float3 pos = objectPosGW2;                                   // GW2 inches (x _HoloD.z-style scale), z down
float2 f   = TriplanarRG(_FlowTex, pos, nObj, _JadeFlow.x*0.01, float2(0, _Time.y*_JadeFlow.y)) * _JadeFlow.z * 2 - 1;
float2 g   = (f + uv1 + _Time.y*_JadeScroll.xy) * _JadeFlow.w;
g = ReliefMarch8(_OffsetTex, g, viewTS, _JadeHeight * 0.1);  // shared with _UseFur
float  x   = smoothstep01(saturate((h - _JadeRamp.x) / (_JadeRamp.y - _JadeRamp.x)));
float3 P   = _JadeDye ? lerp(1.5*lum(_JadeColL)*J, 1.5*lum(_JadeColH)*J, x) : SAMPLE(_RampTex, float2(x, 0.5)).rgb;
float  fr  = min(pow(saturate(dot(viewTS, N)), _JadeGlow.y), 1);
float3 I   = Screen(P * _JadeGlow.x * Modx * 2 * fr, Frcl * (1 - fr));
float3 sss = P * _JadeGlow.z * pow(saturate(dot(N, L + 0.3*N)) * saturate(dot(V, -(L + 0.3*N))), 2) * thickness;
emission  += (I * D.a + sss) * D.a;                          // unlit, as GW2 adds it after the light buffer
albedo     = lerp(D.rgb, stepRamp(x) * transmissionK, D.a);  // the lit part
```

Status: needs a new block (heavy: ~330-370 GW2 instructions). It fits `Castlemist/GW2` only with the slot reuse above; a separate `Castlemist/GW2 Jade` shader is the cleaner alternative if the reuse becomes unreadable.

Per-material constants (gw2Vectors): addnscl, inthght, intflsc, intflsp, intflow, intscru, intscrv, intscle, intltst, intmodx, inrmpmn, inrmpmx, glowstr, intfrpw, intfrcl, sssstr, mtlness, envstr, specpwr, specstr; 2672262 also coldye, inrmcol, inrmcoh, sssmult and the dye rows (averaged; the player's dyes on `coldye`). Examples: 2472137 (model 2563852 mat 13): addnscl 6, inthght 1.24, intflsc 0.38, intflsp 0.1, intflow 0.01, intscru/v 0.005, intscle 2, intltst 0.65, intmodx (0.247, 0.561, 0.102), inrmpmn -0.3, inrmpmx 0.46, glowstr 1, intfrpw 1, intfrcl (0.078, 0.263, 0.047), sssstr 2, mtlness 0.45, envstr 0.4, specpwr 921.6, specstr 1.5 (also envnorm / envhlfp / envlocb in the material, not read by this pass). 2672262 (model 2709100 mat 6): inthght 1.5, intflsc 1, intflow 0.02, coldye (1, 0, 0, 1) (red: the dye weight, as the nian particles), inrmcol 0.027, inrmcoh (0.608, 0.592, 0.592), inrmpmn 0.8, inrmpmx 0, glowstr 0.75, intfrcl (0, 1, 0), sssmult 1, specpwr 400, specstr 1. The y/z/w of the scalar constants hold -107374176 (uninitialised): read .x only.

UNPROVEN:
- The interior UV's flow reading (scale then x 2 - 1 on `intflow`) and the triplanar axes in Unity's object space.
- The env term's mip/fresnel shaping (a long smoothed chain) is summarised, not transcribed.
- 2672262's alternating R/G march channels and its jade map layout.
- The translucency vectors (`L + 0.3 N`) signs.

## M13 clearcoat

Representative **3123752** (ps 0 / vs 10, 248 instr). Members: 3123752 only. Kind mesh, opaque (renderState 0;
the alpha test is at the end of the shader). Skins: **2**.

Textures (all UV0):

| slot | role |
|---|---|
| t0 | diffuse (a: coverage + gloss) |
| t1 | normal (RG) |
| t2 | specular (rgb, a = exponent / 128) |
| t3 | clearcoatnor (RG: a second, clear-coat normal) |
| t4 | clearcoatmas (rgb: clear-coat mask, read as luminance) |
| t5 | dyemask |
| t6 | backlight (.g) |
| t7 (role 32) / t13 / t14 / t15 | engine: backlight shadow, env cube, light buffer, VSM |

Uniforms (cb0): LightBuffer 0, StencilId 1, ScreenDims 2, WorldToShadowD 3, shSunColor 4, shSunData 5,
BacklightColor 6, BacklightDirection 7, WorldToBacklightShadowA/B 8-9, BacklightShadowInfluence 10, TexelOffset 11;
**clctenv 14, clrct 15**; hsmnt per output row (R 16-19, G 20-23, B 24-27); **envcp 28, blint 29**.

### What it computes

```hlsl
// clear coat (tangent space; Vt / Lt from the VS)
float3 Ncc = normalize(float3(t3(uv0).xy*2-1, sqrt(1 - dot(..))));
float  F   = 0.2 + 0.8 * pow(1 - saturate(dot(Vt, Ncc)), 4);                // Schlick-style fresnel
float  sp  = pow(max((pow(saturate(dot(Lt, Ncc)), 128) - 0.115741) * 1.13089, 0), 2.206998);   // sharp sun glint, level-remapped
float3 cc  = 10*shSunColor.rgb * F*sp + F * (cube(Rvs, mip 0).rgb / a)^2 * clctenv.x;
float  m   = pow(saturate((lum(t4(uv0).rgb) - 0.107143) * 2.073037), 0.646545) * clrct.x;   // mask, level-remapped
cc *= m;
// base: the ordinary lit dyed body (averaged dye, envcp reflection at gloss x envcp.w, legacy spec S.a*128,
//       sun spec 2 S/2 ... x (sh + 1), ambient x blint x t6.g, backlight x the backlight shadow)
float3 base = ...;                                                           // as 1749831 / 2069382 form
float4 o = float4(cc, 0) + float4(base, saturate(2*D.a));
clip(o.a - 0.5);
out.rgb = o.rgb*(1-fog.w) + fog.rgb;
```

**The essence:** a lit, dyed body with an extra clear-coat layer: a second normal map, a fresnel
`0.2 + 0.8(1 - V.Ncc)^4`, a very tight sun glint (power 128) x 10 and a mip-0 environment reflection x clctenv,
all masked by the clear-coat mask's (levels-remapped) luminance x clrct.

### Castlemist coverage

| part | covered by | notes |
|---|---|---|
| base lit dyed body | `_MainTex`, `_UseNormalMap`, `_UseDye`, lit path | |
| clear coat | **MISSING** | `_UseClearCoat` (below) |

```hlsl
// _UseClearCoat 1 (GW2 3123752). Maps reuse existing samplers: _PerturbTex = clearcoatnor (RG signed, _PerturbSigned),
// _MaskTex = clearcoatmas (_MaskUV 0). 0 new textures (as long as the material uses neither perturb nor mask).
float3 ncc = CM_RawNormal(CM_TEX(_PerturbTex, uv0).xy);  float3 Nw = TBN(ncc);
float  F   = 0.2 + 0.8*pow(1 - saturate(dot(V, Nw)), 4);
float  g   = pow(max((pow(saturate(dot(L, Nw)), 128) - 0.115741)*1.13089, 0), 2.206998);
half3  env = UnityGI_IndirectSpecular(..., smoothness 1, Nw);                // the probe stands in for the engine cube
half   m   = pow(saturate((Luminance(CM_TEX(_MaskTex, uv0).rgb) - 0.107143)*2.073037), 0.646545) * _ClearCoat.y;
c.rgb += m * (10 * _LightColor0.rgb * F * g * shadow + F * env * _ClearCoat.x);   // _ClearCoat = (clctenv, clrct)
```

### Per-material constants (gw2Vectors)

| uniform | → | examples |
|---|---|---|
| clctenv.x | `_ClearCoat.x` (new) | 0.2 |
| clrct.x | `_ClearCoat.y` | 1.0, 0.2 |
| envcp | `_ReflectionTint` / `_ReflectionStrength` | (0,0,0,0) (no base reflection), (1,1,1,1) |
| blint.x | none | 0, 1.3 |
| hsmnt* | `_Dye1-4R/G/B` | dye rows |

### UNPROVEN

- the level-remap constants as sRGB/levels curves; Lt/Vt/Rvs being the tangent-space light, view and the VS's
  reflection vector (read from the VS outputs' use, not traced through the VS).
- x 10 sun glint brightness under Unity's light intensity.

## M14 Iridescent view ramp + contrast-tinted reflection (conmin / conmax)

Representative **1996485** (ps 51 / vs 0, 132 instr). Members: 1996485 (2 skins), 2191595 (ps 51, 140 instr, 2 skins). Kind mesh, **4 skins**. renderState 0: opaque, alpha-test prepass (diffuse a = 0.25).

VS 0: `v0.xy = TexTransform0(UV0)`, `v0.zw = TexTransform1(UV1)`.

Textures (1996485 mat 10 of model 1996517):

| slot | role | UV |
|---|---|---|
| t0 | diffuse (a: coverage + gloss) | UV0 |
| t1 | normal | UV0 |
| t2 | specular (rgb, a exponent/128) | UV0 |
| t3 | backlight (.g) | UV0 |
| t4 | dyemask | UV0 |
| t5 | mask: R = ramp v, G = ramp blend, B = contrast amount | UV1 |
| t6 | ramp (u = N.V, v = mask.R + voffset) | computed |
| t13 / t14 | env cube / light buffer (no shadow map) | |

Uniforms (cb0, 1996485): LightBuffer 0, StencilId 1, ScreenDims 2, shSunColor 3, BacklightColor 4, BacklightDirection 5, TexelOffset 6; hsmnta-c 9-11 (ch1), d-f 12-14 (ch2), voffset 15, g-i 16-18 (ch3), l-n 19-21 (ch4); conmin 22, conmax 23, envcp 24, blint 25. 2191595: hsmnt grouped per output row (R 9, 11-13; G 14-17; B 18-21), voffset 10.

What it computes (1996485):

```hlsl
float4 D = t0(uv0);  clip(saturate(2*D.a) - 0.5);
float4 K = t4(uv0);
float3 c = lerp(D.rgb, rows1(D.rgb), K.r);  c = lerp(c, rows2(D.rgb), K.g);   // ch1, ch2 on the diffuse
float3 M = t5(uv1).rgb;
float3 R = t6(float2(dot(Vdir, N), M.r + voffset)).rgb;                        // view-angle ramp (signed N.V)
float3 r = lerp(R, rows3(R), K.b);  r = lerp(r, rows4(R), K.a);                // ch3, ch4 on the ramp
float3 C = lerp(c, r, M.g);                                                    // ramp over the body by mask.G
float3 tint = lerp(0.5, conmin + (conmax - conmin) * C, M.b);                  // contrast-remapped colour
float gloss = saturate(2*D.a - 1);
float3 lit = C * LightBuffer.rgb;
lit = lerp(lit, 2 * tint * (cube(R)/a)^2 * envcp.rgb, gloss * envcp.w);       // reflection tinted by the colour
lit += 4 * tint * t2(uv0).rgb * shSunColor.rgb * LightBuffer.a;                // sun spec tinted too
// + engine cube ambient x blint x backlight.g, backlight N.L, 0.5 pow(N.H, S.a*128) spec (as 1875310)
```

**The essence:** a pearlescent / iridescent body. A ramp looked up by the view angle (u = N.V) and a mask-selected row (v = mask.R + voffset) replaces the diffuse where mask.G is set; the ramp is dyed by channels 3 and 4 while the body is dyed by 1 and 2. Reflection and spec are tinted by the surface colour, contrast-stretched from `conmin..conmax`, where mask.B is set (metallic-looking colour).

Members:
- **2191595**: the ramp is mixed over the **undyed** diffuse by mask.G first, then the averaged CM_Dye form runs on the mix (all four channels from one dyemask), instead of ch1/ch2 on the body and ch3/ch4 on the ramp.

Castlemist coverage:

| part | switch |
|---|---|
| diffuse, alpha test, normal, spec, env (envcp), ambient | lit path (as M01) |
| ch1 / ch2 body dye | export bake / `_UseDye` |
| view ramp (N.V, mask + voffset) | exists only inside `_UseTar` (`_TarRamp`, `_TarVOffset`, `_TarMask`), as an unlit add: MISSING as an albedo replacement |
| ch3 / ch4 on the ramp | rows exist (`_Dye3*`, `_Dye4*`); not applied to a ramp anywhere: MISSING |
| contrast-tinted reflection / spec | `_ReflectionTint` / `_SpecularTint` are constants: MISSING per-pixel tint |

Proposed new mode **`_UseIriRamp`** ("GW2 iridescent ramp", 0 new textures: the ramp reuses `_TarRamp`, the mask reuses `_TarMask` with its own UV, or `_MaskTex` at `_MaskUV` 1):

```hlsl
// props: _IriVOffset (voffset), _IriContrast (conmin, conmax), _IriDyeMode (0: ch1/2 body + ch3/4 ramp, 1: averaged on the mix)
float3 M = SAMPLE(_MaskTex, uvMask).rgb;
float3 R = SAMPLE(_TarRamp, float2(dot(V, N), M.r + _IriVOffset)).rgb;     // GW2's signed N.V (u < 0 clamps by the sampler)
R = _IriDyeMode == 0 ? lerp(lerp(R, Dye3Affine(R), K.b), Dye4Affine(R), K.a) : R;
albedo = lerp(albedo, R, M.g);                       // (mode 1: then CM_Dye averaged on the result)
float3 tint = lerp(0.5, _IriContrast.x + (_IriContrast.y - _IriContrast.x) * albedo, M.b);
reflectionTint *= 2 * tint;  specularTint *= 4 * tint;     // GW2's x2 / x4 against Unity's BRDF: scale UNPROVEN
```

Per-material constants (gw2Vectors): voffset, conmin, conmax, envcp, blint; dye rows ch1-4 from the player's dyes (identity stored). Examples: 1996485 mats 10 / 11 (model 1996517): voffset 0, conmin 0.3, conmax 0.5, envcp (1, 1, 1, 1), blint 1; (model 2156081): blint 1.3. 2191595 mat 10 (model 2191606): voffset 0, the same ramp file 1996503.

UNPROVEN:
- With the export's baked dye, the ramp's ch3/ch4 dye and the body's ch1/ch2 dye must be split again (the bake mixes them per the dyemask); this needs the undyed diffuse and the rows.
- The tint's scale against Unity's BRDF (GW2's 2x reflection, 4x spec).

## M15 Lit singletons

Five unrelated lit mesh shaders, one or two skins each. Members: 2306900 (1 skin), 2192104 (1), 1876595 (2), 2281194 (2), 2123480 (3). Kind mesh, **9 skins**. Each is read on its own below. "Engine lit core" = the 1875310 lighting (light buffer, env cube reflection by `envcp` / gloss, cube ambient x `blint` x backlight.g, backlight N.L, legacy N.H spec), for which Castlemist's lit path stands in.

### 2306900 ember noise (ps 63 / vs 0, 225 instr; renderState 0, opaque, alpha test)

VS: `v0.xy = UV0`, `v0.zw = UV1`; v2.yzw = object position (triplanar), v5 = normal.

| slot | role | UV |
|---|---|---|
| t0 diffuse | | UV0 |
| t1 normal / t2 specular | | UV0 |
| t3 dyemask (averaged, on the diffuse) | | UV0 |
| t4 mask: R = ember area, A = burn-through | | UV0 |
| t5 noise (one channel per projection axis) | | triplanar on the object position |
| t6 ramp (u = v = ember value) | | computed |
| t7 glow (R gate of the dyed glow, G = rim/glow mask) | | UV1 |
| t8 dyemaskb (averaged, on the constant `difclg`) | | UV0 |

Uniforms: Time 3, hsmnt grouped per output row 10-21, difclg 22, glofade 23, frespow 24, rimamt 25, noiscal 26, embfade 27, noisspd 28, envcp 29, blint 30.

```hlsl
float2 M = t4(uv0).ra;  float4 D = t0(uv0);
clip(saturate(1 - M.x * M.y) * saturate(2*D.a) - 0.5);       // burnt-through holes where mask R x A
float  t = Time * noisspd;
float  n1 = Triplanar(t5, pos * noiscal + t) * embfade;       // three taps, axis weights max((|n| - 0.2) 7, 0)
float  n2 = Triplanar(t5, pos * noiscal) ;                    // a second, unscrolled set (other channels)
float  e  = M.x * n1 * saturate(1 - n2);
float3 ember = 2 * e * rows4(t6(e, e).rgb);                   // ramp dyed by CHANNEL 4
float3 J  = dyeAvg(difclg.rgb, t8(uv0)) * t7(uv1).r;          // the dyed glow colour
float3 rim = pow(1 - saturate(N.V), frespow) * J * rimamt + 2 * glofade * J;
emission = ember + t7(uv1).g * rim;
base = dyeAvg(D.rgb, t3(uv0));  // engine lit core (env envcp, spec, ambient blint)
```

Essence: smouldering embers. An object-space triplanar noise, scrolled, inside mask.R, gives an ember value that looks up a ch4-dyed ramp; mask R x A burns holes. A constant glow colour `difclg`, dyed by a second dyemask, adds a glow and a fresnel rim.

Coverage: lit core, dye, alpha test: existing. Triplanar noise: the holo block has the triplanar weights (same `max((|n| - 0.2) x 7, 0)`), but no ember/ramp. Ramp dye: MISSING. **Needs new mode `_EmberNoise`** (ramp in `_RampTex` or `_TarRamp`, noise in `_VoidNoise`, second dyemask: 1 new texture or bake `dyeAvg(difclg)` on the CPU when it is constant per material: the second dyemask varies per pixel, so it cannot be a single colour; reuse `_CutoutTex` for it, as the cutout block is unused here: 0 new). Constants: difclg (1, 0, 0, 512), glofade 1, frespow 1, rimamt 0, noiscal 0.019, embfade 25, noisspd 0.025, envcp 1, blint 1.3; the stored hsmntm = (0.42, 0, 0, 0), hsmntn = 0, hsmnti = (1, 0, 0, 0): placeholders for the ch4 / ch3 rows (red data).

### 2192104 storm (ps 26 / vs 0, 228 instr; renderState 0, opaque, alpha test)

VS: `v0.xy = UV0`, `v0.zw = UV1`; v2 = object position; v5 normal; no env cube or shadow map in this pass.

Textures: t0 diffuse (UV0 + perturb), t1 normal, t2 specular, t3 perturb (UV1), t4 dyemask, t5 rgbglow (cloud noise RGB: triplanar bottom layer and a UV1 top layer), t6 stormmask (A: perturb gate, Y/Z: cloud weights, R... lightning), t7 stmdymask (averaged dye on `stcdcol`), t8 tripmask (UV0: triplanar vs UV1 top layer).

Uniforms: Time 3 (x; .y / .w read as a flicker pair), ptrscru 9, ptrbcal 10, ptrbscv 11, oveptrb 12, shadmin 24, shadmax 25, shadamt 26, botscal 27, botscru 28, botscrv 29, cldptrb 30, topscru 31, topscal 32, topscrv 33, cltptrb 34, stfade 35, sbfade 36, cldmin 37, cldmax 38, stcdcol 39, rimamt 40, rimcamt 41, rimmin 42, rimmax 43, flicka 44, flickb 45, stlfade 46, ltnmin 47, ltnmax 48, ligtcol 49; hsmnt per output row 8, 13-23.

```hlsl
float2 p  = (t3(uv1 * ptrbcal * 2 + Time * float2(ptrscru, ptrbscv)).xy*2-1) * t6(uv0).a;
float4 D  = t0(uv0 + p * oveptrb);  clip(saturate(2*D.a) - 0.5);
float3 c  = Triplanar(t5, pos * botscal * 0.02 + Time*(botscru, botscrv) + botscal + p*cldptrb);   // bottom clouds
c = lerp(c, t5(uv1 * topscal + Time*0.5*(topscru, topscrv) + p*cltptrb).rgb, t8(uv0).r);          // top clouds
float  k  = smoothstep01(saturate((c.g*stfade*S.g * c.b*sbfade*S.b - cldmin) / (cldmax - cldmin)));  // S = stormmask
float3 cloud = k * dyeAvg(stcdcol, t7(uv0));
float  f  = 1 - saturate(N.V);
float3 col = lerp(cloud + f*(rimamt*dyeAvg(D) - cloud), rimcamt*J - ..., smoothstep(rimmin, rimmax, f));  // rim mix (summarised)
float  fl = 2 * stlfade * max(Time.y*flicka*Time.w, Time.y*flickb*Time.w) * c.r;
col += smoothstep01(saturate((fl * S.r - ltnmin) / (ltnmax - ltnmin))) * pow(N.V, 6) * rows4(ligtcol);   // lightning, ch4
float  sh = saturate(smoothstep01(saturate((1 - f - shadmin) / (shadmax - shadmin))) * shadamt);
out = col + (dyeAvg(D) - sh) * LightBuffer.rgb + spec;
```

Essence: a stormy hide. Scrolling cloud noise (triplanar at the bottom, UV1 at the top) dyed by its own dyemask on `stcdcol`, a view rim, and flickering ch4-dyed lightning gated by the clouds' red and the storm mask; the lit diffuse is darkened toward the silhouette.

Coverage: lit diffuse, dye, perturb on the base UV (`_PerturbTex`, `_BasePtrb`): existing. The rest is MISSING: **needs new mode `_UseStorm`** (rgbglow `_VoidNoise`-style map: reuse `_VoidRainbow`; stormmask `_MaskTex`; stmdymask `_CutoutTex`; tripmask `_InteriorTex`: 0 new textures by reuse, 1 skin: low priority). The `Time.y / Time.w` flicker needs GW2's Time vector layout (UNPROVEN: read elsewhere as sin / cos pulses). Constants as listed (examples: ptrscru 0.01, ptrbcal 1, ptrbscv 0.1, oveptrb 0.02, shadmin 0.667, shadmax 1, shadamt 0.3, botscal 0.861, botscru -0.1, botscrv 0.05, topscal 1.5, topscru 0.1, topscrv -0.03, stfade 1, sbfade 1.5, cldmin 0, cldmax 1, stcdcol (0.775, 0.331, 0.331), rimamt 1, rimcamt 0.7, flicka 1, flickb 2, stlfade 1, ltnmin 0, ltnmax 1, ligtcol (1, 0.135, 0.135)).

### 1876595 molten layers (ps 2 / vs 9, 180 instr; renderState 0, opaque)

VS: `v0.xy = UV0`, `v0.zw = UV1`, `v1.xy = UV2`; v6 = tangent view.

Textures: t0 diffuse (a = molten amount), t1 normal, t2 specular, t3 dyemask, t4 perturb (UV1), t5 noise (A = depth noise; R/G/B = the three layers) at UV1 / UV2.

Uniforms: Time 3, topscru 8, layrtop 9, topscrv 10, midscru 11, layrmid 12, midscrv 13, botscru 14, layrbot 15, botscrv 16, hsmnta-n 17-28 (per channel), rimp 29, envptrb 30.

```hlsl
float4 D = t0(uv0);
float3 n = lerp(Nmap(uv0), float3(0.004, 0.004, 1), D.a);           // flat where molten
float  f = 0.2 + 0.8 * (1 - saturate(dot(viewTS, n)));
float  d = t5(uv1 + 0.01*Time).a * f;                                 // layer depth
float2 q = t4(float2(uv1.y, uv1.x)*0.5 + (0.01*Time, 0)).xy * 0.7;    // perturb (as read: swizzled UV1)
float  m = max(max(0.9 * t5(uv2*layrmid + Time*(midscru, midscrv) - viewTS.xy*7.92 d + q).b,
                   0.75 * t5(uv2*layrbot + Time*(botscru, botscrv) - viewTS.xy*11.88 d + q).r),
                   t5(uv2*layrtop + Time*(topscru, topscrv) - viewTS.xy*3.96 d + q).g);   // saturated
float  g = sqrt(2) * (1 - f);
float3 lava = float3(0.329 + g * m * (m - 0.329), 0, 0);              // RED data
float3 c = saturate(lerp(D.rgb, lava, D.a));
// sequential dye: ch1-3 weighted by K.rgb x 2 (1 - m) (the crust), ch4 by 2 x (D.a g m)(D.a g m + K.a) (the lava)
float3 C = dyeSeq(c, K * float4(2*(1-m).xxx, ...));
float  s = saturate(1 - D.a);                                         // crust
out = C * LightBuffer.rgb
    + lerp(0, (cube(R)/a)^2 * C - C*L, s*s*envptrb*(0.75 + 0.25*(1-N.V)^2))      // env on the crust
    + 2 * s * spec * shSunColor * L.a
    + s * C * 0.333 * shSunColor.rgb * shSunColor.w * pow(1 - N.V, rimp * s);    // sun-coloured crust rim
```

Essence: molten rock. Where the diffuse alpha is set, three noise layers (top / mid / bottom, each its own scroll and tiling) are parallax-shifted by the view at increasing depths and maxed into a red "lava" value, which **dye channel 4** colours; the crust is dyed by ch1-3, reflective and sun-rimmed. The lava is NOT self-lit in this pass (it is multiplied by the light buffer), UNPROVEN as the visible look.

Coverage: close to the existing **void** block (three layers bot/mid/top with scale, scroll and a view shift `- V.xy dist`, a noise, a flow perturb) but combined differently (max of three noise channels, red lava data, ch4 dye, no fresnel). **Needs `_VoidMode 1` "1876595 molten layers"** on the void block: noise in `_VoidNoise`, perturb in `_VoidFlow`; 0 new textures. Constants: layrtop 6, topscrv -0.2, layrmid 7.5, midscru 0.3, layrbot 1.5, rimp 4, envptrb 0.545; ch4 rows from the player's dyes.

### 2281194 modded lit dye (ps 91 / vs 0, 107 instr; renderState 0, opaque, no discard)

VS: `v0.xy = UV1`, `v0.zw = UV0`. The colour pass samples only t0 diffuse (UV0), t1 normal (UV0), t2 mod (UV1), t6 dyemask (UV0), t13 / t14. The material's adddiffuse (t3, UV2), addmask (t4, UV1) and addramp (t5) are NOT read by the selected colour pass (another pass or technique, UNPROVEN).

```hlsl
float4 D = t0(uv0);  float3 c = 2 * D.rgb * t2(uv1).rgb;           // mod x2, then the averaged dye
float3 C = lerp(dyeAvg(c), c, 1 - min(sum K, 1));
float gloss = saturate(2*D.a - 1);
float3 lit = C * L.rgb;
lit = lerp(lit, (cube(R)/a)^2 * envcr.rgb, gloss * envcr.w * (0.75 + 0.25 (1 - N.V)^2));
lit += 2 * gloss * speccp.rgb * shSunColor.rgb * L.a;                // a constant spec colour x gloss (no spec map)
```

Coverage: **covered by existing switches**: `_UseDetailMod` (UV1), `_UseDye` / the bake, lit path with `_SpecularTint` = speccp.rgb, smoothness from the diffuse alpha (gloss), `_ReflectionTint` = envcr.rgb. Constants: speccp (0.502, 0.502, 0.502, 32), envcr (1, 1, 1, 1), diffade 1.5 (not read by this pass). Open: what draws the "add" maps (UNPROVEN: `gw2dat_cli amat AMATDBG=1` lists the other passes).

### 2123480 noise-faded lit glass (ps 42 / vs 0, 197 instr; renderState 1099617947648: transparent, alpha-tested)

VS: `v0.xy = UV0`, `v0.z` = distance; o5 = view-space position; vertex point lights into v6 (LightCount, LightPointAndSpotData). Lit by SH (shRed/Green/Blue) + shadowed sun, not by the light buffer.

Textures: t0 diffuse (a), t1 normal, t2 specular, t3 backlight, t4 dyemask, t5 noise ("normal" token, R), t6 flow, t7 alphamask (R).

Uniforms: Time 0, WorldToShadowD 5, shRed/Green/Blue 6-8, shSun 9, shSunColor 10, shSunData 11, AlphaRef 12, Backlight 13-14, hsmnt per output row 17-28, flow 29, macrouv 30, modlpos 31, dpthval 32, optnois 33, nmskopt 34, envcp 35, blint 36.

```hlsl
float2 d  = (view(modlpos).xy - viewPos.xy) * 0.001 * macrouv.xy + flow.xy;      // view-projected about the model origin
float2 F  = t6(d + frac(Time * flow.zw)).xy;
float  n  = t5(lerp(F, d, 0.6) + d + frac(Time * macrouv.zw)).r;
float  s  = 1 - smoothstep01(saturate((n - dpthval.x) / (dpthval.y - dpthval.x)));
float  a  = lerp(t7(uv0).r, s, optnois.x) * nmskopt.x * saturate(2*t0(uv0).a);
clip(a - AlphaRef);  out.a = a;
out.rgb = dyeAvg(D) * (SH(N) + pointLights + sun N.L x shadow) + env (envcp) + spec;   // SrcAlpha / InvSrcAlpha
```

Essence: a translucent, lit layer whose opacity is an alpha mask blended with a view-projected, flow-warped noise (tiled around the model origin, so it swims with the camera); dyed and lit normally.

Coverage: lit transparent, dye, alpha test: existing (`_Mode` transparent + `_AlphaTest`). The view-projected flow tile exists in `_UseProjFlow` (1764470: macro, flow, projtile around the model origin), but there it is the colour pattern and the blend differs. **Needs `_UseProjFlow` mode 1 "2123480 noise opacity"**: flow `_SfFlow`, noise `_SfTile`, alphamask `_MaskTex`; 0 new textures. Constants: flow (0.5, 0.5, 0.0001, 0.0001), macrouv (10, 10, 0, 1), modlpos 0, dpthval (2, 0), optnois -0.4 (a negative lerp: extrapolates past the mask), nmskopt 0.6, envcp 0, blint 1. UNPROVEN: dpthval (2, 0) makes the smoothstep range negative (max < min): read as written, the noise term inverts.

### UNPROVEN (M15)
- 2306900's second (unscrolled) noise set: channel/axis mapping summarised.
- 2192104's rim mix and the `Time.y x Time.w` flicker: summarised, the Time vector's layout is not proven.
- 1876595's lava being lit rather than emissive.
- 2281194's add maps belong to another pass.

## X01 fire mesh

Representative **1875134** (ps 2 / vs 7, 117 instr). Members: 1875134, 2213110, 2213111, 2306901, 2700400, 2010220, 2109951, 2344196. Kind: mesh (unlit flame shells). Skins: 36. renderState 103161856 for all but 2344196 (1099617947648). The output is premultiplied (rgb and alpha both × the coverage), which fits the fire port's One / InvSrcAlpha. Blend PROVEN 2026-12-22, see "Render state words" above.

The family splits into three sub-forms. All share GW2's flow-flame core: two flow maps on UV1, two time phases and a detail lerp.

| sub-form | members | nearest existing | status |
|---|---|---|---|
| A: 740364 flame + palette tint | 2010220 | `_FireMode 0` | covered (bake the tint into colorl / colorh on import) |
| B: 2351649 flame + inner fresnel/depth + dye | 2213110, 2213111, 2306901, 2700400, 2344196 | `_FireMode 4` (the importer already picks it: `IsFireEdge`) | needs an extension of mode 4 ("4b") |
| C: dyed luminance flame | 1875134, 2109951 | `_FireMode 0` (the importer picks it: `firesfl`) | needs new `_FireMode 6` |

### Textures (1875134; the others in "Members")

| slot | role | UV | file (model 1875164 mat 8) |
|---|---|---|---|
| t0 | shape ("diffuse", G) | uv0 | 1875150 |
| t1 | firedetail (G) | uv1 | 1875152 |
| t2 | flow (RG) | uv1 | 643108 |
| t3 | flowb (RG) | uv1 | 740367 |
| t4 | ramp (R) | uv0 | 740369 |
| t5 | dyemask (RGBA) | uv0 | 1875137 |
| t12 | scene depth (engine) | screen | |

VS 7: `o0.xy = TexTransform1(TEXCOORD1)`, `o0.zw = TexTransform0(TEXCOORD0)`. `o1.xyz` = view-space normal (`v1.z` = nz), `o1.w` = view depth, `o2` = fog.

### Uniforms (cb0 register, 1875134 ps 2)

ScreenDims 0, Time 1, TexelOffset 2, colorl 4, colorh 5, fireduv 6, flowspd 7, flowuv 8, flowbuv 9, firedfl 10, **colorb 11**, hsmnta..n 12-23 (sequential per channel: ch1 = 12-14, ch2 15-17, ch3 18-20, ch4 21-23), ramprmp 24, firesfl 25, depfade 26, **fresnel 27**, opacity 28.

### What it computes (sub-form C, 1875134)

GW2 UV space. `P(g, p) = (g.x s, g.y s + frac(t p.x))`, with `s = |frac(t p.y) 2 - 1| (p.w - p.z) + p.z` (the existing `CM_FireUV`).

```hlsl
float2 flow = (t2(P(uv1, flowuv)).rg*2-1) + (t3(P(uv1, flowbuv)).rg*2-1);
float2 d  = flow * firedfl.x;
float  p0 = frac(t*flowspd.x), p1 = frac(t*flowspd.x - 0.5), w = abs(2*p0 - 1);
float2 b  = P(uv1, fireduv);
float  fire = lerp(t1(b + d*p0).g, t1(b + d*p1).g, w);
float  K  = smooth01(saturate((fire + 0.05) * 2.03593));
float3 col = K * lerp(colorl.rgb, colorh.rgb, pow(abs(fire), colorb.x));   // NEW: colorb power; K folded into the colour
float  L  = dot(col, float3(0.3, 0.59, 0.11));                              // luminance of the UNDYED colour
float4 M  = t5(uv0);                                                         // dyemask
float3 c1 = lerp(col, rows1(col), M.r);                                      // sequential dye, as the fur (gw2-mount-shaders 1)
float3 c2 = lerp(c1, rows2(col), M.g);
float3 c3 = lerp(c2, rows3(c2), M.b);
float3 C  = lerp(c3, rows4(c2), M.a);
float2 ds = flow * lerp(ramprmp.x, ramprmp.y, t4(uv0).r) * firesfl.x;
float  shape = lerp(t0(uv0 + ds*p0).g, t0(uv0 + ds*p1).g, w);
float  a  = 4.6 * shape * L;                                                 // NEW: alpha from the luminance, x 4.6
float  soft = smooth01(saturate((sceneDepth - depth) / depfade.x));
float  edge = saturate(1 - fresnel.x * (1 + nz)^2);                          // 740364's literal 1.5 is the constant fresnel here
float4 o  = float4(a * C, a) * soft * edge * opacity.x * (1 - fog);           // premultiplied
```

**The essence:** this is the 740364 flame, with three changes. The flame colour is raised to `colorb`. It is dyed per pixel by the 4-channel dyemask. Its coverage is `4.6 × shape × lum(colour)`, not `1.8 K shape`. The rgb therefore goes as about K² (dark where the detail is weak).

### Members

- **2109951** (ps 1 / vs 8, 1 skin): the same as 1875134 (the diff is register order), plus three more things:
  - the dye chain also carries an alpha: w = 1 → `(1 - M.b)(1 - M.a)`;
  - `a1 = 5 × shape × L` (not 4.6). The alpha is `lerp(a1^edge.x, w_dye, 2 × shape × L × edgepow.x)`, the rgb `max(a1 × C, a1^edge.x × inglow.x)`;
  - extra uniforms `edge`, `edgepow`, `inglow`.

  Its dyemask is the 643053 placeholder (0,0,0,1), so `w_dye = 0`. UNPROVEN: the intent (an alpha sharpening).
- **2010220** (ps 1 / vs 6, 2 skins): exactly `_FireMode 0` (740364: 3.24 / 1.8, literal 1.5 edge), × depfade soft × opacity. The one addition is `rgb *= 2 × blend(float2(blndcol.x, 1)).rgb`, where blend is 1996489, role "blend", t5. That is one fixed texel per material, so the import can fold `2 × texel` into `colorl` / `colorh` (the colour is linear in them before the gamma step). No hsmnt.
- **2213110** (ps 22 / vs 19, 7 skins; sub-form B representative):

  ```hlsl
  // fire, K, flow, shape as above (ramp at uv3, bgmask at uv2: vs 19 o1.xy = TT3(uv3), o1.zw = TT2(uv2))
  float f   = 1 - min(abs(dot(N, V)), 1);
  float s   = smooth01(saturate((sceneDepth - depth) / depffir.x));
  float inr = pow(f, fresnel.x) + max(1 - s, 0);           // NEW: inner rim + intersection
  float fi  = saturate(fire - inr);
  float3 c  = rows4(lerp(colorl, colorh, fi));             // NEW: dye channel 4 rows (hsmntl/m/n, regs 13-15), no mask
  float4 A  = float4(1.8 * K * c, K) * ovbrt.x;
  A *= saturate(shape + inr);                              // mode 4 has shape here
  A *= 1 - pow(max(1 - s, 0), 30);                         // NEW: a sharp contact fade (mode 4 uses CM_SoftFade)
  A *= pow(max(1 - pow(f, fresnou.x), 0), froutpo.x);      // = mode 4's edge
  A *= saturate(shape) * firefad.x * t5(uv2).r;            // bgmask
  o = A * (1 - fog);
  ```

  Stored hsmntl/m/n: (0.894,0,0,0), (0.267,0,0,0), (0.075,0,0,0). Red data turns orange through ch4.
- **2213111** (5 skins): the same as 2213110, except `saturate(shape + 1 - s)` in the last shape factor and `(1-s)^20` (not ^30).
- **2306901** (ps 21, 2 skins): 2213110, with the ch4 rows replaced by the **averaged** 4-channel dye (dyemask t6 at uv0): `d = sum k_i rows_i / sum k`, `lerp(d, c, 1 - min(sum, 1))`. That is the existing `CM_Dye` form.
- **2700400** (ps 23, 6 skins):
  - the colour factor becomes `smooth01(saturate((fire - inr - sscl.x) / max(ssch.x - sscl.x, 0.1)))`;
  - the dyemask is `lerp(dyemask(uv0), dyemaskb(uv0), smooth01((that - ssdm.x) / max(ssdmb.x - ssdm.x, 0.1)))`, averaged dye. That is one more texture (dyemaskb).
- **2344196** (ps 1 / vs 7, 1 skin):
  - **straight alpha** (renderState 1099617947648), with no inner term;
  - `cover = edge(fresnou, froutpo) × (1 - (1-s)^30) × K × saturate(shape) × firefad × bgmask(uv2)`;
  - rgb = `avgDye(lerp(colorl, colorh, fire)) × ovbrtb × ovbrt` (not × cover). It discards `cover < AlphaRef` and fogs toward the fog colour.

### Castlemist coverage

- The flow, detail, phase lerp, K, shape and ramp: `CM_FireCore` modes 0 / 4 (`_FireUV0-2`, `_FireParams`, `_FireParams2`, `_FireParams3`, `_FlowTex`, `_FireFlowB`, `_FireDetail`, `_MainTex`, `_RampTex`, `_MaskTex` = bgmask). The UV routing is identical: mode 4 already reads the ramp at uv3 and the bgmask at uv2.
- Fresnel edge: mode 0's literal 1.5 is `fresnel.x` in 1875134 (`_FireNoEdge` exists). Mode 4's fresnou / froutpo match.
- Soft fade: `_SoftFade` + `_DepDist` (CM_SoftFade). The GW2 `1 - (1-s)^30` contact term is different (see below).
- Dye rows: `_Dye1R`..`_Dye4B` and `_DyeMask` exist (the `_UseDye` block). The mesh fire path does not apply them.

MISSING, as proposed modes (no new texture properties):

1. `_FireMode 6` "dyed luminance flame" (1875134, 2109951). `_FireParams` = (flowspd, firedfl, firesfl, opacity), `_FireParams2` = (ramprmp.x, ramprmp.y, colorb, fresnel), `_FireParams3` = (edge, edgepow, inglow, variant):

   ```hlsl
   half fire = ...; half K = smooth01(saturate((fire + 0.05) * 2.03593));
   half3 col = K * lerp(_FireColorL.rgb, _FireColorH.rgb, pow(abs(fire), _FireParams2.z));
   half L = dot(col, half3(0.3, 0.59, 0.11));
   half3 C = CM_DyeSeq(col, CM_TEX(_DyeMask, g0));          // NEW helper: the sequential chain (fur form), raw gamma
   half shape = ...;
   half a = (_FireParams3.w > 0.5 ? 5.0 : 4.6) * shape * L;
   if (_FireParams3.w > 0.5) { half e = pow(a, _FireParams3.x); C *= a; C = max(C, e * _FireParams3.y.. inglow); a = lerp(e, wDye, 2 * shape * L * edgepow); }
   else C *= a;
   half edge = saturate(1 - _FireParams2.w * (1 - nz) * (1 - nz));   // Unity nz sign as in mode 0
   return half4(CM_FireColour(C), a) * edge * _FireParams.w;     // x soft outside
   ```

   C# picks it by the AMAT's uniforms: `colorb` + `firesfl` + the dyemask extra (or `fresnel` with `firesfl`).
2. `_FireMode 4` extension "4b, inner rim + dye" (2213110, 2213111, 2306901, 2700400, 2344196). Add `_FireParams3.zw` = (fresnel, depffir in Unity units) and a float `_FireVariant` (0 2351649, 1 2213110, 2 2213111, 3 2306901, 4 2700400, 5 2344196) plus `_FireParams4` = (sscl, ssch, ssdm, ssdmb):

   ```hlsl
   float f = 1 - cm_FireNV;  float s = CM_SoftFadeRaw(_FireParams3.w);   // smooth01 of the depth gap; 1 without depth
   float inr = pow(f, _FireParams3.z) + max(1 - s, 0);
   half fi = saturate(fire - inr);                                      // 2700400: smooth over (sscl, ssch)
   half3 c = lerp(_FireColorL.rgb, _FireColorH.rgb, fi);
   c = variant 1/2 ? CM_DyeRows(c, _Dye4R, _Dye4G, _Dye4B)
     : CM_DyeAvg(c, dyemask (variant 4: lerp(_DyeMask, dyemaskb, smooth(ssdm..ssdmb))));
   half sh = saturate(shape + inr) * (variant 2 ? saturate(shape + 1 - s) : saturate(shape));
   half contact = 1 - pow(max(1 - s, 0), variant 2 ? 20 : 30);
   half cover = K * _FireParams2.z * sh * contact * edge * _FireParams.w * mask(g2).r;
   variant 5: return half4(CM_FireColour(c * ovbrtb * ovbrt), cover), straight alpha, discard < _Cutoff
   else      return half4(CM_FireColour(1.8 * c) * cover, cover);
   ```

   With variant 1/2/3 the C# must stop setting `_SoftFade 1` (the contact term replaces it). dyemaskb (2700400 only) is **1 texture**, or 0 if it reuses an unused slot under fire (for example `_ParallaxTex` or `_InteriorTex`, which the fire path never reads). Prefer the reuse: GW2.shader is at 55 / 64.
3. 2010220: no shader change. In C#, fold `2 × blend(blndcol.x, 1)` into `_FireColorL/H` (needs the "blend" texel read on import). UNPROVEN: that the blend map decodes CPU-side.

### Per-material constants (materials.json gw2Vectors; hsmnt = dye rows)

| AMAT (model / mat) | colorl | colorh | flowspd | firedfl | firesfl | ramprmp | other |
|---|---|---|---|---|---|---|---|
| 1875134 | (0.152,0,0) | (0.466,0.094,0) | 0.884 | 0.348 | 0.507 | (0.44, 0.638) | colorb 1, fresnel 0.2, depfade 16, opacity 1; fireduv (0.507,0.072,0.145,0.261), flowuv (0.913,0.174,1.167,1), flowbuv (0.261,0.667,0.362,0.42); hsmnt identity as stored |
| 2213110 | (0,0,0) | (0.239,0.094,0.094) | 1 | 0.2 | 1 | (0.18, 1) | depffir 35.6, fresnel 2, fresnou 1, froutpo 1, ovbrt 2, firefad 1; hsmntl/m/n .x 0.894 / 0.267 / 0.075 |
| 2213111 | (1,0.129,0) | (0.565,0.012,0.012) | 1 | 0.611 | 0.583 | (0.18, 1) | depffir 128, fresnou 0.5, froutpo 2, ovbrt 3.33 |
| 2306901 | (0.451,0.239,0.239) | (0.216,0.110,0.110) | 0.1 | 0.05 | 0.8 | (0.2, 0.6) | depffir 17, fresnel 0.5, ovbrt 1.2 |
| 2700400 | (1,0,0) | (0.5,0,0) | 1 | 0.2 | 0.1 | (0.18, 1) | depffir 50, fresnel 0.5, sscl 0, ssch 1, ssdm 0, ssdmb 1, ovbrt 0.2, firefad 0.75 |
| 2010220 | (1,1,1) | (1,1,1) | 1 | 0.2 | 0.4 | (0.18, 1) | blndcol (0,0,0,1), depfade 10, opacity 0.5 |
| 2109951 | (0.663,0.471,0) | (0.831,0.620,0.086) | 1 | 0.2 | 0.3 | (0.18, 1) | colorb 1, edge 2, edgepow 2, inglow 0, fresnel 4, depfade 16 |
| 2344196 | (0.331,0.056,0.056) | (0.742,0.125,0.125) | 1 | 0.2 | 0.4 | (0, 1) | depffir 10, fresnou 1, froutpo 1, ovbrt 1, ovbrtb 1, firefad 0.7 |

Notes:

- Names decode quirk: the base-23 token decoder has no j / q / z and drops a trailing "a", so `hsmnta` arrives as `hsmnt` and `diffa` as `diff`. materials.json carries the same names; the C# must look up both.
- The hsmnt rows: the stored values are the material's defaults. The skin's dyes presumably replace them at runtime, as for the fur. UNPROVEN: that the client overwrites them, and with which channel mapping.

### UNPROVEN

- (Settled: renderState 103161856 = One / InvSrcAlpha. PROVEN 2026-12-22, see "Render state words" above.)
- The sign of GW2's view-space nz (`1 + nz` in ps 2 vs `1 - nz` in Castlemist's mode 0): taken to be the same left-handed flip as mode 0.
- `inglow` / `edgepow` intent in 2109951.
- Whether mode 4's source 2351649 also had the `(1-s)^30` contact term (it was ported with CM_SoftFade instead).
- Time units (`_Time.y`) and the v sign, as for every fire port.

## X02 holo-like

Representative **1977922** (ps 22 / vs 17, 191 instr). Members: 1977922 (7 skins), 2281193 (ps 17 / vs 15, 113 instr, 2 skins). Kind: mesh (unlit holographic overlay). Skins: 9. renderState 69476352 for both. The output is premultiplied (`rgb × a, a`), the blend is One / InvSrcColor. Blend PROVEN 2026-12-22, see "Render state words" above.

Both are the **holograph shader of 1709900** (ported: `_UseHolo`, `CM_Holo`): the same triplanar cloud and scanlines, the same `k = 1 - (0.2 + 0.8 f^4)`, `0.027897 + 0.972103 f^0.892704`, the same `cv` contrast curve, view-space flow, detail and hex, the same `lerp((dye² k 0.55, 0), (colour, a), a) × dye × addopct`. They differ only in where the dye colour comes from and in which terms are present.

### Textures (1977922, model 1977945 mat 3)

| slot | role | UV / space | file |
|---|---|---|---|
| t0 | "lightclouds": the colour that gets dyed | uv0 | 1977927 |
| t1 | normal (the rim's mapped normal) | uv0 | 1818791 |
| t2 | cloud (R), triplanar | object position | 1977927 |
| t3 | "solid": the **third** (z) scanline plane | world position | 415365 |
| t4 | detail (R) ("diffuse") | view-space offset | 1710152 |
| t5 | hex (R) ("normal") | uv0 + 0.1 flow | 1977929 |
| t6 | ramp (R at abs(N.V)) | | 1710158 |
| t7 | scanlines (RGB), x and y planes | world position | 620277 |
| t8 | flow (RG) | view-space offset | 1692682 |
| t9 | dyemask | uv0 | 1875137 |

### Uniforms (cb0 register, 1977922 ps 22)

| uniform | reg | uniform | reg |
|---|---|---|---|
| Time | 0 | diffade | 27 |
| View | 1-4 | infrpwr | 28 |
| hsmnta..n | 6-17 (sequential) | outfrpw | 29 |
| slscale | 18 | frnlstr | 30 |
| cldpowr | 19 | slscrll | 31 |
| dtlopct | 20 | addopct | 32 |
| modlpos | 21 | | |
| dtlscal | 22 | | |
| dtlspd | 23 | | |
| flwscal | 24 | | |
| flowspd | 25 | | |
| hexopct | 26 | | |

### What it computes (1977922)

```hlsl
float3 S  = t0(uv0).rgb;                                         // lightclouds colour
float4 M  = t9(uv0);
S = seqDye(S, M);                                                // ch1 / ch2 on S, ch3 / ch4 on the post-ch2 colour (fur form)
float3 dye = normalize(max(S, 0.001));                           // PER PIXEL (1709900: one constant)
// cloud c / cv, scan (planes x, y from t7; plane z from t3), k, f, ramp(abs(N.V)).r: exactly CM_Holo
float3 col  = (scan * k * (0.027897 + 0.972103 f^0.892704) + cv) * dye * 4;
float  rim  = clamp(max(1 - (1 - sat(V.Nmap))^outfrpw, 0) * f^infrpwr * frnlstr, 0, 0.9);
float2 dv   = (View * modlpos).xy - viewPos.xy;                   // model origin - pixel, view space
float2 fl   = t8(dv*flwscal + (0, t*flowspd)).xy*2-1;
float  det  = t4(dv*dtlscal + (0, t*dtlspd) + 0.1 fl).r * dtlopct;
float  hex  = t5(uv0 + 0.1 fl).r * hexopct;
float  pd   = lerp(det, hex, hex) * ramp * c * diffade;
float  a    = lerp(pd, rim, rim);
float4 h    = lerp(float4(dye*dye*k*0.55, 0), float4(col, a), a);
h.rgb *= dye;  h *= addopct;  o = float4(h.rgb * h.a * (1 - fog), h.a);
```

**The essence:** the holograph, its tint taken from a dyed cloud texture, so the tint varies across the surface with the skin's dyes.

### Members

**2281193** (ps 17):

- The dye colour is `normalize(max(t0(dyedot.xy).rgb, 0.001))`: one texel of t0 (2117019, a palette) at the constant uv `dyedot` = (0.274, 0.684). It is a per-material constant.
- It has no hex, no rim and no fresnel uniforms: `a = ramp × c × detail × dtlopct × diffade`.
- The colour is × **3** (not × 4).
- The third scan plane reads t2 "solid" (2281195), the scanlines t5 (2281199), the detail t3 "mask", the ramp t4.
- Uniforms: Time 0, dyedot 2, slscale 3, cldpowr 4, dtlopct 5, dtlscal 6, dtlspd 7, flwscal 8, flowspd 9, diffade 10, slscrll 11, addopct 12.
- No hsmnt and no modlpos (the view offset uses the model origin from the VS).

### Castlemist coverage

- **Everything but the dye source, the third scan plane and the ×3:** `_UseHolo` (`_HoloA` = slscale, slscrll, cldpowr, addopct; `_HoloB` = dtlscal, dtlspd, dtlopct, hexopct; `_HoloC` = flwscal, flowspd, diffade, frnlstr; `_HoloD` = infrpwr, outfrpw, units).
- 2281193:
  - `hexopct 0` and `frnlstr 0` reduce CM_Holo to its form exactly (`lerp(det, 0, 0) = det`, rim = 0).
  - `_HoloColor` = the palette texel at dyedot, read on import. UNPROVEN: that 2117019 decodes CPU-side; its role suggests a dye palette that may be a runtime composite.

MISSING (one option, 0 or 1 texture):

- `_HoloMode`:
  - 0 = 1709900 (as now);
  - 1 = 1977922: `dye = normalize(max(CM_DyeSeqGamma(_MainTex(uv0).rgb, _DyeMask(uv0)), 0.001))`. It reuses `_MainTex` and `_DyeMask` and the `_Dye1-4` rows: **0 new textures**;
  - plus a float `_HoloColScale` (4; 2281193: 3).
- Third scan plane: both AMATs sample the z plane from the "solid" texture, not from the scanlines. If that file differs from the scanlines, it needs one more sampler. Reuse an unused slot under the holo block, for example `_ScreenTex` or `_InteriorTex` ("_HoloScanZ"): **0 new properties**. The CM_Holo code reads `_HoloScan` for all three planes. UNPROVEN whether 1709900's own z plane is the same "solid" slot and was simplified.
- A sequential-dye helper (`CM_DyeSeq`): `CM_Dye` averages. The same helper is needed by X01 and X03.

### Per-material constants (gw2Vectors; model 1977945 mat 3 / 2281211 mat 4)

| AMAT | slscale | slscrll | cldpowr | addopct | dtlscal | dtlspd | dtlopct | hexopct | flwscal | flowspd | diffade | frnlstr | infrpwr | outfrpw | other |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 1977922 | 20 | 0.25 | 0.3 | 1 | 0.03 | 0.06 | 2 | 4 | 0.005 | 0.055 | 1.5 | 5 | 0.2 | 0.1 | modlpos (0,0,0) (runtime), gridscl 0.12 (unused by ps 22); hsmnt identity as stored, so the dye rows come from the skin |
| 2281193 | 16 | 0.2 | 0.06 | 0.2 | 0.01 | 0.1 | 4 | (0) | 0.02 | 0.3 | 1 | (0) | | | dyedot (0.274, 0.684) |

### UNPROVEN

- (Settled: renderState 69476352 = One / InvSrcColor. PROVEN 2026-12-22, see "Render state words" above.)
- The z-plane texture choice.
- Whether the client overwrites hsmnt with the skin's dye rows.
- 2117019 palette decode.
- `modlpos` is 0 as stored (the engine supplies the model position): the existing `CM_ObjOrigin` stands in.

## X03 layered flow (bot/mid/top)

Representative **2286749** (ps 3 / vs 7, 117 instr). Members: 2286749 (8 skins), 2286748 (ps 11 / vs 0, 257 instr, 8 skins), 2485853 (ps 0 / vs 6, 117 instr, 1 skin). Kind: mesh. Skins: 17.

- 2286749 / 2485853: opaque (renderState 0). Unlit: they write the colour and alpha = StencilId, with no LightBuffer read.
- 2286748: transparent straight alpha (renderState 1099617947648), discard below AlphaRef. It is drawn on the same models as 2286749 (both on 2286752 / 2329220), so it reads as a translucent **outer shell** over the opaque **core**.

These are cousins of the ported Void shader 2577357 (`_UseVoid`). They use the same layer function: a UV scaled, scrolled and offset by the tangent-space view, then perturbed by a scrolled flow. They also use the same bot / mid / top constant names. The way the layers are combined and coloured is different.

### Textures

| slot | 2286749 / 2485853 | 2286748 |
|---|---|---|
| t0 | flow (RG): mid and top layers | dyemask (A colour), uv0 |
| t1 | flowb (RG): bottom layer | dyemaskb (B colour), uv0 |
| t2 | noisestack: 2286749 R = bottom, B = mid, G = top; 2485853 R for all three | flow (RG) |
| t3 | dyemask (uv0), weights for colour A | flowb (RG) |
| t4 | dyemaskb (uv0), weights for colour B | noisestack (R depth taps, B mid step, G top) |
| t5 | | doffset (R, signed by -0.5) |
| t6 | | alphamask (R), **uv1** |
| t12 | | scene depth |

Files (model 2286752): flow 1983282, flowb 2038350, noise 2055650, dyemask 1861727, dyemaskb 1861669, doffset 2154810, alphamask 2154812.

VS 7: `o0.xy = TexTransform0(uv0)`, `o1.xyz` = the view vector in the tangent frame (`dot` with tangent, bitangent, normal).

### Uniforms (cb0 register)

- 2286749: StencilId 0, Time 1, hsmnt rows 3, 5-15 (grouped per output row: a,d,g,l = 3,5,6,7; b,e,h,m = 8-11; c,f,i,n = 12-14,15), diffb 4, botscal 16, btptspd 17, botdist 18, btptstr 19, botscru 20, botscrv 21, botmult 22, midscal 23, midptsp 24, middist 25, mdptstr 26, midscru 27, midscrv 28, midmult 29, topscal 30, tpptspd 31, topdist 32, tpptstr 33, topscru 34, topscrv 35, topmult 36, diffa 37.
- 2485853: the same layer set at 6-26, plus diffbb 4, diffb 5, hsmnt 3, 27-37, diff(a) 38, diffab 39.

### What it computes (2286749)

```hlsl
// V = tangent-space view (VS o1); GW2 UV space
float2 L(float sc, float pspd, float dist, float pstr, float su, float sv, Texture flowT) {
    float2 b = uv0 * sc;
    float2 f = flowT(b + float2(0, t*pspd) - V.xy*dist).xy*2-1;
    return b + t*float2(su, sv) - V.xy*dist + f*pstr;          // = CM_Void's layer
}
float b = noise(L(bot.., flowb)).r * botmult;
float m = noise(L(mid.., flow)).b  * midmult;
float o = b < 0.5 ? 2*b*m : 1 - 2*(1-b)*(1-m);                 // overlay
float k = o * 5 * noise(L(top.., flow)).g * topmult * 4;
float3 A = avgDye(diffa.rgb, t3(uv0));                          // CM_Dye form on a constant colour
float3 B = avgDye(diffb.rgb, t4(uv0));
float3 rgb = k * lerp(B, A, saturate(k));
out = float4(lerp(rgb, fogColour, fog), StencilId);             // opaque, unlit
```

**The essence:** a glowing marbled interior. Three parallax-scrolled noise layers are overlay-combined into an intensity k, and that k blends and scales two **dyed constant colours** (the skin's dye channels pick the colours through two dyemasks).

### Members

**2485853:** all three layers read noise.R. `k = saturate(overlay × 5 × top × 4)`. The colours are interpolated before the dye:

```
A = avgDye(lerp(diffa, diffab, k), dyemask)
B = avgDye(lerp(diffbb, diffb, k), dyemaskb)
rgb = lerp(B, A, k)
```

There is no × k on the result.

**2286748 (the shell)**, as read. UNPROVEN in its channel picks.

```hlsl
float2 m = uv0*midscal;  A(d) = m + (t*aptsp, 0) - V.xy*d;  Bv(d) = m + (t*midscru, 0.1 t) - V.xy*d;
// six depth taps d = adpthst*(0.05, 0.025, 0.05, 0.075, 0.1, 0.125), bumps b = abmpstr*(0.1, 0.05, 0.15, 0.2, 0.25, 0.3):
q = Bv(d) + (flow(A(d)).xy*2-1)*aptstr;  q += (doffset(q).r - 0.5)*b*V.xy;  n_i = noise(q).r
float n  = 1 - prod(1 - n_i);                                    // screen-combined depth stack
float am = alphamask(uv1 + (flow(A(0)).xy*2-1)*amskptb).r;
float F  = pow(saturate(dot(N, V)), frsnpwr);
float g  = 1 - min(n*n, 1);
float fa = saturate(1 - (1 - F) / min(pow(F/g, alpower), 1));
float a  = smooth01(sat((am*n - alssmin)/(alssmax - alssmin))) * fa * alstmlt * smooth01(sat(depthgap/dfade));
clip(a - AlphaRef);
float  mid = smooth01(sat((noise_tap3.b - midssmn)/(midssmx - midssmn))) * midmult;
float3 Mc  = pow2(mid * avgDye(diffa, t0(uv0)) * colora);
float3 Bc  = avgDye(diffb, t1(uv0)) * colorb * noise(Lbot).r * botmult;   // bottom: flowb, bptscal/btptspd/botdist/btptstr, botscal/botscru, 0.1 t
float  T   = clamp(noise(Ltop).g, 0.2, 1) * topmult;                      // top: flow, topdist/tpptstr/topscru, 0.1 t
float3 rgb = screen(6*Mc, Bc) * T + (1 - lum(saturate(screen(6*Mc, sqrt(Bc.r)) * T))) * colorc;
out = float4(rgb * soft, a * soft) with fog lerp;                         // straight alpha
```

### Castlemist coverage

- **The layer function L():** CM_Void's layer (the `_VoidBot/_VoidMid/_VoidTop` + `_Void*Scroll` vectors hold the same 7 constants per layer; `nrmlstr` = 0). It is covered.
- **The dye of a constant colour:** `CM_Dye` (averaged) with `_DyeMask` and `_Dye1-4` rows exists. A second dyemask (dyemaskb) does not.
- **Unlit opaque output:** `_Unlit`.

MISSING:

1. `_VoidMode 1` "dyed noise stack" (2286749, 2485853):
   - Combine: `b = N.r × botmult`, `m = N.(b|r) × midmult`, overlay, `k = 20 × overlay × N.(g|r) × topmult`, `_VoidNoiseCh` = 0 (2286749: R, B, G) or 1 (2485853: R, R, R);
   - Colour: `A = CM_Dye(diffa [lerp(diffa, diffab, k)], _DyeMask)`, `B = CM_DyeB(diffb [lerp(diffbb, diffb, k)], dyemaskb)`, `rgb = k × lerp(B, A, sat(k))` (2485853: `lerp(B, A, sat(k))`).
   - New vectors: `_VoidColA`, `_VoidColB`, `_VoidColA2`, `_VoidColB2`.
   - Textures: flow → `_VoidFlow`, flowb → `_VoidFlowB`, noise → `_VoidNoise`, dyemask → `_DyeMask`, dyemaskb → reuse `_VoidRainbow` or `_VoidTendrils` (unused in mode 1). That is **0 new texture properties**. The colour is unlit emissive; the core is opaque.
2. `_VoidMode 2` "parallax noise shell" (2286748): the six-tap depth stack, the alpha (am, fresnel / alpower, alssmin..max, soft) and the colour (above).
   - Textures: dyemask `_DyeMask`, dyemaskb `_VoidTendrils`, flow `_VoidFlow`, flowb `_VoidFlowB`, noise `_VoidNoise`, doffset `_VoidRainbow`, alphamask `_MaskTex` (`_MaskUV 1`). **0 new**.
   - About 12 new floats (adpthst, aptsp, aptstr, abmpstr, midssmn/mx, alstmlt, amskptb, alssmin/max, frsnpwr, alpower, dfade, bptscal, colora/b/c).
   - It must be drawn transparent (SrcAlpha / InvSrcAlpha) on top of the 2286749 core.

The averaged dye of a **constant** colour by a per-pixel mask is just `CM_Dye(diffa, uv)`, so no new helper is needed beyond a second mask sampler.

### Per-material constants (gw2Vectors; model 2286752 / 2485874)

| AMAT | bot (scal, ptspd, dist, ptstr, scru, scrv, mult) | mid (…) | top (…) | colours |
|---|---|---|---|---|
| 2286749 | 1, 0.02, 0.3, 0.15, 0, 0.2, 0.3 | 1, 0.05, 0.15, 0.5, 0, 0.1, 0.9 | 2, 0.05, -0.05, 0.3, 0, -0.05, 5 | diffa (stored as `diff`) (1, 0.192, 0.192), diffb (0.965, 0.161, 0.161) |
| 2485853 | 1, 0.02, 0.3, 0.15, 0, 0.2, 1.5 | 0.5, 0.05, 0.15, 0.5, 0, 0.1, 1 | 1, 0.05, -0.05, 0.3, 0, -0.05, 1 | diffa (1,0,0), diffab (0.607,0.103,0.103), diffb (0.231,0,0), diffbb (0.494,0,0) |
| 2286748 | bptscal 1, btptspd 0.05, botdist 0 / 0.2, btptstr 0.5, botscal 1, botscru 0.1, botmult 1.6 | midscal 2, midscru 0.2, midssmn 0.04, midssmx 1, midmult 2 | topscal 2, tpptspd 0.2, topdist -0.15, tpptstr 0.6, topscru 0.2, topmult 3 | adpthst 1.4, aptsp 0.3, aptstr 0.6, abmpstr 1.2, amskptb 0.25, alssmin -0.05, alssmax 1.3, alstmlt 1, frsnpwr 1, alpower 2, dfade 3; colora / colorb (1,1,1), colorc (0,0,0) |

The hsmnt rows as stored are not identity: for example 2286749 hsmntd .x 0.976, hsmntb .x 0.604. They are the material's defaults; the skin's dyes presumably replace them (UNPROVEN).

### UNPROVEN

- The noise channel picks (decoded from swizzled sample destinations).
- 2286748's depth-tap list, and its `fa` reading (fresnel × noise "glass" falloff).
- That 2286748 is a shell over 2286749 (inferred from shared models and textures).
- The view-vector sign in the tangent frame (the same convention as CM_Void).

## X04 three-diffuse ramp (difacol)

Representative **2563815** (ps 30 / vs 3, 24 instr). Members: 2563815 (17 skins, all siege turtle), 2660326 (ps 30 / vs 3, 50 instr, 1 skin). Kind: mesh (unlit, transparent). Skins: 18. renderState 1099550576640 for both. That is the state the census lists for 1913772 (additive sprites): SrcAlpha / One, PROVEN 2026-12-22. Both discard below AlphaRef.

### Textures (model 2563852 mat 4)

| slot | role | UV | file |
|---|---|---|---|
| t0 | diffuse A | uv0 | 2563819 |
| t1 | diffuseb | uv1 | 2563821 |
| t2 | diffusec | uv2 | 2563817 |
| t3 | ramp (R at abs(N.V)) | | 23493 |
| t4 (2660326) | dyemask | uv0 | 643053 (placeholder (0,0,0,1)) |

VS 3: `o0.xy = TexTransform2(TEXCOORD2)`, `o0.zw = TexTransform1(TEXCOORD1)`, `o1.xy = TexTransform0(TEXCOORD0)`. Each layer has its own texTransform, so the MODL's texTransforms (if any) scroll them independently. That is the existing `_UVAnim0-2`.

### Uniforms (cb0)

AlphaRef, difacol, difbcol, difccol. 2660326 adds hsmnta..n (sequential).

### What it computes (2563815)

```hlsl
float  r  = t3(abs(dot(N, V))).r;                    // view ramp
float4 A  = t0(uv0), B = t1(uv1), C = t2(uv2);
float  y  = lerp(B.a, A.a, A.a);
       y  = lerp(C.a, y, B.a);                       // alpha: A over B over C
float3 rgb = 2*(A.rgb*difacol.rgb + B.rgb*difbcol.rgb + C.rgb*difccol.rgb);
float  a  = y * r;
clip(a - AlphaRef);
out = float4(rgb * (1 - fog), a);
```

**The essence:** three independently UV'd (and possibly scrolled) textures, each tinted by its own colour, are summed ×2. Their alphas are layered and shaped by a view-angle ramp. The turtle's glowing shell pattern goes through this shader (by model count; UNPROVEN which part).

### Members

**2660326:** after the clip, the summed colour is dyed with the **averaged** dye by the dyemask at uv0, then `× saturate(4 × lum(rgb undyed))` (the mount-particle dye form, averaged). Stored colours are red: difacol (0.137, 0.046, 0.046), difbcol (0.412, 0.073, 0.073), difccol (0.125, 0, 0). The dyemask is the (0,0,0,1) placeholder, so in effect this is ch4 on red data.

### Castlemist coverage

- The base layer A: `_MainTex` (`_MainTexUV 0`), `_Color` = 2 × difacol (gamma; unlit).
- View ramp on the alpha: `_UseRamp` + `_RampTex` (R at abs(N.V)).
- Alpha test: `_AlphaTest` / `_Cutoff` (GW2's AlphaRef is runtime; the importer's default).
- Unlit: `_Unlit`. Per-layer UV scroll: `_UVAnim0-2`.
- Dye of the result (2660326): `_UseDye` (CM_Dye averaged) + the `× sat(4 lum)` factor, which the mesh path lacks (it exists as `_PtcDye4` in the particle shader only).

MISSING:

- The B and C layers and the alpha layering. Proposed `_UseTriLayer` "three tinted layers" (GW2 2563815). It reuses existing UV-selectable textures that this unlit material never needs: B → `_InteriorTex` (`_InteriorUV 1`), C → `_ScreenTex` (`_ScreenUV 2`). **0 new texture properties**. Two new colours: `_TriColB`, `_TriColC`.

  ```hlsl
  half4 A = base;                                   // _MainTex x _Color (= 2 difacol)
  half4 B = CM_TEX(_InteriorTex, uvB), C = CM_TEX(_ScreenTex, uvC);
  rgb = A.rgb + 2*B.rgb*_TriColB.rgb + 2*C.rgb*_TriColC.rgb;   // gamma; to linear after
  a   = lerp(C.a, lerp(B.a, A.a, A.a), B.a);         // then x ramp (_UseRamp), clip (_AlphaTest)
  if (_TriLum > 0.5) rgb = CM_Dye(rgb) * saturate(4*dot(rgb_undyed, half3(0.3,0.59,0.11)));   // 2660326
  ```

- The blend: straight SrcAlpha with additive destination (1099550576640 = SrcAlpha / One, PROVEN 2026-12-22, see "Render state words" above). Set by the preset; no shader change.

### Per-material constants (gw2Vectors)

| AMAT | difacol | difbcol | difccol | notes |
|---|---|---|---|---|
| 2563815 (models 2563852 / 2660212 / 2660225) | (0.046, 0.137, 0.070) | (0.073, 0.412, 0.098) | (0.067, 0.125, 0) | green shell glow; texTransforms from the MODL (not in records.json) |
| 2660326 (2660353 mat 4) | (0.137, 0.046, 0.046) | (0.412, 0.073, 0.073) | (0.125, 0, 0) | dyed via ch4 rows, from the skin's dyes |

### UNPROVEN

- (Settled: 1099550576640 = SrcAlpha / One.)
- Whether the MODL texTransforms animate these layers (records.json does not carry them; check the export's `texTransforms[]`).
- That this is the turtle shell's glow (by skin count only).

## X05 zodiac screen (zotile)

Representative **2563814** (ps 11 / vs 0, 35 instr). Members: 2563814 (11 skins), 2576522 (ps 11 / vs 0, 38 instr, 5 skins). Kind: mesh (unlit, transparent). Skins: 16.

- 2563814: renderState 103161856 (premultiplied output: rgb and alpha both × the mask; fits One / InvSrcAlpha).
- 2576522: renderState 69476352 (the "soft additive" state of 2069688; output rgb × a).

Both PROVEN 2026-12-22: One / InvSrcAlpha and One / InvSrcColor.

The **zodiac / starfield** look: a screen-space "background" (a star / nebula field) seen through a UV1 mask, perturbed. It is GW2 particle family 8 "nebula" (728777) on a **mesh**, with a view ramp in place of the vertex colour. The same textures (1601645 background, 1764080 mask) appear in the lit zodiac family M10.

### Textures (model 2660212 mat 3)

| slot | role | UV / space | file |
|---|---|---|---|
| t0 | perturb (RG) | uv0 × uvss.z + frac(t uvss.xy) | 56143 |
| t1 | mask (RGB) | uv1 + perturb × perturb.x | 1764080 |
| t2 | background (RGB) | **screen** uv × zotile + scroll | 1601645 (2576522 on 2660353: 511461) |
| t3 | ramp (RGB at abs(N.V)) | | 1010355 |
| t12 | scene depth | screen | |

VS 0: `o0.xy = TexTransform0(uv0)`, `o0.zw = TexTransform1(uv1)`, `o1.xyz` = view-space position (w = depth), `o2.xyz` = view normal.

### Uniforms (cb0)

ScreenDims 0, Time 1, TexelOffset 2, glow 4, screenu 5, screenv 6, zotile 7, uvss 8, zodpert 9, color 10, perturb 11, depfade 12.

### What it computes (2563814)

```hlsl
float  soft = smooth01(saturate((sceneDepth - depth) / depfade.x));
float2 p    = t0(uv0 * uvss.z + frac(t * uvss.xy)).xy * 2 - 1;
float3 M    = t1(uv1 + p * perturb.x).rgb * color.w * soft;
float3 R    = t3(abs(dot(N, V))).rgb;
float2 s    = screenUV + t * float2(screenu.x, screenv.x);       // GW2 screen uv (v down)
float3 B    = t2(s * zotile.x + p * zodpert.x).rgb * color.rgb * 2 * glow.x;
float3 MR   = M * R;
out = float4(MR * B, MR.r) * (1 - fog);                           // premultiplied
```

**The essence:** a screen-locked, slowly scrolling starfield (background × colour × 2 × glow), cut out by a perturbed UV1 mask (each RGB channel separately), shaded by a view-angle ramp, with alpha = mask.r × ramp.r.

### Members

**2576522:** the same, then `× 1.5` on rgb and alpha, and rgb × alpha once more: `out = (1.5 MR B × 1.5 MR.r, 1.5 MR.r)`. The second blend (69476352) suits that.

### Castlemist coverage

- The particle shader has the core: family 8 (`_PtcShader 8`: `_LayerTex` background at screen uv × `_ScreenTile` + `_PerturbTex` (uv0 uvss.z + frac(t uvss.xy)) × `_BasePtrb`, `_PtcUVSS`). But that shader is for particle streams: no mesh normal (no abs(N.V) ramp), and no UV1 mask with a perturb.
- In `Castlemist/GW2`:
  - perturb: `_PerturbTex` / `_PerturbUV 0` / `_PerturbSigned`, `_PerturbScroll` (uvss.xy), but not the uvss.z scale;
  - mask: `_MaskTex` / `_MaskUV 1` / `_MskPtrb` = perturb.x;
  - view ramp: `_RampTex` + `_RampRGBA` (the ramp multiplies the whole colour, 80417);
  - soft: `_SoftFade` / `_DepDist` = depfade × unity scale;
  - unlit: `_Unlit`.
- **No screen-space background on meshes.** `_UseScreenLayer` is a UV-space "screen" blend, not screen-space.

MISSING: `_UseScreenBg` "zodiac screen background" (GW2 2563814 / 2576522). It reuses `_ScreenTex` as the background sampler (its UV-space screen blend is off here): **0 new texture properties**. New floats or vectors: `_ScreenBg` = (zotile, screenu, screenv, zodpert), `_ScreenBgGlow` = (color.rgb × 2 × glow, color.w), `_PerturbScale` = uvss.z (or fold uvss.z into `_PerturbTex_ST`), `_ScreenBgMode` (0 2563814, 1 2576522).

```hlsl
float2 p  = (CM_TEX(_PerturbTex, uv0 * uvss.z + frac(_Time.y * uvss.xy)).xy * 2 - 1);   // existing perturb with a scale
half3  M  = CM_TEX(_MaskTex, uv1 + p * _MskPtrb).rgb * _ScreenBgGlow.w * soft;
half3  R  = CM_TEX(_RampTex, abs(dot(n, v)).xx).rgb;
float2 s  = CM_GW2ScreenUV(screenPos) + _Time.y * _ScreenBg.yz;                          // v down as GW2
half3  B  = CM_TEX(_ScreenTex, s * _ScreenBg.x + p * _ScreenBg.w).rgb * _ScreenBgGlow.rgb;
half4  o  = half4(M * R * B, M.r * R.r);
if (_ScreenBgMode > 0.5) { o *= 1.5; o.rgb *= o.a; }
return o;   // gamma: colour to linear after; fog to black (premultiplied)
```

The Mists-vault fx-cubemap / nebula ports are the nearest precedents.

Note the token-decode quirk: materials.json carries these as **`xotile`** and **`xodpert`**. The base-23 alphabet has no z; the importer already falls back from `zotile` to `xotile` for the nebula family.

### Per-material constants (gw2Vectors, all instances identical)

glow 2, screenu 0, screenv 0.02, zotile (`xotile`) 3, uvss (0.02, 0.1, 1, 0), zodpert (`xodpert`) 0.05, color (0.651, 1, 0.404, 1), perturb 0.009, depfade 17. Only `.x` of glow / screenu / screenv / zotile is read (their yzw hold -1.07e8 garbage).

### UNPROVEN

- The renderStates.
- Screen uv orientation (GW2 v down vs Unity's) and how the tiling reads in VR (each eye gets its own screen uv: the field will not be stereo-consistent, as the particle nebula already is not).
- The ramp is RGB (the ramp texture's channels used separately).

## X06 perturb ramp (diffade / difptrb)

Representative **2329258** (ps 30 / vs 3, 57 instr). Members 2329258, 2419094, 1634261, 2038683, 2789610,
2485852, 2332256. Kind: unlit transparent mesh FX. Skins: 18 (8 + 3 + 2 + 2 + 1 + 1 + 1). renderState
69476352 on the representative (the state the export maps to "Soft Additive" for 2069688; output is
premultiplied `(rgb·a, a)`; the factors are One / InvSrcColor, PROVEN 2026-12-22, see "Render state words" above).

The family is not one shader: it is one *shape* ("base × ramp(|N.V|) × base.a × diffade × soft fade",
optionally perturbed and dyed) in three sub-groups:

- **X06a** ramp-faded dyed colour: 2329258, 2419094, 2789610, 2485852;
- **X06b** the 574526 perturb-mod glow kin: 1634261, 2038683;
- **X06c** noise-stepped two-colour: 2332256.

### Textures (2329258, model 2329282 mat 6)

| slot | role | UV | fileId |
|---|---|---|---|
| t0 | diffuse (role token unnamed) | UV0 | 2329268 |
| t1 | perturb | UV1 | 1762666 |
| t2 | ramp (by \|N.V\|) | -- | 19808 |
| t3 | dyemask | UV0 | 643053 (the (0,0,0,1) placeholder: only ch4) |
| t12 | scene depth (role 35) | screen | engine |

VS 3: `o0.xy = TexTransform1(TEXCOORD1)`, `o0.zw = TexTransform0(TEXCOORD0)`; `o1.x` view depth, `o1.yzw`
view vector, `o2` normal, `o3.w` fog.

### Uniforms (cb0 register)

ScreenDims 0, TexelOffset 1, hsmnta 3, perturb 4, hsmntd 5, hsmntg 6, hsmntl 7 (the R rows of ch1-4),
hsmntb/e/h/m 8-11 (G rows), hsmntc/f/i/n 12-15 (B rows), diffade 16, depdist 17.

### What it computes (2329258)

```hlsl
float2 p  = t1(uv1).xy * 2 - 1;                          // signed perturb
float4 T  = t0(uv0 + p * perturb.x);
float4 K  = t3(uv0); float s = dot(K, 1);
float3 C  = lerp(dyeAvg(T.rgb, K / s), T.rgb, 1 - min(s, 1));   // averaged dye (the saddle / eye form)
float  a  = T.a * t2(|dot(N, V)|.xx).r * diffade.x;      // view ramp
a *= smooth01(saturate((sceneDepth - depth) / depdist.x));
out = float4(C * a * (1 - fog.w), a);                    // premultiplied, fog to black
```

### Members

- **2419094** (3 skins, ps 30, renderState 0, transparent flag off): perturb at UV1 × `perturb.x` ×
  **perturbmask(uv0).rg** (t4); colour = dyed T.rgb × **ramp.rgb** × T.a × diffade × **mask(uv0).rgb** (t5)
  × soft (depdist 50); **alpha written 0** (an additive look; state 0 sets no blend; why alpha is 0 is UNPROVEN).
- **2789610** (1 skin, ps 30, no perturb, no depth fade): c = 2 × mod(uv1).rgb (t1) × T(uv0).rgb, dyed
  with the **sequential** chain (ch1, ch2 on the undyed colour; ch3, ch4 on the post-ch2 colour), then ×
  **saturate(4·lum(T.rgb))**, × ramp(|N.V|).r (t2, the 'diffuse' role 218011) × T.a × diffade; premultiplied.
  The placeholder dyemask makes it `rows4(2·T·mod)`.
- **2485852** (1 skin, ps 24 / vs 0, additive 1099550576640, AlphaRef discard on T.a): perturb at
  `uv1 + Time·ptrscro.xy`, × perturbmask(uv0).rg × `perturb.x`; base at that + `Time·difscro.xy`; an
  unnamed t6 at the base UV read as a normal map: `lt = saturate(1 - n·shSunData.xyz) · ltamt.x`; mask(uv0
  + Time·mskscr + p·pmask.x).rgb; colour = dyed T.rgb (dyemask at **UV2 + Time·dyescr**) × ramp.rgb × T.a
  × diffade × mask.rgb × soft (depdist) × lt; alpha = T.a.
- **1634261** (2 skins, ps 30, 43 instr; no dye) and **2038683** (2 skins, ps 11, 34 instr; no dye): see
  X06b below.
- **2332256** (1 skin, ps 30, 85 instr, 103161856): see X06c below.

### X06b: 1634261 / 2038683 (the 574526 kin)

Textures: t0 diffuse UV0, t1 perturb UV1, t2 mod UV2, t3 mask UV3, t4 ramp; t12 depth.
Uniforms 1634261: mskptrb 3, modptrb 4, difptrb 5, diffade 6, depdist 7, angler 8.
Uniforms 2038683: modxcol 3, modptrb 4, difcol 5, difptrb 6, diffade 7, depdist 8.

```hlsl
float2 p = t1(uv1).xy * 2 - 1;
float  R = t4(|N.V|.xx).r;
// 2038683: the perturbed base gives alpha, the plain one colour (exactly 574526)
float  Ta = t0(uv0 + p * difptrb).a;           float3 Tc = t0(uv0).rgb * difcol.rgb;
// 1634261: the other way round: alpha plain, colour perturbed
//   Ta = t0(uv0).a;                              Tc = t0(uv0 + p * difptrb).rgb;
float2 M = t3(uv3 /* 1634261: + p * mskptrb */).rg;
float  a = R * Ta * diffade * M.g * soft(depdist);
a *= pow(|N.V|, angler);                         // 1634261 only (angler 0.3)
float3 mod = t2(uv2 + M.r * p * modptrb).rgb /* 2038683: * modxcol.rgb */;
out = float4(2 * Tc * mod * a * (1 - fog.w), a);
```

### X06c: 2332256

Textures: t0 'mask' 1875416 as the colour, UV0; t1 the same file as the alpha mask, UV1; t2 ramp; t3
unnamed signed offset map, UV3; t4 noise, UV2; t5 perturb, UV2; t6 dyemask placeholder.

```hlsl
float2 pp = t5(uv2 * ptrbscl + Time * float2(ptrbu.x, ptrbv.x)).rg;      // UNSIGNED perturb
float2 n  = t4(uv2 + Time * float2(noiseu.x, noisev.x) + pp * ptrbamt.x).rg;
float  k  = smooth01(saturate((n.r - colmin.x) / (colmax.x - colmin.x)));
float3 C  = lerp(colora.rgb, colorb.rgb, k);
float2 d  = t3(uv3).rg * 2 - 1;
float4 T  = t0(uv0 + pp * difptr.x + d * difptrb.x);
float3 c  = dyeAvg(2 * C * T.rgb);
float  m  = t1(uv1 + (pp - 0.5) * mskptrb.x + (n - 0.5) * nseamt.x).r;
float  a  = t2(|N.V|.xx).r * T.a * m * soft(depfade) * diffade.x;
out = float4(c * a, a) * (1 - fog.w);
```

### Castlemist coverage

| part | existing switch |
|---|---|
| 2329258 whole | `Castlemist/GW2` generic path: `_Unlit 1`; perturb (`_PerturbTex`, `_PerturbUV 1`, `_PerturbSigned 1`, `_BasePtrb` = perturb.x); `_UseDye 1` (CM_Dye is the averaged form; `_DyeMask` = the placeholder, `_Dye4R/G/B` = ch4 rows); `_UseRamp 1` (`_RampTex`, R at (f, 1-f)); `_AlphaScale` = diffade; `_SoftFade 1`, `_DepDist`; `_AlphaPremultiply 1`; blend from materials.json |
| 2789610 | same path + `_UseDetailMod` (mod at UV1, ×2) before the dye (the order matches); MISSING the luminance gate |
| 2419094 | MISSING: perturbmask on the offset; colour × ramp.rgb × mask.rgb (the mask block is one channel into alpha) |
| 2485852 | MISSING: scrolled perturb/base/mask/dyemask, the sun term from t6 |
| 2038683 | `_UseFresnel 1`, `_FrMode 3` (574526: perturbed alpha, plain colour, mask.g alpha, mask.r gates the mod perturb, ×2); MISSING difcol × modxcol tint and the soft fade |
| 1634261 | `_FrMode 3` with MISSING: swapped perturb (colour perturbed, alpha plain), mask UV + p·mskptrb, `pow(|N.V|, angler)`, soft fade |
| 2332256 | nothing close: MISSING whole |

Proposed (all floats/vectors, **0 new texture properties**):

1. `_DyeLumGate` (float, generic path, after CM_Dye): `1` → `rgb *= saturate(4·lum(T.rgb))` (2789610: the
   raw base sample), `2` → `saturate(4·lum(pre-dye colour))` (X07's 2660226). Same as the particle
   `_PtcDye4` gate.
2. Extend `_FrMode 3` (574526) with: `_FrTint` (vector, default white: difcol·modxcol), `_FrSoft`
   (= `_FrDepdist` > 0 turns on the soft fade), `_FrSwap` (float: 1 = colour perturbed, alpha plain),
   `_FrPerturbAmt.z` (mskptrb: the mask UV offset), `_FrAngler` (float, 0 = off: `a *= pow(|N.V|, angler)`).
   ```hlsl
   float2 p = pt.rg * 2 - 1; float2 pg = float2(p.x, -p.y);
   half4 Tp = tex(_MainTex, ub + pg * difptrb), T0 = tex(_MainTex, ub);
   half  Ta = _FrSwap ? T0.a : Tp.a;  half3 Tc = (_FrSwap ? Tp.rgb : T0.rgb);
   half2 K  = tex(_FrMask, uvM + pg * _FrPerturbAmt.z).rg;
   half3 M  = tex(_DetailMod, uvMod + pg * K.r * modptrb).rgb;
   half  a  = Ta * ramp.r * diffade * K.g * (_FrDepdist > 0 ? soft(_FrDepdist) : 1)
            * (_FrAngler > 0 ? pow(|N.V|, _FrAngler) : 1);
   out = (2 * M * Tc * _FrTint.rgb * a, a);
   ```
3. `_FrMode 5` "ramp colour" for 2419094 / 2485852 (extends mode 4, 2261284's form, which already does
   `w = ramp.rgb × T.a × diffade × soft`, `rgb = w T.rgb`): + `T.rgb` dyed (call CM_Dye), `× mask.rgb`
   (`_FrMask` at `_FrMaskUV` + scroll), the perturb × `perturbmask.rg` (`_MaskTex` at `_MaskUV`, as a 2-channel
   gate), scrolls `_FrScroll` (ptrscro.xy, difscro.xy) and `_FrScroll2` (mskscr.xy, dyescr.xy), alpha `0`
   (2419094) or `T.a` (2485852). The t6 sun term of 2485852 (`saturate(1 - n·L)·ltamt.x`) is optional;
   use `_BumpMap` if kept (1 skin: leave it out, UNPROVEN either way).
4. 2332256 (1 skin): `_FrMode 6` "noise two-colour"; textures reuse `_MainTex` (t0), `_FrMask` (t1),
   `_FrRamp` (t2), `_FrPerturb` (t3 signed offset), `_DissolveTex` (t4 noise), `_PerturbTex` (t5),
   `_DyeMask`; vectors `_FrColA`, `_FrColB` (colora / colorb), `_FrNoise` (noiseu, noisev, ptrbamt,
   nseamt), `_FrPtrb` (ptrbu, ptrbv, ptrbscl, difptr), `_FrStep` (colmin, colmax). Low priority.

### Per-material constants (materials.json gw2Vectors; dye rows from the skin's dye channel 4)

| AMAT | values (records.json, first instance) |
|---|---|
| 2329258 | perturb 0.05, diffade 0.1 / 0.2, depdist 5 |
| 2419094 | perturb 0.05, diffade 0.75 / 0.6, depdist 50 |
| 2789610 | diffade 1 |
| 2485852 | ptrscro (0.04604, 0.0884), perturb 0.01, difscro 0, dyescr 0, mskscr 0, pmask 0.005, depdist 0 (no fade), ltamt 1, diffade 1 |
| 1634261 | difptrb 0.1, modptrb 0.165, mskptrb 0.1, diffade 0.5, depdist 17, angler 0.3 |
| 2038683 | difptrb 1, modptrb 1, difcol white, modxcol (0.561, 0.922, 1), diffade 2.5, depdist 3 |
| 2332256 | difptrb 0.165, difptr 0.1, ptrbscl 1, ptrbu 0, ptrbv 0.2, ptrbamt 0.0855, noiseu 0.0614, noisev 0.1047, colmin 0, colmax 1, colora (1,0,0) (key `color`), colorb (0.843, 0.137, 0.137), mskptrb 0.079, nseamt 0.1, depfade 8, diffade 0.611 |

The hsmnt rows in the materials are defaults (identity, or ch4 G/B rows zero in 2419128): the dyed look
needs the skin's ch4 rows, as for the nian (gw2-mount-shaders.md).

### UNPROVEN

- (Settled: the blend factors of renderStates 69476352, 0, 1099550576640, 103161856. PROVEN 2026-12-22, see "Render state words" above.)
- 2419094 writes alpha 0 under renderState 0: read as additive, not checked.
- The generic path's perturb has no GW2 v flip (`_FrMode` uses `(p.x, -p.y)`); which is right for these
  meshes is unchecked.
- 2485852's t6 as a normal map and its `shSunData.xyz` as a light direction.
- `depdist 0` (2485852) gives `div_sat(x, 0)`: no fade when in front; kept as "no fade".
- Keys with a trailing `a` lose it in the decoded constant names (`color` for colora): see the family
  report.

## X07 repcolr ramp

Representative **2323863** (ps 30 / vs 3, 15 instr). Members 2323863, 2660226. Kind: unlit additive mesh FX.
Skins: 13 (11 + 2). renderState 1099550576640 (the export's "Additive" for 1913772; SrcAlpha / One,
PROVEN 2026-12-22, see "Render state words" above: the shader writes straight colour and alpha).

### Textures (2323863, model 2563852 mat 15)

| slot | role | UV | fileId |
|---|---|---|---|
| t0 | diffuse (unnamed token) | UV0 | 2563849 |
| t1 | ramp (by \|N.V\|) | -- | 23513 |
| t2 (2660226 only) | dyemask | UV0 | 643053 placeholder (0,0,0,1) |

VS 3: `o0.xy = TexTransform0(TEXCOORD0)`; o1 view vector, o2 normal, o3.w fog.

### Uniforms (cb0 register)

2323863: AlphaRef 0, repcolr 2, repfade 3. 2660226: AlphaRef 0, hsmnt rows 2, 4-14 (grouped per
output row: a 2, d 4, g 5, l 6 / b e h m 7-10 / c f i n 11-14), repcolr 3, repfade 15.

### What it computes (2323863)

```hlsl
float4 T = t0(uv0);
float  a = t1(|N.V|.xx).r * T.a * repfade.x;
clip(a - AlphaRef);
out = float4(2 * T.rgb * repcolr.rgb * (1 - fog.w), a);
```

### Members

- **2660226**: the same, then `c = 2·T.rgb·repcolr`, averaged dye `dyeAvg(c)` (placeholder → `rows4(c)`), ×
  `saturate(4·lum(c))` (the luminance of the **undyed** `c`, not of T).

### Castlemist coverage

| part | existing switch |
|---|---|
| base × colour | `_MainTex`, `_Color` = 2 × repcolr (set raw as a vector; the product converts exactly in linear) |
| ramp alpha | `_UseRamp 1`, `_RampTex` (R at (f, 1-f)) |
| fade | `_AlphaScale` = repfade |
| AlphaRef | `_AlphaTest 1`, `_Cutoff` = AlphaRef (runtime engine value, not in the export: 1/255 as the README's particles) |
| unlit, additive | `_Unlit 1`, blend from materials.json, `_AdditiveFog 1` |
| dye (2660226) | `_UseDye 1`, `_DyeMask` placeholder, `_Dye4R/G/B` |
| lum gate (2660226) | MISSING: `_DyeLumGate 2` (proposed in X06: `rgb *= saturate(4·lum(pre-dye colour))`) |

Status: 2323863 covered by existing switches; 2660226 needs the `_DyeLumGate` float. **0 new texture
properties.**

### Per-material constants

| AMAT | values |
|---|---|
| 2323863 | repcolr (0.098, 0.349, 0.129) (green), repfade 1 |
| 2660226 | repcolr (0.349, 0.252, 0.098), repfade 1; hsmnt rows: the skin's ch4 dye |

### UNPROVEN

- (Settled: 1099550576640 = SrcAlpha / One, alpha ref 1. PROVEN 2026-12-22, see "Render state words" above.)
- AlphaRef's runtime value.
- Whether `_Color` × 2 should be fed as a gamma colour (Unity linearises a Color property) or a raw vector:
  GW2 multiplies in gamma; the product matches either way only if both factors convert the same way.

## X08 pulse (esize)

Representative **1875309** (ps 11 / vs 0, 62 instr). Members 1875309, 2485759. Kind: unlit transparent mesh
FX (a travelling energy band). Skins: 7 (6 + 1). renderState 103161856 (One / InvSrcAlpha, premultiplied:
the export's "Transparent" preset for 2109997; PROVEN 2026-12-22, see "Render state words" above).

### Textures (1875309, model 1875325 mat 3)

| slot | role | UV | fileId |
|---|---|---|---|
| t0 | noise (unnamed token; its .g is read) | UV0 | 1875313 |
| t1 | ramp (by \|N.V\|) | -- | 534596 |
| t2 | dyemask (a real one) | UV0 | 1875137 (1964330: the same) |

VS 0: `o0.xy = TexTransform0(TEXCOORD0)`; o1 view, o2 normal, o3.w fog.

### Uniforms (cb0 register)

Time 0, fscollu 2, pscale 3, fscollv 4, perturb 5, pulse 6, esize 7, hsmnta..n 8-19 (per channel: ch1
8-10, ch2 11-13, ch3 14-16, ch4 17-19). 2485759 adds difcol 2 and shifts the rest by one.

### What it computes (1875309)

```hlsl
float n  = t0(uv0 * pscale.x + Time * float2(fscollu.x, fscollv.x)).g;
float v  = uv0.y + n * perturb.x - perturb.x / 2;        // the band's position, wobbled
float y  = frac(Time * pulse.x) + v;                       // travels along v once a 1/pulse s
float f  = floor(y);
float e  = clamp(pow(|y|, esize.x), 0.2, 1);
float band = saturate(2 * e * (1 - f) - 0.4);              // the leading edge
float tail = saturate(f * floor(1 - v * f));
float k  = band + tail;
float3 c0 = float3(k, 0, 0);                               // red data (2485759: k * difcol.rgb)
float4 K  = t2(uv0);                                       // sequential dye, as the fur
float3 c1 = lerp(c0, rows1(c0), K.r);
float3 c2 = lerp(c1, rows2(c0), K.g);
float3 c3 = lerp(c2, rows3(c2), K.b);
float3 C  = lerp(c3, rows4(c2), K.a);
float3 R  = t1(|N.V|.xx).rgb;
out = float4(k * C * R, 0.5 * k * R.r) * (1 - fog.w);
```

### Members

- **2485759**: identical except `c0 = k·difcol.rgb` instead of `(k, 0, 0)` (1875309 = difcol (1, 0, 0)).
  Its rows chain then works on a full colour (`dp4` with w = 1).

### Castlemist coverage

Nothing covers it: no existing block makes a procedural band from `frac(Time·pulse) + v`. The dye is the
**sequential** chain (CM_Dye is the averaged one); with a real dyemask the two differ where channels overlap.

Proposed new mode `_UsePulseBand` (GW2.shader, unlit, SrcAlpha / InvSrcAlpha), **0 new texture properties**:
`_MainTex` = noise (t0, read .g), `_RampTex` = ramp, `_DyeMask` = dyemask, `_Dye1..4R/G/B` rows. Two vectors:
`_PbA` = (fscollu, fscollv, pscale, perturb), `_PbB` = (pulse, esize, 0, 0); `_PbColor` = difcol (default
(1,0,0)).

```hlsl
float2 g  = CM_FireG(uv0);                                 // GW2 UV space (v down)
float  n  = CM_FIRE_TEX(_MainTex, g * _PbA.z + _Time.y * _PbA.xy).g;
float  v  = g.y + (n - 0.5) * _PbA.w;
float  y  = frac(_Time.y * _PbB.x) + v, f = floor(y);
float  k  = saturate(2 * clamp(pow(abs(y), _PbB.y), 0.2, 1) * (1 - f) - 0.4) + saturate(f * floor(1 - v * f));
half3  C  = CM_DyeSeq(k * _PbColor.rgb, uv0);              // new helper: the sequential chain (fur form)
half3  R  = CM_TEX_CLAMP(_RampTex, float2(f_nv, 1 - f_nv)).rgb;
o = half4(k * C * R, 0.5 * k * R.r);                       // gamma -> linear for rgb in a linear project
```

`CM_DyeSeq` is shared with the fur port (gw2-mount-shaders.md section 1 notes the chain is needed).

### Per-material constants

| AMAT / material | fscollu | fscollv | pscale | perturb | pulse | esize | difcol |
|---|---|---|---|---|---|---|---|
| 1875309 (1875325 m3) | 0.1 | -0.1 | 1 | 0.3 | 1 | 30 | -- |
| 1875309 (1964330 m4) | 0.1 | -0.16 | 1 | 0.38 | 1.2 | 25 | -- |
| 2485759 (2485770 m3) | 0.15 | -0.13 | 1 | 0.3 | 1.35 | 110 | (1, 0.349, 0.349) |

`esize` appears in the decoded constants as `esixe` (the token decoder's alphabet has no `z`): the importer
must look up that key. Dye rows: all four channels from the skin (a real dyemask).

### UNPROVEN

- `Time` units and the v direction (GW2 v down assumed, so the band runs toward v = 1).
- The meaning of `tail` (`saturate(f·floor(1 - v·f))`): read literally; it is 0 for f = 0.
- (Settled: 103161856 = One / InvSrcAlpha. PROVEN 2026-12-22, see "Render state words" above.)

## X09 blend / fresnel FX (a bag)

Members 1996480, 1996481, 2069377, 2508322. Kind: unlit transparent mesh FX. Skins: 51 (23 + 26 + 1 + 1).
Three of them (1996480, 1996481, 2069377) read a **"blend" palette texture at (blndcol.x, 1)**: a colour
picked from a gradient by a scalar constant. All three are roller-beetle materials (census: RB); blndcol is
0 as stored, so the game probably drives it at runtime (a speed / boost colour; UNPROVEN, not traced).

Shared new mode proposed for 1996480 + 2508322 + 1996481: `_UseBlendPalette` with `_BpMode` 0 / 1 / 2
(below). **0 new texture properties** (reuses `_MainTex`, `_SlFresnel`, `_TwirlRamp`, `_RampTex`, `_MaskTex`,
`_PerturbTex`, `_DissolveTex`, `_DyeMask`).

### X09.1 1996480 (23 skins): scrolled taps over a fresnel-blended palette rim

ps 11 / vs 0, 50 instr. renderState 1099617947648 (SrcAlpha / InvSrcAlpha, the flow particles' state;
PROVEN 2026-12-22, see "Render state words" above). AlphaRef discard.

| slot | role | UV | fileId (1996517 mat 0 / mat 2) |
|---|---|---|---|
| t0 | diffuse (its **alpha** only is read) | UV0 | 958179 / 1996487 |
| t1 | fresnel (by \|N.V\|) | -- | 88474 |
| t2 | blend palette | (blndcol.x, 1) | 1996489 |
| t12 | scene depth | screen | |

Uniforms: ScreenDims 0, Time 1, AlphaRef 2, TexelOffset 3, texmod 5, blndcol 6, uva 7, uvb 8, depth 9,
rima 10.

```hlsl
float s    = smooth01(saturate((sceneDepth - depth) / depth.x));      // depth.x = 0 as stored -> s = 1 when in front
float band = smooth01(saturate((1 - s) / 0.7)) * smooth01(min(s * 3.333, 1));   // an intersection band
float f    = t1(|N.V|.xx).r;
float4 B   = float4(t2(float2(blndcol.x, 1)).rgb * texmod.x, texmod.x);
float4 C   = lerp(rima, B, f) + band * rima;   C.a *= s;
float  m   = t0(uv0 * uva.xy + frac(Time * uva.zw)).a + t0(uv0 * uvb.xy + frac(Time * uvb.zw)).a;
float4 o   = m * B * s + C;
clip(o.a - AlphaRef);
out = float4(o.rgb * (1 - fog.w) + fog.rgb, o.a);                       // fogged to the fog colour
```

Proposed `_BpMode 0` (GW2 UV space for the scrolls, as the fire ports):

```hlsl
half4 B = float4(CM_TEX_CLAMP(_TwirlRamp, float2(_BpBlend, 0)).rgb * _BpTexmod, _BpTexmod);   // palette; GW2 v 1 = Unity 0
half4 C = lerp(_BpRim, B, CM_TEX_CLAMP(_SlFresnel, float2(nv, 1 - nv)).r) + band(s) * _BpRim; C.a *= s;
half  m = tex(_MainTex, uvA).a + tex(_MainTex, uvB).a;   // uvA/B = g * _SlUvA.xy + frac(t * _SlUvA.zw) ... (reuse _SlUvA / _SlUvB)
half4 o = m * B * s + C;  clip(o.a - _Cutoff);
```

Constants (1996517 mat 0): texmod 0.5, blndcol 0, uva (2, 1, 0.1, -0.75), uvb (3, 2, -0.5, -1), depth.x 0,
rima (0.68, 0.68, 0.68, 1). Mat 2: texmod 1, uva (0.75, 0.375, 0, -0.05), uvb (0.5, 0.5, 0, 0.05), rima white.
The decoded keys are **`uv`** (uva) and **`rim`** (rima): the decoder drops a trailing `a`.

### X09.2 2508322 (1 skin): the same rim, textureless (move into `_BpMode 0`)

ps 11, 69 instr, 1099617947648. t0 = an unnamed ramp 643656 by |N.V|, t1 dyemask placeholder.
Uniforms: AlphaRef 1, depth 4, rimcol 5, opacity 7, diffuse 8, hsmnt rows 6, 9-19.

```hlsl
float4 B = float4(opacity.x * diffuse.rgb, opacity.x);       // a constant instead of the palette
float4 C = lerp(rimcol, B, t0(|N.V|.xx).r) + band(s) * rimcol;
C.rgb = dyeAvg(C.rgb);                                        // placeholder dyemask -> rows4
float a = C.a * s; clip(a - AlphaRef);
out = float4(C.rgb * (1 - fog.w) + fog.rgb, a);
```

Same band as 1996480 (the 0.7 / 3.333 literals). In `_BpMode 0`: `_BpBlendConst 1` uses `_BpConst`
(opacity·diffuse, opacity) for B, no scroll taps (m = 0), `_UseDye 1`. Constants: depth.x 10, rimcol
(1, 0.855, 0.855, 1), opacity 0.5, diffuse (1, 0, 0) (red: the ch4 dye colours it).

### X09.3 1996481 (26 skins): noise-modulated palette glow

ps 11 / vs 0, 27 instr; additive 1099550576640; AlphaRef discard.

| slot | role | UV | fileId |
|---|---|---|---|
| t0 | mask (the colour and alpha) | UV0 | 1875416 |
| t1 | ramp | -- | 23493 |
| t2 | mask (the same file) | UV1 | 1875416 |
| t3 | noise | UV2 | 740365 |
| t4 | perturb (unsigned) | UV0 | 511685 |
| t5 | blend palette | (blndcol.x, 1) | 1996489 |

Uniforms: Time 0, AlphaRef 1, blndcol 3, nintens 4, ptrbu 5, ptrbv 6, perturb 7.

```hlsl
float4 T = t0(uv0);
float  a = t1(|N.V|.xx).r * T.a;  clip(a - AlphaRef);
float2 p = t4(uv0 + Time * float2(ptrbu.x, ptrbv.x)).xy;        // NOT x2-1
float  n = t3(uv2 + p * perturb.x).r;
float  k = lerp(nintens.x, 1, n);                                  // nintens 3: 3 where n = 0, 1 where n = 1
out = float4(2 * T.rgb * k * t2(uv1).rgb * t5(float2(blndcol.x, 1)).rgb * (1 - fog.w), a);
```

Existing: `_UseRamp` (alpha), `_AlphaTest`, `_UseMask`-like slots exist but the colour × mask(uv1).rgb ×
noise lerp × palette is MISSING. Proposed `_BpMode 1`: `_MainTex` t0, `_RampTex` t1, `_MaskTex` t2 at
`_MaskUV 1`, `_DissolveTex` t3 at `_DissolveUV 2`, `_PerturbTex` t4 (`_PerturbSigned 0`, `_PerturbScroll` =
(ptrbu, ptrbv)), `_TwirlRamp` t5; floats `_BpBlend` (blndcol.x), `_BpNoise` (nintens.x, perturb.x).
Constants: blndcol 0, nintens 3, ptrbu 0, ptrbv 0.2, perturb 0.25.

### X09.4 2069377 (1 skin): depth-band palette sprite (REASSIGN to P07)

ps 12 / vs 0, 31 instr; renderState 69476352. Uniforms: blndcol 3, deptest 4, depthe 5, glwover 6. It has
the same uniform set as P07's 1996484 (blndcol, deptest, depthe) plus glwover, and the particle family 5's
deptest/depthe band:

```hlsl
float s = smooth01(saturate((sceneDepth - depth) / deptest.x));
float band = smooth01(saturate(2 * s * (1 - s) / depthe.x));
float4 T = t0(uv0), P = t1(float2(blndcol.x, 1));
float a = band * T.a * P.a * glwover.x;
out = float4(2 * T.rgb * P.rgb * a * (1 - fog.w), a);             // premultiplied
```

Constants: deptest 46, depthe 0.2, glwover 0.9, blndcol 0. Draw it with whatever P07 proposes (a mesh on
`Castlemist/GW2` would need `_BpMode 2` = this formula; the band is the existing particle `_PtcEdge.x 1`
deptest band, CM_PtcBand). On an avatar without a depth texture the band is 0 (s = 1 → 2s(1-s) = 0): it
vanishes, as 1913772's does.

### Castlemist coverage summary

| member | status |
|---|---|
| 1996480 | needs new mode `_UseBlendPalette` `_BpMode 0` |
| 2508322 | same mode, constant colour + `_UseDye` |
| 1996481 | needs `_BpMode 1` |
| 2069377 | reassign to P07; on a mesh `_BpMode 2` |

New properties: `_UseBlendPalette`, `_BpMode`, `_BpBlend`, `_BpTexmod`, `_BpRim` (vector), `_BpConst`
(vector), `_BpNoise` (vector), `_BpDepth` (depth.x / deptest, depthe, glwover). **0 new textures.**

### UNPROVEN

- What drives `blndcol` at runtime (0 as stored: the palette's left end). Watch the beetle in game.
- The palette lookup v: GW2 samples v = 1; Unity's flipped import makes that v = 0 (assumed).
- 1996480's `depth.x` = 0 as stored: the fade is a step (1 in front of geometry); the band then never
  shows. Possibly a runtime value.
- (Settled: 1099617947648 = SrcAlpha / InvSrcAlpha, alpha ref 1. PROVEN 2026-12-22, see "Render state words" above.)

## X10 ripple

Representative **2508306** (ps 40 / vs 1, 121 instr). Members 2508306, 2508307 (ps 23 / vs 0: the same
instruction stream, other register layout). Kind: unlit alpha-blended mesh FX, AlphaRef discard.
Skins: 4 (3 + 1). renderState 1099617947648 (fogged to the fog colour, straight alpha: SrcAlpha /
InvSrcAlpha, PROVEN 2026-12-22, see "Render state words" above). Not the existing `_UseRipple` (3670906, a different formula).

### Textures (2508306, model 2508355 mat 9)

| slot | role | UV | fileId |
|---|---|---|---|
| t0 | diffuse (unnamed token) | UV0 (perturbed) | 2508347 |
| t1 | diffuseb | UV0 (perturbed) | 2508349 |
| t2 | perturb | UV3 | 560782 |
| t3 | distort | UV3 | 586865 |
| t4 | mask (B, A read) | UV2 and UV1 | 2508351 |
| t5 | glow | UV0 (perturbed) | 2508353 |
| t6 | dyemask | UV0 | 1875167 (a real one; 2563711: placeholder) |
| t7 | noise | UV3 | 2292479 |

VS: `o0.xy = UV3`, `o0.zw = UV0`, `o1.xy = UV2`, `o1.zw = UV1` (TexTransform3, 0, 2, 1).

### Uniforms (cb0 register, 2508306)

Time 0, AlphaRef 1, scrptrd 3, distscl 4, diffade 5, hsmnta 6, mincol 7, modtwox 8, pertglo 9, ptrbsca 10,
perturb 11, nsscrsc 12, noisest 13, nsestpo 14, difbmul 15, mskbglo 16, difcol 17, scrmsk 18, maskscl 19,
mskaglo 20, glofade 21, hsmntd..n 22-32, maskov 33, ripanim 34, stepodi 35.

### What it computes

```hlsl
float4 s  = frac(-Time * scrptrd);                          // two scroll offsets
float2 P  = t2(uv3 * ptrbsca.x + s.xy).xy * 2 - 1;          // perturb
float2 D  = t3(uv3 * distscl.x + s.zw).xy * 2 - 1;          // distort
float  N  = t7(uv3 * nsscrsc.z + frac(Time * nsscrsc.xy) + P * perturb.x).r;
float  k  = smooth01(saturate((N - noisest.x) / (noisest.y - noisest.x)));
float3 kk = max(k, nsestpo.xyz);                            // three floors of the noise step
float2 off = P * perturb.xz + D * perturb.yw;               // per mask tap (x/y for tap A, z/w for tap B)
float2 MA = t4(uv2 * maskscl.y + frac(Time * scrmsk.zw) + off.xy).ba * kk.y;
float2 MB = t4(uv1 * maskscl.x + frac(Time * scrmsk.xy) + off.zw - (perturb.z + perturb.w) / 2).ba;
float  gA = kk.z * MB.x;                                     // mask B .b
float  w  = MA.y * kk.z * kk.z * MB.y;                       // the ripple product
float2 uvC = uv0 + P * pertglo.z + D * pertglo.w;           // colour taps
float2 uvG = uv0 + P * pertglo.x + D * pertglo.y;           // glow tap
float4 T  = t0(uvC);
float  a0 = max(gA, maskov.x) * max(MA.x, maskov.y) * T.a * diffade.x;
float  r  = lerp(2 * a0 * w, a0, ripanim.x);                 // ripanim 1: no ripple
float  x  = saturate((r - (1 - 2 ripanim.x)) / (ripanim.x + 1 - (1 - 2 ripanim.x)));
float  A  = min(2 * smooth01(x), a0);
float  A2 = smooth01(saturate((A - stepodi.x) / (stepodi.y - stepodi.x)));
clip(A * A2 - AlphaRef);
float4 Tb = t1(uvC);
float3 C  = T.rgb + Tb.a * (2 * Tb.rgb * kk.x * difbmul.x);
C = lerp(C, mskbglo.x * MA.x * difcol.rgb, MA.y);            // mask A tint
C = lerp(C, mskaglo.x * gA * difcol.rgb, kk.z * kk.z * MB.y);// mask B glow
C = min(2 * C * modtwox.rgb, mincol.x);
C += t5(uvG).rgb * glofade.x;
C = dyeAvg(C, t6(uv0));
out = float4(C * A2 * (1 - fog.w) + fog.rgb, A * A2);
```

The register-level read of steps `MA`/`MB`/`w` follows the swizzles (`t4.zwxy` → .b, .a); the exact pairing
of `kk.y`/`kk.z` with each tap is as the listing has it but is worth a second read before porting
(UNPROVEN in detail).

### Members

- **2508307**: same normalised listing (diff empty), registers renumbered; same VS routing.

### Castlemist coverage

No existing block: `_UseRipple` (3670906) is a triplanar height ripple, `_UseFlowStep`/`_UseVoid` don't
match. Needs a **new mode** `_UseRippleMask` (GW2.shader, unlit). Its 8 maps reuse existing slots, **0 new
texture properties**: `_MainTex` (t0), `_SwB` (t1 diffuseb), `_PerturbTex` (t2), `_FrPerturb` or `_SfFlow` (t3
distort), `_MaskTex` (t4, sampled twice), `_EmissionMap` (t5 glow), `_DyeMask` (t6), `_DissolveTex` (t7 noise).
Constants as 9 vectors: `_RmScroll` (scrptrd), `_RmScale` (ptrbsca.x, distscl.x, maskscl.xy),
`_RmPerturb` (perturb), `_RmGlo` (pertglo), `_RmNoise` (nsscrsc), `_RmStep` (noisest.xy, stepodi.xy),
`_RmFloor` (nsestpo.xyz, ripanim.x), `_RmMask` (scrmsk), `_RmCol` (difcol.rgb, mincol.x), `_RmMul`
(difbmul.x, mskbglo.x, mskaglo.x, glofade.x), `_RmOver` (maskov.xy, diffade.x), plus `_DetailMod`-free
`modtwox` as `_Color`. Low priority (4 skins).

### Per-material constants (gw2Vectors; first instance of each)

2508306 (2508355 m9): mincol 1, modtwox (0.514, 0, 0), pertglo (0.01, 0.01, 0, 0), scrptrd (0.01, 0.01, 0,
0.083), ptrbsca (0.2, 0, 0, -0.194) (key **`ptrbsc`**), distscl 1, perturb (0.0225, 0, 0, 0.0449), nsscrsc
(0.0112, 0, 0.0235, 0.191), noisest (0, 0.778), nsestpo (0, 0, 0.056), difbmul 1, mskbglo 1, difcol (1,0,0),
scrmsk (0.438, 0, 0.11, 0), maskscl (1, 1), mskaglo 5, glofade 1, diffade 2, maskov (1, 1), ripanim 1,
stepodi (0, 0). The dye rows: all channels (real dyemask) from the skin. The material also stores `distort`
and `distcol` constants the colour pass does not read (another pass: UNPROVEN, probably a distortion pass).

### UNPROVEN

- `ripanim` is likely animated (a reveal): 1 as stored disables the ripple term.
- The second pass (distort / distcol constants) is not read here.
- Whether `difcol` red is meant to go through the dye (it does: the dye is applied last).

## X11 curl flow fresnel

Representative **1964227** (ps 21 / vs 0, 143 instr), the only member. Kind: **opaque, unlit** mesh
(no LightBuffer, no env cube: the colour is emitted as is; alpha = `StencilId`, i.e. a stencil tag, not a
coverage). Alpha test at `saturate(2·T.a) < 0.5`. Skins: 16. renderState 0. Census: shared by 8 mount
types (a "spectral" skin set: diffuse dimmed by flowing triplanar fresnel smoke, plus a dyed glow).

### Textures (model 1964236 mat 7)

| slot | role | UV | fileId |
|---|---|---|---|
| t0 | diffuse (unnamed token) | UV0, flowed | 1947580 |
| t1 | normal (unnamed token; .rg) | UV0, flowed | 1964232 |
| t2 | perturb | UV0 | 55655 |
| t3 | glow (.r) | UV0 | 1768274 |
| t4 | flow | UV0 | 44203 |
| t5 | mask (.r glow gate, .g perturb gate) | UV0 | 1964234 |
| t6 | fresnelmask (triplanar) | object / world position | 991283 |
| t7 | fresnelflow (triplanar) | position | 838811 |

VS 0 passes UV0, the TBN (o1..o3 with the view vector in their .w), the position (v4) and normal (v5).

### Uniforms (cb0 register)

StencilId 0, Time 1, flowspd 3, maskscl 4, curlstr 5, curlscl 6, curlspd 7, rimpowr 8, rimstr 9,
glopspd 10, gloptrb 11, baseopc 12, hsmnta..f 13-18 (dye channels 1 and 2 only).

### What it computes

```hlsl
// two-phase flow map (the fire mode 0 / water idiom)
float2 f  = (t4(uv0).rg * 2 - 1) * 0.15;
float  p0 = frac(Time * flowspd.x - 0.5), p1 = frac(Time * flowspd.x), w = abs(2 * p1 - 1);
float4 T  = lerp(t0(uv0 + f * p1), t0(uv0 + f * p0), w);
clip(saturate(2 * T.a) - 0.5);
float3 n  = normalize(lerp(unpackRG(t1(uv0 + f * p1)), unpackRG(t1(uv0 + f * p0)), w));   // z rebuilt
float3 N  = TBN(n);
float  rim = max(1 - pow(|dot(N, V)|, rimpowr.x), 0);
// triplanar curl noise, weights max((|normal| - 0.2) * 7, 0) normalised (the holo block's)
float3 tw = triW(normal);
float2 c  = (triplanar(t7, pos * curlscl.x + Time * curlspd.x, tw).rg * 2 - 1) * curlstr.x;
float3 M  = triplanar(t6, pos * maskscl.x + c + float2(0.2 * Time, 0), tw).rgb;
float4 q  = rim * rimstr.x + pow(|M|, 1.3).rgbr;              // per channel (w = the .r term)
float3 base = T.rgb * saturate(1 - q.rgb);
// glow
float2 pp = t2(uv0 + Time * glopspd.x).rg * 2 - 1;
float2 mk = t5(uv0 + pp * 0.02).rg;                           // .r glow gate, .g perturb gate
float  g  = 4 * mk.r * t3(uv0 + pp * mk.g * gloptrb.x).r;
base = saturate(base * (1 - saturate(q.rgb * g)) * baseopc.x);
base.r += 0.75 * q.r * (1 - saturate(mk.r));                  // a red rim term (dye data)
float  e  = g * (0.2 * (1 - 0.75 * q.a) + 0.75 * q.a);
float3 C  = 0.9 * rows1(base) + 0.8 * rows2(float3(e, 0, 0)); // ch1 dyes the body, ch2 the glow
out = float4(clamp(C, 0, 0.9) * (1 - fog.w) + fog.rgb, StencilId);
```

(`rows1` is fed `(base.a', base.g, base.b)` in the listing's first dp4: `r1.wyzw`, where r1.w holds the red
term's alpha copy; read as "the base colour", UNPROVEN in that detail.)

### Castlemist coverage

| part | existing |
|---|---|
| two-phase flow on the base | no generic switch (the fire mode 0 and water blocks have it internally) |
| triplanar sampling with GW2's weights | the holo block (`CM_` triplanar in `_UseHolo`) |
| rim pow | `_UseRim` is additive light, not this darkening |
| glow × mask, perturbed | the emission block (`_EmissionMap`, `_EmissionMask`, `_EmissionPtrb`) is close but adds, and does not darken the base |
| dye ch1 + ch2 (red glow through ch2) | `_UseDye` averages by a dyemask; here there is **no dyemask**: ch1 on everything, ch2 on the glow |

Status: needs new mode `_UseSpectral` (GW2.shader, `_Unlit 1`, opaque, cutout 0.5 on 2·T.a). **0 new texture
properties**: `_MainTex` (t0), `_BumpMap` raw RG (t1, `_BumpMapRawRGB 1`), `_PerturbTex` (t2), `_EmissionMap`
(t3), `_FlowTex` (t4), `_MaskTex` (t5), `_HoloScan` (t6 fresnelmask, triplanar), `_HoloFlow` (t7
fresnelflow, triplanar). Vectors `_SpA` = (flowspd, maskscl, curlscl, curlspd), `_SpB` = (curlstr, rimpowr,
rimstr, baseopc), `_SpC` = (glopspd, gloptrb, 0, 0); dye rows `_Dye1R/G/B`, `_Dye2R/G/B` (already there).

```hlsl
// GW2 UV space and GW2 world units (as _UseHolo); colour in gamma, converted at the end
... as above, with t = _Time.y, pos = world (or object) position / _UnityScale ...
o = half4(GammaToLinear(clamp(0.9 * CM_DyeRows(base, _Dye1R, _Dye1G, _Dye1B)
                            + 0.8 * CM_DyeRows(half3(e, 0, 0), _Dye2R, _Dye2G, _Dye2B), 0, 0.9)), 1);
```

### Per-material constants (1964236 mat 7; mat 8 differs in curlspd -0.1)

flowspd 0.5, maskscl 0.01, curlstr 0.7, curlscl 0.003, curlspd -0.05, rimpowr 1.5, rimstr 2, glopspd 0.05,
gloptrb 1, baseopc 0.1. One constant decodes to the empty name `''` (value 0): a token whose every digit is
`a` (a decoder artefact, see the report). Dye rows: the skin's channels 1 and 2.

### UNPROVEN

- Whether `pos` (VS v4) is object or world space, and its units (GW2 inches assumed, as the holo block).
- The per-channel pairing in `q` (the listing's `r2.xyzw` from |M.r|, |M.g|, |M.b|, |M.r|).
- `StencilId` in alpha: ignored in Unity (opaque).
- The 0.9 clamp makes the colour never reach white: read literally.

## P01 Basic dyed sprites (depfade + dyemask)

Representative **1861600** (ps 31 / vs 3, 44 instr). Members 1861600, 1861601, 2286642, 2453946, 2659965, 1862456,
1891695. Kind particle. Skins 253 (142 + 56 + 30 + 13 + 2 + 7 + 3). Blends (bgfx renderState fields, decoded with the
bgfx layout castlemist's `make_blend_state_from_bgfx` uses): 69476352 = One / InvSrcColor; 103161856 = One / InvSrcAlpha;
1099617947648 = SrcAlpha / InvSrcAlpha with alpha ref 1 (bits 40..47 hold the value 1); 0 = opaque (1891695).

Textures (1861600):

| slot | role | UV |
|---|---|---|
| t0 | diffuse (sprite) | UV0 (VS 3: `o0.xy = TexTransform0(TEXCOORD0)`, `o0.z` = view depth) |
| t1 | dyemask (1861767 on 1861600/1861601/1861599, a real map) | UV0 |
| t12 | scene depth (role 35) | screen |

Uniforms (cb0): ScreenDims 0, TexelOffset 1, hsmnta..c 3-5 (ch1 R,G,B rows), hsmntd..f 6-8 (ch2), hsmntg..i 9-11
(ch3), hsmntl..n 12-14 (ch4), depfade 15.

### What it computes (1861600)

```hlsl
float4 T  = t0(uv0);
float3 c0 = 2 * T.rgb * vc.rgb;                         // gamma
float4 K  = t1(uv0);                                    // dyemask
// SEQUENTIAL dye (the fur's chain): ch2 reads the undyed colour, ch3 and ch4 read the colour after ch2
float3 c1 = lerp(c0, rows1(c0), K.r);
float3 c2 = lerp(c1, rows2(c0), K.g);
float3 c3 = lerp(c2, rows3(c2), K.b);
float3 D  = lerp(c3, rows4(c2), K.a);
D *= saturate(4 * dot(T.rgb, float3(0.3, 0.59, 0.11)));  // luminance gate on the TEXTURE colour
float soft = smooth01(saturate((sceneDepth - depth) / depfade.x));
float a  = soft * T.a * vc.a;
out = float4(D * a * (1 - fog.w), a);                   // One / InvSrcColor: family 1's soft additive
```

`rows_n(c) = (dot(hsmntR_n, (c,1)), dot(hsmntG_n, (c,1)), dot(hsmntB_n, (c,1)))`.

### Members

| AMAT | skins | blend | differs from 1861600 | dye form | dyemask ids seen |
|---|---|---|---|---|---|
| 1861601 | 56 | One / InvSrcAlpha | rgb = D·lum4·vc.a·soft (no T.a), a = T.a vc.a soft; fog on all four (family 2 premult) | sequential | 1861767 |
| 2286642 | 30 | One / InvSrcAlpha | as 1861601 | **averaged**: w = K / sum(K), D = sum_i w_i rows_i(c0), C = lerp(D, c0, 1 - min(sum,1)); hsmnt grouped per OUTPUT row (cb0 3-6 = R rows ch1-4 (a,d,g,l), 7-10 = G, 11-14 = B) | 1861669, 2191780 |
| 2453946 | 13 | One / InvSrcColor | as 1861600, alpha and rgb also x diffade.x (cb0 16) | averaged | 643053 (ch4 only) |
| 2659965 | 2 | SrcAlpha / InvSrcAlpha + AlphaRef | a = T.a vc.a soft, discard a < AlphaRef; rgb = D (no lum gate, not x a); fog lerps to the fog colour (family 4 fade) | averaged | 1875167, 643053 |
| 1862456 | 7 | SrcAlpha / InvSrcAlpha + AlphaRef | as 2659965 but soft over the literal 17 (x 0.058824; no depfade uniform) | sequential | 643053 (ch4 only) |
| 1891695 | 3 | opaque (rs 0), ps 18 / vs 0 | discard T.a vc.a < 0.5; rgb = D (no lum gate); alpha = StencilId; no depth fade; fog lerp | sequential | 1891698, 1876082, 643053 |

Dyemask placeholders: 643053 = 4x4 (0,0,0,1) → channel 4 alone; 665437 = all 0 → undyed (averaged form: s = 0 keeps c0;
sequential form: identity). Which channels 1861767 / 1861669 / 2191780 weight is not read here (UNPROVEN).

### Castlemist coverage

| part | covered by |
|---|---|
| soft additive (1861600, 2453946) | `_PtcShader 1` (rgb = 2 T vc a, a = T.a vc.a soft); diffade via `_PtcBright` scales rgb only (alpha untouched: harmless under One / InvSrcColor) |
| premultiplied (1861601, 2286642) | `_PtcShader 2` |
| fade + AlphaRef (2659965, 1862456) | `_PtcShader 4` with `_PtcVcColour 1`; 1862456: `_DepDist` = 17 GW2 units |
| opaque cutout (1891695) | `_PtcShader 4`, `_Cutoff 0.5`, opaque preset (One / Zero, ZWrite on), `_SoftFade 0` |
| depfade | `_DepDist` / `_SoftFade` |
| dye ch4 only (643053 members) | `_PtcDye4` approximately: it dyes the OUTPUT (premultiplied) colour and scales the row offset by `saturate(o.a) max(rgb)`; GW2 dyes `2 T vc` before the coverage and the lum gate |
| **MISSING**: 4-channel dyemask dye, sequential and averaged | new particle option `_PtcDye` (below) |
| **MISSING**: the `saturate(4 lum(T))` gate | new `_PtcDyeLum` |

Proposed option, shared by P01-P08 (GW2 Particle):

```hlsl
// _PtcDye: 0 off, 1 ch4 rows (the existing _PtcDye4 path), 2 sequential, 3 averaged (= GW2Core CM_Dye)
// _DyeMask (NEW texture property in GW2 Particle, UV0, linear); _Dye1R.._Dye4B already GW2Core uniforms (add Properties)
// _PtcDyeLum: 0 none, 1 x sat(4 lum(T.rgb)), 2 x sat(4 lum(dye input))   (2 = P04's 2162656 / 2406930)
half3 CM_PtcDyeSeq(half3 c, half4 K) {
    half3 c1 = lerp(c,  CM_DyeRows(c,  _Dye1R, _Dye1G, _Dye1B), K.r);
    half3 c2 = lerp(c1, CM_DyeRows(c,  _Dye2R, _Dye2G, _Dye2B), K.g);
    half3 c3 = lerp(c2, CM_DyeRows(c2, _Dye3R, _Dye3G, _Dye3B), K.b);
    return     lerp(c3, CM_DyeRows(c2, _Dye4R, _Dye4G, _Dye4B), K.a);
}
half3 CM_PtcDyeIn(half3 cGamma, float2 uv0, half3 Tgamma) {     // called on the family's "2 T vc" BEFORE coverage
    half4 K = CM_TEX(_DyeMask, uv0);
    half3 d = _PtcDye > 2.5 ? CM_DyeAvgGamma(cGamma, K)          // CM_Dye's body without the linear round trip
            : _PtcDye > 1.5 ? CM_PtcDyeSeq(cGamma, K)
            : CM_DyeRows(cGamma, _Dye4R, _Dye4G, _Dye4B);
    if (_PtcDyeLum > 0.5) d *= saturate(4 * dot(_PtcDyeLum > 1.5 ? cGamma : Tgamma, half3(0.3, 0.59, 0.11)));
    return d;   // then the family multiplies by its coverage exactly as before
}
```

Families 1, 2, 4 replace `c.rgb * vc.rgb * x2` with `CM_PtcDyeIn(gamma(2 T vc), uv0, gamma(T))` (converted back to linear)
when `_PtcDye > 1.5`. The existing post-hoc `_PtcDye4` stays for materials already tuned with it. New texture
properties: **1** (`_DyeMask`; GW2 Particle goes 10 → 11).

### Per-material constants

- `depfade.x` → `_DepDist` (x unity scale): 1861600 17, 1861601 12, 2286642 32, 2453946 17 / 200, 2659965 17.
- `diffade.x` (2453946: 1) → `_PtcBright` (rgb) — 1 in all seen materials.
- hsmnt rows: materials.json `gw2Vectors` holds the identity rows (the export writes identity; the skin's dyes are not
  in the material). The 12 rows come from `dye_shader_rows(dye_matrix(...))` of the mount skin's 4 dye channels (as in
  gw2-mount-shaders.md "Dye rows"), sequential members by channel, averaged members the same values (only the register
  order differs in the shader).
- `_DyeMask` = the material's dyemask texture (export it as a linear data map; 643053 / 665437 too).

### UNPROVEN

- The renderState → blend decoding uses the bgfx field layout (src 12-15, dst 16-19); not checked against the client.
- Which dye channels the real dyemasks 1861767 / 1861669 / 2191780 weight.
- Row orientation (RGB↔BGR) as in gw2-mount-shaders.md.
- 1891695's alpha (StencilId) is a G-buffer tag, not coverage; drawing it opaque is a reading.

## P02 Step dissolve, dyed (step + diffade)

Representative **1861654** (ps 31 / vs 3, 66 instr). Members 1861654, 2056070, 2109997 (2109997 already read in
gw2-mount-shaders.md section 4). Kind particle. Skins 54 (33 + 6 + 15). All One / InvSrcAlpha (103161856).

Textures (1861654):

| slot | role | UV |
|---|---|---|
| t0 | diffuse | UV0 |
| t1 | dyemask (665437 zero → undyed on 1862568; 1875167 on 1875325) | UV0 |
| t12 | scene depth | screen |

VS 3: `o0.xy` = TexTransform0(UV0), `o0.z` = view depth, `o1.xyz` = **world position**, `o2` = vertex colour, `o3` fog.

Uniforms (cb0): ScreenDims 0, TexelOffset 1, diffade 3, step 4, hsmnta..n 5-16 (per channel, sequential), depfade 17.

### What it computes (1861654)

```hlsl
float4 T = t0(uv0);
float s = step.x, k = 1 / (1 - s), base = s * vc.a - s;
float lum = dot(T.rgb, float3(0.3, 0.59, 0.11));
float x = smooth01(saturate(k * (s * lum + base)));
float y = smooth01(saturate(k * (s * T.a + base)));
float A = lerp(x, y, T.a) * diffade.x;                  // = family 3's step
float3 D = DyeSeq(2 * A * T.rgb * vc.rgb) * saturate(4 * lum);   // the dye reads the colour ALREADY x A
float4 o = A * float4(D, T.a);                          // x A a second time on rgb
o *= smooth01(saturate((sceneDepth - depth) / depfade.x));
o *= smooth01(saturate((abs(worldPos.z) - 1) / 23));    // GW2 world height fade (|z| < 24 units fades out)
out = o * (1 - fog.w);
```

### Members

| AMAT | skins | differs | dye |
|---|---|---|---|
| 2056070 | 6 | dye input = the full premultiplied colour `2 A T vc x soft x zfade`; rgb out = D·lum4 (no second A); alpha = A T.a soft zfade | sequential, dyemask 1861669 |
| 2109997 | 15 | one scrolled perturb tap (pspedu/v, perturb.x) on t1; dye input = `2 T vc` (no A); rgb = A·D·lum4, alpha = T.a A²; no world-z fade; t2 = dyemask (643053 → ch4) | sequential |

### Castlemist coverage

| part | covered by |
|---|---|
| step A (step, diffade, vc.a) | `_PtcShader 3`, `_StepMin` = step.x, `_AlphaScale` = diffade.x, `_PtcVcColour 1` |
| 2109997's perturb | `_PtcSoftPert 1` (CM_PtcPertTex: `_PtcPert.x` = perturb.x, `_PtcPertSpeed.xy` = (pspedu, pspedv)) |
| depfade | `_DepDist` |
| **MISSING** dye + lum gate | `_PtcDye 2` / `_PtcDyeLum 1` (P01) |
| **MISSING** where A enters (three orders) | new `_PtcStepDye`: 0 = 2109997 (`rgb = A D(2 T vc)`, `a = T.a A²`), 1 = 1861654 (`rgb = A D(2 A T vc)`, `a = T.a A`), 2 = 2056070 (`rgb = D(2 A T vc soft)`, `a = T.a A soft`) |
| world-z fade | not ported (see UNPROVEN): treat as 1 |

```hlsl
// family 3, when _PtcDye > 1.5 (gamma maths, then back to linear):
half3 c2 = 2 * Tg.rgb * vcG.rgb;
half3 D  = CM_PtcDyeIn(_PtcStepDye > 0.5 ? c2 * A * (_PtcStepDye > 1.5 ? soft : 1) : c2, uv0, Tg.rgb);
o = _PtcStepDye > 1.5 ? half4(D, Tg.a * A * soft)
  : _PtcStepDye > 0.5 ? half4(A * D, Tg.a * A) * soft
  :                     half4(A * D, Tg.a * A * A) * soft;
```

New texture properties: none beyond P01's `_DyeMask`.

### Per-material constants

`step.x` (0.75 / 0.5 / 0.41667), `diffade.x` (0.3, 1), `depfade.x` (17), 2109997: `pspedu.x`, `pspedv.x`, `perturb.x`
(see gw2-mount-shaders.md section 4); dye rows from the skin's dyes (identity in materials.json).

### UNPROVEN

- The world-z fade uses `World x position` z (GW2 z down/up?); for a mount standing in a map |z| is normally far above
  24 units, so the factor is 1; on an avatar the stand-in 1 is assumed, not checked.
- Gamma vs linear handling of `A` inside the dye input.

## P03 Procedural radial glow, dyed (gradpwr)

Representative **2069688** (ps 31 / vs 3, 63 instr; read in gw2-mount-shaders.md section 6). Members 2069688, 2332253.
Kind particle. Skins 50 (48 + 2). 2069688: One / InvSrcColor (69476352); 2332253: One / InvSrcAlpha (103161856).

Textures: t0 = dyemask only (643053 placeholder, (0,0,0,1) → channel 4); t12 scene depth. No colour texture.

Uniforms 2069688 (cb0): ScreenDims 0, TexelOffset 1, gradpwr 3, hsmnta..n 4-15 (per channel), depfade 16.
2332253: hsmnta 3, gradpwr 4, then hsmntd,g,l,b,e,h,m,c,f,i,n 5-15 (grouped per output row: averaged form), depfade 16.

### What it computes

```hlsl
float2 q = abs(uv0 * 2 - 1);
float  g = pow(max(1 - dot(q, q), 0), gradpwr.x);
float3 D = Dye(g * vc.rgb);                 // 2069688 sequential, 2332253 averaged; with 643053 both = rows4(g vc)
D *= min(4 * g, 1);
float A = smooth01(saturate((sceneDepth - depth) / depfade.x)) * g * vc.a;
2069688: out = float4(D * A * (1 - fog.w), A);          // One / InvSrcColor
2332253: out = float4(D * A, A * A) * (1 - fog.w);       // One / InvSrcAlpha
```

### Castlemist coverage

| part | covered by |
|---|---|
| the disc, the soft fade, rgb = min(4g,1) g vc A, alpha A² | `_PtcShader 32` (written from 2467787 = 2332253's form). For 2069688 the alpha differs (A, not A²) but under One / InvSrcColor alpha only reaches destination alpha |
| gradpwr | `_PtcPert.x` |
| ch4 dye | `_PtcDye4` approximately (post-hoc on the output; GW2 dyes `g vc` before `min(4g,1) A`) |
| exact dye | `_PtcDye 1` path of P01 applied to `g vc` inside family 32 |

Status: covered by existing switches (family 32 + `_PtcDye4`); the exact dye position is part of the shared `_PtcDye`
option. No new texture (the dyemask is a constant placeholder here: `_PtcDye 1` needs no texture).

### Per-material constants

gradpwr.x = 1; depfade.x = 40 / 17 (2069688), 10 (2332253); ch4 rows from the skin's dye 4 (identity in
materials.json).

### UNPROVEN

- That every 2069688 / 2332253 material uses the 643053 placeholder (3 materials checked each).

## P04 Flow sprites, dyed (flow, startcl, endcl, stepcol)

Representative **1913772** (ps 12 / vs 0, 87 instr; read in gw2-mount-shaders.md section 5). Members 1913772, 1862572,
2286641, 1861863, 2190875, 2376891, 2659963, 2406930, 2162656, 2056109, 3780649 (**3780649 is not a flow shader: see
the last row; proposed to move it to its own family**). Kind particle. Skins 106 (105 without 3780649).

Blends: 1099550576640 = SrcAlpha / One (+AlphaRef); 1099617947648 = SrcAlpha / InvSrcAlpha (+AlphaRef);
103161856 = One / InvSrcAlpha.

Textures (all but 2659963 / 3780649):

| slot | role | UV |
|---|---|---|
| t0 | flow (RG) | VS 0: `o0.xy = TexTransform1(TEXCOORD1)` (the per-particle random phase), tapped at `(uv0 + uv1.x + (t flow.w, 0)) flow.x` |
| t1 | diffuse | UV0 (`o0.zw`) + the flow offset |
| t2 | dyemask | UV0 |
| t12 | scene depth | screen |

Uniforms 1913772 (cb0): ScreenDims 0, Time 1, AlphaRef 2, TexelOffset 3, endcl 5, startcl 6, flow 7, deptest 8,
depthe 9, stepcol 10, hsmnta..n 11-22. The depfade members put depfade where deptest/depthe were.

### What it computes (1913772, from section 5)

```hlsl
float kf = pow(abs(vc.r), flow.z) * flow.y;
float2 f = t0((uv0 + uv1.x + float2(Time * flow.w, 0)) * flow.x).xy * 2 - 1;
float4 T = t1(uv0 + f * kf);
float a  = smooth01(saturate((T.a - vc.g) / (vc.b - vc.g))) * vc.a;
float s  = smooth01(saturate((sceneDepth - depth) / deptest.x));
float band = smooth01(saturate(2 * s * max(1 - s, 0) / depthe.x));   // the deptest members; depfade members: band = s
clip(a * band - AlphaRef);
float w  = smooth01(saturate((a * band - stepcol.x) / (stepcol.y - stepcol.x)));
float3 c = 2 * T.rgb * lerp(endcl, startcl, w).rgb;
float3 D = DyeSeq(c) * saturate(4 * lum(T.rgb));
out = float4(D * (1 - fog.w), a * band);                 // SrcAlpha / One
```

### Members

| AMAT | skins | blend | depth | colour / dye differences | dye form |
|---|---|---|---|---|---|
| 1913772 | 35 | SrcAlpha / One | band | as above | seq (643053 → ch4) |
| 1862572 | 16 | SrcAlpha / InvSrcAlpha | band | no lum gate; fog lerps to the fog colour | seq (1861727, 1861669) |
| 2286641 | 6 | SrcAlpha / InvSrcAlpha | band | as 1862572 | avg (2191780, 643053) |
| 1861863 | 16 | SrcAlpha / InvSrcAlpha | soft (depfade) | = family 5 exactly + dye; no lum gate | seq (1861669, 643053) |
| 2190875 | 11 | SrcAlpha / InvSrcAlpha | soft | as 1861863 | avg (2192107, 643053) |
| 2376891 | 8 | One / InvSrcAlpha, no discard | soft | C = lerp(endcl, startcl, w) RGBA; `out = (Davg(C.rgb), C.a) x saturate(lum(8 T.rgb C.rgb)) x a x (1 - fog)`: the sprite only gates a dyed constant colour | avg (2376901, 2376925) |
| 2659963 | 2 | SrcAlpha / One | soft | VS differs: flow at `(uv0.x + t flow.w, uv0.y) flow.x` (no uv1 phase), vertex colour in v1; `rgb = 2 T.rgb Davg(C) saturate(4 lum(C))`, dye on C alone | avg (643053) |
| 2162656 | 4 | SrcAlpha / One | soft | `c = T C`; `D = DyeSeq(2c) sat(4 lum(2c))`; `O = T lerp(oendcl, ostarcl, w)`; `rgb = lerp(D, 4 O lum(DyeSeq(2c)), dyeove.x)`; dyeove.x = 0 in every material seen → rgb = D | seq (2162659) |
| 2406930 | 6 | SrcAlpha / One | soft | as 2162656 | avg (2162659, 643053) |
| 2056109 | 1 | One / InvSrcAlpha | soft | a TimeOfDay window `f = saturate(smooth01((1-ToD - fdinsrt)/(fdinend - fdinsrt)) - smooth01((1-ToD - fdoutst)/(fdoutnd - fdoutst)))`; `a = smooth01(sat((f T.a - f vc.g)/(vc.b - f vc.g))) vc.a soft`; `rgb = 2 T.rgb DyeSeq(C) T.a f a` (dye on C) | seq (1861669, 643053) |
| 3780649 | 1 | SrcAlpha / InvSrcAlpha | soft (depthfa) | **not flow**: an 8x8 (uvmvspd.xy) flipbook whose frame is `frac(vc.r + vc.g)`, two frames crossfaded; uv offset by `flow(uv0 flowspe.xy + t flowspe.zw).xy x uv.xy` (raw, no x2-1); `a = F.a F.r vc.a soft`, discard; `rgb = 2 F.rgb lerp(endcl, startcl, F.r)`, Davg; fog lerp | avg (643053) |

### Castlemist coverage

| part | covered by |
|---|---|
| flow tap, step alpha, start/end colour, discard | `_PtcShader 5` (`_FlowTex`, `_Flow`, `_FlowStart` = startcl, `_FlowEnd` = endcl, `_FlowStep` = stepcol) |
| deptest / depthe band | `_PtcEdge.x 1`, `_PtcEdge.y` = depthe.x, `_DepDist` = deptest.x |
| 2659963 no uv1 phase | `_PtcSoftPert 1` |
| One / InvSrcAlpha premultiplied (2376891, 2056109) | `_AlphaPremultiply` 1-3 cover other premultiplied flows, not these colour forms |
| **MISSING** dye (seq / avg) + lum gate | `_PtcDye 2/3`, `_PtcDyeLum 1/2` (P01) on `2 T C` |
| **MISSING** colour forms | new `_PtcFlowCol` (below) |
| **MISSING** 2056109's TimeOfDay window | new `_PtcTod` (x, y in; z, w out) with a global `_CastlemistTimeOfDay` (default 0.5); or pin f = 1 (UNPROVEN which) |
| **MISSING** 3780649 | new family `_PtcShader 56` "age flipbook" (below) |

```hlsl
// family 5, after a, w (gamma maths):
half4 C = lerp(_FlowEnd, _FlowStart, w);
if (_PtcFlowCol < 0.5)       rgb = CM_PtcDyeIn(2 * T.rgb * C.rgb, uv0, T.rgb);                      // 1913772 .. 2190875
else if (_PtcFlowCol < 1.5)  { half k = saturate(dot(8 * T.rgb * C.rgb, LUM));                       // 2376891
                               o = half4(CM_PtcDyeIn(C.rgb, uv0, 0), C.a) * k * a; }
else if (_PtcFlowCol < 2.5)  rgb = 2 * T.rgb * CM_PtcDyeIn(C.rgb, uv0, 0) * saturate(4 * dot(C.rgb, LUM));   // 2659963
else { half3 c2 = 2 * T.rgb * C.rgb;                                                                  // 2162656 / 2406930
       half3 Dd = CM_PtcDyeRaw(c2, uv0);
       half3 O  = T.rgb * lerp(_PtcGlowB.rgb /*oendcl*/, _PtcGlowA.rgb /*ostarcl*/, w);
       rgb = lerp(Dd * saturate(4 * dot(c2, LUM)), 4 * O * dot(Dd, LUM), _PtcMlt.x /*dyeove.x*/); }

// family 56 "age flipbook" (3780649):
float2 n = _Flow.xy;                                  // uvmvspd.xy (8, 8)
float ph = frac(vcG.r + vcG.g), ph1 = frac(ph + 1 / (n.x * n.y));
float2 off = CM_FIRE_TEX(_FlowTex, g0 * _PtcPert.xy + t * _PtcPert.zw).xy * _PtcPertSpeed.xy;   // flowspe, uv
half4 F = lerp(Frame(T, ph, n, g0 + off), Frame(T, ph1, n, g0 + off), frac(ph * n.x * n.y));
half a = F.a * F.r * vc.a * soft;  clip(a - _Cutoff);
rgb = 2 * F.rgb * CM_PtcDyeIn(lerp(_FlowEnd, _FlowStart, F.r).rgb, ...);
```

`CM_PtcDyeRaw` = the dye without the lum gate. New texture properties: none beyond `_DyeMask` (P01).

### Per-material constants (materials.json gw2Vectors)

flow (x uv scale, y strength, z power, w scroll), startcl, endcl (raw GW2 red data, **do not pre-dye**: the dyemask is
per texel on most of them), stepcol, deptest / depthe or depfade, oendcl / ostarcl / dyeove (2162656, 2406930),
fdinsrt / fdinend / fdoutst / fdoutnd (2056109), uvmvspd / flowspe / uv / depthfa (3780649); dye rows from the skin.
Examples: 1862572 flow (1, 0.36, 1, 0.1), deptest 20, depthe 0.75; 2190875 flow (0.583, 0.444, 0.5, 0.472), depfade 6.

### UNPROVEN

- 2056109's TimeOfDay direction (1 - ToD) and what avatars should use for it.
- 3780649's frame order (row-major, v down) and the `+ 1/N` next-frame step.
- Exact blend factors (bgfx field reading).
- With a placeholder dyemask, dyeing startcl / endcl on the CPU would be exact only where the dye is applied to C alone
  and no lum gate is applied after (2056109); everywhere else keep the dye in the shader.

## P05 Lit flow sprites, dyed (ambint, minlum)

Representative **2191674** (ps 37 / vs 0, 157 instr). Members 2191674, 2127754. Kind particle. Skins 20 (13 + 7).
Both SrcAlpha / InvSrcAlpha + AlphaRef (1099617947648).

Textures:

| slot | role | UV |
|---|---|---|
| t0 | flow | uv1 phase + uv0 (as P04) |
| t1 | diffuse | UV0 + flow |
| t2 | dyemask (2677854, 2191681; 2127754: 27338, 1861669) | UV0 |
| t15 | shadow map (role 37, VSM) | WorldToShadow |
| t12 | scene depth | screen |

VS 0 also sums the vertex point / spot lights (`LightCount`, `LightPointAndSpotData`, wrap-lit) into o4.xyz and
passes the particle's world normal.

Uniforms 2191674 (cb0): ScreenDims 0, Time 1, WorldToShadowD 2, shRed / shGreen / shBlue 3-5 (SH ambient rows),
shSun 6 (sun direction), shSunColor 7, shSunData 8, AlphaRef 9, TexelOffset 10, hsmnta 13, endcl 14, startcl 15,
flow 16, ambint 17, minlum 18, depfade 19, stepcol 20, hsmntd..n 21-31 (averaged: grouped per output row).

### What it computes

```hlsl
// family 5's flow tap, a (depfade soft), discard, w, as P04
float sh  = VSM(t15, ...);                                       // sun shadow
float wv  = 0.5 - 0.5 * dot(normalize(shSun.xyz), N);          // N = particle world normal
float3 L  = saturate(vertexLights.rgb)                           // VS point / spot lights
          + shSunColor.rgb * sh * (1 - wv * wv)
          + saturate(SH(N)) * ambint.x;                          // shRed/Green/Blue . (N,1)
L = liftToLightness(L, minlum.x);                                // l = (max+min)/2: lerp(L minlum/l, L, sat(l/minlum))
float3 c = 2 * T.rgb * L * lerp(endcl, startcl, w).rgb;
out = float4(DyeAvg(c) * (1 - fog.w) + fog.rgb, a);              // 2127754: DyeSeq
```

### Castlemist coverage

| part | covered by |
|---|---|
| flow, step alpha, colours | `_PtcShader 5` |
| wrap sun + sat(SH) ambint + minlum lift | `_PtcLitMode 19` (1761997; same formulas) |
| **MISSING** dye | `_PtcDye 3` (2191674) / `_PtcDye 2` (2127754) on `2 T L C` (P01) |
| not ported (accepted) | VSM sun shadow, vertex point lights; the normal: GW2 uses the particle's own world normal, mode 19 the camera-facing normal |

Status: covered by existing switches except the shared dye option. No new texture beyond `_DyeMask`.

### Per-material constants

ambint.x (0.3 / 1 / 0.25 / 0.1), minlum.x (0.1 / 0.75 / 0.8) → `_PtcLitK.y`, `_PtcLitK.z`; flow, startcl, endcl,
stepcol, depfade as P04; dye rows from the skin.

### UNPROVEN

- The sign of shSun vs Unity's `_WorldSpaceLightPos0` (taken as mode 19 has it).
- Whether the particle normal from GW2's VS is the camera-facing billboard normal (then mode 19 matches exactly).

## P06 Refraction sprites (distort)

Representative **1861599** (ps 39 / vs 3, 50 instr). Members 1861599, 1821458, 2329257. Kind particle. Skins 43
(23 + 5 + 15). 1861599 / 1821458: SrcAlpha / InvSrcAlpha + AlphaRef; 2329257: SrcAlpha / One + AlphaRef.

Textures (1861599):

| slot | role | UV |
|---|---|---|
| t0 | distort (RG offset) | UV0 |
| t1 | mask (R = coverage) | UV0 |
| t2 | dyemask 1861767 | UV0 |
| t14 | scene colour (role 36, the refraction source) | screen + offset |
| t12 | scene depth | screen |

VS 3: `o0.xy` = UV0, `o2.xyz` = reflect(-V, N) in view space (the offset direction), `o3` vertex colour, `o4` fog.

Uniforms (cb0): ScreenDims 0, AlphaRef 1, TexelOffset 2, distort 4, hsmnta..n 5-16 (per channel), depdist 17.

### What it computes (1861599)

```hlsl
float soft = smooth01(saturate((sceneDepth - depth) / depdist.x));
float a = t1(uv0).r * vc.a * soft;           clip(a - AlphaRef);
float2 off = (t0(uv0).xy * 2 - 1) * distort.x * viewReflect.xy;
float3 S = sceneColour(screenUV + off);
float3 D = DyeSeq(vc.rgb);                   // the vertex colour, dyed by the dyemask
out = float4(2 * S * D * (1 - fog.w) + fog.rgb, a);
```

### Members

| AMAT | skins | differs |
|---|---|---|
| 1821458 | 5 | no dye, no fog: `rgb = 2 S vc.rgb`; distort 0.025, depdist 17 (= the 709206 form) |
| 2329257 | 15 | **chromatic split**: `far = max(1 - smooth01(sat(viewDepth x 0.0001)), 0)`; `T = diffuse(uv0) x (vc.r, vc.r, vc.r, vc.a)`; `a = mask(uv0).r T.a soft far sat(1 - vc.b)`, discard; `D = DyeAvg(2 T.rgb)` (dyemask 643053 / 2329262); `d = (distort(uv0).rg x 2 - 1) x vc.b distort.x x viewReflect.xy`; per channel `S_c = scene(screenUV + d + vc.b (cu, cv)).c` with (ru,rv), (gu,gv), (bu,bv); `rgb = lerp(2 S D, D, vc.g)`; no fog |

### Castlemist coverage

| part | covered by |
|---|---|
| 1821458 entirely | `GW2 Distort` 709206 path: `_Distort`, view reflection, `_UseVertexColor` (x 2 vc), alpha mask.R x vc.a x soft, AlphaRef discard |
| 1861599's refraction | the same path |
| **MISSING** 1861599's dye of vc.rgb | new GW2 Distort option `_DistDye` (0 off, 2 sequential, 3 averaged; rows `_Dye1R.._Dye4B`, `_DyeMask` at UV0): `tint = Dye(vc.rgb)` instead of `vc.rgb` |
| **MISSING** 2329257 | new GW2 Distort `_FlowRamp.x` mode 27 "chromatic split" (below) |

```hlsl
// GW2 Distort mode 27 (2329257): _MainTex diffuse, _MaskTex mask (R), _DistortTex distort, _DyeMask
float far = max(1 - CM_Smooth01(saturate(viewDepthGW2 * 1e-4)), 0);
half4 T = tex(_MainTex, uv0) * half4(vc.rrr, vc.a);
half a = tex(_MaskTex, uv0).r * T.a * soft * far * saturate(1 - vc.b);   clip(a - _Cutoff);
half3 D = DistDye(2 * T.rgb);
float2 d = (tex(_DistortTex, uv0).rg * 2 - 1) * vc.b * _Distort * viewReflect.xy;
half3 S = half3(grab(suv + d + vc.b * _SplitR.xy).r, grab(suv + d + vc.b * _SplitG.xy).g, grab(suv + d + vc.b * _SplitB.xy).b);
return half4(lerp(2 * S * D, D, vc.g), a);                    // SrcAlpha / One
```

New texture properties: **1** in GW2 Distort (`_DyeMask`, 7 → 8). Mode 27 reuses `_MainTex`, `_MaskTex`, `_DistortTex`
if GW2 Distort declares them (it declares `_DistortTex`; check `_MainTex` / mask slots before adding).

### Per-material constants

distort.x (0.1, 0.025; 2329257: 0.4 / 0.2 / 0.02), depdist.x (5 / 8 / 17 / 1), ru, rv, gu, gv, bu, bv (2329257: e.g.
(0.01, 0), (0, 0.005), (-0.02, 0)) → `_SplitR/G/B`; dye rows from the skin.

### UNPROVEN

- The scene colour t14 (role 36) is the pre-transparent scene copy (the GrabPass stands in).
- 2329257's `far` factor uses the view depth in GW2 units (x 0.0001: fades out by 10000 units).

## P07 Ramp-tinted soft sprites (blndcol)

Representative **1996483** (ps 31 / vs 3, 24 instr). Members 1996483, 1996484, 2069378. Kind particle. Skins 55
(27 + 27 + 1; roller beetle and one other). All One / InvSrcColor (69476352). No dye.

Textures (1996483):

| slot | role | UV |
|---|---|---|
| t0 | sprite (diffuse) | UV0 |
| t1 | blend: a colour ramp (1996489; 2069378: 2069392) | `(blndcol.x, 1)`: a constant lookup |
| t12 | scene depth | screen |

Uniforms (cb0): ScreenDims 0, TexelOffset 1, blndcol 3, depdist 4. 1996484: blndcol 3, deptest 4, depthe 5.
2069378: blndcol 3, blndmin 4, blndmax 5, depdist 6.

### What it computes (1996483)

```hlsl
float3 B = t1(float2(blndcol.x, 1)).rgb;            // one ramp texel picked by the constant
float4 T = t0(uv0);
float a  = T.a * vc.a * smooth01(saturate((sceneDepth - depth) / depdist.x));
out = float4(4 * B * vc.rgb * T.rgb * a * (1 - fog.w), a);
```

### Members

| AMAT | skins | differs |
|---|---|---|
| 1996484 | 27 | the deptest / depthe band (deptest 50, depthe 0.5) instead of the soft fade |
| 2069378 | 1 | ramp u = smooth01(sat((blndcol.x - blndmin.x) / (blndmax.x - blndmin.x))); ramp RGBA: `X = 2 B vc T` (all four); `a = X.a soft`, `rgb = 2 X.rgb a` |

### Castlemist coverage

| part | covered by |
|---|---|
| soft additive base (rgb = 2 T vc a, a = T.a vc.a soft) | `_PtcShader 1` |
| 1996484's band | `_PtcEdge.x 1`, `_PtcEdge.y` = depthe, `_DepDist` = deptest |
| **MISSING** the ramp tint x 2 B | new family-1 option `_PtcRampTint` (uses the existing `_RampTex` property: no new texture) |

```hlsl
// family 1, _PtcRampTint 1 (1996483/4) or 2 (2069378):
float u = _PtcRampTint > 1.5 ? CM_Smooth01(saturate((_PtcBlend.x - _PtcBlend.y) / (_PtcBlend.z - _PtcBlend.y))) : _PtcBlend.x;
half4 B = CM_FIRE_TEX(_RampTex, float2(u, 1));     // GW2 v = 1 (the GW2-space lookup, v down)
rgb *= 2 * B.rgb;   if (_PtcRampTint > 1.5) { a *= 2 * B.a; }
```

`_PtcBlend` = (blndcol.x, blndmin.x, blndmax.x, 0) (new vector; or reuse `_PtcPert`).

### Per-material constants

blndcol.x (0 in every material seen; .w 0 / 1), depdist.x (2 / 17), deptest.x 50, depthe.x 0.5, blndmin 0.76,
blndmax 0.8. If materials.json `constAnims` animates blndcol (a beetle state), the importer must map it to `_PtcBlend.x`
(the README lists animated particle constants as not played yet).

### UNPROVEN

- Whether blndcol is animated by the mount's clips (the constant is 0 at rest, so a static port shows the ramp's first
  texel only).
- The v = 1 row is the GW2-space bottom row; Unity's v flip has to be applied (CM_FIRE_TEX does so for other ramps).

## P08 Noise fire sprites, dyed (colorh, colorl, perturb, scale, speed)

Representative **2191675** (ps 34 / vs 0, 96 instr). Members 2191675, 2109950, 1875133, 2376964. Kind particle. Skins
44 (21 + 3 + 17 + 3). All One / InvSrcAlpha (103161856).

Textures (2191675):

| slot | role | UV (VS 0: v0 = (uv0, uv3), v1 = (uv2, uv1), as CM_FireCore's comment) |
|---|---|---|
| t0 | noise (the "diffuse" token, uvIndex 2 in the MODL; the shader builds its own coordinates) | `uk scale + (0, uv1.x + t speed)` and `uk scaleb + (0, uv1.y + t speed)` |
| t1 | mask | `up` (perturbed uv0) |
| t2 | flow (perturb) | `2 (q + (0, 2 t speedp))` and `q + (0, t speedp)`, `q = (uv0 + uv3) scalep` |
| t3 | dyemask (2191683, 643053; 2109950: 2162659) | UV0 |
| t12 | scene depth | screen |

Uniforms 2191675 (cb0): ScreenDims 0, Time 1, TexelOffset 2, hsmnta 4, colorh 5, perturb 6, scalep 7, speedp 8,
scale 9, speed 10, scaleb 11, colorl 12, hsmntd..n 13-23 (averaged, grouped per output row), edgepow 24, edge 25,
inglow 26, depfade 27.

### What it computes (2191675)

```hlsl
float pt = Time * speedp.x;  float2 q = (uv0 + uv3) * scalep.x;
float2 up = uv0 + perturb.x * ((t2(2 * (q + float2(0, 2 * pt))).xy * 2 - 1) + (t2(q + float2(0, pt)).xy * 2 - 1));
float2 uk = up * (uv2.x + 0.5);
float4 P = t1(up) * t0(float2(uk.x * scale.x, uk.y * scale.x + uv1.x + Time * speed.x))
                  * t0(float2(uk.x * scaleb.x, uk.y * scaleb.x + uv1.y + Time * speed.x));
float3 p3 = 4 * P.rgb;   float pa = 5.6 * P.a;
float3 col = saturate(1 - p3) * colorl.rgb + colorh.rgb * p3;
float3 c = saturate(2 * p3 * col * vc.rgb);               // gamma, saturated
float3 D = DyeAvg(c);                                    // 2109950 / 1875133: DyeSeq
float4 o = float4(D * pa, pa);
o.a *= 1 - 2 * pa * edgepow.x;                            // edge members only (2191675, 2109950)
o.rgb = max(o.rgb, inglow.x * pow(abs(28 * P.a), edge.x));// edge members only
o *= vc.a * smooth01(saturate((sceneDepth - depth) / depfade.x)) * (1 - fog.w);
```

### Members

| AMAT | skins | differs | dye |
|---|---|---|---|
| 2109950 | 3 | same as 2191675 | sequential (643053, 2162659) |
| 1875133 | 17 | no edgepow / edge / inglow lines | sequential (643053 → ch4) |
| 2376964 | 3 | as 1875133 | averaged (643053 → ch4) |

### Castlemist coverage

| part | covered by |
|---|---|
| perturbed uv, P = mask x two noise taps, colorl / colorh | `_PtcShader 6` `_FireMode 2` (977200): identical up to `p` |
| depfade | `_DepDist` |
| **differs from mode 2** | mode 2: `rgb = 4P col vc 2 vc.a` (no saturate, not x P.a), `a = 4 P.a vc.a`. Here rgb is saturated, dyed, then x 5.6 P.a; alpha 5.6 P.a; plus the edge / inglow terms |
| **MISSING** | new `_FireMode 6` "dyed noise fire, premultiplied by its alpha (2191675)" |

```hlsl
// CM_FireCore, _FireMode > 5.5 (particles): as modes 2/3 up to P (without the x 4), then
half3 p3 = 4 * P.rgb;  half pa = 5.6 * P.a;
half3 col = saturate(1 - p3) * _FireColorL.rgb + _FireColorH.rgb * p3;
half3 c = CM_PtcDyeIn(saturate(2 * p3 * col * vcG.rgb), uv0, 0);       // P01's dye (no lum gate), gamma
half4 o = half4(c * pa, pa);
if (_FireParams2.z > 0) { o.a *= 1 - 2 * pa * _FireParams2.z;           // edgepow
                          o.rgb = max(o.rgb, _FireParams3.x * pow(abs(28 * P.a), _FireParams2.w)); }  // inglow, edge
o *= vc.a;  // x soft outside; colour to linear as CM_FireColour
```

No new texture beyond `_DyeMask`.

### Per-material constants (gw2Vectors .x unless noted)

perturb, scalep, speedp, speed → `_FireParams`; scale, scaleb, edgepow, edge → `_FireParams2`; inglow → `_FireParams3.x`;
colorl, colorh (rgb raw) → `_FireColorL/H`; depfade → `_DepDist`. Examples 2191675 mat 3: perturb 0.194, scalep 0.389,
speedp 0.333, scale 2.22, speed 0.5, scaleb 1.06, colorl (0.467, 0.09, 0), colorh (0.725, 0, 0), edgepow 2,
edge 0.444, inglow 0, depfade 17. Dye rows from the skin.

### UNPROVEN

- The literal 5.6 / 28 alpha scales as GW2's own tuning (read from the DXBC; their purpose is a guess).
- `1 - 2 pa edgepow` can go negative; the UNORM target clamps it (assumed, as CM_FireCore saturates alpha).
- uv1 / uv2 / uv3 per-particle phases: the stable-random stand-ins of CM_FireCore.

## P09 macro flow (macrouv modlpos)

Representative **1862574** (ps 31 / vs 3, 105 instr). Members 1862574 (24 skins), 1749691 (1). Kind particle, **25 skins**. renderState 0x10006565000 = **SrcAlpha / InvSrcAlpha** (bgfx blend nibbles 5 / 6), alpha-tested against AlphaRef, fog lerped to the fog colour (an alpha blend, not additive).

Textures (material 1862583 #9; 1876756 #2 is the same set):

| slot | fileId | role token | UV | used as |
|---|---|---|---|---|
| t0 | 959479 | (none / "normal") | uv0 | the colour: two scrolled taps, screen-blended |
| t1 | 711800 | mask | uv0 | mask .r at the flowed uv |
| t2 | 560792 / 740367 | (none) | view space | flow (rg x 2 - 1) |
| t3 | 1861727 (mat 9) / 1861669 (mat 2) | dyemask | uv0 | **constant**: 1861727 = (0,1,0,0) = ch2 only, 1861669 = (1,0,0,0) = ch1 only (4x4, exported and measured) |
| t12 | engine | scene depth (role 35) | screen | soft fade |

Uniforms (cb0 register): ScreenDims 0, Time 1, View 2-5, AlphaRef 6, TexelOffset 7, colorl 9, colorh 10, dscroll 11, modlpos 12, macrouv 13, flow 14, dscale 15, stepcol 16, hsmnta..n 17-28 (sequential layout: a,b,c = ch1 R,G,B rows ... l,m,n = ch4), depfade 29.

VS 3: `v0.xy = TexTransform1(TEXCOORD1)` (per-particle random), `v0.zw = TexTransform0(TEXCOORD0)` (uv0), `v1.x` depth, `v1.yzw` view-space position, `v2` vertex colour, `v3` fog.

What it computes (GW2 UV space):

```hlsl
float2 mu = macrouv.xy != 0 ? macrouv.xy : 0;                 // guarded divide
float2 d  = (mul(View, float4(modlpos.xyz,1)).xy - posV.xy) * 0.02;
float2 q  = float2(-d.x, d.y) / mu + macrouv.zw + 0.5;        // view-space tile about the model origin: DIVIDED by macrouv (family 53/91 multiply)
float2 f  = t2(q * flow.x + Time * flow.w).xy * 2 - 1;        // flow
float  k  = pow(abs(vc.r), flow.z) * flow.y;                  // vertex red = flow amount (family 5)
float2 g  = uv0 + f * k;
float  m  = t1(g).r;                                          // mask
float2 u  = g * dscale.x;
float3 A  = t0(float2(u.x + Time*dscroll.x, u.y) + uv1.y).rgb;
float3 B  = t0(float2(2*u.x + Time*dscroll.x, 2*u.y) + uv1.x).rgb;
float3 c  = A + B - A * B;                                    // screen blend of two octaves
float  s  = smooth(sat((vc.a * m * c.r - vc.g) / (vc.b - vc.g)));   // the flow family's vertex-colour step, on mask x colour.r
float  w  = smooth(sat((s - stepcol.x) / (stepcol.y - stepcol.x)));
float4 C  = lerp(colorl, colorh, w);                          // NB: colorl at w = 0 (family 5 has lerp(endcl, startcl))
float  a  = s * C.a * soft(depfade.x);
clip(a - AlphaRef);
float3 x  = 2 * c * C.rgb;
// dye, sequential (the fur form), K = t3(uv0):
x = lerp(x, rows1(x), K.r); y = lerp(x', rows2(x), K.g); ... ; rgb = lerp(c3, rows4(c2), K.a);
out = float4(rgb * (1 - fog.w) + fog.rgb, a);
```

With the constant dyemasks: mat 9 (1861727) → `rgb = rows2(x)`, mat 2 (1861669) → `rgb = rows1(x)`. **The dye channel is per material, not always ch4.**

Members: 1749691 (the jackal default, model 1768278) is the same instruction stream **without the dye** (no t3, no hsmnt; `rgb = 2 c C`). Everything else, registers aside, is identical.

Castlemist coverage:

| part | existing | status |
|---|---|---|
| vc-parameter flow (k, g), vc.g / vc.b step, stepcol colour lerp | family 5 `_Flow`, `_FlowStep`, `_FlowStart/_FlowEnd` | covered (colorh → `_FlowStart`, colorl → `_FlowEnd`) |
| flow map tapped in view space about the model origin | family 53 / 91 do `d = view(origin) - view(pixel)` | partly: 53/91 **multiply** by wstile / macrouv and tap other maps; here the flow coordinate is `d * 0.02 / macrouv` |
| two scrolled octaves of t0, screen-blended, x mask .r | none | **MISSING** |
| soft fade, AlphaRef | shared | covered |
| single-channel dye | `_PtcDye4` with the right channel's rows | covered by filling `_PtcDye4R/G/B` with ch1 or ch2 rows (importer); see UNPROVEN on the offset |

Proposed new family **"macro flow screen"** (`_PtcShader` next free number, e.g. 56; no new textures: `_MainTex` = t0, `_MaskTex` = t1, `_FlowTex` = t2):

```hlsl
float2 g0 = CM_FireG(i.uv01.xy);
float2 d  = mul((float3x3)UNITY_MATRIX_V, unity_ObjectToWorld._m03_m13_m23 - i.worldPos).xy / _UnityScale;  // origin - pixel, GW2 units (modlpos 0: the object origin)
float2 q  = float2(-d.x, d.y) * 0.02 / max(abs(_PtcPert.xy), 1e-4) * sign(_PtcPert.xy) + _PtcPert.zw + 0.5;  // macrouv; sign of d.x as GW2 (UNPROVEN in Unity's view frame)
float2 f  = CM_FIRE_TEX(_FlowTex, q * _Flow.x + t * _Flow.w).rg * 2 - 1;
float2 g  = g0 + f * pow(abs(vcG.r), _Flow.z) * _Flow.y;
half   m  = CM_FIRE_TEX(_MaskTex, g).r;
float2 u  = g * _PtcPertSpeed.x;                                                   // dscale.x
half3  A  = CM_FIRE_TEX(_MainTex, float2(u.x + t * _PtcPertSpeed.y, u.y) + i.uv01.w).rgb;     // dscroll.x; uv1.y = a stable random
half3  B  = CM_FIRE_TEX(_MainTex, float2(2*u.x + t * _PtcPertSpeed.y, 2*u.y) + i.uv01.z).rgb;
half3  c  = A + B - A * B;                                                         // gamma numbers
half   s  = CM_Smooth01(saturate((vc.a * m * c.r - vcG.g) / max(vcG.b - vcG.g, 1e-4)));
half   w  = CM_Smooth01(saturate((s - _FlowStep.x) / max(_FlowStep.y - _FlowStep.x, 1e-4)));
half4  C  = lerp(_FlowEnd, _FlowStart, w);                                         // colorl, colorh
half   a  = s * C.a * soft;  clip(a - _Cutoff);
o = half4(c * C.rgb * x2, a);                                                      // then _PtcDye4
```

Per-material constants (materials.json gw2Vectors): `colorl` → `_FlowEnd`, `colorh` → `_FlowStart` (raw red-ish data, e.g. mat 9: colorl (0.149, 0, 0, 1), colorh (0.247, 0, 0, 1)); `flow` (1, 0.3, 1, 0.15) → `_Flow`; `macrouv` (2, 2, 0, 0) → `_PtcPert`; `dscale.x` 0.317 and `dscroll.x` 0 → `_PtcPertSpeed.xy`; `stepcol` (0, 1) → `_FlowStep`; `depfade.x` 17 → `_DepDist`. Dye rows: the player's dye for **ch2** (mat 9) or **ch1** (mat 2), from the skin's dye slots via `dye_shader_rows`, into `_PtcDye4R/G/B`, `_PtcDye4 1`. 1749691: `_PtcDye4 0`.

UNPROVEN:
- The sign convention of `d` in Unity's view frame (GW2 view space is left-handed, z forward).
- `uv1` (TEXCOORD1) as stable per-particle randoms (`i.uv01.zw`), as the other flow families assume.
- That `modlpos` (0,0,0) means the model origin; the shader transforms it by `View` only, so it is a world-space point (0 = world origin?) or the emitter is in model space. Family 53 / 91 took it as the object origin, also UNPROVEN.
- The `_PtcDye4` offset term is weighted by `sat(a) max(g)` in Castlemist; GW2 adds the row offset unconditionally (straight alpha). The red data is small (0.15-0.35), so the difference matters.

## P10 parallax / prism

Two different shaders that share the `pardist` / `parptrb` parallax tap. Members **2127753** (ps 16 / vs 0, 121 instr, 18 skins) and **1875571** (ps 76 / vs 0, 97 instr, 5 skins). Kind particle (normal + tangent vertex), **23 skins**.

- 2127753: renderState 0x10006565000 = **SrcAlpha / InvSrcAlpha**, AlphaRef discard. (Not opaque.)
- 1875571: renderState 0 = **opaque**, discard `T.a vc.a < 0.5`, alpha out = StencilId.

### 2127753 "parallax subsurface" (representative)

Textures (model 2127785 mat 2; 2191634 #3 the same; 2191798 #8 other parallax / dyemask):

| slot | fileId | role | UV | used as |
|---|---|---|---|---|
| t0 | 1225979 | (diffuse) | uv0 | colour, alpha |
| t1 | 1225981 | (normal) | uv0 | normal (rg x 2 - 1, z rebuilt) |
| t2 | 2075352 / 681340 | parallax | **absolute** n.xy parptrb + (2 Vt.xy - 1) pardist | parallax colour, alpha |
| t3 | 27338 = (0,0,0,1) placeholder (mats 2, 3) / 2191786 (mat 8: 256x256, RGB a quarter each, **A = 1 everywhere**) | dyemask | uv0 | sequential dye |

Uniforms (cb0): shRed 0, shGreen 1, shBlue 2, shSun 3, shSunColor 4, shSunData 5, AlphaRef 6, dfsmult 9, parptrb 10, pardist 11, ssscolr 12, sssmult 13, hsmnta..n 14-25 (sequential layout).

VS 0 (inputs POSITION, NORMAL, TANGENT, COLOR, TEXCOORD0): `v0 = uv0`; `v1..v3` = per-vertex point-light SH (B, G, R L1 + L0, from `LightPointAndSpotData`); `v4..v6.xyz` = bitangent, tangent, normal (world); `v4..v6.w` = V (to camera); `v7` = the tangent-space view vector; `v8` = vertex colour; `v9` fog.

```hlsl
float3 V  = normalize(view);  float3 Ls = normalize(-shSunData.xyz);
float  sss = sat(((dot(Ls, V) + 1) / 2) * ((dot(normalize(vtxN), Ls) + 1) / 2));  // back-light wrap (signs as read)
float2 n2 = t1(uv0).rg * 2 - 1;  float3 n = float3(n2, sqrt(max(1 - dot(n2,n2), 0)));
float3 N  = normalize(n.x * T + n.y * B + n.z * vtxN);
float3 L  = float3(dot(float4(N,1), vtxR), dot(.., vtxG), dot(.., vtxB))          // vertex point lights
          + float3(dot(float4(N,1), shRed), dot(.., shGreen), dot(.., shBlue))     // ambient SH
          + shSunColor.rgb * sat(dot(float4(N,1), shSun));                          // sun, shadowless
float4 P  = t2(n2 * parptrb.x + (v7.xy * 2 - 1) * pardist.x);                       // NOT added to uv0
float4 PT = P * t0(uv0);
float4 r  = float4(2 * PT.rgb * vc.rgb * dfsmult.x * L, PT.a)
          + PT * ssscolr * sssmult.x * sss;                                          // the sub-surface adds to alpha too
clip(r.a * vc.a - AlphaRef);
float3 x  = r.rgb;  // sequential dye (the fur form) on the LIT colour, K = t3(uv0)
out = float4(dye(x) * (1 - fog.w) + fog.rgb, r.a * vc.a);
```

Dye: mats 2 / 3 (27338) → `rgb = rows4(x)` (ch4). Mat 8 (2191786, A = 1): ch1 / ch2 / ch3 by the mask, then **ch4 over everything** on the post-ch2 colour (`lerp(c3, rows4(c2), 1)`), so ch3 never shows. UNPROVEN whether this mask is meant that way.

### 1875571 (member): = existing family 62 (1377175) + dye

Textures: t0 1493055 diffuse, t1 1493057 normal, t2 1377180 parallax, t3 1377182 prism, t4 643053 dyemask (0,0,0,1). Uniforms: StencilId 0, Time 1, prsmspd 3, prsmfad 4, speccp 5, parcol 6, parptrb 7, pardist 8, hsmnta..n 9-20 (sequential). Instruction for instruction it is family 62's formula (`2 T vc` cut at 0.5, prism at `(turned n + nview.xy + 1)/2` x prsmfad x `max(1 - |nview.z + 1|^0.711497, 0)`, `sat(N.(-v3))^speccp.w speccp`, `2 parallax((v2.xy 2 - 1) - (v1.xy 2 - 1) pardist + n parptrb) parcol`), followed by the sequential dye, i.e. `rgb = rows4(rgb)`. The same textures (1377180 / 1377182) as 1377175.

Castlemist coverage:

| part | existing | status |
|---|---|---|
| 1875571 whole | family 62 + `_PtcDye4` (ch4 rows) | **covered** (draw opaque: queue AlphaTest, ZWrite on, One / Zero, `_Cutoff` 0.5, as 1377175) |
| 2127753 normal-mapped SH + sun lighting | family 16 lit modes (12 / 17 use SH(N) + sun) | stand-in available (vertex point lights dropped, as elsewhere) |
| 2127753 back-lit wrap sss x ssscolr x sssmult | mode 17 (2075349) has a back-lit term, but `(1 - V.L)(1 - Ng.L)/4` and a subsurface texture | different formula: **MISSING** |
| parallax tap multiplying the colour | none in family 16 | **MISSING** |
| dye ch4 | `_PtcDye4` | covered (mat 8 with 2191786 needs a dyemask texture for exactness) |

Proposed **`_PtcLitMode 20` "parallax subsurface"** in family 16 (no new texture: `_MainTex` t0, `_LayerTex` the normal as mode 17, `_MaskTex` the parallax):

```hlsl
half4 c = CM_TEX(_MainTex, i.uv01.xy);
float3 nt = UnpackNormalmapRGorAG(CM_TEX(_LayerTex, i.uv01.xy));
float3 N  = normalize(nt.x * UNITY_MATRIX_V[0].xyz + nt.y * UNITY_MATRIX_V[1].xyz + nt.z * UNITY_MATRIX_V[2].xyz);   // billboard frame, as mode 17
float3 Vv = normalize(_WorldSpaceCameraPos - i.worldPos);
half   w  = saturate(0.5 * (1 + dot(Vv, -Ld)) * 0.5 * (1 + dot(UNITY_MATRIX_V[2].xyz, -Ld)));   // GW2: Ls = -shSunData (UNPROVEN direction)
float2 vt = float2(dot(Vv, UNITY_MATRIX_V[0].xyz), -dot(Vv, UNITY_MATRIX_V[1].xyz));
half4  P  = CM_TEX(_MaskTex, float2(nt.x, -nt.y) * _PtcPert.x + (vt * 2 - 1) * _PtcPert.y);   // parptrb, pardist
half4  PT = P * c;
half3  amb = max(ShadeSH9(float4(N, 1)), 0);
half3  L  = amb + sun * saturate(dot(N, Ld));
half4  r  = half4(2 * PT.rgb * vcG.rgb * _PtcPert.z * L, PT.a) + PT * _PtcColor * _PtcPert.w * w;   // dfsmult, ssscolr, sssmult
clip(r.a * vc.a - _Cutoff);
o = half4(r.rgb, r.a * vc.a);   // gamma -> project space as mode 17; then _PtcDye4
```

Per-material constants: `dfsmult.x` (2.5 / 2.0), `parptrb.x` (0.165 / 0.417), `pardist.x` (0.2 / 0.472), `ssscolr` ((1, 0.325, 0.325, 1) / white), `sssmult.x` (3 / 2) from gw2Vectors; 1875571: family 62's set (`prsmspd` 0.5, `prsmfad` 0.38, `speccp` (1,1,1,8), `parcol` 0.118 grey, `parptrb` 0.165, `pardist` 0.2) as 1377175. Dye rows: ch4 from the skin's dyes into `_PtcDye4R/G/B`.

UNPROVEN:
- The sun direction sign (`-shSunData`) and so whether the wrap terms are front- or back-lit.
- The parallax coordinate is absolute (no uv0 term): the parallax map tiles in view-dependent coordinates, read as transcribed.
- The `v7.xy * 2 - 1` on an already normalised tangent-space view vector is as read; its range is odd.
- The point-light SH (v1-v3) and the shadowless sun are not reproducible exactly; Unity's SH + main light stand in.
- 2191786 (mat 8) with A = 1 everywhere: ch4 dominates; check against the game.

## P11 lit sprite (opaque)

Members **1862573** (ps 53 / vs 0, 104 instr, 13 skins) and **866174** (ps 21 / vs 0, 63 instr, 1 skin). Two different shaders; both **opaque** (renderState 0, alpha out = StencilId), alpha-tested at a literal 0.5. Kind particle, **14 skins**. Draw as an opaque cutout particle: queue AlphaTest, ZWrite on, One / Zero, `_Cutoff` 0.5 (as family 16 mode 2, 50686).

### 1862573 (representative): = family 16 `_PtcLitMode 2` (50686) + dye

Textures: t0 52881 (colour, alpha), t1 dyemask **1861727 = (0,1,0,0) ch2** (mats 1862583 #8) / **1861669 = (1,0,0,0) ch1** (1876756 #1, 1876760 #1); t15 = shadow map (role 37, VSM). No material constants besides the hsmnt rows.

Uniforms (cb0): StencilId 0, WorldToShadowD 1, shRed 2, shGreen 3, shBlue 4, shSun 5, shSunColor 6, shSunData 7, hsmnta..n 10-21 (sequential).

VS 0: `v0 = uv0`, `v1` = the particle normal, `v2` = shadow coords, `v3` = vertex point lights (rgb), `v4` = vertex colour, `v5` fog.

```hlsl
float4 T = t0(uv0);  clip(T.a - 0.5);                         // no vertex alpha in the test
float  sh = VSM(t15, v2) (lerped by WorldToShadowD / shSunData.w);   // engine shadow
float  wv = dot(normalize(shSun.xyz), N) * 0.5 + 0.5;          // N = v1
float3 L  = 2 * (shSunColor.rgb * (1 - (1 - wv)^2) * sh + sat(vtxLights)) * vc.rgb
          + sat(float3(dot(float4(N,1), shRed), dot(.., shGreen), dot(.., shBlue)));
// lift to lightness 0.1 (literal): l = (max + min)/2, L = lerp(L * 0.1 / l, L, sat(5 (max + min)))   (HSL lightness)
float3 x  = T.rgb * L;
rgb = sequential dye(x);   // 1861727 -> rows2(x); 1861669 -> rows1(x)
out = float4(rgb * (1 - fog.w) + fog.rgb, StencilId);
```

That is CastlemistMaterials' family 16 mode 2 (50686: "wrap-lit sun x 2 vc + SH, lifted to lightness minlum", opaque cut 0.5) with minlum = the literal 0.1, plus the dye on the lit colour. The mode 2 code clips `c.a * vc.a - 0.5`; 1862573 clips `T.a - 0.5` (no vertex alpha), a minor difference.

### 866174 (member): two-tone normal-mapped sprite, no dye

Textures: t0 1009181 (colour), t1 1009183 (normal, **sampled raw and normalised**: `normalize(t1.rgb)`, no `x 2 - 1`). Uniforms: StencilId 0, collit 2, colshad 3, speccp 4. VS: `v1` = `normalize(V + shSunData.xyz)` (a half vector), `v2..v4.xyz` tangent frame, `v2..v4.w` = V.

```hlsl
float4 T = t0(uv0);  clip(T.a * vc.a - 0.5);
float3 N = normalize(TBN * normalize(t1(uv0).rgb));
float  k = sat(dot(N, H));                                     // H = normalize(V + shSunData)
float3 rgb = 2 * T.rgb * vc.rgb * lerp(collit, colshad, k)     // NB colshad at k = 1, as read
           + pow(abs(dot(N, V)), speccp.w) * speccp.rgb;
out = float4(rgb fogged, StencilId);
```

It shares textures with 1009180 (family 16 mode 16) but not its shader: no light buffer, a constant two-colour ramp instead.

Castlemist coverage:

| part | existing | status |
|---|---|---|
| 1862573 lighting, cutout, opaque | family 16 `_PtcLitMode 2`, `_PtcLitK.z` = 0.1 | covered (clip uses vc.a too: harmless for vc.a = 1) |
| 1862573 dye (single channel) | `_PtcDye4` filled with ch2 / ch1 rows | covered; `_PtcDye4` runs before the fog, as GW2, and weights the row offset by `sat(a) max(g)` (a = 1 here, but `max(g)` still scales the offset: UNPROVEN size of that deviation) |
| 866174 | none | **MISSING**: proposed `_PtcLitMode 21` "two-tone" |

Proposed **`_PtcLitMode 21` "two-tone"** (no new texture; the normal in `_LayerTex`):

```hlsl
half4 c = CM_TEX(_MainTex, i.uv01.xy);  clip(c.a * vc.a - 0.5);
float3 nt = normalize(CM_TEX(_LayerTex, i.uv01.xy).rgb);     // GW2 reads it raw (a signed/UNPROVEN format): import linear, no UnpackNormal
float3 N  = normalize(nt.x * UNITY_MATRIX_V[0].xyz + nt.y * UNITY_MATRIX_V[1].xyz + nt.z * UNITY_MATRIX_V[2].xyz);
float3 Vv = normalize(_WorldSpaceCameraPos - i.worldPos);
half   k  = saturate(dot(N, normalize(Vv + Ld)));
half3  rgb = 2 * cg * vcG.rgb * lerp(_PtcGlowA.rgb, _PtcGlowB.rgb, k) + pow(abs(dot(N, Vv)), _PtcColor.w) * _PtcColor.rgb;   // collit, colshad, speccp
o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), 1);
```

Per-material constants: 1862573 none but the dye rows (ch2 for 1861727 materials, ch1 for 1861669). 866174: `collit` (0.345, 0.314, 0.294), `colshad` (0.2, 0.2, 0.2), `speccp` (0.631 grey, 32) from gw2Vectors.

UNPROVEN:
- 1862573: the VSM shadow and the vertex point lights are not ported (Unity's main light / SH stand in, as mode 2 does).
- 866174: `shSunData.xyz` read as toward the sun; then `colshad` is the colour facing the light, which looks inverted. The raw-normalised normal map format is unread.

## P12 sheen (nfallof surften)

Representative **1876825** (ps 22 / vs 0, 153 instr). Members 1876825 (2 skins), 958055 (1). Kind particle (normal + tangent vertex), **3 skins**. renderState 0x10006565000 = **SrcAlpha / InvSrcAlpha**, AlphaRef discard, soft fade.

Textures (model 1876849 mat 2; 2286696 #7 has diffuse 1763247):

| slot | fileId | role | UV |
|---|---|---|---|
| t0 | 1196990 / 1763247 | colour; **alpha = the erosion threshold map** | uv0 |
| t1 | 1196992 | normal (rg x 2 - 1, z rebuilt) | uv0 |
| t2 | 643053 = (0,0,0,1) | dyemask | uv0 |
| t13 | engine | env cube (role 33) | reflect |
| t12 | engine | scene depth (role 35) | screen |

Uniforms (cb0): ScreenDims 0, AlphaRef 1, TexelOffset 2, hsmnta..n 4-15 (sequential), nfallof 16, surften 17, speccp 18, envcol 19, opacity 20, depdist 21.

VS 0: `v0.xy` uv0, `v0.z` depth, `v1..v3.xyz` tangent frame, `v1..v3.w` V, `v4` vertex colour, `v5` fog.

```hlsl
float4 T  = t0(uv0);  float n = nfallof.x;
float  x0 = sat(1 - vc.a + n), y0 = x0 + 3 n;
float  band = smooth(sat((y0 - T.a) / (3 n))) * smooth(sat((T.a - x0) / (3 n)));    // a ring just outside the eroding edge
float2 m2 = t1(uv0).rg * 2 - 1;  float3 m = float3(m2, sqrt(max(1 - dot(m2,m2), 0)));
float  ia = sat(1 - vc.a);
float  f  = smooth(sat((ia + n - T.a) / (2 n)));                                     // family 81's f
float3 Np = m * f - m * band * surften.x;                                             // the "surface tension" dent
float3 N1 = normalize(TBN * (Np + float3(-0.326078, -0.326078, 1)));
float3 N2 = normalize(TBN * (Np + float3( 0.003922,  0.003922, 1)));
float  s  = pow(abs(dot(N1, V)), speccp.w);
float  a  = (s * speccp.x + opacity.x) * smooth(sat(100 * (T.a - ia))) * soft(depdist.x);
clip(a - AlphaRef);
float4 e  = envCube(reflect(-V, N2));  float3 env = (e.rgb / e.a)^2;
float3 x  = 2 * T.rgb * vc.rgb;  x = sequential dye(x);                               // 643053 -> rows4(x)
out = float4((x + s * speccp.rgb + env * envcol.rgb) * (1 - fog.w) + fog.rgb, a);
```

Members: 958055 (model 2220843 #0) is the same stream without the dye (no t2, no hsmnt; the diff is register allocation only). Its constants: nfallof 0.22, surften 2, speccp (1,1,1,60), envcol 0.102 grey, depdist 17.

Castlemist coverage:

| part | existing | status |
|---|---|---|
| f, N1 = n f + (-0.326, -0.326, 1), s = abs(N.V)^speccp.w, alpha, rgb = 2 T vc + s speccp | family 81 (3121240) | covered |
| the `band` x `surften` normal dent | none | **MISSING** (option on 81) |
| env-cube reflection x envcol along a second normal N2 | none in family 81 (family 72 / 74 use the probe) | **MISSING** (option on 81) |
| ch4 dye | `_PtcDye4` | covered |

Proposed option on family 81, **`_PtcSoftPert 1` "sheen surface"** (no new texture; `_EnvCube` exists in the particle shader, the probe when unbound):

```hlsl
half x0 = saturate(1 - vc.a + _PtcPert.x), y0 = x0 + 3 * _PtcPert.x;
half band = CM_Smooth01(saturate((y0 - c.a) / (3 * _PtcPert.x))) * CM_Smooth01(saturate((c.a - x0) / (3 * _PtcPert.x)));
float3 np = nu * f - nu * band * _PtcPert.z;                         // surften
float3 nt1 = float3(np.x - 0.326078, np.y + 0.326078, np.z + 1);     // as family 81's sign convention
float3 nt2 = float3(np.x + 0.003922, np.y - 0.003922, np.z + 1);
float3 N2 = normalize(nt2.x * UNITY_MATRIX_V[0].xyz + nt2.y * UNITY_MATRIX_V[1].xyz + nt2.z * UNITY_MATRIX_V[2].xyz);
half3 env = probe or _EnvCube along reflect(-Vv, N2), as family 74's (e / e.a)^2;
rgb += env * _PtcGlowA.rgb;                                           // envcol (gamma)
```

Per-material constants (gw2Vectors): `nfallof.x` → `_PtcPert.x`, `opacity.x` → `_PtcPert.y`, `surften.x` → `_PtcPert.z` (new use), `speccp` → `_PtcColor`, `envcol` → `_PtcGlowA`, `depdist.x` → `_DepDist`. 1876825: nfallof 1, surften 1, speccp (0.5,0.5,0.5,128), envcol 0.047 grey, opacity 1, depdist 3. Dye: ch4 rows (1876825 only).

UNPROVEN:
- The engine env cube (t13) is a GW2 runtime cube; the reflection probe stands in.
- The binormal sign: family 81 flips GW2's raw y; the same flip is assumed for the dent and N2.
- With nfallof = 1 (1876825) the band spans 3 units of alpha, i.e. the dent covers the whole sprite; looks unverified.

## P13 flow tint (vcolori)

Representative **1876122** (ps 31 / vs 3, 72 instr), the only member. Kind particle, **2 skins**. renderState 0x10006565000 = **SrcAlpha / InvSrcAlpha**, AlphaRef discard, soft fade.

Textures (model 3018155 #2 / #3, 3710199 #2):

| slot | fileId | role | UV |
|---|---|---|---|
| t0 | 3018117 | colour | uv0 + flow |
| t1 | 1998240 | flow | uv0 pscale + uv1 + t speedp |
| t2 | 3018115 | mask (.g) | uv0 |
| t3 | **3018119 / 3018121**: real 128x128 dyemasks, G and B only (ch2 / ch3 mixed per texel; R = A = 0) | dyemask | uv0 |

Uniforms (cb0): ScreenDims 0, Time 1, AlphaRef 2, TexelOffset 3, vcolori 5, vcoloro 6, min 7, max 8, perturb 9, pertpow 10, pscale 11, speedp 12, hsmnta..n 13-24 (sequential), depfade 25.

VS 3 (this binary): `v0.xy = TexTransform0(uv0)`, `v0.zw = TexTransform1(uv1)`, `v1.x` depth, `v2` vertex colour, `v3` fog.

```hlsl
float  k = pow(abs(vc.r * perturb.x), pertpow.x);
float2 f = t1(uv0 * pscale.x + uv1 + speedp.x * Time).rg * 2 - 1;
float4 T = t0(uv0 + f * k);
float  a = T.a * t2(uv0).g * vc.a * soft(depfade.x);  clip(a - AlphaRef);
float3 C = lerp(vcolori.rgb, vcoloro.rgb, smooth(sat((vc.g - min.x) / (max.x - min.x))));
float3 x = 2 * T.rgb * C;
float4 K = t3(uv0);   // sequential dye (the fur form): ch1..ch4 by K.rgba
out = float4(dye(x) * (1 - fog.w) + fog.rgb, a);
```

Castlemist coverage: **family 90 (618745) is this formula instruction for instruction** (flow tap, `|vc.r perturb|^pertpow`, `T.a mask.g vc.a soft`, `lerp(vcolori, vcoloro, step(vc.g; min, max))`, x 2). What 1876122 adds is the dye, and its dyemask is a **real per-texel G / B mask** (ch2 and ch3), not a constant: `_PtcDye4` (one channel for the whole sprite) cannot reproduce it.

MISSING: a per-texel dyemask option for particles. Proposed **`_PtcDyeMask 1`** (shared by every particle family, applied where `_PtcDye4` is now):

```hlsl
// new: _PtcDyeTex (texture, linear, uv0), _PtcDye1R/G/B, _PtcDye2R/G/B, _PtcDye3R/G/B (9 vectors); _PtcDye4R/G/B exist
half4 K = CM_FIRE_TEX(_PtcDyeTex, CM_FireG(i.uv01.xy));
half3 g  = gamma(o.rgb);
half3 c1 = lerp(g,  rows(g,  _PtcDye1), K.r);
half3 c2 = lerp(c1, rows(g,  _PtcDye2), K.g);      // ch2 reads the undyed colour
half3 c3 = lerp(c2, rows(c2, _PtcDye3), K.b);      // ch3 / ch4 read the post-ch2 colour
half3 c4 = lerp(c3, rows(c2, _PtcDye4), K.a);
o.rgb = linear(saturate(c4));                     // rows(x, D) = (dot(D_R.xyz, x) + D_R.w, ...)
// _PtcDyeMode 1 = the averaged form (2191510, 2498640, 3796559): w = K / sum(K); d = sum_i w_i rows_i(x); lerp(d, x, 1 - min(sum, 1))
```

One new texture property in `GW2 Particle` (10 → 11 of 64).

Per-material constants: `vcolori` → `_PtcGlowA` (0.319 / 0.847 grey), `vcoloro` → `_PtcGlowB` (0.169 / 0.592 grey), `min.x`, `max.x` → `_FlowStep.xy` (0, 1), `perturb.x` 0.1, `pertpow.x` 1, `pscale.x` 1, `speedp.x` 0.2 → `_PtcPert`, `depfade.x` (17 / 5) → `_DepDist`. Dye rows: ch2 and ch3 from the skin's dyes (ch1 / ch4 identity is fine since R = A = 0).

UNPROVEN:
- uv1 = a stable per-particle random (as family 90 assumes).
- Whether a skin's dye slots map to this effect's ch2 / ch3 the same way as the body's.

## P14 perturb glow step (glodif zotile)

Representative **2191510** (ps 12 / vs 0, 79 instr), the only member. Kind particle, **1 skin**. renderState 0x10006565000 = **SrcAlpha / InvSrcAlpha**, AlphaRef discard, soft fade.

Textures (model 2191543 #3):

| slot | fileId | role | UV |
|---|---|---|---|
| t0 | 2191515 | "background": sampled in **screen space** | screen uv x zotile + perturb |
| t1 | 638131 | perturb | uv0 uvss.z + frac(t uvss.xy) |
| t2 | 2191517 | mask (.r) | uv0' + cutptrb p (v clamped), and uv0 |
| t3 | 1861727 = (0,1,0,0) | dyemask (ch2) | uv0 |
| t4 | 2191519 | glow (.r) | uv0 |

Uniforms (cb0): ScreenDims 0, Time 1, AlphaRef 2, TexelOffset 3, hsmnta 5, zotile 6, uvss 7, perturb 8, hsmntd 9, hsmntg 10, hsmntl 11, hsmntb..m 12-15, hsmntc..n 16-19 (**averaged layout**: grouped per output row: a,d,g,l = R rows of ch1-4), glodif 20, cutptrb 21, step 22, depfade 23.

VS 0: `v0.xy = TexTransform0(uv0)`, `v0.zw = TexTransform1(uv0)` (both from TEXCOORD0), `v1.x` depth, `v2` vertex colour, `v3` fog.

```hlsl
float2 p  = t1(uv0 * uvss.z + frac(Time * uvss.xy)).xy * 2 - 1;
float2 uc = v0.zw + cutptrb.x * p;  uc.y = sat(uc.y);
float  s  = step.x;
float  x  = smooth(sat((s * t2(uc).r + s * vc.a - s) / (1 - s))) * vc.r;   // the step dissolve (family 3 form) on the perturbed mask, x vc.r
float  e  = smooth(sat(2 * t2(uv0).r));                                     // edge of the unperturbed mask
float  a  = x * e * soft(depfade.x);  clip(a - AlphaRef);
float3 B  = t0(screenUV * zotile.x + p * perturb.x).rgb;                    // screen-space background, perturbed
float4 K  = t3(uv0); float S = dot(K, 1); float4 w = K / S;                 // averaged dye -> rows2(B) with 1861727
float3 c  = lerp(dyeAvg(B, w), B, 1 - min(S, 1));
c += sat(t4(uv0).r * glodif.x);                                             // grey glow, undyed
out = float4(c * (1 - fog.w) + fog.rgb, a);
```

Castlemist coverage:

| part | existing | status |
|---|---|---|
| screen-space background at screen uv x zotile + perturb(uv0 uvss.z + frac(t uvss.xy)) x perturb | family 8 nebula (728777: `_LayerTex`, `_ScreenTile`, `_PerturbTex`, `_PtcUVSS`, `_BasePtrb`) | covered |
| alpha: step dissolve on the cutptrb-perturbed mask x vc.r x the smooth(2 mask) edge | family 8 has `a = mask.r vc.a soft` | **MISSING** (option on 8) |
| no `2 vc.rgb` on the colour | family 8 multiplies `2 vc.rgb` | **MISSING** (part of the option) |
| + glow.r x glodif | none | **MISSING** (part of the option; `_AddTex` holds the glow) |
| ch2 dye, averaged form | `_PtcDye4` with ch2 rows, applied before the glow is added in GW2 | approximately covered (Castlemist dyes after the glow is added: the glow would be dyed too) |

Proposed option on family 8, **`_PtcStepLum 2` "nebula step"** (the option values are per family; no new textures: `_MaskTex` mask, `_AddTex` glow):

```hlsl
float2 p  = CM_FIRE_TEX(_PerturbTex, g0 * _PtcUVSS.z + frac(t * _PtcUVSS.xy)).xy * 2 - 1;
float2 uc = float2(g0.x, saturate(g0.y)) + _PtcPert.x * p;  uc.y = saturate(uc.y);   // cutptrb
float  s  = _StepMin;                                                                  // step
half   x  = CM_Smooth01(saturate((s * CM_FIRE_TEX(_MaskTex, uc).r + s * vcG.a - s) / max(1 - s, 1e-4))) * vcG.r;
half   e  = CM_Smooth01(saturate(2 * CM_FIRE_TEX(_MaskTex, g0).r));
half   a  = x * e * soft;  clip(a - _Cutoff);
half3  bg = background as family 8;
o = half4(bg + saturate(CM_FIRE_TEX(_AddTex, g0).r * _PtcPert.y), a);                  // glodif; dye before the glow needs the dye inside the family
```

Per-material constants (gw2Vectors): `zotile.x` 3 → `_ScreenTile`; `uvss` (0.1, 0.1, 0.889) → `_PtcUVSS`; `perturb.x` 0.25 → `_BasePtrb`; `cutptrb.x` 0.306, `glodif.x` 0.444 → `_PtcPert.xy`; `step.x` 0.639 → `_StepMin`; `depfade.x` 100 → `_DepDist`. Dye rows: ch2.

UNPROVEN:
- `v0.zw` is TexTransform1 of TEXCOORD0 (not TEXCOORD1); with identity transforms both are uv0.
- The screen uv origin / v direction against Unity's (family 8 has the same open point).

## P15 scroll abc

Representative **2498640** (ps 31 / vs 3, 75 instr), the only member. Kind particle, **1 skin**. renderState 0x10002525000 = **SrcAlpha / One** (additive), AlphaRef discard, soft fade; fog `rgb x (1 - fog.w)` (to black).

Textures (model 2498671 #0):

| slot | fileId | role | UV |
|---|---|---|---|
| t0 | 2498641 | diffuse | gp + t (difspdu, difspdv) |
| t1 | 1983405 | scrolla (.r) | gp + t (aspdu, aspdv) |
| t2 | 1676592 | scrollb (.r) | gp + t (bspdu, bspdv) |
| t3 | 57609 | scrollc (.r) | gp + t (cspdu, cspdv) |
| t4 | 2292473 | role token "normal", read as a mask (.r) | uv0 |
| t5 | 1983282 | perturb (rg x 2 - 1; measured mean (0.5, 0.5, 1, 1): near flat) | uv0 allscl pertscl |
| t6 | 643053 = (0,0,0,1) | dyedot (dyemask, ch4) | uv0 |

Uniforms (cb0): ScreenDims 0, Time 1, AlphaRef 2, TexelOffset 3, hsmnta 5, difspdu 6, pertscl 7, allscl 8, pertamt 9, difspdv 10, hsmntd/g/l 11-13, hsmntb/e/h/m 14-17, hsmntc/f/i/n 18-21 (averaged layout), aspdu 22, aspdv 23, bspdu 24, bspdv 25, cspdu 26, cspdv 27, depfade 28.

VS 3 (this binary): `v0.xy = TexTransform0(uv0)`, `v0.zw = TexTransform1(uv1)`, `v1.x` depth, `v2` vertex colour, `v3` fog.

```hlsl
float3 s3 = float3(uv0, uv1.x) * allscl.x;
float2 g  = s3.xy + s3.z;                                    // uv0 scaled + a per-particle phase
float2 p  = t5(s3.xy * pertscl.x).xy * 2 - 1;
float2 gp = g + p * pertamt.x;
float  m  = t2(gp + Time*bspd).r * t3(gp + Time*cspd).r * t1(gp + Time*aspd).r * t4(uv0).r;
float4 D  = t0(gp + Time * float2(difspdu, difspdv));
float  a  = m * D.a * vc.a * soft(depfade.x);  clip(a - AlphaRef);
float3 c  = averaged dye(D.rgb)   // 643053 -> rows4(D.rgb)
out = float4(2 * c * vc.rgb * (1 - fog.w), a);               // SrcAlpha / One
```

Castlemist coverage: nothing matches the three-scroller product on a perturbed uv. Family 51 (polar scroll, 1009882) multiplies three scroller taps but on a polar tunnel coordinate; family 9 has one scroll layer. The ch4 dye is `_PtcDye4` (dyed before the `x 2 vc.rgb` in GW2; `_PtcDye4` dyes the result: differs by the affine offset, UNPROVEN size).

Proposed new family **"triple scroll"** (next free `_PtcShader`; no new texture properties, by reusing the particle shader's slots: `_MainTex` = diffuse, `_LayerTex` = scrolla, `_AddTex` = scrollb, `_FireDetail` = scrollc, `_MaskTex` = t4, `_PerturbTex` = perturb):

```hlsl
float2 g0 = CM_FireG(i.uv01.xy) * _PtcPert.x;                         // allscl
float2 g  = g0 + rand.x * _PtcPert.x;                                 // uv1.x -> a stable random
float2 gp = g + (CM_FIRE_TEX(_PerturbTex, g0 * _PtcPert.y).xy * 2 - 1) * _PtcPert.z;   // pertscl, pertamt
half m = CM_FIRE_TEX(_LayerTex,  gp + t * _PtcRot.xy).r              // aspd
       * CM_FIRE_TEX(_AddTex,    gp + t * _PtcRot.zw).r              // bspd
       * CM_FIRE_TEX(_FireDetail, gp + t * _PtcRotB.xy).r            // cspd
       * CM_FIRE_TEX(_MaskTex, CM_FireG(i.uv01.xy)).r;
half4 D = CM_FIRE_TEX(_MainTex, gp + t * _PtcPertSpeed.xy);           // difspd
half  a = m * D.a * vc.a * soft;  clip(a - _Cutoff);
o = half4(D.rgb * vc.rgb * x2, a);                                    // + _PtcDye4 (ch4)
```

Per-material constants (gw2Vectors): allscl 1, pertscl 2, pertamt 0.2, difspd (0.24, 0), aspd (0, 0.3), bspd (0, 0.48), cspd (0, 0), depfade 17. Dye: ch4 rows.

UNPROVEN:
- uv1.x as a per-particle phase (a stable random).
- The role of t4 (token "normal", used as a plain mask .r).
- All scroll speeds in GW2 UV space (v down): sign of v in Unity.

## P16 motion flip (backa frnta)

Representative **3796559** (ps 16 / vs 0, 134 instr), the only member. Kind particle, **1 skin**. renderState 0x10006565000 = **SrcAlpha / InvSrcAlpha**, AlphaRef discard, soft fade. Despite the constant names it has **no motion-vector flipbook**: it is a perturbed, alpha-eroded smoke sprite coloured front / back.

Textures (model 3796590 #0):

| slot | fileId | role | UV |
|---|---|---|---|
| t0 | 3796560 | diffuse: four erosion masks in R, G, B, A | g (perturbed uv0) |
| t1 | 3796560 (same file) | dyemaskalpha: read .b as the alpha | g |
| t2 | 1861669 = (1,0,0,0) | dyemask (role token "normal"): ch1 | uv0 |
| t3 | 3796562 | normal (rg x 2 - 1) | g |
| t4 | 2313836 | light (macro colour index: r, g, b) | (2n - 1) normstr + macrouv.zw |
| t5 | 1998329 | perturb | uv0 distscl.x + t distdir |

Uniforms (cb0): ScreenDims 0, Time 1, shSunColor 2, AlphaRef 3, TexelOffset 4, hsmnta 7, incol 8, frontb 9, frnta 10, macrouv 11, normstr 12, distdir 13, distscl 14, diststr 15, backb 16, backa 17, lghtdir 18, bckrnge 19, backlit 20, hsmntd/g/l 21-23, b/e/h/m 24-27, c/f/i/n 28-31 (averaged layout), spcltsm 32, specstr 33, depdis 34, smoopac 35, edgsoft 36.

VS 0: `v0.xy` uv0, `v0.z` depth, `v1`, `v2` two view-related directions (summed and normalised in the PS: a half vector, UNPROVEN), `v3` vertex colour, `v4` fog.

```hlsl
float2 p1 = t5(uv0 * distscl.x + Time * distdir.xy).xy * 2 - 1;
float2 p2 = t5(uv0 * distscl.x + Time * distdir.zw).xy * 2 - 1;
float2 g  = uv0 + p1 * p2 * diststr.x;
float4 T  = t0(g);
float  S1 = smooth(sat((vc.a - smoopac.x) / (smoopac.y - smoopac.x)));
float  S2 = smooth(sat((vc.a - smoopac.z) / (smoopac.w - smoopac.z)));
float4 E  = smooth(sat((T.rbga - float4(S1, S2, S1, S2)) / edgsoft.x));  // per-channel erosion
float  A  = (E.x * E.y + E.z * E.w) * t1(g).b * soft(depdis.x);         // R x B + G x A, x the alpha map's blue
clip(A - AlphaRef);
float2 n2 = t3(g).xy * 2 - 1;  float3 n = float3(n2, sqrt(max(1 - dot(n2,n2), 0)));
float3 n1 = n * 2 - 1;                                                   // as read: a second x 2 - 1
float3 nd = normstr.x * n1;
float  d  = dot(n * (nd + n), normalize(v1 + v2));
float3 spec = smooth(sat((d - spcltsm.x) / (spcltsm.y - spcltsm.x))) * shSunColor.rgb;
float3 M  = t4(nd.xy + macrouv.zw).rgb;
float  bz = dot(lghtdir.xyz, -normalize(nd));
float  bx = smooth(sat((bz - bckrnge.z) / (bckrnge.w - bckrnge.z)));
float  by = smooth(sat((bz - bckrnge.x) / (bckrnge.y - bckrnge.x)));
float3 col = lerp(lerp(frontb, frnta, M.r), lerp(backb, backa, M.g), bx) + M.b * n.z * by * backlit.rgb;
float3 C  = averaged dye(col * incol.rgb);                               // 1861669 -> rows1(col * incol)
out = float4((C + spec * C * specstr.x) * (1 - fog.w) + fog.rgb, A);
```

Castlemist coverage:

| part | existing | status |
|---|---|---|
| front / back colour by a macro map and a view-angle band, + backlit x M.b | family 43 (2434561) / 54 (2478033): `lerp(lerp(frontb, frnta, M.r), lerp(backb, backa, M.g), wb) + F.b wl M.b backlit` | the colour formula is covered in 43 / 54, but both run a motion-vector flipbook and project the macro map in view space |
| two-tap multiplied perturb, four-channel erosion by vc.a (smoopac, edgsoft), alpha from t1.b | none | **MISSING** |
| the spec band x shSunColor x specstr | none | **MISSING** |
| ch1 dye | `_PtcDye4` with ch1 rows (dyed before the spec in GW2) | approximately covered |

Proposed new family **"eroded smoke"** (next free `_PtcShader`; no new texture properties: `_MainTex` = t0, `_MaskTex` = t1 (same file), `_LayerTex` = normal, `_AddTex` = light / macro, `_PerturbTex` = t5):

```hlsl
float2 g0 = CM_FireG(i.uv01.xy);
float2 q  = g0 * _PtcDistAmt.x;                                                       // distscl.x
float2 g  = g0 + (CM_FIRE_TEX(_PerturbTex, q + t * _PtcRot.xy).xy * 2 - 1)
               * (CM_FIRE_TEX(_PerturbTex, q + t * _PtcRot.zw).xy * 2 - 1) * _PtcDistAmt.y;   // distdir, diststr
half4 T = CM_FIRE_TEX(_MainTex, g);
half S1 = CM_PtcBand(vcG.a, _PtcMlt.xy), S2 = CM_PtcBand(vcG.a, _PtcMlt.zw);          // smoopac
half4 E = CM_Smooth01(saturate((T.rbga - half4(S1, S2, S1, S2)) / max(_PtcDistAmt.z, 1e-4)));   // edgsoft
half  A = (E.x * E.y + E.z * E.w) * CM_FIRE_TEX(_MaskTex, g).b * soft;  clip(A - _Cutoff);
// normal, macro, front / back colour, backlit: as family 54's colour block with the macro at nd.xy + macrouv.zw
// spec: CM_PtcBand(dot(n * (nd + n), H), spcltsm.xy) * sun; o = half4(C + spec C specstr, A); then _PtcDye4 (ch1)
```

Per-material constants (gw2Vectors): incol (1, 0, 0, 1: red data dyed by ch1), frontb / frnta (0.569 / 0.529 grey), backb (0.569) / backa (1), macrouv (0.001, 0.001, 0.5, 0.867), normstr 0.25, distdir (-0.05, -0.05, 0.05, -0.06), distscl 2, diststr 0.05, lghtdir (0, 0.3, 1), bckrnge (1, 1, 1, 0), backlit 0, spcltsm (0, 1), specstr 0, depdis 17, smoopac (0.5, 0, 0.5, 1), edgsoft 0.15. With specstr 0 and backlit 0 the spec and backlit terms are off for this material. Dye: ch1 rows.

UNPROVEN:
- `v1 + v2` read as a half vector (the VS was not traced in full).
- The doubled `x 2 - 1` on the normal is as read.
- With bckrnge (1, 1, 1, 0) the back band divides by zero (z = w = ... ) / gives a step: as transcribed, unverified.
- 3796559 lives on model 3796590, which also holds the failed 46230 (no colour pass).
