---
id: plan-wp13-results
type: plan
title: "WP13 results: exporter world data II (2026-11-19)"
topics:
  - binary-formats
status: active
---

# WP13 results: exporter world data II (2026-11-19)

Branch `exhaustive-import`. Full re-exports (world-export, `--texels-per-chunk 1024`, `--cmap
build/debug/bin/content_map.bin`, FBX on) into the side folders `E:/cm_stage/map_3414888_LowlandShore_wp13`
and `E:/cm_stage/map_3415804_JanthirSyntri_wp13`, diffed against the `_wp07` folders, which were left
untouched. Field meanings and measurements are in `docs/research/gw2-map-audio.md`.

## Where the plan and the code disagree

- **Decal materials.** Decals do not go through materials.json. That path is built per MODL model material,
  and a decal has no model. Each decal carries its raw AMAT id, textures and constants in
  `cells[].decals[].material`. The textures go into the shared pool (`textures/<fileId>.png`). Translating the
  AMAT is left to WP17.
- **Decal meshes.** No decal on either map stores vertices, so every decal is the fallback box. Its nodes are
  in the cell glb and FBX, as the plan asked.
- **msn.** v2 holds only `interestPoint[]`. Waypoints, vistas, hearts and hero points are not in the map file.
- **MapDef.** The cntc type-45 objects that list these map files are the Janthir story instances (API ids
  checked against `/v2/maps`), not the public open-world maps. `apiMapIds` is therefore non-empty, but it holds
  instance ids. `--api-map-id` adds ids by hand.
- **Labyrinth regression.** No type-45 object names map file 2499169, so the data path cannot reproduce
  Ambience.cs's 888745 or Music.cs's madkingmaze. Those were found by name searches; Ambience.cs itself says
  object 866 names 499710. Hearth's Glow 3399578 does reproduce: ambience 2666519 (fields 56 / 64 of object
  1558), and music `homesteadday` with the same four files as Music.cs (3384270, 3384274, 3384271, 3384272),
  plus `homesteadngt`.
- **Headers outside the owned list.** `include/castlemist/exportgltf/world_cell.h` gained an optional trailing
  `decals` argument on `write_cell_gltf` plus `build_decal_mesh` / `CellDecal`.
  `tools/world/castlemist-world.schema.json` gained the new blocks. `tests/test_world.cpp`,
  `tests/test_world_dat.cpp` and `tests/CMakeLists.txt` were updated. `content_map.{h,cpp}` was not changed:
  the CLI reads the content packs through the index DB instead.

## Counts per block

| block | Lowland Shore 3414888 | Janthir Syntri 3415804 |
|---|---|---|
| map.apiMapIds (type-45 dataIds, source contentPacks) | 1547, 1549, 1556, 1565, 1567 | 1541, 1545, 1552, 1555, 1568 |
| decals (count / written / stored meshes / boxes) | 5 / 5 / 0 / 5 | 8 / 8 / 0 / 8 |
| cells with decals | 5 | 5 |
| decal textures written | 1 of 1 | 9 of 9 |
| decal propIds matched to prp2 guids | 2 / 2 | 118 / 118 |
| interestPoints (msn v2) | 0 | 0 |
| areas (area v4) / tools | 37 / 0 | 0 / 0 |
| audio: audi v8 slots / regions / deps | 0 / 0 / 0 (empty chunk) | 0 / 0 / 0 (empty chunk) |
| audio.ambient (fallback: content object fields 56 / 64) | 2666519 x4 (object 1547) | 2666519 x4 (object 1541) |
| audio.scripts written (audio/<id>/) | 1 (2666519, 2 sound files) | 1 (2666519, 2 sound files) |
| audio.envTokens (dataGlobal) | 2 (undecodable names) | 2 (undecodable names) |
| audio.settings (184774) | present, 1819 playlists, distanceScale 39.37 | same |
| audio.music | `wilddeltaday` (day, namePair, 12 of 12 files) | none: "music: no playlist found" |
| audio.surfaces (surf v2, report-only) | 23 attributes, 82 terrain / 98 prop overrides | 17 attributes, 65 / 5 |
| environment.spawns blocks with spawn groups | 0 | 0 |
| chunks still unread | trni, shex, octm, exp | trni, shex, octm, exp |

Every `audio/<script>/*.json` listed exists, and its sound files have size above 0. The music files are in
`music/wilddeltaday/` (Lowland Shore).

## Manifest diff (both maps, `_wp07` -> `_wp13`)

- **Added:** `areas`, `audio`, `cells[].decals` (5 cells per map), `decals`, `environment.spawns`,
  `interestPoints`, `map.apiMapIds`, `map.apiMapIdsFromCli`, `map.contentObjects`,
  `map.contentObjectsNote`, `map.contentObjectsSource`.
- **Removed:** none.
- **Changed:**
  - `chunks[].status` and `owner` flip from unread / WP13 to read / load_world for area, audi, dcal, msn and
    surf (5 per map).
  - `textures.count` rises by the decal textures not already in the pool: Lowland Shore 4115 -> 4116,
    Syntri 1050 -> 1054.
  - Warnings: the five "chunk area/audi/dcal/msn/surf not read" lines are replaced by their read lines.
- **Model sound sidecars:** all 31 on Lowland Shore are byte-identical.

## validate_manifest

The output is identical between `_wp07` and `_wp13` on both maps, and contains only the existing errors:
- Syntri: 102 `lods.triangles` errors.
- Lowland Shore: 343 `lods.triangles` errors plus 2 `textures/gen` SHA-1 lines.

## ctest

- **No-dat run:** 42 of 43 pass, as in the WP01 baseline. The only failure is exportgltf `variants_validate`.
- **New tests:** exportgltf `[world_audio]` has 5 synthetic tests, all passing: audi, dcal plus the decal
  box and stored mesh, msn / area / surf, env spawns plus audio tokens, and AMSP settings / links plus music
  resolution.
- **Updated tests:**
  - world `unread_chunk_warnings_skip_consumed_and_dedupe` and `chunk_coverage_marks_read_and_unread`:
    dcal is now read.
  - world_dat `load_world_three_maps`: the WP13 warning prefixes, and the new chunks in the read list.
- **Dat run** (`GW2_TEST_DAT`, `-j 4`): the same failures as the baseline.
  - dat: 31 passed, 14 failed, 5 skipped.
  - world_dat: 30 passed, 4 failed, 1 skipped (collision_matches_reference, props_match_reference,
    zon2_reads_three_maps, zones_phase1_acceptance).
  - exportgltf: 1 failed (variants_validate).
  - All other binaries pass.

## Still UNPROVEN or unread

- **Decals:** the projection modes, the flag bits, extents read as half sizes, the rotation (prop rule) and
  the UV rule.
- **Audio regions:** what regionType, overrideMode and priority mean, and whether a region is a prism or a
  sphere. Neither map has a region.
- **Ambience fallback:** that the client plays fields 56 / 64 by day and by night.
- **Music:** the handlerToken and namePair rules; the MusicCondition bytecode is not decoded.
- **Other chunks:** the meaning of area and msn, and the surf bit arrays.
- **Env spawns and audio tokens:** what the client does with them. The audio tokens do not decode to names.
- **Units:** distanceScale's unit.
- **Unread chunks:** trni, shex, octm and exp (no owner).
