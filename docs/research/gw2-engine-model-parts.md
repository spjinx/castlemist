---
id: gw2-engine-model-parts
type: research
title: "Small parts of the model engine: wind, spring bones, billboard bones, clip layers, gadget states"
topics:
  - animation
  - skeletons-rigs
  - binary-formats
confidence: high
validation: partially-validated
provenance:
  - "Gw2-64.exe read as a file, never run (Engine\\Model\\*.cpp, Game\\AgentView\\AvGadget*.cpp, EnvDataImport.cpp)"
  - "Every MODL file of the live Gw2.dat, 2026-12-30: 201,165 files, none failed"
  - "Every map (289 mapc files) and every content object of types 183 and 199, 2026-12-30"
implementation:
  - include/castlemist/native/gw2model.hpp
  - include/castlemist/extract/billboard_pose.h
  - include/castlemist/extract/spring_bones.h
  - include/castlemist/native/spring_bone.hpp
  - include/castlemist/world/map_wind.h
  - src/render/spring_view.cpp
  - src/render/world_billboards.h
samples:
  - fileId:1518918
  - fileId:72815
  - fileId:60010
  - fileId:592648
name: gw2-engine-model-parts
description: "What these engine parts do, what feeds them and how many models have it: wind (map wind solved with its scales, effect wind is dead), bone constraints (spring bones, 4,831 models), billboard bones (1,809 models), compound clips (9,884 files), clip inheritance, morph weights, and the state names of gadgets (858 models)"
metadata:
  node_type: memory
  type: project
  modified: 2026-12-30
---

# Small parts of the model engine

Read from the client's program file (addresses are for the build with image base 0x140000000,
file size 43,203,976 bytes) and checked against the archive. PROVEN means: seen in the program
**and** it fits the data. LIKELY means one of the two is missing. OPEN means not known.

| Part | What it does | Data | Seen in the game | Grade |
| --- | --- | --- | --- | --- |
| Map wind | moves plants, cloth, particles and spring bones | 289 maps, 244 with wind by day | yes | PROVEN |
| Wind from effects | is worked out each frame, then **nothing uses it** | 534 models, 612 clip banks | no | PROVEN dead |
| Bone constraints | spring bones: ears, tails, capes, coat flaps, plush toys | 4,831 models | yes | PROVEN |
| Billboard bones | a bone that always faces the camera | 1,809 models | yes | PROVEN |
| Compound clips | start, loop and end clip under one name | 9,884 files, 20,674 names | yes | PROVEN |
| Clip inheritance | an effect's model plays its owner's clip in step | 48 effects, 43 models | yes | PROVEN |
| Clip not loaded yet | a stand-in that keeps orders until the file is there | no data of its own | no | PROVEN |
| Morph weights | adds shape offsets to a mesh, on the processor | 406 models | yes | PROVEN |
| Averages of clip values | mixes a bone's "visible" value over clips | every clip that hides a bone | yes | PROVEN |
| Gadget states | the server sends a clip name; the gadget plays it | 858 models with two or more state names | yes | PROVEN |

Space: up is -Z, one unit is one inch.

## 1. Wind

### The map's wind (PROVEN)

`PackMapEnvDataWind` holds seven bytes. `EnvDataImport` 0x140c968a0 turns them into numbers:

| Byte | Field | Times | Gives |
| --- | --- | --- | --- |
| 0 | azimuth | 360 / 256 | degrees |
| 1 | elevation | 360 / 256 | degrees; 255 is about -1 |
| 2 | noise | 1 / 256 | 0 to 1 |
| 3 | speed | 7.8125 (2000 / 256) | units a second |
| 4 | gust | 7.8125 | units a second |
| 5 | gustFreq | 0.0390625 (10 / 256) | 0 to 10 |
| 6 | gustSpeed | 0.0078125 (2 / 256) | 0 to 2 |

It reads three slots per environment. 0x140c72fd0 then works out the wind of a frame
(`t` is the time in seconds):

```
dir    = (cos az * cos el, sin az * cos el, sin el)      +Z is down: a positive elevation blows down
wobble = normalize(sin(3 t), sin(1.5 t + 1.6), cos(t))   followed smoothly
side   = wobble without its part along dir
dir    = normalize(lerp(dir, side, noise))
wind   = dir * max(speed, 0.0001)
gust   = (noise1D + 0.01) * gust                         noise1D: roughness gustFreq * 0.1, moves on by dt * gustSpeed * 0.2
```

0x140ab5140 hands it to the shaders:

- `Wind` = (wind.xyz, length of wind)
- `WindGust` = (direction * gust, gust). The fourth number is the **gust itself**, not `gustSpeed`.

Then the wind with length speed + gust goes to one global value (0x140ce8150, stored at
0x142818e00). Three parts read it: cloth (0x140ce2f70), particles (0x140ce3f30) and bone
constraints (0x140ce7f00). A cinematic can set it to 0 (0x140a5b280).

Which zone and which slot counts when, and how a plant bends in it: [gw2-plant-wind.md](gw2-plant-wind.md).

Data: 289 maps, 867 slots, 384 of them with speed 0. The middle speed of the first slot, where it
has one, is 133 units a second (3.4 m/s). The strongest is map 969964 with 633 (16 m/s). In 117
maps the second slot has a wind of its own.

The third slot is the alternate one, as the third haze. The plants' "noise picture" is no
noise: it holds the push of people walking through grass ([gw2-engine-map-parts.md](gw2-engine-map-parts.md) §1).

**What this corrects.** The Unity tools read the bytes as they are. So their wind is 7.8 times too
weak, blows up where the game blows down, and puts `gustSpeed` in the wrong place
(`CastlemistMaterials.VegWindFrom`). An earlier try with 8 times the speed made model 506570 bob as
a whole. The scale is proven, so the cause is LIKELY somewhere else in our copy of the plant shader.

### Wind from effects (PROVEN dead)

A model can hold `windData.effectWind[]` {bone, intensity, nearDistance, farDistance} and a clip
`windAnimData` that moves those values. The client does a lot with them:

1. 0x140cea510 makes a record for each visible wind bone (at most 30).
2. 0x140ce1970 moves the record with the clip.
3. 0x140d3bf20 picks the best 0 to 4 records near the camera and fades them in (0.1 s) and out (0.2 s).
4. 0x140b11390 marks which meshes each wind touches, 0x140b05c70 writes the winds into the
   device (0x14e980, 0x1c bytes each), 0x140ab3920 lists up to four of them per draw.

And there it ends. Every use of the addresses 0x14e980 to 0x14e99c in the program was looked up:
one reset (0x140b036c0), one writer (0x140b05c70) and one check of the type number (0x140ab3da9).
The function that fills shader constants (0x140ab83a0, all cases 0 to 0x73) has none for them. So an
effect's wind moves no cloth, no plant and no particle in this build.

Data: 534 models have the field and 612 banks have clips that move it (1,329 clips). Typical file:
2039729, a dragon's arms. Castlemist is right to do nothing with it.

## 2. Bone constraints: spring bones (PROVEN)

`ModelBoneConstraints.cpp`. The data is in the SKEL chunk, `skeletonData.boneConstraints[]`
(`ModelBoneConstraintV63`, 0x66 bytes). 0x140d23750 loads the records whose flags have one of the
bits 1, 2, 4. 0x140d25b90 lets `overrides.boneConstraints` of the model's own file replace a record of
the same bone, also when the skeleton is in another file. Castlemist does the same (since 2026-12-30:
`extract/spring_bones.h`).

**Order in a frame** (0x140ce1970): the clip, the aim and leg rules, then the springs (0x140d1f770),
then the bones that turn to the camera (chapter 3). Bones are solved parents first.

Each bone's end is a pendulum about the bone above it. It has a direction, a length and a side
(which way it is twisted), and it keeps its speed from picture to picture:

- Each picture adds `gravity * 384` downward and the map's wind times `wind` / 60 to the speed.
- `drag` slows it: speed * (1 - drag * dt). The speed stays within 10,000 units a second.
- `animBlend` mixes the result with the clip: 0 is only physics, 1 is only the clip.
- From LOD1 to LOD2 the bone fades back to the clip. A step is never longer than 0.5 s.
- A parent that moves more than 100 units in one step takes the bone along: it was put elsewhere.

**It depends on the frame rate.** The client takes one step a picture and adds gravity, wind and the
pull of the limits once a step, not by time. So its bones pull harder at 144 pictures a second than at
60. The numbers are made for 60: there, gravity 1/60 (0.017) is just the earth's, 386 units a second
squared, and most files have 0.01 to 0.03. Castlemist always swings as the game does at 60.

Limits, each as [start of the pull, hard stop], a strength and a curve (0 linear, 1 constant,
2 square root, 3 square, 4 smoothstep). They work in this order: twist, cone, links, stretch.

| Flag | Meaning |
| --- | --- |
| 0x1 | cone limit (`angle`, radians). Without it the bone does not lean |
| 0x2 | twist limit (`twist`, radians). Without it the bone does not twist |
| 0x4 | stretch limit (`distanceInner`, `distanceOuter`, units). Without it the length is fixed |
| 0x8 | the cone is an ellipse (`ellipseRatio`); `twistOffset` turns it |
| 0x10 | swings in one plane only, like a hinge; `twistOffset` turns the plane |
| 0x20 | hits the world (a ball of `collisionRadius`) |
| 0x40 | turns the parent bone instead |
| 0x80 | rest position from the skeleton, not from the clip |
| 0x100 | does not fade with distance |
| 0x200 | ignores the model's own movement |
| 0x400 | ignores it in part (1 - `animBlend`) |

`links[]` (at most 4, 0x140d22230) keep a bone at a distance from another bone, **measured along one
direction**, not all around: from least to most in front of a plane. `angle` and `azimuth` (degrees)
give the direction from "up" in the model, and it turns with the other bone's parent.

A clip's `bcAnim` tracks change 19 of the values while it plays. The type numbers 0 to 18 are:
animBlend, collisionRadius, drag, ellipseRatio, gravity, twistOffset, wind, then start, stop and
strength of the cone, the inner stretch, the outer stretch and the twist. Checked on 13 of them: a
track's first value is often the bone's own value of that type, and of no other.

Data:

- 4,882 models have the list, **4,831 have active records**: 79,438 bones, in 1,636 different sets.
  247 more files have only overrides.
- **Many more models use them**: armour has no skeleton of its own and takes its body's. The eight bodies
  most armour is for have eight springs for coat flaps (`BCCloth03` ... `FLCloth03`); the charr's also ears and
  tail. In the first 141,000 of 201,165 models, 24,192 swing: 1,730 by their own skeleton, 22,462 by another file's.
- 98 % use the cone limit. 57 % turn the parent bone. 49 % have gravity. 3,100 bones feel the wind.
  Only 266 bones hit the world and only 28 have links.
- 95 % of the cone limits are at most 3.12, which fits radians (half a turn is 3.14).
- 8,038 clips in 540 banks have `bcAnim`.
- 34 of those 24,192 models never come to rest: springs without drag. LIKELY they do not in the game either (not watched).
- 172 of the models stand on maps, 2,433 times.

**Capes** have both: 383 models have cloth whose free vertices hang on springs. The cloth's bone weights
are what moves it when it is not simulated. So Castlemist swings a cape by its springs while Cloth is
off, and leaves those bones to the clip while Cloth is on. LIKELY the game does so too (not traced).

Best models to see it: 1518918 (plush Aurene on the back, 37 bones), 543812 (plush charr, 19),
3584561 (Sakura staff, 14), 2229210 (only the nine cape bones), 3193390 (Kryptis tree,
222 on maps), 969351 (seven bones, all with wind).

### What Castlemist does otherwise

- A picture that takes longer than 1/60 s is cut into steps of that size, a shorter one pulls less.
- A model is found at rest when it is first shown. Then it moves only if something moves it, and the
  view stops drawing when all is still for 0.4 s. A paused clip swings out; a frame or pose picked while
  nothing plays shows its bones at rest at once, so the same frame is always the same picture.
- The client shows a twist one picture late (it uses the angle before the limit). Here it is in time.
- When a bone's side points along the bone, the client leaves the bone to the clip. Here it gets a new side.
- With no `bcAnim` track, a value is the file's again. In the client the last clip's value LIKELY stays.
- World collision (0x20) is left out: it needs the map's collision mesh each step, for 266 bones.
- Bones the game's code adds by itself (0x140d25750) are not known.
- On maps only what is drawn is solved, up to the model's LOD2 distance. The gusts use a noise of our own.

### What an export would need (not made)

VRChat's PhysBones know a pull, a spring, a gravity, a limit angle, a hinge, a polar (ellipse) limit and a stretch, so
flags 0x1, 0x4, 0x8 and 0x10 have a counterpart. The numbers do not carry over as they are: the game's pull grows from
start to stop by a curve, theirs is a share a step. 0x40 means the PhysBone goes on the parent. Twist limits, links, 0x200,
0x400 and `bcAnim` have none. The PhysBones in our Unity notes are still guessed presets.

OPEN: a side-by-side with the running game. The rules above are read from the program, not measured.

## 3. Billboard bones (PROVEN)

`ModelBillboarding.cpp`. `skeletonData.boneFlags[]` has one number per bone:

| Value | Name in the program | The bone |
| --- | --- | --- |
| 1 | `xyBillboard` | turns around the up axis only, like a candle flame |
| 2 | `xyzBillboard` | faces the camera fully, like a glow |

0x140d037a0 makes both turns from the camera's **view direction**, so all billboards of a picture are
parallel. The bone's own +Y points to the viewer, its X lies level. 0x140d02e20 puts the turn on the
bone after the clip. The bone keeps its place and its size, and its children follow. 0x140d03b10 marks
models that have such a bone. The program demands one flag per bone (`boneFlagCount == boneCount`).

Data: **1,809 models**. 525 have value 1 (855 bones), 1,375 have value 2 (2,213 bones). No other
values occur. 211 of the models stand on maps, 9,617 times.

Best models: 72815 (campfire, 1,233 on maps, value 2), 3124823 (Wizard's orb, 766), 80820
(candlestick, 501, value 1), 1765072 (17 full and 8 upright).

### The turns, written out

In the game's space (up is -Z), matrices for column vectors. `v` = the unit vector from the picture to
the viewer (minus the view direction), `r` = `(v.y, -v.x)` made unit length.

| Turn | Column X | Column Y | Column Z |
| --- | --- | --- | --- |
| upright (1) | `(r.x, r.y, 0)` | `(-r.y, r.x, 0)` | `(0, 0, 1)` |
| full (2) | `(r.x, r.y, 0)` | `v` | X x Y (never points up) |

- A bone with both bits set is upright.
- "Level" and "upright" are the **world's**. A prop that lies on its side still has an upright flame.
- Looking straight up or down, `r` has no length. The program then keeps the turn of the picture before.
- The turn takes the place of the bone's rotation in the **world**, whatever its parent does. The bone's
  scale stays on it, along its own axes.

Data on the bones: 45 stand under another marked bone, 1,485 have no child. 70 of the models have no
clip of their own, so a model that stands still must turn too. Many marked bones carry only particles:
1765072 (17 full, 8 upright) has no mesh at all.

### What Castlemist does

`extract/billboard_pose.h` holds the rule and nothing else. `ModelJoint::billboard` is the bone's mark.

- **Model viewer**: every look turns them (Full, Plain, Wire, Shader and Game 1:1), with and without a
  clip, also when the gizmo has turned the model. Photos and saved pictures too.
- **Map Window**: Materials, Shader and In-game. The camera's direction is made once a picture and taken
  into each placement's own space. In Materials the placements of one model stay **one draw**: each has
  its own part of the bone list, found by `SV_InstanceID`. A model without a mark, or whose marked bones
  carry no mesh, runs the same code as before.
- In-game, a part that hangs on one bone is drawn in groups: its pose goes into the placement's matrix.
  Drawn one by one, the 1,379 marked placements of map 3135285 took 3,312 more draws and 48 to 50 ms more
  a picture (whole map in view, 47,847 placements). In groups it is 5 more draws, and no difference in
  time that could be told from the noise of the machine. Materials: no more draws, none told either.
- Straight up or down, Castlemist takes "level" from the camera's own up. That is the turn a small tilt
  gives, so nothing depends on the picture before.

These still show the model as it was made: the Map Window's Geometry look, a click on a prop (it tests
the triangles as made), plants, cinematics, and the marked bones of a **worn** piece in Game 1:1 when it
is tied to the body's bones.

Exports do not turn anything: a file has no camera. `gw2dat_cli skel` names the marked bones
(`"billboard": "upright"` or `"full"`), and no other file changed.

### What Unity and Blender would need

Not made and not tried; this is a plan. Unity, VRChat:

- The bone names and kinds must travel with the model: a list next to the FBX, as for materials.
- Best in the vertex shader (no script, works in worlds and on avatars). A skinned mesh reaches the
  shader already posed, so the bone's place must be put in the mesh: a spare UV set with the offset from
  the bone, or the card split off as its own object with its pivot on the bone.
- Use the middle of both eyes for "to the viewer" in VR, or each eye sees another turn. In a mirror, use
  the mirror's camera. The game turns by the view **direction**; in VR the direction from the card to the
  head is steadier, as turning the head then moves nothing.
- Batching joins objects and loses their pivots: turn it off for these materials (`DisableBatching`).
- A look-at constraint on the bone may do for a few props. It costs per object and needs the viewer's head
  as its target.

Blender: one empty that follows the camera, and on each marked bone a **Locked Track** (upright) or a
**Copy Rotation** of the camera with an offset (full). A plain export bakes one view only.

[[gw2-model-lods]] says there is no billboard **LOD**. That stays true: this is a different thing.

## 4. How clips are joined, layered and shared

**Compound clips (PROVEN).** `ModelAnimCompoundControl.cpp`, 0x140d550e0. `compoundAnimations[]` in a
bank is {token, start, loop, end}: "open" can mean `open04`, then `open08` again and again, then
`open12`. The program demands a loop and at least a start or an end. All 20,674 records in 9,884
files obey: 10,709 have all three, 9,438 have start and loop, 527 have loop and end. Most common:
`stoweda`, `drawna`, `on`, `zeropose`, `projectiles`. There is no blend between the pieces: the next one
starts when the last one stops. If a start time is asked for that lies past the start clip, that
clip is skipped. Castlemist knows these clips: a skill in the animation viewer plays the pieces in a
row. In the list of a file's clips the pieces stand one by one. Example: 60246 (`on04`, `on08`).

**Clip inheritance (PROVEN).** `ModelAnimInherit.cpp`. 0x140d38580 ties a model to a parent model.
Each clip that starts on the parent starts on the child under the same name (0x140d38d30), and stops
with it (0x140d39140). Each frame the child takes over the clip's strength and its **place in the
clip as a fraction**, so clips of different length stay in step (0x140d1a170). The child uses its
own bank: no bone is copied.
An effect with bit 0x4000 in its flags (content type 183, offset 56) does this with the model it sits
on (0x141365bf0). 74 effects have it: 48 of kind 6, with 43 models, and 26 groups. **All 43 models have
clips**: `glider04` and `glider08` (3122281), or a full set of fighting clips (3442710, 74). Additive clips
of the parent are not followed.
Who wears them (PROVEN by the links in the content packs):

| Owner | Effects |
| --- | --- |
| the Klobjarne spears, skins 12683, 12691, 12703, 12708, 12719, 12730 | five each |
| Ancora Pax and Ancora Bellum, skins 13306, 13334, 13397, 13633, 14135, 14229 | |
| Wages of Stars, skins 14226 and 14230 | |
| gliders: Orrax Manifested 144, Sorcerer's Cape 126, New Kaineng Cape 114, Elegant Noble's 131 | |
| buffs and skills without a clear name: 62144, 70324, 70641, 70712, 80379, 80443, 80760 to 81270 | |

**In Castlemist** the rule is in `extract/clip_follow.h`: the owner's clip name and place give the effect's
clip and place. Effects of armor hang on the moving character since 2026-12-30, but none of them has that flag.

Armor uses it too: 3 % of the pieces, legendary armor among them. Castlemist plays those in its views
([gw2-engine-riding-and-gear](gw2-engine-riding-and-gear.md), section 10).

**Layers (PROVEN, `ModelAnimLayer.cpp`).** A model has several layers with a strength each. In a
layer 0x140d1def0 mixes the ordinary clips, then puts additive clips (`isAdditive`) on top with
their own strength and bone mask. The next layer covers the one below by its strength
(0x140d17fb0). 369 banks have additive clips (1,506): leaning, turning, `ughhit`, `zeroadd`.
886 skeletons have `trackMasks` such as `bodyupper` and `bodylower`. Castlemist already plays
additive clips.

**Clip not loaded yet (PROVEN).** `ModelAnimSmartDeferredControl.cpp`. When a clip's file is still
loading, the client makes a stand-in. It keeps speed, strength, fades and callbacks (0x140d52190
works out the fade) and gives them to the real clip once the file is there (0x140d52730). Nothing to see
and no data of its own.

## 5. Morphs and averages

**Morphs (PROVEN).** `ModelMorphs.cpp`; the files are in [[gw2-blend-shapes]]. New here:

- There are **two** ways in, and a mesh can use either. **The clips** give weights by name: 0x140ce5ed0
  looks each shape up in what the playing clips add up to (0x140d5a9c0, 0x140d17fb0). **The character
  creator** gives the model a fixed list: 0x140d00140 sets it, 0x140d3ac10 looks each shape up in it.
  In both, a missing name is 0. How clips share a shape: [[gw2-blend-shapes]], Clips.
- 0x140d3b1a0 copies the mesh and adds weight * offset for each shape, to places and normals. This
  runs on the processor, not in a shader.
- A weight has **no limit** at 0 or 1. Weights under 0.000001 are skipped.
- Normals are not made length 1 again here. A mesh that keeps its normals and tangents packed in bytes
  goes through 0x140d5c630 instead, which does. The mesh gets a new box around it.
- Far models are left alone.

**Averages (PROVEN).** `ModelFloatAccumulator.cpp` is a table of sums: value * strength and strength.
0x140d5b670 feeds it with one thing only: the clips' `visTrackData`, which says when a bone is
visible (0 or 1; the listed times switch it on and off in turn). 0x140d168b0 mixes two layers.
0x140d16810 reads the average. The number is 1 for **hidden** and 0 for visible, and every bone of the
skeleton is asked, so a clip that says nothing of a bone counts as one that shows it. 0x140ce1970 starts
with all bones visible and hides those with an average **above 0.5**. So while two clips blend, a part
appears or vanishes at half the blend, not at its start; at exactly half it is there. Additive clips are
not asked (0x140d1def0). (Until 2026-12-30 this note had the two the wrong way round.)

**In Castlemist** one clip shows and hides parts by its own keys. Where clips are mixed (the blend trees
under **Move**, and a cinematic's change from one clip to the next) a part is hidden when the clips that
hide it have more than half (`bone_visible_in` in `extract/clip_visibility.h`), in Full, Shader and
Game 1:1. Particles on the bone go along.
Counted on 2026-12-30: 1,438 models can **Move**; in 204 a clip of it hides something, and in 119 some of
these clips hide a bone and others do not (mount 2245424 when it sprints). In at least 26 of them a mesh hangs
on that bone (creature 1750322 when it walks); in the rest it is a bone for particles or for nothing we found.

## 6. Gadgets and their states

A gadget is a thing the player can use or break. Content type 199 (4,324 objects, 2,292 models)
names its model at offset 120.

**How a state works (PROVEN).** The server sends a **clip name** (a token64) for the gadget. The client
has no list of states. 0x141127ce0 asks for the name, 0x14112f1e0 for how long ago it began, and
0x14112e3b0 plays the clip of that name on layer 0. A model's states are therefore the names in its bank.

0x141127140 picks the class by the gadget's kind, the number at offset 56 of the content object (PROVEN
since; [gw2-engine-gadgets.md](gw2-engine-gadgets.md) has every kind in full, and that the number at offset
112 is a sound script):

| Kind | Class | Objects | What it adds | Common clips |
| --- | --- | --- | --- | --- |
| 3 | `AvGadgetCapturePoint` | 5 | see below | `white`, `blue`, `red`, each with `...flash` |
| 4 | `AvGadgetContainer` | 71 | a glitter effect while there is loot; the effect ends when it is empty | `close`, `open`, `loot`, `reset`, `off`, `on` |
| 10 | `AvGadgetMeter` | **0** | clip `fill`: a value 0 to 1 is the place in the clip | - |
| 16 | `AvGadgetPropBoss` | 1 | clip length set by the server, effects at fixed moments of the clip, `hhit` on layer 1 at most twice a second | - |
| 19 | `AvGadgetResourceNode` | 1,128 | the same glitter while it can be used | `off`, `on` |
| 23 | `AvGadgetTurret` | 555 | turns the bone `spin` to its aim | `launch`, `reload`, `damage`, `destroy`, `repair`, `rebuild` |
| 25 | `AvGadgetWeaponDisplay` | 1 | hangs a weapon on the bone `attachpoint`; the weapon's own clips `drawna` to `drawnf` | the stand: `on`, `off` |
| 1 | armor stand | 2 | shows worn armor | - |
| 9 | magic door | 5 | the client itself picks `open` or `close`; four dye channels | `open`, `close` |
| 20, 14, 2, 12, 26, 5, 6 | nothing of their own to see | 2,556 | nothing | 26 (named "WvW Siege Golem Site"): `base`, `half`, `full`, `disrupted` |

Kinds 5, 6, 8, 11 to 14, 17, 18 and 24 have a client class of their own but look plain. That the server
sends the clip's name is not true for kinds 9, 17 and 19: there the client chooses.

`AvGadgetMeter` has code, but no content object of its kind exists: LIKELY dead.

**Capture point (PROVEN).** It has two things on the ground:

- **The coloured ring** is a decal: model 588209 with material 588206. Two pictures go in: the point's own
  (an icon in a ring) and 588207, whose red runs from 0 to 1 clockwise from the top.
- **The edge** is a mesh that hugs the ground (0x14116b840, material 157417). It is white, and its textures
  move by 0.25 a second.

0x14116d960 sets three shader values of the ring: the colour of the team "from" (0xc13bab16), of the team
"to" (0xc13bad61) and the progress (0x8d80fcfc, 0 to 1). The shader multiplies the picture with one colour or
the other: `clamp((progress - red) / 0.1)` is the share of "to". The progress is turned round (1 - p) when
there is no "to", or when a flag is off and "from" is not 5.
The colours are a table at 0x1425dc450: 0 grey (0.5, 0.5, 0.5), 1 blue (0, 0.29, 0.4), 2 red
(0.41, 0.03, 0), 3 green (0.02, 0.4, 0), 4 yellow (0.4, 0.4, 0), 5 grey.

**Where they come from (PROVEN).** The server. The message that makes the point (0x14137ba20) has the
progress, the picture, the radius and the team. Later messages (0x14137beb0) have the progress and the two
teams. The files have none of this but one picture: the object with uid 999 names 347728, a mine cart, at
offset 432. 347735 (a gravestone) and 347742 (a drop) look like more of them, but no object names them.

**In Castlemist** model 592648 shows the mine cart ring on the ground in Full, Wireframe and Shader, with a
choice of team and a slider for the progress (`extract/capture_ring.h`, `render/ground_picture.cpp`). "From"
is grey. At 100 % all of it is the team's; the shader would leave the last tenth unfinished. Its size is
ours. The white edge and the ground's bumps are not shown, and Game 1:1 does not have the ring.

**Data.** 1,143 of the 2,292 models have clips and 507 have compound clips. **858 models have at
least two state names** (2,405 gadgets use one of them). Most common: `off` 647, `on` 628,
`destroy` 243, `demolish` 224, `repair` 193, `launch` 177, `hit` 172, `close` 107, `open` 105,
`loot` 76.

Best models:

| Model | Clips |
| --- | --- |
| 60010, treasure chest | `close`, `open`, `loot`, `reset`, `hit`, `damage`, `destroy`, `repair`, `off`, `on` |
| 3377888, Kodan trunk | `close`, `open` |
| 60669, Krytan torch (986 on maps) | `off`, `on` |
| 60651, catapult | `base`, `half`, `full`, `launch`, `reload`, `damage`, `broken`, `destroy`, `disrupted` |
| 592648, capture point light | `white`, `blue`, `red`, each with a flash |
| 3376931, homestead door | `close`, `open04`, `open08`, `open12` |

**Names in parts (PROVEN).** The number at the end of a clip name is its top four bits: 1 to 3 is the
variant, +4 a start, +8 a loop, +12 an end. All 1,062 compound records of the gadgets' models obey, so
the parts can be joined by their names alone. `bone01` plays `bone05`, `bone09`, `bone13`.

**Once or round and round (PROVEN).** The server says so too. Its message sets bit 43 of the gadget's
flags (0x141377270, 0x141376a40). 0x14112f1e0 reads the bit and 0x14112e3b0 lets the clip loop or play
once. The files do not hold it. When there is no clip of the name, the client plays `zeropose`.

**Offset 168 (LIKELY the state a gadget starts in).** Of 4,324 objects 43 have a clip name there; 33 of
them name a clip of their own model (`growa`, `growb`, `zeropose`, `off`). Castlemist does not use it.

`base`, `half` and `full` look like the steps of a siege weapon being built (LIKELY).

**In Castlemist.** The **Clips** tab lists the states of a gadget (`extract/gadget_states.h`,
`format/gadgets.h`). A click plays the start, then the loop; the end plays when another state is picked.
A name gets a plain word only when it is clear; others stay as the file has them. A clip that is not in
parts loops only when it ends as it began and its name is no act (`open`, `launch`): our choice, as the
server's is not in the files. A light has no meshes and opens in the animation viewer (592648); there a
click plays the loop alone, without its start. What Castlemist cannot know from the files: which state a gadget has at a given moment, and which placed
prop is which gadget ([gw2-proofs.md](gw2-proofs.md) §2.6 stays OPEN).

**What a Unity world would need (not built).** For each gadget model an Animator with one state per name.
A name in parts becomes three clips in a row: start, loop, and the end on the way out. An int says which
state is on, and a synced Udon variable sets it for everyone. A list says which clips loop; it starts
from the rule above and the world's builder can change it. Things that are only hidden or recoloured by a
clip (lights, flags) need those tracks in the Unity clip too.

## 7. Not checked

- Nothing was compared with the running game. All of it is the program file plus the archive.
- What `damage` does next to `hitdamage` and `launchdamage` (LIKELY the damaged look of the same act).
- Plants' `VegPara`: see [gw2-terrain-to-unity.md](gw2-terrain-to-unity.md).
