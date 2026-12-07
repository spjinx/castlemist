---
id: plan-wp07-results
type: plan
title: "WP07 results: exporter world data I (2026-11-19)"
topics:
  - binary-formats
status: active
---

# WP07 results: exporter world data I (2026-11-19)

Branch `exhaustive-import`. Re-exports (full world-export, `--texels-per-chunk 1024`, FBX on) in side folders
`E:/cm_stage/map_3414888_LowlandShore_wp07` and `E:/cm_stage/map_3415804_JanthirSyntri_wp07`, diffed against
`E:/cm_stage/map_3414888_LowlandShore` and `E:/cm_stage/map_3415804_JanthirSyntri` (left untouched).

## What changed, per scope item

1. **Terrain holes diagnostics** (rule unchanged, still UNPROVEN; no Ghidra pass in WP07).
   - `terrain.holes` {rule, ruleStatus "UNPROVEN", source, read, why, chunks [{chunk, tiles, chunkFlags,
     status "rule-derived-unconfirmed"}], holeChunks, holeTiles, chunkFlagsHistogram, tileCodes,
     tileCodesInFlaggedChunks, transferDefault "skip"}.
   - `unityTerrain.tiles[]` gain `paddingTiles` and `mapHoles` {png `terrain/<tile>_maphole.png` (map holes
     only, black, row 0 north), tiles, chunks, rule "UNPROVEN", status "rule-derived-unconfirmed"} or null.
     `holes` (padding + map holes) is unchanged (all `_holes.png` byte-identical to the baseline).
   - build_terrain warns "terrain: hole tiles not read (...)" when the tile/chunk flag arrays are present but do
     not fit the grid (silent before).
   - Syntri: chunkFlags 1 x597, 7 x2, 0 x1; hole chunks (4,14) 517 tiles and (3,17) 536 tiles = tiles `t4_12`
     and `t0_16`, 1053 in all (the plan's numbers). Lowland Shore: 600 chunks all flags 1, 0 holes.
   - Check: decoding `_maphole.png` and `_holes.png`, map holes = holes PNG minus padding on every tile (PASS
     on both maps).
   - Not done (plan step 3, outside this WP's brief): `terrain_is_hole`, legacy glb hole quads,
     `--scatter-skip-holes`, the Ghidra chunk-flag reader.
2. **`--scatter-water-test`** (world-export and `world`; default off; manifest `settings.scatterWaterTest`).
   Off keeps the old section order (zones, then water): every `foliage/*.bin`, `terrain/*.r16`,
   `_trees.bin` is byte-identical to the baseline. On (measured with `gw2dat_cli world`): instance counts do
   not change (Syntri 1 169 107, Lowland Shore 597 758 scatter); the water test moves the z of 11 439 of
   31 116 water-tested Syntri instances and 2 009 of 2 252 on Lowland Shore to the water height. A Syntri
   region export (chunks 0,12-7,19) with the flag: settings.scatterWaterTest true / UNPROVEN, the same
   168 709 foliage records, 2 of 22 `foliage/*.bin` differ from the flag-off export, schema valid. No MapShot
   was taken (no Unity in this WP); the user decision stays open.
3. **Water data** (`water.data`, all UNPROVEN in meaning, nothing built from it):
   - rivers [{guid, name, points, properties [{type, val, strVal}], reaches [[...]]}]: 7 per map.
   - volumes [{guid, name, flags, verticalRange, vertices}] (havk waterVolumes, now read): 16 per map.
   - shore (shor chains; neither map has a shor chunk), surfaceGuids (watr surfaces' guid), havkSurfaceZ.
   - Check: every watr surface centroid lies inside exactly one volume polygon and the surface z equals that
     volume's verticalRange[0] exactly (Lowland Shore 8/8, Syntri 2/2): strong evidence that a volume is the
     water body under a raised surface; what the client does with it stays UNPROVEN. 8 LS / 14 Syntri volumes
     have no watr surface.
4. **Light fields.** Per light: `group` (guid string), `groupIndex`; spots: `unityUp`, `texture`,
   `shadowTexture`, `lods` [2]. `mapLights.data`: groups (every curve), portals, volumes (image metadata only),
   maxBroadId, maxLightVsConstants. Documented in `docs/research/gw2-map-lighting.md`. LS 1048 lights / 524
   groups / 1 portal / 20 spots (18 textured); Syntri 326 / 163 / 0 / 240 spots (all textured, all with lods,
   unityUp all zero as stored). Colour order, flags, curve units, portal/volume meaning: UNPROVEN.
5. **Chunk coverage.** `lght`, `laye` (and the new `cube`) are in the read set; the false "chunk lght/laye
   not read" lines are gone. New manifest `chunks` [{fourcc, version, status read|counted|unread, owner}]:
   unread on both maps: trni, surf, area, msn, shex, octm, dcal, audi, exp (dcal/msn/area/audi/surf owner
   WP13, the rest null).
6. **prp2 flags / guid.** `cells[].instances[].flags` (when non-zero) and `.guid` (decimal string): every
   instance on both maps (LS 19 629, Syntri 17 242). Schema now also lists the existing `blit` and `color`.
7. **cube chunk.** Top-level `cubemaps` {version, samples [{map, unity, envId, day/night {default, script,
   defaultHiRes, scriptHiRes: {fileId, file, format} | null}}], params, status "UNPROVEN", note} plus the
   files as stored DDS cubemaps in `environment/cubemaps/cube_<fileId>.dds`. LS 31 samples / 62 files
   (7.8 MB), Syntri 43 samples / 86 files (11 MB); only day/night `default` slots are filled; params empty on
   both maps. `--homestead-only` layer exports clear the cubemaps (no cube files, no block). Placed top-level (not under `environment`, which is null on a map without env).
8. **shaderFacts out of materials.json.** Per-map content-addressed `shader_facts.json` (decision and format
   in `docs/research/gw2-shader-facts.md`); entries carry `shaderFactsRef`, materials.json `shaderFactsFile`.
   Single-model exports write `<name>_shaderfacts.json`. Sizes:

   | map | materials.json pre-WP04 | WP04 | WP07 | shader_facts.json |
   |---|---|---|---|---|
   | Lowland Shore | 16.2 MB | 87.7 MB | 16.7 MB | 4.82 MB (329 entries) |
   | Janthir Syntri | 5.3 MB | 24.8 MB | 5.4 MB | 2.18 MB (158 entries) |

   A Syntri region export's materials.json equal WP04's minus `shaderFacts` exactly, with every table entry
   equal to the WP04 inline object, and the same keys; `--materials-only` writes the same table and keys.

## Manifest diff (both maps)

Added only: `cells[].instances[].flags/guid`, `chunks`, `cubemaps`, `mapLights.data`, `mapLights.lights[]
.group/groupIndex` (+ spot `lods/shadowTexture/texture/unityUp`), `settings.scatterWaterTest`,
`shaderFactsTable`, `terrain.holes`, `unityTerrain.tiles[].mapHoles/paddingTiles`, `water.data`, and
`materialFacts` (WP04, the baseline predates it). Removed: none. Changed values: only the material keys of
AMAT 3374291 (prop-decal; LS 19 materials, Syntri 28) and the generatedMaps count/bytes they move: the
11-18 likeHoles fix already recorded in wp04-reexport-diff.md, not WP07. Warnings: the five stale lines
(chunk cube/laye/lght not read, havk waterVolumes not read, rive centrelines only) replaced by their read
counterparts plus "cubemaps: N of N cube files written".

## validate_manifest

The schema used to fail both baseline exports on `instances[].blit` / `.color` (thousands of lines) before
reaching the file checks. With the WP07 schema the new exports pass the schema; the remaining errors are
pre-existing and identical between old and new folders (diff of validator output: identical): Syntri 102 and
LS 343 `models[].lods.triangles: LOD0 != triangles`, LS 2 `textures/gen/..._x-projection/reflect.dds not
named by the SHA-1 of its bytes`.

## ctest

Baseline failures re-checked for a new reason: exportgltf `variants_validate` fails at
test_exportgltf_world.cpp:1469 (`water == {plane: false}`), which already failed before WP07 (the block
carried `surfaces`); dat `spirit_vale_foliage` fails on validate_manifest's pre-existing
`lods.triangles` errors (it used to stop at the schema's blit/color errors), no WP07 key is named.

No-dat run: 42/43 as the WP01 baseline (only exportgltf `variants_validate`). New tests: world
`chunk_coverage_marks_read_and_unread`, `world_chunks.*` (cube, rive bags, havk volumes, lght
groups/spots/portals/volumes, terrain hole stats), vrchat `wp07_shared_shader_facts_table`; updated
`water_*` (volumes read) and `wp04_shader_facts_stay_out_of_the_key` (sidecar). Dat run: the baseline's
dat (14) and exportgltf (1) failures unchanged; world_dat's `load_world_three_maps` failed on the new
"lights: " warning prefix, fixed in test_world_dat.cpp (prefix list and read-chunk list). Rerun after the
fix: world_dat 30 passed / 4 failed / 1 skipped, the baseline's four (collision_matches_reference,
props_match_reference, zon2_reads_three_maps, zones_phase1_acceptance); ripper 89/89 (it timed out once in
the parallel -j 4 run while the exports were running; passes alone).
