---
id: gw2-map-shadows
type: research
title: "Map shadows (mpsd)"
topics:
  - binary-formats
  - terrain-world
confidence: medium
validation: partially-validated
provenance:
  - Retail Gw2.dat surveyed 2026-12-21 (all 281 mpsd files)
implementation:
  - src/format/map_shadow.cpp
  - src/extract/map_shadow_preview.cpp
  - tests/test_format_map_shadow_dat.cpp
samples:
  - fileId:192445
  - fileId:190924
---

# Map shadows (`mpsd`)

Surveyed 2026-12-21 against the archive of that day (281 files). Reader:
`castlemist/format/map_shadow.h`. Tests: `tests/test_format_map_shadow.cpp`
(synthetic) and `tests/test_format_map_shadow_dat.cpp` (real data).

## What it is

An `mpsd` file is a map's **baked sun shadow**: a depth picture of the map as the
sun sees it. One file per map. The map names it in its `shex` chunk
(`PackMapShadowExtV1 {filename, shadowDims}`).

## Survey

| | |
|---|---|
| files | 281, 627 MB unpacked (2.7 KB to 21.9 MB) |
| chunk | `shad` version 1 in all (the template also has version 0: the same without the sun vectors) |
| pointers | 4-byte in 126 files, 8-byte in 155 |
| picture | 256 x 256 to 8192 x 5760 (the tallest is 5248 x 7680), always whole tiles; median 2176 x 1920; 1627 megapixels in all |
| tiles | always 64 x 64; 16 to 11520 a file; 397204 in all |
| tile modes | 0 (one float) 191307 tiles, 2 (packed) 205897 tiles; no other mode exists |
| packed tile | 48 to 7708 bytes stored, always 8200 unpacked |
| world units per pixel | 13.7 to 64, median 31.4 |
| sun | elevation 25 to 90 degrees, 45 the most common (69 files); `dir.y` is 0 and `up` is (0, 1, 0) in 274 files |
| owner | every file is named by exactly one `mapc` `shex` chunk and `shadowDims` there always equals this file's size; 8 of 289 maps have no `shex` |

`src/format/map_shadow_owners.inc` is that list (shadow fileId, map fileId), made
by reading `shex` from all 289 `mapc` files. It is from this one game build: a
newer shadow file shows "Map: not known" until the list is made again.

## Layout

`PackMapShadowV1`, tightly packed, pointers self-relative:

```
dword2    shadowDims       picture size in pixels
dword2    tileDims         64, 64
array_ptr tiles            {dword compressionMode, array_ptr bytes}; columns * rows, row by row from the top
float[16] worldToShadow
float2    s, t, u          the baked box along the sun's right, up and forward axes
float3    shadowEye, shadowDir, shadowUp      (version 1 only)
```

`worldToShadow` is the box written as a matrix. For a map-space point as a row
vector, `(x, y, z, 1) * M = (u, v, depth, 1)`: `u` and `v` run -1..1 and `depth`
0..1 from the sun. Pixel = `((u + 1) / 2 * width, (1 - v) / 2 * height)`. In all
281 files `M[0][0] = 2 dir.z / (s1 - s0)`, `M[1][1] = 2 / (t1 - t0)`,
`M[0][2] = dir.x / (u1 - u0)`. Map space has +z down, so `dir.z > 0` is a sun that
shines down.

## Tiles

- **Mode 0**: 4 bytes, one float for the whole tile. 1.0 means nothing here. Exactly
  0.0 (762 tiles, in base ids 166465, 169442, 176413, 184415 and 194132 only) is read
  as "no data": UNPROVEN, but the next depth in those files is 0.15 to 0.28.
- **Mode 2**: a CmpDecompress Method 0 stream (the dat's own compression, without
  the 8-byte entry header). It unpacks to 8200 bytes: `float lo, float hi`, then
  64 * 64 `u16`. Each `u16` is the **difference from the pixel before it**, modulo
  65536, running over the whole tile row after row. The sum is a code:
  - 65535: outside the baked area (it forms the border around the map);
  - 65534: nothing casts a shadow here;
  - anything else: `depth = lo + code / 65535 * (hi - lo)`.

How this was found: every mode 2 tile starts with a word whose top 4 bits are 0
and the tables after it are 5-bit code lengths, as in a dat entry. Asking the
decoder for 8192 or 8200 bytes works; 8224 runs out of input. The first 8 bytes
read as two floats with `lo <= hi` in every tile. Read as plain `u16` the picture
is mostly zero with thin edges, which is what differences look like.

UNPROVEN: the divisor (65535 or 65533; they differ by less than a code), and what
the game does with 65534 against 65535. The two meanings above are read off the
picture. Mode 0 tiles with a value below 1.0 exist (29462 in 246 files; 4782 in file 2414076): they
decode as that depth; why a whole tile has one depth is not known.

## Proof

The decoded picture was tested against the terrain of two maps. Each terrain
sample (32 units apart) goes through `worldToShadow`; where it lands on a stored
depth, the terrain can be at that depth (it is the caster) or behind it (it is in
shadow), but never in front. Tolerance: 64 map units along the ray.

| map | mapping | in front | at the depth | behind |
|---|---|---|---|---|
| Queensdale 192711 (shadow 192445) | as above | 1.0 % | 26.7 % | 72.3 % |
| | v not flipped | 29.6 % | 2.3 % | 68.1 % |
| | mirrored in u | 50.0 % | 0.1 % | 49.9 % |
| | moved 64 pixels | 87.6 % | 1.3 % | 11.1 % |
| | z negated | 2.5 % | 1.2 % | 96.3 % |
| Lion's Arch 191000 (shadow 190924) | as above | 3.8 % | 17.2 % | 79.1 % |
| | v not flipped | 29.8 % | 2.2 % | 68.1 % |
| | mirrored in u | 47.0 % | 0.2 % | 52.8 % |

Only the documented mapping puts a fifth of the terrain exactly on the stored
depth and almost none in front. No Queensdale terrain sample lands on code 65535.
Drawn on the terrain, the shadows fall east of cliffs and trees (the sun is in
the west), and Lion's Arch shows its dome's lattice.

Not explained: a plain "behind the stored depth is in shadow" test darkens 46 %
of Queensdale's terrain and 64 % of Lion's Arch's. Lakes and the sea are whole
dark areas, so water surfaces are most likely in the picture too. The shapes also
look wider than the things that cast them.

## What the viewer shows

Depth as grey: black nearest the sun, white farthest, stretched over the file's
own range. Codes 65534 and 65535 and flat tiles of 1.0 or 0.0 are transparent. A picture
over 4096 x 4096 pixels (11 files) is shown at half size. There is one
layer: no cascades.

## Timings (debug build)

Largest picture (2414076, 8192 x 5760, 11520 tiles): 1.5 s to decode, 3.2 s to
open through the entry extractor (that includes reading the archive's tables
again to find the map). All 281 files: 84 s. A release build of the same decode
took 0.6 s for the largest file.
