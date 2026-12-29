---
id: gw2-map-scene
type: research
title: "gw2-map-scene"
topics:
  - terrain-world
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation:
  - src/render/detail/math.h
samples: []
name: gw2-map-scene
description: GW2 map (mapc/area) prop-placement parsing + coordinated multi-model scene rendering in castlemist
metadata: 
  node_type: memory
  type: project
  originSessionId: 47e51c6f-31f3-480e-a546-008fa6fc0b77
---

A GW2 **map** as a collection of placed models: the first map viewer, 2026-07, and its fly view, 2026-08. Both view
paths are gone (`MapScene` and `map_fly` were removed in a1fec06; the Map Window replaced them). The proven frame,
terrain layout, materials, props and water are in [gw2-world-frame.md](gw2-world-frame.md); where the two differ, that
note is right. Test map fileId 2257438/2962409 → idx 179282, a small `mapc`.

## File format

A **`mapc`** (or `area`) PF packfile holds `trn` (terrain), `havk` (collision), `zon2`, `env`, `prp2` (props), … The
`mapc` container reuses the `area` chunk types, so `chunkType` falls back to the template's global `chunks` table. A
file with `prp2` is a map (test it BEFORE the GEOM check).

**Props:** `prp2` → `PackMapPropV21`: `propArray[]` = `PackMapPropObjV21`, `propInstanceArray[]` =
`PackMapPropObjInstanceV21` (a base prop + `transforms[]` = `PackMapPropTransformV21{position,rotation,scale}` of the
same model). Each: **`filename` → model fileId**, `position` float3, `rotation` float3 **Euler radians**, `scale`,
`bounds` float4. `gw2dat_cli map --index N`: 179282 = **14 props / 11 models**.

**Z is the vertical axis:** props sit near a constant Z (179282: z ≈ −100) and the main rotation is **rot[2] = yaw about
Z**. (This note said "Z-up"; up is **−Z**, [gw2-world-frame.md](gw2-world-frame.md) §1.1.)

**Prop rotation order is Y·X·Z**, verified against the client 2026-08; the XYZ assumed before put every pitched or
rolled prop wrong. The client's helper (`sub_1409C8920`) and its matrix are in [gw2-world-frame.md](gw2-world-frame.md)
§5.1. `PackMapPropObjV3{position:float3, rotation:float3}` matches `PrProp` (+32, +44). Of all six orders in
`math.h`'s row-vector basis **only `rotY * rotX * rotZ` matches**.

**Terrain:** `trn` = `PackMapTerrainV15` {`dims` dword2 (tiles), `heightMapArray` (heights = Z), `swapDistance`,
`verticesPerChunkSide`, `chunkArray`, `materials`}, placed by the **`parm` `MapParam.rect`** (x0, y0, x1, y1). 179282:
dims 64×64, 4900 samples, rect ±3072 (6144²), heights −1627..529.

- *Replaced reading:* "maps are SQUARE and the heights are one flat square grid": 179282 = 64² → 70² heights,
  rect ±3072; 176494 = 256² → 280², ±12288; 181140 = 320² → 350², ±15360 (side = chunks × 35/32, 96 units per chunk).
  The heights are 35×35 blocks per chunk with an apron, and maps need not be square (gw2-world-frame §3).
- **Terrain does NOT follow water:** water is a flat quad at the `havk` `waterSurfaceZ` over the cells that dip below.
  Maps "looked compressed" because the camera framed the whole terrain (6k-30k units) while props cluster in the
  middle; framing on the PROPS' box fixed it (181140). Flat zones are real (181140: ~680 units of relief over 30720).

## The 2026-07 viewer

Unique models were loaded once (cap **600**) and placed per instance, props without skinning, opaque then effects.
Loading on a worker pool (`std::thread::hardware_concurrency`; a file handle per read, GPU upload on one thread) took
179282 from **~35 s to ~10 s**. Verified: `GW2_AUTOLOAD=179282` shows its 11 models in place (palm, structures, teal
platform, striped cylinders, marker rows, coral).

**Made-up terrain look** (NOT the game's textures): grass `0.24,0.42,0.17` to rock by `smoothstep(0.28,0.62, 1-up)`, and
blue water (alpha 0.78) at the **30th-percentile height** when a basin is ≥ 4 units deep. Heights were clamped to
±4000 of the median. Not done then: the real ground textures (`trni` = `MapTerrainImg`; since: gw2-world-frame §4),
`rive` / `watr` water, `env` / `lght` light, streaming and LOD.

**Uncompressed DDS (2026-07):** `parse_dds` took only BC1-BC7, so plain DDS (fileId 2590159 = 32-bit BGRA, masks
B = 0xFF, R = 0xFF0000, no FourCC) was blank. Now 32 bpp BGRA / RGBA, 16 bpp 565 / 1555 / 4444, 8 bpp → R8 and DX10
headers (pitch = width·bpp); the GPU does the B/R swizzle.

## The fly view (`RenderMode::MapFly`, 2026-08)

Geometry only (no textures, materials, game shaders or transparency), because the orbit path did one cbuffer update +
one draw per *instance per submesh* and framed the map with a Y-up camera. What it taught:

- One vb/ib per model with all its submeshes (legal without materials): **about one draw per visible model per LOD**. A
  16-byte vertex (position + normal / AO as R8G8B8A8_UNORM) against 144; 64 bytes per instance.
- **AO baked per model at load:** a 32/48³ occupancy grid, 16 cosine-weighted rays × 8 voxels per vertex. It cannot see
  between objects.
- The free camera holds an orthonormal basis, NOT yaw / pitch: no pole, no clamp, it can fly inverted; roll builds up
  by design (`fly_level()` levels it).
- Frame on the FULL scene box: the prop-only box started the camera *under* the terrain on maps with clustered props.
- Light: hemisphere ambient + one directional light from `env`, × AO, × layer albedo, then **gamma-encoded** (the swap
  chain is not sRGB; raw linear looked dark and muddy).
- A map and a single model can be loaded together; layers: Props / Terrain / Zones / Collision.

See [[castlemist-app]], [[gw2-skeleton]].
