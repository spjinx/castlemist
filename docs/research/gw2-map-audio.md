---
id: gw2-map-audio
type: research
title: "GW2 map audio, decals, interest points, areas and env spawns (WP13, 2026-11-19)"
topics:
  - terrain-world
  - audio
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation: []
samples: []
---

# GW2 map audio, decals, interest points, areas and env spawns (WP13, 2026-11-19)

What the world export reads from a map file for audio, decals and the interactables work, and what each
field is known to mean. Everything is read by template field name (dumps/packfile/gw2_packfile.json, the
11-10 patch's Gw2-64.exe); anything beyond the names is **UNPROVEN** unless a line here says how it was
checked.

## Chunks

| chunk | template root (latest) | read as | manifest |
|---|---|---|---|
| `audi` v8 | `MapAudio_48740` | `parseMapAudio` | `audio` |
| `dcal` v10 | `PackMapDecalsV10` | `parseMapDecals` | `decals`, `cells[].decals`, `Decal_*` nodes in the cell glb |
| `msn` v2 | `MapMission_4E7A0` | `parseMapMission` | `interestPoints` |
| `area` v4 | `PackMapAreasV4` | `parseMapAreas` | `areas` |
| `surf` v2 | `MapSurfaces_52220` | `parseMapSurfaces` (report-only) | `audio.surfaces` |
| `env` (spawns, audio) | `PackMapEnvData{Global,Local,Override}*` | `parseMapEnvSpawns` | `environment.spawns`, `audio.envTokens` |

All five chunks are in load_world's read set, so the manifest `chunks` block marks them `read` and the
"chunk ... not read" lines for them are gone. Still unread: trni, shex, octm, exp (no owner).

### audi (MapAudio_48740)

`filenameAmbient{Day,Night}{Surface,Underwater}` (four AMSP fileIds), `audioRegions[]`
(`regionType`, `overrideMode`, `filenameSourceDay/AmbientDay/SourceNight/AmbientNight/Interior`,
`exteriorVolume`, `priority`, `points[]` float3, `position`, `orientation`, `fadeBand`, `height`, `radius`,
`guid`, `flags`), `audioRegionTools[].annotation`, `audioDepArray[] {dependency, flags}`.

Measured: the chunk is present but **empty** (no ambient slot, no region, no dep) on Lowland Shore 3414888,
Janthir Syntri 3415804, the Labyrinth 2499169, the Mad realm maps 506592 / 506739, Hearth's Glow 3399578 and
Comosus Isle 3718508; 191000 has one dep. So the map ambience comes from elsewhere (below). Region semantics
(prism of points + height vs sphere of radius, overrideMode, priority blending) are UNPROVEN.

### Map content objects (cntc type 45) -- "MapDef"

The type-45 content objects whose file slots list the map file (`gw2dat_cli cgraph --files <map>`). Their
dataId is the GW2 API map id: checked against `/v2/maps` on 2026-11-19 for 866 (Mad King's Labyrinth),
1558 (Hearth's Glow) and the Janthir story instances below. One map file serves several API maps:

| map file | type-45 dataIds (API names) | strings | field 56 / 64 |
|---|---|---|---|
| 3414888 Lowland Shore | 1547, 1549, 1556, 1565, 1567 (Harvest Den, Haar Mire, Moon Camp, Battle's Eve, Balrior Peak instances) | WildDelta | 2666519 / 2666519 |
| 3415804 Janthir Syntri | 1541, 1545, 1552, 1555, 1568 (Landfall, Sanguine Crater, Sulfurous Springs, Festering Basin, Trial and Error instances) | WildIsland | 2666519 / 2666519 |
| 3399578 Hearth's Glow | 1542, 1544, 1546, 1557, 1558, 1559 | HomesteadBoreal | 2666519 / 2666519 on 1558 only |

The public open-world maps (Lowland Shore and Janthir Syntri themselves) do not list these files, so their
API ids are not derivable from the dat this way; `--api-map-id` adds ids by hand. The map file sits in field
104 (container `mapc`) on all of these. Fields 56 / 64 are AMSP fileIds; Ambience.cs found them as the
surface / underwater ambience for the Mad realm and homestead maps. 2666519 holds two underwater drones
(drnundwtrhi / lo). That the client plays field 56 by day and by night, and 64 below water, is UNPROVEN.

The CLI reads these once per export (`read_map_def`, about 30 s for every content pack through the index DB;
the content map fallback has no field offsets, so no 56 / 64).

### AMSP: musicCue, scriptRef, handlers, audio settings

ScriptFileDataV33 has `musicCue` (token64), `scriptRef[] {name, fileName}`, `handler[] {name, byteCode}` and
`audioSettings` (ptr). The global audio settings AMSP is 184774 since the 11-10 patch (14897 before); its
AudioSettingsDataV31 holds `distanceScale` and `musicPlaylist[] {name, category, primary/secondaryPlaylistId,
fileName[] {fileName, weight, volume}, fadeInTime, fadeOutTime, flags, initialSilence / intervalSilence /
maxPlayLength (RangeData: the first `min` is the float), volume (DynamicParam value), fileIterateMode}` and
`musicCondition[]` (names; bytecode not decoded). `--audio-settings` overrides the id; an AMSP whose
`audioSettings` is null is warned.

Music resolution (`resolve_map_music`), first rule that finds anything wins:
1. a map script's `musicCue` equal to a playlist name (`musicCue`, stored);
2. a playlist name found as a token in a map script's handler byteCode (`handlerToken`, the amsp-token match:
   the low 56 bits plus the low nibble of the eighth byte; UNPROVEN);
3. `<stem>day` / `<stem>ngt` playlists whose stem (5+ letters) starts one of the map content objects' strings
   (`namePair`, UNPROVEN; it reproduces Music.cs's Hearth's Glow `homesteadday` from "HomesteadBoreal");
4. else the warning `music: no playlist found`.

Measured (WP13 exports, settings AMSP 184774: 1819 playlists, distanceScale 39.37 -- inches per metre,
meaning UNPROVEN): Lowland Shore gets `wilddeltaday` (12 files) by namePair from "WildDelta" (no
`wilddeltangt` exists); Janthir Syntri ("WildIsland") finds nothing; Hearth's Glow gets `homesteadday` (the
same four files as Music.cs) and `homesteadngt`. No map script on these maps has a musicCue or a playlist token
in its handlers (2666519's handlers are drnundwtrhi / lo). The env blocks' two audio tokens on both Janthir
maps do not decode to letters (hashes, UNPROVEN).

The Labyrinth's hand tables (Ambience.cs 888745, Music.cs madkingmaze) were found by name searches over
every AMSP, not from map data: Ambience.cs itself says the Labyrinth's map object 866 names 499710. So the
plan's "data path reproduces 888745" cannot hold; the data path gives the content object's script.

### dcal (PackMapDecalV10)

`position`, `extents`, `rotation` (float3), `textureScale/OffsetUV0/1`, `gridSize`, `materialFilename`
(AMAT), `textureFilenames[]`, `flags`, `animTranslation / animScaleRangeX / Y / animScaleSpeed` (float2),
`animRotation`, `surfaceBias`, `constantTokens[]` + `constantValues[]` (float4), `vertices[]
{position, normal, tangent, bitangent}`, `indices[]` (word), `propIds[]` (qword: prp2 guids), `projection`
(byte), `surfaceId`, `id`.

Measured: no decal on the test maps stores vertices (Lowland Shore 5, Syntri 8, Labyrinth 4, Hearth's Glow 5,
Comosus 6, 191000 3), so every exported decal is the fallback box: +-extents placed by the prop transform
(client_world_matrix(position, rotation, 1)), UV0 = local x / y over the box times textureScaleUV0 plus
textureOffsetUV0. Extents as half sizes, the rotation rule, the UV rule, `projection` and the flag bits are
UNPROVEN. Every propId of the Syntri decals matches a prp2 guid (118 of 118 in the WP13 export), so the
propIds join to `cells[].instances[].guid`.

### msn, area, surf

- msn: `interestPoint[] {position, forward, description}`; 0 points on both Janthir maps (2 on 191000).
  Waypoints, vistas, hearts and hero points are not in the map file.
- area: `areas[] {token, type, floor, flags, polygon {points[], height}, volume {portals[] {position,
  extents, rotation}, position, extents, pointInterior, pointExterior}}`, `areaTools[] {annotation,
  renderOffset}`. Lowland Shore 37 areas, Syntri 0. Meaning UNPROVEN.
- surf: `attributeData[] {Id, Sound (token64), flags}`, `toolData[] {name, category, color}`,
  `terrainArray[] {chunkCoord, overrideArray[] {surfaceId, bitArray[]}}`, `propArray[] {propId,
  overrideArray[]}`. Exported report-only (attributes and override counts; the bit arrays are not decoded).

### env spawn lists and audio tokens

Every env block (dataGlobal, dataLocalArray[i], dataOverrideArray[i]) has `spawns` -> `spawnGroups[] {spawns[]
{spawnRange, lifeSpan, scaleRange, heightRange, rotX/Y/ZRange, probability, delay, flags, animSequence,
modelFile, maxConcurrent}}` + `targets[]`, and `audio[]` (ptr array) -> `token`. Both Janthir maps have no
spawn groups and two dataGlobal audio tokens; the Clock Tower 506739 and Comosus 3718508 have 3 spawn groups.
What the client spawns from them is UNPROVEN; the export is report-only.
