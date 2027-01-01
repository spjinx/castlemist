---
id: gw2-sound-areas
type: research
title: "Sound areas: the shapes on a map that decide what you hear where (2026-12-29)"
topics:
  - audio
  - terrain-world
confidence: high
validation: partially-validated
provenance:
  - Static reading of the game program Gw2-64.exe, build of 2026-12-17 (never run, never changed)
  - Retail Gw2.dat of 2026-12-22, all 32 content packs (42,671 objects of type 106, 42,671 of type 257)
implementation:
  - include/castlemist/world/sound_areas.h
  - src/world/sound_areas.cpp
  - src/world/map_sound_set.cpp
  - src/ui/map_window_sounds.cpp
  - tests/test_world_sound_areas.cpp
  - tests/test_world_map_sound_set_dat.cpp
samples:
  - fileId:192711
  - fileId:191000
  - fileId:3414888
  - fileId:2004704
---

# Sound areas: the shapes on a map that decide what you hear where (2026-12-29)

The game cuts a map into areas for sound: this wood, that cave, this market. They are content objects of
type 106 ("Ambient Sound"). There are two kinds.

- A **region** (15,413) gives a place its background sound.
- A **source** (27,258) is one sound with a shape: a river, a waterfall, a crowd. You hear it from the
  nearest point of the shape.

Words: **PROVEN** = read in the program, or a count that chance cannot give. **LIKELY** = one good sign.
**OPEN** = not settled. Numbers like ca3ce0 are places in the program (add 0x140000000).

At map load 11b3060 walks over the areas and gives each to 11b3330, which reads the fields below. No
pointer of an area leaves its pack. Its shape and its settings often lie in the bytes of the type 257
object behind it (up to 8,096 bytes on), so they must be read by place, not by object.

## 1. The object (type 106)

| Field | Meaning | Verdict |
|---|---|---|
| +0x14 | number: events switch the area by it | PROVEN |
| +0x18 | name, stored as a hash. 699 names are known (for example `Waterfall Wall 01`) | PROVEN |
| +0x28 | 0 source, 1 region | PROVEN |
| +0x2c | 1: heard with the ear under water too. 0: silent there (6,956 areas have 1) | PROVEN |
| +0x30 | 1: off when the map loads (1,535 sources, 1,268 regions). An event turns it on | PROVEN |
| +0x38 | the place (type 257) | PROVEN |
| +0x40 | the settings of its kind, below | PROVEN |
| +0x48 | volume in dB, never above 0. Loudness = 10^(dB / 20) | PROVEN |
| +0x60 | how much it is muffled, 0 to 1 (low-pass; about 2,500 areas) | PROVEN |
| +0x64 | the same for a second filter (about 1,300) | LIKELY high-pass |

**A source's settings:** +0x00 the sound script, +0x10 a number that only widens the box in which the game
looks for it. 74 have no script.

**A region's settings:**

| Field | Meaning | Verdict |
|---|---|---|
| +0x00 | the outside script | PROVEN |
| +0x08 | a file, on 165 regions. The loader does not read it | OPEN |
| +0x10 | the inside script (469 regions) | PROVEN |
| +0x18 | what is left of the outside sound indoors, 0 to 1. 0 on nearly all, 0.35 on 209 | PROVEN |
| +0x1c | how far past the edge it is still heard, in map units (mostly 100, 500 or 1000) | PROVEN |
| +0x20 | a height difference is divided by this | PROVEN |
| +0x24 | priority, -3 to 50, 0 on 10,982 | PROVEN |
| +0x28 | 1: covers others (7,417). 0: is only added (7,996) | PROVEN |
| +0x30, +0x38 | more scripts: each 0x28 bytes, script +0x10, dB +0x18, filters +0x1c and +0x20 | PROVEN |

## 2. The shape (type 257): PROVEN

+0x40 is the kind, +0x48 points to the numbers. Up is -Z.

| Kind | Numbers | Regions | Sources |
|---|---|---:|---:|
| 0 cylinder | x, y, z, +0x10 height, +0x14 radius | 775 | 3,105 |
| 2 point | x, y, z | 6 | 3,092 |
| 3 prism | +0x00 corners (x, y), +0x08 how many, +0x14 top z, +0x18 bottom z | 12,493 | 10,403 |
| 4 sphere | x, y, z, +0x10 radius | 2,139 | 5,846 |
| 5 tube | +0x00 bit 0: closed, +0x08 points (x, y, z, radius), +0x10 how many | 0 | 4,812 |

- A prism has 3 to 981 corners, mostly 4. A point is inside when the outline winds around it.
- A cylinder's height is counted half up and half down from its point. Only for "is the ear inside a
  source" it is counted all the way up from it (cd0de0). The game does both; so do we.
- A tube is as thick between two points as a straight line between their radii (9c94f0).
- A region that is only a point has no room and is never heard.

## 3. What is heard: PROVEN

**One region alone** (cd08f0, cd0f30, cd13b0, cd1960). Take the way from the ear to the nearest point of
the shape, with the height part divided by +0x20. Inside, the share is 1. Outside it falls in a straight
line to 0 at the fade distance.

**Several regions** (ca6270, ca3180, ca3ce0):

1. Those that only add play at their own share. They take nothing from others.
2. Those that cover are sorted by priority, highest first. Each takes its share **of what is left**. One
   you stand in takes all of it.
3. The map's own background sound gets the rest.
4. A region that is off, or that is silent under water while the ear is there, covers nothing.
5. **Indoors** the outside sounds of the covering regions and the map's own sound are turned down to +0x18
   of the first region that has an inside script. Without one, nothing changes indoors.

On equal priority the one the game updated later goes first. That order is not in the files. We take the
order of the numbers (+0x14).

**An older note was WRONG here.** The inside script is not only for an ear that is inside. It always plays
at the region's share. Being indoors only turns the *outside* sounds down.

**Indoors** (c43f90) means: in one of the shapes of the map chunk `area` that has flag 2 not set, with 10
units to spare above and below. Shapes of the volume kind never count.

**Smooth borders** (ccf850). No level jumps. Each follows its goal like a spring that does not swing over,
with 0.5 seconds as its time. All of a region's scripts do this.

**Sources.** The sound comes from the shape's nearest point. Inside the shape it is right at the ear. Its
script's own curves then make it quieter with the distance, as for any other sound.

**Day and night.** An area has no field for it. Its script has it (section 4), and single sounds are faded by
the hour ([gw2-proofs-sound.md](gw2-proofs-sound.md) §3.3).

**Echo.** An area names no echo, but its script can turn one on. 597 regions in 143 map
folders do, on 48 of the map files the Map Window can open (28 of them on file 2004704, map id 1288).
`cavea` is in 8 scripts, `outdoors` in 2, `canyon`, `dome` and `nayos` in 1 each. 8 of these 13 scripts
play nothing themselves: the area is there for the echo.

## 4. What a script plays once it is started: PROVEN

An area only starts its scripts. What sounds then is up to the script (a31140): first the scripts it uses
are started the same way, then every **handler with flag 1** runs, then every **sound with flag 1** plays.
All other sounds wait for a program to call them.

Most area scripts have such a program. `todmanager` (243 region scripts), `periodmanage` (202),
`autoambience` (465) and others look every few seconds what part of the day it is and start the set for it.
A program like `repeat` waits 10 to 15 seconds, plays one call of its row, and waits again.

The part of the day comes from one script, 980005. It works it out from the hour the program gives:

| Hour | `periodofday` |
|---|---|
| 5 to 6 | `dwn` |
| 6 to 12 | `mrn` |
| 12 to 20 | `aft` |
| 20 to 21 | `dsk` |
| 21 to 5 | `ngt` |

`isdaylight` is 1 from 5:30 to 20:30.

So the names of the sounds are not needed to tell day from night, and it matters: script 1007075 holds a row
of calls for each part of the day (`repeatmrn`, `repeataft` ...). By their names all rows would play at once.
The program plays one call of one row, every 10 to 15 seconds.

We run these programs (`run_sound_script`) for two minutes, four times over, at noon and at midnight. What
loops is taken as it starts. What comes back gets the pace that was counted.

| Scripts | Files | Play nothing by themselves |
|---|---:|---:|
| of regions | 2,031 | 446: 257 hold no sound (154 of them can start music), 122 have nothing marked, 38 play one sound at the start only |
| of sources | 1,435 | 442: 330 have nothing marked. They wait for an event |

**Music.** 163 of the silent region scripts hold a program that calls `PlayMusic`. So at least part of the
map music comes from the areas: LIKELY. We do not play it.

## 5. Which map an area is on: PROVEN

Each area lies in a folder, and one of the folders above it is the map's (domain 7, for example
`Gw2.World.Tyria.<region>.<map>`). A map object (type 45) has the code of that folder at **+0xd8**.

- 1,172 of the 1,216 map objects with such a code name a folder that exists. No two folders share a code.
- 1,031 map folders have areas. Map objects name 1,023 of them, with 42,396 of the 42,671 areas.
- 268 of the 289 map files have areas.
- The check: the areas lie on the ground of the map they are given to (Queensdale 39 of 40, Lion's Arch 123 of 128,
  Lowland Shore 574 of 577; the few others start just past its edge).

One map file can serve several maps: the open one and the ones of a story. Each has areas of its own. We
take the open map's (+0x2c is 5), and the lowest map id (+0x28) of those. Without an open one we take the
map with the most areas. That choice is ours, not the game's: the game knows which map you entered.

Queensdale (file 192711) names no background sound of its own. Its 40 areas are all there is.

## 6. A sound that reaches further on a large thing: PROVEN

Sound flag 0x10000 divides the distance by the size of the thing (a2ca5a; never less than 0.001). The size
is 1 until something sets it (a39250, the script function `SetSize`). For a model on the map it is set to
the **scale the model is placed with**: the longest row of its matrix (d27b90, d27510, bb0e00). It is not
the size of the model itself. The prop scripts of type 108 go the same way. Area sounds keep 1.

So a torch placed twice as large is heard twice as far. The Map Window does this now.

## 7. What the Map Window does, and what it does not

It does all of sections 3, 4 and 6, ten times a second. That takes about 0.01 ms, on the
map with the most areas too.

- Up to 24 region sounds and 8 source sounds play at once, the loudest and the nearest first. These are our
  limits, beside the 12 for props and 6 for the map's own. By day 6 to 17 region sounds are heard at one
  place on the three maps above, 29 at most.
- Areas that are off at the start stay silent. Events do not run here.
- The two filters (+0x60, +0x64) are not applied: our mixer has none. Those areas sound a bit too bright.
- The map's own script and the scripts of props still go by the sounds' names, not by their programs. On the
  three maps an area covers every piece of ground, so the map's own script is hardly heard now.
- A sound that plays once when you enter an area is left out. Music too.
- The ear is the camera. In the game it can be the character (a switch at +0xaf0, not settled which).

## 8. Left for later: the areas in the Unity export

The export writes the prop sounds and the weather sounds to its sound file. The areas are not in it. It
needs:

- the areas of the exported map in that file: shape, share rule, priority, scripts (the reader is there);
- their sound files copied too, for Lion's Arch several times what is written now;
- a part for the Unity package that does section 3 while you walk: VRChat has no such thing built in. Simple
  audio sources can only do the sources of type point and sphere;
- a choice for the user, as this makes the export larger.

The last two make it a job of its own.

## The owner can settle these

| Do this in the game | What it means |
|---|---|
| Walk out of a cave and stop in its mouth, sound effects up, music off | the change takes about half a second and has no gap: the glide is right |
| Stand still in the same mouth and only turn and zoom the camera, so that it is in and the character is out | the background changes: the ear is the camera. It stays: the ear is the character |
| Stand in a wood of Queensdale by day for a minute, then in the Map Window at the same place | about as many birds: the pace is right |

## Open

| Item | Estimate |
|---|---|
| The file at a region's +0x08 (165 regions) | half a day: find who reads it |
| Whether +0x64 is a high-pass | an hour in the script code |
| The order of two regions with the same priority | cannot be read from the files |
