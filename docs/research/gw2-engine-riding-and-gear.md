---
id: gw2-engine-riding-and-gear
type: research
title: "Riding, body motion and gear on the body: how the client seats a rider, leans a body and hangs a weapon"
topics:
  - animation
  - skeletons-rigs
  - equipment
  - character-assembly
confidence: high
validation: partially-validated
provenance:
  - "Gw2-64.exe read as a file, never run: Game\\Riding, Game\\AgentView (AvCharMotion, AvCharEquipment, AvCharModel, AvChar, AvConst), Game\\Composite, Engine\\Model\\ModelLinking.cpp"
  - "Every content object of types 298 and 302 (mounts, chairs) and 66 (skins), live Gw2.dat, 2026-12-30"
  - "The composite file 154681: 33,992 armor and body parts of the ten player bodies"
implementation:
  - src/ripper/assemble.cpp
  - src/ripper/skeleton_merge.cpp
  - src/ripper/move_state.cpp
  - src/ripper/worn_live.cpp
  - src/extract/worn_live.cpp
samples:
  - fileId:1749836
  - fileId:1503645
  - fileId:1891833
  - fileId:29213
  - fileId:1674569
name: gw2-engine-riding-and-gear
description: "Where a rider sits on each of the ten mounts and on chairs, which clips both play (5,388 of 5,412 pairs have the same length), how the body turns, leans and tilts, which bone and size a weapon gets by type and race (masterscale: norn 1.5), which armor hides which body part (bare hands under bracelets), armor with its own motion, and the Sylvari glow. With a recipe for a rider in the viewer"
metadata:
  node_type: memory
  type: project
  modified: 2026-12-30
---

# Riding, body motion and gear on the body

Read from the client's program file (image base 0x140000000, file size 43,203,976 bytes) and checked
against the archive. PROVEN: seen in the program **and** it fits the data. LIKELY: one of the two is
missing. OPEN: not known.

Three areas, 440 functions, all read: mounts and riding (190), body motion (38), weapons and gear on
the body (212). Helpers outside the areas were read where the trail led there: the composite code that
dresses a body, and the code that hangs one model on another.

Game space: x to the right, y to the back, z down (up is −Z). One unit is one inch.
Races: 0 asura, 1 charr, 2 human, 3 norn, 4 sylvari. Sex: 0 male, 1 female.

## Hanging one model on another (PROVEN)

Everything below uses one engine call (0x140d348c0): a bone of the child is laid on a bone of the
parent. The place of the child is (0x140d026e0):

`child = parent bone (posed) × extra offset × inverse(child bone at rest)`

The parent bone brings its **size** along, unless a flag says no. Flags of the link:

| Bit | Meaning |
| --- | --- |
| 1 | take the size of the child's own bone out |
| 2, 4 | two bits: do not take over the turn, do not take over the size. Nothing below sets them |
| 0x10 | root on root: the child follows the parent's whole skeleton, by bone names |
| 0x4000 | the child also starts every clip the parent starts, under the same name |

Bone names compare without case and after the `prefix:`.

# Riding

## 1. The data

A mount, a chair, a vehicle, and a boss made of parts are all the same thing: content type 298
(509 objects). A mount skin is type 302 (869 objects).

**Type 298, the mount.** Offsets are from the start of the object.

| Offset | What |
| --- | --- |
| +0x28, +0x30 | list of seats (0xE0 bytes each) and its count |
| +0x38 | movement settings ([gw2-proofs-movement](gw2-proofs-movement.md)) |
| +0x40 | creature species; its +0x164 is the size (1 for all ten mounts) |
| +0x48 | flags: 1 the rider of seat 0 steers, 8 the usual one of its type, 0x10 the player's own body becomes the mount, 0x20 mount size × rider size |
| +0x60 | mount type, below |
| +0x90 | list of 0x18 bytes: race, sex, **clip files of the rider** |
| +0xA0 | its first skin |

**A seat (0xE0 bytes).**

| Offset | What |
| --- | --- |
| +0x08 | bone of the rider that is laid on the seat, almost always `root` |
| +0x10 | bone of the mount, `mounta` to `mounte` |
| +0x18, +0x24, +0x30 | camera offset, turn and settings |
| +0x60 | flags: 0x100 offset × mount size, 8 the rider follows the mount's clips by name |
| +0x68, +0x70 | blend tree of the rider and of the mount for getting on |
| +0x80 | list of state, rider's tree, mount's tree |
| +0xA8, +0xB0 | two bones to tie: `reins` and `lefthand` (32 seats, mounts of NPCs) |
| +0xB8, +0xC4 | offset (3 floats) and turn in degrees (3 floats) |
| +0xD0 | list of race, sex, offset, turn: added for that body only |

**Type 302, the skin.** +0x30 the mount, +0x40 the model, +0xD0 a bone size file, +0xE8 a list
(0xE8 bytes each) that changes single seat fields. The field at +0xE4 says which. Only 20 skins have
such a list, all for the skiff.

Mount types and the clip files of the rider (all PROVEN; read by 0x141480ad0):

| Type | Mount | Object | Model | asura | charr | human m / f | norn m / f | sylvari m / f |
|---|---|---|---|---|---|---|---|---|
| 0 | jackal | 127 | 1768278 | 1677113 | 1750648 | 1507244 / 1629434 | 1749461 / 1749280 | 1750042 / 1750415 |
| 1 | griffon | 125 | 1818803 | 1677205 | 1750605 | 1503714 / 1629597 | 1503945 / 1749350 | 1750109 / 1750482 |
| 2 | springer | 413 | 1750673 | 1677150 | 1503483 | 1503699 / 1503596 | 1503931 / 1503822 | 1749999 / 1750372 |
| 3 | skimmer | 270 | 1750290 | 1503370 | 1503446 | 1503665 / 1503558 | 1503896 / 1503786 | 1504084 / 1504014 |
| 4 | raptor | 356 | 1749836 | 1503345 | 1503421 | 1503645 / 1503536 | 1503871 / 1503765 | 1504063 / 1503994 |
| 5 | roller beetle | 233 | 1996517 | 1996583 | 1944911 | 1750186 / 1895838 | 1914441 / 1996687 | 1996637 / 1996738 |
| 6 | warclaw | 225 | 2109104 | 2109082 | 2109442 | 2109208 / 2109342 | 2109028 / 2109293 | 2109158 / 2109391 |
| 7 | skyscale | 132 | 2135476 | 2135677+1677205 | 2136200+1750605 | 1503714+2135963 / 2136105+1629597 | 1503945+2069227 / 1749350+2136065 | 1750109+2135943 / 2136085+1750482 |
| 8 | skiff | 391 | 2577407 | 2575901 | 2418419 | 2490730 / 2432725 | 2498562 / 2452968 | 2576986 / 2577240 |
| 9 | siege turtle | 365 | 2563852 | 2563752 | 2563812 | 2563996 / 2563894 | 2498558 / 2564083 | 2563935 / 2564038 |

Type 10 is "none of these": 442 objects, chairs among them. Asura and charr have one file for both
sexes. The skyscale has two files: the griffon's and its own.

## 2. Where the rider sits (PROVEN)

0x141484540 works it out each frame:

```
seat  = mount pose × (mount bone, relative to the mount's root)
        turn of that bone: yes.  its size: no.  its position: × mount size
rider = seat × move(−x −rx, −y −ry, +z +rz) × turn(x, y, −z degrees, plus the race's)
             × inverse(rider bone relative to the rider's root)
```

`x y z` come from the seat, `rx ry rz` from the race list. A missing bone gives the root. When both are
missing the rider stands at the mount's origin. The rider keeps their own size: the raptor's `MountA`
bone has size 0.76, and the rider is **not** made smaller by it.

All ten mounts: rider bone `root`, mount bone `actionpoint:MountA`, offset 0, turn 0, no race list.
What differs between races is inside the rider's clips.

| Mount | Place of `MountA` in the idle clip (x, y, z) | Hangs on |
| --- | --- | --- |
| raptor | −1.3, −17.3, −89.7 | `Spine02` |
| springer | −1.0, 0.8, −86.3 | `Saddle` |
| skimmer | −0.1, 25, −57.3 | `COG` |
| jackal | −1.4, −1.8, −85.7 | `Spine02` |
| griffon | 1.5, 2.5, −77 | `Spine02` |
| roller beetle | −0.3, 80.5, −100.3 (tilted 3°) | `SaddleBase` |
| warclaw | 1.5, 2.6, −77.4 | `Spine02` |
| skyscale | 2.2, 1.7, −71.5 | `Spine02` |
| skiff | A −19, 91, −54; B −30, 21; C 30, 21; D −30, −88; E 30, −88 | its deck |
| siege turtle | A 0.4, −16, −171; B 0.4, 42, −171 | `Shell` |

The seat hangs on a moving bone, so the rider goes up and down with the back.

**More than one rider.** The skiff has seven seats. Seat 0 (A) steers and plays `ummmount`; B to E sit
with `boatsit`. Seat 5 uses the bone `cargo`, seat 6 lays the bone `rudder` on `wisp`. The turtle has
two: A steers, B is the gunner, turned 180° (looks back).

**Size.** Mount size = species size × rider size when flag 0x20 is set (0x141178af0). It is set on
eight mounts. Skiff and turtle do not have it; there the rider drops their own height instead
(0x141118fa0), so everybody fits the seat.

**Checked by eye:** human on raptor and skimmer; asura, charr and norn on the raptor; the turtle's gunner; a
human on a throne. All sit right with the rule above.

## 3. What they play and what keeps them in step (PROVEN)

- Rider and mount have clips with the **same names**: `ummidle`, `ummrun   f`, `ummjump` ... The
  mount's come from its own model, the rider's from the file in the table above.
- 5,412 pairs of the same name exist (ten mounts, ten bodies). 5,388 have the same length.
  The others: `umadig`, `umaengage`, `ummwall   l`.
- The rider's animation reads its speed, turn and slope from the **mount**, not from itself
  (0x14118dc50). Both play at the rate value / clip speed. So same state, same input, same length:
  they stay in step. No shared clock was seen.
- Getting on: `ummmount`, or `ummmount  f` while moving. Skyscale and turtle add their own parts.
- While riding the weapons are put away. No slope tilt is worked out for the rider: they get the
  mount's.
- NPC mounts with reins: the `Reins` bone of the mount is tied to the rider's left hand.

## 4. Chairs and other seats (PROVEN)

Chairs are type 10 mounts: 276 skins. The model carries the bone `MountA`: 225 of 226 chair models
have it (186 as `actionpoint:MountA`, 36 without prefix, 3 as `actionpoint1:`; 2080203 has none).
So match by the part after `:` and without case.

The rider's tree has one clip, one of 110 kinds: `chaira`, `chairb`, `chaird`, `armchair`, `hammock`,
`pianoidle`, `beachsleep` ... These clips are in the race's own files. Of the 1,882 seats of all
type 298 objects, 156 have a race list, 190 an offset and 185 a turn, so chairs do need those fields.
Example: throne 1891833 with `ChairB`.

## 5. Recipe: put a rider on a mount in the viewer

1. Take the mount's model (type 302 +0x40) and its type 298 object (+0x30).
2. Take the rider's race and sex. Find the clip files in the list at +0x90. **Load only these files
   on top of the body.** The body's own file names the clip files of all ten mounts one after the
   other, and most clips have the same names. We keep the first one of a name, which is the skimmer's
   (1503665 for a human man). So `ummidle` of our player is always the skimmer pose, on every mount.
3. Play the same clip name on both, with one shared time. Use the mount's speed, turn and slope for
   both. If the rider lacks a name, hold the last pose.
4. Pose the mount. Find `mounta` (after `:`, any case).
5. Make a frame from that bone: its place and its turn, without its size. Both relative to the mount's
   root. Take care: exported files turn the root bone; take that turn out on both sides first.
6. Add seat offset and turn, then the race's. All zero for the ten mounts.
7. Lay the rider's `bone:root` on it. The rider's clip lifts the pelvis about 5 units above.
8. Mount size: species +0x164, times the rider's height for the eight mounts with flag 0x20. For
   skiff and turtle, show the rider at size 1.
9. Do not show drawn weapons. Hang them where they hang when put away.
10. More seats: same steps for `mountb` to `mounte`, with `boatsit` on the skiff. Turn the turtle's
    seat B by 180°.
11. Chairs: same steps, with the seat's clip on the rider and the chair's own idle on the chair.

Test files: raptor 1749836 with 1503645 (human man). At idle the seat is at −1.3, −17.3, −89.7.

# The body in motion

`AvCharMotion.cpp`. Speeds, jumps and the mounts' own numbers are in
[gw2-proofs-movement](gw2-proofs-movement.md). The numbers here are from the program (PROVEN there);
what they look like was not compared with a recording.

| What | How |
| --- | --- |
| Turn to the way it walks | each frame the facing goes min(1, 15 × seconds) of the way there. About 0.07 s to cover two thirds |
| Direction of moving | same rule, 15 |
| On a mount | real turn rates instead. Aims to finish within 0.15 s, at most 1.2 × the top turning speed or 45°/s if that is more. The rate itself is smoothed over 0.08 s |
| Lean in a curve | **only while gliding**: roll = 4 × the angle still to turn, at most 40° (0.7 rad), follows with 5 × seconds |
| Pitch while gliding | with the forward and back keys, follows with 2.5 × seconds |
| Mount leaning in a curve | not this code: additive clips (`ummlean...`), picked by the blend tree |
| Height above the ground | 3.5 units on land, 0 or −3 in other places; 0 for a rider |
| Catching up with the server | 1.025 × speed, up to 1.5 ×; jumps there above 2,000 units/s or 1,000 units |

**Tilt on a slope.** A body tilts only if something asks for it. A player's own body does not: its
model says `torient` = 0. In a sample of 500 creature models 55 say 1. Mounts ask through a step of their blend tree (type 19): four numbers, most
tilt one way, the other way, sideways, and the stiffness. 227 steps have it:

| Forward / back / side, stiffness | Steps |
| --- | ---: |
| 30° / 30° / 10°, 30 | 102 |
| 30° / 30° / 5°, 20 to 200 | 25 |
| 35° / 35° / 12°, 30 to 200 | 32 |
| 30° / 30° / 0°, 30 to 200 | 21 |
| 0 (stand upright), 30 to 200 | 32 |
| others | 15 |

The tilt moves as a spring that never swings past its goal: with stiffness k it follows with the
speed `sqrt(k)` per second, so 0.18 s for 30 and 0.1 s for 100. It rests below 0.5° of difference.
Of several wishes the one with the highest priority wins. Going back upright uses the same spring.

OPEN: the pitch limit while gliding comes from the species (+0xF8 of the loaded object). No species
in the archive has a pointer there, so its source is still to be found.

# Gear on the body

`AvCharEquipment.cpp`. A character has 12 places for gear and 10 places on the body.

## 6. Which bone (PROVEN)

| Place on the body | Point on the weapon |
| --- | --- |
| `RightHand` | `RGripHand` |
| `LeftHand` | `RGripHand` too; `LGripHand` only if the skin's flag 2 asks for it (16 bundles) |
| `Shield` (on the left elbow) | `ShieldGrip` |
| `LHolsterHip`, `RHolsterHip` | `LStowHip`, `RStowHip` |
| `LHolsterBack`, `RHolsterBack`, `CHolsterBack` | `LStowBack`, `RStowBack`, `CStowBack` |
| `BCCloth01` | the weapon's root |
| the root | the root (capes) |

| Weapon | In use | Put away |
| --- | --- | --- |
| sword, axe, mace, dagger, pistol, scepter (main hand) | right hand | **left** hip |
| the same in the off hand, focus, torch, warhorn | left hand | right hip |
| shield | `Shield` | middle of the back |
| greatsword, rifle, harpoon gun | right hand | right back |
| **longbow, short bow** | **left hand** | right back |
| hammer, staff, spear, trident | right hand | left back |
| bundle | right hand | `BCCloth01`, if its skin says it is seen |
| back item | - | `CHolsterBack`; a cape: root on root |

The left hand for bows comes from the stance letter `b`. The letters are a table by weapon type
(0x142162448), and 1,141 of 8,934 weapon skins set their own.

**Checked on 12 models of each type.** All 24 bows have `RGripHand` and `RStowBack` (one of them on
other points). 12 of 12 greatswords have `RStowBack` only, hammers `LStowBack`, one-handed weapons
both hips. 10 of 12 shields have only `ShieldGrip` and `CStowBack`.

**Eight skins name their own place** (skin +0xB8, value − 1 = place): the "Flame Wizard's" weapons
14158, 14187, 14256, 14334, 14361, 14421, 14425, 14426. The two bows of them are seen only in use.

## 7. How big (PROVEN in program and data)

`weapon size = size of the body's bone × masterscale`

`masterscale` is a number in the body's skeleton file (`PRPS` chunk). The client puts it on every
weapon and back item (0x141151230), not on capes.

| Body | masterscale | In the hand | On the back | On the hip |
| --- | ---: | ---: | ---: | ---: |
| asura | 0.75 | 0.75 | 0.56 | 0.56 |
| human | 1 | 1 | 0.9 | 1 |
| sylvari (woman) | 1 | 1 | 0.9 | 0.9 |
| norn (man) | 1.5 | **1.5** | 1.35 | 1.5 |
| charr (man) | 1.33 | **1.77** | 1.5 | 1.5 |

Both sexes of a race have the same masterscale. In a sample of 500 creature models 40 have one
and 25 of these are not 1 (0.25 to 5; 20858: 1.5), so an NPC's weapon needs it as well.
Clips change the size of the body's bones: on an asura the left hip goes to 0.5 in the greatsword's
turning clips. There is also a table by race and weapon type (content type 347). It has one entry, a
charr's axe at 1.0, so it does nothing.

## 8. When it is seen (PROVEN in the program)

- Only the weapon set in use is seen, in the hands or put away. The other set is not on the body.
- Swimming uses its own set. Riding puts weapons away.
- A shield or weapon on the middle of the back hides a back item, but not a cape.
- A cape can have its own hang points (`LHolsterCape`, `RHolsterCape`, `CHolsterCape`). Then the
  weapon hangs on the cape and moves with it.
- Gear fades in and out in 0.25 s.
- A bow's string is a model of its own. Its middle goes to the right hand while an arrow is on it.
- Gear plays `ondrawing` when drawn, `onstowing` when put away, and a small idle clip every 10 to 45
  s if it has one.
- No quiver or scabbard code exists. A quiver is a back item, and a scabbard is part of a model.

## 9. What hides what (PROVEN)

`hideFlags` of a piece (composite file) names what is **not drawn** while the piece is worn
(0x1412edb00, 0x1412edfb0):

| Part | Bit | Part | Bit |
| --- | ---: | --- | ---: |
| coat | 0 | bare chest | 11 |
| leggings | 1 | bare feet | 12 |
| boots; their shaft | 3; 2 | **bare hands** | **13** |
| gloves; their cuff | 4; 5 | bare legs | 14 |
| helm | 6 | ears | 15 |
| aquatic helm, crown, mask | 7 | second mesh of the hair | 16 |
| shoulders | 8 | beard | 17 |
| face | 9 | hair | 10 |

The second mesh of the face shares bit 15. Horns are hair and ears here; there is no bit for a tail.

- The flags are added up in this order: coat, leggings, boots, gloves, helm, shoulders, aquatic
  helm, face, hair, ears, beard, bare parts. A piece that is already hidden adds nothing.
- `skinFlags` bits 11 to 14 do not show a mesh. They say: still paint the bare skin there, though
  its mesh is hidden, because the piece has its own skin to paint.

**Why bare hands show under bracelets.** Bracelets are gloves without bit 13. The client then draws
the bare hands *and* the bracelets. There is **no** rule "gloves are worn, so the hands go". How
often the part's own piece leaves the skin in view, over all ten bodies:

| Piece | Leaves the bare part in view | Examples |
| --- | --- | --- |
| gloves | 374 of 4,800 | Seaside Scholar's Bracelets 13285, Raven Ceremonial Bracers 9139 |
| boots | 107 of 4,079 | Bear Ceremonial Sandals 9385, Martial Artist's Footwraps 10300 |
| coats | 75 of 5,846 | Exuberant Chest 14141 |
| leggings | 5 of 4,158 | |

## 10. Armor with its own motion (PROVEN)

3 % of the pieces (1,046 of 32,781) have an `animRoleOverride`. Such a piece is not laid on the body's mesh. The
client loads a **separate model** for the role from the race's `animOverrides` list and puts the
piece's mesh in it (0x1412e4bf0). It hangs root on root with flag 0x4000. So it follows the body's bones and
**starts every clip the body starts**, if it has one of that name.

Each body has 69 to 71 roles (human man 71). What they hold:

| Clips | Armor |
| --- | --- |
| `Idle`, `combat04`, `combat08`, `combat12` (start, loop, end) | Perfected Envoy armor (`raid…`), Suffused Obsidian armor (`runes…`), Mists-Grasper Gloves (`legendgl…`), `ccgshou…` |
| `idle`, `combat` | Immortal Nimbus, Aspect Eyes, Shatterspark Gloves and Shoulders, Exalted Shoulders, Snaketail Breeches, Abaddon's Mask, Visage of Nourys, Explosive Turbo Greaves, outfit parts |
| `idle` only | Immortal Halo, Conjured Starlight Hat |
| `off`, `on`, `spin` | `blkntlink` |

This is how the legendary armor opens in a fight. Example: Perfected Envoy Breastplate 7157 with
role file 1674569 (human man): `combat04` 4 s, `combat08` 3 s, `combat12` 5 s.

This also answers an open question of [gw2-engine-model-parts](gw2-engine-model-parts.md): armor
does use clip inheritance.

**What Castlemist does (2026-12-30).** Both 3D views play it: the model view of the Character Ripper and Character Creation, and
Game 1:1.

- `ripper::WornReader` reads the role's file and keeps only what moves the piece's own bones. The body's skeleton, meshes and
  clips stay as they were. Of the 1,046 pieces 811 move; the others stand still in the game too (counted in
  [gw2-engine-body-and-gear](gw2-engine-body-and-gear.md), section 5).
- `extract::WornPlay` says what plays: the role's `idle`; the clip the body plays, when the role has one of that name; and in a
  fight start, loop and end. The switch is **In combat**, off at first. Weapon effects and footprints can ask the same switch
  (`render::in_combat()`, `gw2bgfxview::in_combat()`).
- The body's bones win: body type, feet on a slope, the look at the camera and thick armor's moved points come first, then the
  piece's own bones are put on them, then the bones that swing.
- Shackles of Madness (6487) have a `combat` clip that is their `idle` once more: the switch stays grey for them.
- There is no blend from one clip into the next. Between start, loop and end the client has none either; whether it blends from
  `idle` into the start was not read.
- When the body's clip is stopped, the armor stands too. It still opens and closes with the switch.
- **Exports have none of it**: the piece keeps its own bones in the file, at rest. A `.glb` would need one more clip per piece
  under a name that says the piece. The hard part is not the clip but the players: Unity and Blender play one clip on a whole
  skeleton, so the armor's clip needs a layer of its own with a mask of its bones, or it stops the body.

## 11. The Sylvari's glow (PROVEN)

- **Colour**: the look's glow colour is an index into the race's own glow palette. The swatch colour
  goes straight into the shader constant `sylglow` as red, green, blue / 255 (0x1411d01c0,
  0x1411773e0). The shader itself multiplies by 4.
- **Strength**: `sylglow.w` = the look's strength number × 2 / 255, so 0 to **2**.
- **Pattern**: not chosen by itself. The skin pattern the player picked is the mask, on the body, the
  face and the hair ([gw2-armor-atlas](gw2-armor-atlas.md)).
- **Pulse**: in the shader, a sine of 10 seconds. In full daylight it is off.
- **NPCs**: strength 1.2. The colour comes from their name: a hash picks one of ten palette places
  (29, 7, 9, 11, 14, 21, 26, 0, 32, 39). So the same NPC always glows the same.

# Castlemist against the client

| # | What a viewer sees | Our place | The client |
| --- | --- | --- | --- |
| 1 | **Shields are left out**, in the hands and put away ("no matching attach point") | `src/ripper/assemble.cpp:108`, `:339` | `ShieldGrip` on `Shield`; `CStowBack` on `CHolsterBack` |
| 2 | Norn weapons a third too small, charr's a quarter too small, asura's a third too big; back items too | `assemble.cpp:2084`, `:2030`, `src/ripper/skeleton_merge.cpp:99` | × `masterscale` |
| 3 | Bows are in the **right** hand | `assemble.cpp:339` | left hand, by `RGripHand` |
| 4 | A main hand sword hangs on the **right** hip | `assemble.cpp:2377` | left hip; off hand right |
| 5 | An off hand weapon with both grips uses `LGripHand` | `assemble.cpp:339` | `RGripHand` unless flag 2 |
| 6 | Bare hands, feet and chest are taken away under bracelets, sandals and open coats in the in-game look (the Full view, files without the covered body). The file with the whole body keeps them, but notes them as "under the Gloves" | `assemble.cpp:662`, `:803`, `:2121` | only by `hideFlags`. Character Creation already does this (`src/ui/char_editor.cpp:865`) |
| 7 | ~~Legendary armor never opens; halos, nimbuses, moving shoulders stand still~~ done 2026-12-30, in the views | `src/ripper/worn_live.cpp` | section 10 |
| 8 | Both weapon sets hang on the body | `assemble.cpp:328` | only the set in use |
| 9 | Back item stays under a shield on the back | `assemble.cpp:2002` | hidden, except capes |
| 10 | The eight Flame Wizard's weapons hang in the usual place | not read | skin +0xB8 |
| 11 | No rider on mounts, chairs, boats | - | sections 1 to 5 |
| 12 | A player's riding clips are always the skimmer's | `src/extract/anim_view.cpp:245` | the mount's own file |
| 13 | A mount in the movement player tilts at an even 90°/s and never sideways | `src/ripper/move_state.cpp:603`, `:516` | spring, and 5° to 12° sideways |
| 14 | A strong Sylvari glow stops at half | `src/ripper/look.cpp:101` keeps it at 1 | up to 2 |

Checked by running our own exporter: 1, 3, 4, the note in 6 (bracelets 13285, `hideFlags` 0) and the sizes in 2 (a greatsword is 104 units on asura,
human and norn alike; 139 on a charr). The rest comes from reading our code.

# Riders in the viewer: how it is built, and what an export needs

`src/ripper/riders.cpp` reads the seats and the clip files, `src/extract/seat_pose.cpp` has the seat
rule of section 5, `src/extract/rider_scene.cpp` keeps a rider in step. Both 3D views draw the
rider beside the mount. The mount's own model does not change, so its parts, clip list and exports
stay as they are.

The movement player needs no hook: it hands the views a mix of clips, and a rider mixes the clips
of the same names with the same weights.

An export with a rider would need:

- A second skeleton in the file: the rider's own, under a node on the seat bone. That node takes
  the bone's turn and place but not its size.
- The rider's clips under the names of the mount's, at the same length, so that one play button
  moves both. Where a rider has no such clip: one still pose.
- The seat offsets of the race on that node. They are per race and sex, so one mount file does not
  fit all bodies.
- For a chair: the seat's own clip on the rider and the chair's idle.
- One rider per seat. The skiff's other four sit with a clip of their own.

# Open

- Weapon skin flags 1 (42 skins), 4 (82, mostly bows) and 8 (14230): meaning not found.
- The pitch limit while gliding (above).
- Whether `combat04` starts with the draw or with the first hit. A recording of legendary armor
  going into a fight settles it.
