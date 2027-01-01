---
id: gw2-program-map
type: research
title: "A map of the game's program: every function, its source file, and where to read next"
topics:
  - tooling
confidence: medium
validation: partially-validated
provenance:
  - "Gw2-64.exe of 2026-12-20, 43,203,976 bytes, read as a file on 2026-12-30: never run, never changed"
  - "Ghidra 12.1.3, all functions decompiled; the text stays on the PC where it was made"
implementation: []
samples: []
name: gw2-program-map
description: "How the client program is built, how its 87,308 functions were tied to 2,433 source files and how far to trust that, what our notes cover, and the 30 areas most worth a deep read"
---

# A map of the game's program

This note says where things are in `Gw2-64.exe`, what we have read so far, and what to read next. It
describes no game rule. Addresses are for the file named above (base 0x140000000). Names like
`TrnMap` are ArenaNet's own file names, which stand in the program's error texts. Function labels are ours.

## How the program is built

| | |
| --- | --- |
| Functions | 87,308. The unwind table gives 64,919 once its chained parts are joined to their parents; 22,389 small ones have no entry there and were found from calls and tables |
| Decompiled | 87,293 of them; 15 failed, 10 of them in the parts left out below |
| Left out on purpose | 4,190: accounts, network, encryption, trade, patcher and text keys. They have a name in the index and no text |
| Source files named in the program | 2,433, in 605 folders; 2,415 are ArenaNet's own. 2,166 have at least one function |
| Not game code | 18,363 library functions (C runtime, Havok, crypto, sound, video), 5,206 that run once at the start, 2,394 small clean-up ones |
| Type names (RTTI) | 766 class names, nearly all Havok's and the C++ library's. **None is ArenaNet's**, so the file names in the error texts are the only names there are |

The top folders are `Arena\Core` (basics), `Arena\Services` (files, packing, tools), `Arena\Engine`
(picture, sound, models, maps), `Gw2\Engine` (agents, collision, water, windows) and `Gw2\Game` (the
game itself; about half of it is windows under `Ui`).

## How a function got its file, and how far to trust it

| Mark | Functions | What it rests on | How often right |
| --- | --- | --- | --- |
| sure | 14,033 | the function names the file itself in an error check | - |
| likely | 21,569 | it stands between two sure functions of one file, or its callers and data agree with the neighbour | 10,196 right, 8 wrong, 3,827 no answer; at the edge of a file 2,346 right, 60 wrong |
| guess | 12,053 | at the edge between two files, by place only | not measured: check before you quote it |
| folder | 7,823 | only the folder, or two candidates for it | 1,090 right, 44 wrong |
| open | 5,867 | the two files it stands between | - |

"How often right" comes from a test: hide the file of a sure function, work it out again from the others,
and compare.

**A file without any error check cannot be seen.** Its functions then stand between two other files. The
example we know: the code at `0x140c5def0` to `0x140c60620` makes the map's environment and lights, but shows
as "between Occlusion.cpp and ObData.cpp".

**Check against our notes.** Twenty functions whose file our notes name: 17 right, 0 wrong, 3 left
undecided (`0x140c8b600`, `0x140d38580` with the right file as one of two; `0x140c5e150` not placed).
Most of the 17 are "sure" ones, so this mainly shows that the addresses are today's; the hidden-file test above
says more about the rest. One of the 17 was an error in our note, not in the table: `0x140c84730` is in
`TrnChunk.cpp`, not `TrnUpdate.cpp`. Functions of `TrnChunk.cpp` with their own error checks stand on both
sides of it, and `TrnUpdate.cpp` only calls it. [gw2-terrain-to-unity.md](gw2-terrain-to-unity.md) is
corrected.

**Names from older notes.** Of 2,314 names we gave functions in an older build, 1,212 could be carried over:
769 where the code is the same, 49 by size and file, 394 by size and place only (marked unsure).

## How much we have read

- Our notes name 223 of the 2,433 files (about one in eleven).
- They point at 722 of the 57,350 functions that are the game's own code and in scope: 1.3% of the
  functions, 3.7% of the bytes.
- That undersells what we know: much of it was learned from the files and the pictures, not from the
  program. It is a measure of the program only.

| Folder | Files | Named in notes | Functions | Known from notes | Worth reading |
| --- | --- | --- | --- | --- | --- |
| `Arena\Engine\Gr` (drawing) | 121 | 37 | 3,113 | 137 | middle |
| `Arena\Engine\Map` | 93 | 34 | 1,738 | 161 | middle; lights, props and sound high |
| `Arena\Engine\Model` | 31 | 19 | 1,249 | 65 | middle; merging, legs and lights high |
| `Arena\Engine\Audio` | 32 | 4 | 1,488 | 19 | high |
| `Arena\Engine\Cinema` | 11 | 5 | 348 | 6 | middle |
| `Arena\Services` | 157 | 24 | 3,147 | 68 | low; file reading middle and already works |
| `Arena\Core` | 50 | 7 | 1,338 | 13 | low |
| `Gw2\Engine\Map` (collision, water) | 24 | 3 | 1,045 | 12 | high |
| `Gw2\Engine\Agent` | 14 | 14 | 840 | 840 | read in full: [gw2-engine-agents.md](gw2-engine-agents.md) |
| `Gw2\Game\AgentView` (how characters look) | 35 | 35 | 1,516 | 940, and 576 in older notes | read: [gw2-engine-agents.md](gw2-engine-agents.md); sounds, effects, gear and gadgets in the notes of their own |
| `Gw2\Game\AnimationBlendTree` | 3 | 3 | 425 | 15 | middle, read in part |
| `Gw2\Game\Movement`, `Riding` | 7 | 1 | 443 | 5 | high |
| `Gw2\Game\ContentFunction` | 6 | 0 | 481 | 1 | high |
| `Gw2\Game\Gadget` | 13 | 0 | 401 | 0 | high |
| `Gw2\Game\WorldView` (camera) | 8 | 0 | 485 | 0 | high |
| `Gw2\Game\WorldMapModel` | 20 | 2 | 560 | 0 | high |
| `Gw2\Game\Effect` | 12 | 8 | 284 | 7 | high |
| `Gw2\Game\Char` | 96 | 1 | 5,011 | 9 | low: mostly what the server tells the client |
| `Gw2\Game\Ui\Widgets` (windows) | 932 | 9 | 13,729 | 11 | low; skill numbers, dyes, emblems high |
| `Gw2\Game\Ui\Services` | 124 | 4 | 2,727 | 17 | low; dyes, portraits, map pictures high |

The complete tables, one row per folder and per file with grade, stand beside the index on the PC that made it
(`table_folders.tsv`, `table_files.tsv`). Of the 605 folders 59 are graded high.

**File data in the code.** 471 functions show a chunk name, a struct, a field name or a content type. Most
readers show nothing, because a file is read through a general table, so an empty column does not mean "reads
no file".

## The 30 areas most worth reading

Ordered by what a user of Castlemist could see, hear or use afterwards. The order is our judgement. The "why"
column is what an area **should** tell us, judged by its file names, error texts and largest functions;
nothing in it is a finding yet. "In notes" counts functions with an address in our notes. `*` marks the areas
planned first.

| # | Area | Functions | In notes (bytes) | Why | What we have | Where to start |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | Sounds of a character | 60 | 0 (0%) | steps by ground, hits by weapon and armor, glider and engine sounds: the rule that picks each one | the scripts, not who starts them | `0x14115f570` hits; `0x141162420` engine and ground; `0x141160000` glider |
| 2 | Sound engine * | 1323 | 16 (2%) | what is louder, softer or cut off when many sounds play | volume, distance, echo, script commands | `0x140a271b0` and `0x140a27a40` ducking; `0x140a28510` mixer; `0x140a20960` categories; `0x140a4da10` meta sounds |
| 3 | What a clip sets off | 203 | 0 (0%) | effects and sounds that start at a moment of a clip: a character played in Castlemist would look and sound complete | timelines and markers in part | `0x1411af7c0` effect at a bone; `0x1411a7950` and `0x1411a4310` timelines |
| 4 | Effects on a character | 197 | 1 (0%) | which glow, aura, water splash or emote effect a character gets, and when it ends | skill effects by data | `0x141139d30` water; `0x14113bd80` buffs; `0x14113f3d0` emotes; `0x141142cd0` |
| 5 | Cameras * | 661 | 0 (0%) | the game's own camera: distance, height, smoothing, field of view, camera moves of mounts and skills | cinematic cameras, field of view of the live position | `0x140994d80` smoothing; `0x14099e020` the view from angle and window; `0x141347ba0` and `0x1418038e0`, the largest of the camera manager |
| 6 | Gadgets * | 488 | 7 (4%) | doors, chests, levers, break bars: kinds and when the state changes | states by name and the capture ring | `0x141375da0` a switch over 21 cases; `0x141379970`; `0x141357140` dynamic props |
| 7 | Homestead decorations * | 141 | 0 (0%) | how a piece is placed, turned, scaled and limited: a homestead editor needs it | the saved layout and where figures stand | `0x1413d55c0` placing rules; `0x1413d4920` check; `0x140d88900` handles to move and turn |
| 8 | Mounts and riding | 190 | 0 (0%) | where a rider sits, which clips both play, shared mounts: a rider on a mount in the viewer | mount shaders and dyes, move states | `0x14147e090` sockets of rider and mount; `0x14147f940` blend trees; `0x141480fd0` and `0x141484540`, the largest |
| 9 | Body motion | 38 | 0 (0%) | turning to a direction, tilting on slopes | speeds and blend trees | `0x14115aad0`, `0x14115cf70` speed; `0x141159f10` facing |
| 10 | Weapons and gear on the body | 212 | 0 (0%) | which socket a weapon hangs on, drawn or put away, what armor hides, the Sylvari glow | armor skins, back items | `0x14114bd10` sockets; `0x141162b70` model parts; `0x1411773e0` look |
| 11 | Content functions * | 350 | 1 (0%) | small programs in the content database: 92 kinds of action, 31 kinds of condition; they say why something happens | nothing | `0x14131c150` and `0x14131d0d0` the 92 kinds; `0x14131b6e0` the 31 conditions; `0x14131a2b0` compare |
| 12 | Map labels and floors * | 540 | 15 (10%) | the world map: which name shows at which zoom, area outlines, floors under the ground | markers and the picture tiles | `0x14097ea00` labels; `0x140989250` outlines; `0x140903130` floors; `0x1414e6070` tiles by floor |
| 13 | Last picture steps and light pass | 171 | 3 (4%) | glow, depth blur, soft shadows in corners, mirrors, edge smoothing: closer to the game's picture | colour filter, order of passes | `0x140d6b940` the chain; `0x140d6a0d0` list of steps; `0x140d81de0` light pass |
| 14 | Skill numbers | 197 | 0 (0%) | damage, time, range and buffs as the game writes them on a skill | names and pictures of skills | `0x140895040` and `0x140897900` facts; `0x1408c1c80` tooltip; `0x140892b90` |
| 15 | Map layers | 127 | 0 (0%) | groups of props that a map shows, hides or moves with an event: other states of a map | nothing (gw2-map-layers is about shaders) | `0x141408740` show and hide; `0x141403260` clips; `0x1414041d0` blend; `0x141406770` effects |
| 16 | Effect player | 206 | 7 (10%) | an effect's models, materials, sounds and decals in time | skill effects, about a tenth of the code | `0x141358e20` start; `0x141360310` decals; `0x14136aa60` picture in picture; `0x141365e70` models |
| 17 | Shots | 71 | 1 (5%) | arrows and fireballs: path, speed, start point on the weapon | almost nothing | `0x141420b70` path; `0x141421fd0`; `0x14116f200` start point |
| 18 | Leg and look rules | 102 | 4 (10%) | feet on slopes, hands on weapons, the rest of the chains | aim settings, leg groups | `0x140d2acd0`, `0x140d32b00`, `0x140d28b70` |
| 19 | Music and map sound | 239 | 10 (11%) | which piece plays next, how one fades to another, sound of a region | areas, tunnels, rivers, day and night | `0x140a293f0` insert; `0x140a2a760` stop; `0x140a51100` player; `0x1411b3330` region |
| 20 | Skin textures and body builds | 164 | 5 (6%) | how skin, face, hair and armor pictures are joined, scale of bones | atlas layouts, most of the order | `0x1412e92e0`, `0x1412e8500` variants; `0x1412ee1e0` and `0x1412ee7f0` pictures |
| 21 | Joining armor meshes | 51 | 0 (0%) | how pieces become one mesh and how one model hangs on another: seams, bones, cloth | cloth weights, back items | `0x140d49fe0`, `0x140d4c190`, `0x140d4e650` cloth; `0x140d348c0` linking |
| 22 | Dyes | 229 | 0 (0%) | which slot has which channel, and what the dye window hides | the dye math, mounts, infusions | `0x14032c2a0` slots; `0x140327060` |
| 23 | Portraits and preview | 111 | 0 (0%) | the exact camera and light of the game's item and portrait pictures | light and pose of the preview | `0x1402f6fd0` portrait camera; `0x1406c0af0` |
| 24 | Decals on the ground | 68 | 1 (1%) | rings and marks of skills laid over ground and props | the fixed decals of maps | `0x1415698e0` cut from faces; `0x141565aa0` from the ground grid |
| 25 | Lights in models and maps | 123 | 3 (2%) | lamps and fires: how they flicker, how many shine at once | the lght list and its colours | `0x140c9ab00` curves; `0x140b0fc50` choice of the best; `0x140d0d220` in models; `0x140d41920` |
| 26 | Moving through the world * | 1175 | 5 (13%) | jump, fall, slide, glide, swim as the game computes them: a true walk mode | the large evaluators; speeds | `0x14142ec20` and `0x14142fae0`; `0x14128d9f0`; the package evaluator |
| 27 | Collision * | 725 | 10 (4%) | what a character stands on, step height, steep slopes, moving platforms | terrain, props, hulls | `0x1410afb70` and `0x1410aabc0` characters; `0x1410bb1a0` moved bodies; `0x1410c84d0` scene |
| 28 | Props | 116 | 10 (21%) | when a prop animates, sleeps or is swapped | placing, overrides, distances | `0x140c7fc40` frame; `0x140cbb500`; `0x140cb9060` |
| 29 | Water | 67 | 4 (22%) | rings, clear shallow water, waves by distance | surface, colours, planes | `0x1410e1550` parts; `0x1410e41e0` edge fade; `0x1410e3530` mesh |
| 30 | Guild emblems | 59 | 0 (0%) | put an emblem together from its layers and colours, on banners and armor | nothing | `0x14136d240` and `0x14136cee0` the emblem itself; `0x1404fee40` preview |

Not in the list because they were just read: the small map parts and the small model parts
(`gw2-engine-map-parts`, `gw2-engine-model-parts`). Also not in the list, because it is being read: how
creatures choose their skills (`ChCliContentDirection`, 133 functions).

**Read since then** ([gw2-engine-agents.md](gw2-engine-agents.md)): all of `Gw2\Engine\Agent`, the rest of `Gw2\Game\AgentView`,
`Gw2\Game\AgentSelection` (123 functions, about 100 read), the name plates (`AsInfoBarFloating`, 51), `Gw2\Game\MapCompletion` (30)
and the sound filters (`AuDsp`, `AuDspPresetManager`, `AuReverb`: 141, about 100 read). The sums above the table in "How much we have read" are from before.

Next after these, middle: `Environment` (29% of its bytes known), instruments and MIDI, the cinema renderer,
circles for aiming on the ground, text layout, far copies of the terrain, markers.

## The areas planned first

| Area (place in the list) | Functions | Already covered | Where to start |
| --- | --- | --- | --- |
| Sound engine (2) | 1323 | 16, 2% of the bytes | `0x140a271b0` and `0x140a27a40` ducking; `0x140a28510` mixer; `0x140a20960` categories; `0x140a4da10` meta sounds |
| Gadgets (6) | 488 | 7, 4% of the bytes | `0x141375da0` a switch over 21 cases; `0x141379970`; `0x141357140` dynamic props |
| Homestead decorations (7) | 141 | 0, 0% of the bytes | `0x1413d55c0` placing rules; `0x1413d4920` check; `0x140d88900` handles to move and turn |
| Content functions (11) | 350 | 1, 0% of the bytes | `0x14131c150` and `0x14131d0d0` the 92 kinds; `0x14131b6e0` the 31 conditions; `0x14131a2b0` compare |
| Cameras (5) | 661 | 0, 0% of the bytes | `0x140994d80` smoothing; `0x14099e020` the view from angle and window; `0x141347ba0` and `0x1418038e0`, the largest of the camera manager |
| Map labels and floors (12) | 540 | 15, 10% of the bytes | `0x14097ea00` labels; `0x140989250` outlines; `0x140903130` floors; `0x1414e6070` tiles by floor |
| Moving through the world (26) | 1175 | 5, 13% of the bytes | `0x14142ec20` and `0x14142fae0`; `0x14128d9f0`; the package evaluator |
| Collision (27) | 725 | 10, 4% of the bytes | `0x1410afb70` and `0x1410aabc0` characters; `0x1410bb1a0` moved bodies; `0x1410c84d0` scene |

Seen while making the map, and a help for the start:

- **Content functions.** Two switches list everything: 92 kinds of action (one switch makes them ready, one runs them)
  and 31 kinds of condition. The checks in `ConFunCliConditions.cpp` name 20 conditions in plain words
  (has a buff, is on a mount, place, progress, endurance). That gives a dictionary for the content database.
- **Sound.** `AuDucker.cpp` is 9 functions: a short read that should say how one sound makes others softer.
  `AuCategories.cpp` holds a debug print that names each part of a sound's final volume.
- **Cameras.** Two systems: the old one in `WorldView\WvCamera.cpp` and a newer one, `DynamicCamera`, which is
  fed from the content database (`DynamicCameraManagerAdapter.cpp`). Read the second one for file data.
- **Collision and movement** are the largest (1,900 functions). `gw2-proofs-movement` has the three big
  functions; begin with what calls them.

## Using the map

The index, the text and the lookup tool stay on the PC that made them, because the text is the game's own
code. Never commit or quote it. Notes may hold addresses, facts in our own words, and our own labels.
The tool's `README.txt` shows the commands. An address is only good for the program file named at the
top: after a game update, find the place again by its error text.

## Open

- About 5,900 functions have no file and about 12,000 only a guess.
- Calls through tables of functions are listed only as "stands in table X", so lists of callers are not complete.
- The test above only covers functions that name a file. Files without error checks are not measured.
