---
id: gw2-zone-tint
type: research
title: "The colours of a map's plants (zon2 hslRanges)"
topics:
  - terrain-world
  - materials-shaders
confidence: unassessed
validation: unassessed
provenance:
  - "Gw2-64.exe (PE timestamp 1797545871, static) and a count over all 289 maps, 2026-12-22"
implementation:
  - include/castlemist/world/zone_tint.h
  - src/world/zone_tint.cpp
samples: []
name: gw2-zone-tint
description: "How a zone layer's hue, saturation and value ranges give each plant its colour."
---

# The colours of a map's plants (`zon2` `hslRanges`)

2026-12-22. Read in `Gw2-64.exe` (PE timestamp 1797545871, static), counted over all 289 maps. Code:
`world/zone_tint`. Where plants stand is in [gw2-terrain-to-unity.md](gw2-terrain-to-unity.md) §1.3.

## The rule

A zone layer has a hue, a saturation and a value range (`hslRanges[0..2]`) and an alpha (`[3]`). For each
plant the client (`0x140cc53b0`) takes a random number per range, makes a colour of them (HSV to RGB,
`0x140cc54f0`) and hands it to the shader as `ModelColor`. The shader draws texture x `ModelColor` x 2, so
0.5 grey changes nothing. A hue range may run past 1, over the red: a hue above 1 is turned back by 1
(`0x140cc5432`; PROVEN, 2026-12-30). Castlemist cut such a range off at 1 before, which made those plants pink and
orange where the game's are yellow and green.

| bit | where | meaning |
| --- | --- | --- |
| `0x80` | `layerFlags` | the layer's plants take a colour; without it they are neutral |
| `0x100` | `layerFlags` | alpha is random: it staggers how plants fade in (not used here) |
| `0x200` | `layerFlags` | the layer's `subModel` stays neutral |
| `0x400000` | `modelArray[].flags` | this model stays neutral (80 models) |

A colour only shows on materials whose shader reads `ModelColor`. Counted once per plant and material, 25.1
million do and 0.9 million do not. Castlemist colours those where it covers the whole texture
(`ModelMaterialCPU::placement_tints`, the rule for props too); a shader that puts it on a glow alone is left out.

A layer can also name a material of its own (`0x140cc5930`). On ground cover (placement flag bit 0,
`0x140cc71c0`) it takes the place of the model's material; on single plants (`0x140cc7810`) it does not.

## Counts

- 248 maps have plants: 25,730,362 of them, 1858 models, 146 materials.
- 16,799,430 plants (65 %) on 205 maps have a colour of their own.
- 893 layers name a material of their own. For about 777,900 plants on 71 maps it is another material than
  the model's.
- `hslOffset` is used by no layer (one holds garbage).

## What is ours

- **Which** colour of the range a plant gets. The client's draw depends on the order it builds chunks in;
  ours is a hash of the plant's cell and place, so it is the same every time and in every view.
- The layer's own material decides only whether the colour is on; the plant still draws with its model's
  material. Not done.
- The random alpha (`0x100`) is not used.

## In an export

`cells[].foliage.colors` is a file of 4 bytes per plant, in the order of the plant records: r, g, b, which
(0 none, 1 the model's `foliage.models[].tintMaterials`, 3 every material). The Blender script puts it on
the points as `cm_tint` and multiplies it into those materials.
