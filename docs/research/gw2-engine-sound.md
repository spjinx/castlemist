---
id: gw2-engine-sound
type: research
title: "The game's sound engine: groups, mixes, ducking, how many sounds play, distance, music, random choice (2026-12-30)"
topics:
  - audio
confidence: high
validation: partially-validated
provenance:
  - Static reading of the game program Gw2-64.exe, build of 2026-12-17 (never run, never changed)
  - Retail Gw2.dat of 2026-12-22, all 21,201 sound scripts and the sound settings 184774
  - Castlemist's own source, for the comparison
implementation:
  - src/media/loop_mixer.cpp
  - src/media/sound_deck.cpp
  - src/world/map_sound_set.cpp
  - src/ui/shell_music.cpp
  - src/extract/sound_mixes.cpp
  - src/world/sound_choice.cpp
  - src/world/sound_walls.cpp
  - src/ui/cinematic_music.cpp
samples:
  - fileId:184774
  - fileId:184692
  - fileId:565022
  - fileId:2270958
  - fileId:1007316
  - fileId:2994149
---

# The game's sound engine (2026-12-30)

What happens between "a script wants a sound" and "you hear it": who sets the volume, who has to wait, what
makes what quieter, and how music goes from one track to the next. Fields of a script are in
[gw2-sound-scripts.md](gw2-sound-scripts.md), commands in [gw2-proofs-sound.md](gw2-proofs-sound.md), echo in
[gw2-sound-echo.md](gw2-sound-echo.md), areas in [gw2-sound-areas.md](gw2-sound-areas.md). The nine sound filters a script can turn on (old film,
hologram): [gw2-engine-agents.md](gw2-engine-agents.md), section 9.

**PROVEN** = read in the program, and checked against the data where there is data. **LIKELY** = one good sign.
**OPEN** = not settled. No label means PROVEN. Numbers like `a207a0` are places in the program (add
0x140000000). Names of the parts are the game's own source file names; other names are ours. Nothing here was
tried in the running game or checked by ear.

## In short

| Question | Answer |
|---|---|
| How are sounds grouped? | 30 kinds ("categories"), each with a slider group, an output and a limit |
| What is a mix? | a "snapshot": a volume and a filter for each kind. 74 are stored; one is on at a time |
| What makes what quieter? | the snapshot, and scripts that duck by distance. Nothing else |
| Voice over music? | a **story** line takes music down 3 dB in 0.25 s, and back up in 1 s. Other lines leave it alone |
| How many sounds at once? | 50 at the best quality setting, 15 at the lowest, and a limit for each kind |
| Who is dropped? | the one with the lowest score: importance × loudness. Loops wait silently and come back |
| Far sounds | silent from 1.1 × the place where their curve falls to 0.05. No Doppler |
| Music | one list at a time. Calm lists have silence between tracks. The newest of equal rank wins |
| Repeats | most sounds deal their files like cards, or never play the same file twice in a row |

**How much was read.** The area has about 1,730 functions with a source name (Engine\Audio 1,413, Map\Audio 91,
the game's own sound files 225, models 1) and 48 without. About 1,350 were read, whole or in their main part.
Not read, or only skimmed: the reverb (54) and the filter effects (87), known from the echo note; the thin layer
to FMOD (103); file formats (16); about 40 functions of the character's own sounds; about 66 of tests and tools.
The 30 or so left over are small helpers.

## 1. The way of a sound

The sound code has its own thread. It makes a step when more than 20 ms have passed (`a07470`), always in this
order (`a07750`): slider groups, kinds, ducking, mix, echo, pools, music, scripts, sounds, joined places.

**Loudness** (`a2bfe0`) is a plain product, kept between 0 and 1, then times the fade:

> own or other person × the starter's volume × the file's and the handler's volume × curve A × curve B ×
> the sound's volume × the script's volume × **the kind's volume**

**The kind's volume** (`a20110`) = mix × slider × ducking × what a script set with `SetCategoryVolume`.

**Pitch** (`a2c870`): the parts are *added* around 1, kept from 0.25 to 4, then times the kind's pitch. A handler's
pitch is in half tones, its volume in dB (`a0c9b0`, `a0b220`).

## 2. Kinds, sliders and outputs

The settings file 184774 has 30 kinds. *Max* is how many may sound at once at the third of five quality steps.
*Rank* is 0 to 4. *Usual* is the volume in the mix `default`.

| Kind | Slider | Output | Max | Rank | Usual |
|---|---|---|---:|---:|---:|
| `ui` | ui | nonworld | 10 | 4 | −9 dB |
| `music` | music | nonworld | 8 | 2 | −7 |
| `cinematics` | effects | nonworld | 20 | 4 | −7 |
| `voicecinema` | voice | nonworld | 6 | 4 | −5 |
| `voice` | voice | world | 6 | 3 | −4 |
| `voiceloud` | voice | world | 3 | 3 | −4 |
| `voicegut` | effects | combat | 5 | 1 | −9 |
| `ambient` | environment | master | 16 | 2 | −3 |
| `propmed`, `proparch`, `propsmall` | environment | world | 12 each | 1 | −3 |
| `foley` | effects | world | 8 | 0 | −11 |
| `footsteps`, `footstepscrt` | effects | world | 6 each | 0 | −11 |
| `bodyfalls` | effects | world | 6 | 3 | −9 |
| `wtrmovement` | effects | world | 8 | 2 | −8 |
| `boss` | effects | world | 24 | 4 | −9 |
| `bossnoduck` | effects | world | 8 | 4 | −6 |
| `bossonhit` | effects | world | 8 | 3 | −9 |
| `regionnotify` | effects | world | 20 | 2 | −3 |
| `instrument` | instrument | world | 30 | 2 | −8 |
| `cmbtarea`, `cmbtchar` | effects | combat | 12 each | 3 | −9 |
| `cmbthitfx` | effects | combat | 12 | 2 | −9 |
| `cmbtproj` | effects | combat | 10 | 3 | −9 |
| `cmbtswsh` | effects | combat | 8 | 0 | −9 |
| `cmbtonhit` | effects | combat | 5 | 1 | −9 |
| `cmbtturret` | effects | combat | 16 | 3 | −9 |
| `localonhit` | effects | localcombat | 5 | 4 | −9 |
| `localplayer` | effects | localcombat | 20 | 4 | −9 |

**Sliders:** master, music, effects, environment, voice, cinematics, ui, instrument. A new player starts with master
at 100 % and the rest at 75 % (`1411b5550`). A slider's value is used as it is: half is half (−6 dB).

**Outputs** each have a compressor. It turns a loud group down by itself, so a big fight does not get louder
without end:

| Output | Goes into | Starts at | Down in | Back in | Then lifted by |
|---|---|---:|---:|---:|---:|
| combat | world | −15.5 dB | 35 ms | 150 ms | 0 |
| localcombat (your own fight sounds) | world | −12 | 35 ms | 150 ms | 1.5 dB |
| world | master | −10 | 100 ms | 150 ms | 3 dB |
| nonworld (music, screen, cutscene) | master | none | | | |

The master output also evens out the level (over 1 s, up to full scale).

## 3. Mixes: fight, water, cutscene, death

A mix gives each kind a volume, a low filter and a high filter. A kind it does not name keeps its value from
`default`. Mixes wait on a list by rank and the highest one is on (`a055a0`). It blends in over the shorter of the
new mix's *in* and the old one's *out* time (`a28dd0`).

The game itself switches 12 (`1411b7ec0`). All volumes here are the full value, to be compared with *Usual* above.

| Mix | When | In / out | What you hear |
|---|---|---|---|
| `combat` | you fight (the exact test: LIKELY your fight state) | 1.5 / 6 s | music up from −7 to −5 dB; props and background lose their bass; other people's fight sounds 4 dB down and duller |
| `underwtr` | the **camera** is below the water | 1.5 / 1.5 s | props −5 dB and dull, background −6 dB but clear, voices −5 dB and dull, fights and bosses dull; **music the same** |
| `underwtrcbt` | both | 1 / 4 s | as under water, props −7 dB and thinner |
| `plyrdowned` | you are down | 3 / 3 s | **music silent**, all dull, background −20 dB |
| `plyrdeath` | you are dead | 3 / 1 s | the world is silent, music stays |
| `deathshroud` | the necromancer's shroud | 1 / 1 s | background silent, steps nearly, bosses −11 dB and dull |
| `cinematics` | a cutscene film | 2 / 4 s | the whole world silent, music −3 dB |
| `cinematicsct` | a cutscene in the scene | 1 / 3 s | fight silent, props −9, background −7, voices −7, music −7 dB |
| `cinemalc` | another cutscene kind | 1 / 5 s | props −18, background −14 dB |
| `cinematicvst` | a vista | 2 / 5 s | fight silent, foley −13, steps −17 dB |
| `loading` | the loading screen | 1 / 4 s | nearly all silent |
| `default` | else | 2 / 2 s | *Usual* |

The other 62 are for scripts (`SetScriptSnapshot`): `boss` (music −5 dB), `bossduck` (music −14), `voiceduck`
(music −14, most others −8 to −15), `blackout`, `jumpscare`, `charrconcert` and so on. 43 of the 74 change the
music. No mix changes an output.

**The filters' numbers.** A low filter of *x* cuts above −8000 · log10(*x*) Hz: 0.3 is 4,200 Hz, 0.5 is 2,400,
0.6 is 1,800. A high filter of *x* cuts below −8000 · log10(1 − *x*) Hz: 0.085 is 310 Hz, 0.15 is 565. Several on one
sound join as 1 − (1 − a)(1 − b).

## 4. Ducking

Ducking = one sound makes others quieter while it plays. In this game **only a script can do it** (`a387b0`), with
`SetCategoryDistanceDuck(kind, near, far, dB near, dB far)`:

- The distance is from you to the script. Nearer than *near* gives the first dB value, farther than *far* the second,
  in between a straight line in dB (`a32f70`). It is never above 0.
- It comes in and goes out over the *ease* times: 2 s each unless the script sets them, at least 0.1 s (`a27810`).
- It ends when the script clears it or ends.
- Several join by the kind's rule (`a27a40`): multiply (start value), lowest, or average.
- The volume moves at most 0.05 each 10 ms (`a1f3b0`). So a full cut takes at least 0.2 s.

**In the data:** 862 scripts name the kind `music` in a duck, 843 `ambient`, 811 `boss`. The most common amount for music is −3 dB
(218), then −6 (87), 0 (86) and −9 (49). For the background: −6 (218), −4 (153), −9 (95). *Near* is mostly 3 to 15 m,
*far* 10 to 100 m. *In* is mostly 0.25 to 1 s, *out* 1 to 3 s.

Examples: 565022, and 2270958 (near 150 m, far 350 m, music −3 dB, the rest −8 dB, for 3 s).

### Voices over music

The settings name one script for every spoken line from a voice bank: **184692**. Its handler `voice` does this:

| Line | What gets quieter |
|---|---|
| Story line | music −3 dB, background −4 dB, all others −6 dB. In 0.25 s, back in 1 s. Full up to 15 m, gone at 25 m |
| Ordinary line | nothing. Only while a loud voice plays, other ordinary voices go down 6 dB |
| Voice slider at 0, or the map says "no voices" (`silentvo`) | nothing |

A map can also say that a loud voice ducks everywhere (`novoduckatt`: 1,000 m in place of 15 and 25). Both marks
come from the map's own flags (`1411b4110`). A sister script, 2591484, always ducks, at any distance, and takes your own
character down 9 dB. The script speaks one line at a time: a new
one ends the old one in 0.05 s.

## 5. How many sounds, and who is dropped

| Sound quality | 1 | 2 | 3 | 4 | 5 (start value) |
|---|---:|---:|---:|---:|---:|
| Real voices | 15 | 25 | 30 | 35 | 50 |
| Limit of each kind × | 0.6 | 0.8 | 1.0 | 1.1 | 1.2 |

**Score** = (importance + 1) × loudness. Importance (`a2bf00`) is 0 to 4: the kind's rank, plus the sound's own
rank (`channelPriority`), plus twice a loudness step (0 to 4), plus 3 for your own character or 1 for others, all
divided by 5.

**At the start** a sound is refused (`a4cb80`) when it is farther than 1.1 × its reach, almost fully behind a wall, its
kind is full, or the device is nearly full. A one-shot is then gone. An endless loop goes on silently and waits.

**While playing** (`a207a0`): when a kind is full, each step looks at the weakest loop that has played for 5 s and the
strongest one that has waited for 2 s. If the waiting one scores higher, they swap. A loop that wakes up fades in,
over 0.5 s if it names no time.

**More limits**

- One sound of a script plays at most 32 files at once, a script starts at most 50 sounds a second, and 6,000
  scripts can run.
- `replayDelay`: the same sound is refused until this time has passed. Mostly 0.1 to 0.2 s, so ten hits in one
  moment do not add up.
- `channelMax`, with flag 0x4000: 882 of 96,708 sounds. 694 allow 1. The older one fades out over `channelFadeOut`.
- **Pools** (`fa25550`): a script file may set how many of it run at once and how soon the next may start. Either the new one is
  refused or the farthest is stopped. Rare: 8 of 8,216 scripts looked at. Never for your own character.
- **Joined places** (`a269a0`): many places of one sound can share **one** voice. It sits at the nearest place, at
  the middle of all, or on the line between the two nearest. 468 of 21,201 scripts have the flag (0x20 of the root), 466 of
  them with the line rule and a distance (`radialLimit`). That distance is LIKELY the one to the listener: it is nearly always the
  reach of the script's sounds, mostly 15 m. A row of such lamps or a river is one sound that slides along with you.

## 6. Distance, direction, walls

- **Curves.** A sound can bend its volume (A and B), both filters, spread, side and echo. What drives a curve:
  1 distance, 2 the angle to where the camera looks (0 ahead, 180 behind), 3 a value of the script, 4 a value of the
  game, 5 the size of the thing, read once at the start. 0 is OPEN.
- **Use.** Of 96,708 sounds: spread 70,131, high filter 55,343, volume B 54,160, low filter 43,720. So
  about half get thinner or duller with distance or behind you.
- **Reach** = the first distance at which curve A or B falls to 0.05 (`a0aaf0`). It grows with the size of the thing
  under flag 0x10000.
- **Place** (`positionMode`): 0 at the thing (95,971), 1 placed around the camera and turning with it (6), 2
  around the camera without turning (731; LIKELY).
- **No Doppler:** its scale is 0.
- **Walls** (`a3bed0`), if the option is on. From 3 to 250 m, rays look for a wall. With *k* going from 0 at 3 m to 1
  at 250 m, a sound behind one in the same room loses 0.3 + 0.5 *k*, in another room 0.75 + 0.2 *k*, and more
  when it is higher or lower. The loss joins the low filter, so the sound gets **dull**. Above 0.99 it stops.
- **Water surface.** With you on one side and the sound on the other, the loss is 0 at 1 m of height between you
  and 0.95 at 5 m.

## 7. Random choice, volume and pitch

| `iterateMode` | How it picks | Sounds with several files |
|---:|---|---:|
| 0 | by weight, but never the last one again | 25,636 |
| 1 | in order | 61 |
| 2 | like a deck of cards: all once, then shuffled anew, not starting with the last | 38,715 |
| 3 | as 2, but the first round starts with file 1 | 7 |
| 4 | file 1 once, then a deck of the others | 5 |

The memory belongs to one running script. Two torches do not share it.

- **Volume** is a random range in 82,822 of 96,708 sounds, most often 0.71 to 1 (3 dB). **Pitch** in 82,328, most often
  0.95 to 1.05. Both are drawn for each play.
- **Bias** bends the draw: 0 even, 1 low, 2 middle, 3 high, 4 both ends. Nearly all are even.
- **Fades.** In: none 58,919, 0.5 s 9,769, 1 s 4,975, 10 s 3,617. Out: 0.5 s 41,177, none 14,267, 1 s 10,466,
  10 s 5,733. A fade out runs only when a sound is **stopped** (`a2e560`). A one-shot that comes to its end is not
  faded: the program does not look ahead.

## 8. Music

**One list at a time.** `PlayMusic(list, rank 0 to 4)` puts a list on a stack. The highest rank plays. **Of equal
rank, the newest wins** (`a293f0`). When it is taken away, the one below comes back. In 483 calls the rank is mostly 3
(305) or 2 (108).

**A list's life:** first silence → track → fade out → silence between → next track. With no silence set, the next
track starts at once. The silences are multiplied by the player's music option (start value 1). LIKELY that is the
"music frequency" in the options.

**Loudness** = list volume × file volume × mix (−7 dB) × slider × fade. The list volume is −3 dB in 1,360 of 1,819 lists and
full in 232. The file volume is always full.

**From one list to the next** (`a2aa60`)

- A **calm** list (it has silence between tracks, and is not flagged 1 or 2) plays its track to the end first.
- Not so when the new list has flag 2 or 4, when it is a script, or when you change the map.
- Else the old one fades out while the new one starts: a cross fade. A third, still older one is cut.
- Most lists fade out over 5 s (814), 2.5 s (461), 2 s (179) or 3 s (154). Nearly all start without a fade.

| List flag | Meaning |
|---:|---|
| 1 | loops one file without a gap |
| 2 | cuts in |
| 4 | plays once, then is gone |
| 8 | keeps its place when it comes back |

**The next track:** the same five rules as in chapter 7. Of the lists with several files, 140 use rule 3 and 85 rule 4:
**they always open with their first file**. 139 use the deck.

**Silence in the data:** first silence none (1,109), 3 s (465), 8 to 15 s (194), 45 to 70 s (12). Between tracks none
(918), 20 s (452), 60 to 180 s (268), 30 to 60 s (93). `cave`: 8 to 15 s first, then one to three minutes between. `valleyday`
opens with its first file.

**Conditions:** a list's file can have one, but none has. The settings' list of them is empty.

**Your own music.** A list names one or two of 19 player lists (`ambient`, `battle`, `bossbattle`, `city`, `vista`, …). If the
player has a file with that name in the game's Music folder, it plays in place of the game's.

**Layers and a fight's end.** A script can be the music. Its sounds are then layers that a handler turns up and down,
over 2 s. A good example is 2994149, the changing fight music: it starts in a fight when you fall below
65 % health, and ends with its own closing piece (`battleendall01`) when you are above 95 % again and it ran for 8 s. If the
last time was 10 to 90 s ago, it waits for the next fight. It does nothing if "combat music" is off or you ride.

**Day and night.** The script 1007316 looks every 3 s. If no music can be heard, it starts the day or the night list.
**If a map gives it no list for that time, it stops the music**: a quiet night. A track that is playing ends first.
38 day lists (`jungleday1`, `oasisday1`, `wilddeltaday1`, …) have no night list of the same name. For each of them, a quiet night is
LIKELY, and PROVEN only where the map's own script gives this script a day list and no night list.

## 9. What a script can set while it runs

Volume, pitch, both filters, the mix, the echo, the ducking, the volume and pitch of a whole kind, music, and named values (its own, a
model's, or the whole game's). The full list of 128 is in [gw2-proofs-sound.md](gw2-proofs-sound.md) §5. The
game fills these values for all scripts: day, month, year, hour, part of the year, daylight, under water and how deep, indoors or
outdoors, riding, the kind of map, combat music on or off, and your state (alive, downed, dead, spirit).

## 10. Castlemist beside the game

"Hear" says how much of a difference it makes: our estimate, not a listening test. **Solved** = Castlemist now does
the same, measured in a rendered mix, not by ear.

### Map Window

| The game | Castlemist | Hear | Our place |
|---|---|---|---|
| Under water, props and voices get dull; props 2 dB and background 3 dB down | the same, by the mix `underwtr`, over its 1.5 s. The filter is a plain low filter, not FMOD's own | **solved** | `src/media/loop_mixer.cpp`, `src/world/map_sound_set.cpp` |
| Deck or "not the last again" | the same five rules | **solved** | `src/media/sound_deck.cpp` |
| All files of a sound | all; each is read shortly before it is due | **solved** | `src/ui/map_window_sounds.cpp` |
| Volume drawn for each play | the same, volume and pitch | **solved** | `src/media/loop_mixer.cpp` |
| Filters by distance and behind you | both filters and the spread, by distance, angle, hour and size. A curve driven by a script's value stays neutral | **solved** | `src/world/map_sound_set.cpp`, `src/media/loop_mixer.cpp` |
| Loops fade by their own times, 0.5 to 10 s | the same, but no longer than the camera needs for 30 m: who flies fast hears no far place | **solved** | `src/media/loop_mixer.cpp`, `src/ui/map_window_sounds.cpp` |
| Who plays: importance × loudness, a limit for each kind | the same, with 50 in all, the 5 s and the 2 s. Where the game cuts the loudness into its steps is ours (even) | **solved** | `src/world/sound_choice.cpp` |
| Walls and the water surface make a sound dull | the same rule, with the switch **Walls**. Not there: more loss for a difference in height, as its size is not known | **solved** but for that | `src/world/sound_walls.cpp` |
| Joined places are one sliding sound | the same, on the line between the two nearest | **solved** | `src/world/map_sound_set.cpp` |
| Kinds have different usual volumes | all the same | little: most are −3 dB | not there |
| Compressors | a soft limit at the top | little | `src/media/loop_mixer.cpp:38` |
| Scripts duck, mixes change | none | little: there is no fight | not there |

**Measured, not heard** (rendered into memory, `tests/test_media_loop_mixer.cpp` and `tests/test_ui_map_window_sounds.cpp`). A made-up
prop sound with curves as in the files, against the same sound near, ahead and clear:

| | 300 Hz | 6 kHz |
|---|---:|---:|
| 30 m away against 2 m (its volume curve alone is −11.6 dB) | −18.0 dB | −12.5 dB |
| behind you against ahead (volume −4.4 dB, low filter 0.5) | −4.4 dB | −21.2 dB |
| behind a wall in the same room | 0.0 dB | −8.7 dB |
| behind a wall in another room | −0.1 dB | −36.9 dB |

The filters are within 0.1 dB of the formula in chapter 3 at 300 Hz and 1 kHz, and within 1 dB at 6 kHz. Turning round again and again,
ten times a second, never gives a step between two samples that the tone itself does not have.

**Who plays** (real maps, by day, `tests/test_world_map_sound_set_dat.cpp`). "Lost" are those of the 20 loudest that did not play:

| Map | At its fullest place | Before | Now | Nine places: lost before / now |
|---|---:|---:|---:|---:|
| Lion's Arch (191000) | 37 | 31, lost 2 | 37 | 2 / 0 |
| Divinity's Reach (191265) | 14 | 14 | 14 | 0 / 0 |
| 520479, 876 sounding props | 63 | 24, lost 4 | 29 | 25 / 0 |
| 2645519, 880 props | 78 | 78 | 78 | 8 / 0 |
| 3316196, 34 million triangles | 55 | 17, lost 14 | 25 | 58 / 0 |

So the two cities were never too full: they have 48 and 8 props that sound. The limits matter outdoors, on maps with many trees or much
water. The numbers count sounds that come now and then too, which are mostly silent. Who stands still for 20 s hears the same ones
all the time.

**What it costs.** Picking takes 0.01 to 0.4 ms, ten times a second. The rays run on a thread of their own, at most five for a sound and
64 in all each tenth of a second: 0.01 to 0.3 ms on four of these maps. On 3316196 one ray takes 2 ms and more, so a step ends after about
10 ms and the other sounds wait for the next one: there a sound can need a second or two to get dull. Mixing a tenth of a second
with 50 sounds, all with both filters, takes 5 to 7 ms.

At the very edge of a wall a sound can waver between clear and dull. The game's rule does that by itself; how often
depends on how far its rays lie apart, which is not known. Here it is 0.3 m, and a sound wavers at about one
place in twenty along two metres of an edge.

### Music player

| The game | Castlemist | Hear | Our place |
|---|---|---|---|
| Silence between tracks, by the list | the same with **Pauses as in the game** on. Off at first: a pause is 1 to 3 minutes | **solved** | `src/ui/shell_music.cpp` |
| Cross fade between lists, 2 to 5 s | the same when you go to another list; the old one stays until the new one is read | **solved** | `src/ui/shell_music.cpp` |
| Many lists open with their first file | the same with **Shuffle** on | **solved** | `src/ui/music_lists.cpp` |
| List volume, mostly −3 dB | the same, times the slider | **solved** | `src/ui/shell_music.cpp` |
| A slider at half is −6 dB | at half it is −12 dB (it feels more even) | a choice, not a fault | `src/ui/shell_music.cpp:694` |
| No night list: a quiet night | a moon beside the map, and "Likely quiet at night" over its tracks. In this archive no map's own script gives a day list alone; 33 maps have only a day list by name | **solved**, as a guess | `src/extract/music.cpp` |

### Sounds of a model, sound viewer, cutscenes

| The game | Castlemist | Hear | Our place |
|---|---|---|---|
| Never the last file again, or a deck | the same, with the Map Window's code | none | `src/media/sound_deck.cpp` |
| No fade out when a one-shot ends by itself | the same | none | `src/ui/model_sounds.cpp:274` |
| Pitch parts are added | multiplied | none (under 1 %) | `src/ui/model_sounds.cpp:272` |
| Cutscene: voices, music and, in some, the world | voices and the music the scene starts, also beside a film ([gw2-cinematic-tracks.md](gw2-cinematic-tracks.md), "music"). Not the world | some: scenes without music sound empty | `src/ui/cinematic_music.cpp` |
| A story line takes music 3 dB down | the same 3 dB in 0.25 s and back in 1 s, but for every spoken line: which are story lines is not known | **solved** but for that | the same |

## 11. What Castlemist could do with this

What is still to do, best first. Done: the rows marked **solved** above, the table **Makes others quieter** of a
script (565022, 2270958, 184692), and the tab **Mixes** of the sound settings (184774).

| What | Example to open | Work |
|---|---|---|
| **Hear a mix** on a sound: the sound settings show each mix, but a sound does not play through one yet | 184774 | medium |
| **The world's sounds in a cutscene**, by the mix `cinematicsct` | any scene on a map | medium |
| **The sounds a scene triggers** beside its music | the 257 triggers that name a sound | medium |

## 12. Open

- What input 0 of a curve is. A sound that uses it, followed in the running game, would settle it.
- `positionMode` 2 is LIKELY. One of the 731 sounds, heard while turning the camera, would settle it.
- The exact test for "in a fight" that turns the mix `combat` on (`1411bac60`).
- Which options on the screen are the music factor, the combat music switch and the wall option.
- How much louder your own character is made than others when no mix says so.
- Where the loudness steps 0 to 4 of the score lie. Castlemist cuts evenly.
- How much duller a sound behind a wall gets when it is higher or lower, and how far the rays of one sound lie apart.
- Which lines of a cutscene count as story lines for the ducking.
- No number here was checked by ear in the game.
