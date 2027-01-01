---
id: gw2-blend-shapes
type: research
title: "Blend shapes in the game's models"
topics:
  - binary-formats
  - animation
confidence: high
validation: validated
provenance:
  - Every MODL entry of the live Gw2.dat's index, 2026-12-22 and 2026-12-30 (gw2dat_cli morph-census)
  - "Gw2-64.exe read as a file, never run (ModelMorphs.cpp and the clip layers), 2026-12-30"
implementation:
  - include/castlemist/native/gw2model.hpp
  - src/extract/model_preview.cpp
  - include/castlemist/extract/clip_shapes.h
  - src/render/shape_view.cpp
  - include/castlemist/ui/shell_model_info.h
  - tools/gw2dat_cli/main.cpp
samples:
  - fileId:24471
  - fileId:2977646
  - fileId:229292
  - fileId:296773
---

# Blend shapes in the game's models

Measured 2026-12-22 on the live archive with `gw2dat_cli morph-census` (every MODL in the index:
201,165 files, none failed; 178,029 with geometry, all GEOM version 1, `ModelMeshDataV66`).

## Where they are

`ModelMeshDataV66.morphTargets[]` is an array of `ModelMeshMorphTargetV66`:

| Field | Holds |
| --- | --- |
| `positions[]` | `{word index, float3 vector}`: a vertex of the mesh and how far it moves |
| `normals[]` | the same for the normal |
| `mesh` | a token64: in fact the **shape's** name, not a mesh's ("mouthopen") |

The records are 14 bytes, packed. Vectors are offsets, not places. V47 to V65 have the same layout;
V17 to V46 keep the index and the vector lists apart, with a string name from V18 (read too, tested
on made-up data only: no such file is in the archive).

Proof of the reading: in the whole archive no index is past its mesh and no number is broken
(0 of 6,697 shapes); split vertices move together (`dat.blend_shapes_of_the_files_own`); the
shapes exported to glTF look right in Blender (24471's mouth opens, 31374's eyes close, 2977646's
sail rolls up).

A token64 keeps twelve letters and no lone digit, so "blow1" and "blow3" of 2977646 are both
"blow". The clips' tracks have the whole names.

## Which models

406 models, 1,005 meshes, 6,697 shapes. 52 shapes only turn normals.

| Kind | Models | Shapes |
| --- | --- | --- |
| faces, ears and horns of characters | 324 | `eyesup`, `eyeswidth`, `eyesclose`, `browup`, `nosehiw`, `lipswidth`, `jawwidth`, `earlong`, `hornlong` ... |
| props that open or break, gliders, slimes, a worm | 82 | `demomorph`, `gatedemomorp01`, `housedemo`, `glider blend`, `squashhead`, `mouthopen`, `neck01` ... |

The face shapes are **choices of a face's form**, up to 29 on one mesh. They are not expressions
that play: no clip moves any of them (below).

A race's `Composite` presets name them. `faceBoneScales` and `bodyBoneScales` carry
`MorphWeight {token, float}`, and all 18 names in the ten races' presets are names of shapes in
the models (`lowjaw`, `cheeks`, `eyessize`, `browup`, `teethsize` ...). Only 7 of 566 face presets
and 9 of 80 physiques have any. The creator's face sliders move the
same shapes: see [gw2-face-morphs.md](gw2-face-morphs.md).

## Clips

`ModelAnimationData.morphTrackGroups[]` holds words: which track groups of the clip's Granny blob
are shape curves. **Every** vector track of such a group is one weight over time. The track's name
is the shape's name. Grades: PROVEN means seen in the client **and** it fits the data.

**How many (counted again 2026-12-30):** 760 of 154,296 banked clips, in 107 files. All 760 decode.
82 of the files hold shapes themselves; none is a face. The other 25 are banks for other models.

| 4,698 tracks | |
| --- | --- |
| one weight for the whole clip (format 3, `DaConstant32f`) | 4,265 |
| a smooth curve of degree 2 (formats 7, 1 and 6) | 433, with up to 175 keys |
| go above 1 | 97 (the most 1.73) |
| go below 0 | 309 (the least -4.03: `bridgedemo` of 75748) |

So only 181 clips change a weight while they play. The other 579 hold what they set, 428 of them 0 for every shape.
A clip that says 0 is not the same as a clip that says nothing: see blending.

The largest moves (weight range x offset, in game units): 229292 `RebuildDmg` and `Rebuild` 1,525,
`Demolish` 1,458; 296773 `rebuild` 654; 88056 `On` 603; 88627 and 88397 `Rebuild` 483; 469921
`damagetop04` 472. All are buildings that fall down or come back.

**The name (PROVEN).** 0x140d59d50 loads the groups. 0x140e5c440 turns each track's name into a
token64, as for a bone: twelve letters, no lone digit. So `blow1`, `blow2` and `blow3` of 2977646 are
all "blow", and so are three of its shapes. 222 (file, track) names fit a shape of the same file. 16
do not and do nothing there: gliders 3122278 to 3122281 have a track `Cape_Blend` and a shape
`glider blend`, and four files at 2338660 have an empty name and two more.

**The weight (PROVEN).** 0x140d5a9c0 keeps two sums for each name: value * strength, and strength.
The weight is the first divided by the second.

- Tracks of one name in one clip are therefore **averaged**, and each shape of that name gets the
  average. 2977646's `ummsprint f` has curves up to 1.0, and its sail moves by 0.33. Five files have
  such doubles: 2977646, 2338660, 2338678, 2338680 and 2338682.
- Two clips in one layer: each counts by its strength. A clip **without** the track counts for
  nothing, so the other clip's weight holds in full to the end of the blend.
- Two layers (0x140d17fb0): when both have the name, the upper one goes over the lower by its own
  strength. When only one has it, that one is taken as it is.
- No clip has the name: 0.

**On the mesh (PROVEN).** 0x140ce5ed0 looks up each shape and makes the mesh again only when a weight
changed by 0.001 or more. Then 0x140d3b870 adds weight * offset to the places and normals. Weights
under 0.000001 are left out. There is no limit at 0 or 1. A mesh that keeps its normals and tangents
in bytes (FVF 0x80) goes through 0x140d5c630: the normal gets its offset and is made one long, then
the bitangent and the tangent are worked out from it again, on the side they were. Far models are
left alone.

OPEN: whether the client treats an additive clip in another way here. Castlemist does not.

### In Castlemist

The model viewer plays these curves in every display mode, while a clip plays, when the time is
moved, and standing still (`extract/clip_shapes.h`; `render/shape_view.cpp` for the first four modes,
`render/gw2bgfx_view.cpp` for Game 1:1). The walk-around mode blends its clips by the rules above.

- **A slider wins over the clip.** A shape the user moves is held at that weight, in both views and in
  photo mode, until Reset shapes or another model. The other shapes go on with the clip.
- A model without shapes is asked one yes or no question a frame. A model with shapes is made again
  only for a change of 0.001 or more.
- The largest (2338682: 20,060 vertices with shapes out of 90,511) takes 1 to 2 ms more for a frame, in Full,
  and in Game 1:1, and 1 to 3 ms more in Shader.

Not done: far models are shaped too (the viewer shows them close); a held weapon in the character
editor, the map window and cutscenes play no shape curves.

### What the exports would need

Exports keep the shapes at 0, and none of the clips' curves. To add them:

1. **glTF:** a clip needs an animation channel with the path `weights` for each mesh with shapes. Such a
   channel gives **all** the mesh's weights at each key, Castlemist's own face keys too, in the order of the
   mesh's `targets`. Castlemist leaves out shapes that only turn normals, so count the targets it wrote.
2. Write the **averaged** weight for each shape, not the raw track: Blender and Unity do not know that
   three tracks share one name. Sample it at the clip's frame rate (the curves are of degree 2) and
   write one key for a track that holds still.
3. A clip whose track says 0 must have a key at 0, or the shape stays where the clip before it left it.
4. **Unity** takes weights as 0 to 100. Its importer keeps values past 0 and 100 only with *Clamp
   BlendShapes* off (Player settings), which is a project's own choice. 309 tracks go below 0, most (229) by less
   than 0.05. LIKELY: not tried.
5. **FBX by way of Blender:** each shape key gets an action of its own beside the rig's. The Blender
   script has to put both in one take. Not tried.
6. The shapes' **normals** are not exported now, only places. Lit surfaces that turn far (a wall that
   falls) would keep their old light, or need normals worked out again in Unity.
7. The 25 banks without shapes of their own need the model they are played on, as for bones.

## No visemes

No shape and no track is named for a speech sound, and none looks like a blink or an expression
set. The nearest are `eyesclose` (87 meshes: a form choice, never animated) and the worm's
`mouthOpen`, `mouthClosed` and `mouthSquirt`. The archive has no shape for speech, so the
VRChat visemes and blinks of a character export stay Castlemist's own, made from the face bones
(`ripper/face_morphs.h`). That faces talk by their jaw, lip and lid bones is the likely reading
of this; the clips' bone tracks were not checked for it here.
