---
id: plan-wp01-recipe-vs-table
type: plan
title: "WP01 exit test: ShaderRecipe vs the hand table (2026-11-19)"
topics:
  - binary-formats
status: active
---

# WP01 exit test: ShaderRecipe vs the hand table (2026-11-19)

The recipe was run with `build_shader_recipe` over every AMAT whose blobs are on disk:
- the 13 dumps in `E:/cm_stage/amat`;
- the fixtures and spot checks the plan names (19910, 69623, 53858, 13822, 2449347, 3576632,
  3576633, 3121869, 3398800, 561567, 13843, 54632, 57634, 57224, 46230, 1465535);
- the dead firs' 3374291 and 3413450.

The raw AMATs were written by `gw2dat_cli extract` and `amat --dump-all`, castlemist's own
tools, into the session scratch folder. They are not committed. Each set comes from
`extractAmat(0)`, the engine's default token, with no MODL, so roles are unknown.
"Texture index 0" stands in for the diffuse. **It is not asserted to be the diffuse.**

## Decoder gate

- **Corpus:** every shader of the 31 raw AMATs, plus the loose `.bgfxsh` files on disk (the
  `E:/cm_stage/amat` dumps and a few blobs of about five other AMATs found in other agents'
  scratch folders), deduplicated by FNV: **1865 distinct shaders**. No census `.bgfxsh` folders existed on disk, and no
  dat-wide census was run.
- **Decoding:** 1865 of 1865 decoded completely, with 0 unhandled opcodes and no custom-data blocks.
- **Parity with the old scanners** (old count in brackets), **0 disagreements** on every flag:
  - hasDiscard (535)
  - hasTextureDiscard (415)
  - alphaIsConstant (494)
  - writesNormalEncode (110)
- **Cross-check against D3DDisassemble:** 133,663 instructions, **0 mismatches**. Each instruction
  was compared on mnemonic, operand count, registers, indices, masks, swizzles, modifiers and
  literal values.
- `classifyShaderIR` (decoder-backed) equals `classifyShader` on every fixture
  (`cm_test_native dxbc`). The live path still uses `classifyShader`.

## Agreement summary (17 AMATs in the hand table)

- **Discard source:** 17 of 17 agree.
  - The table's `clips` matches "a texture discard on texture index 0 alpha".
  - For the cutout row (53858), it matches a texture discard on the cutout layer, t1.r.
- **Diffuse alpha use:** 16 of 17 agree. The one disagreement is **1261260** (`legacy-untagged`):
  - The table says clips + `Shine`.
  - The shader's t0.a does three things at once: it discards (holes), it is the output
    opacity, and it carries a `sat(2a-1)` shine.
  - The row's own `clips=true` already implies holes. "Shine" names only part of the use,
    and the opacity use is not in the row.
- **envcr components:** 5 of 5 agree.
  - 3576632, 3576633 and 3121869 read **envcr.x only**. This matches the hardcoded
    `envScalar` ids at `vrchat_maps.cpp:159-160`.
  - 561567 and 2449347 read envcr.xyzw, an RGB tint, also as expected.

## Spot checks from the plan

| check | result |
|---|---|
| 3576632 / 3576633 / 3121869 envcr components 'x' | yes, all three |
| 3398800 texture discard on the diffuse alpha | **no, for the default-token effect.** ps 46 has no discard. Its 3 discarding prepasses are pure stipple, compared against `fxclr`. Both legacy flags are false too. **None of 3398800's 72 pixel shaders discards on a material texture:** 9 have a discard, 6 stipple and 3 fade. So the claim is false for every effect token. The texture discard the plan expects shows on the dead firs' branch cards **3374291**: colour PS and prepass both discard on t0.a, `sat(2a)-0.5`, so a<0.25. 3413450 has no colour PS (psIndex -1). |
| 13822 / 54632 / 57634 shine, no texture discard | yes. Each uses t0.a lit with a `sat(2a-1)` curve (13822: `0.35(sat(2a-1))+0.65`), and the only discards are prepass stipple. |
| 561567 / 13843 clip + sat(2a-1) shine | yes. The colour discard is t0.a `sat(2a)-0.5` (a<0.25), with a `sat(2a-1)` curve on the same channel. 561567 also has an unlit glow addend: t2.rgb x t4.rgb x `glofade`. |
| 57224 premultiplied output | yes (`alpha.output = premultiplied`). |
| 46230 / 1465535 psIndex -1 not derivable | yes. `decoded=false`, with `unhandled: no pixel shader (psIndex -1)`. |
| stipple after a sample is not a texture discard | yes. The synthetic snippet in `test_render_dxbc_recipe.cpp` gives `legacyTextureDiscard=true` but discard kind `stipple`. |

## Per-AMAT table

Discard notation:
- pass: `c` = colour, `p` = prepass.
- kind: `mixed` = texture and stipple in one condition, e.g. the prepass "stipple x sat(2a)" fade.
- `ti` = AMAT texture index.

| AMAT | table row | table clips / diffuseAlpha | recipe discards (pass:kind source compare) | recipe ti0 alpha | envcr (ps) | discard | alpha | envcr |
|---|---|---|---|---|---|---|---|---|
| 13822 | legacy-spec | False / ReflectionOnly | p:stipple - | uses=lit,lod curves=0.35(sat(2a-1))+0.65 | - | agree | agree | - |
| 13843 | prop-lit | True / HolesAndShine | c:texture t0.a(ti0) a<0.25<br>p:mixed t0.a(ti0)<br>p:texture t0.a(ti0) a<0.25 | uses=discard,lit,lod curves=0.5(sat(2a-1)),2(sat(2a-1)),2(sat(2a-1))-1,sat(2a)-0.5 | - | agree | agree | - |
| 19910 | prop-decal | False / Shine | p:stipple - | uses=lit curves=-(sat(2a-1)) | - | agree | agree | - |
| 46230 | (not in table) | - | psIndex -1: not derivable | no ti0 sampler | - | - | - | - |
| 53858 | prop-cutout | True / HolesAndShine cutout=cutout | c:texture t1.r(ti1)<br>p:mixed t0.a(ti0)<br>p:texture t1.r(ti1) | uses=discard,lit curves=sat(2a),sat(2a-1) | - | agree | agree | - |
| 54122 | (not in table) | - | c:texture t3.r(ti3) | uses=discard,lit,opacity curves=-(sat(2a)),sat(2a-1) | - | - | - | - |
| 54632 | subsurface-decal | False / Shine | p:stipple - | uses=lit curves=sat(2a-1) | - | agree | agree | - |
| 56168 | prop-lit | True / HolesAndShine | c:texture t0.a(ti0)<br>p:texture t0.a(ti0)<br>p:texture t0.a(ti0) a<0.25 | uses=discard,lit,opacity curves=sat(2a),sat(2a-1) | - | agree | agree | - |
| 56795 | prop-lit | True / HolesAndShine | c:texture t0.a(ti0) a<0.25<br>p:mixed t0.a(ti0)<br>p:texture t0.a(ti0) a<0.25 | uses=discard,lit curves=sat(2a)-0.5,sat(2a-1) | - | agree | agree | - |
| 57224 | fx-soft-additive | False / Intensity | none | uses=emission,opacity curves=- | - | agree | agree | - |
| 57634 | prop-lit-noclip | False / Shine | p:stipple - | uses=lit curves=sat(2a-1) | - | agree | agree | - |
| 62170 | prop-decal | False / Shine | p:stipple - | uses=lit curves=-(sat(2a-1)) | - | agree | agree | - |
| 69623 | prop-decal | True / HolesAndShine | c:texture t0.a(ti0) a<0.25<br>p:mixed t0.a(ti0)<br>p:texture t0.a(ti0) a<0.25 | uses=discard,lit curves=-(sat(2a-1)),sat(2a)-0.5 | - | agree | agree | - |
| 69856 | prop-projector | False / Shine | p:stipple - | uses=lit curves=-(sat(2a-1)) | - | agree | agree | - |
| 71900 | water-refract | False / Unused | c:input -<br>c:texture t2.r(ti2) | uses=- curves=- | - | agree | agree | - |
| 72806 | (not in table) | - | none | uses=emission,opacity curves=- | - | - | - | - |
| 198156 | (not in table) | - | p:stipple - | uses=lit,uvOffset curves=a+0.01 | - | - | - | - |
| 561567 | weapon-glow | True / HolesAndShine | c:texture t0.a(ti0) a<0.25<br>p:mixed t0.a(ti0)<br>p:texture t0.a(ti0) a<0.25 | uses=discard,lit,lod curves=sat(2a)-0.5,sat(2a-1) | xyzw | agree | agree | agree |
| 595536 | (not in table) | - | c:texture t2.r(ti2) | uses=- curves=- | - | - | - | - |
| 841306 | (not in table) | - | none | uses=emission,opacity curves=- | - | - | - | - |
| 1261260 | legacy-untagged | True / Shine | c:texture t0.a(ti0)<br>p:texture t0.a(ti0) | uses=discard,lit,opacity curves=sat(2a),sat(2a-1) | - | agree | DISAGREE | - |
| 1465535 | (not in table) | - | psIndex -1: not derivable | no ti0 sampler | - | - | - | - |
| 2272277 | (not in table) | - | c:mixed t4.r(ti4)<br>p:mixed t4.r(ti4) | uses=lit curves=sat(2a-1) | - | - | - | - |
| 2449347 | armor-mask | True / HolesAndShine | c:texture t0.a(ti0) a<0.25<br>p:mixed t0.a(ti0)<br>p:texture t0.a(ti0) a<0.25 | uses=discard,lit curves=0.35(sat(2a-1))+0.65,sat(2a)-0.5 | xyzw | agree | agree | agree |
| 3121869 | (not in table) | - | c:texture t0.a(ti0) a<0.25<br>p:mixed t0.a(ti0)<br>p:texture t0.a(ti0) a<0.25 | uses=discard,lit,lod curves=-(sat(2a-1))+1,sat(2a)-0.5 | x | - | - | agree |
| 3374291 | prop-decal | True / HolesAndShine | c:texture t0.a(ti0) a<0.25<br>p:mixed t0.a(ti0)<br>p:texture t0.a(ti0) a<0.25 | uses=discard,lit,lod curves=-(sat(2a-1)),sat(2a)-0.5 | - | agree | agree | - |
| 3398800 | (not in table) | - | p:stipple - | uses=lit curves=-(sat(2a-1)) | - | - | - | - |
| 3413450 | (not in table) | - | psIndex -1: not derivable | no ti0 sampler | - | - | - | - |
| 3576632 | (not in table) | - | p:stipple - | uses=lit,lod curves=sat(2a-1) | x | - | - | agree |
| 3576633 | (not in table) | - | p:stipple - | uses=lit,lod curves=-(sat(2a-1))+1 | x | - | - | agree |
| 3707542 | (not in table) | - | none | uses=emission,opacity curves=- | - | - | - | - |

## Notes

- **Mixed prepass discards.** Several prepasses have a second discard where the stipple noise is
  scaled by `sat(2 t0.a)`, for example 3374291 ps 81. These are reported as `mixed` and
  list both parts.
- **Thresholds.** Some colour discards have no threshold, for example 56168 and 1261260. Their
  comparison is not "affine curve vs literal" (it may be against `AlphaRef`, or the product of
  two channels). The texture leaf and the kind are still reported.
- **Unclassified addends.**
  - 71900 and 595536 (water) sample the unnamed global role 36 at screen coordinates. Their
    addends stay `unclassified`, never emission.
  - 71900's first discard is a height fade on a VS-made input (`input`).
- **Guarded discards.** A discard's kind is read from its condition only, not from enclosing
  `if`s. Over the 147 discards in this run, **0** sit inside an `if`.
- **Expansion budget.** 2272277, 2449347 and 3374291 hit the sum-of-products budget, so their
  emission confidence is `unknown`.
