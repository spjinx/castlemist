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
| `0x8` | not on the terrain |
| `0x10` | not on props |
| `0x80` | hidden until the game turns it on |
| `0x100` | the surface's normals |
| `0x2000` | a height grid of `gridSize` in place of the cut-out: drawn here as a cut-out |

No record has vertices of its own, and none uses another projection.

## The look

The material (AMAT) lists its textures by number only. Which one is the colour, which the mask, which UV
set each uses and how it blends come from the material's own pixel shader (`extract/shader_recipe.h`).
Nothing is a list of file ids. The order is the AMAT's `sortOrder`.

glTF has no additive blend. An additive decal's brightness is baked into the opacity of its picture, so its
black parts are clear.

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

- 104 decals move their picture (animated UVs or constants). They stand still.
- Relief decals (157432: light and shade only) are left out of glTF, which has no such blend.
- What turns a hidden decal on is game script, not in the map file.
