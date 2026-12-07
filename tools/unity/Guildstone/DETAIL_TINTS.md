# Guildstone detail tints (2026-11-25)

GW2 tints zone scatter per zone layer: `zon2` `PackMapZoneLayerDefV23.hslRanges[4]` (H, S, L ranges; 4th unused here) plus
`PackMapZoneModelV23.hslOffset`. castlemist reads them (`world/zones.cpp`) but the export never applied them, so the
same mesh rendered its raw texture colour everywhere (petals white instead of red, beach rocks grey instead of black).

Formula used (UNPROVEN, checked against the textures: grey petals x tint = red, dark pebbles x 1.7 = tan):
`albedo x 2 x HSLtoRGB(h, s, l)` at the range midpoint; petals use l near the dark end (2.0, 0.25, 0.2).

- `DetailTintSetup.cs.txt` (kitwright snippet): tinted material copies (`_Color`) + prefabs `<id>_t<v>` in
  `Assets/Guildstone/SyntriKit/Detail/Tinted/`.
- `DetailTintApply.cs.txt`: per terrain tile, swaps each prototype for its `_t0` and splits the pebble (186659, 186660,
  106790) and dirt (71396, 73090, 70092) families' cells into `_t1` by a zone raster (`variant_pebble.png`,
  `variant_dirt.png`, 2048 over the 3072 m terrain, top row north; built from the scatter records' zone by nearest record).
  Counts per cell are kept, so placement and density are unchanged. 15 -> 21 prototypes per tile.
- Backups: `C:/UnityProjects/GuildstoneBackup/detail_tint_2026-11-25/` (16 tile assets + the two rasters).
- Not done: the GPU grass and GPU flowers (one colour per species; GW2 tints grass 2643021 pink-red in zone 154).

## Merged props lost their placement colour (2026-11-25)

GW2 prop placements carry `color` (byte4, B G R A, 0x80 = neutral; shaders that read ModelColor use albedo x colour x 2).
castlemist's `PropColors` gives tinted props a `Materials/Tint/<base>_c<RRGGBB>` variant, but the cell merges in Guildstone
used the untinted base material, so leaf litter (3193372: green / red per zone), autumn trees 89185 (orange, some pink /
purple), ivy 3193343 etc. drew in raw texture colours inside merged meshes.

`MergedPropTints.cs.txt` (kitwright snippet, SessionState `cm_mtint_write`): for every submesh under a `Merged*` object whose
material has tint variants, the GW2 placements of that model inside the submesh bounds (+1 m) vote; the dominant colour's
variant is assigned (created when missing). Input `C:/UnityProjects/GuildstoneBackup/prop_colours_syntri.txt` (non-neutral
prp2 placements, from `gw2dat_cli parse` of map 3415804). Guildstone: 497 merged submeshes tinted (63 held mixed colours: the
majority wins), 415 have only neutral placements. Writes are slow (prefab overrides): run in batches of 20.
Lasting fix still owed in the source project: colour props before merging, and merge by tinted material.

## Red bloodstone grass and missing flowers as terrain details (2026-11-25)

`DetailAddScatter.cs.txt` adds scatter models as terrain detail prototypes from per-tile count grids
(`GuildstoneBackup/det_flowers/`: `tile_<x>_<z>.bin` = uint8 1024x1024 per name in `tile_<x>_<z>.txt`, row = z; `protos.json`
name/fid/tint/scale range), built from the scatter records (`syntri_foliage_records.npy`, translation m[9:12]: X = x*0.0254-39.35,
Z = y*0.0254) grouped by zone tint. Detail meshes are baked from the kit FBX (`SyntriKit/models/<id>/<id>.fbx`, GW2 units,
widths = record scale x 0.0254). Added: 2643022 (bloodstone red grass, zone 154: 4,165; zone 2387 orange: 129), 193266/193267
(yellow / blue flowers), 189580/189582 (dandelions). Tiles 0_1, 0_2, 1_1, 1_2, 2_1, 3_1. Backup before: `GuildstoneBackup/detail_flowers_2026-11-25`.

Tint finding: GW2 foliage tint behaves like a COLORISE (texture lightness kept, hue/saturation from the HSL range), not a
multiply: the green grass atlas cannot turn red by multiplication. The red grass uses a per-channel _Color fitted to the blade
texture's mean (2.3, 0.3, 1.0); a proper colorise needs shader support (_Color is multiply-only).
