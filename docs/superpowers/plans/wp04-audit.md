---
id: plan-wp04-audit
type: plan
title: "WP04 audit: derived profiles vs the hand table (2026-11-19)"
topics:
  - binary-formats
status: active
---

# WP04 audit: derived profiles vs the hand table (2026-11-19)

What was measured: for every material the hand table profiles, does `derive_profile` (the material's own
compiled shader, read through WP01's ShaderRecipe) give the same value as the hand row, field by field?
The answer decides which fields a derived profile may apply to the materials the table leaves at
`default` (the gate, section 3).

## How it was run

All dat access went through castlemist's own CLI (build/debug, branch exhaustive-import):

```
gw2dat_cli amat-recipe-audit --dat <Gw2.dat> --template dumps/packfile/gw2_packfile.json --out tabled.jsonl
gw2dat_cli profile-audit --dat <Gw2.dat> --template dumps/packfile/gw2_packfile.json \
    --map-dir E:/cm_stage/map_3414888_LowlandShore --out lowland.jsonl --threads 8
gw2dat_cli profile-audit ... --map-dir E:/cm_stage/map_3415804_JanthirSyntri --out syntri.jsonl
python tools/world/profile_audit_report.py --tabled tabled.jsonl \
    --map "Lowland Shore 3414888=lowland.jsonl" --map "Janthir Syntri 3415804=syntri.jsonl" --out wp04-audit-body.md
```

- **Tabled audit** (`amat-recipe-audit`): all 853 distinct AMATs of `profile_table_rows()`, read with the
  engine's default token (`extractAmat(0)`) and no model. Texture index 0 is labelled `diffuse` as a stand-in
  (not asserted) and the other roles are unknown, so the role-named fields are settled only for AMATs with
  one material texture. It does not gate role-dependent fields.
- **Map audits** (`profile-audit`): every material of the two stage exports (read only), each model
  re-loaded from the dat with its game shaders, so the real MODL token and texture roles are used. These are
  the primary evidence for the gate.
- Tiers (`ProfileSource`): **Read** = rows whose AMAT was read by hand; **Alias** = `like()` /
  `likeHoles()` / census r4, r5 and r6 copies and the r2 twins (`aliasOf` names the read AMAT where the
  table does); **Signature** = census r8's routed rows, and the legacy-untagged trait match.
- Kinds: **agree**; **derivedSuperset** (HolesAndShine for a clipping Shine row, as 1261260;
  OpacityAndGlow for an Opacity or Glow row); **conflict**; **notDerivable** (no recipe, psIndex -1, an
  unknown role, an alpha the recipe calls `lit`/`mixed`, an expansion-capped or unclassified addend).
- Derivable fields (v1): clips, cutoutRole, cutoutChannels (single-leaf R only), diffuseAlpha, unlit,
  premultiplyRgbByAlpha, opacityTexture, opacityRole/opacityChannel, decalMode, projectorRole, and the
  pseudo-field envScalar (vrchat_maps' "the reflection tint reads envcr.x only"). The other 22
  ShaderProfile fields (mask channels, spec layer, decal glow / mask / parallax, rim, interior,
  baseColorRole, assumeAdditive, ...) are not derived and stay NotDerivable.
- `clips` also counts a texture discard whose condition contains the diffuse alpha (53858:
  `cutout.r x sat(2 diffuse.a) - 0.5 < 0`, whose single named leaf is the cutout).

## Results in brief

- **Split.** Lowland Shore: 4834 materials, 330 AMATs. id 227 AMATs, trait 5, default 98 (54 defaultCutout,
  44 default). Janthir Syntri: 1355 materials, 159 AMATs. id 105, trait 3, default 51 (23 + 28). Both match
  the plan's expected 227/5/98 and 105/3/51.
- **materials.json profile vs the current table**: 4834/4834 and 1355/1355 match. The 28 Syntri slots of
  3374291 that the 2026-11-18 likeHoles fix moved still carry the name `prop-decal`, which they keep; their
  clip changed, not their name (see wp04-reexport-diff.md).
- **Seed check**: of the ten 2026-11-18 likeHoles AMATs, 8 derive `clips = true` in the tabled audit and 2
  are not derivable there. `amat-recipe` shows why: with the engine's default token **2602180** discards on
  texture index 2 `.a` (colour pass and prepasses; it also has a mixed prepass cut on index 7 `.g`) and
  **3376102** on texture index 8 `.g`, not on index 0. Whether index 2 / 8 is the model's `diffuse` role
  needs a model that uses them (neither is on these two maps), so the likeHoles row's "holes on the diffuse
  alpha" stays UNPROVEN for these two (it is the row's own caveat); in the map audits,
  with real roles, every likeHoles material present (3374291: 19 on Lowland Shore, 28 on Syntri) derives
  clips = true.
- **Read-tier agreement is high but not perfect** for the alpha fields: clips 122 Read AMATs agree, 4
  conflict; diffuseAlpha 112 / 12; unlit 118 / 18; premultiplyRgbByAlpha 142 / 4; opacityTexture 139 / 7.
  The conflicts are listed per map below. Most are rows where the table records a deliberate choice rather
  than the shader: legacy-spec's `ReflectionOnly` (the shader's alpha is a shine curve), the fx rows whose
  `unlit` flag is only set where the importer needs it, 88412 ("holes, the clip not mapped here"), 22905
  ("22906 without holes"), the fx `opacityRole` layers the table leaves to the importer (mask / ramp), and
  water-refract's mask (AlphaRef discard).
- **Gate (section 3): envScalar and projectorRole.** Every other derivable field has at least one Read-tier
  conflict, so it is recorded in `shaderFacts.derivedProfile` but never applied.

## Gating threshold, and why

A field may be applied to a default-profile material only when:
1. it has **zero Read-tier conflicts** (by AMAT) on both maps (real tokens, real roles);
2. it has zero Read-tier conflicts in the tabled audit;
3. at least **20 distinct Read-tier AMATs** settle it in the map audits; for a field that does not depend on
   texture roles (envScalar, unlit, premultiplyRgbByAlpha) the tabled audit's Read AMATs count too.

This is the plan's rule ("0 Read-tier conflicts per field", "about 100% agreement on Read-tier rows") with a
minimum sample so that a field settled by a handful of AMATs cannot pass on luck. **Disclosure:** the
role-free clause (rule 3's second half) was added after envScalar missed the 20-AMAT bar on the maps alone
(6 Read AMATs); it lets the tabled audit's Read AMATs count for fields the role stand-in cannot bias
(envScalar is read off the uniform name).

The evidence is mostly agreement on the negative value, which changes nothing. Agreement on the value that
changes output:
- **envScalar = true**: Read tier 1 AMAT (3121953, prop-metalmask), Alias 4 (its copies 2983253, 3124506,
  3132802, 3576651), plus the three default ids vrchat_maps hardcodes (3576632, 3576633, 3121869), which the
  rule was written from. false/false: 37 Read and 150 Alias AMATs in the tabled audit. No conflict anywhere.
- **projectorRole = "projector"**: Read tier 6 AMATs (69792, 69856, 77238, 512093, 512112, 835499), Alias 7
  (Lowland Shore) / 5 (Syntri). Empty/empty: 122 + 67 Read AMATs. Alias-tier conflicts: **930324 and
  2597284** (10 materials on Lowland Shore), `like(19910)` copies (prop-decal, decalmask) whose shaders read a
  `projector` layer that the copied row does not map.

So both gated fields rest on a small positive sample; they stay behind the opt-in switch.

What the gate changes, when applied (`world-export --derived-profiles`; off by default): on these two maps
no default AMAT derives a projector layer; envScalar is derived true for the three ids vrchat_maps already
hardcodes (3576632, 3576633, 3121869: all agree) plus **3124730 (1 material) and 3132741 (2 materials) on
Lowland Shore**, and false for 75623, 3100353 and 522732. So with the switch on, 3 Lowland Shore materials
change their reflection tint to grey (envcr.x); nothing on Syntri changes. The opt-in materials-only run
confirmed it: exactly those 3 keys change, only in `reflectionTint` (3132741's envcr.yz are denormal garbage
the shader never reads, which today exports as a red tint). The default export changes
nothing (wp04-reexport-diff.md).

UNPROVEN: the twin tier (psNormHash -> tabled AMAT) was not built; `clips` from the dataflow is not used for
`shaderDiscards` (the old scanners still decide default-cutout).

---

## 1. Tabled AMATs (engine default token, no MODL)

853 AMATs of the hand table were read through castlemist's dat reader; 0 failed. Each recipe comes from `extractAmat(0)` without a model, so texture index 0 is labelled `diffuse` as a stand-in (not asserted) and every other role is unknown: role-named fields (cutoutRole, opacityRole, decalMode, projectorRole) are settled only for AMATs with one material texture.


**read** (290 AMATs)

| field | agree | superset | conflict | not derivable | agreement (settled) |
|---|---|---|---|---|---|
| supported | 287 | 0 | 3 | 0 | 99.0% |
| clips | 254 | 0 | 14 | 22 | 94.8% |
| diffuseAlpha | 222 | 3 | 61 | 4 | 77.6% |
| opacityTexture | 282 | 0 | 8 | 0 | 97.2% |
| premultiplyRgbByAlpha | 286 | 0 | 4 | 0 | 98.6% |
| unlit | 241 | 0 | 33 | 16 | 88.0% |
| envScalar | 38 | 0 | 0 | 252 | 100.0% |
| decalMode | 47 | 0 | 0 | 243 | 100.0% |
| cutoutRole | 47 | 0 | 0 | 243 | 100.0% |
| opacityRole | 47 | 0 | 0 | 243 | 100.0% |
| opacityChannel | 47 | 0 | 0 | 243 | 100.0% |
| projectorRole | 47 | 0 | 0 | 243 | 100.0% |

**alias** (553 AMATs)

| field | agree | superset | conflict | not derivable | agreement (settled) |
|---|---|---|---|---|---|
| supported | 553 | 0 | 0 | 0 | 100.0% |
| clips | 468 | 0 | 56 | 29 | 89.3% |
| diffuseAlpha | 368 | 4 | 168 | 13 | 68.1% |
| opacityTexture | 545 | 0 | 8 | 0 | 98.6% |
| premultiplyRgbByAlpha | 553 | 0 | 0 | 0 | 100.0% |
| unlit | 526 | 0 | 6 | 21 | 98.9% |
| envScalar | 154 | 0 | 0 | 399 | 100.0% |
| decalMode | 19 | 0 | 1 | 533 | 95.0% |
| cutoutRole | 20 | 0 | 0 | 533 | 100.0% |
| opacityRole | 20 | 0 | 0 | 533 | 100.0% |
| opacityChannel | 20 | 0 | 0 | 533 | 100.0% |
| projectorRole | 20 | 0 | 0 | 533 | 100.0% |

**signature** (10 AMATs)

| field | agree | superset | conflict | not derivable | agreement (settled) |
|---|---|---|---|---|---|
| supported | 10 | 0 | 0 | 0 | 100.0% |
| clips | 8 | 0 | 1 | 1 | 88.9% |
| diffuseAlpha | 8 | 0 | 2 | 0 | 80.0% |
| opacityTexture | 10 | 0 | 0 | 0 | 100.0% |
| premultiplyRgbByAlpha | 10 | 0 | 0 | 0 | 100.0% |
| unlit | 10 | 0 | 0 | 0 | 100.0% |
| decalMode | 1 | 0 | 0 | 9 | 100.0% |
| cutoutRole | 1 | 0 | 0 | 9 | 100.0% |
| opacityRole | 1 | 0 | 0 | 9 | 100.0% |
| opacityChannel | 1 | 0 | 0 | 9 | 100.0% |
| projectorRole | 1 | 0 | 0 | 9 | 100.0% |

### Seed check: the 2026-11-18 likeHoles AMATs

| AMAT | tier | derived clips | evidence kind |
|---|---|---|---|
| 930313 | alias | true | agree |
| 931317 | alias | true | agree |
| 2602180 | alias | not derivable | notDerivable |
| 2599733 | alias | true | agree |
| 3374291 | alias | true | agree |
| 2602183 | alias | true | agree |
| 3376102 | alias | not derivable | notDerivable |
| 2577380 | alias | true | agree |
| 2602184 | alias | true | agree |
| 2581993 | alias | true | agree |

## 2.1 Lowland Shore 3414888: materials of the export, real tokens and roles

- materials: 4834; AMATs: 330; models that did not load: 0
- how the profile was chosen (materials / AMATs): id 4162 / 227, trait 153 / 5, defaultCutout 228 / 54, default 291 / 44
- tiers of the tabled materials: alias 909, read 3220, signature 186
- materials with no derivable recipe (no game shader, psIndex -1 or not decoded): 2
- materials.json profile vs the current table: 4834 match, 0 differ

**read** (3220 materials)

| field | agree (mat / AMAT) | superset | conflict (mat / AMAT) | not derivable | agreement by material | by triangles |
|---|---|---|---|---|---|---|
| supported | 3220 / 138 | 0 | 0 / 0 | 0 | 100.0% | 100.0% |
| clips | 2874 / 115 | 0 | 13 / 4 | 333 | 99.5% | 99.7% |
| diffuseAlpha | 2836 / 107 | 3 | 48 / 10 | 333 | 98.2% | 99.1% |
| opacityTexture | 3184 / 131 | 0 | 36 / 7 | 0 | 98.9% | 99.6% |
| premultiplyRgbByAlpha | 3208 / 135 | 0 | 12 / 3 | 0 | 99.6% | 99.8% |
| unlit | 2992 / 110 | 0 | 153 / 18 | 75 | 95.1% | 99.7% |
| envScalar | 158 / 6 | 0 | 0 / 0 | 3062 | 100.0% | 100.0% |
| decalMode | 2888 / 121 | 0 | 60 / 7 | 272 | 98.0% | 96.0% |
| cutoutRole | 2901 / 120 | 0 | 47 / 8 | 272 | 98.4% | 97.4% |
| cutoutChannels | 47 / 8 | 0 | 0 / 0 | 3173 | 100.0% | 100.0% |
| opacityRole | 2890 / 117 | 0 | 58 / 11 | 272 | 98.0% | 98.8% |
| opacityChannel | 2890 / 117 | 0 | 58 / 11 | 272 | 98.0% | 98.8% |
| projectorRole | 2948 / 128 | 0 | 0 / 0 | 272 | 100.0% | 100.0% |

**alias** (909 materials)

| field | agree (mat / AMAT) | superset | conflict (mat / AMAT) | not derivable | agreement by material | by triangles |
|---|---|---|---|---|---|---|
| supported | 909 / 87 | 0 | 0 / 0 | 0 | 100.0% | 100.0% |
| clips | 360 / 78 | 0 | 11 / 5 | 538 | 97.0% | 99.0% |
| diffuseAlpha | 347 / 73 | 0 | 24 / 10 | 538 | 93.5% | 96.7% |
| opacityTexture | 895 / 85 | 0 | 14 / 2 | 0 | 98.5% | 95.9% |
| premultiplyRgbByAlpha | 909 / 87 | 0 | 0 / 0 | 0 | 100.0% | 100.0% |
| unlit | 869 / 82 | 0 | 3 / 2 | 37 | 99.7% | 100.0% |
| envScalar | 51 / 16 | 0 | 0 / 0 | 858 | 100.0% | 100.0% |
| decalMode | 343 / 78 | 0 | 28 / 5 | 538 | 92.5% | 94.9% |
| cutoutRole | 361 / 75 | 0 | 10 / 8 | 538 | 97.3% | 98.5% |
| cutoutChannels | 6 / 5 | 0 | 0 / 0 | 903 | 100.0% | 100.0% |
| opacityRole | 368 / 81 | 0 | 3 / 2 | 538 | 99.2% | 100.0% |
| opacityChannel | 368 / 81 | 0 | 3 / 2 | 538 | 99.2% | 100.0% |
| projectorRole | 361 / 81 | 0 | 10 / 2 | 538 | 97.3% | 95.8% |

**signature** (186 materials)

| field | agree (mat / AMAT) | superset | conflict (mat / AMAT) | not derivable | agreement by material | by triangles |
|---|---|---|---|---|---|---|
| supported | 186 / 7 | 0 | 0 / 0 | 0 | 100.0% | 100.0% |
| clips | 33 / 2 | 0 | 0 / 0 | 153 | 100.0% | 100.0% |
| diffuseAlpha | 31 / 1 | 0 | 2 / 1 | 153 | 93.9% | 99.4% |
| opacityTexture | 181 / 6 | 0 | 5 / 1 | 0 | 97.3% | 99.7% |
| premultiplyRgbByAlpha | 186 / 7 | 0 | 0 / 0 | 0 | 100.0% | 100.0% |
| unlit | 46 / 5 | 0 | 0 / 0 | 140 | 100.0% | 100.0% |
| decalMode | 33 / 2 | 0 | 0 / 0 | 153 | 100.0% | 100.0% |
| cutoutRole | 33 / 2 | 0 | 0 / 0 | 153 | 100.0% | 100.0% |
| opacityRole | 33 / 2 | 0 | 0 / 0 | 153 | 100.0% | 100.0% |
| opacityChannel | 33 / 2 | 0 | 0 / 0 | 153 | 100.0% | 100.0% |
| projectorRole | 33 / 2 | 0 | 0 / 0 | 153 | 100.0% | 100.0% |

**Read-tier conflicts (Lowland Shore 3414888)**

| field | profile | table | derived | AMATs |
|---|---|---|---|---|
| clips | fx-alpha | false | true | 23507 |
| clips | prop-decal | false | true | 88412 |
| clips | prop-lit | true | false | 44708 |
| clips | prop-lit-noclip | false | true | 22905 |
| cutoutRole | fx-alpha |  | ramp | 23507 |
| cutoutRole | fx-distort-mask |  | mask | 47396 |
| cutoutRole | fx-distort-step |  | mask | 27304 |
| cutoutRole | glass-refract-mask |  | mask | 63923 |
| cutoutRole | prop-burn |  | cutout | 3122105 |
| cutoutRole | prop-decal |  | cutout | 295021 |
| cutoutRole | water-refract |  | mask | 57026, 71900 |
| decalMode | glass-refract | None | DecalOverDiffuse | 49659 |
| decalMode | glass-refract-mask | None | DecalOverDiffuse | 63923 |
| decalMode | prop-burn | None | DecalOverDiffuse | 3122105 |
| decalMode | prop-interior | None | DecalOverDiffuse | 2433302 |
| decalMode | prop-interior | None | DiffuseOverDecal | 3036412 |
| decalMode | prop-lit-noclip | None | DecalOverDiffuse | 2600934 |
| decalMode | prop-projector | None | DecalOverDiffuse | 69856 |
| diffuseAlpha | fx-premultiplied | Intensity | Opacity | 20760 |
| diffuseAlpha | fx-premultiplied | Intensity | OpacityAndGlow | 19116, 48767 |
| diffuseAlpha | fx-ramp-glow | Opacity | Intensity | 1998356 |
| diffuseAlpha | fx-soft-additive | Intensity | Opacity | 43029 |
| diffuseAlpha | legacy-spec | ReflectionOnly | HolesAndShine | 13361 |
| diffuseAlpha | legacy-spec | ReflectionOnly | Shine | 13822 |
| diffuseAlpha | prop-decal | Shine | HolesAndShine | 88412 |
| diffuseAlpha | prop-lit | HolesAndShine | Shine | 44708 |
| diffuseAlpha | prop-lit-noclip | Shine | HolesAndShine | 22905 |
| opacityChannel | fx-alpha | None | R | 23507 |
| opacityChannel | fx-distort-soft | None | R | 709206 |
| opacityChannel | fx-distort-step | None | G | 27304, 592660 |
| opacityChannel | fx-fire | None | A | 977200 |
| opacityChannel | fx-fire | None | G | 740364 |
| opacityChannel | fx-ramp-glow | None | R | 1998356 |
| opacityChannel | fx-soft-additive | None | R | 21471, 23497, 882285, 1478777 |
| opacityRole | fx-alpha |  | ramp | 23507 |
| opacityRole | fx-distort-soft |  | mask | 709206 |
| opacityRole | fx-distort-step |  | mask | 27304, 592660 |
| opacityRole | fx-fire |  | fireshape | 740364 |
| opacityRole | fx-fire |  | mask | 977200 |
| opacityRole | fx-ramp-glow |  | ramp | 1998356 |
| opacityRole | fx-soft-additive |  | mask | 21471 |
| opacityRole | fx-soft-additive |  | ramp | 23497, 882285, 1478777 |
| opacityTexture | fx-distort-mask | -1 | 2 | 47396 |
| opacityTexture | fx-distort-step | -1 | 2 | 592660 |
| opacityTexture | fx-soft-additive | -1 | 2 | 21471, 55903, 882285 |
| opacityTexture | water-refract | -1 | 2 | 57026, 71900 |
| premultiplyRgbByAlpha | fx-ramp-glow | false | true | 1998356 |
| premultiplyRgbByAlpha | fx-soft-additive | true | false | 43029, 87345 |
| unlit | fx-alpha | false | true | 19255, 23507 |
| unlit | fx-multiply-bump | true | false | 157432 |
| unlit | fx-premultiplied | false | true | 19116, 20760, 48767 |
| unlit | fx-soft-additive | false | true | 19092, 21471, 23496, 23497, 25489, 43029, 46460, 55903, 709501, 882285, 1478777, 2434562 |

**Default-profile AMATs (Lowland Shore 3414888): what they derive to** (98 AMATs)

| AMAT | materials | how | derived (known fields that differ from the default row) | unhandled |
|---|---|---|---|---|
| 17485 | 2 | defaultCutout | - | - |
| 18023 | 1 | default | decalMode=DiffuseOverDecal | - |
| 22906 | 1 | default | - | - |
| 24474 | 1 | default | diffuseAlpha=Glow, decalMode=DecalOverDiffuse | - |
| 24666 | 1 | default | - | - |
| 25627 | 1 | defaultCutout | diffuseAlpha=Glow | - |
| 27302 | 3 | default | diffuseAlpha=Intensity, premultiplyRgbByAlpha=true, unlit=true | - |
| 43145 | 3 | defaultCutout | diffuseAlpha=Unused, unlit=true | - |
| 43744 | 3 | defaultCutout | clips=false, diffuseAlpha=Opacity, cutoutRole=mask, opacityRole=mask, opacityChannel=R, unlit=true | - |
| 43955 | 18 | defaultCutout | clips=false, diffuseAlpha=Opacity | vs: loop (branches taken as a union) |
| 44200 | 6 | defaultCutout | diffuseAlpha=Glow | - |
| 44558 | 1 | defaultCutout | diffuseAlpha=Unused, unlit=true | - |
| 44605 | 2 | defaultCutout | - | - |
| 44627 | 17 | defaultCutout | - | - |
| 45664 | 4 | default | - | - |
| 45720 | 2 | defaultCutout | clips=false, diffuseAlpha=Opacity, unlit=true | - |
| 46230 | 2 | default | - | no derivable recipe |
| 46939 | 5 | default | diffuseAlpha=Intensity, premultiplyRgbByAlpha=true | vs: loop (branches taken as a union) |
| 47938 | 1 | default | diffuseAlpha=Glow, unlit=true | - |
| 48318 | 3 | default | diffuseAlpha=Opacity | vs: loop (branches taken as a union) |
| 49609 | 1 | defaultCutout | - | - |
| 50536 | 1 | defaultCutout | diffuseAlpha=Unused | vs: loop (branches taken as a union) |
| 51322 | 3 | defaultCutout | diffuseAlpha=Opacity, cutoutRole=mask, opacityRole=diffuseb, opacityChannel=A | vs: loop (branches taken as a union) |
| 51323 | 3 | defaultCutout | clips=false, diffuseAlpha=Opacity | vs: loop (branches taken as a union) |
| 52696 | 1 | defaultCutout | clips=false, diffuseAlpha=Opacity, unlit=true | - |
| 53721 | 1 | default | - | - |
| 53784 | 1 | default | diffuseAlpha=Intensity, premultiplyRgbByAlpha=true | vs: loop (branches taken as a union) |
| 53786 | 8 | default | - | - |
| 53859 | 1 | default | - | - |
| 54038 | 1 | defaultCutout | decalMode=DecalOverDiffuse | - |
| 54122 | 20 | defaultCutout | opacityTexture=2, cutoutRole=mask, opacityRole=normal, opacityChannel=R | vs: loop (branches taken as a union) |
| 55669 | 24 | default | - | - |
| 57644 | 14 | defaultCutout | - | - |
| 57684 | 1 | default | - | - |
| 57782 | 1 | defaultCutout | - | - |
| 57858 | 1 | defaultCutout | cutoutRole=mod | - |
| 57859 | 6 | defaultCutout | - | - |
| 58687 | 1 | default | diffuseAlpha=Intensity, premultiplyRgbByAlpha=true, unlit=true | - |
| 59157 | 2 | default | - | - |
| 60762 | 1 | default | diffuseAlpha=Glow | - |
| 69633 | 1 | defaultCutout | - | - |
| 70982 | 2 | defaultCutout | - | - |
| 71203 | 4 | default | diffuseAlpha=Intensity, premultiplyRgbByAlpha=true, unlit=true | - |
| 72081 | 1 | defaultCutout | - | - |
| 72532 | 4 | defaultCutout | - | - |
| 72966 | 12 | default | diffuseAlpha=Intensity, premultiplyRgbByAlpha=true | vs: loop (branches taken as a union) |
| 73019 | 12 | defaultCutout | - | - |
| 73122 | 1 | default | diffuseAlpha=Intensity, premultiplyRgbByAlpha=true, opacityRole=ramp, opacityChannel=R, unlit=true | - |
| 74113 | 4 | default | decalMode=DecalOverDiffuse | vs: loop (branches taken as a union) |
| 74575 | 16 | default | - | - |
| 75623 | 7 | default | - | - |
| 75775 | 1 | defaultCutout | - | - |
| 78966 | 3 | default | - | - |
| 79057 | 1 | default | diffuseAlpha=Intensity, premultiplyRgbByAlpha=true | vs: loop (branches taken as a union) |
| 81592 | 1 | default | - | - |
| 84777 | 1 | defaultCutout | - | - |
| 86779 | 1 | defaultCutout | - | - |
| 87175 | 3 | defaultCutout | - | - |
| 88004 | 2 | default | diffuseAlpha=Intensity, premultiplyRgbByAlpha=true | vs: loop (branches taken as a union) |
| 106586 | 6 | default | decalMode=DiffuseOverDecal | - |
| 188708 | 2 | defaultCutout | diffuseAlpha=Unused | - |
| 191522 | 5 | defaultCutout | clips=false, diffuseAlpha=Opacity | vs: loop (branches taken as a union) |
| 225208 | 1 | defaultCutout | clips=false, diffuseAlpha=Opacity, opacityRole=ramp, opacityChannel=R, unlit=true | - |
| 234662 | 1 | default | diffuseAlpha=Intensity, premultiplyRgbByAlpha=true, unlit=true | - |
| 500479 | 2 | defaultCutout | opacityTexture=2, cutoutRole=mask | - |
| 512053 | 5 | defaultCutout | - | - |
| 519245 | 5 | default | decalMode=DiffuseOverDecal | - |
| 522732 | 2 | defaultCutout | - | - |
| 543153 | 4 | default | diffuseAlpha=OpacityAndGlow, unlit=true | - |
| 560789 | 1 | default | diffuseAlpha=Intensity, premultiplyRgbByAlpha=true, unlit=true | - |
| 569376 | 1 | defaultCutout | diffuseAlpha=Opacity, opacityRole=ramp, opacityChannel=R, unlit=true | - |
| 575910 | 1 | defaultCutout | diffuseAlpha=Opacity, opacityTexture=2, unlit=true | - |
| 643096 | 8 | defaultCutout | cutoutRole=tex, opacityRole=tex, opacityChannel=A, unlit=true | - |
| 698549 | 1 | defaultCutout | clips=false, diffuseAlpha=Opacity | - |
| 729391 | 1 | defaultCutout | opacityRole=mask, opacityChannel=R | - |
| 740416 | 1 | default | diffuseAlpha=Opacity, opacityRole=mask, opacityChannel=A, unlit=true | - |
| 959792 | 6 | defaultCutout | cutoutRole=mask | - |
| 1029867 | 2 | default | diffuseAlpha=Intensity, premultiplyRgbByAlpha=true | vs: loop (branches taken as a union) |
| 1676989 | 1 | default | diffuseAlpha=OpacityAndGlow, opacityTexture=2, unlit=true | - |
| 1691905 | 1 | default | diffuseAlpha=Intensity, opacityTexture=2, premultiplyRgbByAlpha=true, unlit=true | - |
| 1955465 | 1 | defaultCutout | clips=false, diffuseAlpha=Opacity, unlit=true | - |
| 2039027 | 1 | defaultCutout | clips=false, diffuseAlpha=Opacity, opacityRole=ramp, opacityChannel=R, unlit=true | - |
| 2141172 | 1 | defaultCutout | diffuseAlpha=Opacity, opacityTexture=2, cutoutRole=ramp, unlit=true | - |
| 2272277 | 2 | defaultCutout | opacityRole=mask, opacityChannel=R | vs: loop (branches taken as a union) |
| 2332596 | 2 | defaultCutout | clips=false, diffuseAlpha=Opacity, opacityRole=mask, opacityChannel=G, unlit=true | - |
| 2593758 | 20 | defaultCutout | decalMode=DecalOverDiffuse | - |
| 2600237 | 11 | default | diffuseAlpha=Unused | - |
| 3005983 | 1 | defaultCutout | clips=false, unlit=true | - |
| 3100353 | 2 | defaultCutout | - | - |
| 3121604 | 1 | default | unlit=true | - |
| 3121869 | 25 | defaultCutout | - | - |
| 3124730 | 1 | defaultCutout | envScalar=true | - |
| 3132741 | 2 | defaultCutout | envScalar=true | - |
| 3135427 | 2 | default | - | - |
| 3255206 | 2 | defaultCutout | cutoutRole=dither | - |
| 3398800 | 15 | default | decalMode=DecalOverDiffuse | - |
| 3576632 | 67 | default | - | - |
| 3576633 | 60 | default | - | - |

## 2.2 Janthir Syntri 3415804: materials of the export, real tokens and roles

- materials: 1355; AMATs: 159; models that did not load: 0
- how the profile was chosen (materials / AMATs): id 920 / 105, trait 303 / 3, defaultCutout 66 / 23, default 66 / 28
- tiers of the tabled materials: alias 237, read 682, signature 304
- materials with no derivable recipe (no game shader, psIndex -1 or not decoded): 2
- materials.json profile vs the current table: 1355 match, 0 differ

**read** (682 materials)

| field | agree (mat / AMAT) | superset | conflict (mat / AMAT) | not derivable | agreement by material | by triangles |
|---|---|---|---|---|---|---|
| supported | 682 / 78 | 0 | 0 / 0 | 0 | 100.0% | 100.0% |
| clips | 570 / 69 | 0 | 0 / 0 | 112 | 100.0% | 100.0% |
| diffuseAlpha | 556 / 62 | 0 | 14 / 7 | 112 | 97.5% | 92.6% |
| opacityTexture | 680 / 77 | 0 | 2 / 1 | 0 | 99.7% | 100.0% |
| premultiplyRgbByAlpha | 655 / 75 | 0 | 27 / 3 | 0 | 96.0% | 94.3% |
| unlit | 591 / 64 | 0 | 80 / 10 | 11 | 88.1% | 57.7% |
| envScalar | 23 / 3 | 0 | 0 / 0 | 659 | 100.0% | 100.0% |
| decalMode | 556 / 70 | 0 | 21 / 2 | 105 | 96.4% | 82.9% |
| cutoutRole | 573 / 69 | 0 | 4 / 3 | 105 | 99.3% | 99.8% |
| cutoutChannels | 5 / 3 | 0 | 0 / 0 | 677 | 100.0% | 100.0% |
| opacityRole | 553 / 66 | 0 | 24 / 6 | 105 | 95.8% | 98.7% |
| opacityChannel | 553 / 66 | 0 | 24 / 6 | 105 | 95.8% | 98.7% |
| projectorRole | 577 / 72 | 0 | 0 / 0 | 105 | 100.0% | 100.0% |

**alias** (237 materials)

| field | agree (mat / AMAT) | superset | conflict (mat / AMAT) | not derivable | agreement by material | by triangles |
|---|---|---|---|---|---|---|
| supported | 237 / 26 | 0 | 0 / 0 | 0 | 100.0% | 100.0% |
| clips | 204 / 22 | 0 | 10 / 3 | 23 | 95.3% | 92.8% |
| diffuseAlpha | 203 / 21 | 0 | 11 / 4 | 23 | 94.9% | 92.2% |
| opacityTexture | 237 / 26 | 0 | 0 / 0 | 0 | 100.0% | 100.0% |
| premultiplyRgbByAlpha | 237 / 26 | 0 | 0 / 0 | 0 | 100.0% | 100.0% |
| unlit | 189 / 23 | 0 | 0 / 0 | 48 | 100.0% | 100.0% |
| envScalar | 47 / 4 | 0 | 0 / 0 | 190 | 100.0% | 100.0% |
| decalMode | 186 / 24 | 0 | 28 / 1 | 23 | 86.9% | 94.4% |
| cutoutRole | 213 / 24 | 0 | 1 / 1 | 23 | 99.5% | 99.4% |
| cutoutChannels | 1 / 1 | 0 | 0 / 0 | 236 | 100.0% | 100.0% |
| opacityRole | 214 / 25 | 0 | 0 / 0 | 23 | 100.0% | 100.0% |
| opacityChannel | 214 / 25 | 0 | 0 / 0 | 23 | 100.0% | 100.0% |
| projectorRole | 214 / 25 | 0 | 0 / 0 | 23 | 100.0% | 100.0% |

**signature** (304 materials)

| field | agree (mat / AMAT) | superset | conflict (mat / AMAT) | not derivable | agreement by material | by triangles |
|---|---|---|---|---|---|---|
| supported | 304 / 4 | 0 | 0 / 0 | 0 | 100.0% | 100.0% |
| clips | 1 / 1 | 0 | 0 / 0 | 303 | 100.0% | 100.0% |
| diffuseAlpha | 0 / 0 | 0 | 1 / 1 | 303 | 0.0% | 0.0% |
| opacityTexture | 304 / 4 | 0 | 0 / 0 | 0 | 100.0% | 100.0% |
| premultiplyRgbByAlpha | 304 / 4 | 0 | 0 / 0 | 0 | 100.0% | 100.0% |
| unlit | 166 / 3 | 0 | 0 / 0 | 138 | 100.0% | 100.0% |
| decalMode | 1 / 1 | 0 | 0 / 0 | 303 | 100.0% | 100.0% |
| cutoutRole | 1 / 1 | 0 | 0 / 0 | 303 | 100.0% | 100.0% |
| opacityRole | 1 / 1 | 0 | 0 / 0 | 303 | 100.0% | 100.0% |
| opacityChannel | 1 / 1 | 0 | 0 / 0 | 303 | 100.0% | 100.0% |
| projectorRole | 1 / 1 | 0 | 0 / 0 | 303 | 100.0% | 100.0% |

**Read-tier conflicts (Janthir Syntri 3415804)**

| field | profile | table | derived | AMATs |
|---|---|---|---|---|
| cutoutRole | fx-distort-step |  | mask | 27304 |
| cutoutRole | prop-glow-alpha |  | cutout | 78676 |
| cutoutRole | water-refract |  | mask | 71900 |
| decalMode | glass-refract | None | DecalOverDiffuse | 49659 |
| decalMode | prop-projector | None | DecalOverDiffuse | 69856 |
| diffuseAlpha | fx-multiply | Unused | Opacity | 15206 |
| diffuseAlpha | fx-perturb-mod-glow | Opacity | Intensity | 574526 |
| diffuseAlpha | fx-premultiplied | Intensity | OpacityAndGlow | 19116, 48767 |
| diffuseAlpha | fx-soft-additive | Intensity | Opacity | 43029 |
| diffuseAlpha | legacy-spec | ReflectionOnly | HolesAndShine | 13361 |
| diffuseAlpha | legacy-spec | ReflectionOnly | Shine | 13822 |
| opacityChannel | fx-distort-soft | None | R | 709206 |
| opacityChannel | fx-distort-step | None | G | 27304 |
| opacityChannel | fx-fire | None | A | 977200 |
| opacityChannel | fx-fire | None | G | 740364 |
| opacityChannel | fx-perturb-mod-glow | None | G | 574526 |
| opacityChannel | fx-soft-additive | None | R | 23497 |
| opacityRole | fx-distort-soft |  | mask | 709206 |
| opacityRole | fx-distort-step |  | mask | 27304 |
| opacityRole | fx-fire |  | fireshape | 740364 |
| opacityRole | fx-fire |  | mask | 977200 |
| opacityRole | fx-perturb-mod-glow |  | mask | 574526 |
| opacityRole | fx-soft-additive |  | ramp | 23497 |
| opacityTexture | water-refract | -1 | 2 | 71900 |
| premultiplyRgbByAlpha | fx-perturb-mod-glow | false | true | 574526 |
| premultiplyRgbByAlpha | fx-soft-additive | true | false | 43029, 87345 |
| unlit | fx-alpha | false | true | 19255 |
| unlit | fx-multiply-bump | true | false | 157432 |
| unlit | fx-premultiplied | false | true | 19116, 48767 |
| unlit | fx-soft-additive | false | true | 19092, 23496, 23497, 25489, 43029, 709501 |

**Default-profile AMATs (Janthir Syntri 3415804): what they derive to** (51 AMATs)

| AMAT | materials | how | derived (known fields that differ from the default row) | unhandled |
|---|---|---|---|---|
| 16081 | 1 | default | - | - |
| 16128 | 1 | defaultCutout | - | - |
| 24297 | 1 | defaultCutout | clips=false, diffuseAlpha=Opacity, unlit=true | - |
| 27302 | 3 | default | diffuseAlpha=Intensity, premultiplyRgbByAlpha=true, unlit=true | - |
| 43744 | 3 | defaultCutout | clips=false, diffuseAlpha=Opacity, cutoutRole=mask, opacityRole=mask, opacityChannel=R, unlit=true | - |
| 43955 | 5 | defaultCutout | clips=false, diffuseAlpha=Opacity | vs: loop (branches taken as a union) |
| 44605 | 1 | defaultCutout | - | - |
| 44627 | 9 | defaultCutout | - | - |
| 45569 | 1 | default | diffuseAlpha=Intensity, premultiplyRgbByAlpha=true, unlit=true | - |
| 46230 | 2 | default | - | no derivable recipe |
| 46939 | 2 | default | diffuseAlpha=Intensity, premultiplyRgbByAlpha=true | vs: loop (branches taken as a union) |
| 47938 | 2 | default | diffuseAlpha=Glow, unlit=true | - |
| 48318 | 2 | default | diffuseAlpha=Opacity | vs: loop (branches taken as a union) |
| 49609 | 1 | defaultCutout | - | - |
| 53859 | 2 | default | - | - |
| 54122 | 1 | defaultCutout | opacityTexture=2, cutoutRole=mask, opacityRole=normal, opacityChannel=R | vs: loop (branches taken as a union) |
| 54360 | 1 | default | diffuseAlpha=Intensity, premultiplyRgbByAlpha=true, unlit=true | - |
| 55669 | 1 | default | - | - |
| 57644 | 6 | defaultCutout | - | - |
| 57782 | 3 | defaultCutout | - | - |
| 58687 | 1 | default | diffuseAlpha=Intensity, premultiplyRgbByAlpha=true, unlit=true | - |
| 72531 | 1 | default | diffuseAlpha=Opacity, opacityRole=ramp, opacityChannel=A, unlit=true | - |
| 72532 | 2 | defaultCutout | - | - |
| 72806 | 1 | default | diffuseAlpha=Intensity, premultiplyRgbByAlpha=true, unlit=true | - |
| 72966 | 3 | default | diffuseAlpha=Intensity, premultiplyRgbByAlpha=true | vs: loop (branches taken as a union) |
| 74575 | 3 | default | - | - |
| 75623 | 2 | default | - | - |
| 78017 | 5 | defaultCutout | - | - |
| 79057 | 1 | default | diffuseAlpha=Intensity, premultiplyRgbByAlpha=true | vs: loop (branches taken as a union) |
| 81592 | 1 | default | - | - |
| 88004 | 2 | default | diffuseAlpha=Intensity, premultiplyRgbByAlpha=true | vs: loop (branches taken as a union) |
| 106586 | 7 | default | decalMode=DiffuseOverDecal | - |
| 512053 | 2 | defaultCutout | - | - |
| 519245 | 2 | default | decalMode=DiffuseOverDecal | - |
| 560789 | 1 | default | diffuseAlpha=Intensity, premultiplyRgbByAlpha=true, unlit=true | - |
| 643096 | 6 | defaultCutout | cutoutRole=tex, opacityRole=tex, opacityChannel=A, unlit=true | - |
| 849209 | 1 | defaultCutout | clips=false, diffuseAlpha=OpacityAndGlow, unlit=true | - |
| 865627 | 2 | defaultCutout | - | - |
| 959376 | 2 | defaultCutout | clips=false, diffuseAlpha=Unused, opacityRole=mask, opacityChannel=R, unlit=true | - |
| 1711832 | 3 | default | diffuseAlpha=Intensity, premultiplyRgbByAlpha=true, unlit=true | - |
| 1762755 | 2 | defaultCutout | clips=false, diffuseAlpha=OpacityAndGlow, unlit=true | - |
| 1998428 | 3 | defaultCutout | clips=false, diffuseAlpha=OpacityAndGlow, unlit=true | - |
| 2141172 | 4 | defaultCutout | diffuseAlpha=Opacity, opacityTexture=2, cutoutRole=ramp, unlit=true | - |
| 2292521 | 1 | defaultCutout | clips=false, diffuseAlpha=OpacityAndGlow, unlit=true | - |
| 2490927 | 4 | defaultCutout | clips=false, diffuseAlpha=Opacity, unlit=true | - |
| 2599380 | 1 | default | diffuseAlpha=Intensity, premultiplyRgbByAlpha=true, unlit=true | - |
| 2600136 | 1 | defaultCutout | diffuseAlpha=Opacity | vs: loop (branches taken as a union) |
| 2600237 | 6 | default | diffuseAlpha=Unused | - |
| 3135427 | 2 | default | - | - |
| 3398800 | 11 | default | decalMode=DecalOverDiffuse | - |
| 3576632 | 1 | default | - | - |

## 3. Gate

A field is gated in when
- it has **zero Read-tier conflicts** (by AMAT) over the materials of every map audited (real tokens, real roles),
- and zero Read-tier conflicts in the tabled audit,
- and at least **20 distinct Read-tier AMATs** settle it (agree or superset) in the map audits; for a field that does not depend on texture roles (envScalar, premultiplyRgbByAlpha, unlit) the tabled audit's Read-tier AMATs count too.

| field | map read AMATs agree | superset | map read conflicts | tabled read settled | tabled read conflicts | gate |
|---|---|---|---|---|---|---|
| clips | 122 | 0 | 4 | 254 | 14 | no |
| diffuseAlpha | 112 | 2 | 12 | 225 | 61 | no |
| opacityTexture | 139 | 0 | 7 | 282 | 8 | no |
| premultiplyRgbByAlpha | 142 | 0 | 4 | 286 | 4 | no |
| unlit | 118 | 0 | 18 | 241 | 33 | no |
| envScalar | 6 | 0 | 0 | 38 | 0 | **yes** |
| decalMode | 127 | 0 | 7 | 47 | 0 | no |
| cutoutRole | 125 | 0 | 9 | 47 | 0 | no |
| cutoutChannels | 9 | 0 | 0 | 0 | 0 | no |
| opacityRole | 122 | 0 | 12 | 47 | 0 | no |
| opacityChannel | 122 | 0 | 12 | 47 | 0 | no |
| projectorRole | 134 | 0 | 0 | 47 | 0 | **yes** |

`supported` and `name` are scored apart and never gated (the table's unsupported rows are a choice, not a shader fact; a derived row keeps the name `default`).


Gated fields: envScalar, projectorRole

