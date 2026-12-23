---
id: gw2-shader-facts
type: research
title: "GW2 shader facts: the materials.json `shaderFacts` v1 schema"
topics:
  - materials-shaders
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation:
  - include/castlemist/extract/shader_recipe.h
  - tools/world/castlemist-world.schema.json
  - include/castlemist/native/dxbc_ir.hpp
  - include/castlemist/native/dxbc_slice.hpp
  - src/extract/shader_recipe.cpp
  - tests/test_render_dxbc_recipe.cpp
samples: []
---

# GW2 shader facts: the materials.json `shaderFacts` v1 schema

Status: WP01 (2026-11-19) fixed the contract; WP04 writes it (below). The exporter computes
these facts for every material whose game shader resolves (`ModelMaterialCPU::recipe`,
`include/castlemist/extract/shader_recipe.h`) and writes them into `materials.json` with
`castlemist::extract::shader_facts_json`.

**WP04 (2026-11-19): written.** Every `materials.json` entry now carries `shaderFacts`
(`vrchat_export.cpp` `shader_facts_entry`), also on materials without a recipe. WP04 adds to the
v1 object, without changing the fields below:

- `source`: `"table"` (the hand table chose the profile, by id or trait), `"dataflow"` (the table
  left it at default and the recipe is derivable), `"facts"` (default, recipe not derivable: psIndex
  -1 or not decoded), `"none"` (no game shader: the object is only
  `{version, source, decoded: false, profileMatch}`).
- `profileMatch`: `{how: "id" | "trait" | "defaultCutout" | "default", tier: "read" | "alias" |
  "signature" | null, aliasOf: <AMAT> | null, profile: <the profile name used>}`. `tier` is the
  provenance of the hand row (`shader_profiles.h` `ProfileSource`).
- `derivedProfile` (default / defaultCutout materials with a recipe only): `{derivable, fields:
  {field: value}` (the fields the recipe settled, values printed as `profile_field_value` prints
  them), `evidence: {field: text}`, `gated: [fields the WP04 audit lets apply]`, `differs: {field:
  {used, derived, gated}}`}. The material keeps the profile name `default`. The gated fields are
  applied to the export only with `world-export --derived-profiles` (off by default); the audit and
  the gate are in `docs/superpowers/plans/wp04-audit.md`.
- The manifest gains `materialFacts` (a rollup; `tools/world/castlemist-world.schema.json`).
  `world-export --materials-only` writes `materials_manifest.json` instead (format
  `castlemist-world-materials`).

None of these enter `key_input`: a material's key is the same with or without them.

**WP07 (2026-11-19): where `shaderFacts` lives.** Written inline, the facts made `materials.json` about
5x bigger (Lowland Shore 16 -> 88 MB). They now live out of `materials.json`, keys unchanged:

- Each `materials.json` entry carries `"shaderFactsRef": "<40 hex>"` instead of the inline object: the
  SHA-1 of the facts object's compact JSON (dump(-1), keys in the order written). `shaderFactsRef` is
  erased from `key_input` with `shaderFacts`, so material keys do not change.
- The `materials.json` document gains `"shaderFactsFile"`: the table file, relative to the
  `materials.json` itself.
- The table file is `{"format": "castlemist-shader-facts", "version": 1, "facts": {ref: shaderFacts}}`
  (refs sorted). The objects in it are exactly the v1 objects WP04 wrote inline (WP07 checked: every
  material of a Syntri region export equals its WP04 inline object, byte for byte after the move).
- **World export (and `--materials-only`): one per-map file**, `shader_facts.json` at the export root,
  named from every model as `"../../shader_facts.json"`. Chosen over a per-model sidecar because the facts
  are almost one per AMAT, not per material: the WP04 exports hold 4834 facts objects on Lowland Shore but
  only 329 distinct (330 AMATs), and 1355 / 158 on Syntri. The table is content-addressed, so an in-place
  materials re-export can merge it into the target's table by key (a union; equal keys are equal objects).
  The manifest names it as `shaderFactsTable {file, entries}` (and `materials_manifest.json` the same).
- **Single-model export** (`write_vrchat_folder` without a shared table: model-export, the ripper): a
  per-model sidecar `<name>_shaderfacts.json` beside `materials.json`, the same format.
- Readers: resolve `shaderFactsFile` against the `materials.json`'s folder, load the table once, look up
  each entry's `shaderFactsRef`. The fields below are unchanged.

## Where the facts come from

- `include/castlemist/native/dxbc_ir.hpp`: a header-only SM4/SM5 decoder for the DXBC inside
  a bgfx blob. It gives the ISGN/OSGN elements, the declarations and every instruction with
  its full operands.
  - An unknown opcode, or operands that don't fill the instruction's length, stops decoding.
    It is listed in `unhandled` and never skipped.
  - It was checked against D3DDisassemble over 1865 distinct shaders, every shader of 31 AMATs
    plus loose blobs on disk (not dat-wide): 133,663
    instructions and 0 mismatches in mnemonic, registers, indices, masks, swizzles, modifiers
    or literals.
  - It was also checked against the old raw-token scanners in `gw2model.hpp` (discard,
    texture discard, constant alpha, normal-encode) on the same shaders: 0 disagreements.
- `include/castlemist/native/dxbc_slice.hpp`: a per-component expression DAG.
  - Straight-line code is exact.
  - if/else, switch and loops are taken as the union of their branches.
  - Leaves are `Tex(slot, channel)`, `CB(byte offset)`, `In(v#, component)` and literals.
- `src/extract/shader_recipe.cpp` classifies the leaves:
  - **Lighting**: the `sh*` rig, Sun*/Ambient/Backlight*/Light*/WorldToShadow* uniforms, and the
    light buffer (global role 34), shadow map (37) and env cube (33).
  - **Fog**: `Fog*` uniforms.
  - **Fade**: `fxclr`, `AlphaRef`, `fadedif`.
  - **Stipple**: `StippleDensity` and the scene-depth/stipple texture (35).
  - **Engine**: matrices, `TexTransform*`, `ScreenDims`, `StencilId`, and similar.
  - **Material**: every other uniform, and material textures (AMAT textureIndex < 33).
  - PS inputs are followed through the vertex shader. A PS `v#` component is matched by
    semantic to the VS output and takes its leaves: TEXCOORDn is a UV set, COLOR is vertex
    colour, and position, normal or tangent count as geometry.
- The result is cached per process, keyed by the blobs, the AMAT bindings, the MODL roles,
  the bound constants and the flags. Materials that share all of these share one recipe.

## Schema (v1)

```jsonc
"shaderFacts": {
  "version": 1,
  "source": "facts",                 // WP04 adds "table" | "twin" | "dataflow"
  "psHash": "16 hex",                // FNV-1a 64 of the PS bgfx blob = gw2dat_cli amat-census psHash
  "psNormHash": "16 hex",            // FNV-1a 64 of dxbc::normalizedListing (twin matching, below)
  "vsHash": "16 hex",
  "psIndex": 59, "vsIndex": 0,       // -1 = the AMAT has no colour PS (46230, 1465535, 3413450): nothing derivable
  "decoded": true,                   // PS and VS decoded completely
  "effect": {
    "tokenMatched": true, "quality": 3,
    "renderState": "0x...", "passFlags": "0x...",
    "depthWrite": true,               // !(passFlags & 0x40)
    "depthTest": true,                // !(passFlags & 0x20)
    "colourWrite": true,              // !(passFlags & 0x4)
    "rgbWrite": true,                 // !(passFlags & (0x4|0x8))
    "alphaWrite": true,               // !(passFlags & (0x4|0x4000))
    "decalBias": false,               // passFlags & 0x8000
    "cull": "unknown",                // reserved: the cull bits are not decoded yet
    "hasBlendedEffect": false, "blendedEffect": false,
    "alphaIsConstant": true           // the legacy scanner's answer for the picked PS
  },
  "lighting": {
    "lit": true,                      // at least one lit addend in o0.rgb
    "shRig": true, "lightBuffer": true, "backlight": false, "localLights": false,
    "envReflection": true, "shadow": false,
    "loop": false,                    // the PS has a loop (taken as a union)
    "litAddends": 12, "unlitAddends": 0, "unclassifiedAddends": 0, "fogAddends": 3, "engineAddends": 0,
    "expansionCapped": false          // the sum-of-products split hit its budget (emission confidence drops)
  },
  "inputs": {
    "vertexColor": { "used": false, "channels": "xyzw", "feeds": ["lit", "opacity"] },
    "uvSets": [0, 1],                 // TEXCOORD sets reaching material-texture coordinates
    "skinned": false                  // the VS reads `grbones`
  },
  "samplers": [ {
    "slot": 0,
    "textureIndex": 0,                // AMAT binding: material texture index, or global role id (>= 33); -1 unbound
    "role": "diffuse",                // MODL texture role (token up to '_'); "" without a model
    "global": null,                   // "envCube" | "lightBuffer" | "sceneDepth" | "shadow" | "global<N>"
    "dim": "2d",
    "uvSets": [0], "uvTransforms": ["TexTransform0"],
    "coordOffsetBy": [],              // slots whose samples feed these coordinates
    "coordFromPosition": false, "coordUnknown": false,
    "channels": {                     // only channels that are read
      "a": { "uses": ["discard", "lit"], "curves": ["sat(2a)-0.5", "sat(2a-1)"] }
    }
  } ],
  "uniforms": [ {
    "name": "envcr", "stage": "ps",
    "components": "x",                // components read, relative to the uniform's vec4
    "kind": "material",               // material | lighting | fog | fade | stipple | engine | unknown
    "bound": true,                    // a MODL constant binds it (material uniforms)
    "relative": false,                // read through a register index
    "feeds": ["lit"]                  // PS only
  } ],
  "alpha": {
    "output": "constant",             // none | constant | premultiplied | opacity | unknown
    "constantUniform": "StencilId",
    "diffuseAlpha": "holesAndShine",  // see below; "unknown" without a `diffuse` role
    "curves": ["sat(2a)-0.5", "sat(2a-1)"],
    "transOutput": ""                 // the blended effect's PS alpha output, when the AMAT has one
  },
  "discard": [ {
    "pass": "colour",                 // colour | prepass (every normal prepass that discards)
    "psIndex": 112,
    "kind": "texture",                // texture | stipple | fade | input | mixed | unknown
    "parts": ["texture"],             // every class found in the condition; mixed = texture + stipple
    "texture": { "slot": 0, "textureIndex": 0, "role": "diffuse", "channel": "a" },  // or null
    "curve": "sat(2a)-0.5",
    "threshold": 0.25,                // raw channel value where the test flips, or null
    "thresholdUniform": "AlphaRef",   // when the comparison is against a uniform
    "compare": "a<0.25",              // best effort, discard side
    "guarded": false,                 // inside an if
    "expr": "lt(add(sat(add(t0.w,t0.w)),-0.5),0)"
  } ],
  "emission": [ {                     // unlit addends of o0.rgb with a material leaf (positive sign, deduplicated)
    "sources": [ { "slot": 2, "textureIndex": 2, "role": "glow", "channels": "r" } ],
    "gates": ["glofade"],             // material uniforms in the addend
    "vertexColor": false,
    "curves": [],                     // curves of the source channels (sat(2a-1) = upper-half glow)
    "expr": "t4.x * add(mul(t2.x,cb0[8].x),...) * add(-(v6.w),1)"
  } ],
  "unhandled": ["ps: loop (branches taken as a union)"],
  "confidence": { "alpha": "proven", "discard": "proven", "emission": "inferred", "uv": "proven" },
  "legacy": { "textureDiscard": true, "prepassTextureCutout": true }   // the old scanners, for the audit
}
```

### Vocabularies

- **Channel `uses`:**
  - `discard`
  - `opacity`: reaches the output alpha.
  - `lit`: inside an addend of o0.rgb that also holds a lighting leaf.
  - `emission`: inside an unlit addend that has a material leaf.
  - `unclassified`: an addend with an unknown leaf, such as an unknown global role (36) or an
    input without a VS.
  - `fog`, `engine`
  - `uvOffset`: feeds another sample's coordinates.
  - `lod`: feeds another sample's lod, bias or compare value.
- **Curves:** these are affine chains of a single raw channel `a`, with `sat()` marking where a
  saturate cuts the chain. Common idioms:
  - `sat(2a)-0.5`: the `add_sat(a,a) - 0.5 < 0` clip, which discards below a = 0.25.
  - `sat(2a-1)`: the upper-half shine or glow.
  - `sat(2a)`: the lower-half opacity.
  - `2a-1`: normal decode.
  - `lerp` / `lerp by <curve>`: `mad(curve, y - x, x)`.
  - A bare scale such as `-a` or `2a` is not listed.
- **`alpha.diffuseAlpha`** is derived from the `diffuse` role's alpha channel:
  - `holesAndShine`: discard, lit and a `sat(2a-1)` curve.
  - `holes`: discard only.
  - `shine`: lit with `sat(2a-1)`.
  - `lit`: lit without the idiom.
  - `opacity`
  - `opacityAndGlow`: opacity plus emission.
  - `glow`: emission only.
  - `mixed`: a lerp, or anything else.
  - `unused`
  - `unknown`: no model, so no role.
- **Emission:** an addend counts as emission only when every leaf in it is known and none is a
  lighting leaf. An addend with an unknown leaf is counted under `unclassifiedAddends`. It is
  **never** reported as emission.
- **`psNormHash`:** the listing used for this hash has the following changes:
  - Temps are renumbered by first use.
  - cb operands become (uniform name, element within it, component) through the bgfx table.
  - `t#`/`s#` become the AMAT binding: `m<textureIndex>` for material textures or
    `g<role>` for globals. MODL token names are not used, so WP04 can hash tabled AMATs
    without loading a model.
  - `v#`/`o#` become their semantics.
  - Literal bits, opcodes, modifiers, masks and swizzles are kept, and declarations are
    reduced to a sorted set.

  A twin with other slot numbers or another cbuffer layout gets the same hash
  (`tests/test_render_dxbc_recipe.cpp` twin_hash...). **UNPROVEN** how many real twins this
  merges.

## Reserved, and key_input

- `route` and `drawnAs` are **reserved** for WP08. They are the Unity-side routing record and
  are not written by the exporter.
- None of `shaderFacts`, `route` or `drawnAs` may enter the material key (`key_input`,
  `vrchat_export.cpp`). WP04 must erase all three before hashing. Otherwise every material key
  changes and the Unity material cache churns.
- WP01 does not change export behaviour. `shaderDiscards`, the profiles and the
  `materials.json` content are unchanged. Two models (3123934 with AMATs 3576632/3576633, and
  771205 with 57224) export byte-identical before and after WP01.

## Known limits (UNPROVEN or unhandled)

- **Lit vs unlit split.** This depends on the lighting-leaf list above. Two cases fall outside it:
  - Global role **36** has no name in the codebase. 71900 and 595536 sample it at screen
    coordinates, probably the scene colour behind water. Its addends stay unclassified.
  - VS wind and vegetation uniforms (`Wind`, `WindGust`, `VegPara`) count as material
    uniforms. Because they only bend positions, a VS output that is also position-derived
    counts as geometry.
- **Sum-of-products expansion.** It expands only subtrees that mix lighting and material leaves,
  with a budget of 4096 terms. Six of the 4,287 recipes the archive's models use still hit it
  (`expansionCapped`), and their emission confidence is `unknown`.
- **Control flow.** Loops (the local-light loop in some VS) and switches are unions, so a
  loop-carried value has the leaves of one iteration.
- **Guarded discards.** A discard's kind and texture come from its condition only. The
  conditions of enclosing `if`s are kept as `guarded` and not classified. Over the 147
  discards of the 31 AMATs sampled, none is guarded.
- **Cull** is not decoded (`"unknown"`).
- **Texture vs global.** A sampler with no AMAT binding counts as a material texture when its
  slot is below 12, the legacy rule. Otherwise it is treated as the engine's fixed slot:
  12 is stipple, 13 is env, 14 and 15 are lighting.
- **`classifyShaderIR`** in `gw2model.hpp` gives the decoder-backed classifyShader flags.
  - It matches classifyShader on every shader seen so far, but the live path still calls
    classifyShader.
  - Switching is one line once a dat-wide census agrees (WP04).
