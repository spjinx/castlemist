---
id: gw2-updrafts
type: research
title: "Updrafts: where a glider is carried up, and how (2026-12-31)"
topics:
  - terrain-world
confidence: high
validation: partially-validated
provenance:
  - Static reading of the game program Gw2-64.exe, build of 2026-12-17 (never run, never changed). Addresses are of that file, image base 0x140000000
  - Retail Gw2.dat of 2026-12 - all 289 map files, all 32 content packs (42,671 sound areas), the 9,252 models with a path in the collision list
  - The public wiki pages Updraft (object), Updraft Use, Dragon's Stand, Lost Precipice and The Key of Ahdashim, read 2026-12-31 as facts
implementation:
  - include/castlemist/world/updrafts.h
  - src/world/updrafts.cpp
  - src/world/travel.cpp
  - tests/test_world_updrafts.cpp
samples:
  - fileId:1262310
  - fileId:969663
  - fileId:1472635
  - fileId:1256064
---

# Updrafts: where a glider is carried up, and how (2026-12-31)

**In short.** PROVEN: the server sends the updrafts; no map file or content object lists them. But seven map
files have the column one sees as a prop, and the game's own file list calls those models "Updraft...". That
gives 67 places. On all other maps there is nothing in the archive to find.

## 1. What the program does

PROVEN. The program calls an updraft (and a ley line one glides along) a **wind tunnel**.

- The server adds one (`0x14126fc20`), clears all (`0x14126fc50`) and switches one on or off by its 16-byte id
  (`0x14126fc70`). Nothing in the program reads one from a file, and no structure of a file type is one.
- A tunnel is a line of two or more points. Each point has a place, a radius, and its own top speed, push and
  pull (0 = the tunnel's). The tunnel also has a sound area's number, which goes on and off with it.
- Flags say for whom it works: on the ground, falling, or gliding and flying; and who may use it.

The rule, each step of 0.04 s (`0x141255170`, `0x1410b3030`):

1. The test point is the middle of the body. The nearest point of the line counts; the radius runs evenly from
   point to point. Inside when the distance is not larger than the radius.
2. Push: along the line, a fixed number of inches a second **added to the speed in every step**.
3. Pull: toward the line, only in the outer half: (distance / radius - 0.5) x 2 x pull.
4. More than one tunnel: the pushes add up, the highest top speed counts.
5. Along the wind nobody gets faster than the top speed, but who was faster stays as fast. The whole speed is
   held to the larger of the top speed and what it was.

Mounts get the same wind through their own mover. Castlemist uses it for the glider only.

**Only the server knows:** the points, radius, push, pull and top speed of every updraft, and when it is on.

## 2. Where the places come from

PROVEN: a list in the archive gives 9,252 models their paths. In the folder `Effect\Prop\Wind` are 19 with
"Updraft" in the name. Their names say how they are made: thin, norm, fat; short, med, tall, 2x, 4x.

| Kind | Radius | Up from its place | Down |
|---|---|---|---|
| thin / norm / fat | 152 / 303 / 607 | | |
| short / med / tall | | 484 / 969 / 1453 | 175 / 351 / 526 |
| fat 2x / fat 4x | 607 | 2907 / 5813 | 1053 / 2106 |
| weak / med / strong | 217 | 1335 (particles) / 1453 / 1453 | 422 / 526 / 526 |
| vertical tall: one streak | 100 (its thickness) | about 1054 | about 250 |

Sizes are of the model's meshes, before the prop's scale. LIKELY (75 %) that the wind is about as wide and
high as the column one sees.

All 289 map files, props that stand upright:

| Map | Map file | Columns | The wiki |
|---|---|---|---|
| Dragon's Stand | 1262310 | 35 | lists updrafts there |
| Lost Precipice | 1256064 | 21 | lists them: while the hall is claimed, or for a time after a jump pad |
| Verdant Brink | 969663 | 5 | lists updrafts there |
| Bloodstone Fen | 1472635 | 3 | lists updrafts there |
| The Key of Ahdashim | 2157962 | 1 | names updrafts at the corners of a boss's platform |
| Gilded Hollow | 1255378 | 1 | not named there |
| a fractal, map 1384 | 2333932 | 1 | not looked up |

One of the 35 has no path in the list (958678). It is made like "vertical tall" and stands beside a strong
one: LIKELY (85 %) one of them.

Not counted: five columns in the fractal of map 1500 that lean 38 to 63 degrees, one on its head in map 1040, and the
updraft generator (3124741), a machine, in two maps. LIKELY (80 %) that they are there for their looks.

PROVEN that this is not all: the wiki lists updrafts in Auric Basin, Tangled Depths, Ember Bay, Draconis Mons,
Siren's Landing, Bitterfrost Frontier, Skywatch Archipelago, Shipwreck Strand and more. Their map files have
no such model. The folder `Gw2.Common.Effect.Gliding` has four effects with these models that nothing in the
archive points at: LIKELY (85 %) the server puts those down.

## 3. Searched, and nothing there

So that nobody has to look again:

- **Content objects.** No type for a wind tunnel. No gadget, skill or location is named for one; names stored
  as codes were tried with 180,048 guesses (7 hits, 3.5 expected by chance).
- **Sound areas.** The updraft loops (1188339 to 1188341) are in the scripts 1188380 and 1188907, which no
  sound source on any map uses. The loop 3121563 of the generator is in 37 sources: 35 small ones in three copies of The
  Wizard's Tower, 2 in Leyspring Hollows. LIKELY (85 %) glowing orbs, no updrafts.
- **Other models.** No model without a name that maps place shares the columns' textures and is a column,
  except 958678.
- **The Crystal Desert.** Crystal Oasis and Desert Highlands have no such model, and the wiki does not
  list updrafts there. Its list is marked as not complete.

## 4. What Castlemist does

`updrafts_of` takes the columns from a loaded map, `GliderWind` applies the rule of chapter 1. Numbers that
are **guesses**: push 100 a step, top speed 500, pull 10 (more than 15 would
keep a glider that leans back inside for good). 500 is how fast the slow streaks that all tall
columns share rise (345 to 500). With them a glider that leans back rises 495 to 500 inches a second.

Checked in the Map window (`GW2_MAPWIN_GLIDE`), height over the map's zero:

| Map | Start | After | |
|---|---|---|---|
| Dragon's Stand, a fat 2x column | 3500 | 8420 in 10 s | 3000 inches beside it: 2870 after 6 s |
| Verdant Brink | 10800 | 12499 in 4 s | out of the column after that, and down again |
| Bloodstone Fen | 1500 | 3368 in 4 s | the same |
| Lost Precipice | 600 | 4276 in 8 s | two columns, one over the other |

An updraft that the server turns on only for an event is always on here. The mastery is not asked for.

OPEN: the true strength. A recording of the height of a glider in one updraft would settle it.

## 5. Ley lines

The same list has 33 models named "Leylineglidingstream...": 328 of them stand in 15 map files. In the game
they are wind tunnels too (PROVEN for the rule, LIKELY 90 % for these models). Which way each blows is not
known: the server says so. Castlemist does not use them.
