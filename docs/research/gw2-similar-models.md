---
id: gw2-similar-models
type: research
title: "Similar models: a fingerprint per model"
topics:
  - asset-dependencies
  - performance
confidence: high
validation: validated
provenance:
  - measured on the 2026-12 archive (823,656 entries), pairs judged by eye on pictures
implementation:
  - include/castlemist/extract/model_similar.h
  - src/extract/model_similar.cpp
samples: []
name: gw2-similar-models
description: how Castlemist finds recolours, shared meshes and near copies of a model, what it costs and how often it is wrong
---

# Similar models: a fingerprint per model

**Question.** Which other models are the same thing with other textures, share a mesh, or are an
older or newer version? And what is the least one must store to answer that?

## What the archive looks like

201,165 entries are MODL files; 178,029 of them have meshes of their own. They hold 320,133 meshes
(far stand-ins left out), 396 million vertices and 465 million triangles. Half the models have one
mesh, 90 % have three or fewer.

- Meshes repeat. There are 244,140 different mesh shapes, and 39,648 occur more than once.
- 43,702 models sit in 17,051 groups with exactly the same geometry.
- One 12-triangle cube occurs 2,085 times. A shared mesh says nothing when it is tiny.
- 92,612 models share one skeleton with a single bone. A shared skeleton says nothing below four bones.

What the index had before (material slots, textures, clue words, rig links) cannot answer this:
textures differ between recolours, and most models have no words. The meshes have to be read. The
index build unpacks every model anyway, so the fingerprint is made there.

## The fingerprint

About 92 bytes a model, table `model_shapes`:

| part | bytes | what it answers |
| --- | --- | --- |
| one hash per mesh: a sum over its triangles, from positions in a grid of 1/32 unit, and its triangle count | 7 to 9 each | the same mesh, whatever the order of its vertices and triangles, its UVs and normals |
| a min-hash of the points in a grid of 1/4 unit, 32 places of 8 bits | 32 | the share of points two models have in common |
| the surface in 8 slices along each axis and 8 by distance from the middle | 32 | the same shape when it was moved or remade |
| size along each axis, surface area | 8 | the same |
| bone count and a hash of the bone names | 1 or 5 | the same skeleton |

32 places are enough: against 64 places the estimates agree with a correlation of 0.979.
The grids are shifted by 0.3719 of a cell. Modellers snap to round numbers, and with a grid wall on
a round number, float noise decided the cell.

Sorted edge lengths and plain counts and bounds were left out. The counts match too often by
chance, and the slices do the job of the edge lengths for a moved model.

## The kinds

Closest first; a pair gets the first that fits.

| kind | rule |
| --- | --- |
| same model, recolour, same mesh | the same set of mesh hashes; or as many triangles and meshes, the size within 1 %, and 90 % of the points or a surface spread within 1 %. The texture lists decide: equal, different, or "same mesh" when one of the two has no known texture |
| shares meshes | a common mesh of 60 triangles or more, and 5 % of the larger model in common |
| nearly the same shape | 60 % of the points in common; or the size within 3 % and the spread within 3 % |
| alike | 40 % of the points, or 30 % when the spread is within 25 %; or the size within 10 %, the area within 22 % and the spread within 6 % |
| same skeleton | the same rig file, or the same bone names with four bones or more |

Models with fewer than 30 triangles are never nearly the same or alike. "Older file" and "newer file" compare the
lowest file ids: they follow the order in which files were added (`asset_age.h`).

## How often it is wrong

Judged by eye on pictures. For random models of the retail archive, one random line of each kind
was drawn, 40 pairs a sheet. The thresholds were set on earlier pairs; these are new ones.

| kind | pairs | wrong | what went wrong |
| --- | --- | --- | --- |
| recolour | 40 | 2 | plain 12-triangle boxes: the mesh is the same, the things are not related |
| shares meshes | 80 | 0 | the mesh is always really shared; in 5 pairs it is a hand, a head or a glow that says little |
| nearly the same shape | 80 | 1 | one pair of unrelated weapons. In 5 more the two are different pieces of one set, not two ages |
| alike | 40 | 4 | two pairs of plain spheres, a flat plane, two different coats |

So about 1 line in 40 is wrong for "nearly the same" and "recolour", and 1 in 10 for "alike". Whether
an older file was really replaced by a newer one cannot be seen, so the app does not say "version". A first
version of the "alike" rule took every pair with 30 % of its points in common; 5 of 40 were wrong,
mostly pots with other flowers, so pairs whose surface is spread differently now need 40 %.

Of 1,000 random models 479 have nothing similar (skeletons aside), the median is one line, 90 % have
five or fewer and the longest list had 630.

## Cost

Measured on 2026-12-23, full index builds with 12 threads while other work ran on the machine:

| | without | with | |
| --- | --- | --- | --- |
| processor time, 3 builds each | 965, 941, 938 s | 984, 998, 998 s | +4.8 % |
| elapsed time | 267, 391, 405 s | 442, 402, 325 s | too noisy to compare |
| index size (vacuumed) | | | +18.4 MB |

A search reads the whole table once per open index and then compares in memory: about 0.4 s for the first model, on the command line.

## Limits

- A model that was scaled, turned or mirrored is not found.
- Gloves and boots of different armours share the hand or foot inside, so they come up as nearly the
  same or alike. Most such lines are variants of one design, not two ages of it.
- Simple shapes (spheres, planks) look alike without being related.
- A mesh whose points all fall in one cell of 1/32 unit (a speck, or points that are no numbers) is
  left out: it would equal every other one.
- A model whose vertices and indices add up to more than four times its file size gets no fingerprint.
  Its meshes point at the same buffers again and again, which only a damaged or crafted file does.
- Collision shapes, cloth and effects are not compared.
