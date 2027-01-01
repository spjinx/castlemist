---
id: gw2-engine-gadgets
type: research
title: "Things in the world that act: gadgets, homestead decorations, moving props, doors and map states (2026-12-30)"
topics:
  - terrain-world
  - animation
  - binary-formats
confidence: high
validation: partially-validated
provenance:
  - Static reading of the game program Gw2-64.exe, build of 2026-12-17 (never run, never changed)
  - Retail Gw2.dat of 2026-12-22, all 289 map files, all objects of content types 16, 27, 30, 42, 199, 272, 273 and 298
  - The 1,261 models of all homestead decorations, and a random sample of 4,000 placed map props
  - The public decoration list of the game's web API
implementation:
  - include/castlemist/format/decorations.h
  - include/castlemist/world/piece_sounds.h
  - include/castlemist/world/homestead_lookup.h
  - src/render/world_states.cpp
  - src/render/world_rest.cpp
samples:
  - fileId:699357
  - fileId:90074
  - fileId:90276
  - fileId:3376931
  - fileId:2263889
---

# Things in the world that act (2026-12-30)

This note says what makes a gadget, a decoration or a map prop move, light up, open or hide: which data
feeds it, what the server decides, and what the client does by itself.

**PROVEN** = read in the program and checked against the data where the data can show it. **LIKELY** = good
signs. **OPEN** = not settled. Numbers like `12f1e0` are places in the program (add 0x141000000; six digits
starting with `c` or `d` add 0x140000000). Nothing here was tried in the running game.

## In short

| Question | Answer | Verdict |
|---|---|---|
| Who picks a gadget's clip? | The server sends its name. Only magic doors, story portals and gathering nodes pick it on your computer | PROVEN |
| Does a clip start at a random moment? | No. It starts at the age of the state, so everybody sees the same moment | PROVEN |
| What plays a map prop without a clip name? | Its clip `zeropose`, for ever. In about 1 of 47 props that clip **moves something** | PROVEN, the share is an estimate |
| Can the files tell which placed prop is a gadget? | No. The server sends the prop's number | PROVEN |
| Can the files tell which prop is a platform or a lift, and its path? | No. The path is on the server | PROVEN |
| Can the files tell which props come and go with an event? | Yes, in part: map layers (section 6) | PROVEN |
| Tool, metadata and volume props | The lists are empty in all 289 maps, and the loader does not read them | PROVEN |
| Homestead decorations | Every field is known but two (section 3) | PROVEN |

## 1. Props that stand on a map

**Every prop plays a clip** (`cba0d0`, `cba710`, `ce8c10`). The clip is the one the placement names, else
`zeropose`. If the model has no clip of that exact name, the parts `zeropose04` (start) and `zeropose08`
(loop) are used. It loops for ever, unless prop flag 0x2 says once. Props of the instance list
(`propInstanceArray`) never get a clip.

**Many rest clips move.** Castlemist shows such props standing still. (Not any more: the count below, then section 7.)

| Placed props with no clip name (random 4,000 of 1,050,810) | In the sample | On all maps, about |
|---|---:|---:|
| bones move | 86 (2.2%) | 22,600 (18,000 to 27,000) |
| only a glow or a sliding picture | 30 | 7,900 |

Examples: model 699357 (279 times in Divinity's Reach), 90074 (260 times in Metrica Province), 74344 (114
times in the Ascalonian Catacombs), 90276 (66 times in the Eternal Battlegrounds, moves 270 units).

**All of them counted** (2026-12-30, every prop of the 289 maps; `render/world_rest.h`): 1,050,810 props can play the rest clip.

| What the rest clip changes | Props |
|---|---:|
| a part that is drawn moves | 17,826 |
| a part stands elsewhere than in the file, and stays there | 16 |
| a glow or a picture goes by it | 18,063 (17,089 change as it runs) |
| the diffuse picture slides | 1,305 |
| particles, lightning or streaks go with a joint of it | 5,309 |
| **any of these goes on** | **32,794** |
| of them play it once (flag 0x2) | 2,819 |

A prop can be in more than one row. The sample above counted every joint that moves; here a joint counts only when something
that is seen hangs on it. So 74344 has no mesh and moves its dust alone, and in 90276 the particles move and the disc stands.
Of 1,310 homestead decorations 96 have such a clip: 74 move parts, 22 only glow or slide.

**The flags.** The program holds a list of names (`0x1425b2060`). The file's bits 0 to 19 are the same bits:

| File bit | Name in the program | Placed props | What it does |
|---|---|---:|---|
| 0x2 | NO_LOOP_ANIM | 203,453 | clip plays once |
| 0x4 | ANIM_ON_WATER | 110 | floats and tilts with the waves (`cb9ca0`) |
| 0x10 | DROP_LOD_2 | 89,813 | hidden beyond its second LOD distance times its scale |
| 0x20 | STRIPPED_DECAL | 92,598 | |
| 0x80 | DISABLE_LOD | | always the finest mesh (by its name) |
| 0x800 | NO_SHADOWS | | casts no shadow (153,125 with the two other lists) |
| 0x1000, 0x2000 | NO_REFLECTION, NO_CULL | | |
| 0x8000 | MOVING_NAV_MESH | 963 | its walkable shape moves along (by its name) |
| 0x10000 | OVERRIDE_LOD | | own LOD distances |
| 0x80000 | DETAIL | | only with Environment on Medium or High |

The names after bit 19 are moved to other places in the file: 0x100000 NO_INSTANCING, 0x200000
FORCE_DYNAMIC_SHADOW, 0x400000 CUSTOM_CULL, 0x800000 PER_SUBMODEL_CONSTANTS, 0x1000000 NO_CUBE. INVISIBLE and
FROZEN exist only while the game runs. No flag says "door", "gadget" or "platform".

Props fade in and out over about a second. There is no rule for day or night and no random start. A
prop's clip starts when the prop loads.

## 2. Gadgets

The program has 18 client classes (`378360`) and 9 classes that show them (`127140`).

| Kind | What it is | Clips | Who picks the clip |
|---:|---|---|---|
| 1 | **armor stand** | the figure holds one pose, `statuesalute` if none is set | the layout or the server |
| 3 | capture point | `white`, `blue`, `red` | server |
| 4 | chest | `close`, `open`, `loot` ... and a glitter while there is loot | server; the glitter is yours alone |
| 9 | **magic door** (homestead door) | `zeropose`, then `open` or `close` | **your client** (`37df40`): owner, party, squad, and the setting for group invites |
| 10 | meter | `fill` stands at the value, then `full` or `empty` | client, from the server's value |
| 16 | boss that is a prop | `alert`, `death`, `lurk`, `unlurk`, at the server's speed | server |
| 17 | story portal | `nogo`, `zeropose`, `loading` | **your client**, from your story |
| 18 | a thing with its own rule for use | can be used only while the clip is not `off` | server |
| 19 | gathering node | `on` while you can gather, else `off` | **your client** (`37f4e0`); the server may send other names |
| 23 | turret, siege weapon | turns to its aim | server |
| 25 | **weapon display** | the stand plays `on` with a weapon, `off` without; the weapon plays `drawna` to `drawnf` | server sends the letter |
| 5, 6, 8, 11 to 14, 24 | own rules for use, plain look | the server's clip | server |
| all others | plain | the server's clip | server |

- **Kind 1:** the figure hangs on joint `root` of the stand, moved by its pose (a table in type 16), else by
  (-8, 5, -10). See [gw2-saved-looks.md](gw2-saved-looks.md).
- **Kind 9:** its look is a door skin (content type 42, 7 of them). It has four dye channels. A channel takes
  your dye, else the skin's. It can carry an effect named "teleport".
- **Kind 25:** the weapon hangs on joint `attachpoint`, moved by weapon type.
- **All kinds:** the model gets a few values each frame that its script can read: health, highest health, whose
  it is. A new size is reached smoothly in about a second.
- **A click** only sends "use" to the server (`0x140319160`). The client checks a few things first, such as
  the gathering tool. The answer, a new clip name, comes from the server.
- **Health and hits** come from the server too, so a breakable thing breaks when the server says so.

**What the content object (type 199) holds**

| Offset | Meaning | Verdict |
|---:|---|---|
| 56 | kind | PROVEN |
| 104 | size, 1 in all decorations | PROVEN |
| 112 | a **sound script** (AMSP) for the model's sounds; 469 of the 1,310 decorations have one | PROVEN |
| 120 | model | PROVEN |
| 136 | flags; 0x800 = you can walk through it (fish, grass, leaf pile, fog) | LIKELY |
| 144 | how near you must be to use it: 150 for most, 70 for seats, 600 for 8 | PROVEN |
| 232 | team | PROVEN |
| 240, 244 | texts for the use key | LIKELY |
| 336 | seats (type 298) | PROVEN |
| 360 | 3.0 on 5 doors and gates only | OPEN, perhaps seconds |

There is **no** clip name in it. So the files tell which states a gadget has, not which one it starts in.

**Seats** (type 298): a list of seats, 224 bytes each: the sitter's joint (+8, `root`), the joint on the
furniture (+16, `mounta`, `mountb`, `mountc`) and a turn in degrees (+204). 22 decorations have them: chairs have one, benches and
sofas two, stools four directions. The piano, the drum set and the greenhouse are in the list too.

**A gadget can be a map prop.** The server sends a 64-bit prop number, and the client then uses the prop that is
already on the map (`129fc0`). No file holds that pair. So `gw2-proofs.md` §2.6 is settled: not in the client's
data.

## 3. Homestead decorations

Content type 30, 1,310 objects. The guild hall ones are 1,149 of the 1,621 objects of type 27.

| Offset in type 30 | Meaning | Verdict |
|---:|---|---|
| 40 | number, the `id` in a layout file | PROVEN |
| 48 | the gadget (type 199) | PROVEN |
| 56 | 0; 80 on the 13 race traps and turrets; 1 on 3 hologram makers. A level | LIKELY |
| 64 | model | PROVEN |
| 72 | 0 to 4; 1 on basic guild furniture and siege | **OPEN** |
| 80, 88 | clips of the ghost while you place it: `red` not allowed, `blue` allowed | PROVEN |
| 96 | clip it plays once placed: 10 decorations, below | PROVEN that it is a clip, LIKELY that it is played at once |
| 104 | clip while you place it (`placement`, `on`) | PROVEN |
| 112 | flags, below | PROVEN |
| 120 | categories (tags, type 160) | PROVEN |
| 136 | what unlocks it | PROVEN |
| 144, 148, 152 | name, description, icon | PROVEN |

**Flags:** 1 = shows words you wrote (Basic Commemorative Statue, Signpost, Grave Marker). 2 = not released: all 57 are
missing from the web API, and all 1,253 others are in it. 4 = must be a real gadget. 8 = not smaller than two thirds.
16 = not larger than 1.5.

**Clip at offset 96:** `on` for Seer Tome (Open) 1245, Uzolan's Mechanical Orchestra 142, Djinn Launching Device
148, the racing projectors 301 and 775, Raven Spirit Statue 45 and Branded Devourer Monument 283; `areas` for Seance
Candle 40; `zeropose` for Forged Brazier 475 and Forged Pylon 747.

**Other model.** Six decorations have one model in type 30 and another in their gadget: the
fish 1066, 1067 and 1068, the plants 1070 and 1074, and Graveyard Fog 950. The game shows the gadget's model when
it places a real gadget, and the other one when it places a plain prop. The server picks one of the two (LIKELY).

**How a decoration sounds.** The model itself seldom names a sound script: 4 of the 469 do. The gadget does (+112).
Checked on all 438 scripts, by running them as in [gw2-map-audio.md](gw2-map-audio.md) (PROVEN on the data, unless
marked):

- Most scripts hold a **small, a middle and a large** version of their sounds. The first handler compares the size the
  piece was placed with against two numbers the script stores: below 0.7 small, above 1.75 large.
- 162 scripts ask whether the piece stands outdoors. Castlemist answers yes.
- Loops start with the script or with a clip's cue, so a lamp hums only in `on`. Many single calls repeat: the handler
  waits a drawn time and starts the sound again.
- 403 of the 469 keep sounding in at least one state. The other 66 have only sounds that are heard once.
- Playing every loop of a script at once, as for a map's own prop, would give 308 of them all their sizes together,
  and 161 nothing.

**States.** 154 homestead and 137 guild hall decorations have two states or more; 118 and 111 of them `on` and `off`, 51 and
45 `open` and `close`. What differs in the homestead's: hidden parts (85), bones (74), particles or lights (75), materials (46; on 14
nothing else). On 17 nothing we can draw. A light's strength is a track of the clip (kind 4) on 62 of 64 lights
that change.

**At rest.** No file says which state a placed piece is in: the server does. The picture of `zeropose`, or of the model as it
is stored, is the same as `off` or `close` on about 60 of the 154, as `on` on about 36, as both on 14, and as none on 23.

**Dyes.** Four decorations (143, 385, 927, 1085) have materials that can be dyed, but neither the object nor the
layout file names a colour. The doors do: the skins 1 and 3 to 7 dye in all four channels, skin 2 (3376931)
in none. A door skin holds its colours and, for each, the dye's cloth, leather or metal shade. No layout file names a door.

**The most you may place** (250 for 1,239 of them) is in the web API, not in type 30.

**What moves** (a first count; 96 with the count of section 1). Of the 1,261 models, 211 have particles, 70 lights, 73 cloth, 264 a clip besides `zeropose`, and
119 both `on` and `off`. The rest clip moves something in **76 decorations**:

- 67 move parts: Windmill Wheel 430, Elonian Windmills 557 and 755, all balloons (234, 328, 445, 619, 685 ...),
  Clock Tower Gear 254, Brasswork gears 925 and 931, Bat Lanterns 597, Kodan Fish Tank 279, Whale Hologram 915,
  Red Lantern 58, Crystal Prism 459, the haunted furniture 345, 532, 718 and 770.
- 9 glow or slide: Campfire 750, Square Firepit 384, Woodfire Grill 701, Spooky Cauldron 559, Meditative Stone
  Lantern 826, Verdant Light 1179, Infinirarium Deck 50, Brasswork Wall 924, White Mantle Turret 1103.

That a placed decoration really gets `zeropose` is LIKELY: the server sends the name.

**Placing**

| Rule | Value |
|---|---|
| Size | 0.2 to 4.0, the same in all three directions; flags 8 and 16 make it narrower |
| Turn | free, or steps of 45° with a key held |
| Move | free. No grid and no snapping to other pieces was found in the handles (`d85520` to `d8bc20`) |
| Where | inside the map's allowed zones and outside its forbidden ones (cylinder, ball, or an outline with floor and top) |
| How many | a limit in all, one per decoration, and one for how many of a category may stand close together |

**The layout file.** `pos` **and** `rot` must both be there, or the game skips the piece without a word (`4942a0`). A missing `scl`
is 1. One unknown number stops the whole load. `type` is 0 for a homestead (type 30), 1 for a guild hall (type 27),
2 for both. A type 27 object has its number at +40, its gadget at +248 and its model at +264.

## 4. Props the server puts in

Some things are neither map props nor gadgets (`DypCliContext`, all 38 functions). The server sends model,
sound script, place, turn, size, look, what you bump into, and a clip name, which plays at once. No file
holds a list of them.

## 5. Platforms and lifts

A moving platform is a shape you can stand on, tied to a gadget or a server prop. The path (points, speeds, times, 25 steps a
second) is on the server. The client gets the start, then again and again the next place and the time to get there,
and slides (`050580`). No reader for a path in a map file exists. What **can** be read: a lift that is a
clip of a map prop, since that is an ordinary clip.

## 6. Map states: what comes and goes

The older notes said a map holds only layer numbers. That is not the whole of it: a layer also lists **tags**.

- `laye` gives each prop and light group a set of layers. 37,143 records are on a layer with a tag, and 268 tags are used.
- Content type 272 (496 objects) says what to do with a tag: show (320 times), hide (500), play a clip (203), or
  blend (1). It touches **37,111 props on 79 maps**. 10,763 props on 18 maps get a clip that way: `repair`, `on`,
  `off`, `flicker`, `demolish`, `rebuild`.
- Content type 273 (159 objects) is a **switch**: a list of states of which one is on. 282 switches touch props, on 65 maps.
- The server says which states are on when you arrive and when they change (`406770`). The change fades for half a second.

So the files know the states, but not which one is on. Castlemist draws all of them at once. That is at least 6,100
props too many, on 15 maps:

| Map | Props too many | Of |
|---|---:|---:|
| Seared Borderlands 3839724 | 1,081 | 4,805 |
| Eternal Battlegrounds 2263889 | 908 | 5,424 |
| Map file 1885693 | 894 | 5,371 |
| Alpine Borderlands 1918037 and 1799855 | 599 and 596 | |
| Windswept Haven 1843274 | 568 | 3,210 |
| Isle of Reflection 2648082 | 388 | |
| Lost Precipice 1256064 | 225 | |
| Desert Borderlands 1647236 and 2112733 | 222 each | |
| Yong Reactor 2645805 | 177 | |
| Gilded Hollow 1255378 | 169 | |

In the World versus World maps these are three building styles of a keep on one spot (that they stand for the three teams is
LIKELY, 75 %). Festivals come on top: 10,493 props on 17 maps, see [gw2-engine-map-drawing.md](gw2-engine-map-drawing.md) §1. Kaineng Overlook
(2646104, 2645519) has 17 switches for lights that are on, flicker or are off.

## 7. What Castlemist shows differently

Best first. "Work" is a guess for Castlemist.

Built since: map props play their rest clip, with their glow, sliding pictures, particles and streaks; decorations play their rest clip or their own, can be switched, sound, and show the gadget's model; guild
hall layouts open; a piece without `rot` is skipped; the homestead's doors wear the dyes of their skin.

| What a viewer sees | Our side | Example | Work |
|---|---|---|---|
| In an export, map props that move at rest stand still | `src/exportgltf/world_manifest.cpp` writes only named clips | Divinity's Reach, model 699357 | medium |
| In Materials, a prop with bones and a clip of its own glows as stored | `src/render/world_view.cpp`: those go by the clip in the In-game look only (29,452 props have a clip of their own) | | small |
| A light flickers with its prop's clip, but does not move with its bone | `src/render/world_lights.h`, `LightRun` (863 props have such a rest clip) | | small |
| A part that comes and goes in the rest clip stays as it is at the start (123 props, 15 models) | `src/render/world_view.cpp`, `rest` | | small |
| All states of a map at once | layers are read, not used | Eternal Battlegrounds, Windswept Haven | medium: a list of states per map |
| Far props that should be gone are still there | no code for flag 0x10 | 112,025 placements of all lists | small |
| A shown weapon does not play `drawna` | | | small |
| 152 floating props do not float | how they move is read, how high a wave stands is not ([gw2-engine-map-drawing.md](gw2-engine-map-drawing.md) section 7), and our water is flat | | open |

Size, turn, particles and lights of a decoration are already right.

## 8. The owner can settle these

| Look at | What it settles |
|---|---|
| Place a windmill, a balloon and a campfire. Do they move? | that the server sends `zeropose` |
| Click a placed lamp or brazier. Does it go on and off? | whether `on` and `off` can be used at home |
| Open one of the iron doors and wait. Does it close after 3 seconds? | type 199 +360 |
| Hold Shift, Ctrl or Alt while turning a piece | which key gives the 45° steps |

## 9. What was read

1,286 functions in this area. All of the map prop loader (116), the server's props (38), the layout and zone code, and the gadget classes
(152) were read. So were the
large ones of the gadget view (180), the placing code (70), the handles (68), the map states (127) and the
gadget client (225). The rest of those are tiny: lists, memory, and handlers that pass a message on. Of the 149
functions of the movers, the key ones were read. Of the world map markers (27), names and texts.

**Open:** type 30 +72; type 199 +360; where the web API's largest number comes from; which prop is which gadget or
platform (needs a recording of the server's messages); what `STRIPPED_DECAL` does.
