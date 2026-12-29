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
  - Every MODL entry of the live Gw2.dat's index, 2026-12-22 (gw2dat_cli morph-census)
implementation:
  - include/castlemist/native/gw2model.hpp
  - src/extract/model_preview.cpp
  - include/castlemist/ui/shell_model_info.h
  - tools/gw2dat_cli/main.cpp
samples:
  - fileId:24471
  - fileId:2977646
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
are shape curves. The group's vector tracks have the shapes' names. 760 of 154,296 banked clips
have them, in 107 files. 82 of those files hold shapes themselves; none is a face. Castlemist
does not play these curves.

## No visemes

No shape and no track is named for a speech sound, and none looks like a blink or an expression
set. The nearest are `eyesclose` (87 meshes: a form choice, never animated) and the worm's
`mouthOpen`, `mouthClosed` and `mouthSquirt`. The archive has no shape for speech, so the
VRChat visemes and blinks of a character export stay Castlemist's own, made from the face bones
(`ripper/face_morphs.h`). That faces talk by their jaw, lip and lid bones is the likely reading
of this; the clips' bone tracks were not checked for it here.
