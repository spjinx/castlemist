---
id: gw2-engine-legs-and-collision
type: research
title: "Feet, looks and collision: how a body stands, walks and stops (2026-12-30)"
topics:
  - animation
  - terrain-world
confidence: high
validation: partially-validated
provenance:
  - Static reading of the game program (Gw2-64.exe read as a file; never run, never changed). Addresses are of that file, image base 0x140000000; names of functions are our own labels
  - The archive of 2026-12
implementation:
  - src/world/walk.cpp
  - src/world/collision.cpp
  - src/world/ground_kinds.cpp
  - src/ui/map_window_tools.cpp
  - src/ripper/move_state.cpp
  - src/extract/aim_ik.cpp
samples:
  - baseId:820612
---

# Feet, looks and collision: how a body stands, walks and stops (2026-12-30)

Two parts of the game read function by function: the collision code (what a character stands on and
bumps into) and the leg and look rules (feet on slopes, head and spine turned to a target). Each
part ends in a recipe you can build from.

Units: 1 unit = 1 inch. The physics counts in meters with 1 m = 32 inches, so 0.05 m is 1.6 in.
Verdicts as in [gw2-proofs.md](gw2-proofs.md): **PROVEN**, **WRONG**, **LIKELY** (how likely),
**OPEN**. Speeds and pulls are in [gw2-movement-numbers.md](gw2-movement-numbers.md).

## 1. Recipe: walking on a real map

### 1.1 The body

| What | Value | Verdict |
|---|---|---|
| Player on foot | height **70**, radius **24**, step **24**, side radius 0, hover 0. The same for every race | PROVEN as the client's own values for a body without a creature entry (`0x1411f1600`); LIKELY (95 %) that this is the player: the other kind of body looks its size up in a creature entry |
| Creature | from its entry (content type 67): height = whole number at +0x10c, radius = the larger of 24 and +0x128, step = +0x1d4 or **24** if that is 0, side radius = +0x1e8 | PROVEN |
| Shape | an upright **capsule**, from the feet point to the height. Not lower than twice the radius + 3.2 | PROVEN (`0x1410aabc0`) |
| On your own mount | a 12-sided **column with a pointed foot**: a point at the feet, full width from the step height up. Can be oval (side radius) | PROVEN (`0x1410a6ae0`) |
| Hovering mount | a flat **cylinder** held up by a spring | PROVEN |
| Gap kept to every surface | 1.6 | PROVEN |
| Steepest ground | **50 degrees** for the full body, 55 for other characters near you | PROVEN |

So the radius of 18 and the step of 16 we took before are wrong: both are 24.

### 1.2 One step of time

The game steps 25 times a second (0.04 s) and draws in between. Order of one step (`0x1410afb70`):

1. **Platform.** If you stood on a moving thing, move and turn with it first (1.8).
2. **Water.** Find the water surface above the feet point.
3. **Wish.** Wanted direction and speed from the keys. Over 60 degrees off your facing counts as
   sideways, over 112.5 as backward (caps 180 and 105).
4. **What is under me?** *Supported*, *sliding* or *nothing* (1.4).
5. **State** (ground, jump, air, water, ice) picks the new speed (1.5).
6. **Move.** Slide the capsule along the speed; every touched surface becomes a plane you can not
   go through. At most 10 tries a step. The step rule (1.3) changes some planes first.
7. **Remember** the surface, the platform and its ground kind.

There is no friction between body and world. All stopping comes from the state's own speed rule.

### 1.3 Steps: what you can walk up

For each touched surface (`0x1410b5240`):

1. Is it 50 degrees or less? It is ground. Keep it.
2. Does the thing you touch also reach into the **step box**? The box starts at step height (24)
   above the feet and ends at the top of the head. It is (radius + 20.5) x 0.707 = **31.5** to each
   side. If yes, it is a **wall**. Keep it.
3. If no, it is a **step**. Take it as a ramp of 45 degrees that rises the way you want to go. You
   walk up it, at about half speed.

What follows from it:

- The round bottom alone rolls over edges up to radius x (1 - cos 50) = **8.6**. Low stairs need no
  step rule at all.
- Edges from 8.6 to 24 are climbed only if the same thing has nothing higher within 31.5. "Thing"
  is one whole prop or one ground chunk. A door step that is one model with its house walls blocks
  you: you must jump.
- With the pointed foot of a mount the rule is by height: a touch lower than step height - 5 is a
  45-degree ramp, higher is a wall.

There is no snap down to the ground on foot. Going downhill you stay on because of a stronger pull
(1.5). Only mounts can snap, by their "ground snap" setting.

### 1.4 Slopes and sliding

| Ground | What happens | Verdict |
|---|---|---|
| up to 50 degrees | you stand and walk. Your speed counts **along** the slope, so uphill you cover less map | PROVEN |
| steeper | it does not carry you. After 4 steps (**0.16 s**) you count as falling. Pull drags you down along it, the keys steer as in the air, and you can not climb it | PROVEN |
| "ice" ground | its own state, see 1.5 | PROVEN |

The old note said a too steep slope has a slide rule of its own. That is **WRONG**: the rule
(`0x1410d8230`) runs only on the ground kind `icesliding` or when the server forces a slide.

On a slope the round bottom touches beside the feet point, so the feet point hangs in the air by
radius x (1 / cos(slope) - 1): 3.7 at 30 degrees, 9.9 at 45, 13.3 at 50. The leg rules (chapter 2)
hide this.

### 1.5 Speeds in each state

One rule for ground and air: each step the speed goes 95 % of the way to the wanted speed, but at
most 64 in/s a step (1600 in/s²).

| State | Rule | Leaves when |
|---|---|---|
| Ground | the rule above, laid on the slope. For the up to 4 steps without support the pull is **three times** as strong (3900), which keeps you on the way down | jump; 4 steps without support (0 while gliding); water |
| Jump | adds 382 in/s up, on top of the speed you have, also the platform's. You may still jump in those 4 steps after an edge | one step later: air |
| Air | the **same** rule as the ground, so **full steering**, and letting go stops you in about 0.2 s. Pull 1300, fall held near 1024 | supported again; water |
| Ice | pull; keys add at most (wanted + 224) in/s²; friction 224 in/s² while over nothing else; level speed at most 416 | 4 steps without support |
| Swim | 75 % a step, at most 640 in/s² | see 1.7 |

The line "in the air you gain at most 2 x your speed and nothing slows you" of the older note is
**WRONG** for normal air: that branch, too, runs only over `icesliding` ground.

### 1.6 What blocks and what does not

Every body has a layer. The mover is in layer 16 and touches only these:

| Layer | What | Blocks you |
|---|---|---|
| 12 | terrain | yes. A square flagged as a hole has no ground |
| 14 | "obstacles" of the map file: walls you can not see, with no model | yes |
| 11, 4, 5 | props of the map, gates and other movable things, with a hull | yes |
| 13 | hulls of zone models (big plants and rocks) | yes |
| 6, 7 | the same things when switched off | no |
| 1, 2, 3 | other characters, thrown things | **no**: characters walk through each other |
| 9, 10 | trip wires | no, they only report |
| 15 | things whose hull is missing (a ball of 1.6) | no |

- Only hulls block. A prop without a hull is air. Drawn triangles never count.
- Both sides of a hull triangle count.
- The hull of a prop is picked by the animation it plays. So a gate opens by a change of hull.
- **Team gates and one-way walls** are two bytes on each body, sent by the server (`0x1410cd4e0`): a
  group mask (8 groups) and a flag byte (1 = use the mask, 2 = all of my groups must match, 4 = the
  other way round). With flag 1 you touch only when the groups match; with 4 only when they do not.
  Nothing in the map file says which team may pass.
- The water surface is no body. It only gives a height.
- Gliding uses the same body and the same layers.

### 1.7 Water

Depth = water surface minus the feet point. The surface is the map's own height, and in newer maps the
outlines in `havk.waterVolumes` (4), which are pools or dry pockets.

| Depth | State |
|---|---|
| under **40** | you walk. A jump at the surface gets the missing height on top: 56 + how far the feet are below the 40 line |
| 40 to 46.4 | you float at the surface |
| over 46.4 | under water |

At the surface the feet stay at least 41.6 under it. These are fixed numbers, the same for every
race. Coming from the air, the fall speed drops to 35 %.

### 1.8 Moving things

- A platform has its own frame. Standing on it, your place and facing are kept in that frame, so you
  move and turn with it exactly. Walking adds to it. A jump keeps its speed.
- A thing moves from point to point in a straight line at even speed, for a whole number of 0.04 s
  steps, at least one. Each point gives a time or a speed.
- When a platform starts to move, bodies within 24 above and below it are woken.

### 1.9 Edges, map border, ladders

- **Edge:** the capsule stands on an edge as long as the touch is under 50 degrees from straight
  down: the feet point can be radius x sin 50 = **18.4** past the edge.
- **Ladders:** none. There is no ladder or climbing move in this code.
- **Map border:** the feet point is held inside the map's box, one terrain square in from each side.
  Up and down the box is the map file's own; if that is empty, from 15,000 below to 30,000 above
  zero. There is no rule in the client for "fell out of the world"; that is the server's.

### 1.10 Build it

A walker without a physics library, on triangles:

1. Body = capsule, radius 24, height 70, gap 1.6. Step at a fixed 0.04 s; blend the drawn place.
2. Support: sweep the capsule 3.2 down. Keep the touch with the most upright normal. Supported =
   normal up part >= cos 50 = 0.643.
3. Speed by 1.5. Count the steps without support; 4 = air.
4. Move: sweep, stop 1.6 before the touch, take the plane, remove the part of the speed that goes
   into it, repeat with the time left, at most 10 times. A plane steeper than 50 degrees also gets
   an upright plane, so you can not be pushed up it.
5. Before a plane is used: too steep? Test the step box against that same prop or terrain chunk.
   Free = use the 45-degree ramp, facing the wish.
6. Keep the prop's number with each triangle; step 5 and the platforms need it.

Trust: 1, 3 and 5 are the game's rules (PROVEN). 2 and 4 stand in for the physics library and are
the usual way to do it, not read numbers, but for the 1.6, the 3.2 and the 10 tries.

### 1.11 What Castlemist does now

| | Today | Game | Where |
|---|---|---|---|
| Body | none: three wall rays from an eye at 120, 18 away | capsule 24 x 70 | `include/castlemist/world/walk.h`, `WalkParams`; `Walker::blocked` |
| Step | everything under 12 (the lowest ray is 108 under the eye); snap 6 | 24 with the step box | same |
| Slope | any slope can be climbed: only walls are tested, not the ground's angle | 50 degrees | `Walker::ground_check` in `src/world/walk.cpp` |
| Pull, jump | 2800, 900 (145 high) | 1300, 382 (56 high) | `WalkParams` |
| Fall | at most 8000 | 1024 | same |
| Along a wall | tries X alone, then Y alone | slides along the real plane | `Walker::step` |
| Terrain split | NE to SW | the same | `add_terrain` |
| Hull of a prop | by the prop's animation, zones by `zoneprop` | the same | `src/world/collision.cpp`, `collision_sequence` |
| Water, platforms | none | 1.7, 1.8 | |

## 2. Recipe: feet on the ground in a viewer

All of it is in one file of the program, `ModelIk.cpp` (102 functions, `0x140d27f10` to
`0x140d34310`), read in full.

### 2.1 The order in one drawn frame

After the clips are mixed into a pose (`0x140ce1970`, then `0x140d2c5f0`):

1. tilt the whole model to the ground (2.5)
2. put the two feet on the ground (2.2 to 2.4)
3. aim: turn spine, neck and head to the target (2.7)
4. turn the eyes (2.8)
5. snap bones to another model, such as a hand to a weapon (2.9)
6. bend the bone chains, such as the legs of a karka (2.6)
7. other bone rules of the rig, then face shapes
8. turn the spine back against the tilt of step 1 (2.5)

**Smoothing.** "Smoothed" below means: each frame the way left shrinks to 0.1^(10 x frame time). So
90 % of the way is done in 0.1 s, at any frame rate.

### 2.2 Which models get it, and when

| Rule | Verdict |
|---|---|
| The rig's own model file turns it on: chunk **`PRPS`**, list `properties`, name `footik`. A clip may carry the same name and then wins | PROVEN (`0x140d3a060`, `0x140d3a520`) |
| It is **on for all ten playable rigs** (races x two), off for most creatures: of 2,738 creature rigs 88 have 1, 2,608 have 0, 42 do not name it. No clip of the archive uses it (154,296 clips) | PROVEN, counted |
| Only a rig with exactly **two** feet is solved. With four feet the feet are looked up but never moved. Animals and mounts use 2.5 and 2.6. 87 rigs have a name `footikqd` ("four feet") = 1, but the program does not hold that name: a leftover | PROVEN |
| Ankles: `footikee1..4`; without them `anklel` and `ankler`. Knee = parent of the ankle, hip = parent of the knee | PROVEN |
| `footikax1..4` is **no bone**. It is a word for the way the knee hinges: `xplus`, `yplus`, `zplus`, `xminus`, `yminus`, `zminus`. Without it `zplus`: so for all playable rigs. 52 creature rigs say `xminus`, 5 `zminus` | PROVEN (`0x140d2f1e0`). It hinges about that axis |
| A creature entry (type 67, +0x210) can set the feet itself. Then clips can not change it. Only **2 of 23,692** entries do: `anklel` / `ankler`, hinge -X, lift share 0.75, least move 0.15 | PROVEN, counted |
| 6 creature entries switch it off for good (+0x1d0, bit 0x400000) | PROVEN, counted |

It runs only while all of these hold (PROVEN, `0x140d2c740`):

- the body **stands on the ground**. In the air, in water and in a jump it is off;
- the pose was made anew in this frame;
- the body does not stand on a **moving platform**, or the rays count as "no ground";
- the character is not riding (then only the tilt of 2.5 is left).

There is **no** blend when it goes off: the feet are back in the clip's pose at once. When it comes
on again the smoothing starts from zero. There is no rule on clip marks, on speed or on distance to
the camera here. A far model is posed less often, and then the feet are too.

### 2.3 The ground under a foot

Leg length **L** = ankle to knee + knee to hip. Foot height **h** = the ankle's height in the bind
pose. Both are measured once (`0x140d31140`).

- One ray per foot, straight down through the ankle. It starts 0.28 L + 2.28 h above the model's
  own ground, but at least half a leg above the ankle. It ends 1.28 L + 2.28 h below that ground.
  (1.28 is the tangent of 52 degrees.) PROVEN (`0x140d2eca0`).
- It is cast again only when the ankle moved 1 or more.
- It meets terrain and the hulls of props and zone models (layers 4, 5, 11 to 14), with the
  character's own group (1.6). Never drawn triangles, never water.

### 2.4 Moving the hips and the legs

For each foot: **need** = how far the ground under it is above or below the model's own ground, on
top of the ankle's height in the clip. Then (`0x140d2e340`, `0x140d2e670`):

1. Smooth each foot's need.
2. **Hips first.** Move the whole body to suit the **lowest** foot, by the needs **before** smoothing.
   Up or down at most L / 2. Then smooth that move. No foot has ground: move by 0.
3. **Then each foot.** Move it by what is left: its smoothed need, less the hips' move before
   smoothing. Up at most half of the way from ankle to hip.
4. **Bend the leg** (2.4.1).
5. **Turn the foot** to the ground's slope: at most **35 degrees**, smoothed, and less the higher the
   clip lifts the foot: divided by (1 + height over its rest place).

The first frame, and the first one after it was off, takes no time: all of it is there at once.

A foot in mid-step keeps its lift from the clip, so walking uphill still looks like walking.

#### 2.4.1 The two-bone leg

`0x140fcfea0`. Upper bone u, lower bone w, d = distance from hip to the wanted ankle:

```
along = ((u*u - w*w) / (d*d) + 1) / 2
k2    = u*u - along*along*d*d          // knee's distance from the hip-ankle line, squared
soft  = 0.1 * u*u
if k2 < soft:  k2 = max(0, soft + 0.9 * (k2 - soft))
knee  = hip + along * (ankle - hip) + sqrt(k2) * normalize(cross(ankle - hip, hinge))
```

`hinge` is the word of 2.2 as an axis of the **knee bone**, turned with that bone's pose of this frame
(`0x140d2dbb0`).

Turn the hip by the shortest way from the old knee to the new one, then the knee so that the ankle
lands on its goal. The bones never stretch. The `soft` line keeps the knee from popping when the leg
gets almost straight.

#### 2.4.2 The body hangs a little lower than you think

The drawn model is moved **3.5 down** against the body on the ground (0 while riding), and 1,047
creature entries have an offset of their own (+0x110) (`0x14115ce20`). It fits the gap of 1.4: the
feet point of a body floats a little above the floor. A viewer that puts the model right on its floor
must leave it out.

### 2.5 Tilting the whole body

There are two, and they do not mix: with the second one on, the first is not drawn.

**A. In the model: the property `torient`** (`0x140d32b00`), in `PRPS` or in a clip. For animals: 249 of 2,738
creature rigs have it on. Off for the playable races. 3,109 clips name it, to switch it on or off while they play.

- One ray at the model's origin, from 0.5 m (19.7) above to 1 m (39.4) below.
- The ground's normal is held to `torientfw` and `torientbk` degrees forward and back and `torientsd`
  to the side. Each is **10** if not given. 100 creature rigs give them,
  most often 30, 30, 10 and 20, 20, 20.
- The normal is smoothed: 90 % in 0.5 s. On and off blends over 1 s. (LIKELY, 80 %, which of the two
  times is which. A clip filmed at the start of a slope would settle it.)
- `ikspinec` with `ikspinec1..3` turns those spine bones back in equal shares, so the head stays
  level. It needs `torient`.

**B. In the character: node 19 of the blend tree** (`0x14119e1b0`, `0x14115cf70`). For mounts and
some creatures. Its numbers: most tilt forward, back and sideways, and a stiffness (4.2; 100 if empty).

- The base is the normal the mover stands on; in the air it goes back to upright (LIKELY, 80 %). By a flag it is the mean of all touches, the physics
  body's own turn, or the water's surface.
- It follows as a **spring without overshoot**: pull = stiffness x way left, brake = 2 x
  sqrt(stiffness) x speed, in steps of 1 ms, still below 0.5 degrees. With the usual 30 it is
  90 % there in 0.71 s, with 100 in 0.39 s.
- The older note has "90 degrees a second, OPEN" here. That is **WRONG**.

### 2.6 Chains: legs with more than two feet

The property `ikchaingroup` picks one of the seven groups in the `anic` file, `ikenabled` turns it on
or off (`0x140d30670`). Counted: of 2,738 creature rigs **11** name a group, always `livingtank` (such as
1759898); 135 clips switch it. The other six groups are named by none of them. The fields we only read until now:

| Field | Meaning | Verdict |
|---|---|---|
| `targetMode` | 1 = reach for the ground: a ray along `direction`, one leg length both ways. 0 = reach for the aim target | PROVEN |
| `chainType` | 0 = exactly three bones, the leg of 2.4.1. 1 = any length, ten rounds of turning each bone to the goal | PROVEN |
| `hyperExtensionStart`, `hyperExtensionScale` | the 0.1 and 0.9 of 2.4.1, for this leg | PROVEN |
| `smoothWeight` | speed per axis: (1 - weight) x 54 + 6 a second. The 0.9 in the file gives **11.4** | PROVEN |
| `targetRaycastInfo.flags` | 1 = the underside of the last bone goes on facing the way it does in the clip. An earlier version of this note said "turned to the slope": WRONG | PROVEN |
| the way the knee bends | no word for it: across the knee as the clip has it bent | PROVEN |

- Goal of a foot = its place in the clip plus how much higher or lower the ground is there than the
  model's own flat ground. The hips do not move.
- On and off takes 0.25 s. The ray is cast again when the foot moved more than 1.
- It stops while an aim setting with flag 8 is on.

### 2.7 Spine and head to a target

Shares, limits and speeds are in [gw2-aim-ik.md](gw2-aim-ik.md). New here:

**What is looked at** (`0x141162b70`, each frame), first that fits:

1. your own skill has a ground target: 35 above that point;
2. a character is selected or looked at: a bone of **its** model, the first one it has from the
   setting's `targets` list (`head`, `aura`), else its root;
3. nothing: a point 200 ahead at eye height. For you along the camera, for others along the way they
   move.

**When it lets go:** held at 75 degrees to the side. Past 85 degrees for 1 s it gives up. A creature
entry can widen this up to 180.

**How strong:** you 1 with a target, sinking to 0.7 in 0.6 s without one. Others 1 and 0.5. A
clip with mark 0x100 in play makes it look straight ahead. The aim and the eyes have a strength each.
OPEN: which of the two numbers of the others is whose, and that your 0.7 is the aim's (LIKELY, 75 %).

**Flags** of a running setting:

| Bit | Meaning |
|---|---|
| 1, 2 | ready; fading out |
| 4 | keeps the direction it started with |
| 8 | alone: all other settings go to zero and the chains of 2.6 stop |
| 0x10 | turn first sideways, then up and down, so bones stay upright |
| 0x20 | always at full strength |

`caninehead` and `mraptor` are asked for by nobody we found: no clip, and only 4 creature entries
carry aim settings at all. OPEN: whether the server names them. Watching a wolf look at you in the
game would settle it (70 % that it does not turn its head by this rule).

### 2.8 Eyes

Bones `eyel` and `eyer` turn to the same target inside an oval of **30 degrees** sideways and **10**
up and down (`0x140d2d580`). PROVEN.

Both make **one** turn: that of the left eye, as if it sat in the middle between the two. "Straight
ahead" is the eye bone's own -Y as the head holds it after the aim, "up" its -Z. The target is not smoothed.
PROVEN.

### 2.9 Hands on weapons

A pair is a bone of one model and a bone of another. Each frame the first takes the place and turn of
the second (`0x140d2cab0`). It can be one named pair, or every bone that both models have by the same
name. If any pair is more than **100** apart it lets go. There is **no** arm solver: the hand follows
the weapon only if the clip already put it near. PROVEN.

### 2.10 On and off at a glance

| | Stand, walk, run | Jump, fall | Swim | Ride | Moving platform | Switch |
|---|---|---|---|---|---|---|
| Two feet (2.4) | on | off, at once | off | off | no ground, feet as in the clip | `footik` |
| Tilt of the model (2.5 A) | on | off | off | on | off | `torient` |
| Tilt of the character (2.5 B) | on | fades | by flag | on the mount, not the rider | on | node 19 |
| Chains (2.6) | on | rays find no ground | same | same | same | `ikchaingroup`, `ikenabled` |
| Aim (2.7) | on | on | on | on | on | `aimikpreset` |

The rows for the two feet, the model tilt and the aim are read from the code (PROVEN). The row of the
chains off the ground, and "fades" in the third row, follow from their rays and are LIKELY (80 %).

### 2.11 Build it

A viewer needs only a ground: a flat floor, or a floor with a slope and a stair to show it off.

1. Take `footik` from the chunk `PRPS` of the rig's file: a number and an older list, both empty, then a list
   of {name, type, merge number, time, value, text}, 36 bytes each. If off, stop here.
2. Find `anklel` and `ankler`, their parents and grandparents. Measure L and h in the bind pose.
3. Per foot: ray by 2.3 against the floor's triangles.
4. Do 2.4 in its order: smooth, hips, other foot, bend, turn the sole.
5. Clip jumped, clip ended or the feet leave the floor: forget the smoothing.
6. The hinge word is an axis of the **knee bone**, not of the model. Check it on a human: knees must bend
   forward, to -Y. That needs +Z of both knee bones to point along the model's -X. The human leg fits
   this: the left bone runs along its -X, the right one along its +X, a half turn about Z (LIKELY, 95 %).

Do it after the clip pose and before the aim. The same three bones and one function also serve the
groups of 2.6.

### 2.12 What Castlemist does now

| | Today | Game | Where |
|---|---|---|---|
| Feet on the ground | hips, legs and soles by 2.2 to 2.4, on a made-up slope or step in the model viewer and in Character Creation. Clips that swim, jump or fall (told by their name) are left alone. In the Map Window on the real ground, for the body on foot | mounts with leg groups | `src/extract/foot_pose.cpp` (the solver: give it any "how high is the ground here"), `src/extract/grounded_rig.cpp` (from frame to frame) |
| The ray of a foot | asked anew each frame | only when the ankle moved 1 or more | `FootPose::advance` |
| `PRPS` of the rig | read: `footik`, `footikee`, `footikax`, `ikchaingroup`, `ikenabled`; `torient` and `masterscale` are read and not used | all used | `src/extract/rig_props.cpp` |
| Leg groups | used on the same made-up ground, with `ikenabled` of the clip. Only three-bone legs that reach for the ground: all the archive has. No 0.25 s on and off | 2.6 | `FootPose::apply_chains` |
| Aim | target = the camera; strength 0.7, as for you with nobody picked | 2.7 | `include/castlemist/extract/aim_pose.h`, `src/render/aim_view.cpp` |
| Eyes | turned to the camera, all the way | 2.8 | `AimPose::turn_eyes` |
| The order | feet, aim, eyes, chains, then the bones that face the camera. In Game 1:1 a character with a body shape of its own gets its feet after the aim, since the shape moves them | 2.1 | `src/render/skeleton.cpp`, `src/render/gw2bgfx_view.cpp` |
| Tilt on slopes, Movement player | only forward and back, only mounts, at an even 90 degrees a second | 2.5 B: also sideways, spring with stiffness | `src/ripper/move_state.cpp:516`, `:603`; `src/ripper/move_tree.cpp:572` |
| Hands on weapons | the weapon hangs on its bone | the same for normal weapons; 2.9 for the rest | |
| Collision drawing | hulls of props and zones; terrain | the same shapes the mover uses | `src/ui/map_window.cpp:747`, `src/ui/shell_model_collision.cpp` |

Seen in our pictures: on 40 degrees, in the widest part of a stride, the front foot goes into the ground.
That is the rule "up at most half of the way from ankle to hip" (2.4), not a fault. Not compared with the
running game.

## 3. Other characters and flying things

A viewer that lets creatures walk a path needs only this, not chapter 1.

How they turn, when a drop counts as a fall, and how many are shown at once: [gw2-engine-agents.md](gw2-engine-agents.md).

**Other characters** use a simple follower (`CoCharSimpleCli.cpp`, read in full):

1. The server sends a list of points, a speed, and maybe a top speed for each stretch. The place moves
   along the points in straight lines at even speed: no speeding up, no turning circle.
2. The ground is found by sweeping a thin upright shape from 48 plus half its height above the place
   to the same below it (layers 4, 5, 11 to 14). It stands on what is met. Nothing met: it stays at
   the height of the point. In water it does not search downward.
3. It is drawn between two steps of 0.04 s. Faster than 1024 in/s in one step = it is put there.
4. If a new path starts more than **64** from where it is, it jumps to the path.
5. A leap is a curve worked out at the start: up and down with gravity 1300, level at even speed.
6. It does not bump into anything on the way. The path is the server's.

**Thrown things** (`CoDynamic.cpp`, read in full) are balls in layer 3 with one of three ways to fly:

| Kind | How | Pull |
|---|---|---|
| 0, arc | the first speed is worked out so that it lands on the target in (level distance / speed) seconds | **313.6** in/s² (9.8 m/s²), not the 1300 of a body |
| 1, along the ground | level at even speed; each step it looks up to 32 above and below for the ground and rides on it | none |
| 2, straight | even speed to the target | none |

## 4. Which files feed what

Counted on 2026-12-30 over the chunk `havk` of all **289** map files (162 of version 16, 127 of version
14), the chunk `surf` of the same maps, and all 23,692 creature entries.

| Part | Where from | Count |
|---|---|---|
| Hulls | `havk.collisions[]`: points, triangles, a kind of ground per triangle | 145,014 hulls, 9.7 million triangles |
| Blockers | `havk.blockers[]`: loose points; the solid is the shape around them | 9,492 |
| Props that block | `havk.propModels[]`: place, turn, size, which hull, which animation | 1,845,262 |
| Zone models that block | `havk.zoneModels[]` | 166,707 |
| Walls you can not see | `havk.obsModels[]`: only a place and a hull | 12,211 |
| Pools and dry pockets | `havk.waterVolumes[]`, only in version 15 and 16 | 217 on 21 maps |
| Terrain | `trn`; bit 4 of a chunk = no ground there | |
| A model's own hull | its collision file (`hvkC`), see [gw2-model-collision.md](gw2-model-collision.md). For gates and movable things | 9,252 files |
| Body size of a creature | content type 67: +0x10c height, +0x128 radius, +0x1d4 step, +0x1e8 side radius | step given by 931 (32 or less in 922), side radius by 4 |
| Most common heights | same | 70 (3,513), 72 (2,163), 74 (1,690), 100 (1,655), 48 (1,319) |
| Feet of a creature | +0x210 | 2 |
| Which rig does what | model file, chunk `PRPS` | 93,295 files have one; 2,738 creature rigs and 10 playable rigs read |
| Body tilt | blend tree node 19 | 227 nodes in 378 trees |

A hull does not say its use. Its place in one of the three lists does.

The ten playable rigs, from their `PRPS`: `footik` 1, `torient` 0 (or not there), detail tolerance 40,
`masterscale` human and sylvari 1, norn 1.5, charr 1.33, asura 0.75. Rigs, male and female: human 29175, 29193;
norn 29213, 30126; charr 28835, 29156; sylvari 31013, 31210; asura 28187, 28378.

### 4.1 Kinds of ground

The number at each hull triangle is a row of the map's `surf.attributeData`. 65535 means none. The row
has a name (`Id`), a sound code and a flag. There are **31** names on all maps. PROVEN: no number was out
of its list.

| Kind | Share of hull triangles | Maps |
|---|---|---|
| stone | 24.1 % | 284 |
| woodsolid | 14.1 % | 270 |
| metalhollow, rock | 12.4 % each | 246, 280 |
| metalsolid | 11.3 % | 253 |
| woodhollow | 4.5 % | 251 |
| ice | 2.8 % | 120 |
| dirt, mud, none, cloth | 2 to 2.4 % each | |
| 19 more: grass, weeds, water, snow, ceramic, glass, woodthin, branded, leaves, metalgrate, sand, wading, jade, coin, navblocker, puddle, lava, icesliding, clay | under 2 % each | |

- Only **one** kind changes how you move: `icesliding`. Plain `ice` does not slide. Both have the
  same footstep code, so the sound can not tell them apart.
- `icesliding` is on **5** of 289 maps: both Super Adventure Box files (635960: 314 props, 3763434: 9),
  Secret Lair of the Snowmen (2076921: 6), Spirit Vale (1151420: 2) and Auric Basin (1263739: 1). All
  as props. No terrain uses it in the rows we could match.
- `navblocker` (24 maps, 46 hulls) looks like help for the path finder. It blocks you like any hull:
  the mover never asks for that name. LIKELY (85 %); only `icesliding` is compared in the mover.
- The flag is 1 only for `stone`, on 283 maps. OPEN what it means; LIKELY (60 %) "the kind to take when
  nothing is set".
- Footsteps: the kind under the foot is found by a ray from 20 above to 20 below (`0x140c42080`). A
  footprint is drawn again only 20 or more further on.

### 4.2 The numbers of the body tilt

Node 19 of the blend trees, 227 times:

| Forward, back, sideways | Stiffness | Nodes |
|---|---|---|
| 30, 30, 10 | 30 | 102 |
| 0, 0, 0 (kept upright) | 30 to 200 | 32 |
| 30, 30, 5 | 20 to 200 | 25 |
| 35, 35, 12 | 30 to 200 | 32 |
| 30, 30, 0 | 30 to 200 | 21 |
| others, up to 45, 45, 30 | 20 to 100 | the rest |

Two nodes lie on the water (10, 10, 20) and one takes the mean of its touches (20, 20, 20). So the usual
stiffness is **30**: 90 % of the tilt is there in 0.71 s.

## 5. The owner can settle these

| Do this in the game | What it tells |
|---|---|
| Jump on flat ground while running and let go of the key in the air | You drop nearly straight down: our air rule is right. You sail on: it is wrong |
| Walk against a knee-high box standing free, then against a step built into a house wall of the same height | Up the box but not up the step: the step box rule is right |
| Stand on a slope of about 45 degrees with an asura and a charr, camera low | Same gap or sink at the feet for both: one body size for all races |
| Stand still with one foot on a stair, then jump | The feet snap flat in one frame when you leave the ground: no blend, as we read it |
| Stand on a moving platform with a stair or bump on it | Both feet as on flat ground: the rays are off there |
| In Secret Lair of the Snowmen step on the ice chutes, then on plain ice elsewhere | Only the first slides you |
| Select a creature behind you, turn slowly away from it | The head lets go about a second after it is well past your shoulder, and not at once |

## 6. For the owner: what Castlemist could do, best first

| What you would see | Try it with | Work |
|---|---|---|
| **Walk mode that feels like the game**: steps, slopes, jump and falling as in the game, sliding along walls, no climbing of cliffs | any map in the Map Window | medium; the numbers are in chapter 1 (the mover is being rewritten now) |
| **Feet on the ground of a map** in walk mode: the solver is there and works on a made-up slope in the model viewer | any hill in the Map Window | done for the body on foot (`src/ui/map_window_feet.cpp`) |
| **Mounts and creatures that tilt** with the slope, also sideways, with the soft swing of the game | raptor in the Movement player | small; the numbers are in the tree already |
| **Colour the collision by ground kind**: stone, wood, ice, sliding ice; a legend with 31 names | Super Adventure Box, Lion's Arch | done: **Tools, Ground** in the Map Window. The terrain and the painted spots of a hull (`terrainArray`) keep their look |
| **Show the walls you can not see** as their own layer: 12,211 on all maps | any map with a border | done, beside it |
| **Creatures that walk a path** on the real ground | any map | medium; chapter 3 |

## 7. How much was read, and what stays open

| Area | Functions | Read in full | Looked over |
|---|---|---|---|
| Legs and looks (`ModelIk.cpp`) | 102 | 102 | 0 |
| Collision (725 by file name, 209 more only by folder) | 934 | about 480 | about 450 |

- Read in full: the mover (`CoChar.cpp`, 179), other characters (70), thrown things (31), the old map
  file readers (4), the small files (about 72). In parts: the scene (about 45 of 207), moving things
  (28 of 87), shapes (5 of 74), folder only (about 45 of 209, the states of the mover among them).
- "Looked over" means: what it calls, its numbers and its own checks. They are lists, pools,
  messages to other parts, copies of one ray or sweep for each kind of shape, and changes of frame.
  About 25 functions of other parts were read where the trail led there.
- The inside of the physics library was not read.

| Open | What would settle it |
|---|---|
| Is the body without a creature entry always the player? (95 %) | the first two tests of part 5 |
| Layer 8. It is off for the mover unless a switch is set, and we did not find who sets it | follow the switch at `0x1410cc640`. 80 % that it does not matter for a player |
| Which of the two times of the model tilt is the smoothing, which the blend | filming an animal that walks onto a slope |
| Who asks for `caninehead` and `mraptor` | see 2.7 |
| Flag 1 of `stone` | its reader in the surface code |
| What the client keeps the last planted spot of each foot for (it is written; we saw no reader) | a search over all readers of the model |
| When exactly the server sets a team mask | only the server knows |
