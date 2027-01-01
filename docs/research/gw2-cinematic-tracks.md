---
id: gw2-cinematic-tracks
type: research
title: "Cinematic tracks in CINP / CSCN"
topics:
  - binary-formats
  - animation
confidence: high
validation: partially-validated
provenance:
  - "GW2 packfile template, SceneDataV6 through SceneDataV36"
  - "2026-12-17 archive census and independent packed-field comparison"
  - "2026-12-21 census of v6 to v29: record end and pointer table of every file"
  - "2026-12-31 census of the triggers of all audio groups, run through the sound scripts they name"
  - "2026-12-31 comparison of 18 films' own sound with the music their scenes start"
  - "2026-12-31 census of the lights of all scenes, for the shadows"
  - "2026-12-31 reading of the 64-bit client's text: how a scene is drawn, and what its screen effects switch off"
  - "2026-12-31 census of the screen effect groups and of two properties of the model groups"
  - "2026-12-23 checks of curves, axes and angles against 63 maps and the 64-bit client"
implementation:
  - src/extract/cinematic.cpp
  - src/extract/cinematic_play.cpp
  - src/extract/cinematic_music.cpp
  - src/render/cine_view.cpp
  - src/ui/video_ui.cpp
  - tools/gw2dat_cli/main.cpp
samples:
  - "fileId:52372"
  - "fileId:50116"
  - "fileId:3372310"
  - "fileId:47718"
---

# Cinematic tracks in CINP / CSCN

2026-12-17 · Archive revision
`cmrev1:823655:1129291:a9b50cc672fff79d1c3cd4a0366736d2862865d161771e4a3bf01bb6c6e03868`

## Reading a timeline

```powershell
build/debug/bin/gw2dat_cli.exe cinematic-tracks --dat "$env:GW2_TEST_DAT" --file-id 50116
```

The command also accepts a one-based `--base-id` or zero-based MFT `--index`.
The result contains `baseId`, `version` and ordered `sequence[].trackGroup[].track[]`.
A separate top-level `trackGroup` is null if absent or already in a sequence.
On failure it prints `ok: false` with an error that separates "not a packfile",
"packfile has no CSCN chunk", "unsupported CSCN vN" and "malformed CSCN vN timeline".
Each group carries its raw `type` and inferred `kind`. Names are unsigned decimal
strings so a JSON reader using doubles can recover all 64 bits. Sequence and group
tokens also have a decoded `nameText`. The template calls a track name a qword.

Each track exposes its raw type and two ordered arrays of floats. A `curveKey`
has `time`, `value`, `inTangent` and `outTangent`. A `flagKey` has `time` and
`value`. Negative times occur in the archive and are preserved. Trigger keys,
property values and playback interpolation are outside this view. A track with
two empty arrays can still contain triggers. In the browser, below the movie and
asset list, **Tracks** gives the total and then the count per group kind on
indented lines of at most 64 columns, and **Keys** totals the two key arrays.

Code (read) in `tools/gw2dat_cli/main.cpp:634`, `src/extract/cinematic.cpp:201`,
`src/extract/entry_extractor.cpp:301` and `src/ui/video_ui.cpp:251`.

## Archive census (ran)

The index copy contained 1,457 CINP entries and 1,457 CSCN chunks, one per CINP.
I selected the base IDs with the query below, read each MFT row at `base_id - 1`
from Gw2.dat, decompressed it and passed the full pack to `parse_cscn_tracks`
in a local C++ probe. A separate Python walk of the packed fields matched the
group, track and both key counts for every supported file. The totals count
groups and tracks even when they have no keys. All scene-level pointers were null.

```sql
SELECT base_id, version FROM chunks WHERE fourcc = 'CSCN' ORDER BY base_id;
```

| CSCN | 32-bit PF | 64-bit PF | Sequences | Groups | Tracks | Curve keys | Flag keys | Failures |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| v30 | 2 | 0 | 2 | 50 | 751 | 504 | 5 | 0 |
| v31 | 35 | 0 | 35 | 1,179 | 15,382 | 10,188 | 350 | 0 |
| v32 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | — |
| v33 | 450 | 0 | 452 | 3,968 | 47,867 | 67,656 | 11,190 | 0 |
| v34 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | — |
| v35 | 8 | 0 | 24 | 4,797 | 75,686 | 74,288 | 12,896 | 0 |
| v36 | 407 | 523 | 1,028 | 9,723 | 102,813 | 139,230 | 14,737 | 0 |
| **1,425 packs** | **902** | **523** | **1,541** | **19,717** | **242,499** | **291,866** | **39,178** | **0** |

There were zero read or decompression failures. The parser declined all 32
out-of-range packs as expected. Counts were v6 (1), v8 (1), v9 (4), v15 (7),
v17 (1), v18 (3), v20 (2), v21 (4), v25 (4), v27 (3), v28 (1) and v29 (1).
Only v36 had both pointer widths in this archive.

## Group kinds (inferred)

The template gives a byte for the group type. The labels below are inferred
from decoded names and recurring track types. No other types occurred in the
supported files. The reader preserves an unrecognised byte and labels it
`unknown` (`src/extract/cinematic.cpp:82`).

| Type | Kind | Example name | Groups | Tracks | Curve keys | Flag keys |
|---|---|---|---:|---:|---:|---:|
| 0 | ambient light | ambienta | 38 | 190 | 212 | 0 |
| 1 | audio | audioa | 894 | 893 | 0 | 0 |
| 2 | camera | cameraa | 1,889 | 15,872 | 65,607 | 9,981 |
| 3 | camera cuts | camerasa | 160 | 160 | 0 | 0 |
| 5 | colour filter | filtera | 1,510 | 6,041 | 18,154 | 0 |
| 6 | directional light | directia | 1,128 | 6,768 | 9,176 | 0 |
| 7 | framing | framinga | 736 | 2,944 | 584 | 0 |
| 8 | image | imagea | 8,443 | 142,774 | 130,735 | 18,544 |
| 9 | model | modela | 2,988 | 49,302 | 47,043 | 5,994 |
| 10 | screen effect | screenfxa | 260 | 4,421 | 3,363 | 431 |
| 11 | script | scripta | 166 | 166 | 0 | 0 |
| 12 | text | texta | 1,148 | 12,612 | 16,689 | 3,611 |
| 14 (v33, v35) | volume | volumea | 36 | 36 | 234 | 0 |
| 14 (v36) | video | videoa | 314 | 313 | 0 | 617 |
| 15 (v36) | volume | volumea | 7 | 7 | 69 | 0 |

All eight v33 and 28 v35 groups with type 14 have `volume*` names and track
type 50. In v36 all 314 type 14 names start with `video`. The seven v36
`volume*` groups have type 15 and track type 50. The reader applies the older
mapping throughout v30–v35, an extrapolation for versions without examples.

## Layout and limits (read and tested)

The packfile template's `SceneDataV30` through `SceneDataV36` agree on the
sequence, group and track fields used here. With pointer width P and array
header A = 4 + P, the sequence stride is 32 + 3P + A, group stride 13 + 2A
and track stride 9 + 3A. A nonempty array stores a count and a signed delta
relative to its pointer field. Curve and flag strides are 16 and 8 bytes.
The scene-level group pointer follows ResourceData, which occupies 4 + 4A
bytes through v33 and 5A bytes from v34 (`src/extract/cinematic.cpp:18`).

The reader checks full spans inside the chunk and outside the fixed scene
record. It rejects non-finite keys and caps expanded totals even for shared
arrays. Limits are 256 sequences, 4,096 groups, 65,536 tracks and 262,144 keys
per scene, 512 tracks per group and 4,096 keys per array
(`src/extract/cinematic.cpp:143`). FileId 47718 (v35) reached 1,101 groups,
17,042 tracks and 23,337 keys across five sequences. The largest single
sequence contained 521 groups.

Synthetic tests exercise both widths for every version, malformed spans,
backward pointers, shared arrays, aliases and unknown types
(`tests/test_extract_summary.cpp:293`). Real fixtures
(`tests/test_extract_dat.cpp:163`) pin fileId 52372 (v30 camera),
50116 (v33, 521 groups including two volumes) and 3372310 (v36 video).

## Older layouts, v6 to v29 (2026-12-21, read and tested)

The 32 older packs now read. The records are the same; fields moved or were
added. From the template's `SceneDataV6` to `SceneDataV29`
(`src/extract/cinematic_view.cpp`, `layout_for`):

| Change | Versions |
|---|---|
| The type byte leads a group, a property and a track; a sequence's length comes before its environment map; a colour is stored before its intensity | v6 to v11 |
| No file name list | v6, v7 |
| `crc` before the resource lists | v9 to v33 |
| No `voiceId` in a text record | v6 to v13 |
| `updateScript` after the map names | v15 to v22 |
| No scene-level group | v6 to v20 |
| `updateScript` before the environment map, and `flags` | v23 on |
| `playScript` | v24 on |
| A 16-byte id before a text's name | v29 only |
| Species record without a name (32 bytes) | v34 only |

Two checks ran on all 1,457 packs, old and new. Neither uses the template.

- **Record end.** The chunk header's fifth field is the offset of the chunk's
  pointer table, which follows the last record. The furthest byte the reader
  touches is that offset, or up to three padding bytes before it, in 1,457 of
  1,457 packs. A file reference is three 16-bit words (low, high, zero).
- **Pointer table.** The table starts with a count of every pointer field in
  the chunk, null ones included. The reader visits exactly that many pointer
  fields in 1,457 of 1,457 packs.

| CSCN | Packs | Sequences | Groups | Tracks | Curve keys | Flag keys | Triggers | Lines |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| v6 | 1 | 1 | 1 | 13 | 24 | 2 | 0 | 0 |
| v8 | 1 | 1 | 4 | 39 | 30 | 1 | 1 | 0 |
| v9 | 4 | 4 | 6 | 87 | 110 | 8 | 6 | 0 |
| v15 | 7 | 28 | 224 | 2,394 | 1,365 | 0 | 42 | 14 |
| v17 | 1 | 1 | 21 | 301 | 370 | 34 | 3 | 0 |
| v18 | 3 | 9 | 63 | 668 | 514 | 6 | 12 | 4 |
| v20 | 2 | 2 | 4 | 38 | 476 | 105 | 0 | 0 |
| v21 | 4 | 4 | 5 | 40 | 1,296 | 352 | 0 | 0 |
| v25 | 4 | 4 | 11 | 99 | 1,711 | 7 | 2 | 0 |
| v27 | 3 | 3 | 3 | 27 | 70 | 20 | 0 | 0 |
| v28 | 1 | 1 | 1 | 9 | 28 | 8 | 0 | 0 |
| v29 | 1 | 1 | 36 | 478 | 292 | 11 | 11 | 4 |

All 32 use 32-bit pointers. Versions 7, 10 to 14, 16, 19, 22 to 24, 26, 32 and
34 have no pack in this archive: their layouts follow the template and are
tested on made-up scenes only.

Group kinds: in v9 to v29 every group name agrees with the v30 meaning of
types 0 to 12, so the reader labels them. Type 13 (`uimarker`, 36 groups in v15
and v18) has no label. v6 to v8 stay unlabelled: the one v8 pack names its type
10 group `model`, which later versions store as 9. Track type 39 loads the text
in every v15, v18 and v29 pack with a line, as in v31.

Speakers: no trigger, property or token links a voiced line to a model group,
and a txtv record holds only a text id for a voice id. A speaker is shown only
when the line's own text starts with a name (`Zojja: Stop right there!`):
418 of the 1,852 lines, 12 of them among the 1,014 voiced ones
(`cinematic_speaker`). The other voiced lines need a general voice-to-speaker
source, which this reader does not have.

Damage: 19,136 cut or bit-changed copies of real packs (every older pack, each
25th of the rest) were read; 11,640 still read as a scene, none crashed, none
read past its bytes (`tests/test_extract_cinematic_view_dat.cpp`).

## Amendment 2026-12-22: keyed property tracks per actor

Question: does a cinematic hold keyed property tracks per actor, as ArenaNet's timeline
editor suggests (rows of actors, each with property rows and key dots)? **Yes.**
Archive revision `cmrev1:823656:1129292:38e3a3ad...`, the 1,425 packs of v30 to v36,
read with `read_cinematic` (src/extract/cinematic_view.cpp) in a scratch probe.

**What is in the file.** A track group is one actor: a camera, a model, a light, an
image, a text box, a sound. Its tracks are its properties. A track has a type byte
(which property) and up to three key lists: curve keys (time, value, two tangents),
flag keys (time, on or off) and trigger keys (time, two name tokens, four numbers).
All 242,499 track names are 0: the type byte is the only label. The group also has
fixed properties that are not keyed (for a model: its file).

| Totals | |
|---|---:|
| Actors (groups) | 19,717 |
| Tracks | 242,499 |
| Curve keys / flag keys / trigger keys | 291,866 / 39,178 / 8,638 |

Tracks per actor kind. "Animated" = the track has two or more curve keys. The meaning
column is **inferred** from value ranges and from which actors carry the type; only the
rows marked proven were checked against other data.

| Actor | Count | Track type: what it looks like | Tracks with keys | Animated |
|---|---:|---|---:|---:|
| camera | 1,889 | 24, 25, 26 position | 1,885 to 1,886 | 1,760 to 1,764 |
| | | 27, 28, 29 angles (degrees) | 1,870 to 1,884 | 1,717 to 1,760 |
| | | 13 field of view (10 to 127) | 1,874 | 1,357 |
| | | 0 on / off (flag keys) | 1,593 | |
| model | 2,988 | 24, 25, 26 position | 2,696 to 2,896 | 705 to 1,080 |
| | | 27, 28, 29 angles | 1,904 to 2,319 | 223 to 260 |
| | | 30 size (0 to 100) | 1,807 | 165 |
| | | 7, 8, 9 colour (0 to 255) | 1,409 | 328 to 331 |
| | | 22 opacity (0 to 100) | 2,091 | 1,519 |
| | | 2 (0 to 200; not known) | 2,056 | 530 |
| | | 0 on / off (flag keys) | 2,464 | |
| | | 3 **play a clip** (trigger keys): proven, below | 2,504 | |
| | | 4 (trigger keys, no token, all values 0) | 295 | |
| directional light | 1,128 | 7, 8, 9 colour; 15 strength (0 to 100); 27, 29 angles | 1,122 to 1,127 | 83 to 116 |
| ambient light | 38 | 7, 8, 9 colour; 15, 16 strength | 36 to 38 | 1 to 3 |
| colour filter | 1,510 | 7, 8, 9 colour; 22 amount | 1,441 to 1,507 | 896 to 1,365 |
| image | 8,443 | 24, 25 place; 31, 32 size; 22 opacity; 17, 18, 19 colour; 16, 1, 41 to 45 | up to 8,019 | up to 3,556 |
| text | 1,148 | 24, 25 place; 31, 32 size; 7, 8, 9 colour; 22 opacity; 40 (39 in v31) show a line | up to 1,119 | up to 638 |
| screen effect | 260 | 5, 11, 12, 20, 21, 37 to 39, 46 to 48, 51 to 53; flags 0, 10, 57, 58 | up to 209 | up to 50 |
| audio | 894 | 4 play a sound (935 trigger keys, 194 names such as `sfx01`) | 734 | |
| camera cuts | 160 | 6 switch to a camera, by its name (748 trigger keys) | 160 | |
| script | 166 | 34 run (219 trigger keys) | 131 | |
| video | 314 | 0 on / off | 245 | |
| volume | 43 | 50 loudness (0.35 to 1) | 43 | 37 |

**Proven: a model's type 3 trigger plays one of that model's clips.** For every model
actor the probe opened the model file its properties name (916 different models) and
collected its clip names, its own and those its animation imports declare.

| The 4,515 type 3 trigger keys | Count |
|---|---:|
| No name (token 0) | 398 |
| The actor names no model file | 35 |
| The model has no clip names | 49 |
| **The name is a clip of that actor's model** | **3,825** |
| The name is no clip of it | 208 |

That is 3,825 of the 4,033 that could be tested (94.8 %). The commonest names are
`all`, `zeropose`, `castw`, `ugmidle` and `ugmwalk   f`. The misses are names like
`flight`, `up` and `areas`, likely clips of a file the probe did not follow (imports of
imports, the species' own banks). *(They are mostly clips of the actor's animation file: see the
amendment of 2026-12-30.)*

**What Castlemist uses today.** The cinematic viewer reads all of it (v30 to v36,
and the older layouts) and shows it as lists: actors, tracks by type
number, key counts, a curve plot, trigger tokens, the files and the dialogue. It
plays the dialogue lines and a pack's Bink movie with subtitles. It does not run the
scene: no camera, no models, no lights. `gw2dat_cli cinematic-tracks`
still prints curve and flag keys only.

**What a viewer or an export could gain**, in order of how sure the reading is:

1. **Names instead of numbers.** Label the tracks from the table above, marked as
   guesses, and hide the 99,766 tracks that have no keys.
2. **Actors that move.** A model actor has a file, a keyed position and angles, an
   on / off flag and clip triggers by name. That is enough to load each model, put it
   in place and play the named clips at their times: 2,827 of the 2,988 model actors
   name a model file.
3. **The camera.** 1,889 cameras with keyed position, angles and field of view, and
   160 cut lists naming the camera to use. A camera path can be drawn or exported
   (glTF camera animation) before anything is rendered through it.
4. **Lights and colour.** 1,128 directional lights with keyed colour, strength and
   two angles.

The axes, angles, tangents and model track 2 were not known at this point. The
amendment below settles them.

## Amendment 2026-12-23: how a scene plays

Read from the archive (all 1,457 packs, and the 63 maps loaded for the checks below)
and from the 64-bit client's own code (`CinTrack`, `CinCameraMgr`, `CinSequence`,
`CinModel`; addresses are for the image at 0x140000000). Code:
`src/extract/cinematic_play.cpp`. Angles are in degrees, positions in map units with
up = -Z.

**Curves** (client 0x140a65f20). Both tangents of a key belong to the stretch that
starts at that key: `outTangent` is the slope leaving it, `inTangent` the slope
arriving at the next key. Their unit is the change over the whole stretch. With u from
0 to 1 between keys v0 and v1:

`v = ((2 v0 - 2 v1 + out + in) u^3 + (3 v1 - 3 v0 - 2 out - in) u^2 + out u + v0)`

Before the first key and after the last the value holds. A track without keys has the
default of its type (table at 0x1425a71c8).

Check: where three keys follow each other, the speed should not jump at the middle one.

| Joints where the speed fits within 1 % | This reading | Tested |
|---|---:|---:|
| camera position | 87.4 % | 16,441 |
| camera angles | 93.1 % | 16,456 |
| field of view | 71.2 % | 1,152 |
| model position | 86.0 % | 7,557 |

Other readings of the same keys give 1 to 20 %: tangents per second 16 %, `inTangent`
as the slope into its own key about 4 %.

**Positions.** 24, 25, 26 are x, y, z of the map, as stored. 657 places where an actor
stands, in 38 maps, against the ground there:

| Reading | Ground within 6 units, per place | Per scene |
|---|---:|---:|
| x, y, z | 46.9 % | 51 % |
| y, x, z | 19 % | 8.6 % |
| any sign turned | 3.8 % or less | 6.8 % or less |

(The rest stand on props, floors and ships, or fly.) 98.4 % of 7,320 camera samples have
ground below them. 13 actors stand exactly on a prop of the same model that the map
places (0.56 units apart or less).

**Angles.** 29 is yaw, 27 pitch, 28 roll.

- Camera (0x140a52860, 0x140a55970): `Rz(yaw) Ry(pitch) Rx(roll)`, looking along +X,
  up -Z. A positive pitch looks up.
- Model (0x140a61730): `Rz(yaw) Rx(pitch) Ry(-roll)`, facing -Y, with the size track
  (30) first. The same as a map prop's turn with the yaw's sign changed.
- Check, 129 scenes and 30,492 samples: actors on show lie within 35 degrees of the
  picture's centre in 54.9 % of cases. Yaw turned by 90 or 180 degrees gives 3.9 to
  5.7 %, a mirrored yaw 13 to 18 %.
- The roll's axis: in 63 rolled poses on the screen layer (six files) a flat model faces
  the viewer every time when the roll turns about Y, and in 22.7 % when it turns about X.
  The roll's sign is read from the client only.

**Two spaces.** Model property 44 (43 in v31, 42 in v29 and v30, 37 in v25, 33 in v15 to
v18, 31 in v9): 0 stands in the map, 1 on a layer over the screen, at (x, z, -10000 - y)
and seen along +Y. The model file is property 38 (37, 37, 32, 29, 27).

**Bodies the game dresses.** Model property 52 (51 in v33) names who stands there:
`playerlocal`, `playerlocalh`, `playerref` or `species`. With one of eight bare character
files (42871, 42876, 43680, 44689, 45790, 45797, 46708, 46722) it is a stand-in for your
character or one of your race: 5 of 5 such bodies in v33, 103 of 103 in v35 and v36. No
older file has the property. Castlemist leaves them out and counts them.

**Clips.** Track 3 starts a clip, track 2 is its speed (1 when absent; mostly 1, 0.5, 0
and 2). The time inside the clip is value 4 plus the speed added up since the trigger
(0x140a60f28, 0x140a61350). Flag 0: value 1 is the blend time, else 0.25 s. Flag 1: keep
the time of the clip before. Flag 2: play once and hold. Value 3 above 0: stop after that
long. Flag 3 is not known.

**Cameras.** A cut trigger's token 1 names the camera. Of the sequences with a camera
1,026 have one and no cuts, 161 have a cut list, and 17 have several cameras and no list
(Castlemist uses the first). Track 13 is the vertical field of view, 75 when absent.
Track 49 (48 up to v31) makes a camera follow a target; five cameras use it and
Castlemist does not do it. Which files are the flights of vistas, and the camera of the character creation screen:
[gw2-engine-cameras.md](gw2-engine-cameras.md).

**Lights.** 9, 8, 7 are red, green, blue. **Not settled:** whether a directional light's
angles point to the light or away from it. Counts of lit faces gave .62, .52 and .44 for
the readings tried, which decides nothing. Castlemist uses the map's own light in a map;
without one it lights from the viewer with the scene's colour and strength.

**The map.** The sequence's map path ends in the map's codename, found in the content
database without regard to case. Of the sequences with a camera or a model, 988 lead to
135 maps, about 95 name 27 maps that are not there, and 259 name none.

## Amendment 2026-12-30: a second file of clips, and the big dragons

**PROVEN: a model actor can name an animation file.** Its property number is always one below the
model file's (37 where the model file is 38). The client gives the model file to the model
(0x140a62599) and then this file to the model's list of animation files (0x140a6267d, which ends in
0x140cdff90). The property in all packs, where it names a file: 13 files in v33, 80 in v35, 278 in
v36, one in v17 (13376, the human male's animations), none in the others. 200 actors have one that
is not the model itself; 196 of those files have bones and clips and no mesh.

The 4,526 type 3 triggers of all 1,457 packs, clip looked for in the model, then in that file:

| | Count |
|---|---:|
| No name (token 0): the actor goes back to rest | 401 |
| No model file, or a bare body the game dresses | 158 |
| **A clip of the model's own** | **3,633** |
| **A clip of the animation file** (54 scenes) | **259** |
| Neither has it | 75 |

54 of the last 75 are on models without any clip. The other 21 name one their model does not have.
Four clips are listed in a model but did not decode (models 44373, 47098, 48485 and 49761).

22 triggers have the name in both files. The clips are equally long but for two (44165 `fight` 7.00
and 6.67 s, 44585 `zeropose`). LIKELY the model's own goes first; the client's order was not traced.

**Models of more than 256 bones.** Vertices kept a bone number in one byte, so such a model stood
at rest. That was 195 of the found triggers, on 20 models in 30 scenes. A number has 16 bits now.
The game's own skinned shaders hold 255 bones at a time (`grbones`), so for the Shader and In-game
looks a model is cut into parts of at most 255 bones each. (How the client cuts them was not read.)

**Base 611301, Soo-Won.** She is two models, one after the other: 2586609 (305 bones, clips `shotA`
to `shotD`) and 2586615 (311 bones, `shotE` to `shotO`). Aurene is 2586566 and 2586612 with the same
clip names. The people are one model (2586563 `da_hee`, 440 bones, one clip of 108 s), and 915412 plays
`toopc` from animation file 2586646. Each `shot` clip starts on a camera cut and is as long as that
shot (within 0.3 s), all but the last, which outlasts the scene. Soo-Won's head moves at most
1.8 units where one clip follows the other, mostly 0.0 to 0.3. That checks the clips' start times, speed,
hold and order on real data.

Aurene's clips at 54.30 and 57.27 are `shotJ` and `shotI`, the other way round from the cameras
and Soo-Won, and `shotI` starts at 4.00 s though it is 2.93 s long, so it shows its last pose.
Castlemist plays what the file says. OPEN: whether the game does the same.

**Not played yet.** 289 of the found clips (62 scenes) also move a glow, a colour or a texture of
their model (`matConstAnims`, `uvAnims`). A cinematic's actors keep the values the file gives at rest.

**Haze and glass on actors.** 41 of the 755 actor models have a material that reads the picture behind
it (AMAT texture role 36). The Shader and In-game looks give it that picture. The Materials look does
not read the shaders, so there such a sheet is solid: in base 548248 it hides the people inside it.

**Helpers of the editor.** AMAT 46230 and 560816 (one constant, `dcolor`, and no texture) have a colour
shader: light x `dcolor`. The grey dome of base 537321, 6,000 units wide, came from something else. Two of its
models (1893461, 1893462) have a mesh whose material index is past their material list. That is a helper of
the editor: nothing draws it in the game. Castlemist leaves such a mesh out, of the actors of a scene and of
the bodies on a map (`cine_drop_standins`, `src/ui/cinematic_player.cpp`). A model with no materials at all
keeps its meshes.

## Amendment 2026-12-31: music

**PROVEN: the files say which music a scene starts.** Every `audio` group names a sound script (its property
of type 5, 891 of them). A trigger of that group names a program or a sound of the script by `token1`, the way an
animation event does. The program may call `PlayMusic(list, rank)`, `StopMusic` or `StopAllMusic`
([gw2-proofs-sound.md](gw2-proofs-sound.md), section 5), and the list is one of the sound settings (184774).

All 1,457 packs, each trigger run through the script it names:

| | Count |
|---|---:|
| Packs with an audio group | 820 |
| Triggers in them | 935 |
| ... that name a program | 633 |
| ... that name a sound (one names both) | 257 |
| ... that name neither | 46 |
| **Packs that start a music list** | **597** |

Most of the 597 are vistas: the shared scripts 105242, 432935 and 1057184 have a program for each `vista` list, at
rank 3. Of the others, 24 calls start `silence` and 10 `sabloading`, both at rank 4, and about 40 lists are made for one scene
(`cindragdeath`, `cinfinalea`, `lcfear`, `questdanger`). `StopMusic` comes 7 times, `StopAllMusic` once.

**LIKELY: a script's new list takes the place of its own last one**, also when it ranks lower. Pack 930185 calls
`silence` (rank 4) at 0 s, `cindragdeath` (rank 3) at 0.01 s and `StopMusic` at 10 s: by rank alone the second one would
never be heard. Between two scripts the higher rank is on, and of equal ones the newer
([gw2-engine-sound.md](gw2-engine-sound.md), chapter 8).

**What Castlemist plays.** The lists as above, at the list's own volume, with its first silence, its loops and its fade out. A
vista list has the flags 2, 4 and 8, so it plays once. The mix of a scene (`cinematicsct`) takes voices and music
down by the same 7 dB, so the two stand to each other as in the game. While a line is spoken the music is 3 dB softer: 0.25 s
down, 1 s back. The game does that only for a story line; which lines of a scene are such lines was not looked at, so
here it is every one. When the time jumps, the music starts at the place it would have reached.

558 of the 597 have a camera, so they play in the 3D tab.

### Films

138 packs have a video, 40 of them start a music list too (38 without a camera). In two ways:

| | Packs |
|---|---:|
| the list `silence`, at 0 s: its file 184698 is 2 s of zeros. It keeps the map's music away, and the film brings all of its own sound | 21 |
| a real list, nearly always made for that film; 12 are as long as it to half a second (`cinmeetup`, `cinbberry`) | 19 |

**PROVEN: no film with a real list has that music in its own sound** (18 films; the 19th is a test, below). Each film's sound was laid over its track at every
offset, in two ways: sample by sample (at most r = 0.06, no peak above its neighbours), and the change of 400 pitches over
time (no offset stands out, z at most 2.6). To test the test, the same track was mixed into a film: at 0, 10 and 20 dB below the film's own sound it was
found at 0.00 s with r = 0.10 to 0.70. So the film holds voices and noises, and the music comes from the list. The 19th pack is a test
(1757819, `cinaudiotest`): ten seconds of the same tone, in the film from 0 s and as music from 20 s, so not twice at a time.

**What Castlemist plays.** The film's own sound as it is, and the list beside it with the rules above, but 3 dB softer: that is what the mix for films,
`cinematics`, does to the music ([gw2-engine-sound.md](gw2-engine-sound.md), chapter 3). LIKELY the film's sound goes past that mix. A film's first
picture is where its group is switched on, which can be later than the music: 1.49 s in pack 1726308. The 3 dB under a line are kept too. In
a film the voice is in the film's own sound, so the game may not do that here: OPEN.

**Music that is a plain sound.** One pack in all has it: 757077 starts sound `music` of script 824852, the only sound of the kind `music` among the 264
that the triggers play. It plays in the 3D tab.

**Not played:** the other 263 sounds of these scripts (258 of the kind `cinematics`), and the world's own sounds.

## Amendment 2026-12-31: which light throws the shadows

Read from all 1,457 packs, of which 1,342 scenes can play.

- **The file does not say which light casts.** A directional light has six tracks (colour, strength, two angles), no fixed
  property at all in any of the 1,134, and its flags are 0 in all but two.
- Lights with a direction are in 129 scenes, most of them painted scenes over the screen. They come in sets: 4 in 43
  scenes, 8 in 26, up to 37. No one of them is a sun.
- **Which way they shine is still open.** The brightest light of a scene has a pitch below -5 in 81 scenes, above 5 in 38
  and about 0 in 10. That leans to "below 0 shines down", but it proves nothing.

So Castlemist takes the light it draws the scene with, in the In-game look:

| The scene | The light | Shadows |
| --- | --- | --- |
| on a map | the map's sun | live ones near the camera, the map's baked one (`mpsd`) behind them |
| in map space, its map not found or not named | from the viewer, a little from above, in the scene's colours | live ones, also on the plain floor |
| on a layer over the screen | the same | none: the layer is no place, its models do not cast |

How the live shadows work: [gw2-engine-last-picture.md](gw2-engine-last-picture.md), section 3. Code:
`src/render/cine_view.cpp` (`draw_game`), `src/render/world_actors.cpp` (`cast`).

## Amendment 2026-12-31: which picture steps a scene has

The steps are those of [gw2-engine-last-picture.md](gw2-engine-last-picture.md): corner shadow, lift, shine, smooth edges, light
rays, light adjustment, and the shadows of the sun and of lamps.

**Read in the client's text** (64 bit):

- With a map, a scene is drawn by the map's own renderer. Every step the player's settings have is there. Nothing
  switches the corner shadow, the smooth edges or the light rays off for a scene.
- Without a map, the scene's models are drawn first, then the last steps go over them.
- **What lies over the screen is drawn after the last steps.** So a layer never gets them.
- A **screen effect** group (type 10) takes some steps away while its flag track 0 is on: the light adjustment, the blur by
  distance and the outline. Flag track 58 brings the light adjustment back.
- A model group has a property 46 (it casts shadows) and a property 78 (it gets the corner shadow though the scene
  draws it, not the map).

**Counted** in all 1,457 packs: 263 screen effect groups in 159 packs. In 132 of them flag 0 is on at some time, and in 16
flag 58. Property 46 is on in 265 model groups on a map and 709 on a layer. Property 78 is on in 45 on a map and one on a layer. No scene
has a lamp of its own: its lights are directions and the light all around. So a scene's lamps are the map's and those that
its models carry.

**Guessed:** where two screen effects are on at once, one without flag 58 is enough to stop the light adjustment.

**What Castlemist does** in the In-game look, in map space:

| Step | In a scene |
| --- | --- |
| Corner shadow, lift, shine, smooth edges, live and contact shadows, lamps with their shadows | with Medium and High |
| Light rays | with High, on a map with a sun |
| Light adjustment | with High, unless a screen effect stops it. Always at rest, so a cut shows no change of light |
| Layers over the screen | none of them |
| A fade over the whole picture | laid over the finished picture, in every look: see below |

**Fades.** The color filters of a scene cover the picture with their color: to black or white at a cut, at the start and at
the end. Counted in the 1,213 sequences that can be played: 1,113 have such a filter, 1,102 are at least partly covered at
some time, and 1,043 start fully covered. So the picture at 0 s is shown without it until Play is pressed or the bar is
moved; otherwise most scenes would open black. The free camera shows no fades when the scene has cameras of its own.
OPEN: 7 scenes have a filter that mixes in another way ("special"). Those are left out.

Left out: the one layer model with the corner shadow, the outline and the blur by distance (Castlemist has neither), lamps of
clips that come from a second animation file, and particles.

Code: `src/ui/cinematic_player.cpp` (`take_shot`), `src/render/cine_view.cpp` (`draw_game`), `src/render/world_view.cpp`,
`src/render/world_actors.cpp`.
