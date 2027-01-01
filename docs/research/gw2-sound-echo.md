---
id: gw2-sound-echo
type: research
title: "GW2 echo and reverb: what the game's sounds are given, and how a place gets its echo"
topics:
  - audio
  - terrain-world
confidence: high
validation: partially-validated
provenance:
  - retail Gw2.dat of 2026-12-22, all 21,201 sound scripts (gw2dat_cli soundscan)
  - Gw2-64.exe of the same build, read without running it (addresses below are RVAs)
implementation:
  - include/castlemist/extract/echo_settings.h
  - include/castlemist/world/echo_scan.h
  - include/castlemist/media/reverb.h
samples:
  - fileId:184774
  - fileId:831545
  - fileId:1188016
  - fileId:191000
---

# GW2 echo and reverb

The numbers are a real reverb. The game plays its sounds with FMOD Ex and hands these numbers to
FMOD's own reverb (`FMOD_REVERB_PROPERTIES`, the I3DL2 set). Castlemist does not use FMOD: it plays
the same numbers through its own reverb, so it **comes near and is not the same**.

Each line says **PROVEN**, **LIKELY** or **OPEN**.

## In short

- Eleven named echoes are stored in one file, the audio settings script (file 184774). PROVEN.
- Most places have **no stored echo**. The game sends 176 rays out from the listener, sees how far
  they get and what they hit, and makes the echo from that. PROVEN (read in the code).
- A sound script can turn a stored echo on (`reverbOverride`). 39 of 21,201 scripts do. PROVEN.
- How much of a sound goes into the echo depends on its kind (its category) and its distance. PROVEN.
- Material absorption is for the rays: what a wall swallows. PROVEN.
- A buss is a mixing group with a compressor. It has nothing to do with echo. PROVEN.

## The fields

`ReverbData` is in the files since V8. V31 (`ReverbDataV31`), all floats:

| Field | Unit | What it is |
|---|---|---|
| `room`, `roomHF`, `roomLF` | mB | loudness of the echo: all, high tones, low tones (100 mB = 1 dB) |
| `decayTime` | s | how long it rings (until 60 dB down) |
| `decayHFRatio` | x | the same for high tones, against `decayTime` |
| `reflections`, `reflectionsDelay` | mB, s | the first echoes off the walls |
| `reverb`, `reverbDelay` | mB, s | the ringing after them |
| `referenceHF`, `referenceLF` | Hz | what counts as high and as low |
| `diffusion`, `density` | % | how smooth the ringing is |
| `echoDelay`, `echoDecayRatio`, `echoWetMix`, `echoDryMix` | s, x, x, x | a repeating echo, apart from the reverb |

PROVEN, three ways:

- `SetReverb` (0xa14520, `FModDevice.cpp`; the log text is `System::setReverbProperties`) copies
  `room` .. `density` field for field into the FMOD struct.
- The code clamps them to FMOD's ranges (least 0x25a60e0, most 0x25a6130): decay up to 20.1 s, ratio up to
  2, reflections up to 1000 mB and 0.3 s, reverb up to 2000 mB and 0.1 s, 20 to 20000 Hz.
- Its default (0x25a6180) is the I3DL2 "generic" preset. The stored `underwtr` is that preset too, with a
  decay of 1.0 s instead of 1.49 s. The other ten are no known preset.

The four `echo*` fields go to a sound effect of their own (`ENV_ECHO`). Only code that uses and frees
that effect was found, none that makes it, so the game LIKELY does not play the repeating echo.
Castlemist shows the numbers and does not play them.

## The eleven echoes

| Name | room | HF | LF | decay | HF ratio | reflections | delay | reverb | delay | refHF | refLF | diff | dens |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| `dome` | 0 | 0 | 0 | 4.0 | 0.3 | -500 | 0.05 | 0 | 0.04 | 20000 | 250 | 100 | 100 |
| `cavea` | 0 | -500 | -500 | 2.53 | 0.5 | 0 | 0.1 | -100 | 0.1 | 4000 | 100 | 100 | 100 |
| `citya` | -500 | -100 | 0 | 1.0 | 0.83 | -200 | 0.03 | 200 | 0.011 | 5000 | 250 | 100 | 100 |
| `swamp` | -500 | -800 | -100 | 2.13 | 0.21 | 0 | 0.15 | 0 | 0.019 | 3500 | 250 | 100 | 100 |
| `nayos` | 0 | 0 | 0 | 6.66 | 0.5 | 0 | 0 | 0 | 0.04 | 5000 | 250 | 100 | 100 |
| `canyon` | -400 | -500 | -500 | 2.5 | 0.5 | 5 | 0.1 | -500 | 1.0233 | 2500 | 100 | 30 | 20 |
| `foresta` | -300 | -200 | -100 | 0.7 | 0.3 | 0 | 0 | -500 | 0.019 | 4000 | 150 | 100 | 100 |
| `default` | -400 | -100 | 0 | 0.25 | 0.2 | 0 | 0.02 | -100 | 0.011 | 5000 | 100 | 100 | 100 |
| `underwtr` | -1000 | -100 | 0 | 1.0 | 0.83 | -2602 | 0.007 | 200 | 0.011 | 5000 | 250 | 100 | 100 |
| `outdoors` | -1000 | -1000 | -1000 | 0.4 | 0.1 | 0 | 0 | 0 | 0 | 5000 | 250 | 100 | 100 |
| `cinematics` | 0 | -1000 | -500 | 3.0 | 1.0 | 0 | 0 | 0 | 0 | 2000 | 200 | 100 | 100 |

`canyon` stores a `reverbDelay` of 1.0233 s; the clamp makes it 0.1 s.

## How a place gets its echo

Read in `AuReverb.cpp` (update at 0xa24410). PROVEN unless a line says otherwise.

1. Scripts that play and have a `reverbOverride` count first, up to three. Each has a weight (LIKELY its
   volume times its fade).
2. The echo made from the rays gets what is left: 1 less the sum of the weights, and never below 0.
3. The game takes the weighted average of all, clamps it and hands it to FMOD.

So a stored echo is on only while a script that names it plays. No field of a map or an area names an
echo: `area`, `audi` and `env` hold none.

### The rays

176 rays: 16 directions around, 11 heights from 20 degrees below the horizon to 80 above, 200 m long.
They go out a few at a time (step 23 of 176), and an answer older than 5 s is dropped. What a ray hits
has a surface, the surface has a three-letter code, and the code has a material in the settings. A hit on
a surface without a material does not count. Fewer than 15 rays say nothing.

From them: `hit` (the share that hit something), `near` and `far` (hits nearer or farther than 15 m),
`dist` (average metres), `farDist` (average of the far ones, at least 15), `most` (the longest) and the average absorption
`a` (all three tones), `aLF`, `aMF`, `aHF`. With `ramp(x, a, b)` = 0 at a, 1 at b:

```
size           = clamp01(0.5 * (farDist + most) / 100)
closed         = ramp(hit, 0.5, 1.25)
room, LF, HF   = mB(0.95 * (1 - aMF)^2 * closed + 0.3), the same with aLF and aHF
decayTime      = 5.5 * clamp01(size * (1 - a)^2 / 0.95) * hit^2
decayHFRatio   = 0.83
reflections    = mB((1 - aNear) * near)
reflectionsDelay = 0.3 * ramp(dist, 2, 200)
reverb         = 0 mB
reverbDelay    = 0 (the code ramps `size`, which is 0 to 1, between 15 and 100)
referenceHF, referenceLF, diffusion, density = 5000, 250, 100, 100
```

A big place with hard walls rings long, a small or soft one hardly, open land not at all.

### Materials

`material[22]`: three absorptions (low, middle, high tones; 0 = all comes back, 1 = all is swallowed) and
`occlusion`.

| Code | low / mid / high | occl. | Code | low / mid / high | occl. |
|---|---|---|---|---|---|
| `snd` | .60 / .70 / .80 | .70 | `con` | .70 / .80 / .80 | .40 |
| `brd` | .02 / .04 / .08 | .90 | `stn` | .15 / .10 / .05 | .80 |
| `mud` | .70 / .70 / .70 | .50 | `wds` | .15 / .10 / .17 | .80 |
| `pud` | .08 / .15 / .25 | .95 | `grs` | .60 / .80 / .90 | .10 |
| `ice` | .30 / .30 / .30 | .60 | `mts` | .20 / .80 / .60 | .80 |
| `wdh` | .15 / .10 / .07 | .30 | `lvs` | .70 / .80 / .80 | .40 |
| `mth` | .20 / .80 / .60 | .30 | `wat` | .08 / .15 / .25 | .95 |
| `rck` | .20 / .10 / .05 | .80 | `drt` | .25 / .35 / .45 | .70 |
| `crm` | .02 / .05 / .09 | .90 | `lav` | .60 / .60 / .60 | .95 |
| | | | `snw` | .60 / .70 / .80 | .70 |

`sand01`, `dirt01` and `grass01` are there too. The map codes `clo`, `gla`, `mtg`, `wtr`, `wdt`, `wed`,
`wad`, `jad` and `cla` have no material. What a material's `occlusion` does was not traced; LIKELY how much of a sound
the wall holds back. How walls make a sound dull: [gw2-engine-sound.md](gw2-engine-sound.md) §6. That rule uses the distance and the
room; we did not see it read this number.

### Where the surface of a wall is

`havk.collisions[].surfaces` has one number for the whole hull, or one for each triangle. It is the row in
the map's `surf` chunk (`attributeData`), whose `Sound` is the code; 0xFFFF is none. Checked on map 3414888
(1,218 hulls: 1,114 with one number, 104 with one for each triangle), and the numbers stay in range on 191000
and 3399578 too. PROVEN for those.

## How much of a sound goes into it

For each sound that plays (0xa2e8be, then `Channel::setReverbProperties` at 0xa129b3):

```
echo of a sound (mB) = reverbRoom of its category + mB(its own reverb curve * volume)
```

- `reverbRoom` is in the snapshot that is on. In `default`: music, ui, cinematics and wtrmovement -10000
  (none at all); voices and instruments -1000; ambient, boss and bossnoduck -900; props and most fights -800;
  footsteps and foley -700. Some snapshots change a few.
- The curve is the sound's `reverb` (31,555 sounds of 133,494 have one that is not zero) or its
  category's: over the distance in metres, for props from 0.5 near to 1 at 32 m, so a far sound is mostly echo.
- `reverbDirect` is 0 in every category.

## Who turns a stored echo on

39 scripts of all 21,201 (`gw2dat_cli soundscan --dump`, field `echo`):

| Echo | Scripts | Files |
|---|---|---|
| `cinematics` | 12 | 42914, 43714, 44099, 44335, 44451, 44604, 45845, 46366, 46427, 46574, 46693, 48065 |
| `cavea` | 9 | 757835, 842106, 1188016, 1188017, 1450757, 1484641, 1492533, 1632349, 1946011 |
| `foresta` | 6 | 155349, 155457, 155563, 155629, 155670, 965629 |
| `outdoors` | 4 | 831545, 831804, 831850, 2246820 |
| `canyon` | 4 | 1757683, 3706683, 3768485, 3768859 |
| `citya` | 2 | 155427, 155743 |
| `nayos`, `dome` | 1 each | 3186772; 1757684 |

No script names `swamp`, `underwtr` or `default`. (55 scripts turn on a `snapshot`, 43 of them `defaultnovo`.) Two of the scripts are the background sound of a map: 831545 (`outdoors`,
17 map objects, Dry Top 861770) and 1188016 (`cavea`, 14 map objects, the guild halls 2648082). The others are
named by content objects of types 257, 67 and 183. What a type 257 object is stays OPEN, so for those we
do not know where on a map they play.

## Busses

`buss[5]`: `master`, `world`, `combat`, `localcombat`, `nonworld`. Each category plays into one, and
combat and localcombat play into world, world and nonworld into master. Each has a compressor (threshold, attack,
release, gain) that turns a loud group down. No echo field, no effect in any of them.

## What Castlemist does

- **Sound script viewer:** the settings script has an **Echo** tab. Any sound can be played with **Echo** on,
  in the script's own echo or one you pick. The amount is the game's for that kind of sound, heard from the
  middle of its distance curve (our choice: the viewer has no place).
- **Map Window:** with **Sounds** and **Echo** on, the background script's stored echo is used if it has one.
  Else the 176 rays go out from the camera against the map's collision, with the formulas above.
- **The reverb** (`src/media/reverb.cpp`) is our own: first echoes from a delay line, then eight feedback
  lines. Ring time, loudness, tone and delays follow the numbers. It does not use `density`.

Where it differs from the game:

- FMOD's reverb sounds different with the same numbers. We did not compare with a recording of the game.
- Terrain counts as dirt. The map stores a surface for parts of the ground (`terrainArray`); we do not read it.
- A changed place glides our way, not with the game's 0.75 s ramps.
- In the game a wall makes a sound dull ([gw2-engine-sound.md](gw2-engine-sound.md) §6); here it does not. We use only the `default`
  snapshot.

## Open

- What a type 257 content object is, and where on a map it plays its script.
- A material's `occlusion`, and the third number the send is cut by in the code (LIKELY the occlusion).
- Whether anything makes the `ENV_ECHO` effect. (Another echo, `wecho01`, is one of nine sound filters in file 968318 that scripts
  turn on: [gw2-engine-agents.md](gw2-engine-agents.md), section 9.)
