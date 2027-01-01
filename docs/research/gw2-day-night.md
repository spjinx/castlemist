---
id: gw2-day-night
type: research
title: "GW2 day and night: the clock, the day weight and the maps' night settings"
topics:
  - terrain-world
  - materials-shaders
confidence: high
validation: partially-validated
provenance:
  - "Gw2-64.exe, client of 2026-12-20: static decompilation, nothing run (addresses below)"
  - "env chunks of all 289 maps in the Gw2.dat of the same day, counted field by field"
implementation:
  - src/render/world_night.cpp
  - src/render/world_sky.cpp
  - src/render/world_view.cpp
samples: []
---

# GW2 day and night

Everything marked PROVEN was read in the client's code. GUESS is a guess. Addresses are the client of 2026-12-20.

## The clock (PROVEN)

- `TodCliContext.cpp` and `TimeOfDayConst.cpp`. A game day is 7,200,000 ms, a game hour 300,000 ms (`0x1414a0f80`).
- Content type 168 (day and night cycle) holds four hours: +0x2c the dawn begins, +0x30 the day begins, +0x40 the dusk
  begins, +0x44 the night begins (5, 6, 20 and 21 on most maps). A map names its own cycle at +0x220 of its record, else the client takes one default object.
- **Day weight t** (`0x1414a10b0`): 1 from the start of the day to the start of the dusk, falling in a straight line to 0 at
  the start of the night, 0 until the dawn, then rising in a straight line.
- So **dusk and dawn have no settings of their own**. They are the same mix, run in opposite directions, an hour long
  each. The wiki's measured times (dusk 20:00 to 21:00, dawn 5:00 to 6:00, five real minutes) agree.
- t is `EnvContext+0x1050`. `0x140c4fde0` hands it every frame to the engine value `dayTime`, the shaders' **TimeOfDay**
  (all four lanes). **TimeOfDay 1 is day, 0 is night.**

## The three slots (PROVEN)

`dataGlobal`, each `dataLocalArray` zone and each `dataOverrideArray` block have three entries of `lighting`, `haze`, `effect`
and `water`. The picks are `0x140c6cc40`, `0x140c6c8f0`, `0x140c6c5a0` and `0x140c6d480`, all alike:

| when | slot |
|---|---|
| the camera is under the water level | 2 |
| t = 1 | 0, day |
| t = 0 | 1, night |
| between | t x slot 0 + (1 - t) x slot 1 |

This settles two older open points: slot 2 is **under water** ("alternate" in gw2-sky.md), and water preset k does belong
to lighting preset k.

**Light** (import `0x140c94c80`, mix `0x140c62de0` and `0x140c63b90`): light i of one slot mixes with light i of the other.
Colour, strength, azimuth (atan2(y, x)) and height (atan2(z, length of x, y)) each go in a straight line, the angles in
degrees with no wrap at 360. The backlight's colour and strength and `shadowInfluence` mix too.

**The sky's sun**: `EnvContext+0x4e4` is light 0's colour x its strength, `+0x4f0` its direction turned round. That closes open
item 6 of gw2-sky.md. Light 0 fills the sun slot of the shaders, the other lights the spherical harmonics: the constant
is 0.28209499 x the sum of colour x strength.

**It is always light 0**, whatever its strength: neither the import nor `0x140c71bc0` looks at it. A light 0 of strength 0 is a
dark sun. One map has that by day (1712986, a small arena; its night's light 0 is lit), and 38 maps in a zone. Light 0 is not the
strongest light on 24 maps by day and 22 at night.

**Nothing about the sun switches at t = 0.5.** `0x140c71220` does pick one of two groups there, but those are the
`lightingCharGroups` below (light on characters), which are empty.

## `nightMods` (PROVEN)

Up to 4 bytes: light, effect, haze and a haze curve value (byte / 255 x 6.5 + 0.5; 133 when it is missing). The client's
own checks call them `NIGHT_WATER_MOD_LIGHT_DATA`, `_EFFECT_DATA` and `_HAZE_DATA`.

They work **only while the camera is under water**. There is one slot for that and none for "under water at night", so the
client multiplies slot 2 by `1 + (1 - t) x (byte / 255 - 1)` (`0x140c71220`, `0x140c6f940`, `0x140c704c0`). Above the water they change
nothing, so they are not why a night looks like a night.

Counted: all 5,443 blocks have 4 bytes. 4,018 hold (255, 255, 255, 133), which changes nothing; 407 different sets in all.

## Under water: where, and when it changes (PROVEN)

`0x140c3aa00` asks the collision data (`0x1410c7a40`) for the water's height at the **eye**, every frame. `0x140c4fde0` then
sets "under water" when the eye is below that height. It is a hard switch, both ways: nothing fades at the surface.

The bodies of water come from the `havk` chunk (`0x1410e08d0`), not from the `watr` chunk that is drawn:

- **The sea.** `flags` bit 0: there is water everywhere below `waterSurfaceZ`. Without the bit there is no sea, even if a
  height is stored.
- **`waterVolumes`.** An outline from `verticalRange[0]` (top) to `[1]` (bottom). Volume flag 0 is a pool. Flag bit 0 is a **dry
  room**: a place in the water that has none.
- To find the height (`0x1410e0d40`, `0x1410e1190`) it goes down the column at the eye and looks for the places where air turns
  into water or back. A border inside a neighbour's water, or in a dry room, does not count.

So a cave below the sea's height is under water for the client, unless a dry room is put there. In the maps:

| | of 289 maps |
|---|---|
| have the sea | 149, all at height 0, the same as the `watr` plane where there is one |
| have pools or dry rooms | 21 (198 pools, 19 dry rooms; the dry rooms on 4 maps) |
| have pools but no sea | 5 |
| have no water at all | 135 |
| have a drawn `watr` plane but no sea | 13 |

The outline test inside a volume is ours (count the edges to one side); the client's was not compared line by line.

The client hands one weight per zone to filter, haze, light and water in turn (`0x140c4fde0` calls `0x140c6f940`,
`0x140c704c0`, `0x140c70eb0`, `0x140c72640`). Of the zones with a shape, 1,611 on
164 maps have another under-water haze than their map, 1,231 on 138 maps another under-water light. One example: Caledon
Forest's own under-water haze is green, its biggest zone's is purple.

`nightMods` bytes, all as 1 + (1 - t) x (byte / 255 - 1): byte 0 the strength of all lights, byte 1 the glow and
`glowAmplify`, byte 2 the red, green and blue of the three haze colors. What byte 3 bends is NOT TRACED.

## Light and haze by place (PROVEN)

Read in the client of 2026-12-20 (addresses of that build), not run.

- `0x140c4fde0` runs for every frame. It takes the zones near the point the camera looks at, gets each one's weight
  ([gw2-colour-filter.md](gw2-colour-filter.md)) and adds every block with it. After the loop `0x140c70690` ends the haze
  and `0x140c71220` the light.
- **Light** (`0x140c62de0`, ended by `0x140c63fe0`): 8 lights. Of each the color, the strength, the azimuth and the height
  (both in degrees) are summed by weight, each on its own and with no wrap at 360. The backlight and `shadowInfluence` too.
  This is the sum day and night use, so it does not matter which of the two comes first.
- **Haze** (`0x140c62c10`, ended by `0x140c63a50`): the three colors, `distRange`, `heightRange`, `sunDirRange` and `depthCue`.
- A sum below 1: `dataGlobal` fills up the rest. Above 1: everything is divided by the sum.
- A zone without a light or a haze of its own gives its share to `dataGlobal`'s (`0x140c6cc40`, `0x140c6c8f0`).
- **No fade over time.** The weights come from the place alone and the result is set at once. The one fade over time
  (`0x140c6a640`) is for a block that a script or a cinematic lays over the map.
- The sky's pictures, cards and clouds get the mixed sun and the mixed haze.
- Zones of type 3 and 4 have no shape, and `bindTarget` names such a block. The game switches them on; they do not count here
  ([gw2-sky.md](gw2-sky.md), "The second kind of weather").

| zones with a shape, on 289 maps | |
|---|---|
| all | 3,250 |
| with a light of their own | 2,541, all with the three slots and as many lights as their map |
| with another sun color or strength by day | 2,153 |
| with another sun direction (over 1 degree) | 212; 86 of them over 15 degrees |
| with a haze of their own | 2,686 |
| with flag bit 0 | 131 |

Checks against public wiki pictures (by eye, not from the same spot):

- The "MTX Magical Ledge" of Bitterfrost Frontier (1605211, zone 10, a ball) has a violet night sun, (0.56, 0.21, 0.85) x 1.86.
  The map's is (0.22, 0.21, 0.58) x 0.80. The game's picture is violet; ours was blue and is violet now.
- Taminn Foothills in Queensdale (192711, zone 4) is dark blue by day, in the game and now here. It was as sunny as the rest.
- The Underworld part of Dragonfall (2146125, zone 1) is blue-green in the game and now here; our sky there is greener.
- Shaemoor's cemetery (192711, zone 6) has neither light nor haze of its own, so its light is the map's. It does not explain
  why the game's stairs look yellow by day and ours pink. The haze was the biggest zone's before and is the map's now.

## `lightingCharGroups` (PROVEN, and empty)

`0x140c93d20` wants exactly 2 groups (day for t > 0.5, night else) and reads the first entry of each: strength of the sun,
colour strength, sun fill, strength of the ambient light, ambient fill, an on flag. `0x140c71bc0` uses them for the light on
characters. **All 5,443 env blocks of the game have 0 groups.** It does nothing today.

## `coloredLightRings` (PROVEN unused)

None of the client's eleven env imports reads the field (env block +0x20 / +0x24). One map of 289 has any (3 rings).

## The maps

| | of 289 maps |
|---|---|
| night light differs from day | 232 |
| night haze differs | 241 |
| night water differs | 186 (45 with another material, 25 more with other textures or constants) |
| night sky textures differ | 154 (of the two sets the map shows, [gw2-sky.md](gw2-sky.md) §3) |
| light, haze, effect and sky all the same | 31 |

- The sun at night has 0.72 of the day's strength in the middle map (a tenth of them below 0.46, a tenth above 1.24).
- The fill lights keep 0.95 of theirs in the middle map (0.5 to 1.28 for the middle four fifths, 0.16 to 6.6 in all).
- So a night is **mostly another colour, not much less light**: Queensdale's sun goes from (255, 214, 157) x 1.20 to
  (135, 193, 255) x 1.17.
- Light 0 is lit at night on all 289 maps, by day on 288.

Check against a real picture: the wiki has Shaemoor's cemetery by day and at night from one spot. The lower half's mean
goes from (101, 90, 46) to (64, 82, 83): x 0.63, 0.91, 1.8. Queensdale's sun alone goes x 0.52, 0.88, 1.59.
The Map window's In-game look from about the same spot now gives (65, 84, 78) at night; with the day's light it gave
(78, 77, 63). Its sky is still brighter than the game's: (44, 65, 108) for (26, 36, 62) in the top eighth.

## What castlemist does

`world_night.cpp` mixes light, haze and water as above for the Map window's Night (t = 0) and Dusk (t = 0.5). The day's path is
untouched. Our own choices:

- The ambient light keeps the day's measured strength x (night fill / day fill), at most 0.90. `calibrated_light`'s own limits
  (0.30 to 0.90) would make most nights as bright as the day.
- The dusk sky is half of the baked day and half of the baked night. The client moves cards and the sun between their
  two places; ours shows both, faint.
- At dusk placed lamps show their night state: GUESS, their mix is not traced.
- The water keeps the day's material and textures and constants. 70 maps have others at night.
- Under water, only in the In-game look: slot 2 of light, haze, filter and water, with `nightMods` at dusk and night. The
  haze's far color stands behind everything instead of the sky: our choice, what the client's sky does there is not
  traced. The water keeps the day's material, and the zones' own water is not read. With the **Water** layer off nothing
  changes under water.
- Light and haze are those of the zones at the camera, above the water (`world_place.cpp`) and under it. The weights are
  worked out once a frame (`WorldView::Impl::look_around`), for the filter too, and the mix only when they change.
  Ours: the point is the camera itself; the client takes the one it looks at, which is the character's place.
- The ambient light of a zone is the day's measured strength x (its fill / the map's day fill), as for the night.
- What follows the place: everything the Full, Shader and In-game looks light, the water's shine, the haze on the ground and
  the approximate sky with its picture, cards and clouds (gw2-sky.md, amendment "the sky by place"). A map without zones is
  drawn as before.
- What does not: the sun in the relief of ground decals (made once, at loading; the hour does not change it either), the
  zones' own water, and the plain look, which has no hour.
- Exports have one light and one haze for the whole map, as before.
- `TimeOfDay` is t in the Shader and In-game looks, so windows and lamps on models are out by day. The view of a single
  model still sends 0: a model has no hour, and lit windows show what the model can do.

Not done, and why:

- `effect` (glow, tint, saturation, colour table) is drawn in the In-game look: [gw2-colour-filter.md](gw2-colour-filter.md).

## Emitters of one time of day

`0x140acc3f0` (client of 2026-12-20) skips a particle emitter whose run-time flags have 0x400 alone while dayTime is 0, and
0x800 alone while it is not. The **file's** `emitterFlags` have the same two bits: the map from file to run time
(`0x140d5ccd0`, called through `0x140cf6f20` and `0x140ac8e70`) passes 0x400 and 0x800 on as they are. PROVEN.

- 0x400 alone: not at night. 0x800 alone: only at full night, so not at dusk. Both or neither: always.
- Over the archive: 201,165 models, 24,643 with effects, 383,074 emitters. 460 emitters in 111 models are for the night
  only, 350 in 134 models for the day only, 358,197 have both bits and 24,067 neither.
- Placed on maps by themselves: 89 day-only models (Echovald Wilds 42, Xunlai Jade Junkyard 19, Command Quarters 10,
  Harvest Den 10, Bava Nisos 6, Temple of the Blessed Mantle 2) and no night-only one.
- The Map window follows the hour. Every emitter runs all the time and only shows at its hour (our choice), so a click on
  Night is right at once. The view of a single model has no hour and shows them all.

The ground fog of Shaemoor's cemetery is **not** one of these. It is a particle field of the environment:
[gw2-particle-fields.md](gw2-particle-fields.md), "Ground mist".

## Lens flares and moving skies: what they need

Done since, in the Map window: [gw2-sky-motion.md](gw2-sky-motion.md). What follows was written before that.

- **Lens flares.** 558 of the cards' day or night halves, on 55 maps, have one: `atoms[]` (rows, columns, start, fps, colour,
  offset, scale, two rotations, flags), `textures[]`, a material with constants, a fade band at the edge of the screen and
  another when the card is hidden, `opacityCoeff`. It is drawn on the screen, along the line from the card through the middle.
  Needs: the parser, a pass after the scene, the depth test that hides it behind hills, and the client's placement
  rules, which are not traced. Not small.
- **Sky texture animation.** Of 1,672 cards with a material 406 move, 191 turn, 228 grow and 154 play frames. Our skies are
  baked once into a picture, and only one card material is transcribed. Needs: the cards drawn live as quads in the
  Map window with their own shaders. Not small. Plain moving clouds need the same.
