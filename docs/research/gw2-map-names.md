---
id: gw2-map-names
type: research
title: Guild Wars 2 map names in the archive
topics:
  - archive-structures
  - terrain-world
confidence: high
validation: validated
provenance:
  - Gw2.dat bytes read with Castlemist, archive patched 2026-12-20, measured 2026-12-22
  - Map names the public Guild Wars 2 web API gave earlier, 440 of them, compared offline
implementation:
  - src/format/map_names.cpp
  - src/format/content_map_guids.cpp
  - src/ui/shell_map_names.cpp
samples:
  - fileId:192711
  - fileId:191000
  - fileId:1151420
  - fileId:110865
---

# Guild Wars 2 map names in the archive

A map file has no name inside. The name is in the content database, as a text id, and
the text is in the game's text files. Nothing online is needed.

## The map object

The content database (`cntc` packs) has one object of content type 45 for each map.
Offsets are from the start of the object:

| Offset | Field |
| --- | --- |
| +40 | the map id, the one the web API uses |
| +44 | the map type, the same number the [`mMet` list](gw2-map-metadata.md) has |
| +104 | the map file |
| +176 | the developers' word for the map, such as `ValleyHill` |
| +272 | a region word |
| +360 | **the text id of the name** |
| +364 | the text id of the description |

The type matched for all 1,249 maps of the `mMet` list.

## From a text id to the text

The `txtm` file (fileId **110865**) lists the text files (`strs`) of each language and
says how many texts each holds: 1,024. So text `t` is record `t % 1024` of file
`t / 1024` of the language. The language slots are 0 English, 1 Korean, 2 French,
3 German, 4 Spanish and 5 Chinese. Korean has no files in this archive.

Most name records are plain UTF-16. 20 names are packed and need a string key
([gw2-strs-decrypt.md](gw2-strs-decrypt.md)).

Three kinds of text are not names as they stand:

- `%str1% Alpine Borderlands`: the game fills in the team. Castlemist leaves the slot out.
- `((1203710))`: no text yet. Castlemist treats it as no name.
- `[null]` (map 88): the same.

French, German and Spanish names also carry grammar marks: `[F]Punition` (a gender),
`Pousse[s] sauvage` (an ending), `Gladiator[f:"Gladiatorin"]` (another form). Castlemist
drops them and keeps the plain form.

## What the 2026-12-20 archive holds

| | Count |
| --- | --- |
| Map objects (map ids) | 1,560 |
| with a name, no string keys loaded | 1,356, the same in each of the five languages |
| Map files they use | 289 |
| Map files with a name | 278 |

One file, 184799 (`Dummy`), stands in for 307 maps without a file of their own. Lists and
titles show it under the first of their names (`Test Map - Programmer 2`) with how many more
there are; export folders do not take that name. The other files without a name are 1796999, 1956299,
2224545, 2257438, 2644298, 2649061, 2689589 and 3323396, which have none, and 1262460 and
1885693, whose names are packed.

437 of the 440 names the web API gave were identical. The other three differ only by the
team slot.

## One name, many maps

A file can serve many maps: 191265 (Divinity's Reach) serves 62. A name can also be on many
files: 21 files are `Fractals of the Mists`. Castlemist calls a file after its named
open-world map with the lowest id, else after an instance. It adds the map id when another
file has the same name. The developers' word is the best way to tell instances apart.

## If a patch moves the field

Castlemist checks that Queensdale (map 15, text 28682) or Lion's Arch (map 50, text
18856) still has its text id at +360. If neither does, it shows no names rather than
wrong ones.
