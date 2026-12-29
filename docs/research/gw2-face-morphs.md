---
id: gw2-face-morphs
type: research
title: "The character creator's face sliders"
topics:
  - binary-formats
  - character-assembly
confidence: high
validation: validated
provenance:
  - The original Castlemist's trace, commit ed2c257 (Ridwan Hidayatullah, MIT), 2026-12-28
  - All ten slider records, the Composite and five face, ear and horn models of the live Gw2.dat, read again 2026-12-28
implementation:
  - include/castlemist/format/face_sliders.h
  - include/castlemist/ripper/face_morphs.h
  - src/ripper/face_morphs.cpp
samples:
  - fileId:1282849
  - fileId:154681
  - fileId:35396
  - fileId:31366
---

# The character creator's face sliders

**Credit.** Ridwan Hidayatullah found all of this first, for the original
[Castlemist](https://github.com/R-Hidayatullah/castlemist): where the slider records are, their
layout, how a byte becomes a weight, and how the client puts weights on meshes and bones. That
note (`docs/research/gw2-face-morphs.md` at commit `ed2c257`, MIT) has the addresses in the
client and the full table per race. This one says what was checked again in the game file, what
is new, and what Castlemist does with it. The client itself was not traced again here.

Before 0.6.3 this fork's sliders were made by hand, because the data was thought to be in the
client only. That was wrong.

## Where it is

| What | Where |
| --- | --- |
| Slider records | content type **137** of the `cntc` pack, file 1282849. Ten objects, one per race and sex. |
| Bone regions | `Composite` (file 154681), race record, `faceBoneScales[face index]` |
| Shapes | `ModelMeshMorphTargetV66` of the face, ear and horn models, found by token |

Castlemist looks for a pack with type 137 objects. It tries 1282849 first, then the packs next
to the content root.

A record holds the faces on offer, then groups ("Eyes", "Nose") of options. An option of control
kind 2 is a slider: steps (255), low, high, and either a bone region or one or two shape tokens.

```text
v = low + (high - low) * byte / 255
bone region:  region = v
one shape:    weight = v                     (the sign stays)
two shapes:   v > 0 ? second = v : first = -v
```

## Checked again

- All ten records: names, ranges, shapes and regions are as in the original note.
- HumanFemale, face 0 (file 35396). Byte 6 at 255 moves vertex 12 of mesh 0 by
  `(0.029399, 0, 0.015175)`: `eyesup`. Byte 18 scales the `jaw` bone's Y from 0.9405 to 1.17.
  Byte 35 is `lowjaw`, a shape. `head size` and `head width` at 255 give the `head` bone
  `1.03 * 1.05 = 1.0815`.
- Every face the creator offers has the regions its sliders use. The faces of named characters
  mostly have none (HumanMale index 5, for one), and no slider moves those.
- AsuraFemale: the six ear shapes are in the ear model (31366), not in the face.

## New here

- **The names are in the records**: each group and option points at a plain English text in the
  same pack. The short names repeat between groups ("Length"), so Castlemist puts the group in
  front of those: "Nose Length", "Eye Openness".
- **Which race a record is for** can be read from it. It holds nine ready-made characters as
  text (`appearanceV0='...'`). Number 27 is the race, number 29 the sex.
- **The middle is the default.** Those ready-made characters leave an untouched slider at 128 of
  255, also where the range is uneven. For `headsize` of `[-1, 0.2]` that is -0.4, so a
  "neutral" asura or charr head is smaller than the model in the file. Castlemist uses 0.5; the
  game's step is 0.502.

## Bones

A region holds bones, each with a low limit, a high limit, a scale and a place factor:

```text
t     = v * (v < 0 ? |min| : max)
scale = max(0.1, scale * (1 + t * scale factor))
place = max(0.1, place * (1 + t * place factor))
```

Two regions on one bone multiply. The factors change the bone's **local pose**, on top of the
clip, and carry down to its children. It is not a new bind pose. No region that a slider uses
turns a bone.

## What Castlemist does

- The preview and every export start from the same positions 0 to 1, 0.5 when nothing is saved.
- In exports a slider is one or two shape keys: `<name>+` is its high end, `<name>-` its low
  end. The one is missing when the slider only goes one way. All keys at 0 are the model as it
  is in the game file. The keys are set to the character's look.
- glTF has no keys for bones, so a bone region is **baked**: the vertices are skinned with the
  moved bones and the difference is the key. A key is a straight line, the bones multiply, so
  between the ends and with two regions at once there is a small error: 0.036 inches at most, with
  every bone slider at one end on five races.
- Ears, horns, hair and beards get the same keys when they have the shape or hang on a moved bone.

## Limits

- Shapes also hold normals. Castlemist moves places only.
- Some regions have no slider (`mouth`, `ear size`, `muzzle`, `head length`), and a few faces
  give these a value of their own. It is not used.
- The six `MorphWeight`s of some face presets are for ready-made characters. The original trace
  shows the client leaves them out for players, and so does Castlemist.
- No picture was compared with the running game.
