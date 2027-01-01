---
id: gw2-model-looks
type: research
title: "Several looks in one model file: parts that clips show and hide, and named sets of materials"
topics:
  - animation
  - materials-shaders
  - binary-formats
confidence: high
validation: partially-validated
provenance:
  - "Every MODL file of the live Gw2.dat, 2026-12-30: 201,165 files, none failed"
  - "The rules of src/extract/model_looks.cpp run over the 12,198 models that have such parts or sets"
  - "24 models drawn with both sets of materials in Full, Shader and Game 1:1, picture against picture"
  - "2026-12-31: which clip a view picks by itself, over the 9,878 models with a part on a bone; 73 of them drawn before and after"
  - "2026-12-31: the held and stowed clips of the 7,399 weapon models that can be read, and 48 weapons in the hands of a character, before and after"
  - "2026-12-31: the versions of every model with clips of its own, 185,893 files, none failed: which there are, what their bones are called, and which one a view picks"
implementation:
  - include/castlemist/extract/model_looks.h
  - src/extract/model_looks.cpp
  - include/castlemist/extract/carried_item.h
  - include/castlemist/extract/item_versions.h
  - src/ui/shell_variants.cpp
  - src/ui/shell_collectibles.cpp
samples:
  - fileId:1964084
  - fileId:543946
  - fileId:2591905
  - fileId:3442732
  - fileId:1023893
  - fileId:39911
  - fileId:74146
name: gw2-model-looks
description: "Which models hold several looks, how to tell a look from a passing moment of a clip, and what the named sets of materials change: 3,559 models by their clips, 980 by their materials"
metadata:
  node_type: memory
  type: project
  modified: 2026-12-31
---

# Several looks in one model file

A pistol in three colours can be one file. The game keeps no list of such looks. It has two ways to
put them into a file, and they do not touch each other.

PROVEN means counted over the whole archive or seen in pictures. LIKELY means it fits all we saw.
OPEN means not known.

## 1. By parts

A mesh can name a bone (`visBone`), and a clip can hide that bone. See
[the clip layers](gw2-engine-model-parts.md). PROVEN, 2026-12-30:

| Models | Count |
| --- | --- |
| with meshes | 178,729 |
| with a near mesh on such a bone | 10,902 |
| of these, with clips of their own | 10,233 |
| whose clips show two or more sets of parts from start to end, "nothing" counted | 7,640 |
| the same, without "nothing" | 2,948 |

Most sets of parts are no looks. A door that is hit shows its cracked parts for a moment. A set counts
as a look when all of this holds:

1. A clip of the model's own shows it from start to end. Clips of shared files do not know the parts.
2. It is not what the model shows at rest (clip `zeropose`), and it is not empty.
3. The game can stay in it: the clip is a loop (name number 8 to 11), or it ends as it began. The start
   and the end of a state (4 and 12) and a clip that moves and stops elsewhere are passing moments.
4. Its name is no act (`hit`, `launch`, `reload`, `attack`, `drawing`, `stowing`) and no helper
   (`navmesh`, `navstate`, `collision`, `unused`, `invis`).

That leaves **3,559 models with 5,551 looks**. An earlier count without rule 4 and with still clips only
said what the rules leave out: 1,111 sets that only pass by, 101 of `navmesh`, 26 of `hitdamage`.

What the looks are (LIKELY, by their names): put away or in the hand, broken, on or off, the parts of
a skill's effect (`areas`, `projectiles`), glider wings, and true variants: colours, stars one to five,
one of seven dragons (2591905).

Two cases need care:

- **Weapons with a letter.** `stowedb` and `drawnb` show the same parts, so "stowed" is not what this
  look is about. The parts' own names say it: `pistolred`, `pistolgreen`, `pistolblue` (1964084).
- **Weapons that change in a skill.** 3442732 is a pole, a trident, a javelin or a pair of blades, and
  the clips that show each are skill clips (`wwawhirl08`). Their first three letters are a code
  ([blend trees](gw2-anim-blend-trees.md)).

### A look and a gadget's state

A state is a clip by its **name**: the server sends the name. A look is a **set of parts**, whatever the
clip is called. For a gadget the two lists would hold the same clips, so Castlemist shows only the
States there. That is so for 273 of the 3,559 models.

## 2. By materials

A MODL has a list `permutations`: sets of materials. The first has no name. The others are named, and a
prop on a map can ask for one ([map overrides](gw2-map-overrides.md)). PROVEN, 2026-12-30: 1,266 models
have more than one set.

- **Textures** are what most sets change: `winter` (snow), `gold`, `china`.
- **Parts** change too, in 271 models: a mesh whose material is not in the set is not drawn. 1023893 is a
  worker, a caster, a soldier or a wanderer. 1759822 has a left head, a right head or both.
- **Effects only**: `smoke` and `fire` on some props change just the particles.
- **`cinematic`**, for cutscenes, is of two kinds. In 356 sets, much of it hair, the textures are others:
  the first set takes them from the armor's shared picture, and only this one names its own (39911). In
  273 sets only the shader file is another one. 14 of those, drawn both ways: 0 % of the picture differs
  in **Full**, at most 1.7 % in **Game 1:1**. So these are not listed.

Counted by textures and values of what is drawn, **980 models have 1,217 other sets**. 27 models have
looks of both kinds.

**Full** does not draw all of them: snow is made by the game's shader, so `winter` shows in **Shader**
and **Game 1:1** (74146: 72 % and 83 % of the picture differ, and 0 % in **Full**).

## Parts without a material

PROVEN, 2026-12-30: 1,638 models have 4,587 meshes with no material in the first set. In 244 of these
models another set has it: the mesh is a part of that look. The rest are mostly helpers by their names:
`actionpoint` in 510 models, `rig`, `scaleref`, `camera`. **Game 1:1** does not draw them. Neither do the
other draw modes, and the list of parts and the exports leave them out.

## Together

4,239 models have a list. 3,185 of them have one other look, 559 have two, and the longest list has 20.

## What a model stands in

PROVEN, 2026-12-31, over the 9,878 models with a part that can be hidden: a clip picked by its length alone is
often the wrong one. Sunrise (543946) has `zeropose`, `StowedA`, `DrawingA`, `DrawnA`, `StowingA` and
`HitTDay`. The hit is the longest, and it hides `greatswordda` (hilt, guard, blade) and `dayeffects`: a flat
gold strip is left. Twilight (543947) is built alike, but none of its parts names a bone, so nothing goes.

The tool windows with a 3D view (**All about it**, **Collectibles**, **Museum**) pick in this order:

1. an idle;
2. for a weapon, how it is held, by the rule of "In the hands" below: `drawna08`, else `drawna`, and of several
   versions the plain one or the day; for a glider, `glider08`, not `gliderback08`, which folds it away. Not when
   the clip leaves nothing to see;
3. the longest loop, else the longest clip, that never hides a part shown at rest. Acts (`hit`, `launch`) and
   the clips of the map tools do not count;
4. the rest.

A model whose rest hides everything, or that has none, only needs a clip that always shows something.

| Models with a part that can be hidden | All | Picked clip hid parts of the rest, by length | Now |
|---|---|---|---|
| weapons | 880 | 373 | 189 |
| back items | 126 | 70 | 63 |
| all others: props, creatures, effects | 8,869 | 3,857 | 917 |

The table is from a script with the same rule, over the keys the reader gives. What is left is meant so: the clip a weapon is held in hides its sheath or its other colors, gliding hides
the folded wings, and most of the 917 have a rest that hides everything. The clip picked by length showed
nothing at all at some moment in 1,812 props, 20 weapons and 11 back items. The main window, the exports and Character
Creation never picked by length: they start at rest or in the held pose.

These windows took the first letter of a weapon before, so a plain sword stood there as the red team's. With the one
rule the clip changes for **56 models, all weapons**: 44 from `drawna` to `drawnd`, 12 from `drawna08` to `drawnd08`.
All 56 show other parts, plain and not red. No prop, creature or back item changes, and day and night were right.
**Search by picture** has no 3D view and picks no clip.

## In the hands

PROVEN, 2026-12-31, over the 7,399 weapon models that can be read:

| Weapon models | Count |
|---|---|
| with clips that hide parts | 566 |
| whose clip in the hand (`drawn...`) hides a part | 351 |
| with several versions: `drawna`, `drawnb` and so on show different parts | 116 |

| Versions | Files | What they are (by the parts' names) | At rest |
|---|---|---|---|
| a to d | 56 | red, green, blue, plain | d in all |
| a to c | 18 | red, green, blue | a in all |
| a and b | 40 | day and night in most | a in 37, none in 3 |
| a to f | 2 | six parts | a in both |

No file says which letter the game asks for. LIKELY: red, green and blue are the three teams of World
versus World and plain is for everybody else; day and night follow the clock of the map.

Castlemist has one rule for the hands, the back and the belt, in every view and in the exports of a
character (`extract/carried_item.h`):

1. The clips are `drawn...` in the hand and `stowed...` put away. Large and small letters are the same.
2. Of several versions it takes the one whose clip shows the same parts as the rest: plain, and day.
   When none does, it takes the first letter.
3. Of one version it takes the loop (`08`), else the clip without digits, else the way in or out.
4. A clip in the hand that hides every part (2384406, only an effect is left) does not count: the rest
   does. Put away, an item may be gone (3036417).

A character's body parts are not touched by this. They are never left out.

### The versions and their names

PROVEN, 2026-12-31. 152 of 185,893 models have more than one version by letter. 140 of them are weapons, none is a
back item, and 12 are props. The list in Character Creation (`extract/item_versions.h`) has the version of the rest first.
Two letters that show the same parts count once, and one that shows nothing does not count.

| Names in the list | Files |
|---|---|
| Plain, Red, Green, Blue | 56 |
| Red, Green, Blue | 32 |
| Red, Blue | 23 |
| Day, Night | 18 |
| Version 1, 2, 3 | 23 |

The names are the words the file itself uses for the bones of the parts: `pistolred`, `swordbase` (plain),
`nighthammer`. A bone's name has at most 12 letters, so `greatswordre` is red. Of two versions where only one is
called night, the other is the day. When a version has no such word, all of them get numbers (3745375 has six).
The pictures do not tell the color: the strongest channel of a part's texture fits its name in 315 of 794 parts.

A chosen version stays when the weapon is put away. 1964102 and 3846841 have a held clip for a letter and no stowed
one, or the other way round: then the parts of the clip that exists are shown.

## Not known

- OPEN: when the game asks for `combat` and `holo`. No file names them.
- OPEN: which look of a weapon an item asks for, and what in the game picks the letter of a version. An item
  could name a set of materials; that was not looked at here.

## Credit

A list of the sets of parts that clips show is an idea from upstream's **Variant** box (Ridwan
Hidayatullah, MIT). Upstream lists the clips that show different parts all the time (2,807 models by its
rule). The rules above, the names and the sets of materials are Castlemist's.
