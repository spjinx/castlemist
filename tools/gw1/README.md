# tools/gw1 — Guild Wars 1 maps as castlemist world exports

`gwmb_to_world.py` turns a GW1 map exported by
[GuildWarsMapBrowser](https://github.com/spjinx/GuildWarsMapBrowser) (GWMB) into a castlemist
world-export folder, so **Castlemist > World importer** in Unity imports it like a GW2 map
(Unity Terrain mode, Castlemist shader, scale 0.0254).

```bash
# 1. export the map with GWMB (headless fork)
GuildWarsMapBrowser.exe --dat <Gw.dat> --out <gwmbDir> --export-map 380703
# 2. convert, then make the .fbx files with Blender (castlemist_world.py --to-fbx)
python tools/gw1/gwmb_to_world.py <gwmbDir>/gwmb_map_380703 <outDir>/map_380703_ScarredPsyche --fbx
# 3. check
python -I tools/world/validate_manifest.py <outDir>/map_380703_ScarredPsyche --plan --mode terrain
python tools/gw1/test_gwmb_to_world.py <gwmbDir>/gwmb_map_380703 --quick
```

numpy + Pillow only (Python 3.12). Files: `gwmb_to_world.py` (driver, manifest, cells, sky,
light, walls), `gwmb_terrain.py` (terrain grid, GWMB's layer logic, albedo bake),
`gwmb_models.py` (models, materials, bakes), `gwmb_glb.py` (glTF writer),
`test_gwmb_to_world.py`.

## Input

GWMB v8 exports (`map_<hash>.json` with `terrain.vertices[].uv_coord0..3`, `terrain_grids`,
`environment`, `shore`, `pathing`; `model_0x<HASH>_gwmb.json`; `<hash>.png`). Older exports
(per-vertex `texture_index`, no atlas) work too: the texture grid is rebuilt from the vertices
(that format lacks the grid's top row, copied from the row below; no shadow bytes, no
environment, no pathing). Optional keys are used when present and skipped (with a warning)
when absent. A per-submodel `should_cull` (the file's no-cull bit, not exported yet) is
honoured if GWMB adds it.

## Frames

GWMB reads the map file's `(X, Y, Z)` as `(X, -Z, Y)` (x east, y up, z north, left-handed).
The file's own frame is castlemist's map space (x east, y north, z down, left-handed), so
`map = (x, z, -y) × unit`: a proper rotation, triangle winding kept. The frame probe
(`probe.glb`) passes castlemist's own `--check-probe`.

**Prop rotation.** GWMB exports, for each placement, the file's up vector `A` as
`model_up` and its forward vector `B` as `model_look = (-Bx, -By, Bz)` (with a matching
`model_right`), and draws `world = pos + s · [right; up; look] · v`. For upright props that is
a rotation about up; for tilted props (about a fifth of them) GWMB's rows are not orthonormal
(sheared, some degenerate). The converter uses local +Y → `B`, local +Z (down) → `-A`,
local +X → `B × -A`: identical to GWMB for every upright prop (tested to 1e-16), and a proper
rotation for the tilted ones.

## Unit

Map units are GW2 inches (0.0254 m, the importer's scale). `--unit` sets map units per GW1
unit; **default 0.7874 = 0.02 m per GW1 unit**, the scale GWMB's Blender add-on uses. Evidence
from Scarred Psyche's props at that scale: coffin (352900) 100 units long → 2.0 m (1 unit = 1
inch would make it 2.54 m); headstones (352885 / 352863) 57–60 units tall → 1.14–1.2 m
(1.45–1.52 m as inches); pumpkins (352870) 10 units × placement scale 1.4–2 → 0.28–0.40 m.
The ship (157797) is 4365 units long, 87 m (111 m as inches). `--unit 1` reads GW1 units as
inches.

## Terrain

* Grid: GWMB's (`Terrain::GenerateTerrainMesh`), 96-unit cells; rows 1..dim_z and columns
  0..dim_x−1 are real data, the rest is clamped and cut out with Unity Terrain holes.
* Chunks = GW1's own 32 × 32-cell chunks (3072 units); Unity tiles = 4 × 4 chunks, so
  `heightmapResolution` 129 samples every GW1 grid vertex exactly; heights are 16-bit over
  the map's range.
* Albedo: GWMB's layer selection (corner masks, `VARIANT_LOOKUP`, the per-chunk Park-Miller
  quadrant pick, 180° rotations, 8.5-texel borders) ported exactly — every non-neutral layer
  corner matches the v8 export's own atlas UVs — and `TerrainRevPixelShader`'s blend
  (`t0`, `lerp(t1, t1.a)`, `lerp(t2, t2.a)`) × 1.4 (`--terrain-gain`), sampled with
  mipmaps and 2 × 2 supersampling. `--texels-per-chunk` (default 1024 → 4096² per tile).
* GW1's per-vertex `shadow_map_byte` looks like baked terrain lighting (dark in gullies and
  on shaded slopes); it is multiplied in at weight `--terrain-shadow` 0.5 (Unity adds its own
  shading; 1 = GW1's full baked shading, 0 = none).
* Mesh mode: each cell glb also has a `Terrain` mesh and `cells/<id>_albedo.png`
  (`--cell-texels-per-chunk`, default 256).

## Materials

GW1 "old" models (`pixel_shader_type` 4, or 6 in older exports) stack up to 8 layers on
different UV sets (`OldModelPixelShader.hlsl`). Castlemist/GW2 draws one base colour, one
detail-multiply2x mod, a packed map and emission, each on its own UV set. The converter
evaluates GWMB's shader loop per texel (gamma space, with GWMB's alpha accumulation, skip
rules and ×1 / ×2 factors) and splits it:

* **base** = the layers on layer 0's UV set, combined per texel (exact); the vertex-lighting
  stand-in is chosen so the first layer comes out as its own texture. A single plain layer
  is referenced as is.
* **mod** = the multiply layers on other UV sets: their product / 2 (detail-multiply2x).
  One layer ×2 is referenced as is; several on one set are combined per texel (exact);
  several sets are **baked** into the UV space of the least self-overlapping set (usually
  GW1's 0..1 lightmap-like layer), up to `--max-bake` 1024² — the tiling detail layers are
  softer there than in GW1, and parts where that set overlaps itself share one bake (both
  warned per material).
* **shine layers** (flags 3 / 5 on the base UV set: shared highlight maps such as 8197,
  283714, 127740 on tombs, stones, pumpkins) add a texture weighted by the colour's alpha.
  `--additive-layers reflection` (default) maps that weight to the packed map's smoothness /
  reflection / specular mask × `--gloss` 0.8; `emission` makes the added light an emission
  map; `bake` adds it into the base colour as GWMB draws it.
* **glow / fire effects**: materials whose every layer has flag 1 or 2 (flames, halos,
  light shafts, lightning, glow rings — black or alpha-faded cards) are **additive**
  (castlemist mode 4: One One, unlit, two-sided), colour premultiplied by alpha.
  `--no-additive` draws them as alpha materials instead.
* alpha: the accumulated GW1 alpha; mostly binary → **Cutout** (cutoff `--alpha-cutoff`
  0.5, two-sided: foliage stays cut-out), otherwise **Fade**; `--force-cutout`.
* "new" models (5 / 7): the first colour layer, as GWMB's `NewModelPixelShader`; GW1 normal
  maps only with `--normal-maps` (their convention is unproven).
* LODs: `indices_med` / `indices_low` become `<node>_LOD1` / `_LOD2` (`lods.levels` 3);
  GW1's switch distances are not exported: `--lod-distances` (default GW2's 3500 / 7500).

Each `materials.json` entry keeps a `gw1` block (layers, flags, UV sets, what was done).

## Colliders, water, sky, light

* Cell colliders: `Collider_0` = walls along the boundary of GW1's walkable area (the union
  of every pathing plane's trapezoids, rasterised at `--wall-grid` 24 units, marching
  squares, from 200 below to `--wall-height` 1200 above the ground, two-sided) so players
  cannot leave where GW1 players could not; `Collider_1` = the opaque props' lowest-LOD
  render meshes (`--no-prop-colliders`; pathing walls only with `--walls`, off by default since 2026-11-10 because they blocked play). The walls are also written to
  `pathing_walls.obj`. The terrain collides through Unity Terrain.
* Water: GW1's plane at `surface_base_height`; a `Water` quad in every cell whose terrain
  dips below it, textured with the water colour texture at alpha 0.6; `water.shallow` /
  `deep` are GW1's pattern / absorption colours (meaning unproven).
* Sky: an approximate equirect (GW1 background texture round the horizon, fog colour below).
* Light: GW1 lighting as GWMB's browser derives it (rgb / 510, HSL lightness raised to
  max(intensity × 0.9, 0.7 ambient / 0.5 sun)); GW1's sun direction is not exported, GWMB's
  default (1, −0.98, 0) is used. Fog → `environment.haze` (Linear fog distances); the height
  fog is kept but not drawn.
* Spawn: the centre of the largest ground-plane pathing trapezoid.

## Animation

The GWMB fork's model export adds, for a model whose hash has a valid clip, an `animation` block
(skeleton parents and base positions, raw position / rotation keys, segments, sequences, the
default loop, and GWMB's own skinning matrices from `AnimationEvaluator::ComputeSkinningFromHierarchy`
sampled at 30 per second over that loop) and per submodel `vertex_bones` (the one matrix each vertex
skins with, as `CreateSkinnedVertices`: palette or direct). When the model's own clip has no keyframe
motion it tries the files its FA8 / BBD chunks reference. Time: 100000 units per second (the
viewer's playback speed; segment boundaries fall on 3333-unit = 1/30 s frames).

Default loop = the viewer's auto-play pick (slow move, idle, run forward); props have none of those,
so the first local segment longer than one frame (what Play loops), else the whole timeline.

`gwmb_anim.py` turns each skinning matrix into a joint (rest T(base), inverse bind T(-base), animated
world TRS, flat under an `Armature` node) and the loop into one glTF animation `gw1loop`; the model
lists `clips: ["gw1loop"]` and every placement `clip: "gw1loop"`, so the importer builds a looping
Animator per model. A clip without motion, or anything malformed, stays static with a warning.
Animated props are left out of the cell colliders. `--no-animations` keeps all static.

Body bones: GWMB's hierarchy inference parents a prop's static body bone (base at the origin, no keys
of its own) under the animated bone, so the whole lighthouse (157797) spun with its beam and the whole
windmill (373639) cartwheeled with its sails. Such bones are held at their bind pose (`--no-hold-body`
restores GWMB's drawing); the roots keep their tracks (the beam and the sails are root motion).
`--hold-roots <ids|all>` also holds root bones. The skinning is then re-evaluated with GWMB's own
algorithm from the exported raw keys (`gwmb_anim.gwmb_skinning`, which reproduces GWMB's exported
matrices to 0.03 units), and the test checks the glb against it.

## Generated normal maps

GW1 old models and terrain have no normal maps. `--generate-normals` (default 2.0, 0 = off) derives
them from colour: height = linear luminance minus a Gaussian blur of it (sigma 1/8 of the texture for
props, about 1/512 of the tile for terrain: fine grain only), Sobel, x strength, OpenGL convention
(green up). Props: opaque and cut-out materials only (not additive, Fade or the hanging cards), on the
base colour's UV set, at its size up to 1024, as `textures/gen/<sha1>_Normal.png` in `maps.normal`.
Terrain: `terrain/<tile>_normal.png` (RGBA: alpha 0 = never wet) at `--terrain-normal-size` 2048 in
`tiles[].normal`; the albedo then gets alpha 0 (no specular). The terrain heights are untouched.

Not converted: shore wave strips, clouds, UV / texture animations (flames are static cards),
sounds.
