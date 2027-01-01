---
id: gw2-proofs
type: research
title: "What the UNPROVEN marks became (2026-12-22)"
topics:
  - terrain-world
  - audio
  - materials-shaders
  - archive-structures
confidence: medium
validation: partially-validated
provenance:
  - Retail Gw2.dat of 2026-12-22 (cmrev1:823656:1129292:38e3a3ad...), every map file (289), every sound script (21,201), every material file (2,865), all 32 content packs (990,226 objects)
  - Static reading of the game program, build of 2026-12-17 (never run, never changed)
implementation:
  - tests/test_extract_material_view.cpp
samples:
  - fileId:84846
  - fileId:184774
  - fileId:3414888
---

# What the UNPROVEN marks became (2026-12-22)

For maps this goes on in [gw2-proofs-maps.md](gw2-proofs-maps.md), which settles most of what this note leaves open there.

The research notes mark what they could not prove with the word UNPROVEN. This note takes
those marks one by one and says what the evidence of today allows.

Each line has a verdict:

- **PROVEN**: read in the program, or a count over the whole archive that chance cannot give. A
  count proves the link between the values, not what the client does with them.
- **LIKELY**: the counts point one way, but the program was not read, or the sample is small.
- **OPEN**: not settled. The line says why and what would settle it.

Every count is over the whole archive unless the line says otherwise. "Chance" is how often a
random pairing would fit as well.

## Summary

| Topic | Verdict | Evidence in one line |
|---|---|---|
| The four mount render states | PROVEN | bgfx blend words; 9 words in 76,216 effects, all valid |
| Mount dye row order | PROVEN | a test within 1/255, and three render modes agree |
| Object code names | PROVEN (was solved) | see [gw2-content-objects.md](gw2-content-objects.md) |
| 1 map unit = 1 inch | PROVEN | ArenaNet's model viewer prints 115.25 m as 4537.54 game units; the audio engine's factor 1/39.37, settings `distanceScale` 39.3701 |
| Env audio tokens | PROVEN | 8 of 10 words are the 8 objects of content type 266 |
| Map audio chunk `audi` | PROVEN empty | 0 ambient slots, 0 regions on 289 maps |
| Map object slots 56 / 64 | PROVEN (2026-12-29) | ambience above and under water; the reader was read ([gw2-proofs-sound.md](gw2-proofs-sound.md) §3.1) |
| Surface `Sound` codes | PROVEN (2026-12-29) | the ground under a step; the footstep script swaps the codes with no sound of their own ([gw2-proofs-sound.md](gw2-proofs-sound.md) §4.3, §6) |
| Sound script bound to a prop (by id) | PROVEN | 39,678 of 44,029 type-108 objects hold a map prop's id |
| Gadget or spawn of a prop | OPEN | no other client object holds a prop id |
| Light and water preset pairing | LIKELY | same slot number; doubled slots line up 2.5 to 4 times as often |
| Env light colour byte order | PROVEN | read in the program before; day warm 74%, night blue 79% |
| Map light (`lght`) colour byte order | LIKELY | 82% of lights on torches are red-first, 57% elsewhere |
| Zone layer `type` | PROVEN | 3 = single plants, 2 = ground cover with a normal map, 1 = without ([gw2-proofs-maps.md](gw2-proofs-maps.md) §5) |
| One `flags` bit that marks trees | PROVEN absent | no bit separates the 24,427 tree records |
| Sound `loopMode` | PROVEN (1 = loop) | 97% of sounds named "loop" store 1; base rate 23% |
| Ground texture repeat | PROVEN | read in the program: `tiling[1]` repeats per chunk |
| `tiling` bytes | PROVEN | one per UV set; set 0 is not tiled |
| `uvData` | PROVEN (where it goes) | copied whole into the chunk's material record |
| `midFade` / `farFade` | PROVEN (where it goes) | the shader value `trnfade` |
| hi-res / lo-res material, `swapDistance` | PROVEN | hi-res near the camera; `swapDistance` has no part in it ([gw2-proofs-maps.md](gw2-proofs-maps.md) §2) |

## 1. Stale labels

### 1.1 Render states: PROVEN

`103161856`, `1099550576640`, `1099617947648` and `69476352` are bgfx state words. The client
ORs the material's word into the draw state as stored
([gw2-amat-draw-state.md](gw2-amat-draw-state.md), "Draw state"). The blend is bits 12..27,
four bits each (source colour, destination colour, source alpha, destination alpha); the alpha
reference value is bits 40..47.

| Word | Blend | Alpha ref | Effects | Files |
|---|---|---|---:|---:|
| 0 | none | 0 | 50,524 | 2,865 |
| 1099617947648 (0x10006565000) | SrcAlpha / InvSrcAlpha | 1 | 13,116 | 2,114 |
| 103161856 (0x6262000) | One / InvSrcAlpha | 0 | 4,840 | 304 |
| 69476352 (0x4242000) | One / InvSrcColor | 0 | 4,104 | 315 |
| 1099550576640 (0x10002525000) | SrcAlpha / One | 1 | 2,096 | 166 |
| 4867629056 (0x122222000) | One / One, reverse subtract | 0 | 632 | 55 |
| 35790848 (0x2222000) | One / One | 0 | 440 | 40 |
| 60002304 (0x3939000) | DstColor / SrcColor | 0 | 416 | 40 |
| 26316800 (0x1919000) | DstColor / Zero | 0 | 48 | 6 |

How it was checked: every `renderState` of every material file (2,865 files, 76,216 effects).
Nine words in all, each with valid factor codes and the same factors for colour and alpha. The
viewer's decoder and the export's decoder give the same reading; the test
`material_view.mount_render_states` pins the four words.

Two corrections to older text: the "AlphaRef bit" is the value 1, not a flag; and 103161856 is
premultiplied (One / InvSrcAlpha), not SrcAlpha / InvSrcAlpha.

### 1.2 Dye rows: PROVEN

`shader_dye.rows_reproduce_apply_dye` runs the shader's formula on the rows and gets
`apply_dye()`'s colour to within 1/255 (three colours, three channels). `apply_dye()` is
checked against the API's swatches. The Springer with the dye Sky is the same blue in all three
render modes ([gw2-shader-dyes.md](gw2-shader-dyes.md)). A reversed order would swap red and
blue.

### 1.3 Units: PROVEN, 1 unit = 1 inch

- ArenaNet's own model viewer, in a published picture, prints "115.25 meters (4537.54 game
  units)": 39.371 units to the metre. An inch is 39.370.

- The audio engine turns vectors it is given into metres with the factor `0.025400052`, what `1.0f / 39.37f` gives. One
  getter reads the word; its ten callers are all in the engine's two audio source files. One
  caller, read in full, multiplies a four-float vector by it and stores it in an emitter.
- The global audio settings file (184774) stores `distanceScale` = 39.3701.
- The audio library the program links takes distances in metres by default.

- The MumbleLink writer divides the character's place by 39.37 to give metres, and 282 places recorded that way
  lie on the vistas of the files ([gw2-live-position.md](gw2-live-position.md)).

The picture settles it. Where the audio engine's vectors come from was not traced. Details and addresses:
[gw2-world-frame.md](gw2-world-frame.md) §1.3.

### 1.4 Terrain holes and the map shadow

Both are settled in their own notes: [gw2-terrain-to-unity.md](gw2-terrain-to-unity.md) §1.6 and
[gw2-map-shadows.md](gw2-map-shadows.md). The one other place that still called `shex` unread, in
[gw2-map-audio.md](gw2-map-audio.md), is fixed here.

## 2. Tests over the whole archive

### 2.1 Env audio tokens name weather sounds: PROVEN

Every env block of every map has an `audio[]` list of tokens. 289 maps hold 1,102 tokens; 889
are 0. The other 213 are ten words:

| Token | Uses | Maps | Object (type 266) | Sound script |
|---|---:|---:|---|---|
| `rainheavy` | 75 | 33 | uid 8 | 42803 |
| `rainlight` | 75 | 29 | uid 5 | 42799 |
| `raindrop` | 17 | 7 | uid 1 | 42815 |
| `rainfire` | 14 | 12 | uid 3 | 42814 |
| `rnrklt` | 10 | 4 | none | none |
| `sandstormhv` | 8 | 3 | uid 6 | 819343 |
| `snowheavy` | 7 | 4 | uid 4 | 710696 |
| `dustlight` | 4 | 3 | uid 7 | 710698 |
| `dustheavy` | 2 | 2 | uid 2 | 710695 |
| `rnrkhd` | 1 | 1 | none | none |

Content type 266 has exactly 8 objects, all in the folder `Gw2.Common.Audio`. Each is 88 bytes:
a sound script at offset 40, a token at offset 48. The 8 tokens are 8 of the ten words, one
object each. Each token occurs once in all 32 content packs. Chance: a random 64-bit token
matches none. The scripts hold rain, wind, sand and snow loops (category `ambient`).

No sound script and no content object holds `rnrklt` or `rnrkhd`. The program does not name them
either, so they play nothing: PROVEN (2026-12-29, [gw2-proofs-sound.md](gw2-proofs-sound.md) §3.4).

### 2.2 The `audi` chunk is empty: PROVEN

All 289 maps have the chunk. None sets any of the four ambient slots, none has a region. The
only data is 81 `audioDepArray` rows.

### 2.3 Map object slots 56 and 64: PROVEN; 72 and 80: OPEN

All 1,560 map objects (content type 45). File slots: 56, 64, 72, 80 hold sound scripts (1,145 /
1,293 / 336 / 305 objects); 88, 96 and 120 hold textures and a `prlt` file; 104 is the map file
on all 1,560. 305 objects are placeholders with the script 2585298 (`stopall`) in every slot.

| Slot | Uses without placeholders | Scripts | What the scripts hold |
|---|---:|---:|---|
| 56 | 840 | 104 | 72 scripts (522 uses) have `day` sounds and `ngt` sounds in one script; 3 underwater scripts (190 uses) |
| 64 | 988 | 12 | 3 underwater drone scripts: 823 uses; `loop`: 119; water loop: 41 |
| 72 | 31 | 5 | more ambient beds (bees, birds, wind) |
| 80 | 0 | 0 | only the placeholder |

So 56 is the surface ambience for day and night together, and 64 the underwater ambience. It
is PROVEN since 2026-12-29: the client's reader hands the one to its player above water and the
other to its player under water ([gw2-proofs-sound.md](gw2-proofs-sound.md) §3.1). Slot 72 is OPEN.

### 2.4 Surface `Sound` codes: PROVEN

`surf.attributeData[].Sound`: 4,627 attributes on 289 maps, 27 codes of three letters (`rck`,
`stn`, `wds`, `drt`, `grs`, `snw`, `wtr` and 20 more). 13 of them end the names of footstep
sounds (`footsm<code>`, `footlg<code>`) in about 210 sound scripts each, and of the handlers
`runtoe<code>`, `walkheel<code>`. The other 14 codes end no footstep name: the footstep script
swaps them for one that has a sound ([gw2-proofs-sound.md](gw2-proofs-sound.md) §6). No content type holds the codes in one field.

### 2.5 Which sound script is bound to which prop: PROVEN

Content type 108 has 44,029 objects of 88 bytes: a sound script at offset 40 (all 44,029) and a
64-bit number at offset 48. For 39,678 of them that number is the `guid` of a prop placed in
one of the 289 maps (10,698 different props on 206 maps). Chance: 1,033,678 prop ids among
2^64 numbers gives 0 expected matches. No other content type and no other offset holds a prop
id (searched at every 4-byte step of all 32 packs).

- 392 scripts are bound this way. 32,531 of the 39,678 bindings go to the model that the
  script is bound to most often.
- The recovered names fit: all 32 objects named `Campfire NN` with a prop of known path sit on
  a campfire model.
- The 4,351 objects without a match are OPEN: they may name props of maps that are not in the
  archive, or be unused.
- The client loads these scripts with the map (2026-12-29, 11b3110).

Examples: script 74620 (`fire`) on 2,539 wall torches; 2602521 (`bulb`, `flicker`) on 2,172
city lanterns; 3441644 (`water`, `splashm`) on 960 ripple effects.

### 2.6 Gadgets and spawns: PROVEN, not in the client's data

Only type 108 holds prop ids. Three types hold models that are also placed as props, in one
field each: type 199 (offset 120, 832 models), type 30 (offset 64, 489) and type 27 (offset
264, 438). That ties a model to an object, not a placement to an object. Which placed prop is
which gadget is not in the client's data. The program shows why: the server sends the number of the
prop when a gadget uses one (`0x141129fc0`, [gw2-engine-gadgets.md](gw2-engine-gadgets.md) §2).
A list for one map would need a capture of the server's messages.

### 2.7 Light and water presets pair by slot: LIKELY

5,443 env blocks. `lighting` has 3 presets or none (4,046 / 1,397). `water` has 3 or none
(2,266 / 3,124), with 53 exceptions of 1 or 2. `haze` has 0 to 3.

2,037 blocks have three of each. If a block stores the same light preset in two slots, does it
store the same water preset in the same two slots?

| Slots | Lights equal: water equal too | Lights differ: water equal |
|---|---|---|
| 0 and 1 | 230 of 455 (51%) | 452 of 1,582 (29%) |
| 1 and 2 | 25 of 199 (13%) | 60 of 1,838 (3%) |

Haze follows the lights more strongly (slots 0 and 1: 81% against 13%). So the lists share
their slot numbers. Brightness gives no signal (a darker light preset has a darker water colour
in 45% to 58% of pairs, chance 50%), which is why this stays LIKELY.

### 2.8 Light colour byte order

**Env lights: PROVEN.** The program's import was read before
([gw2-sky.md](gw2-sky.md) A.3): red is byte 2. The archive agrees: the strongest light of
`lighting[0]` has byte 2 above byte 0 on 208 of 282 maps (warm, 74%); that of `lighting[1]` has
byte 0 above byte 2 on 227 of 286 (blue, 79%). Filter: the map's global env block only; per
preset the one light with the highest intensity (the first one on a tie); maps without that
preset or a light in it, and maps where the two bytes are equal, are left out.

**Map lights (`lght`): LIKELY, the same order.** 217,386 point lights. Taking lights with a
positive intensity and a clear colour: of the 2,550 that sit within 60 units of a torch,
campfire, brazier or candle prop (215 maps), 2,080 (82%) have byte 2 above byte 0. Of the
92,435 lights more than 600 units from any such prop, 57% do. Fire light is red.

### 2.9 Zone layer `type`: PROVEN since

Read in the program on 2026-12-29: [gw2-proofs-maps.md](gw2-proofs-maps.md) §5. The counts below came first.

12,628 layers on 289 maps use 1,995 different models. Only 157 of them have an archive path
(paths exist only for models with a collision file).

| Path | Models | Type 3 only | Type 1 or 2 only | Mixed |
|---|---:|---:|---:|---:|
| `Prop\Tree` | 37 | 37 | 0 | 0 |
| `Prop\Plant` | 47 | 35 | 3 | 9 |
| `Prop\Rock` | 11 | 9 | 1 | 1 |
| `Groundcover` | 11 | 0 | 9 | 2 |

Of all 1,995 models 57% are in type 3 only. 37 of 37 by chance: under 1 in a million. So type
3 is trees, plants and rocks; types 1 and 2 are ground cover. What separates 1 from 2 is the normal map.

### 2.10 No prop `flags` bit marks trees alone: PROVEN

1,344,453 prop records (2,431,027 placements with their extra transforms) on 289 maps; 24,427
records are `Prop\Tree` models. No bit is set on trees and
clear elsewhere. The nearest are bit 30 (93% of trees, 77% of all) and bit 14 (44%, 25%). Bits
0 and 5 always come together and never on a model that has an archive path. Whether a bit means
foliage or wind: none does, read in the program since ([gw2-proofs-maps.md](gw2-proofs-maps.md) §3).

### 2.11 Sound `loopMode`: PROVEN that 1 is the loop

133,494 sounds in 21,201 scripts: 102,185 store 0 and 31,309 store 1. All 100 sounds with a
`loopCount` above 1 store 1.

| Sounds | Store 1 |
|---|---|
| name contains `loop` | 3,197 of 3,299 (97%) |
| name contains `lp` | 10,610 of 11,559 (92%) |
| name contains `hit` | 69 of 3,444 (2%) |
| name contains `death` | 20 of 2,876 (1%) |
| name contains `attack` | 2 of 1,498 (0.1%) |
| has a repeat time | 24 of 3,852 (0.6%) |
| all sounds | 23% |

Sounds with `loopMode` 1 also have a fade in (96% against 21%), a start offset above half a
second (88% against 4%) and one file (86% against 16%).

**"sails" (script 84846).** It stores 0 and a repeat time of 5 to 12 seconds. Repeating sounds
almost never loop (24 of 3,852). Its stored fields are those of "fabric" except the name, the
files, the fade in, the low pass value, the pitch and volume ranges and one flag bit (bit 8,
which goes with the low pass value). So the shipped "sails" reads as a repeating sound, not a
loop: PROVEN since 2026-12-29, the program does not loop a 0 ([gw2-proofs-sound.md](gw2-proofs-sound.md)). One
published picture of ArenaNet's audio tool shows "Looping" for this sound; it may show an older
version.

Clip names and poses do not come into it: these are sounds, not animation clips.

## 3. Read in the program

Build of 2026-12-17. Addresses are for that build. The code was read as text; nothing was run.

### 3.1 How often the ground textures repeat: PROVEN

The terrain material pack is loaded in `TrnMaterialMgr.cpp` (`0x140c87104`: a loop over records
of 119 bytes, the size of `PackMapTerrrainChunkMaterial`). For each chunk record it:

1. stores the three `tiling` bytes in the chunk's material by index (`0x140cbdb10`). The
   index is checked with the text `uvSet < MAP_TRN_UV_SETS`: **the three bytes are one per UV
   set**, not one per texture and not one per material;
2. copies `uvData`, when present, into the same object (`0x140cbdb70`): translation, the two
   scale ranges, the scale speed and the rotation;
3. builds three materials from the record: `hiResMaterial`, `loResMaterial`, `faderMaterial`
   (`0x140cbd940`).

The tiling is read back in three places. Two make the chunk's UVs (`TrnUpdateGeo.cpp`
`0x140cd2ff0`, and the Windows version near `0x140cc0a50`). The third (`0x140cc04ed`) hands
`tiling[1] / N` to another geometry function (`0x140d84d00`), which was not read. With `N` the
number of cells along a chunk side and `(xi, yi)` a vertex's cell position (0 to `N`), the two
that make the UVs do this:

```
UV set 0 (the blend page):
    scale  = 0.9921875 * 0.25 / N
    u = xi * scale + 1/1024 + (chunkX & 3) * 0.25      (v the same with yi, chunkY)
UV sets 1 and 2 (the ground textures), t = tiling[set]:
    scale  = t / N
    u = xi * scale - t / 2                             (v the same with yi)
```

A table in the program says which sets are tiled: (0, 1, 1). So:

- **A ground texture repeats `tiling[1]` times across one chunk**, and textures on the third
  UV set repeat `tiling[2]` times. The pattern is centred on the chunk.
- `tiling[0]` is stored but never used. That is why it is 0 on some maps and 8 on others with
  no visible rule.
- The blend page: each chunk takes one cell of a 4 x 4 grid of its page, drawn in by 1/1024
  on the low side and scaled by 127/128. That is the inset another viewer guessed.
- `TerrainMaterial::uvScale = 0` in the file is right: the file has no such number. The repeat
  is `tiling[1]`.
- The number of UV sets comes from the material's `fvf`: 0, 2 or 3 (any other count fails a
  check).

What the files store (all 289 maps, 89,906 chunk materials, 2026-12-22):

| `tiling[1]` | Chunks | Maps |
|---|---|---|
| 8 | 87,476 | 289 |
| 1 | 1,647 | 30 |
| 4 | 310 | 41 |
| 2 | 272 | 48 |
| 0 | 201 | 1 |

- So a fixed 8 is right for 97.3% of chunks and wrong for 2,430 chunks on 66 maps.
- `tiling[1]` and `tiling[2]` differ on 800 chunks. Which texture layer sits on which UV set
  was not read; that is in the material and its shader.
- `tiling[0]` is 8 on 57,536 chunks and 0 on 32,370. The program never uses it.
- hi-res and lo-res `fvf` are the same on all but 2 chunks. hi-res and lo-res are the same
  material file on 12,189 chunks. No chunk has a fader material file.

Not read: the sign of v against the map's y, and what `N` is in numbers (the count of cells is
taken from the terrain object).

### 3.2 `midFade` and `farFade`: PROVEN where they go

The same loader copies both pairs (four floats) into the manager and sets them as the shader
value named `trnfade`. What the shader does with it was not read. In the data both pairs are
zero on 152 of the 289 maps and -100 on 11; on the rest the bytes are not sensible floats
(numbers like 3.5e13), so they look like left-over bytes there.

### 3.3 hi-res and lo-res material, `swapDistance`: PROVEN since

The pick was found on 2026-12-29: [gw2-proofs-maps.md](gw2-proofs-maps.md) §2. What was known before:

Found: the chunk material keeps three materials (lo-res at +0, hi-res at +8, fader at +0x10 of
the object). Not found: the code that picks one for a draw. The reader of
`trn.swapDistance` is known ([gw2-sky.md](gw2-sky.md) §7.1): the terrain client keeps it as a
whole number of chunks, `max(3, round(value / 3072))`, and the sky takes its size from it. Not
found: a use that switches the material. The chunk LOD file (`TrnChunkLod.cpp`, `0x140c8b600` to `0x140c8ed00`) has
three float compares and none is against a stored distance.

Data: `swapDistance` is a multiple of 3,072 on all 289 maps. The most common values are 24,576
(110 maps), 46,080 (48), 33,792 (28), 27,648 (13) and 39,936 (12).

## 4. Proposed code changes

Ranked by what an exported map, character or sound gains. Rows 1 to 6 are in the code since
2026-12-22; the file and line columns and the comments listed below the table are from before that.

| # | Change | Where | Size | Gain |
|---|---|---|---|---|
| 1 | Ground repeat per chunk from `tiling[1]` (and `tiling[2]` for the third UV set), centred; drop the fixed 8 | `src/world/terrain.cpp:536`, `src/world/terrain_bake.cpp:116`, `src/render/world_ingame.cpp:42`, `src/exportgltf/world_splats.cpp:267`, `src/exportgltf/world_manifest.cpp:641` | medium | 2,229 chunks on 66 maps store 1, 2 or 4 and are drawn 2 to 8 times too fine today; 201 more, on one map, store 0 |
| 2 | Prop sounds: read content type 108 and attach each sound script to its prop in the world export | new reader beside `read_map_def`; `src/exportgltf/world_folder.cpp` | medium | torches, fires, lanterns and water get their sounds; nothing has them today |
| 3 | Weather sounds: resolve env audio tokens through content type 266 | `resolve_map_music` and the `audio.envTokens` writer | small | rain, snow and dust loops per zone |
| 4 | Map ambience: use slot 56 as the surface bed (day and night) and 64 as the underwater bed for every map object; drop the hand tables | `read_map_def` and its users | small | every map gets its ambience, not only the tested ones |
| 5 | Define `kMapUnitsPerMetre` = 39.37 and remove the "scale UNPROVEN" flags | `include/castlemist/world/frame.h`, export warnings | small | exports can state metres |
| 6 | `lght` colours and env light colours: one shared byte-order helper (bytes 2, 1, 0), with the LIKELY mark gone for env lights | `Extractor::parseMapLights`, `parseMapEnv` users | small | no red and blue swap anywhere |
| 7 | Viewer text: `loopMode` 1 "Looping" without "(guess)"; 0 "No looping" keeps it | `src/extract/audio_view.cpp:368` | done | plainer labels |
| 8 | Notes and manifest text: "AlphaRef bit" is alpha ref 1 | manifest writers that print the state | small | correct wording |
| 9 | Zone export: split details from trees by layer `type` (3 = tree, plant, rock) in place of measured size | the zone scatter export | small | fewer wrong splits |

Rows 1 and 5 also had to fix code comments and messages that still called these values UNPROVEN:

- Row 1: `include/castlemist/world/world_scene.h`, `include/castlemist/native/gw2model.hpp`
  (`tiling`), `include/castlemist/world/terrain_blend.h`, `include/castlemist/render/world_prep.h`,
  `include/castlemist/exportgltf/world_manifest.h` (`groundRepeats`),
  `include/castlemist/exportgltf/world_splats.h`, `src/world/terrain.cpp` (the two warnings),
  `src/render/world_materials.cpp`.
- Row 5: `include/castlemist/world/frame.h`, `include/castlemist/exportgltf/world_manifest.h`
  (`unityScale`), `src/exportgltf/world_manifest.cpp` (`unityScale`, twice).

## 5. What stays open

| Item | Why | What would settle it |
|---|---|---|
| Map object slot 72 | 31 uses, no pattern in the names | the client's reader of the map object |
| Gadget or spawn of a prop | not in client data | server data |
| `FogColorFar` writer, layer order of sky draws | [gw2-proofs-maps.md](gw2-proofs-maps.md) §4 has the best estimates | as that note says |

## How the counts were made

Field values were read with the struct template of each file's own version, one pass per file
kind: 289 map files (chunks `audi`, `env`, `area`, `msn`, `lght`, `surf`, `zon2`, `prp2`,
`trn`), 21,201 sound scripts, 2,865 material files. Content objects were read from the 32
packs with the one name reader of [gw2-content-objects.md](gw2-content-objects.md). The dumps
are game data and are not kept.
