---
id: gw2-proofs-sound
type: research
title: "Sound: what the numbers mean and what the game does with them (2026-12-29)"
topics:
  - audio
  - terrain-world
confidence: medium
validation: partially-validated
provenance:
  - Static reading of the game program Gw2-64.exe, build of 2026-12-17 (never run, never changed)
  - Retail Gw2.dat of 2026-12-22, every sound script (21,201 files, 133,494 sounds), the audio settings (file 184774), all 32 content packs
implementation:
  - src/world/map_sound_set.cpp
  - include/castlemist/world/sound_curves.h
  - src/exportgltf/map_sound_export.cpp
  - src/media/loop_mixer.cpp
  - src/ui/shell_audio_rows.cpp
  - tests/test_world_map_sound_set.cpp
samples:
  - fileId:184774
  - fileId:13211
  - fileId:1007316
  - fileId:989559
  - fileId:87633
  - fileId:191000
---

# Sound: what the numbers mean and what the game does with them (2026-12-29)

This note takes the sound items that were marked UNPROVEN and says what the evidence allows. It
uses the words of [gw2-proofs.md](gw2-proofs.md):

- **PROVEN**: read in the program, or a count over the whole archive that chance cannot give.
- **WRONG**: we had it wrong; the line says what is right.
- **LIKELY**: the evidence points one way, but a step is missing.
- **OPEN**: not settled. The line says why and what would settle it.

Addresses are those of the program of 2026-12-17 without its base (0x140000000).

## Summary

| Item | Verdict | Evidence in one line |
|---|---|---|
| Volume numbers are straight factors | PROVEN | each part is held to 0..1, all are multiplied, the result is held to 0..1 (a2cd50, a2bfe0) |
| A stored volume of 0 is silent | WRONG (ours played it at full) | nothing turns a 0 into 1; 241 sounds have a top volume of 0 |
| Pitch is a rate, 1 = as recorded | PROVEN | clamped to 0.25..4 and given to the player as a rate (a2c870) |
| Several pitches add up, they do not multiply | PROVEN | (p1-1)+(p2-1)+(p3-1)+1, then times the category's (a2c870) |
| Random volume and pitch | PROVEN | drawn at the start, with a bias; drawn again after the stored seconds (a0bff0, a0d040) |
| The bias byte 0..4 | PROVEN | even, low, middle, high, both ends (a0be30) |
| Loudness by distance: offset and scale | PROVEN | metres = offset + scale x point; the value goes through its own offset and scale (a0b7e0) |
| Quieter beside and behind the camera | PROVEN (we left it out) | a second curve by angle, down to 0.5 to 0.75 (a2cb20) |
| Past the last point the sound is silent | WRONG | the last value is held; most curves end in 0, `voiceloud` does not |
| When the category's curve counts | WRONG (we went by "has a curve") | flag bits choose, not the curve (0x20, 0x800) |
| "Plays again" needs a flag, and runs from the start of a play | PROVEN (ours waited from the end) | flags 4 and 8, `repeatTimeFrom` (a4e400) |
| `channelMax` limits how many play at once | WRONG for most | it only counts with flag 0x4000: 1,055 of 133,494 sounds |
| Sound area shape, priority, fading | PROVEN | sorted by priority, each takes its weight of what is left (ca3ce0) |
| Areas in the map chunk `audi` | PROVEN unused | 0 on all maps; the real ones are 42,671 objects of content type 106 |
| Map object slots 56 and 64 | PROVEN | above water and under water; one function hands them to the two players (11b3110) |
| Map object slot 72 | OPEN | not read where the other two are |
| Day and night change | PROVEN | sounds fade by the hour of the day, no switch (4,456 sounds) |
| Weather words `rnrklt`, `rnrkhd` | PROVEN silent | in no script, no content pack and not in the program |
| Which music wins | PROVEN | highest priority; on a tie the newest |
| "~" matches with the full map name | LIKELY | 55 lists fit one map name each; random letters fit 0 of 400 |
| What starts that music in the game | OPEN | nothing in the files does; see the owner table |
| Repeating echo (`echo*` numbers) | PROVEN never played | nothing in the program ever makes that effect |
| Occlusion with several materials | PROVEN | materials do not count at all, only "ray hit something" (a3cbd0..a3cf70) |
| Ground is dirt everywhere | WRONG | every map chunk names a sound code per ground texture; 1,994 of 2,001 map pairs agree on a texture's code |
| A marker's cue names a handler, else a sound | PROVEN | 195,889 of 195,891 cues do, in the script or one it uses |
| A marker's `type` | PROVEN | 0 fires at its time, 1 runs while the clip plays (a37ea0) |
| Order and units of script commands | PROVEN for the ones listed | read in the handlers; the program's own error texts name them |
| Ground codes without a footstep | PROVEN | the footstep script swaps them for a code that has one |

## 1. Volume and pitch

### 1.1 Volume: PROVEN, a straight factor

The volume a sound plays at (a2bfe0) is

`category x script x volumeB x volumeA x sound x focus x override`

`volumeA`, `volumeB` and the sound's own volume are each held to 0..1 when they are read (a2cd50);
the product is held to 0..1 once more. Then the fade in and out is applied. No part is in dB; dB is
only used to print a debug line.

| Part | What it is |
|---|---|
| category | the player's sliders (group x master) x the active snapshot x two ducking factors (a20110) |
| script | the emitter's volume x the file's `volume` x what `SetScriptVolume` set (a35440) |
| volumeA | loudness by distance (chapter 2) |
| volumeB | a second curve: by angle on 48,224 sounds, by the hour on 4,456 |
| sound | the sound's own `volume` |

So a sound volume above 1 (219 sounds) plays as 1. The file's `volume` has no such limit: above 1 it
makes the sound carry further.

Two places do use dB: the areas of content type 106, and the volume argument of the script
commands (chapter 5).

### 1.2 A stored 0: ours was WRONG

We read a volume of 0 as "not set" and played it at 1. The program does no such thing. 0 is
silent. 241 sounds of 133,494 have a top volume of 0.

### 1.3 Pitch: PROVEN, a rate

a2c870 adds the pitches up: `(sound-1) + (per play-1) + (script-1) + 1`, clamps the result to
0.25..4 and multiplies it with the category's pitch. 2 is twice as fast and an octave up.
Semitones only exist in script code (`PlayMetaSoundEx`) and for instruments: rate = 2^(n/12) (a0c9b0).

### 1.4 Random ranges: PROVEN

104,993 volumes and 106,465 pitches are random. The value is drawn when the sound starts. When the
`time` range is not 0..0, a new value is drawn after that many seconds and the sound glides to it
(24,288 volumes, 18,242 pitches). So `time` is "seconds until the next draw".

The bias byte shapes the draw (a0be30):

| Bias | Draw |
|---:|---|
| 0 | even |
| 1 | mostly near the minimum |
| 2 | mostly near the middle |
| 3 | mostly near the maximum |
| 4 | mostly near both ends |

`volumeMS` and `pitchMS` are 0 in every sound.

## 2. Loudness by distance

### 2.1 The curve: PROVEN

a0b7e0 reads a curve as

- metres = `inputOffset` + `inputScale` x point offset
- loudness = `outputOffset` + `outputScale` x point value

with straight lines between the points. Before the first point the first value is held, after the
last point the last one. 224 sounds and one category (`voiceloud`) use the output pair.

`inputType`: 0 seconds since the start, 1 distance in metres, 2 angle to the camera, 3 a script
property, 4 a global property, 5 a callback (5 uses or fewer).

The angle (a2cb20) is `180 x (1 - cos) / 2`, with cos taken between the camera's view and the
direction of the sound: 0 straight ahead, 90 beside, 180 behind. Most categories use it for `volumeB`:
full up to 11, then down to 0.5 to 0.75 at 45, which is 60 real degrees off the middle. So a sound
you do not look at is 2.5 to 6 dB quieter. Ours left this out; the map view has it now.

A sound's reach is its last point, if the value there is 0.05 or less; else it has no end. A sound
is stopped for distance only past 1.1 times that reach and when its volume is 0.001 or less.
Flag 0x100000 takes a sound out of that rule.

### 2.2 Own curve or the category's: PROVEN, flags decide

| Flag | The sound's own ... counts |
|---|---|
| 0x20 | every curve |
| 0x100 | low-pass |
| 0x200 | 3D pan |
| 0x400 | 3D spread |
| 0x800 | volumeA (distance) |
| 0x1000 | volumeB |
| 0x2000 | reverb |
| 0x20000 | high-pass |

Without the flag the category's curve counts. We looked at "does the sound have a curve". The two
agree on almost all sounds: 79,404 have the flag and a curve. 6 have a curve without the flag, and
95 have the flag and one constant volume: those do not get quieter with distance.

More flags that decide how a sound plays:

| Flag | Meaning |
|---|---|
| 0x1 | plays when its script is started |
| 0x4 | plays again by itself, `repeatTime` seconds after the last play |
| 0x8 | ... for ever; else `repeatCount` times |
| 0x10 | a loop that never ends; else a loop runs `loopCount` times |
| 0x4000 | `channelMax` counts: when more play, the oldest stops |
| 0x8000 | no occlusion |
| 0x10000 | the distance is divided by the scale the model is placed with ([gw2-sound-areas.md](gw2-sound-areas.md) §6) |
| 0x100000 | not cut for distance |

`repeatTimeFrom` 0 counts from the start of a play (3,369 of the 3,852 repeating sounds with a time),
1 from its end. Our map view always waited from the end, so birds and drips came too seldom.
`initialDelay` is the wait before the start, `playLength` the time after which the sound is stopped,
with its fade out inside that time.

### 2.3 The categories' curves

Most share one shape: 0 → 1, 0.15 → 0.631, 0.42 → 0.237, 0.84 → 0.056, 1 → 0. That is 0, -4,
-12.5 and -25 dB. In metres (start, length):

| Category | Metres | Category | Metres |
|---|---|---|---|
| boss | 5, 180 | proparch | 5, 200 |
| propmed | 1, 100 | propsmall | 1, 50 |
| ambient | 0, 100 (own shape) | voice | 0, 95 |
| cmbtchar | 3, 65 | cmbtarea | 5, 65 |
| bodyfalls | 5, 55 | foley, footstepscrt | 0, 38 |
| footsteps | 0, 28.5 | instrument | 0, 35 |
| voicegut | 0, 59.4 | voiceloud | 0, 55 (ends at 0.708) |
| regionnotify | 0, 3000 | ui, music, cinematics, voicecinema | no falloff |

The distance is measured from the player's character; left and right follow the camera. The values
are renewed every 20 ms.

## 3. Areas, day and night, weather, music

### 3.1 Which sounds a map plays: slots 56 and 64 PROVEN, 72 OPEN

11b3110 takes the map object and starts the map's sound. It hands the script in slot 56 to the
ambience above water and the one in slot 64 to the ambience under water. It also loads the pairs
of weather word and script (type 266), the prop scripts (type 108) and the map's named helper
scripts (type 204: `ambientmusic`, `combatmusic`, `eventmusic`, `bossmusic` ...).

Slot 72 is not touched there. The functions that fetch the map object directly do not read it
either. What would settle it: the function that does read it.

### 3.2 Areas: PROVEN

The regions of the map chunk `audi` (with `overrideMode`) are empty on every map. The areas the
game uses are 42,671 objects of content type 106. All of their fields, their shapes and which map
they are on: [gw2-sound-areas.md](gw2-sound-areas.md). The Map Window reads them.

How they mix (ca3ce0):

1. Weight 1 inside the shape, a straight line down to 0 across the fade distance outside it.
2. Sorted by priority, highest first.
3. Each takes its weight times **what is left**. A full-weight area leaves nothing.
4. What remains goes to the map's own ambience. Indoors that and the areas' outside scripts are turned
   down.

Only areas that cover others (7,417) do this. The other half is simply added.

So no area switches off another one hard; the higher one covers the lower one, softly at the edge.

### 3.3 Day and night: PROVEN, a fade by the hour

The program gives sounds a global number `timeofday`, in hours. 4,456 sounds in 418 scripts use it
as their second volume curve. In scripts 87633 and 79241 the day insects are 0 until 5:00, full from
6:00 to 20:00 and 0 again at 21:00; the night ones are the mirror of that. There is no moment where
one set stops and the other starts.

We picked by the name's ending (`day`, `ngt`). Where a sound has the curve, the map view now takes
its value at noon or at midnight. Some birds of the `dsk` and `dwn` sets are heard at noon too
(about 0.6 of full), so they are no longer left out.

### 3.4 Weather words: PROVEN silent for `rnrklt` and `rnrkhd`

A weather word starts the script its type 266 object names; a word without one starts nothing. The
two words are in none of the 21,201 scripts, in none of the 32 content packs and not in the
program. So today's game plays nothing for them. That they once meant light and heavy rain of some
kind is a guess from the letters.

### 3.5 Music

**Who wins: PROVEN.** `PlayMusic(list, priority)` puts a list in a queue; the highest priority
plays, on a tie the newest. Script 1007316 (`automusic`) looks every 3 seconds and picks the
property `daymusic` or `nightmusic` by `isdaylight`. Combat music (989559) comes in with priority 1.

**The "~" matches.** Of the 403 ambient and night lists without a direct cue:

| Match | Lists | Verdict |
|---|---:|---|
| the list's name fits one whole map name (two words) | 55 | LIKELY, strong |
| it fits one word of a name | most of the rest | LIKELY, weak |
| it fits nothing | 69 | OPEN |

For the 55: none fits two maps. Random letters of the same length fit 0 of 400. The music's file
number also lies close to the map's: 43 of 55 are among the nearest 5% (chance would give 3). As a
group they are right; one single pair can still be wrong. A check against the lists whose map is
known gave 3 right and 9 other; 8 of those 9 are guild halls, where the player picks the music.

**What starts them: OPEN.** `daymusic` is stored by only 14 scripts and named nowhere in the
program. For the other maps the files hold no start. The likely source is the server.

## 4. Echo, occlusion, ground

### 4.1 The repeating echo: PROVEN never played

The environment has four `echo*` numbers. The program has an effect type for them (`ENV_ECHO`,
0x81). But the place where that effect is kept (26a8f28) is only read and set to 0. No code ever
creates one. The four numbers do nothing.

A different echo does exist: a named preset `wecho01` that four scripts switch on (1492469, 1726211,
2137887, 3803243; 1492468 turns it off). Corrected 2026-12-30: this preset and eight other sound filters stand in file
**968318**, a small text. What each does, and the scripts for "old film" and "hologram":
[gw2-engine-agents.md](gw2-engine-agents.md), section 9.

### 4.2 Occlusion: PROVEN, no materials

The game sends one ray at a time per sound, only for sounds 3 to 250 m away, each time with another
small offset (a3cbd0, a3fd80). It counts hits in a row, at most 4; one miss sets the count to 0.
While the count is full, the sound is muffled (a3bed0). With t from 0 at 3 m to 1 at 250 m:

- ear and sound in the same place: 0.3 + 0.5 t
- in different places: 0.75 + 0.2 t
- plus a share for the difference in height; never above 1

A water or level surface between the two adds up to 0.95. The amount glides over 0.2 s.

No material is read anywhere on this path. Two walls block as much as one, and wood as much as
stone. The material numbers are used for the echo rays only. Flag 0x8000 takes a sound out.

### 4.3 Ground: "dirt everywhere" is WRONG

The map chunk `surf` has a list `attributeData` with a `Sound` code per entry. The terrain chunk
`trn` has `surfaceIndexArray`: 4 bytes per terrain chunk, one per ground texture, pointing into
that list. On map 191000 a typical chunk says grass, stone, sand, rock. `terrainArray` paints
exceptions on a 32 x 32 grid per chunk. Only when no ground is known the game takes `drt`.

**The count.** 60 maps drawn at random, 65,578 texture layers with a code. If entry k of
`surfaceIndexArray` is the sound of texture k, one ground texture must have one code. Inside a map
that holds for 1,033 of 1,035 textures; between two maps for 1,994 of 2,001 pairs. With the four
codes of each chunk shuffled: 171 of 1,035 and 43 of 91. So: PROVEN. Most common are `rck` (27%),
`snd` (20%), `drt` (17%) and `grs` (17%).

**What the echo work should change** (branch of the ray echo, note `gw2-sound-echo.md`):

- "Terrain counts as dirt": take the code of the strongest texture at the spot, from `surf` + `trn`,
  with the painted exceptions on top; dirt only where there is none (value 65535).
- `ENV_ECHO`: leave it out and say so. The game never makes it.
- Occlusion: if it is added, use the rule of 4.2. One ray per sound, no material.

## 5. Script commands

### 5.1 The two readings in the viewer: PROVEN

An animation's marker holds a cue. We show the handler of that name, else the sound of that name.
The program looks in that order, then in the scripts this one uses. The count agrees: of 195,891 cues,
195,889 name a handler or a sound there (the other 2 are `swooshbow01`).

`type` was unknown (a37ea0): 0 fires when the clip passes `time` (172,308 markers). 1 (23,583) is
started once and kept while the clip plays; its time is not looked at.

### 5.2 Arguments

| Command | Arguments, in order | Units |
|---|---|---|
| `PlayMusic`, `AuditionMusic` | list, priority | 0 lowest to 4 highest |
| `SetScriptVolume` | volume, time | dB, seconds |
| `SetScriptPitch` | pitch, time | semitones (PROVEN: `a18090` turns the number into 2^(x/12)), seconds |
| `SetCategoryDistanceDuck` | category, near distance, far distance, volume at the near one, at the far one | metres, dB (never above 0) |
| `SetCategoryDistanceDuckEaseTime` | category, ease in, ease out | seconds, above 0 |
| `SetCategoryDuckType` | category, `min` / `average` / `multiply` | how several ducks join; `multiply` is the start value. How ducking sounds: [gw2-engine-sound.md](gw2-engine-sound.md) §4 |
| `SetCategoryPitchScale` | category, pitch, time | rate, seconds |
| `PlayInstrument` | instrument, note, volume | note 0 to 255, straight factor |
| `PlayRandomInstrument` | instrument, volume | straight factor |
| `SetRandomInstrumentSeed` | instrument, seed | |
| `SetInstrumentSystemTempo` | beats a minute, notes in a bar, note value | a pulse is 240000 x notes / (value x beats) ms |
| `SetGlobalCue` | script id, cue, time | seconds |
| `SetMetaSoundOptionLoopCue` | sound, cue, time | seconds |
| `SetDspPresetParam` | preset, parameter, value, time | seconds |
| `EnableDspPreset` | preset, number | |
| `RegisterMemoryPool` | pool, size | |
| `SetCategoryMemoryPool` | category, pool | |
| `TableSet`, `ArraySet` | table, key, value; array, place, value | |
| `TableGet`, `ArrayGet` | table, key; array, place | |

The error texts of the program name the duck's arguments: "min dist", "max dist", "ease in", "ease
out". The amount between the two distances goes in a straight line **in dB**.

Instruments: the note picks the file whose `noteMin`..`noteMax` holds it; the rate is
2^((note - `noteBase`)/12).

## 6. Ground codes without a footstep: PROVEN

**Added 2026-12-30:** a character gets only 19 of the codes. `rck`, `mtg`, `gla`, `brd`, `wed`, `clo`, `wdt`, `lvs` and
`none` turn into `drt` before the script sees them, so of the table below only `stn`, `lav` and `pud` matter for
characters ([gw2-engine-character-effects.md](gw2-engine-character-effects.md)).

27 codes exist, 13 have footstep sounds of their own. The function `fgetterrain` in the footstep
script 13211 swaps the others before it looks for a sound:

| Code | Played as |
|---|---|
| none, empty | drt |
| mtg, gla | mth |
| brd, stn, lav | rck |
| wed | grs |
| clo | snd |
| pud | wtr |
| wdt | wds (jumps) |

`jad` and `cla` are named in no script. A player's step on them finds no sound; creatures fall back
to dirt.

## The owner can settle these

| Do this in the game | What it means |
|---|---|
| Stand still in a map whose music is marked "~" for 5 minutes, music slider up, not in combat | the listed track plays: the match is right. Another one plays: note the map and we drop the match |
| Stand at dawn (about 5:00 game time) in a quiet outdoor place | birds and crickets are heard together: the fade by the hour is right |
| Stand 10 m from a loud fountain, look at it, then turn your back | clearly quieter behind you (about 4 dB): the angle curve is right |
| Walk behind a thin wooden wall, then behind a thick stone one, near a loud fountain | equally dull: materials do not count, as read |

## New items

| Item | Why it is open |
|---|---|
| Sounds with no falloff in the export | they get `rangeFrom` "flat" and no range; the Unity importer still gives them 3 to 25 m |
| Sound areas (type 106) in the Unity export | the map view has them; what the export needs: [gw2-sound-areas.md](gw2-sound-areas.md) §8 |
| Map object slot 72 | no reader found |
| `wecho1` and the other named effect presets | their numbers are in neither the program, the settings nor the packs searched |
