---
id: gw2-map-decals
type: research
title: "Map decals (dcal)"
topics:
  - terrain-world
  - materials-shaders
confidence: unassessed
validation: unassessed
provenance:
  - "Gw2-64.exe (PE timestamp 1797545871, static) and a count over all 289 maps, 2026-12-22"
implementation:
  - include/castlemist/world/decal_look.h
  - include/castlemist/world/decal_mesh.h
  - src/render/world_decals.cpp
  - src/exportgltf/world_decals.cpp
samples: []
name: gw2-map-decals
description: "Where a map's decals print, how big they are and how they are drawn and exported."
---

# Map decals (`dcal`)

2026-12-22. Read in `Gw2-64.exe` (PE timestamp 1797545871, static) and counted over all 289 maps of the
dat of that day. Code: `world/decal_look`, `world/decal_mesh`, `render/world_decals`,
`exportgltf/world_decals`.

## The rule

A record is a box (`position`, `extents` = half sizes, `rotation`) with a picture on its flat side. The
map loader (`0x140c56b80`) turns each record into a decal of the engine and maps its flags; the engine
builds the mesh when the map loads (box and rotation `0x1409cad20`; mesh `0x141569530` and the
functions it calls).

- It prints on the terrain and on the props named by `propIds` (a prop's `guid`), and on nothing else.
- Our choice: it skips a prop's far stand-in meshes (flags `0x4`, `0x1`), which lie off the real surface,
  unless the prop has nothing else. A region export prints only on the props it holds.
- Triangles that face away from the box's up side are dropped, the rest are cut to the box, and every
  point is lifted by one unit, so nothing fights with the surface.
- The normal is the box's; with flag `0x100` it is the surface's own.
- UV = (place in the box, 0..1, + offset) x scale; a negative offset mirrors that axis. There are two sets.

| flag | meaning |
| --- | --- |
| `0x2` | the picture moves (below) |
| `0x8` | not on the terrain |
| `0x10` | not on props |
| `0x20` | drawn even when decals are off in the settings |
| `0x80` | hidden until the game turns it on |
| `0x100` | the surface's normals |
| `0x2000` | a height grid of `gridSize` in place of the cut-out: drawn here as a cut-out |
| `0x1000` | the size changes differently in both directions |

Counts, limits and reach: [gw2-engine-map-drawing.md](gw2-engine-map-drawing.md) §4.

No record has vertices of its own, and none uses another projection.

## The look

The material (AMAT) lists its textures by number only. Which one is the colour, which the mask, which UV
set each uses and how it blends come from the material's own pixel shader (`extract/shader_recipe.h`).
Nothing is a list of file ids. The order is the AMAT's `sortOrder`.

glTF has no additive blend. An additive decal's brightness is baked into the opacity of its picture, so its
black parts are clear.

## Pictures that move

2026-12-31, `0x14156c0d0` and `0x1415771f0`. With flag `0x2` the game gives the material a matrix each frame, in this order:

- **size** about the middle, per axis: d = |second - first of the range|, size = sin(speed / d x t) x d + second (1 when d is 0)
- **turn** about the middle: `animRotation` x t, radians
- **slide**: `animTranslation` x t, in pictures

Only the pictures whose material has a `TexTransform` for them move, so the mask often stays. 95 decals have the flag, 84 of
them a speed. The rule for flag `0x1000` (up and down in a straight line) is never used.

## Counts

2498 decals on 141 maps, 35 materials, 472 textures. 5611 of 5717 prop names have a prop.

| | decals |
| --- | --- |
| can show when the map loads | 1643 |
| drawn | 1638 |
| not drawn: material 87345, a blend this does not know | 4 |
| not drawn: material 595536, no texture is a plain colour | 1 |
| can show, but nothing is in their box | 41 |

Most drawn: 191265 (136), 195149 (119), 1839188 (77), 520479 (74), 1262310 (73). Most records: 2642769
(329), but only 1 is drawn: 328 print on nothing.

The other 855 print on nothing (both `0x8` and `0x10`) or start hidden.

## Not done

- glTF shows a picture that moves as it lies at the start, at its full size.
- Relief decals (157432: light and shade only) are left out of glTF, which has no such blend.
- What turns a hidden decal on is game script, not in the map file.
