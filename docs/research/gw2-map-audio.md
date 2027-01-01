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
checked. Several points were settled on 2026-12-22 by counts over all 289 map files, all 1,560 map objects
and all 21,201 sound scripts; each has a dated line below, and [gw2-proofs.md](gw2-proofs.md) has the counts.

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
"chunk ... not read" lines for them are gone. trni is empty in all maps and exp is one yes/no number ([gw2-map-metadata.md](gw2-map-metadata.md)). octm hides what cannot be seen ([gw2-engine-map-parts.md](gw2-engine-map-parts.md) §7). shex is the map's
baked sun shadow; it is decoded in [gw2-map-shadows.md](gw2-map-shadows.md).

### audi (MapAudio_48740)

`filenameAmbient{Day,Night}{Surface,Underwater}` (four AMSP fileIds), `audioRegions[]`
(`regionType`, `overrideMode`, `filenameSourceDay/AmbientDay/SourceNight/AmbientNight/Interior`,
`exteriorVolume`, `priority`, `points[]` float3, `position`, `orientation`, `fadeBand`, `height`, `radius`,
`guid`, `flags`), `audioRegionTools[].annotation`, `audioDepArray[] {dependency, flags}`.

Measured: the chunk is present but **empty** (no ambient slot, no region, no dep) on Lowland Shore 3414888,
Janthir Syntri 3415804, the Labyrinth 2499169, the Mad realm maps 506592 / 506739, Hearth's Glow 3399578 and
Comosus Isle 3718508; 191000 has one dep. **All maps (2026-12-22, PROVEN): none of the 289 map files sets any
of the four ambient slots or has a region; the only audi data in the archive is 81 `audioDepArray` rows.**
So the map ambience comes from elsewhere (below). Region semantics
(prism of points + height vs sphere of radius, overrideMode, priority blending) do not matter then. The areas the
game does use are content type 106: [gw2-sound-areas.md](gw2-sound-areas.md).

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
(drnundwtrhi / lo). That the client plays field 56 by day and by night, and 64 below water, is not read in
the client, but the data says so on every map object (2026-12-22, LIKELY):

- The map object has **four** sound script slots, 56, 64, 72 and 80 (1,145 / 1,293 / 336 / 305 of the 1,560
  objects fill them), then textures and one `prlt` file. 305 objects are placeholders: every slot holds the
  same script 2585298, whose only sound is `stopall`.
- Slot 56, without the placeholders: 104 different scripts. 72 of them hold sounds with `day` in the name
  and sounds with `ngt` in the name, in the same script (522 of the 840 uses). So one script covers day and
  night; there is no separate night slot.
- Slot 64, without the placeholders: 988 uses of 12 scripts. 823 uses are one of three underwater drone
  scripts (729665, 2666519, 771358: `drnundwtrhi` / `lo`), 119 are a `loop` script (1007337 / 1007338) and
  41 a water loop (`drnwtrlpalla`).
- Slot 72 (31 uses of 5 scripts without the placeholders) holds more ambient beds (bees, birds, wind);
  slot 80 is never used except by the placeholder. What 72 is for stays OPEN.

The CLI reads these once per export (`read_map_def`, about 30 s for every content pack through the index DB;
the content map fallback has no field offsets, so no 56 / 64).

### AMSP: musicCue, scriptRef, handlers, audio settings

ScriptFileDataV33 has `musicCue` (token64), `scriptRef[] {name, fileName}`, `handler[] {name, byteCode}` and
`audioSettings` (ptr). The global audio settings AMSP is 184774 since the 11-10 patch (14897 before); its
AudioSettingsDataV31 holds `distanceScale` and `musicPlaylist[] {name, category, primary/secondaryPlaylistId,
fileName[] {fileName, weight, volume}, fadeInTime, fadeOutTime, flags, initialSilence / intervalSilence /
maxPlayLength (RangeData: the first `min` is the float), volume (DynamicParam value), fileIterateMode}` and
`musicCondition[]` (empty in the archive, and no list's file names a condition). `--audio-settings` overrides the id; an AMSP whose
`audioSettings` is null is warned.

Music resolution (`resolve_map_music`), first rule that finds anything wins:
1. a map script's `musicCue` equal to a playlist name (`musicCue`, stored);
2. a playlist name found as a token in a map script's handler byteCode (`handlerToken`, the amsp-token match:
   the low 56 bits plus the low nibble of the eighth byte; UNPROVEN);
3. `<stem>day` / `<stem>ngt` playlists whose stem (5+ letters) starts one of the map content objects' strings
   (`namePair`, UNPROVEN; it reproduces Music.cs's Hearth's Glow `homesteadday` from "HomesteadBoreal");
4. else the warning `music: no playlist found`.

Measured (WP13 exports, settings AMSP 184774: 1819 playlists, distanceScale 39.3701, inches
per metre): Lowland Shore gets `wilddeltaday` (12 files) by namePair from "WildDelta" (no
`wilddeltangt` exists); Janthir Syntri ("WildIsland") finds nothing; Hearth's Glow gets `homesteadday` (the
same four files as Music.cs) and `homesteadngt`. No map script on these maps has a musicCue or a playlist token
in its handlers (2666519's handlers are drnundwtrhi / lo). The env blocks' two audio tokens on both Janthir
maps do not decode to letters: they are zero (2026-12-22). **Over all maps the env audio tokens are weather
names, and each names a sound object (PROVEN):** the 289 maps hold 1,102 `audio[].token` values, 889 of them
0. The other 213 are ten words: `rainheavy` (75), `rainlight` (75), `raindrop` (17), `rainfire` (14),
`rnrklt` (10), `sandstormhv` (8), `snowheavy` (7), `dustlight` (4), `dustheavy` (2), `rnrkhd` (1). Content
type 266 has exactly 8 objects, in the folder `Gw2.Common.Audio`; each is 88 bytes with a sound script at
offset 40 and a token at offset 48, and the 8 tokens are 8 of those ten words, one each (rainheavy 42803,
rainlight 42799, raindrop 42815, rainfire 42814, sandstormhv 819343, snowheavy 710696, dustlight 710698,
dustheavy 710695). A random 64-bit token would match none. The scripts hold rain, wind, sand and snow
loops. `rnrklt` and `rnrkhd` (11 uses on 5 maps) have no object, and neither a
script nor the program names them: they play nothing (PROVEN 2026-12-29).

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
  Waypoints, vistas, hearts and hero points are not in the map file: see [gw2-map-markers.md](gw2-map-markers.md).
- area: `areas[] {token, type, floor, flags, polygon {points[], height}, volume {portals[] {position,
  extents, rotation}, position, extents, pointInterior, pointExterior}}`, `areaTools[] {annotation,
  renderOffset}`. Lowland Shore 37 areas, Syntri 0. Meaning proven 2026-12-30: they say which floor of the world map
  you are on and which building you are in, see [gw2-engine-world-map.md](gw2-engine-world-map.md), section 4.
- surf: `attributeData[] {Id, Sound (token64), flags}`, `toolData[] {name, category, color}`,
  `terrainArray[] {chunkCoord, overrideArray[] {surfaceId, bitArray[]}}`, `propArray[] {propId,
  overrideArray[]}`. Exported report-only (attributes and override counts; the bit arrays are not decoded).
  **`Sound` is a three-letter ground code (PROVEN 2026-12-29; `trn` names one per ground texture, [gw2-proofs-sound.md](gw2-proofs-sound.md) §4.3):** the 289 maps use 27 codes (`rck`, `stn`,
  `wds`, `drt`, `mts`, `wdh`, `mth`, `grs`, `clo`, `gla`, `snd`, `crm`, `mtg`, `lvs`, `wtr`, `wdt`, `brd`,
  `mud`, `wed`, `ice`, `snw`, `wad`, `lav`, `pud`, `con`, `jad`, `cla`). Footstep sounds are named
  `footsm<code>` and `footlg<code>`, and their handlers `runtoe<code>`, `walkheel<code>` and so on: 13 of
  the codes end the footstep sound names of about 210 scripts each. So the code picks the footstep sound.
  **It also picks what a wall swallows of the echo (2026-12-29, PROVEN):** the collision's `surfaces` numbers are
  rows of `attributeData`, and the audio settings have a material for 18 of the 27 codes. See
  [gw2-sound-echo.md](gw2-sound-echo.md).

### env spawn lists and audio tokens

Every env block (dataGlobal, dataLocalArray[i], dataOverrideArray[i]) has `spawns` -> `spawnGroups[] {spawns[]
{spawnRange, lifeSpan, scaleRange, heightRange, rotX/Y/ZRange, probability, delay, flags, animSequence,
modelFile, maxConcurrent}}` + `targets[]`, and `audio[]` (ptr array) -> `token`. Both Janthir maps have no
spawn groups and two dataGlobal audio tokens; the Clock Tower 506739 and Comosus 3718508 have 3 spawn groups.
What the client spawns from them is UNPROVEN; the export is report-only.

## Prop sounds and weather sounds in the export (2026-12-22)

Content type 108 (88 bytes) ties a placed prop to a sound script: script file at offset 40, the prop's prp2
guid at 48. Type 266 ties an env audio word to one the same way. `read_map_content` reads both,
`map_sound_export.cpp` writes `audio/map_sounds.json` and each sound file once under `audio/map_sounds/`.
`gw2dat_cli map-sounds` prints what a map has.

Counted over the 402 scripts that type 108 names (44,029 objects): 359 scripts have a loop (40,201 uses), 26
sounds have a repeat time and none of those loops, 26 scripts hold one-shots only (2,463 uses), 11 are empty.
87 scripts have a loop but neither a handler nor a trigger, so nothing in the script can start that loop later.

Which sounds keep playing is a **rule of ours (LIKELY, not read in the client)**: only loops and sounds with
a repeat time. With no trigger, all of them. With triggers, those cued by the trigger named after the prop's
clip, else `zeropose`, else `on` (a guess). One-shots are left out and named in the export log.

Trigger names carry a number in their top 4 bits, as clip names do (4 leads in, 8 loops). The rule compares them
without it: 1226352 has `on` 4 (`turnon`) and `on` 8 (`onloop`), 3378353 has two `on` keys. Cue and sound names
are compared exactly. Some cues name a handler. Its bytecode is `04 02 <token> 12 01 00 00 00` (play that sound),
often after `04 02 <token> 12 0d ... 0f 24 00` (skip it when it plays already: the 0x24 is the jump to the end).
Only these two shapes are followed (`hfire` in 1195463, `hloopa` in 1948096); `12 09` with one token and `12 08`
alone are in the handlers named *stop and stopall. The code itself is read since 2026-12-29
([gw2-sound-scripts.md](gw2-sound-scripts.md), "The byte code"): `12 01` plays a sound, `12 0d` asks if it plays,
`12 09` stops one and `12 08` all.

A prop can have two scripts with one file (flags: 978637 and 1820102 both loop 44077). The export keeps the first.
A model's own script can hold the same loop too (torch 72618: own 72615 and bound 3728929 both loop 72614); the
Unity importer then drops the model's own. Model 71947's own script 71946 has a `zeropose` key that only stops all
sounds, while the bound 1188117 loops another file (44313, own 70396): nothing doubles, both are kept.

A sound's range comes from its volume envelope over distance; a sound whose flags do not name its own takes its category's
(`propsmall`, `propmed`, `ambient`, ...) from the audio settings script.

Not known: where a local environment block's area lies (its weather sound starts switched off in Unity).

The Labyrinth's two scripts by content: 499710, which its map object names, holds wind loops, wolves, crows,
thunder and bats. 888745 holds a hollow wind loop and one-shots of the Mad King, ghosts and a waterphone behind
the handler `hmadkingmaze`; no map data names it. The importer takes 499710.

## Music: which files, and which map they are of (2026-12-29)

Read by `castlemist/extract/music.h` for Pictures and sound > Music player. Counted on the 2026-12 archive.

**What is music (PROVEN by the game's own mark).** Every sound has a category, and only the category `music`
is in the volume group `music`. It is on two kinds of things:

- the playlists of the global audio settings (file 184774): 1,819, each with a name of its own, 1,815 files;
- 143 sounds in 28 sound scripts, 225 files, 175 of them in no playlist.

That is 1,990 files. None has a title: no ID3 title, no Ogg `TITLE`. All that names them is the playlist.
The length is in the first bytes of the file (`ASND`: length minus offset).

**What a playlist is for.** Its primary category is a word: `ambient` 396, `battle` 356, `bossbattle` 179,
`jukebox` 460, `vista` 98, `sab` 47, `mainmenu` 11, `nighttime` 7, `victory` 5, `underwater` 2, `defeated` 1, some
cities, none 252. The player shows it as Kind.

**Which map plays it.** Three ties, the best one first. A map can have more than one.

| tie | how | playlists on maps | files |
|---|---|---|---|
| script | the map's object (type 45) names a sound script, and that script starts the playlist | 160 | 91 |
| place | a sound script of a content object (type 257 under 106) whose folder is the map's: `Gw2.World.<Tyria or Mists>.<region>.<zone>` | 83 | 131 |
| name | the playlist's name is short for the map's code name (`wilddeltaday01`, `WildDelta`) | 161 | 463 |

Together: 567 files on 136 of 288 map files, 1,423 on none.

- The first two are LIKELY: read from the data, not seen in the client. A script starts a playlist with
  `04 02 <list> 12 0e`, or sets the map's day or night music with `04 02 <list> 04 02 <daymusic or nightmusic> 12 06`.
  A list's name in any other place is not music: `underwater` is a state's name too. By this strict rule 434
  scripts start 343 playlists; 572 of the 1,145 map objects have such a script.
- The folder tie was checked by the props that lie in both the folder and the map: 38 maps agree, 3 do not,
  32 have no such prop. Eight maps have a folder with another name (`CanthaKaineng` is `Jade.City`); they are in a
  small table.
- The name tie is a **guess**. The app marks it with `~`. Only exploring, night and vista lists are matched, never
  battle or boss ones. When one word alone fits, the files must come from the same update as the map (ids less than
  130,000 apart).
- `musicScriptFileName` of the settings (105242) starts lists for every map, so it ties nothing.

**Day and night.** Shown when a script says so, or when a `...day` list has a `...night` list beside it.
Newer maps have a `...day1` list alone, and it has no mark. The game's day and night script (1007316) stops the music
when the map gives it no night list, so a quiet night is LIKELY there ([gw2-engine-sound.md](gw2-engine-sound.md) §8).

**Not known.** What starts most battle and boss lists: they are named by skills, events and creatures, not by maps.
