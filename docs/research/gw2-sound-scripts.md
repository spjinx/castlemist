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

On 2026-12-29 the game program's own use of these numbers was read ([gw2-proofs-sound.md](gw2-proofs-sound.md)).
**Proven** in the table means: read there, or the tool shows the name next to a value this
script stores. The viewer no longer writes "(guess)" behind them.

| Field | Value | Count | Name | Status |
|---|---|---|---|---|
| `loopMode` | 0 | 102,185 | No looping | proven |
| | 1 | 31,309 | Looping | proven |
| `positionMode` | 0 | 128,244 | World relative | proven |
| | 1 | 8 | Listener relative | proven (all 8 are category `ui`) |
| | 2 | 5,242 | Random spot around the listener | proven (98% category `ambient`, with an offset range and angle) |
| `channelPriority` | 2 | 98,127 | Normal priority | proven |
| | 0 | 1,671 | Lowest priority | proven |
| | 1 | 5,986 | Low priority | proven |
| | 3 | 15,603 | High priority | proven |
| | 4 | 12,107 | Highest priority | proven |
| parameter `type` | 0 | | Simple | proven |
| | 1 | | Randomized | proven |
| | 2 | | Envelope | proven |
| envelope `inputType` | 1 | 323,390 | Target distance | proven |
| | 3 | 5,191 | Named value of the script | proven |
| | 4 | 4,661 | Named value of the game | proven |
| | 0 | 6,607 | Time since the start | proven |
| | 2 | 48,268 | Angle to the camera | proven |
| | 5 | 5 | no name | unknown |
| Bias (ranges) | 0..4 | | even, mostly low, near the middle, mostly high, near the ends | proven (see The functions) |

Notes:

- `loopMode` 0: the pictures conflict. "fabric" says "No Looping" and stores 0, which
  fits. "sails" says "Looping" (picture 03) and its shipped script stores 0 too. Either
  the sound was changed after the picture, or the label is not this field alone (both
  sounds repeat by `repeatTime`). The program does not loop a 0.
- `loopMode` 1 is the loop: 97% of the sounds named "loop" store it, against 23% of all
  sounds ([gw2-proofs.md](gw2-proofs.md) §2.11). `loopCount` is 1 almost always (2: 72, 5: 23, 4: 4, 3: 1),
  and above 1 only with `loopMode` 1.
- Envelope inputs 3 and 4 always carry a name. Type 3: `localplayer` 2,402, `smoothspeed`
  2,255, `speed`, `petflap`. Type 4: `timeofday` 4,456, `uwdepth` 104, `intensity`. The
  type 3 names are values of the script that plays the sound, the type 4 names values of the
  whole game.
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
| `channelPriority`, `channelMode` | | the sound's own rank, 0 to 4. With the kind's rank and the loudness it decides who plays when there are too many ([gw2-engine-sound.md](gw2-engine-sound.md) §5). `channelMode` is 0 everywhere |
| `channelMax`, `channelFadeIn`, `channelFadeOut` | V17 | how many play at once, but only with flag 0x4000 (1,055 sounds), and the fades when one is pushed out |
| `musicPriority` | V8 | always 0 |
| `loopMode`, `loopCount` | | see above |
| `fadeInTime`, `fadeOutTime` | | seconds |
| `startTimeOffset` | | Range, seconds into the file (0 to 0.05 for hits, 0 to 9 for loops) |
| `playLength`, `initialDelay` | | Ranges, seconds |
| `replayDelay` | V28 | Range, seconds |
| `repeatCount`, `repeatTime`, `repeatTimeFrom` | | play again after a random wait, with flag 4; `repeatTimeFrom` 0 counts from the start of a play, 1 from its end |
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
| 0 | plays when the script is started (a handler has the same flag). Proven in the program |
| 2 | a repeat (`repeatTime` or `repeatCount` set) |
| 8 | a low pass value |
| 10 | a `spread3D` value |
| 13 | a reverb value (31,549 of the 31,555 sounds with a curve that is not zero) |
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

The echo (`reverb`, `reverbOverride` and the settings script's echoes) can be switched on; see
[gw2-sound-echo.md](gw2-sound-echo.md).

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
  script names its own with the property `foottype`. For a character the game sets it: `hd` hard
  boots, `sf` soft shoes, `br` bare, `pw` paws (every charr). `hf`, `sq` and `rk` come from creature
  scripts; they are shown raw.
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

The table is read from the decoded code (next section): "if the value is this word, it
becomes that word".

### Exports and the viewer

- The viewer shows a **Ground** choice on a script with step sounds. Picking a ground
  lists its step sounds and plays the one the script's own step handler picks there. A
  script without one plays the step whose name fits best (`script_step_for`).
- `<id>_sounds.json` gets a `footsteps` block when the model's script has step sounds:
  `grounds` (word and name), `steps` (sound, ground, size, part, foot, action, who) and
  `terrain`. Unity does not use it yet.

## The byte code

Added 2026-12-29. A handler's `byteCode` is a small program for a stack machine of the
game. `castlemist/extract/sound_code.h` reads it, prints it and runs it.

How it was found: the machine was read from the game's program file, `Gw2-64.exe` of
2026-12 (time stamp 1797545871), without running it. The function at `140e3d350`
(`ScriptContext.cpp`) holds the switch over the opcodes, and `1420d7960` their sizes. The
table of the functions is at `1425a5330`: 143 entries of name, code, number of arguments
and number of results, registered in that order, so the place in the table is the number a
call holds. All 20 opcodes and all 143 names, argument counts and result counts are read
from there: **proven**.

Checked against the archive with `gw2dat_cli sound-code --check` (1 min 48 s): all 80,963
handlers of all 21,201 scripts read to their last byte, with no unknown opcode, no unknown
function and no jump into the middle of an instruction. 80,958 of them read as plain
if/else lines; the other 5 (4 different programs, `fgutturalmix` and `hspcwarhorn` among
them) need a "Go to" line.

| Sounds a handler names | Handlers | Links |
|---|---|---|
| The two byte patterns used before | 53,761 | 80,169 |
| The decoded code | 55,186 | 99,822 |

No link of the old way is lost.

### The instructions

| Byte | Size | Does |
|---|---|---|
| `00` | 1 | ends the handler, anywhere |
| `01 n` | 2 | pushes local value n |
| `02 n` | 2 | copies the top of the stack into local n; it stays on the stack |
| `03 01` + float | 6 | pushes a number |
| `04 02` + 8 bytes | 10 | pushes a word (a 64-bit token) |
| `05` | 1 | drops the top |
| `06` | 1 | adds two numbers, or joins two words |
| `07` `08` `09` `13` | 1 | subtract, multiply, divide, remainder |
| `0a` `0b` `0c` | 1 | less than, equal, not equal: gives 1 or 0 |
| `0d` `0e` | 1 | and, or (both sides are always worked out) |
| `0f` `10` `11` + u16 | 3 | jump if zero, jump if not zero, jump: to a byte offset from the start |
| `12` + u16 | 3 | calls function n |

- **Joining words.** The letters follow each other, 12 at most; the numbers at the ends
  add up, 15 at most. A word plus a number adds to the number at its end. That is how
  "crow01", "crow02" ... are tried one after the other.
- **Comparing.** The kind of the second value decides. A number and a word share their
  bytes, so a property that is not set (the number 0) equals the empty word, and a word
  that is set never equals 0.
- **Dividing by 0** leaves the number as it is.
- **Limits.** 9,999 steps, 512 bytes of stack (a number takes 5, a word 9), 256 local
  values, 20 handlers inside each other. Past one the handler stops with an error.

### The functions

Arguments sit on the stack with the first on top.

| From | Name, arguments → results |
|---|---|
| 0 | PlayHandler 1, PlayMetaSound 1, SetCue 2, GetGlobalProperty 1→1, GetScriptProperty 1→1, SetGlobalProperty 2, SetScriptProperty 2, GetRandom 3→1 |
| 8 | StopAll 0, StopMetaSound 1, SetGlobalCue 3, GetCategoryChannels 1→1, MetaSoundExists 1→1, IsMetaSoundPlaying 1→1, PlayMusic 2, StopMusic 0 |
| 16 | GetDistanceToListener 0→1, GetDistanceToTarget 0→1, PlayMetaSoundEx 5, DebugOut 2, StopAllMusic 0, StopScriptCues 0, IsMetaSoundAudible 1→1, CallHandler 1 |
| 24 | PopValue 0→1, PushValue 1, IsMusicAudible 0→1, IsMusicPlaying 0→1, GetMusicCue 0→1, SetScriptSnapshot 1, SetScriptVolume 2, SetScriptPitch 2 |
| 32 | SetScriptHighPass 2, SetScriptLowPass 2, GetModelScale 0→1, GetSourceAngle 0→1, MuteMusicPriority 1, UnmuteMusicPriority 0, IsFocused 0→1, IsTool 0→1 |
| 40 | ToolOut 1, GetLanguage 0→1, SetParentCue 2, GetMapId 0→1, SetCategoryDistanceDuckEaseTime 3, SetCategoryDistanceDuck 5, ClearCategoryDistanceDuck 1, GetVolumeGroupSliderValue 1→1 |
| 48 | SetCategoryDuckType 2, DoesGlobalPropertyExist 1→1, DoesScriptPropertyExist 1→1, PlayInstrument 3, PlayRandomInstrument 2, SetRandomInstrumentSeed 2, GetNumNotesInInstrument 1→1, AddCueToInstrumentSystem 1 |
| 56 | RemoveCueToInstrumentSystem 1, SetInstrumentSystemTempo 3, StartInstrumentSystem 0, IsInstrumentSystemRunning 0→1, StopInstrumentSystem 0, GetInstrumentSystemPulse 0→1, GetRandObjFloat 1→1, GetRandObjFloatRange 3→1 |
| 64 | GetRandObjInt 2→1, GetRandObjIntRange 3→1, SetRandObjSeed 2, DebugPrecision 1, DebugLabeled 3, DebugInfo 2, DebugWarning 2, DebugError 2 |
| 72 | ToolInfo 2, ToolWarning 2, ToolError 2, Array 1→1, GArray 1→1, ArrayCopy 2, ArrayCount 1→1, ArrayAdd 2 |
| 80 | ArrayGet 2→1, ArraySet 3, ArrayPop 1→1, ArrayClear 1, Table 1→1, GTable 1→1, TableCopy 2, TableCount 1→1 |
| 88 | TableSet 3, TableGet 2→1, TableExists 2→1, TableClear 1, TableKey 2→1, TableValue 2→1, IsArray 1→1, IsTable 1→1 |
| 96 | IsNumber 1→1, IsInt 1→1, IsFloat 1→1, IsToken 1→1, GetTokenLength 1→1, GetRandomMax 0→1, GetRandomFloat 0→1, GetCurrentSnapshot 0→1 |
| 104 | PlayMetaSoundIgnoreMute 1, GetDefaultInstrumentPulse 0→1, GetInstrumentBpm 0→1, EnableDspPreset 2, DisableDspPreset 1, SetDspPresetParam 4, SetCategoryPitchScale 3, GetScriptId 0→1 |
| 112 | GetTime 0→1, CacheMetaSound 1, UnCacheMetaSound 1, SetMetaSoundOptionLoopCue 3, CancelLoopingMetaSound 1, PlayAsMusic 2, HandlerExists 1→1, ClearMemoryPool 1 |
| 120 | RegisterMemoryPool 2, SetCategoryMemoryPool 2, ExternalMusicPlaylistExists 1→1, GetActiveMetaSoundCount 1→1, SkipMusic 0, ResetMusicIterate 0, MathDbToRatio 1→1, MathRatioToDb 1→1 |
| 128 | MathPitchToRatio 1→1, MathRatioToFreq 1→1, MathRatioToPitch 1→1, MathMax 2→1, MathMin 2→1, MathClamp 3→1, MathEquals 3→1, MathInterp 3→1 |
| 136 | AuditionMusic 2, CreateGlobalArray 0→1, CreateGlobalTable 0→1, GetGlobalTable 0→1, CreateScriptArray 0→1, CreateScriptTable 0→1, GetScriptTable 0→1 |

What was read of how they work:

- **A cue** (an animation's marker, or `SetCue`) looks in the script: first a handler of
  that name, then a sound, then the same in each script it uses, in order.
- `PlayHandler` runs a handler of the same script at once. `CallHandler` also looks in the
  scripts it uses. `PlayMetaSound` looks for the sound in the script, then in those.
- `SetCue(name, seconds)` fires a cue later. `SetParentCue` does it at the topmost script.
- `PlayMetaSoundEx(name, volume in dB, pitch in semitones, low-pass 0 to 1, start in seconds)`.
- `GetRandom(low, high, spread)`: spread 0 even, 1 mostly low, 2 mostly near the middle, 3
  mostly high, 4 mostly near the ends. The same function draws a range with its **Bias**
  byte, so the Bias values 0 to 4 mean the same.
- dB to a factor: 10^(x/20). Semitones to a rate: 2^(x/12).
- **Properties.** A script and all it uses share one table; the script's own value wins.
  One that is not set reads as 0.
- `PushValue`, `PopValue`, `MuteMusicPriority`, `UnmuteMusicPriority`,
  `StartInstrumentSystem` and `StopInstrumentSystem` are empty in the game's client. The
  value of `PushValue` just stays on the stack for the handler that runs next.
- `IsTool` always says no in the client. `MathClamp` keeps only the upper end: its
  arguments arrive in the wrong order.

Properties the game sets itself, from the strings next to the code that sets them:
`terraintype` (`drt` when there is none), `chartype` (`localplayer`, `player`, `monster`),
`foottype` (a charr always `pw`; else from the boots' model: `boot` gives `hd`, `pd` gives `sf`, all
others `br`), `race`, `sex`,
`armortype`, `speed`, `smoothspeed`, and the game-wide `timeofday`, `underwater`, `uwdepth`.

For a character there are more (health, weapons, `blingtype`, `runtime`, water depth ...), and a ground
word outside a list of 19 counts as `drt`: `rck`, `gla`, `lvs` and six more never reach a character's
script. The full lists: [gw2-engine-character-effects.md](gw2-engine-character-effects.md).

### Running it

`run_sound_script` starts a whole script: what it uses first, then the handlers and the sounds with flag 1
([gw2-sound-areas.md](gw2-sound-areas.md) §4). `run_sound_cue` does what the machine does and lists the sounds that start, with their
time, volume and pitch. It keeps the game's limits, and its own: 200,000 steps, 64 sounds
and 30 seconds in all. `sound_choices` runs a handler once for each value it knows of a
property and keeps the properties that change the sound.

Not run, only read past: music, volume groups, instruments, tables and tool output. They
start no sound of the script. Functions whose answer only the running game has (the map's
number, the distance to the target, whether music plays) answer 0, the map's number 1; a
run names them (`needsGame`). Nothing plays yet, so "is it playing" is always no.

The order and the units of the arguments of most functions that are not run: [gw2-proofs-sound.md](gw2-proofs-sound.md),
chapter 5.

### Where it is used

- The sound viewer: a handler opens as plain lines, with choices like **Ground** and **Who**.
- A model's clips play the steps and voices their markers start through a handler, for a
  character of your own on dirt.
- `<id>_sounds.json`: such a marker gets `plays`, the sounds it starts for another character
  on dirt (`sound`, `name`, `time`, `volume`, `pitch`, and `script` for a sound of another
  script). Unity does not use it yet: `GW2Sounds.cs` would have to add an event for each.
- `gw2dat_cli sound-code` prints a handler and runs it.

## Open

- The name of envelope input 0. (Answered in [gw2-engine-sound.md](gw2-engine-sound.md): input 2 is the angle to where the camera
  looks, 5 the size of the thing; position mode 1 is around the camera and turns with it, 2 LIKELY does not turn;
  priorities are plain ranks; `fadeOutTime` does not touch a sound that ends by itself.)
- The foot words `hf`, `sq` and `rk`, and the grounds shown raw.
- The units of `positionRange` (likely the game's inches) and of the envelope input scale.
