---
id: gw2-simple-models
type: research
title: "Simple models for a guide in the game (RefOBJ)"
topics:
  - asset-dependencies
  - performance
confidence: high
validation: partially-validated
provenance:
  - the source of RefOBJ (https://github.com/Girbilcannon/RefOBJ, MIT), read 2026-12-30
  - measured on the 1,255 models of the 1,310 homestead decorations of the 2026-12 archive
implementation:
  - include/castlemist/exportgltf/simple_obj.h
  - src/exportgltf/simple_obj.cpp
samples: []
name: gw2-simple-models
description: what the addon RefOBJ reads, which way up and how large, and how few faces a decoration can have and still look like itself
---

# Simple models for a guide in the game (RefOBJ)

[RefOBJ](https://github.com/Girbilcannon/RefOBJ) (MIT) is an addon by Girbilcannon. It draws one `.obj` model over the
game's picture, so a homestead builder can place decorations along it. Castlemist writes such a file with
**Export Simple OBJ (for RefOBJ)** and `gw2dat_cli simple-obj`.

**Not checked: the addon itself.** Nothing here was tried in the game. All of it is from the addon's source and
from reading our files back with the same rules (`tests/test_exportgltf_simple_obj.cpp`).

## What the addon reads

| Thing | Rule |
|---|---|
| Place | `<game>\addons\ReferenceObjects`, files ending in `.obj`, not in folders below it |
| File names | asked for as ANSI text, so letters outside the PC's own code page do not open |
| Lines | `v x y z` and `f`. Everything else is skipped: no materials, normals or groups |
| A face's corner | the number before the first `/`, from 1; below 0 counts back from the last point; one that names no point is skipped |
| More than 3 corners | a fan from the first |
| Loads when | there is at least one point and one face. There is no upper limit |
| Size and middle | not touched. A new model starts at the player with scale 1 |
| Axes | Y up. **x is turned over** before scale, turn and place |
| Unit | metres of the game's MumbleLink position |
| Back faces | "Backface culling" (on at first) keeps a triangle when `cross(c - a, b - a)` looks at the camera, after x is turned over. That is the front of a normal right-handed, anticlockwise file |

Every edge is drawn on the processor, with depth looked up along the line, three edges a triangle. So the face
count is what costs. A triangle is left out as a whole when a corner is behind the camera.

## Units and axes

The game gives its MumbleLink position as (x, -z, y) / 39.37 of its own map units (x east, y north, z down). RefOBJ
adds the turned model to that position. So a point (x, y, z) of a game model goes into the file as
`(-x, -z, y) / 39.37`, with two corners of each triangle changed over, because that mirrors it. The file is then a
normal right-handed one with Y up, and a model that RefOBJ does not turn stands as the game places it without a turn.

## Fewer faces

1. The parts on show, as in the other exports. Parts that only add light are left out.
2. The game's own detail level: the coarsest that still has as many faces as asked for.
3. Garland and Heckbert's quadric error metrics (1997) down to the count. Points are joined first (0.1 mm), and
   are only ever moved together, so no gap opens. Collapses that turn a triangle over come last.

**Planes alone are not enough.** A slat or a leaf goes flat first, for little. Once both sides lie on one plane,
shrinking it to nothing costs nothing. At 1,000 faces a cluster of bamboo lost all its stalks. The cost now has the
square of the area that goes added to it. It has the same unit (metres to the fourth) as the area-weighted
squared distance, so it needs no factor; 0.1, 0.3, 3 and 10 were no better.

Measured on all 1,255 models with the outline seen from six sides, back faces left out: the part two outlines share,
of all they cover together (1 = the same).

| Faces | Models made smaller | Middle | 5 % are below | Planes alone: 5 % below | Models at 0.9 or more |
|---|---|---|---|---|---|
| 300 | 1,023 | 0.95 | 0.77 | 0.71 | 1,002 of 1,253 |
| **1,000** (the default) | 780 | 0.98 | 0.89 | 0.86 | 1,199 of 1,253 |
| 3,000 | 486 | 0.99 | 0.95 | 0.94 | 1,247 of 1,253 |

- Two models have no surface at all.
- The middle decoration has 1,851 faces; 419 of the 1,253 have detail levels of the game's own.
- The count asked for was reached every time (never more, at most 5 % less). The slowest took about 2 seconds
  with eight models at once; 26 took more than 0.2 s.
- The worst are models of thousands of loose cards (a statue of 33,034 faces, beds of leaves). They have no surface to
  simplify: cards go until the count is right. Such a model needs a higher count.
- Joining points within 1, 5 or 20 mm instead of 0.1 mm changed nothing for the better.
