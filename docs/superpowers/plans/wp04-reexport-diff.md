---
id: plan-wp04-reexport-diff
type: plan
title: "WP04 re-export diff: materials only, Lowland Shore and Janthir Syntri (2026-11-19)"
topics:
  - binary-formats
status: active
---

# WP04 re-export diff: materials only, Lowland Shore and Janthir Syntri (2026-11-19)

The materials of both maps were re-exported with WP04's `world-export --materials-only` into side folders and
compared with the live stage exports (read only; nothing under `E:/cm_stage/map_*` was written except the
two `_wp04` folders).

```
gw2dat_cli world-export --dat "E:/Games/gw2/Guild Wars 2/Gw2.dat" --file-id 3414888 \
    --template dumps/packfile/gw2_packfile.json --cmap build/debug/bin/content_map.bin --texels-per-chunk 1024 \
    --materials-only --materials-target E:/cm_stage/map_3414888_LowlandShore \
    --out-dir E:/cm_stage/map_3414888_LowlandShore_wp04
gw2dat_cli world-export ... --file-id 3415804 --materials-only \
    --materials-target E:/cm_stage/map_3415804_JanthirSyntri --out-dir E:/cm_stage/map_3415804_JanthirSyntri_wp04
```

- Lowland Shore: 2555 models, 4834 materials, 310 s. Janthir Syntri: 864 models, 1355 materials, 99 s
  (the full export takes about 930 s for Syntri before Blender).
- Each side folder holds `models/<fileId>/materials.json` (plus the `<fileId>_particles.json` /
  `_fxstats.json` sidecars the model stage writes beside them), `textures/<fileId>.png`,
  `textures/gen/` and `materials_manifest.json` (format `castlemist-world-materials`). No glb, FBX, cells,
  terrain, foliage, sky, sounds, water or lights. The glb is built only to compute the material keys and is
  deleted again.
- The models are the target manifest's models[]; the texture cap is read from its settings
  (`maxTextureSize` 512 on both). Material count per model vs the target: **0 mismatches** on both maps.
- Every map file a materials.json entry names exists in the side folder (0 missing on both maps).

## (a) Material keys

| map | materials | key unchanged | key changed | of which caused by WP04 |
|---|---|---|---|---|
| Lowland Shore 3414888 | 4834 | 4815 | 19 | 0 |
| Janthir Syntri 3415804 | 1355 | 1327 | 28 | 0 |

Every key that changed belongs to AMAT **3374291** (the dead firs' branch cards: 19 slots on Lowland Shore,
28 on Syntri). The stage exports are from 2026-11-17; the 2026-11-18 table fix moved 3374291 to the
`likeHoles(19910)` row (clips = true), so these slots now export as Cutout (`preset`, `renderPreset`,
`mode` 0 -> 1, `alphaCutoffIsDefault` true -> false, and the BaseColor map, whose alpha is now kept). The
profile name stays `prop-decal`. This is the 11-18 fix reaching a re-export, not WP04 (inferred, not measured by a control run with a
pre-WP04 binary: 3374291 is the only likeHoles AMAT on either map, the counts equal the audit's 19 / 28
3374291 materials and the plan's "28 Syntri rows changed on 11-18", and the changed fields are exactly the
ones a clip flips): `shaderFacts` is
erased from `key_input` (with `route` and `drawnAs`), the default export path is unchanged, and the unit
test `wp04_shader_facts_stay_out_of_the_key` checks that a material's key is the same with and without
shaderFacts, for a tabled and a default material. **Every material whose output did not change keeps its
key byte for byte: 100%.** `sharedMaterials` differs only by those keys.

## (b) Default materials and their derived profiles

| map | default / defaultCutout materials | with shaderFacts.derivedProfile | whose derived profile differs from the profile used | not derivable |
|---|---|---|---|---|
| Lowland Shore | 519 (98 AMATs) | 517 | 318 (81 AMATs) | 2 (46230: psIndex -1) |
| Janthir Syntri | 132 (51 AMATs) | 130 | 117 (42 AMATs) | 2 |

All of them keep the profile name `default`. What the derived profiles would change (materials; the
AMAT list is cut at 12):

**Lowland Shore 3414888**

| field | used -> derived | gated | materials | AMATs |
|---|---|---|---|---|
| diffuseAlpha | Shine -> HolesAndShine | no | 156 | 17485, 44605, 44627, 49609, 54038, 54122, 57644, 57782, 57858, 57859, 69633, 70982 ... |
| diffuseAlpha | Shine -> Opacity | no | 48 | 43744, 43955, 45720, 48318, 51322, 51323, 52696, 191522, 225208, 569376, 575910, 698549 ... |
| unlit | false -> true | no | 47 | 27302, 43145, 43744, 44558, 45720, 47938, 52696, 58687, 71203, 73122, 225208, 234662 ... |
| decalMode | None -> DecalOverDiffuse | no | 41 | 24474, 54038, 74113, 2593758, 3398800 |
| clips | true -> false | no | 39 | 43744, 43955, 45720, 51323, 52696, 191522, 225208, 698549, 1955465, 2039027, 2332596, 3005983 |
| diffuseAlpha | Shine -> Intensity | no | 35 | 27302, 46939, 53784, 58687, 71203, 72966, 73122, 79057, 88004, 234662, 560789, 1029867 ... |
| premultiplyRgbByAlpha | false -> true | no | 35 | 27302, 46939, 53784, 58687, 71203, 72966, 73122, 79057, 88004, 234662, 560789, 1029867 ... |
| cutoutRole | "" -> mask | no | 34 | 43744, 51322, 54122, 500479, 959792 |
| opacityChannel | None -> R | no | 30 | 43744, 54122, 73122, 225208, 569376, 729391, 2039027, 2272277 |
| opacityTexture | -1 -> 2 | no | 26 | 54122, 500479, 575910, 1676989, 1691905, 2141172 |
| opacityRole | "" -> normal | no | 20 | 54122 |
| diffuseAlpha | Shine -> Unused | no | 18 | 43145, 44558, 50536, 188708, 2600237 |
| opacityChannel | None -> A | no | 12 | 51322, 643096, 740416 |
| decalMode | None -> DiffuseOverDecal | no | 12 | 18023, 106586, 519245 |
| diffuseAlpha | Shine -> Glow | no | 10 | 24474, 25627, 44200, 47938, 60762 |
| opacityRole | "" -> mask | no | 9 | 43744, 729391, 740416, 2272277, 2332596 |
| cutoutRole | "" -> tex | no | 8 | 643096 |
| opacityRole | "" -> tex | no | 8 | 643096 |
| diffuseAlpha | Shine -> OpacityAndGlow | no | 5 | 543153, 1676989 |
| opacityRole | "" -> ramp | no | 4 | 73122, 225208, 569376, 2039027 |
| opacityRole | "" -> diffuseb | no | 3 | 51322 |
| envScalar | false -> true | **yes** | 3 | 3124730, 3132741 |
| cutoutRole | "" -> dither | no | 2 | 3255206 |
| opacityChannel | None -> G | no | 2 | 2332596 |
| cutoutRole | "" -> ramp | no | 1 | 2141172 |
| cutoutRole | "" -> mod | no | 1 | 57858 |

**Janthir Syntri 3415804**

| field | used -> derived | gated | materials | AMATs |
|---|---|---|---|---|
| unlit | false -> true | no | 42 | 24297, 27302, 43744, 45569, 47938, 54360, 58687, 72531, 72806, 560789, 643096, 849209 ... |
| diffuseAlpha | Shine -> HolesAndShine | no | 33 | 16128, 44605, 44627, 49609, 54122, 57644, 57782, 72532, 78017, 512053, 865627 |
| clips | true -> false | no | 22 | 24297, 43744, 43955, 849209, 959376, 1762755, 1998428, 2292521, 2490927 |
| diffuseAlpha | Shine -> Opacity | no | 21 | 24297, 43744, 43955, 48318, 72531, 2141172, 2490927, 2600136 |
| diffuseAlpha | Shine -> Intensity | no | 20 | 27302, 45569, 46939, 54360, 58687, 72806, 72966, 79057, 88004, 560789, 1711832, 2599380 |
| premultiplyRgbByAlpha | false -> true | no | 20 | 27302, 45569, 46939, 54360, 58687, 72806, 72966, 79057, 88004, 560789, 1711832, 2599380 |
| decalMode | None -> DecalOverDiffuse | no | 11 | 3398800 |
| decalMode | None -> DiffuseOverDecal | no | 9 | 106586, 519245 |
| diffuseAlpha | Shine -> Unused | no | 8 | 959376, 2600237 |
| diffuseAlpha | Shine -> OpacityAndGlow | no | 7 | 849209, 1762755, 1998428, 2292521 |
| opacityChannel | None -> A | no | 7 | 72531, 643096 |
| opacityChannel | None -> R | no | 6 | 43744, 54122, 959376 |
| cutoutRole | "" -> tex | no | 6 | 643096 |
| opacityRole | "" -> tex | no | 6 | 643096 |
| opacityTexture | -1 -> 2 | no | 5 | 54122, 2141172 |
| opacityRole | "" -> mask | no | 5 | 43744, 959376 |
| cutoutRole | "" -> ramp | no | 4 | 2141172 |
| cutoutRole | "" -> mask | no | 4 | 43744, 54122 |
| diffuseAlpha | Shine -> Glow | no | 2 | 47938 |
| opacityRole | "" -> normal | no | 1 | 54122 |
| opacityRole | "" -> ramp | no | 1 | 72531 |


Only **envScalar** and **projectorRole** pass the audit gate (wp04-audit.md). In the default export nothing
is applied: the derived rows are recorded in `shaderFacts.derivedProfile` only. With `--derived-profiles`
the gated fields apply; see "Opt-in run" below.

## (c) Non-default output changes

None from WP04. The only entries whose output (anything but `shaderFacts`) changed are the 3374291 slots
above (19 + 28), all from the 2026-11-18 table fix. No materials.json top-level field changed (castlemist
version, model, poiyomi, animations, particles).

## Opt-in run (`--derived-profiles`)

The same Lowland Shore materials-only export with `--derived-profiles` (into a scratch folder, since
deleted) against the default side folder: **3 of 4834 keys change**, exactly the 3 materials the audit
predicted, and only their `reflectionTint`:

| model | material | AMAT | reflectionTint default -> derived |
|---|---|---|---|
| 3133033 | Mat_3132741 (2 slots) | 3132741 | [0.5, 5.5e-43, 2.8e-45] -> [0.5, 0.5, 0.5] |
| 3413774 | Mat_3124730 | 3124730 | [0.5, 0.498, 0.498] -> [0.5, 0.5, 0.5] |

3132741's envcr.yz hold denormal garbage that the shader never reads; today's "(x, 0, 0) is a scalar" test
misses it (not exactly 0), so it exports as a red tint. The derived envScalar (its PS reads envcr.x only)
fixes it. No projector layer is derived on either map, so projectorRole changes nothing here. Nothing else
changes; Syntri was not re-run with the switch (its only envScalar-true default AMAT, 3576632, is one of the
three ids vrchat_maps already hardcodes, so it cannot change).

## Size

materials.json grows with shaderFacts: Syntri 5.3 MB -> 24.8 MB over 864 files, Lowland Shore 16.2 MB ->
87.7 MB over 2555 files (indented JSON; the samplers, uniforms and emission expressions dominate).
