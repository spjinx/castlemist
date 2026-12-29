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
  - "2026-12-23 checks of curves, axes and angles against 63 maps and the 64-bit client"
implementation:
  - src/extract/cinematic.cpp
  - src/extract/cinematic_play.cpp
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
imports, the species' own banks).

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
Castlemist does not do it.

**Lights.** 9, 8, 7 are red, green, blue. **Not settled:** whether a directional light's
angles point to the light or away from it. Counts of lit faces gave .62, .52 and .44 for
the readings tried, which decides nothing. Castlemist uses the map's own light in a map;
without one it lights from the viewer with the scene's colour and strength.

**The map.** The sequence's map path ends in the map's codename, found in the content
database without regard to case. Of the sequences with a camera or a model, 988 lead to
135 maps, about 95 name 27 maps that are not there, and 259 name none.
