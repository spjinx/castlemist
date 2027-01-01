---
id: gw2-particle-fields
type: research
title: "GW2 map particle fields (the ambient motes)"
topics:
  - particles
  - visual-effects
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation: []
samples: []
---

# GW2 map particle fields (the ambient motes)

2026-10-23. Static reading of Gw2-64.exe; nothing was run against the live client.

A map's environment (`env` chunk, `PackMapEnvDataGlobalV78`) holds `particleFields`
(`PackMapEnvDataPFieldV76`, a ptr_array_ptr) and `particleFieldCutouts`
(`PackMapEnvDataPFieldCutoutV47`). The zones (`dataLocalArray[]`) carry their own lists. A
field is not placed in the world: it is one tile of particles that the vertex shader wraps around
the camera, so the camera always sits in a box of motes (stars, dust, snow) wherever it flies.
Client source: `Engine\Map\Environment\EnvParticleField.cpp`.

## Code

| Address | What it does |
|---|---|
| `0x140ca5b50` | Builds one instance per field with `particleCount != 0`; keeps `fieldDirection` normalised, `texColRow` as floats, `1 / texFPS` |
| `0x140ca47a0` | Builds the field mesh (below) and its material: shader blob by `type` (0..3, assert `< MAP_ENV_PARTICLE_FIELD_TYPES`) from the table at `0x14258af20`, or `0x14258af60` with flag `0x10`; blend state by flags `0x20` / `0x80` / `0x40` (assert `MAP_ENV_PFIELD_BLEND`) |
| `0x140ca5de0` | Per frame: visibility and the `fldprta..g` constants |

The runtime record is 0xa0 bytes and not in the file's (alphabetical) order. Offsets read in code:
`+0x0` altitude, `+0x4` angle, `+0xc` clusterCount, `+0x10` clustering, `+0x18` depth,
`+0x1c` deviation, `+0x20` deviationSpeed, `+0x28` fade, `+0x2c` extent (float), `+0x30` fieldDirection,
`+0x3c` flags, `+0x40` period, `+0x48` lifetime, `+0x50` opacity, `+0x58` particleCount,
`+0x5c` rotation, `+0x64` scaleX, `+0x6c` scaleY, `+0x74` seed, `+0x78` speed, `+0x80` texColRow,
`+0x88` texFPS, `+0x90` texPath, `+0x98` type. Three of these are read from use, not from a loader:
- `+0x2c` is the tile size: `extent`, because `fade` (50..250) would pack 15 000 sprites into a 6 m cube.
- `+0x40` / `+0x48`: the shader keeps a particle visible for the `+0x48` range and hidden for the `+0x40` range. ShootingStar (`lifetime` 93..100, `period` 0..1.07) is visible ~1 s in 100 s only with `+0x40` = lifetime. But the always-on stars (`period` 0) show only with `+0x48` = lifetime. Read here as visible = `lifetime`, hidden = `period`. UNPROVEN.
- `+0x28`: `fade`, which goes to `fldprtd.w`; no type-2 shader reads it.

## The mesh (0x140ca47a0)

The game seeds its RNG with `seed`. Each particle has 4 vertices sharing one position, with
6 indices per quad.
- **Position:** uniform in the unit cube. With a nonzero `clustering` (lerp of the range by a random
  t), the particle moves toward one of `clusterCount` random centres by t times the wrapped
  (shortest, toroidal) delta, then wraps back into [0, 1). Flag `0x100`: no vertical move.
- **COLOR:** x, y = the corner (0/1); z = a random byte (the particle's seed); w = `opacity` (a lerp).
- **TEXCOORD0:** size = (scaleX, scaleY) lerps. Flag `0x1`: square (scaleX for both).
- **TEXCOORD1:** (`angle` lerp, `rotation` lerp): the starting angle and the spin in rad/s.
- **TEXCOORD2:** (random frame < cols × rows, corner tag 0.25 / 0.75 / −0.25 / −0.75).

## Constants (0x140ca5de0; the VS uniform table names them, `cb0[8..13]`)

| Constant | Value |
|---|---|
| `fldprta` | ((camera − T/2 + (T/2 + 65.05) · viewDir) / T, time) |
| `fldprtb` | (T, visibility, deviation / T, −altitude) |
| `fldprtc` | (fieldDirection, depth) |
| `fldprtd` | (animated frame, cols, rows, fade) |
| `fldprte` | (speed.min, speed.max, deviationSpeed.min, deviationSpeed.max) |
| `fldprtf` | (period.min, period.max, lifetime.min, lifetime.max) |
| `fldprtg` | (..., frame blend) for the PS |

Visibility: flag `0x2` takes a time-of-day factor, flag `0x4` its complement, and their sum
is scaled by the camera's height (flag `0x10` off). Every star field in map 3811773 sets both
flags, so its visibility is 1. Particles larger than a client threshold are dropped at a low
graphics quality.

## Vertex shader, type 2 (blob `0x141d74130`; type 1 `0x141d7c230` differs only in the wobble)

With s = the seed byte and p = the tile position:
- **Drift:** p += fieldDirection · lerp(speed, s) · time · 0.025 (in tiles).
- **Wobble:** p += deviation / T · smooth(frac(hash)) per axis, at lerp(deviationSpeed) · time · 100 / T.
  Type 1 wobbles horizontally only.
- **Wrap:** p' = frac(p − cam) + cam; the world position is p' · T.
- **Billboard:** the view right/up vectors are rotated by angle + rotation · time, and scaled by
  size × the corner (±1).
- **Alpha:** opacity × visibility × twinkle (a smooth wave^4) × edge fade, where the edge fade is
  min over the axes of 1 − (2p' − 1)^4. It is capped at |world z| · 0.01, gated by the
  lifetime / period cycle, and zero inside a cutout box (up to 6, `clipAA..clipFC`).

## Pixel shader

colour = 2 × lerp(frame, next frame, blend); alpha = texture alpha × vertex alpha × a soft depth
fade (smoothstep over 120 units, squared).

## Map 3811773 (Wizard's Vault)

The global list has 15 fields, all type 2 except TwinkleStar (type 1):

| Field | Particles | Extent | Size |
|---|---|---|---|
| DistantStars | 24 464 | 54 464 | ~17 |
| CloseStars | 15 000 | 54 464 | ~10 |
| DistantStars (dupe) | 10 500–16 928 | 34–39 k | 13–22 |
| DistantStarsColor / blue | 30–400 | 10–28 k | — |
| TwinkleStar | 342 | 60 000 | ~95 |
| ShootingStar | 1–11 | 60 000 | — |

Textures: 3560858 (4×4 frames), 188545 (8×8), 191224, 52952.

## Amendment 2026-12-29: rain and snow, type 0, and a gate that was read wrong

Read from Gw2-64.exe's shaders and counted over all 289 maps (`gw2dat_cli world --particle-fields`); nothing run.
55 maps have a field named rain or snow in the map's own list.

- **The lifetime / period gate.** With both 0 the client divides by 0. The result goes through a saturate, which makes
  the not-a-number 0, so the particle is **always on**. 1,293 of the 1,506 global fields store 0 and 0, all the rain and
  snow among them.
- **Type 0** (`0x141d78280`, the rain): drift = lerp(speed, seed) x time x 2000 / extent, no wobble. The quad lies along
  the fall and turns to the eye: right = cross(normalize(point - eye), direction), up = -direction, then the turn by
  angle + rotation x time as the other types.
- **Day and night.** Flag 0x2 is day, 0x4 night: of the 164 fields with "night" in their name 155 have 0x4 and 9 have
  neither; the 5 with "day" have 0x2 alone. (A field with neither: see the next part.)
- **Blend.** 0x20 is on glows, bubbles and light rays (it adds), 0x40 on snow, rain, clouds and pollen (plain
  alpha), 0x80 on smoke, ash and "Dark" ones (it takes away).
- **Cutouts.** The point goes through the box's three rows, x 0.85. If any of the three is 1 or more in size the particle
  stays; else its alpha takes the largest one to the 16th power. At most 6 boxes.
- We draw no rain while the camera is under the map's water. The zones' lists, flag 0x10 and 0x80: next part.

## Amendment 2026-12-29: ground mist, zones, and every field in the Map window

Read from the client of 2026-12-20 and counted over all 289 maps (`gw2dat_cli world --particle-fields`, which now lists the
zones too). The field functions are at `0x140cb0190` (mesh and material) and `0x140cb17e0` (per frame) there; the shader
tables at `0x1425b1fa0` and, with flag 0x10, `0x1425b1fe0`. All types share one pixel shader. It takes no light: a field is as
bright at night as by day.

- **Flag 0x10 is a layer at a fixed height**: ground mist, low glowbugs. The height is folded into the layer:
  z = mod(tile z, `depth`) - `altitude`. Alpha is times saturate((depth / 2 - |m - depth / 2|) / `fade`) with m the place in
  the layer. The height factor of the visibility is off.
- **Type 3** is light rays: they stay, sway along the level part of `fieldDirection`, lie along it like rain, twinkle by
  wave^4, and go out with (1 - (distance / extent)^4).
- **Blends**, by the names of the client's states: 0x20 "add" (source alpha, one), 0x40 "base" (source alpha, one minus
  source alpha), 0x80 "subtract" (source alpha, one, reverse subtract). Tested in the order 0x20, 0x80, 0x40. PROVEN.
- **Zones.** 3,989 zones on 241 maps have a list of their own, with their own cutouts. Each list shows at most as much as its
  zone counts at the camera (the weights of [gw2-colour-filter.md](gw2-colour-filter.md)): v = min(v, share).
  Types over all zone fields: 1,629 / 3,758 / 4,966 / 761 of type 0 / 1 / 2 / 3. 3,608 have flag 0x10.

**Ground mist.** The cemetery of Shaemoor is zone 6 of map 192711. Its own list has only under-water fields. Its `bindTarget`
names zone 7 (type 3, no shape), a second block with three layers of mist: flags 0x56, `altitude` 2230, 2060 and 1920,
`depth` 17.8, texture 187549. That block is laid over the zone while something is going on.

- What switches it is **OPEN**. Nothing in the map file says when, and the layers have both the day and the night bit. LIKELY the
  server, as for the storms and battles.
- That this one comes with the night: the game's wiki says so, and pictures of 2017 and 2026 show it at night and not by
  day. So `laid_over` in `world_weather.cpp` has a table with this one zone, at full night only. **The table is ours.**
- 885 zones on 182 maps name such a block. 651 change haze, filter and light together: events. 18 change only the
  particles, and only this one just adds mist. The others are left out. One that a picture shows: the fog over the lake
  of Venlin Vale (map 293307, zone 9 with block 10); nothing says when it is there.

`world_weather.cpp` draws every field now, whatever its name: mist, dust, pollen, glowbugs, petals, rain, snow.
Checked against pictures of the game: the cemetery by night and by day, the petals and glowbugs of the Bitterfrost ledge
(map 1605211, zone 10, a round zone), and the "Stars" under the ceiling of the Garden of Night (map 198076, zone 0, night only).

Not done: the zones' lists in the exports and in Unity.

## Amendment 2026-12-29: when a field shows, and Unity

Read from `0x140ca5de0` of the client of 2026-09-19 (the build this note's addresses belong to). Per field and frame:

    v = 1 (flag 0x10), else min(|camera z| / 10, 1) squared
    camera above the water:  v = v x (day if 0x2, plus 1 - day if 0x4)
    camera under the water:  v = v if 0x8, else 0
    v = at most the field list's own fade

- **0x8 is "under water".** Without 0x2 or 0x4 such a field never shows above the water: bubbles, algae, light rays.
  594 of the 1,112 fields that have particles and not 0x10 are like that, 45 more have 0x8 beside day or night.
- **No field has none of the three**, so "neither day nor night" is not "always".
- "The water" is the height the caller hands over, compared with the camera's z: LIKELY the map's water plane.
- `world_weather.cpp`'s `field_visibility` does the same. The Map Window asks `world::WaterBody` where the camera is, so a pool at
  another height and a dry room in the sea count too: 190 maps have fields that show only under water.
- **Unity** (`ParticleFields.cs`, `GW2 Particle Field.shader`) now does all of this, with types 0 to 2, the 0x20 and 0x40
  blends and the first 6 cutouts. Left out, with a warning: flag 0x10 and 0x80. Both are read now (the part above), so they can be added. A material made before keeps drawing as it did until the map is imported again: it does not know its flags.
