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
  - Gw2-64.exe of 2026-12-20, read without running it (2026-12-29)
implementation:
  - src/format/map_shadow.cpp
  - src/extract/map_shadow_preview.cpp
  - src/render/world_shadows.cpp
  - src/render/world_live_shadows.cpp
  - src/ui/map_window_shadows.cpp
  - tests/test_format_map_shadow_dat.cpp
  - tests/test_render_world_shadows.cpp
  - tests/test_render_world_live_shadows.cpp
  - tests/test_map_shadow_use_dat.cpp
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
  0.0 (762 tiles, in base ids 166465, 169442, 176413, 184415 and 194132 only) looks like
  "no data" (the next depth in those files is 0.15 to 0.28), but the client uses it as it
  is: everything under such a tile is in shadow.
- **Mode 2**: a CmpDecompress Method 0 stream (the dat's own compression, without
  the 8-byte entry header). It unpacks to 8200 bytes: `float lo, float hi`, then
  64 * 64 `u16`. Each `u16` is the **difference from the pixel before it**, modulo
  65536, running over the whole tile row after row. The sum is a code:
  - 65535: nothing here, depth 1.0 (it forms the border around the map);
  - anything else: `depth = lo + code / 65534 * (hi - lo)`. 65534 is no special code:
    it is the tile's farthest depth, `hi`.

How this was found: every mode 2 tile starts with a word whose top 4 bits are 0
and the tables after it are 5-bit code lengths, as in a dat entry. Asking the
decoder for 8192 or 8200 bytes works; 8224 runs out of input. The first 8 bytes
read as two floats with `lo <= hi` in every tile. Read as plain `u16` the picture
is mostly zero with thin edges, which is what differences look like.

The divisor and the one special code are PROVEN from the client's decoder
(`FUN_140c59380`). An earlier version of this note took 65534 for "nothing casts a
shadow here"; it is a real depth in 22.7 % of Queensdale's pixels. The client also knows a
mode 1 (plain `u16`, no differences); no file uses it. Mode 0 tiles with a value below 1.0 exist (29462 in 246 files; 4782 in file 2414076): they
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

## How the client draws it

Read from Gw2-64.exe (WinShadow.cpp, `FUN_140c5a0b0` and the tile decoders) and its
shaders (#1428, #2119, #2135, #2166). PROVEN unless it says otherwise.

- **On the graphics card**: a window of 512, 1024 or 2048 pixels (by quality) that follows
  the camera, one shadow pixel each, two floats: depth and depth squared (a variance shadow
  map). Pixels outside the picture are 0, 0.
- **Filter**: 3 x 3 pixels weighted 1-2-1 over both numbers, inside each tile, then linear
  sampling. No mips.
- **Test**: with `m` the filtered pair and `d` the depth of the drawn point:

  ```
  var = min(max(m.y - m.x * m.x, 0) + 5e-6, 1)
  p   = var / (var + (m.x - d)^2)
  p   = saturate((p - 0.4) / 0.6)      (the water's shader leaves this line out)
  lit = d < m.x ? 1 : p
  ```

  There is no other bias. The 5e-6 keeps a point up to 0.27 % of the box's depth behind the
  stored one partly lit.
- **Strength**: `w` is the light preset's `shadowInfluence`, mixed between the day and the
  night light. `sun = w >= 0 ? (1 - w) * lit : 1 - (1 - lit) * (1 + w)`. It scales the sun's
  part only (`N.L * sun colour`); the ambient stays.
- **Time of day**: nothing switches the shadows off at night. The baked direction stays,
  and so does the light's (see gw2-day-night.md); only `w` changes with the hour.
- **Near and far**: within a few hundred to 10000 units (by quality) the client draws live
  shadows (1 to 3 cascades, 18 taps; numbers in
  [gw2-engine-last-picture.md](gw2-engine-last-picture.md), section 3) and blends into the baked picture over the outer half of
  the last one. The older forward shaders take the darker of the two. So the baked picture
  is the **far** shadow; near ones in the game are sharper.

### Is so much shadow right?

Yes. The client's own test gives about the numbers that looked too high (`cm_test_dat`, group
`map_shadow_use_dat`):

| map | ground in shadow | above water | under water | the water's face | `w` day / night |
|---|---|---|---|---|---|
| Queensdale | 47.0 % | 46.4 % | 51.8 % | 19.4 % | -0.29 / -0.23 |
| Lion's Arch | 64.8 % | 66.2 % | 60.6 % | 25.7 % | -0.20 / -0.20 |
| 2414140 (the largest) | 15.9 % | 20.1 % | 12.5 % | 5.7 % | -0.24 / -0.24 |

The light preset's sun and the picture's direction are the same in all three
(cosine 1.0000). Likely reasons for the large share (not measured one by one):

- much of that ground is under a cliff, a building or trees, where nobody looks from above;
- a slope that faces away from the sun is "behind" itself, but has no sun to lose;
- a shadow keeps 20 to 29 % of the sun (`w` below 0), so it looks weaker than its share.

Drawn, the shadows start at the foot of the thing that casts them and fall away from the sun.
Beside screenshots of the game on the wiki (Grenth's and Dwayna's roads in Divinity's Reach,
Amnoon, the Trader's Forum) the same places are dark: the columns' shadows in Amnoon, the
street under Dwayna's bridge, the ground under the squid statue. One pixel is 14 to 64
units, so close up they are soft and wider than what casts them; the game hides that
behind its live shadows.

## How the Map Window draws it

The **Shadows** button, off at first. `src/render/world_shadows.cpp` keeps the whole picture
as 16-bit depth and does the client's filter in the shader. Differences, castlemist's choice:

- the 3 x 3 filter crosses tile edges (the client's stops there);
- a point outside the picture is lit;
- far away, where many shadow pixels fall in one screen pixel, a smaller averaged copy with
  mips takes over, against flicker. The game's own forward shaders read that copy too;
- live shadows stand before it up to 5,000 units from the camera, in the In-game look with **Picture** on Medium or High
  (`src/render/world_live_shadows.cpp`); elsewhere the baked picture is all there is, so moving things cast none;
- in the In-game look the water's face takes no shadow (its shader's slot 37 is not filled).

The picture is read when the button is first on, on its own thread, and goes to the graphics
card 8 MB a frame. The largest (8192 x 5760): 0.28 s to read by itself, 0.6 to 0.7 s while
a map loads (debug build), 120 MB on the card (90 for the picture, 30 for the copy).
Queensdale: 0.08 to 0.2 s, 23 MB. The time of a frame did not change measurably (2.0 to 3.1 ms on
the card in Lion's Arch with and without). Exports do not use it.

## What the viewer shows

Depth as grey: black nearest the sun, white farthest, stretched over the file's
own range. Code 65535 and flat tiles of 1.0 or 0.0 are transparent. A picture
over 4096 x 4096 pixels (11 files) is shown at half size. There is one
layer: no cascades.

## Timings (debug build)

Largest picture (2414076, 8192 x 5760, 11520 tiles): 1.5 s to decode, 3.2 s to
open through the entry extractor (that includes reading the archive's tables
again to find the map). All 281 files: 84 s. A release build of the same decode
took 0.6 s for the largest file.
