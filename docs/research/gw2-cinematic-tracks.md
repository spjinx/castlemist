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
  - "GW2 packfile template, SceneDataV30 through SceneDataV36"
  - "2026-12-17 archive census and independent packed-field comparison"
implementation:
  - src/extract/cinematic.cpp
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
