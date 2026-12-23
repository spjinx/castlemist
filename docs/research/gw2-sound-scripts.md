---
id: gw2-sound-scripts
type: research
title: "GW2 sound scripts (AMSP): every field of a sound"
topics:
  - audio
confidence: high
validation: partially-validated
provenance:
  - retail Gw2.dat of 2026-12-22, all 21,201 sound scripts (gw2dat_cli soundscan)
implementation:
  - include/castlemist/native/gw2model.hpp
  - src/extract/audio_view.cpp
  - src/ui/shell_audio_rows.cpp
samples:
  - fileId:84846
---

# GW2 sound scripts (AMSP): every field of a sound

Date: 2026-12-22. Archive: the one of that day, `cmrev1:823656:1129292:38e3a3ad...` (21,201 sound
scripts).

A sound script is a packfile with one chunk, `AMSP`, whose root struct is
`ScriptFileDataV<n>`. Castlemist reads it by the struct template of the file's own
version (`Extractor::parseSoundScript` in `include/castlemist/native/gw2model.hpp`), and
`castlemist/extract/audio_view.h` turns it into the model the viewer, the CLI and the
exports use.

This note covers the fields that were skipped until now, what a scan of every script
found in them, and which names are proven.

## How it was measured

`gw2dat_cli soundscan --dump` prints every script whole, one JSON line each. It read
21,201 of 21,201 scripts with no error and no truncated script: 133,494 sounds.

Versions in the archive: 33 (21,193 scripts), 29 (6), 28 (1), 30 (1).

## Proven and guessed

ArenaNet showed its audio tool on screen (in a video). The script on
screen has two sounds, "sails" and "fabric", on the bone "ropes". That script is in the
archive: file **84846** (and a copy, 85722). Every number the tool shows for "fabric" is
the number the reader finds (pitch 0.60 to 0.75, volume 0.4467 to 0.7079, repeat time 5
to 12 with Bias 2, envelope scale 125, ten files).

So a name is **proven** only where the tool shows it next to a value this script stores
(or, for `loopMode` 1, by a count over the whole archive).
Every other name is a **guess**, and the code and the viewer say so:
`ScriptEnum::guess` in `audio_view.h`, "(guess)" in the viewer.

| Field | Value | Count | Name | Status |
|---|---|---|---|---|
| `loopMode` | 0 | 102,185 | No looping | guess (the tool's pictures disagree, see below) |
| | 1 | 31,309 | Looping | proven by count ([gw2-proofs.md](gw2-proofs.md) §2.11) |
| `positionMode` | 0 | 128,244 | World relative | proven |
| | 1 | 8 | Listener relative | guess (all 8 are category `ui`) |
| | 2 | 5,242 | Random spot nearby | guess (98% category `ambient`, with an offset range and angle) |
| `channelPriority` | 2 | 98,127 | Normal priority | proven |
| | 0 | 1,671 | Lowest priority | guess |
| | 1 | 5,986 | Low priority | guess |
| | 3 | 15,603 | High priority | guess |
| | 4 | 12,107 | Highest priority | guess |
| parameter `type` | 0 | | Simple | proven |
| | 1 | | Randomized | proven |
| | 2 | | Envelope | proven |
| envelope `inputType` | 1 | 323,390 | Target distance | proven |
| | 3 | 5,191 | Named value | guess |
| | 4 | 4,661 | Named value (global) | guess |
| | 0, 2, 5 | 6,607 / 48,268 / 5 | no name | unknown |
| Bias (ranges) | 0..4 | | no names | unknown |

Notes on the guesses:

- `loopMode` 0: the pictures conflict. "fabric" says "No Looping" and stores 0, which
  fits. "sails" says "Looping" (picture 03) and its shipped script stores 0 too. Either
  the sound was changed after the picture, or the label is not this field alone (both
  sounds repeat by `repeatTime`). So 0 is a guess, and the viewer never states it as a
  fact.
- `loopMode` 1 is the loop: 97% of the sounds named "loop" store it, against 23% of all
  sounds ([gw2-proofs.md](gw2-proofs.md) §2.11). `loopCount` is 1 almost always (2: 72, 5: 23, 4: 4, 3: 1),
  and above 1 only with `loopMode` 1.
- Envelope inputs 3 and 4 always carry a name. Type 3: `localplayer` 2,402, `smoothspeed`
  2,255, `speed`, `petflap`. Type 4: `timeofday` 4,456, `uwdepth` 104, `intensity`. The
  type 3 names look like values of the thing that plays the sound, the type 4 names like
  values of the whole game. That is the only ground for "(global)".
- Always 0 or empty in this archive: `channelMode`, `musicPriority`, `dsp`, `depth`,
  `pitchMS`, `volumeMS`, the `lfe` curve, `playlistId`, a file's `audioType` and
  `condition`, and `positionOffset` (zero in every sound). They are read and shown as
  stored; nothing can be said about them.

## The fields

All in `MetaSoundData`. "Range" is `RangeData`: `max` float, `min` float, then a byte
the template also names `min`. The tool calls that byte **Bias**. It is 0 to 4.

| Field | Since | What it is |
|---|---|---|
| `offsetBone` | V7 | a name of the model's skeleton, lower case, as a 64-bit token; 0 = none |
| `positionMode`, `positionOffset`, `positionOffsetAngle`, `positionRange` | | where the sound sits; angle and range are Ranges |
| `channelPriority`, `channelMode` | | which sound wins a channel |
| `channelMax`, `channelFadeIn`, `channelFadeOut` | V17 | how many play at once (1 in 90%), and the fades when one is pushed out |
| `musicPriority` | V8 | always 0 |
| `loopMode`, `loopCount` | | see above |
| `fadeInTime`, `fadeOutTime` | | seconds |
| `startTimeOffset` | | Range, seconds into the file (0 to 0.05 for hits, 0 to 9 for loops) |
| `playLength`, `initialDelay` | | Ranges, seconds |
| `replayDelay` | V28 | Range, seconds |
| `repeatCount`, `repeatTime`, `repeatTimeFrom` | | play again after a random wait |
| `volume`, `pitch`, `pan`, `depth` | | parameters |
| `pitchMS`, `volumeMS` | V2 | parameters, always 0 |
| `modelScaleSizeFactor` | V31 | float |
| `endCue`, `endCueOffset` | | a cue fired when the sound ends |
| `attenuation` | | pointer to the curves below |

A parameter (`DynamicParamData`) is a `value`, a `type`, and two optional blocks:

- random (`randomParamData`): a value Range and a time Range ("Time Min / Max"), each
  with its Bias;
- envelope (`envelopeData`): points of (offset, value) and what drives it.

Envelope by version:

- before V30: `envelopePoint`, `offsetType`, `offsetParameter` only. Castlemist reads
  the two as input type and input name (`legacy`); that they mean the same is a guess.
  64 envelopes in the archive are of this kind.
- V30 and later: `inputType`, `inputParameter`, `inputScale`, `inputOffset`,
  `outputScale`, `outputOffset`, and four `...Property` names that let a model property
  replace each number (16 envelopes use one).

The attenuation block (`AttenuationData`), each curve a parameter:

| Curve | Since |
|---|---|
| `doppler` (a float) | V14; before it the block has a cone: inside angle, outside angle, outside volume |
| `lowPass`, `pan3D`, `spread3D`, `volumeA` | |
| `volumeB` | V7 |
| `reverb` | V15 |
| `highPass` | V22 |
| `lfe` | V26 |

A file entry (`FileNameData`) gains `condition` and `volume` in V21 and `noteBase`,
`noteMin`, `noteMax` in V24.

## Flag bits

`flags` has no names. Six bits go with a stored field in over 97% of the sounds, both
ways. These are fits to the data, not proof:

| Bit | Goes with |
|---|---|
| 2 | a repeat (`repeatTime` or `repeatCount` set) |
| 8 | a low pass value |
| 10 | a `spread3D` value |
| 13 | a reverb value |
| 17 | a high pass value |
| 19 | `modelScaleSizeFactor` |

## Bones

23,521 sounds name a bone, with 1,423 different words. The most used: `mouth`, `head`,
`jaw`, `cog`, `mounta`, `spine..`, `saddle`. Every sound with a bone has position mode 0.

The token packs up to 12 letters at 5 bits each and hashes a two-digit tail into the top
bits (`tokenizeBoneName`). The skeleton's joints are named `bone:<word>` and
`actionpoint:<word>`. To match, Castlemist makes the token of each joint name (the part
after the last `:`) and compares tokens, so digits are matched too. A bone joint wins
over an action point of the same word.

A word that is not in the skeleton leaves the sound at the model's origin, as before,
and the export says so.

## What the exports carry

`<id>_sounds.json`, per sound. The keys written before are unchanged.

- `boneWord` and `bone`: only for a sound with an offset bone. `bone` is the joint's
  name in the exported skeleton, or `null` when the word matches nothing.
- `more`: everything else as stored: `channel`, `startOffset`, `repeat`, `bias`,
  `position`, `volume`, `pitch`, `pan`, `curves`.

Unity (`GW2Sounds.cs`) puts the audio source on the bone when `bone` is set.

## What the preview player does

- start offset: one random draw in the stored range, skipped once at the start (a loop
  then plays the whole file);
- fade in: as stored; fade out: for looping sounds only;
- loop mode 1: plays the file 3 times (or `loopCount` when above 1, at most 16); no
  pass is added once the preview is a minute long;
- volume and pitch stay on the sliders, at the middle of the stored range.

Not done: random waits and repeats, envelopes, distance curves, channel limits.

## Shared scripts

ArenaNet's tool lists one script per model and a shared "Root_anims" script per creature
folder. The archive holds that link in plain sight:

- a script's `scriptRef` array lists other scripts, each a name and a file. 5,682 scripts
  have 6,436 of them, and every one names a script that exists;
- the shared script is the one named `rootanims` (958), `root` (315) or `rootanim` (72),
  or a word that starts or ends with "root" (`catroot` 22, `exaltedroot` 12,
  `golemroot` 7 and 30 more words): 1,432 references in **1,431 scripts**, to 222 shared
  scripts. One script (3188336) has two. In 110 of them the shared script has a shared
  script of its own, up to three steps deep (130651 -> `skelkroot` 104353 -> `rootanims`
  22843). No chain comes back to itself. 97 of the 222 have one user only;
- a model names only its own script (`ModelFileData.soundScript`: 4,120 of 185,893
  models). The shared one is one step further: model, own script, shared script. **137
  models** get to a shared script this way. For many of them the own script has no sound
  at all, so every sound comes from the shared one (base 37055: script 23974, shared
  23971).

Other references are libraries for a purpose, not the shared script of a kind:
`subcombat` (9235), `subfootstep` (13211), `subprop`, `subskill`.

Proven: the reference, its name and its file. Guesses:

- that "root" names are the tool's "Root_anims". The names fit and so do the contents
  (nearly all of these scripts have triggers named like clips), but no picture shows the
  file number;
- that an own sound replaces the shared one of the same name. 82% of the own sounds in
  these scripts have a namesake in the shared script (20,629 of 25,327);
- that scripts with the same shared script have the same skeleton: **not** borne out. Only
  46 of the 131 models checked share a skeleton file with a model that uses the target
  itself. So the viewer says "shared script" and never "same rig".

The viewer shows the shared sounds as a group of their own (`script_shared_refs`), on the
script's page and in a model's Details. A reference that does not read shows nothing.
Both follow the whole chain.

The exports carry them too: `<id>_sounds.json` gets a `shared` list, `{"name", "script",
"volume", "sounds", "triggers", "handlers"}` for each shared script, and their sound files.
The key is there only when a model has a shared script. The Unity importer does not play
them by itself: it starts each looping sound of an NPC, which would be wrong for a library.

## Footsteps by ground

A script picks its step sound by the ground under the foot. Two ways of naming are in
the archive. Castlemist reads both off the sounds' names (`script_footsteps` in
`audio_view.h`).

**A creature's own script** (209 scripts with 9,445 such sounds, for example file 3018267):

- handlers `foot<size><ground>`: `footlgsnd`, `footsmmud`. 200 scripts have them. Sizes:
  `sm` 2,567, `lg` 2,331, `md` 0.
- each plays the sound `l` + its name for the player's own character and `n` + its name
  for everyone else: `lfootlgsnd`, `nfootlgsnd`.
- three other spellings are read too: no `l` or `n` in front (`footsmsnd`, 93 sounds, for
  example file 1822758); an `f` or `r` after the size (`lfootlgfwad`, 104 sounds, base
  484113; front and rear is a guess, so the letter is shown raw); and a two-digit number
  at the end (`lfootlgwad01`), which only counts copies of a name.
- 13 grounds are named this way, each in about 378 handlers (`con` in 360).

**The shared footstep script** (file 13211, named by other scripts as `subfootstep` or
`subfoot`): sounds `<ground><foot><action>`, for example `sndhdwkhl`, and
`<ground>slide`.

- foot: `hd`, `sf`, `br`, `pw` (also `hf`, `sq`, `rk` as property values). A model's
  script names its own with the property `foottype`. What each word means is not known;
  they are shown raw.
- only these actions make a step. Script 333638 is a hit table with names built the same
  way (`mudhdmd`, `icehdmd`: a ground, `hd`, a size), and those are not steps. Four
  scripts have shared-style steps: 13211 (470), 3753536 (465), 2789255 (3), 3373162 (2).
- `<ground>slide` counts when a script has it on two grounds or more: one `mudslide`
  could be a landslide.
- action: `wkhl`, `wkto`, `rnhl`, `rnto` (walk / run, heel / toe; the script has
  handlers `hwalkheel`, `hruntoe`), `jump`, `land`, and scuffs (`scmeddn` ...), shown raw.

Grounds, with the plain name where the word is sure:

| Word | Name | | Word | Name |
|---|---|---|---|---|
| `snd` | Sand | | `mth` | Hollow metal |
| `mud` | Mud | | `mts` | Solid metal |
| `grs` | Grass | | `wdh` | Hollow wood |
| `lvs` | Leaves | | `wds` | Solid wood |
| `drt` | Dirt | | `wad` | Shallow water |
| `snw` | Snow | | `wtr`, `wat` | Water |
| `rck` | Rock | | `con` | Coins |
| `ice` | Ice | | `stn` | Stone |
| `lav` | Lava | | `pud` | Puddle |

Shown as the raw word, not sure: `crm`, `wdt`, `brd`, `ebt`, `mtg`, `gla`, `wed`, `clo`.

`con` is coins, not concrete: the terrain words `coin` and `coin01` pick it.

The other properties that pick a sound are read and shown as stored: `surfacetype`
(`s` 546, `h` 365), `sizetype` (`l`, `s`, `m`, `h`), `armortype` (flesh, leather, fur,
metal ...), `materialtype` (stone, woodsolid, metalhollow ...), `blingtype` (none,
buckle, cloth ...).

### The terrain table

The handlers `hfootlg` / `hfootsm` ask for the property `terraintype` and turn the
map's terrain word into a ground. 353 such handlers in 204 scripts hold the same
table:

| Terrain word | Ground |
|---|---|
| none, or `none` | `drt` |
| `dirt01` | `drt` |
| `grass01`, `wed` | `grs` |
| `sand01`, `clo` | `snd` |
| `mud01` | `mud` |
| `rock01`, `stone01`, `stn`, `brd` | `rck` |
| `mtg`, `gla` | `mth` |
| `wdt` | `wds` |
| `pud` | `wtr` |
| `coin`, `coin01` | `con` |

`wtr` and `wad` then both play the `wad` step.

### What is read from the byte code

A handler holds `byteCode`. It is **not decoded**. Two fixed byte patterns are read,
and both links are marked UNPROVEN:

- `04 02 <word A> 04 02 <word B> 06`: two words joined name a sound ("l" +
  "footlgsnd"). In the scan 50,845 such pairs name a sound of their own script. With
  them 54,022 of 80,963 handlers link to a sound (42,650 before).
- `01 nn 04 02 <terrain> 0b`, any number of them joined by `0e`, then
  `0f xx xx 04 02 <ground> 02 nn 05`: one line of the terrain table.

The opcodes these rest on, all inferred from what the code does around known words:

| Bytes | Reading |
|---|---|
| `04 02` + 8 bytes | push a word (a 64-bit token) |
| `03 01` + 4 bytes | push a float |
| `01 nn` | load local `nn` |
| `02 nn 05` | store local `nn` |
| `06` | join two words (or add) |
| `0b` | equals |
| `0e` | or |
| `0f` + u16 | jump if false |
| `11` + u16 | jump |
| `12` + u16 | call a built-in (4 reads a property, 2 fires a handler, 1 and 12 play a sound) |
| `00` | end |

### What a full decoder would need

- the whole opcode list with each one's operand size (only the eleven above are known;
  one unknown operand size and the stream cannot be walked);
- the built-in table behind `12`: what each id takes and gives back;
- the property names the engine sets at run time (`terraintype`, `chartype`, speed,
  size) and their values per map and model;
- the random and timing rules of `fpcfoot` / `fcrtfoot` in the shared script, which
  build the sound name from ground, foot type and action at run time.

Until then the shared script's steps are matched by name only, not by what the code
would pick.

### Exports and the viewer

- The viewer shows a **Ground** choice on a script with step sounds. Picking a ground
  lists its step sounds and plays one (`script_step_for`: the script's own foot type,
  the player's own sound, a walk, the large size).
- `<id>_sounds.json` gets a `footsteps` block when the model's script has step sounds:
  `grounds` (word and name), `steps` (sound, ground, size, part, foot, action, who) and
  `terrain`. Unity does not use it yet.

## Open

- The names of position modes 1 and 2, priorities 0, 1, 3, 4, envelope inputs 0, 2, 5,
  and every Bias value.
- Whether `fadeOutTime` also applies to a sound that ends by itself.
- The foot type words and the grounds shown raw; the rest of the byte code.
- The units of `positionRange` (likely the game's inches) and of the envelope input scale.
