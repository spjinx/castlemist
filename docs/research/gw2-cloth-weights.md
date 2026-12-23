---
id: gw2-cloth-weights
type: research
title: "GW2 cloth: the file's own bone weights, and which cape file a race wears"
topics:
  - character-assembly
  - binary-formats
  - skeletons-rigs
confidence: high
validation: partially-validated
provenance:
  - Castlemist struct template and Gw2.dat bytes, every MODL entry of the index, 2026-12-21 (gw2dat_cli cloth-census)
  - Upstream castlemist 92f9ed7 (Ridwan Hidayatullah, MIT), parseClothGroups and the cape holster rule, read as hints
implementation:
  - include/castlemist/native/gw2model.hpp
  - src/extract/model_preview.cpp
  - include/castlemist/extract/model_types.h
  - src/ripper/parts.cpp
  - src/ripper/skeleton_merge.cpp
  - src/ripper/assemble.cpp
  - tools/gw2dat_cli/main.cpp
samples:
  - fileId:3826868
  - fileId:2348328
  - fileId:35498
  - fileId:1206462
---

# Cloth bone weights and cape files

Two findings, both measured on the real archive on 2026-12-21.

1. Every cloth piece stores real bone weights for its vertices. We used to guess
   them from the nearest body vertex.
2. A cape skin lists one model per race. We always took the first one (the human
   male's), so the cape sat at a human man's back on every race.

The idea to read the weights, and the cape's holster point, come from upstream
castlemist 92f9ed7 by Ridwan Hidayatullah (MIT). Its claims were checked against
the data before use; where the data disagreed, this note says so.

## 1. Where the weights live

`ModelFileData.clothData[]` is `ModelClothData`. Three fields matter:

| field | type | meaning |
| ----- | ---- | ------- |
| `mesh` | `PackVertexType` | the cloth's own vertices (no declared count; the byte span gives it) |
| `groups` | `array_ptr<ModelClothMeshGroup>` | one entry per weighted vertex |
| `lockCount` | `word` | the first `lockCount` vertices are pinned to the skeleton |

`ModelClothMeshGroup` is one `weights` array of `ModelClothBoneWeight`
`{ token64 token; byte weight; }` (9 bytes). `token` is the bone name in the
usual packing (`tokenizeBoneName`). `weight / 255` is the share.

`ModelClothBoneWeightV19` stores a `word index` instead of a token. We do not
read that form. No file in today's archive uses it: the oldest MODL with cloth
is version 65.

`groupBindings` (V60+, `{strippedToken, boneName, OBBMin, OBBMax}`) is present
on 9,072 of 9,210 pieces. It is not needed for skinning and is not read.

### Coverage (measured)

`gw2dat_cli cloth-census` over all 201,165 MODL entries, 0 read failures:

| | count |
| --- | --- |
| models with cloth | 8,406 |
| cloth pieces | 9,210 (5,424,090 vertices) |
| pieces with `groups` | 9,210 (all) |
| ... one group per vertex | 7,378 |
| ... fewer groups than vertices | 1,832 |
| ... more groups than vertices | 0 |
| pieces whose bones are all in the skeleton | 9,210 (3,636 own skeleton, 5,574 in the file `Skeleton.fileReference` names) |
| pieces naming a bone we cannot find | 0 |
| vertices whose weight bytes do not add up to 255 | 0 |
| vertices with an empty group | 0 |
| most bones on one vertex, per piece | 1: 3,978 / 2: 718 / 3: 1,007 / 4: 3,507 / more: 0 |

Pieces by MODL version: 65: 4,665, 66: 2,505, 67: 13, 68: 163, 69: 366, 70: 1,498.

So four influences are always enough. The reader still keeps the four heaviest
and renormalises, in case a later file has more.

The sample is every MODL in the index, not only wearables: there is no cheap
way to tell a wearable from the model alone. By bone names the pieces are 755
capes (`Cape01`..`Cape10`), 1,364 skirts (`FCCloth01`, `BLCloth02`, ...), 161
hair (`Hair01`..), 1,186 on the head bone only, and 5,744 others (creatures,
props, sleeves).

### Fewer groups than vertices (measured, then one assumption)

In 1,832 pieces `groups` is shorter than the vertex list (160,000 of their
565,248 vertices have none). Upstream skips these pieces. They can be used:

- **Group g belongs to vertex g.** Two tests over those pieces. Vertices at the
  same position must carry the same bones: 75,386 of 75,433 pairs do when group
  g is vertex g, and only 20,308 of 70,540 when the groups are paired with the
  last vertices instead. Weights change by 0.090 on average along a constraint
  the first way and by 0.523 the other way.
- The group count is never below `lockCount`, and equals it in 815 pieces. So
  every pinned vertex always has weights. The ones without are free vertices
  that the game's simulation moves.
- A group is not "one distinct position": on fileId 2127112 that reading puts
  the constraints' rest lengths off by 6.6 units, against 0.0001 by vertex.

**Assumed:** a vertex without a group takes the bones of the nearest vertex
that has one. The file does not say this. It keeps a free flap rigid on the
bones of its pins, which is the best a static export can do.

### What changed in the code

- `Extractor::parseClothGroups` fills `ClothPiece::verts[i].boneIdx/boneWt`
  and `ClothPiece::boneBindings`, like a GEOM mesh. Every count and offset is
  checked against the file. A bad table costs the piece its weights, not the
  piece.
- `ClothPieceCPU::hasWeights` is set when every bone resolves. The vertices
  then carry joint indices.
- `ripper::detail::add_cloth_meshes` uses them. Without them it falls back to
  the nearest body vertex, labels the mesh `cloth:guessed`, and the assembly
  report gets one warning per part. On today's archive that never happens.

Not done: the cloth is still exported in its rest shape. Nothing here runs the
simulation.

## 2. Capes

### What a cape file is (measured)

671 models have `bone:COGCape`. Each has its own cut of the body rig (root,
COG, Spine01-03, clavicles, hips), `bone:COGCape` under Spine03,
`bone:Cape01`..`Cape10` under that, and `actionpoint:CHolsterBack`. Only 13
have `actionpoint:CStowBack`, so our "self-rigged back item" test never fires
for them and they merge by bone name. That part was already right.

A cape **skin** lists 10 to 12 files (content map, skins 14278, 12646, 12047):
the human male's model, the icon, then one model per race and sex. Each model's
`CHolsterBack` sits exactly on one race's `CHolsterBack` and far from the
others':

| file of skin 14278 | fits (gap 0.0) | gap on other rigs |
| --- | --- | --- |
| 3826869 (listed first) | Human male, Sylvari male | Norn 16-21, Charr 23, Asura 32 |
| 3826865 | Asura | 31-55 |
| 3826867, 3826866 | Charr | 3-55 |
| 3826868, 3826873 | Human female, Sylvari female | 1-31 |
| 3826871 | Norn female | 6-48 |
| 3826872 | Norn male | 3-52 |

The order of the per-race models is not fixed (52 different orders over 151
skins), so the list position cannot be trusted. The skin tags each model with
its race and sex. See "Back items (type 2)" in
[gw2-armor-skins-and-dyes.md](gw2-armor-skins-and-dyes.md).

### The fix

The model comes from the tags (`cmap::back_model`, used through
`ripper::piece_model_file`): this race and sex, else this race and "either",
else this race's other sex. A race with no tag keeps the first listed file. The
character, a single exported piece and "Open model" all use the same rule. If
the chosen file does not load, the first listed file that does is used.

A real cape (it has `bone:COGCape` and no `actionpoint:CStowBack`) made for
another race is then turned and moved so the two `CHolsterBack` points
coincide (`merge_aligned`). It is never resized. That step is upstream's rule.
Packs, pets and wings are not moved this way.

The first version (49ba59f) took the file whose rig was closest to the body's.
That cannot tell the two sexes of a race apart, and it also moved and resized
things that are not capes. Against it, 512 of 1,500 picks changed (150 skins
with two or more models, 5 races, 2 sexes). All 150 have tags, so the rig is no
longer compared.

### Before and after (measured)

Top of the cape minus top of the chest, model units (up is -Z, so negative is
above). Before = commit 28441d5 (always the first file).

| skin | race | before | after | file after |
| --- | --- | --- | --- | --- |
| 14278 | Asura female | -34.5 | 0.1 | 3826865 |
| 14278 | Charr male | 25.3 | -4.6 | 3826867 |
| 14278 | Charr female | | -4.6 | 3826866 |
| 14278 | Norn female | 17.2 | -1.5 | 3826871 |
| 14278 | Human male | -0.3 | -0.3 | 3826869 |
| 14278 | Sylvari female | -2.8 | -0.7 | 3826873 |
| 12646 (high collar) | Norn female | 6.2 | -15.6 | 3436595 |
| 12646 | Charr male | 14.2 | | 3436592 |
| 12047 | Charr male | 29.4 | | 3255270 |
| 10084 | Norn female | 6.6 | 5.0 | 2478809 |

Blank cells were not measured. Not capes, on an Asura, 49ba59f against now:

| skin | 49ba59f | now |
| --- | --- | --- |
| 8319 Springer Kit | file 2028785, 220.1 wide, 35.0 off centre | file 2174982, 12.5 wide |
| 7996 Griffon Hatchling | file 1925452 | file 1925452 (same, by its tag) |
| 10104 (cape) | file 2485562 for both sexes | 2485558 female, 2485559 male |

With only the first file known, the holster move alone puts a human male's cape
at the right height on an Asura. It is still cut for a human: on an Asura it
reaches below the feet.

## Not checked

- No capture from the running game was compared. "Right" here means the race's
  own file at the place its own rig puts it.
- Animated poses were not rendered. The tests check weights, not pictures.
- That the sex tag is right was not checked against anything but the game's own
  list. The race tag agrees with the rig in every case we compared.
