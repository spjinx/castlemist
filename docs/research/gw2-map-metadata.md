---
id: gw2-map-metadata
type: research
title: Guild Wars 2 map metadata list
topics:
  - archive-structures
  - binary-formats
confidence: high
validation: validated
provenance:
  - Gw2.dat bytes read with Castlemist, archive patched 2026-12-20, measured 2026-12-21
  - Public Guild Wars 2 web API /v2/maps, every map it lists, 2026-12-21
  - The loader note gw2-map-loader-gates (MapTypeFromMapId reads this file)
implementation:
  - src/format/map_metadata.cpp
  - src/ui/shell_tables.cpp
  - src/shell/shell_tables.cpp
samples:
  - fileId:198302
  - fileId:3851120
---

# Guild Wars 2 map metadata list

The `mMet` packfile is the game's list of valid map ids. Each map has one type number.
The game looks a map's type up here (see [the map loader note](gw2-map-loader-gates.md)).

In the archive patched 2026-12-20, fileIds **198302** and **3851120** both name it. Its
baseId is **38812** (MFT row 38811) and it is 3,804 bytes unpacked. A baseId moves with
patches (it was 790338 in an older archive); the fileIds stay.

## Layout

One `Main` chunk, version 0. The struct template has no entry for it.

| Offset in the chunk data | Field |
| --- | --- |
| 0 | `u32` count |
| 4 | pointer to the records, relative to this field (8 bytes with 64-bit pointers) |

Each record is 3 packed bytes: `u16` map id, then `u8` map type. The records are
sorted by map id, with no id twice, because the game does a binary search.

The reader checks the chunk bounds, the count (at most 65,536) and that every record
lies inside the chunk. A cut-off or damaged file gives a message and no rows. See
[map_metadata.cpp](../../src/format/map_metadata.cpp).

## What the 2026-12-20 archive holds

**1,249 maps**, ids 1 to 1656.

| Type | Maps | Web API type word | Name shown |
| --- | --- | --- | --- |
| 0 | 1 (map 40) | not in the API | none |
| 1 | 1 (map 1) | not in the API | none |
| 2 | 38 | `Pvp` (31 of 31 listed) | PvP |
| 4 | 1,037 | `Instance` (919 of 919) | Instance |
| 5 | 104 | `Public` (81 of 81) | Public |
| 7 | 7 | `Tutorial` (6 of 6) | Tutorial |
| 9 | 1 (map 38) | `Center` | Center |
| 10 | 3 | `BlueHome` (1 of 1) | Blue home |
| 11 | 4 | `GreenHome` (1 of 1) | Green home |
| 12 | 3 | `RedHome` (1 of 1) | Red home |
| 14 | 1 (map 899) | `JumpPuzzle` | Jump puzzle |
| 15 | 1 (map 968) | `EdgeOfTheMists` | Edge of the Mists |
| 16 | 47 | `Public` (42 of 42) | Public |
| 18 | 1 (map 1315) | `Unknown` | none |

## How the names were checked

The web API lists 1,086 maps. All of them are in this file. For each type number,
every listed map of that type has the same API type word, so the word is a safe name
for the number. 163 maps of the file are not in the API.

Types 0, 1 and 18 get no name: the API has no word for them (`Unknown` is not a name).
Type 16 gets `Public` because that is what the API says, though the game keeps it apart
from type 5; the number tells the two apart. Other lists on the web give names to all
20 type numbers. They were not checked here, so Castlemist does not use them.

The file has no map names. Names live in the content database:
see [gw2-map-names.md](gw2-map-names.md).
