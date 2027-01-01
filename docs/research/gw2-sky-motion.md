---
id: gw2-sky-motion
type: research
title: "GW2 sky in motion: how sky cards and clouds move, and where lens flares stand"
topics:
  - terrain-world
  - materials-shaders
confidence: high
validation: partially-validated
provenance:
  - "Gw2-64.exe, client of 2026-12-20: static decompilation, nothing run (addresses below)"
  - "env chunks of all 289 maps in the Gw2.dat of the same day, counted field by field"
implementation:
  - include/castlemist/native/gw2model.hpp
  - src/render/world_sky_live.cpp
  - src/render/world_sky_draw.cpp
samples: []
---

# GW2 sky in motion

What [gw2-sky.md](gw2-sky.md) leaves out: the clock. PROVEN was read in the client's code or its compiled shaders.
NOT PROVEN is a reading that fits. Addresses are the client of 2026-12-20. X is east, Y north, up is -Z; t is the day
weight of [gw2-day-night.md](gw2-day-night.md) (1 day, 0.5 dusk, 0 night).

## Where the code is

| What | Address |
| --- | --- |
| import of the cards / of a lens flare | `0x140c95600` / `0x140c935e0` |
| set up, draw, choice of texture and program | `0x140cb3fa0`, `0x140cb5af0`, `0x140cb54c0` |
| aim at a place on the map | `0x140cb2a00` |
| texture animation | `0x140cb6990` |
| quad and draw state of a material card | `0x140cb3280`, `0x140cb5130` |
| lens flare: day or night half, creation, geometry | `0x140cb67e0`, `0x140cb4790`, `0x141571bc0` |

## Cards (PROVEN)

- Everything of a card's two halves is mixed by t: place, size, density, haze, brightness.
- **Turning:** `azimuth = mix(azimuth) + turned`, and `turned += mix(speed) * dt`, in radians per second.
- **Flags:**

| Flag | Does |
| --- | --- |
| 0x01 | sets a state of its own (0x1081). Meaning NOT PROVEN; the card is drawn as any other. |
| 0x02 | hidden while the sky uses its scattering program (gw2-sky.md, program C) |
| 0x04 / 0x80 | hidden above / below a height of the camera. That it is the water is NOT PROVEN. |
| 0x08 | stands over `location`: azimuth and latitude come from the direction to it, and the card does not turn |
| 0x10 | with 0x08: the size is times 25000 / distance |
| 0x20 | the texture animation runs (needs a material) |
| 0x40 | the flipbook runs (needs a material) |

- Chunks V40 to V75 have no `location` and hold rubbish in the flags (195 cards on 61 maps). A card that aims at
  0, 0, 0 is one of them.
- **Texture animation:** a matrix for the UV sets named by `texCoords` (bit k: set k). It moves by `translation`
  a second and turns by `rotation` about the middle. The size starts at 1 and runs to and fro inside its range.
- **Flipbook:** `fps` steps a second through `count` cells, row by row; the shader mixes a cell with the next.
- **Texture card at dusk** (PS at file offset `0x1da292d`): both textures, each with its own UV, mixed by t.

## Card materials (PROVEN)

A material card is the material's own pixel shader 12, with the material's constants. Five materials are used by the
2,093 cards of the 289 maps:

| Material | Cards | Maps | What it does |
| --- | --- | --- | --- |
| none | 1,893 | | one texture |
| 1262294 | 108 | 19 | two noise textures flow over a picture |
| 3135800 | 79 | 11 | ripples |
| 1794548 | 8 | 2 | the same flow, on a flipbook |
| 1019343 | 5 | 5 | a flipbook. Its UV set 0 is not in the animation of any card. |

The noise textures use UV set 1 and the picture set 0. The approximate picture (gw2-sky.md, A.8) gives both sets the
first texture's crop, so its fire looks a little different.

## Clouds (PROVEN)

The layers slide by `velocity` units a second. The place of the camera shifts them too: a cloud stands over a place on
the map. The third set of values (under water) is not used here.

## Lens flares

- Of a card half. The day half counts when t > 0.5, the night half at t <= 0.5. The strength is times |2t - 1|, so at
  dusk there is **no flare** (PROVEN).
- The light is 25,000 units from the camera in the card's direction. The pieces lie on a plane 40 units ahead, on the
  line from the light's place through the middle of the screen: `offset` 0 is the light, 1 the middle (PROVEN).
- Turn of a piece: `baseRotation * 2 pi + cameraRotation * right.x * up.x`, about the view direction (PROVEN; that `up`
  is the screen's up and not its down is NOT PROVEN).
- Flag 1: the size is times `(1 - d * d) * 3 + d * d`, d = the cosine between view and light (PROVEN).
- Cell of a piece: column from `index % columns`, row from `index / rows` (as written in the client, PROVEN).
- Colours are stored blue, green, red, alpha. Added to the picture with source alpha (state `0x10002525000`, PROVEN).
- **Edge of the screen:** `f = 1 - saturate((max(|x|, |y|) - a) / (b - a))` with the fade band a, b. f is on the colour
  and on the alpha, so it counts twice (PROVEN).
- **Something in front:** the client asks the graphics card how much of a disc of eight sides at the light is in sight:
  two occlusion queries, one with and one without the depth test. The strength is times their ratio. The answer is a
  frame old (PROVEN).
- `reverseFadeBand`, `constants` and the pieces' own flags are read from the file and never used (PROVEN).
- 80 halves on 41 maps in the maps' main block (`dataGlobal`), with material 1498571 (55) or 1383306 (25). None of them
  plays frames or turns. gw2-day-night.md counts 558 halves on 55 maps; why that is more was not looked into.

## What Castlemist does

- Cards and clouds of the approximate sky are drawn each frame over a picture that holds only the rest (cube, haze,
  glow, stars). The clock is the window's own, so **Motion** stops it. All formulas are closed forms of that clock.
- A time of day with nothing that moves or stands over a place keeps its baked picture and asks for no frames.
- The window has a sky picture for 274 of the 289 maps. On 248 of them something moves: 241 by day, 248 at dusk, 239 at
  night. Clouds slide on 241; 54 have turning cards or card materials. 36 maps have a flare.
- Of the other 15 maps 14 have a cube sky, which the window shows since ([gw2-sky.md](gw2-sky.md), last amendment); their
  cards and clouds move too, but they are not in the counts above. The last, 184799, has no picture at all.
- The proven sky (Approx sky off) stays a picture, with no flares.
- Lens flares look at 61 places of the light's disc in the depth picture, in place of the two queries. No frame of delay.

Known differences:

- The window looks at a map from far above its clouds. A layer that is higher than 95 % of the land therefore never
  comes nearer than a quarter of its altitude: castlemist's choice. Lower down the camera's own height counts.
- Cards with 0x80, and old cards that aim at 0, 0, 0, are not drawn.
- Clouds have no soft edge against mountains, and are always behind the land.
- Where a card stands at the start is the file's azimuth. In the game it depends on how long the map has been open.
- Card, cloud and flare positions were not compared with the running game.
