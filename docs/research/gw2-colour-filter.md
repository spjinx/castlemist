---
id: gw2-colour-filter
type: research
title: "GW2's colour filter: glow, tint, saturation and the colour table of the env chunk's effect slots"
topics:
  - terrain-world
  - materials-shaders
confidence: high
validation: partially-validated
provenance:
  - "Gw2-64.exe, client of 2026-12-20: static decompilation and its built-in post shaders, nothing run (addresses below)"
  - "env chunks of all 289 maps in the Gw2.dat of the same day, counted field by field"
implementation:
  - src/render/world_filter.cpp
  - src/render/world_view.cpp
samples: []
---

# GW2's colour filter

Read statically in the client unless a line says GUESS or NOT TRACED. Addresses are the client of 2026-12-20. The slots and
the day weight t are explained in [gw2-day-night.md](gw2-day-night.md).

## What is stored

Every env block (`dataGlobal`, each `dataLocalArray` zone, each `dataOverrideArray` block) can have `effect[3]`: day,
night, under water. The import is `0x140c94790`.

| field | use |
|---|---|
| `glow` byte4 | the glow's colour. Stored B, G, R, A like every env colour, / 255 |
| `glowLevel` byte4 | how bright a place must be to glow, per channel |
| `glowAmplify` | how much each blur pass adds |
| `saturation` | 1 leaves the colours |
| `tintColor`, `tintAmount` | a colour laid over the grey picture |
| `tintTargetColor`, `tintFocus` | tint only what has about this colour, and how strictly |
| `clutTexturePath` | a colour table |
| `focal*`, `ssao*` | blur by distance and corner shadow; not part of this filter. What they do: [gw2-engine-last-picture.md](gw2-engine-last-picture.md) |

`flags` (+0x38) is stored but the import does not read it.

## Which numbers count

**Slot** (`0x140c6c5a0`): under water slot 2. Else t = 1 slot 0, t = 0 slot 1, and between them every number is
t x slot 0 + (1 - t) x slot 1.

**Zones** (`0x140c4fde0`):

- Each zone gives a weight at the camera's look-at point (the character in play). Only the water test uses the eye.
- The weight is the most any of its shapes gives. The file's shape types 0, 1, 2 are a ball, a drum and an outline
  (`0x140c93380`).
  - Ball and drum: 1 inside `fadeInner`, 0 past `fadeOuter`, between them straight in the **square** of the distance. A drum
    reaches `height` up and down.
  - Only an outline has corners. A ball and a drum have an empty `vertexArray`, just a center and the two radii.
  - `shapeType` is one byte. The file leaves junk in the three bytes after it.
  - Outline: `height / 2` up and down. min(1, d² / `fadeInner`²) with d the distance to the nearest edge, and at most
    (`height / 2` - |dz|) / `fadeOuter`. `fadeVertical` is not used.
- A sum below 1: `dataGlobal` fills up the rest. Above 1: every weight is divided by the sum.
- When a zone with flag bit 0 counts, zones without it do not.
- A zone without an effect of its own gives its share to `dataGlobal`'s.
- Zone types 3 and 4 are switched on by other parts of the client. NOT TRACED further.
- `dataOverrideArray` blocks and `bindTarget` are presets a script or a cinematic switches on. A map does not show them by
  itself. One exception, for the particles only: the night mist of Shaemoor's cemetery
  ([gw2-particle-fields.md](gw2-particle-fields.md)).

**Colour tables** (`0x140c65c70`): the tables of all slots and blocks are added by weight on the CPU into one 256 x 16
texture. A block without a table adds the plain one. The table holds 16 slices of 16 x 16 side by side: red along x in a
slice, green down the rows (row 0 is green 0), blue is the slice.

## The passes

`0x140d6a0d0`, over the finished 3D picture, before the interface. The order: light adjustment, blur by distance, depth of
field, light rays, selection outline, **down and blur**, **combine**, edge smoothing (FXAA or SMAA), copy. The game's
post-processing option (off, low, high) leaves some out.

It works on the 8-bit picture as shown. **There is no HDR picture and no tone mapping**
(but an optional light adjustment with its own setting comes before the glow:
[gw2-engine-last-picture.md](gw2-engine-last-picture.md), section 6); the glow takes its light from this
same picture.

- Glow runs when any glow colour is above 1/512. Tint and saturation run when |tintAmount| is above 1/512, or when the
  saturation is outside 0.98 to 1.02.
- Grey is dot(c, (0.2125, 0.7154, 0.0721)).

1. **Down**, to a quarter of the width and height: the mean a of four bilinear samples (16 pixels), then
   saturate(a x grey(a) - glowLevel).
2. **Blur**, four passes: across, down, then both again with steps twice as long. Samples at -2.247664, -0.444672, 1.339244
   and 3 steps, weights 0.147914, 0.487427, 0.328026, 0.036633. Each pass times (1 + glowAmplify).
3. **Combine**, in this order:
   - saturation: lerp(grey, c, 0.98 x saturation + 0.008);
   - tint: lerp(c, tintColor x grey, focus x tintAmount). focus = ((1 - off) x 0.99999 + 0.00001) ^ tintFocus, off = the mean
     of |c / mean(c) - target|, at most 1. tintFocus 0 tints everything;
   - glow: g = 2 x glow x blurred. **Screened**, 1 - (1 - c)(1 - g), or **added**, c + g;
   - the colour table, linear within a slice and between two slices, clamped.

**Screened or added** is the map's own choice: bit 1 of the `parm` chunk's `flags` (`0x140c4fc70`). 57 of 289 maps add,
Queensdale and Lion's Arch among them.

Under water at night the glow and `glowAmplify` are also times 1 + (1 - t) x (`nightMods[1]` / 255 - 1).

## The maps

`dataGlobal` of all 289 maps:

| | day | night | under water |
|---|---|---|---|
| glow | 260 | 247 | 152 |
| tint or saturation | 126 | 140 | 117 |
| saturation is not 1 | 79 | 83 | 41 |
| tint | 77 | 103 | 113 |
| tint looks for one colour | 23 | 23 | 14 |
| colour table | 120 | 88 | 12 |
| nothing at all | 15 | 37 | 135 |

Day values, over all maps:

| | least | 10% | middle | 90% | most |
|---|---|---|---|---|---|
| saturation | 0.735 | 1 | 1 | 1.2 | 1.6 |
| tintAmount | 0 | 0 | 0 | 0.14 | 1 |
| glow | 0 | 0 | 0.22 | 0.61 | 1 |
| glowLevel | 0 | 0 | 0.05 | 0.2 | 0.97 |
| glowAmplify | 0 | 0 | 0.18 | 0.42 | 1.4 |

- The night differs from the day on 208 maps, its glow on 190.
- There are 5,141 zones, 3,590 with an effect of their own. 1,891 are type 3, and those have no shape at all: a camera
  never comes into one. The other 3,250 are type 5 and have 1 to 8 shapes each.
- Of those 3,250, 1,922 on 203 maps have another day effect than their map, and 1,428 on 201 maps change between day and
  night.
- 57 table files, all 256 x 16.
- Shapes: 227 balls, 39 drums, 3,051 outlines. 250 zones on 83 maps have a round one, and 238 of them only round ones.
- So the filter is mostly glow. Few maps have a strong tint for the whole map; the strong ones are in zones.

## What castlemist does

`world_filter.cpp` does the three steps above for the Map window's **In-game** look, after the scene, the particles and the
weather, and before the marker icons, outlines and names. **Filter** turns it off.

- **Only In-game.** Materials and Shader are for looking at textures and shaders. Neither has the map's haze, so the filter
  would work on a picture the game never has.
- Zone weights are taken at the camera. A free camera has no character to look at.
- Balls, drums and outlines all count.
- Override blocks and zone types 3 and 4 are left out.
- Blur by distance, light rays, corner shadow and edge smoothing are not drawn.
- A colour table that is not loaded yet counts as the plain one.

The glow takes its light from our picture. Where ours is brighter than the game's, for one because we draw no shadows, the
glow is too strong as well.

Checked against the wiki's day pictures from about the same spots. Mean red, green, blue of the whole picture; "off" is how
far that is from the game's on average. "After" has the filter, the windows, the sun's glow and the under-water look.

| place | the game | before | off | after | off |
|---|---|---|---|---|---|
| Shaemoor's cemetery | 85, 84, 62 | 72, 84, 81 | 11 | 97, 112, 105 | 28 |
| Divinity's Reach | 83, 68, 56 | 104, 85, 67 | 16 | 119, 92, 72 | 25 |
| Lion's Arch | 109, 127, 129 | 132, 132, 116 | 13 | 162, 165, 144 | 35 |
| Crystal Oasis, desert | 197, 173, 140 | 145, 130, 116 | 40 | 206, 183, 154 | 11 |
| Caledon Forest, jungle | 130, 141, 102 | 112, 125, 83 | 18 | 122, 141, 87 | 8 |
| Wayfarer Foothills, snow | 155, 160, 163 | 174, 189, 205 | 30 | 189, 203, 214 | 42 |
| Caledon Forest, under water | 67, 92, 81 | 68, 73, 57 | 14 | 80, 97, 84 | 7 |

The three that were too bright before got brighter still. Zones are not the reason: at Lion's Arch and in the snow the game
uses the map's own block too, and the zones at Divinity's Reach have no light or haze of their own.

These pictures had **Effects** off, so without lamplight, fires and smoke. With Effects on the desert, the jungle, the
cemetery by day and the under-water place stay the same to within 1. The other three get a little brighter:

| place, Effects on | Filter off | off | Filter on | off |
|---|---|---|---|---|
| Divinity's Reach | 109, 89, 69 | 20 | 125, 96, 74 | 29 |
| Lion's Arch | 134, 134, 117 | 14 | 166, 169, 146 | 39 |
| Wayfarer Foothills, snow | 176, 191, 206 | 32 | 191, 204, 215 | 44 |

The cemetery at night, Effects on, against the game's 47, 61, 70: 55, 73, 82 without the filter (off 10) and 44, 60, 69
with it (off 2). In the lower half alone the filter is a step away, 5 to 10: the game has bright mist on the ground there,
which we do not draw yet.

None of these places lies in a round zone.

**Under water the client also bends the picture in slow waves** (`0x140d6caf0`). Not drawn.

## If an export should have it

Not built. A Unity post-processing profile could take most of it: saturation, the tint without a focus, and the table as
an LDR lookup. Unity's bloom has another curve and works before tone mapping, so its glow would only be close. The world
export already writes `environment.effect` and the tables as PNG.

The world export's `environment.zones` has only outlines. Balls and drums are left out, and a zone that has only those is
not in the list.
