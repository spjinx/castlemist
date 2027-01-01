---
id: gw2-map-overrides
type: research
title: "What a map changes on the objects it places"
topics:
  - binary-formats
  - terrain-world
confidence: high
validation: partially-validated
provenance:
  - gw2dat_cli map-overrides over all 289 maps, game file of 2026-12-22
samples: []
implementation:
  - tools/gw2dat_cli/main.cpp
  - include/castlemist/world/prop_swaps.h
  - src/world/props.cpp
  - src/exportgltf/world_lods.cpp
  - src/render/world_draw.cpp
  - tools/blender/castlemist_world.py
---

# What a map changes on the objects it places

A map places a model (a MODL file) many times. Each placement in the map's `prp2`
chunk can change how that one copy looks. This note counts every such change over all
289 maps: 2,431,027 placements. Run it again with

    gw2dat_cli map-overrides --dat Gw2.dat --index gw2_index.db --template gw2_packfile.json

(about 17 minutes; `--map <file id>` does one map).

## 1. The table

"Uses" are placements unless the row says something else. "Drawn" says which outputs
use it now: MW = Map Window, B = Blender import.

| Kind (field) | Maps | Uses | Models | MW | B |
|---|---:|---:|---:|---|---|
| Other textures (`blitTextures`) | 264 | 727,239 | 6,176 | yes | yes |
| - a texture slot of the model takes one | 264 | 677,378 | 4,286 | yes | yes |
| - it names the model's own file again | 101 | 11,308 | 257 | nothing to do | |
| - the model has no slot of that name | 207 | 38,553 | 2,033 | nothing to do | |
| Shader values (`constants`) | 224 | 208,951 | 3,036 | Shader, In-game | no (1) |
| Colour (`color`, not neutral) | 261 | 144,596 | 75,312 | yes | yes |
| - a shader of the model reads `ModelColor` | 237 | 63,455 | 2,451 | yes (3) | yes (3) |
| - copies of a coloured base (`propInstanceArray`) | 175 | 64,856 | 694 | yes | yes |
| Other set of materials (`permutation`) | 10 | 552 | 21 | yes | yes |
| Far stand-in mesh beside the real ones | 284 | 803,230 | 6,214 | left out | hidden |
| A part hidden at the start of the clip | 281 | 77,458 | 2,173 | hidden (2) | hidden (2) |
| Parts a clip shows and hides as it plays | 285 | 150,259 | 3,395 | shown all the time | shown all the time |
| Has cloth | 235 | 16,245 | 633 | yes, still | yes |
| - only cloth, no other mesh | 175 | 6,127 | 170 | yes, still | yes |
| No mesh at all (effects, sounds) | 261 | 26,861 | 519 | effects only | no |
| Own LOD distances (`flags` bit 16) | 265 | 420,628 | 12,190 | screen size instead | no |
| Clip (`animSequence`) | 277 | 66,122 | 3,292 | yes | yes |
| On a numbered layer (`laye`) (4) | 157 | 126,139 | 6,522 | all shown | all shown |
| Decals (`dcal`), records | 141 | 2,498 | | see `gw2-terrain-to-unity.md` | |
| Zone layers (`zon2`), records | 258 | 12,628 | 1,001 | see `gw2-terrain-to-unity.md` | |
| Shore strips (`shor`) | 0 | 0 | | none exist | |

(1) 2026-12-29: the Materials look uses `prkfall` on the layer that faces up
([gw2-map-layers.md](gw2-map-layers.md)). The Blender materials have no inputs for these values. They are in the world
folder's `manifest.json` (`instances[].constants`).

(2) Only when the clip never shows the part. A part that the clip shows later is drawn all
the time.

(3) In-game and Shader looks: always, by the game's own shader. Materials look and Blender: only
where the colour is on the whole texture (see §2, `color`).

(4) 2026-12-30: a layer shows, hides or animates its props when the server turns it on (festivals, event phases, story).
Only 37,107 props in the whole game are on a layer that does so ([gw2-content-rules.md](gw2-content-rules.md) §8).

No placement names an AMAT. The only way a placed object gets another AMAT is
`permutation`.

## 2. The kinds

**`permutation`.** A MODL can hold several sets of materials, each with a name (a
token64). An empty value means the first set. Names in use: `nopaint` 285,
`projector` 195, `smoke` 40, `ghost` 20, `winter` 9, `bloodstone` 3. On map 1262310
three models are placed with `nopaint` and have no set of that name; the first set is
used there. That the client does the same is not checked.

**`color`.** Four bytes read as blue, green, red, alpha: **LIKELY**. Read that way 40,861
coloured placements are warm and 12,597 cold; the other way round it is the reverse. It is the
byte order the client uses for the map's lights. 0x80 is neutral, because the shaders double
`ModelColor`. A material takes the colour only when its shader reads `ModelColor`, and
the shaders do four things with it:

- on the whole texture: foliage (AMAT 57644, 56795, 19911, 57714; the vertex shader hands it on), glows (234662);
- on the glow only (195330, 86320): a red "colour" on a stone beam is its red light, not red stone;
- on a second texture laid over the first (88452, 86258);
- on a masked part (75035, 81779).

2026-12-29: a material with colour layers ([gw2-map-layers.md](gw2-map-layers.md)) takes it on just
the layers its shader puts it on. For the others:

The Materials look and the Blender import have one plain texture, so they use the first kind only
(`placement_colours_all` in `src/extract/shader_recipe.cpp` tells them apart from the shader's
code). Before that check, girders on map 1957526 came out bright red. The copies in `propInstanceArray.transforms` have the colour of their base.

**Far stand-ins.** A mesh with flag 0x4 (and 0x1 in some models) is a rough copy for
far away. Drawn with the real meshes, it pokes out of them: the white patches on rock
71469 (map 1839188).

**Parts a clip hides.** A mesh can be tied to a visibility bone (`visBone`), and a clip
switches that bone on and off. Castlemist leaves out the parts that the placement's clip never
shows. It does not switch parts on and off while the clip plays.

**Layers.** The map stores numbers, and for some layers also tags. Content types 272 and 273 say
what a tag shows, hides or plays, and which states exclude each other. Which state is on comes from
the server. See [gw2-engine-gadgets.md](gw2-engine-gadgets.md) §6.

See [gw2-world-materials.md](gw2-world-materials.md) §3 for `blitTextures` and
`constants`.
