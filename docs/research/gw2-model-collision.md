---
id: gw2-model-collision
type: research
title: Guild Wars 2 model collision files (hvkC)
topics:
  - binary-formats
  - terrain-world
  - asset-dependencies
confidence: high
validation: validated
provenance:
  - Castlemist struct template and every hvkC entry of the indexed Gw2.dat, 2026-12-20
  - A reference picture of entry 21823 (6 meshes, 143,224 triangles), 2026-12-19
implementation:
  - src/format/model_collision.cpp
  - src/extract/collision_preview.cpp
  - src/ui/shell_model_collision.cpp
  - src/db/index_db.cpp
samples:
  - fileId:2141258
  - fileId:107745
  - fileId:1228149
  - fileId:3762077
---

# Guild Wars 2 model collision files (hvkC)

An `hvkC` packfile is one model's collision: the shapes the game tests movement against.
The `cmaC` manifest ([gw2-collision-manifest](gw2-collision-manifest.md)) says which model
each one belongs to. A map's own collision (`havk` inside `mapc`,
[gw2-world-frame](gw2-world-frame.md) §7) has the same layout.

## Census (2026-12-20 archive)

`cm_test_dat model_collision_dat.census_of_every_collision_file` reads every file.

| | |
| --- | --- |
| hvkC files | 9,252 |
| read / failed | 9,252 / 0 |
| chunk | one `havk`, version 16, in every file |
| files with no shapes at all | 3,459 |
| files with blockers | 1,134 |
| files with states | 5,794 (3,343 with two or more; 2,427 where the states differ) |
| parts / triangles | 7,920 / 4,289,510 |
| largest file | 143,224 triangles (fileId 2141258, baseId 21823) |
| triangles with a bad index | 0 |
| state entries naming a missing part or blocker | 0 |
| `flags` | 0 in every file |
| `surfaces` | one word per part, always 65535 |
| map placements (`obsModels`, `propModels`, `zoneModels`, `waterVolumes`) | none in any file |

## Layout

The root of `havk` v16 (v15 is the same for these fields). An array is a 32-bit count and
a pointer relative to its own field; the pointer is 4 or 8 bytes by the PF header.

| Field | Encoding |
| --- | --- |
| `boundsMin`, `boundsMax` | 2 × float3 |
| `flags` | u32 (always 0 here; meaning unknown, shown as a number) |
| `waterSurfaceZ` | float |
| `collisions[]` | `indices` u16[], `vertices` float3[], `surfaces` u16[], `moppCodeData` u8[] |
| `blockers[]` | `vertices` float3[] |
| `animations[]` | `sequence` u64, `collisionIndices` u32[], `blockerIndices` u32[] |
| `geometries[]` | `quantizedExtents` u8, `animations` u32[], `navMeshIndex` u16 |
| `obsModels[]`, `propModels[]`, `zoneModels[]`, `waterVolumes[]` | map placements; empty in hvkC |

- A **part** (`collisions[]`) is a triangle mesh. `moppCodeData` is Havok's search tree for
  it; Castlemist keeps its size and does not read it.
- A **blocker** is a loose set of points with no faces. The game treats it as the convex
  shape around them. Castlemist draws the edges of that shape.
- A **state** (`animations[]`) lists the parts and blockers that are solid while the model
  plays one animation.

`read_model_collision` checks every count, pointer and span against the chunk, caps the
totals, drops a triangle whose index is past its part's vertices (counted), and leaves out
a state's reference to a missing part (counted). A cut-off or damaged file gives
`Malformed` with a reason, never a partial read past the end.

## State names

`sequence` is the animation's name packed five bits a letter, first letter lowest
(1 = `a` … 26 = `z`): 464399 is `open`, 5881219 is `close`, 192720390330 is `zeropose`.
Every `sequence` in every hvkC file unpacks to letters. The most used:

| Name | Files |
| --- | --- |
| `zeropose` | 5,773 |
| `off` / `on` | 1,780 / 1,651 |
| `demolish` / `rebuild` / `repair` | 1,030 / 835 / 747 |
| `navmesh` | 737 |
| `damage` / `hit` / `hitdamage` / `destroy` | 718 / 709 / 689 / 458 |
| `close` / `open` | 410 / 401 |
| `launch` | 309 |

The viewer shows the name with its number, and only the number when one does not unpack.
`zeropose` is the default pose, which matches §7.1 of the world-frame note: it is the
`sequence` of most prop placements.

## Where the shapes sit against the model

A stored point `(x, y, z)` is at `(32x, 32y, −32z)` in the model's own space: the same
×32 and z flip as map collision (world-frame §7.2-7.3). Checked on 142 model and
collision pairs (`the_collision_fits_its_model_at_32x_with_z_flipped`): the size ratio's
median is 32.00 / 32.10 / 32.23 on x / y / z, and of the eight sign choices the z flip
alone fits best (median box overlap 0.76; keeping z gives 0.03). The flip mirrors each
triangle, so its winding is turned; 6,796 of 7,076 small parts then face outward.

The model is drawn **at rest**. A state made for an animation can sit somewhere else:
the picture entry's parts follow its `crashed` pose and stand beside the model at rest,
which is also what the reference picture shows. Posing the model per state is not done.

## In the app

An hvkC entry opens in the model view as **Model collision** (shell view 67): one colour
per part, red lines for blockers, the model in grey when **Model** is on (found through
`db::collision_model_link`), a state list when the file has states, and glTF export
through the ordinary model export. `tests/test_render_collision_view.cpp` draws a
hand-built file offscreen and checks the colours; the real-data group draws entry 21823.
