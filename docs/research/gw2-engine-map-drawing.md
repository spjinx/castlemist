---
id: gw2-engine-map-drawing
type: research
title: "Map states, decals, lamps, props and water: how the game puts a map together (2026-12-30)"
topics:
  - terrain-world
  - materials-shaders
confidence: high
validation: partially-validated
provenance:
  - Static reading of the game program Gw2-64.exe, build of 2026-12-20 (never run, never changed)
  - Retail Gw2.dat of 2026-12-22, all 289 map files, all objects of content types 272 and 273
implementation:
  - src/render/world_lights.cpp
  - src/world/load_world.cpp
  - src/world/decal_mesh.cpp
samples:
  - fileId:191000
  - fileId:191265
  - fileId:1843274
  - fileId:2263889
  - fileId:1498798
  - fileId:3748908
---

# Map states, decals, lamps, props and water (2026-12-30)

**PROVEN** = read in the program, and checked against the data where data exists. **LIKELY** = one good sign.
**OPEN** = not settled. Numbers like `c98a80` are places in the program (add 0x140000000). Units: 1 = 1 inch, up is -Z. Nothing was tried in the running game.

## In short

- **A map file holds every festival at once.** Castlemist showed all of them until 2026-12-30 (section 2). Lion's Arch has 2,219 festival props too many (Halloween 1,905), Divinity's
  Reach 2,067 (Wintersday 1,078, Lunar New Year 726). They are switches in the files, so they can be turned off.
- **A map state only touches props, their lamps and a few sounds.** Never terrain, weather, water or decals.
- **A lamp has a day and a night setting**, mixed by the hour (PROVEN). The game shows at most 63 lamps, picked around the
  spot you look at. Up to 3 spot lamps cast shadows.
- **150 small water surfaces on 19 maps**, for example in Guardian's Glade. The Map Window draws them since 2026-12-30.
- **Decals** stay on for ever; the ones from spells are limited to 100 and the oldest goes first.

## 1. Map states

### What a state can do

A map gives props and lamp groups layer numbers, and some numbers carry a tag. An **effect** (content type 272, 496 of
them) says what happens to a tag (`1408020`). A **switch** (type 273, 159 of them) is a list of effects of which one is on.

| Effect does | Code | What you see |
|---|---:|---|
| show | 0 | prop fades in, straight line, **0.5 s** (`1403a90`) |
| hide | 1 | prop fades out, 0.5 s, then it is gone |
| play a clip | 2 | the prop plays that clip, for example `on`, `flicker`, `off`, `repair` |
| blend | 3 | mixes clips by a number, used once |

- **Collision** goes with the prop, unless the effect has bit 0 at +0x48 set (50 of 496): then you still bump into it.
- **Lamps** with the tag go on or off with show and hide. The lamp then fades for 1 s.
- **Sounds:** 9 effects also turn a sound area on or off. All 9 belong to guild halls.
- **Nothing else.** The program has no code here for terrain, light of the sky, weather, water or decals.
- A clip knows when it began. If you come later you join in the middle of it.
- Blend numbers come from a small formula: a + b, **a - b**, whole number, number, and three values of the guild that owns
  the hall. Which guild values these are is OPEN.

### The order

1. The map loads. **Every prop is visible, every lamp is on.** A prop with no order from the server stays that way.
2. The server sends a list of effects (`1406770`). The program goes through it from the last to the first. Of each switch only
   the last one sent counts.
3. Later changes come one by one (`14071e0`). Nothing is undone first: the new state must hide what the old one showed.
   That is why states carry long hide lists.
4. When you leave, hidden props are shown again.

Besides states the server can change single things (`136f1f0` to `136f710`): one sound area, one decal, one lamp group (colour or
strength, over a given time), one weather zone (on, off or a share, over a given time). Nothing for terrain or water.

### What is in the files

288 of 289 maps have layers. 79 maps have props under an effect, 37,111 props in all. 67 maps have at least one switch,
296 uses together:

| Kind of switch | Uses | Props | How to tell |
|---|---:|---:|---|
| on / off | 162 | 18,395 | two states: one shows all, one hides all |
| versions | 98 | 13,641 | each state shows its own set and hides the rest |
| always there, with a clip | 22 | 2,493 | every state shows all; only the clip differs |
| clip only | 12 | | no show and no hide at all |
| lamps only | 2 | | |

116 effects are in no switch. Most come in twins: one shows a tag, the other hides the same tag. Treat such a pair as an
on / off switch (Hearth's Glow has 14 effects like that, Bjora Marches 22).

The 2,449 props that have "show" but never "hide" are **always there**: every state of their switch shows them.
They are neon lights of New Kaineng City and Kaineng Overlook that go on, flicker or off.

### The festivals

The names in the files are codes. We made pictures of the props of each switch to see what they are.

| Switch (code, number) | What it is | Maps (props) |
|---|---|---|
| `G2iza.sO5Pp` (75) | **Halloween**: pumpkins, candy corn, scarecrows. PROVEN by picture | Lion's Arch 1,905, Guild Initiative HQ 1,905, Queensdale 526, Heart of the Mists 360 (two files), Metrica Province 184 (two files), Plains of Ashford 168, Wayfarer Foothills 113, Caledon Forest 71 |
| `ZkHqR.tMoC0` (37) | **Wintersday**: gifts, bows, trees. PROVEN by picture | Divinity's Reach 1,078 |
| `G2iza.AfWL7` (34) | **Wintersday** | Heart of the Mists 442 (two files) |
| `ZkHqR.05Wjn` (11) | **Lunar New Year**: red lanterns, gates. PROVEN by picture | Divinity's Reach 726 |
| `ZkHqR.BWPaB` (71) | **Dragon Bash**: dragon posts, dragon figures, banners, on the maps of the Dragon Bash arena. LIKELY (90 %) | Hoelbrak 625, Dragon Arena 625, 6 each in Dragon's End and Harvest Temple |
| `ZkHqR.tP5zD` (145) | **Birthday**: cakes, party hats, balloons. PROVEN by picture | Lion's Arch 244 |
| `ZkHqR.QC2U/` (94) | tents, white bows, balloons, jungle plants: Four Winds or the Queen's Jubilee. LIKELY (75 %) | Divinity's Reach 183, Lion's Arch 70, Guild Initiative HQ 70 |
| `ZkHqR.YgFnj` (22) | tents, balloons, jungle plants: another summer feast. LIKELY (70 %) | Divinity's Reach 151, Hoelbrak 12, Dragon Arena 12 |
| `ZkHqR.eEz3I` (29) | balloons in Rata Sum: Super Adventure Festival. LIKELY (70 %) | Rata Sum 48, Primordus Rising 48 |

Together **10,493 props on 17 maps** that are not there on a normal day.

### The versions

At least 6,100 more props on 15 maps stand on top of each other, because all versions are shown (table in
[gw2-engine-gadgets.md](gw2-engine-gadgets.md) §6). What the versions are:

- **World versus World** (7 maps): three building styles of each keep and tower: brown, light stone, dark blue. State 0, 1 and
  2 have this order on the three maps we looked at (Eternal Battlegrounds, Alpine and Seared Borderlands). That they stand for the three teams is LIKELY (75 %). In Seared Borderlands the middle style is made of
  plain grey test blocks, so do not start with it there.
- **Guild halls** (4 maps): not built, half built, being built (clip `rebuild`), done (clip `on`). Decoration levels too.
- **Yong Reactor** 2645805: whole, or full of rubble.
- **Lion's Arch** `SIrRg.qt02s`: building site or finished statue.

## 2. Recipe: choose a map's state

**Read.** For each map take the `laye` chunk, the tags on its layers, and all effects whose tag is used here.

1. Make one row per switch that touches a prop or lamp of this map. Add one row per twin of single effects.
2. Row name: the festival's name if the switch is in the table above. Else what it does: "Version 1 of 3", "On / Off",
   "Lights: on, flicker, off", and the number of props. The code goes in the tooltip.
3. Sort: festivals first, then versions, then on / off, then clips. In each by number of props.

**What is on at the start** (our choice; the files do not say what the server sends):

| Kind | Start with | Why |
|---|---|---|
| festival | **off** | not there on most days |
| guild hall | the state with clip `on`, else the one that shows the most | the finished hall |
| other versions | state 0; the same number for all rows of the map | one set of keeps |
| on / off, not a festival | shown | this is what the map file says |
| clip | `on`, else `zeropose` | |

Two buttons are enough on top: "Normal day" (the table) and "Everything" (today's view).

**What changes.** Set the props by GUID, 0.5 s fade. Lamps: 1 s fade. Play the clip from its start. Take hidden props out
of collision, shadows, picking and export too. When the user picks another state, apply only that state: its own lists undo the last one.
Decals wait for their props in the game (`c56710`), but no state hides a decal, so a pumpkin's shadow mark may stay: that is right.

**Size of the lists** (switches, props under them): Windswept Haven 11, 3,017. Lion's Arch 4, 2,230. Divinity's Reach 4, 2,138 (2,067 without doubles).
Isle of Reflection 9, 1,762. Seared Borderlands 7, 1,656. Arborstone 10, 1,647. Alpine Borderlands 7, 1,571. New Kaineng
City 18, 1,546. Eternal Battlegrounds 16, 1,368.

**Built 2026-12-30** (`world/map_states.h`). The Map Window, the exports, `gw2dat_cli world` and the cinematics start with a
normal day. New facts from building it:

- **Sound areas** (type 106) that belong to an effect list their tags at `+0x50` (pointer) and `+0x58` (count). Exactly 4 areas
  have any, and they are the ones of the 9 sound effects.
- **Collision goes by the prop's own number.** A collision hull's token is the number of its prop, also for the copies of
  `propInstanceArray`, which have theirs in `origGuidArray`: 4,393 of 4,393 hulls match on Alpine Borderlands, 5,311 of 5,311 in
  Gilded Hollow.
- A layer number is word x 32 + bit: `layerIds` in the `laye` chunk is a bit mask, not a list.
- On a normal day 601 of the 6,817 props of Alpine Borderlands are away.

## 3. Order of a frame

Weather and hour, areas, sound, decals, rivers, water, zones, lamps, shadows, terrain, mirror pictures, props (`c3aa00`).
The view distance is the smaller of the weather's and the setting's.

## 4. Decals

- **Mesh** (`1569530`): the faces of ground and props inside the box are cut at its 6 planes and lifted by **1 unit** along the box's
  normal. Faces that look away are left out. More than 65,535 corners: not drawn.
- **Height grid** (flag 0x2000 and a grid of 2 × 2 or more): (grid + 2)² points, each on the highest face below it. 36 decals.
- **Reach:** drawn within half the view distance of the camera, at least 6,144 units. In groups of 3,072 units and one material.
- **Number:** map decals have no limit. Decals from skills: **100**, the oldest goes at once (`156c730`).
- **Fade:** none in this code. The material gets the age and does it.
- **Moving picture** (`15771f0`): slides (speed × time), turns, and grows and shrinks between two sizes. The same code as for models.
- A decal waits until all its props are loaded.
- **Counts:** 2,498 decals on 141 maps, 4,789 links to props. Most: Xunlai Jade Junkyard 329, Divinity's Reach 137, Caledon Forest 119.

| Flag | Decals | Meaning |
|---|---:|---|
| 0x2 | 95 | moving picture; 84 of them have a speed or turn that is not zero |
| 0x8 / 0x10 | 1,452 / 939 | not on terrain / not on props |
| 0x20 | 1,158 | drawn even when decals are switched off in the settings |
| 0x80 | 142 | hidden until the server turns it on |
| 0x100 | 12 | the surface's own normals |
| 0x1000 | | the size changes differently in both directions |
| 0x2000 | 38 | height grid |
| 0x1, 0x4, 0x200, 0x400, 0x800 | 270, 508, 196, 1,757, 1,728 | passed on to the drawing code; meaning OPEN |

## 5. Lamps

**Day and night: PROVEN** (`c98a80`). The first record is day, the second night. The game mixes colour, strength, near and far
with the same day weight as the sky. A spot also mixes its angles and its direction; its picture jumps at half.

**The groups on all maps** (113,262):

| | Point | Spot |
|---|---:|---:|
| the same by day and night | 83,289 | 3,583 |
| different | 22,276 | 920 |
| only at night | 1,687 | 42 |
| only by day | 74 | 3 |
| never on | 1,367 | 21 |

**Which lamps are on.**

1. Take lamps in a square around the point **the camera looks at**: ± 3,072 units with *Environment* low, 9,216 medium, 15,360
   high. A lamp that comes in or goes out fades for 1 s. (Setting 13 is *Environment*: LIKELY, 90 %. The DETAIL props go away at its low value.)
2. In view, keep the best **63** (`b0fc50`). Best = distance² / reach² is small; a spot is measured from half its reach. A new one
   must be 10 % better to push one out. Fade 0.25 s.
3. Each object gets every one of those 63 whose reach touches its box. No smaller limit.

**Shadows:** only spots with flag 0x20 or 0x40 (1,664 of 4,569), **at most 3 at once**, 5 s fade. Point lamps and lamps in models never cast one.
0x20 is a live shadow; 0x40 is a ready-made picture, which all but 2 of those spots lack: they cast none. See
[gw2-map-lighting.md](gw2-map-lighting.md), "Shadows of spot lamps".

**Lamps in models** (`d0d220`): 9, 18 or 27 at once by the setting. Score = 3 × (brightness + half reach / 8,000, each at most 1) + 5 × how much it is in front of
you + 8 × (1 − (distance − half reach) / 12,000, between 0 and 1). No fade.

**Flags of a lamp:** 0x1 = both states are the same. 0x2 = not drawn live: 7,493 points and 239 spots are left out of the
list each frame. Their light is in the volume lights below, worked out ahead of time. 0x20 = casts a live shadow, 0x40 = a ready-made one.

**Flicker:** 94,795 steady, 10,699 with the random walk (fires), 2,399 of type 32, 1,458 of type 32768, the others fewer. The maths is in
[gw2-map-lighting.md](gw2-map-lighting.md).

**Two more kinds**, both with day and night strength: *portal lights* (`c98ee0`, a polygon in a door or window that makes light or
dark by your distance and the light's; 171 maps, up to 125) and *volume lights* (`c99bd0`, a box with four pictures of light;
101 maps, up to 46). Both in full: [gw2-map-lighting.md](gw2-map-lighting.md), "Volume lights" and "Portal lights".

## 6. Props

What the clip and the flags do is in [gw2-engine-gadgets.md](gw2-engine-gadgets.md) §1. New here:

- **Distance:** the game loads props in a square around the camera and drops them outside it (`c7fc40`). A far prop is shown when
  distance² ≤ 22 t² and hidden at 24 t² (`cb77c0`), so it does not blink at the edge. t is LIKELY (90 %) one chunk of 3,072 units: 14,409 in, 15,050 out. Props are loaded up to 5 t = 15,360.
  A prop with flag 0x10 uses its own second distance if that is smaller.
- **Fade:** 1 s in and out, straight line. A prop that stands there when you arrive fades in too, unless it has flag 0x2000.
- **In the water mirror:** props only at the highest *Reflections* setting, and never those with flag 0x1000 (`cb9700`).
- **On water:** flag 0x4 props float and tilt with the waves: 152 props on 12 maps. Most: 1498798 (32), 606255 (22), Crystal Oasis (14).
- **Wind:** no code here. Leaves sway by their material.
- **No random start** for clips and no sleep by distance here. A prop out of reach is simply gone.
- 3,051 props may be seen from farther, 1 to 10 chunks; 2,386 of them from 10.

## 7. Water

- **The sea** is a patch of 64 × 64 cells with waves, plus flat strips to the far edge. The patch lies **ahead of the
  camera** (0.9 of its half size) and the waves go to zero at its edge. So waves exist only near you. The higher the camera, 500 to 2,000 units, the sooner
  they fade.
- **Waves** come from three numbers of the weather: height, sharpness, wind. The setting: 0 flat, 1 new shape every 2 s, 2 every frame. 86
  maps have waves, most are tiny. Largest: Guardian's Glade and Pub Canach 0.1, 473765 0.067. The wave formula itself is in functions we do not read: OPEN.
- **Shallow water:** clear by depth / `depthAttenuation`, between 0 and 1. The middle value over all maps is 24 units, the largest 1,000.
- **Foam** is a material effect with three numbers: start 0.5, dissolve 0.95, depth 0.9 (middle values).
- **Mirror:** only **one** water surface mirrors at a time, the nearest, and only when the camera is above it. Picture size × 0.5, 0.75 or 1 by setting.
- **Extra surfaces:** 150 on 19 maps: Hall of Assemblage 3812396 43, Pub Canach 3719751 18, Guardian's Glade 3748908 18, 3721199 12, 3414888 8,
  Seared Borderlands 8. `waterSurfaceFlags` **bit 0 = this one may be the mirror** (25), bit 1 = fine shore mesh with a soft edge (106).
- **A prop that floats** (`0x140cb9ca0`, flag 0x4) asks the water for two things at the place it was put: the height of the
  surface and the direction the surface faces. It keeps its own x and y, takes that height as its z, and leans by the two
  angles of that direction, on top of its own turn and size. It does not drift, turn round or swing by itself, and it has no
  weight: it goes exactly with the wave. PROVEN.
- **What is missing to do the same:** the answer of the water, so the wave formula. With flat water the direction is straight up
  and the height never changes: such a prop lies still. Any swinging we made up would be ours, not the game's, so none is drawn.
- **Rings** around swimmers are not in the water code. They are effects.
- The camera is kept a little off the water line, so you never see half and half.

## 8. Recipe: lamps, decals and water like the game

| Step | Game | Castlemist today | Do |
|---|---|---|---|
| Hour of a lamp | mix day and night by the day weight | the same (`world_lights.cpp`) | done |
| Lamps not drawn live | flag 0x2 is left out | left out in the Game look; steady lamps in the others | done |
| How many | 63, by distance² / reach² | 63 and 27 | done |
| Where | around the point looked at, ± 15,360 | the same | done |
| Coming and going | 1 s at the edge, 0.25 s in the list | the same | done |
| Shadow | 3 spots | the same in the Game look | done |
| Spot picture | 65 % of spots | the same | done |
| Volume and portal lights | 101 and 171 maps | the same in the Game look | done |
| Decal box | cut, lifted 1 unit | the same (`decal_mesh.h:61`) | nothing |
| Decal grid | 36 decals | drawn as a cut-out (`decal_mesh.h:31`) | highest point per grid cell |
| Moving decal | 84 decals | the same | done |
| Water surfaces | 150 extra | drawn (`src/world/water_shape.cpp`): flat polygon at its height, soft edge for bit 1 | the water look of the weather there |
| Waves | near the camera | flat quad (`world_view.cpp:1842`) | wait: the formula is OPEN |
| Mirror | nearest surface that has bit 0 | the nearest surface that has bit 0, one plain mirror | - |
| Map state | list of switches | the same (`world/map_states.h`), a normal day first | done |

## 9. For the owner, best first

1. **Map state list** in the Map Window (built). Start with "Normal day": no festival, one version of each keep, finished guild hall. Try Lion's Arch
   191000, Divinity's Reach 191265, Queensdale 192711, Windswept Haven 1843274, Eternal Battlegrounds 2263889. 10,493 festival props and
   at least 6,100 doubles go away. Exports get the same choice. Size: medium.
2. **Lights and colours to play with**, the same list: neon lights of New Kaineng City 2645519 on, flicker or off; 190 props of Sandswept
   Isles 1957526 purple, red, blue or smoke. Size: small after 1.
3. **Draw the 150 missing water surfaces.** Done. Guardian's Glade 3748908, Hall of Assemblage 3812396, Pub Canach 3719751. Size: small to medium.
4. **Lamps by the hour.** Done. At dusk mix day and night instead of full night; 23,196 lamps differ. Leave out the 7,732 that the game does
   not draw. Up to 63 lamps with soft fades. Size: small.
5. **Shadows from the 3 best spot lamps**, and the picture in the light of a spot. Done.
6. **Props that float on water** (152 props, 1498798 has 32) and **moving decals** (84; done). Floating needs waves to look like something.
7. **Portal and volume lights** in doors and windows (171 and 101 maps). Done.
8. **Waves near the camera.** The biggest are in Guardian's Glade. Size: medium, and the wave formula is still OPEN.

## 10. How much was read

| Area | Functions | Read | The rest |
|---|---:|---:|---|
| Layers | 127 | 127, and 2 helpers | |
| Decals | 68, and 34 next to them | 102 | |
| Lights | 123 | 123, and the light list of the view | |
| Props | 116, and 9 next to them | 125 | 7 are plain lists and tables, only skimmed |
| Water | 67 | 67, and 1 helper | the wave formula (`10e83b0` to `10eaf30`) lies in functions we leave alone |

In every area the plain list and memory functions were only skimmed.

## 11. Open

- What the server sends on a normal day. A look at the running game would tell: only the owner can do that.
- Which World versus World style belongs to which team, or if it is the level of the keep. One look in the game settles it.
- The three guild values in the blend formula.
- What the lamps with flag 0x2 are for.
- Decal flags 0x1, 0x4, 0x200, 0x400, 0x800.
- The wave formula.
- The three festival names marked LIKELY.
