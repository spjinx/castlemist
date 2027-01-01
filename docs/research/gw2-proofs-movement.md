---
id: gw2-proofs-movement
type: research
title: "Movement and animation: what is proven (2026-12-29)"
topics:
  - animation
confidence: high
validation: partially-validated
provenance:
  - Static reading of the game program (Gw2-64.exe read as a file; never run, never changed). Addresses are of that file, image base 0x140000000
  - The archive of 2026-12 - all 377 blend trees (content type 101), all 64 movement settings (type 305), the animation graph file (base id 528464)
implementation:
  - src/extract/anim_view.cpp
  - src/ripper/move_state.cpp
  - src/ripper/move_tree.cpp
  - src/ripper/move_data.cpp
  - src/ripper/animator.cpp
  - src/ui/shell_anim_docs_rows.cpp
samples:
  - baseId:528464
  - fileId:29193
---

# Movement and animation: what is proven (2026-12-29)

This note says what makes the game pick an animation, and how it blends them. It settles the open
points of [gw2-anim-blend-trees.md](gw2-anim-blend-trees.md) and
[gw2-animation-banks.md](gw2-animation-banks.md). The words are those of
[gw2-proofs.md](gw2-proofs.md): **PROVEN** (read in the program, or a count chance cannot give),
**WRONG** (we had it wrong), **LIKELY** (with how likely), **OPEN** (with what would settle it).

Speeds are in inches a second, angles in degrees.

> **2026-12-30:** the numbers (speeds, jump, gravity, mounts) and ArenaNet's own name for every
> parameter are in [gw2-movement-numbers.md](gw2-movement-numbers.md). Six meanings here were wrong and
> are corrected below: 10, 47, 49, 4a, 4b and 4f.

## Summary

| Topic | Verdict | Evidence in one line |
|---|---|---|
| What picks the state (idle, walk, run, jump, fall, glide, swim) | PROVEN | `AvCharMachine.cpp`: a switch on the movement mode, `0x141155740` |
| Walk, run, sprint limits | PROVEN | 105 and 280 inches a second, `0x141156420` |
| "Land" or "Land Hard" | PROVEN | fall distance under or over 400 inches, `0x141154960`; 400 is a content value |
| "Turn 180", "Turn 90 Left / Right" | PROVEN (what sets them), OPEN (who sends the turn) | one setter, `0x141155370`, by the direction of the turn |
| "Lightweight" | PROVEN | used when a new state starts within 2 seconds of the last one |
| Blend tree parameters: what each number means | PROVEN for the ones trees use | the writers `0x141441b20`, `0x1414440e0`, `0x141447280`; the clip names agree |
| Range and unit of a parameter | PROVEN | the top value comes from the movement settings (type 305), `0x141441800` |
| Blend steps 0-4, 6-8, 10-13, 15-23, 25, 26 (all the kinds in use) | PROVEN | builder `0x141194780` and each class; a whole tree run by hand gives the right clips |
| Blend steps 5, 9, 14, 24 | not used | 0 of 2,038 steps |
| Tag names of steps 16, 17, 23 | PROVEN | pointers to a movement modifier (type 303): 73 of 74 |
| Tag names of steps 25, 26 | PROVEN | pointers to a skill (type 64): 12 of 12 |
| How a missing clip is replaced | PROVEN | the name itself, then the `fall` list in order, `0x140ce8c10` |
| Empty letters in a clip name | PROVEN | only places 0 and 1 are filled, `0x14112fb90` |
| Flag 0x10 = play once | PROVEN | it sets the time to 0 instead of -1 (= keep going), `0x1411523f0` |
| Header value +56 of a blend tree | PROVEN | the default blend-in in ms |
| Sequence step: type, speed, flags 16 and 32 | PROVEN | `CharSkill.cpp` `0x1412ab860`; speed also by count |
| Sequence step flags 1, 2, 4, 8, 64, 128, 256 | OPEN | no reader found in the client |
| Sequence times against the clip | WRONG in our viewer, fixed | step time x speed is the clip's length for 772 of 1,540, step time alone for 103 |
| Trigger numbers of a sequence | 0 PROVEN; 1 LIKELY goes off, 3 LIKELY a hit, 4 a hit inside a streak, 5 is not one (counted, see gw2-skill-effects.md); the rest OPEN | `0x141298120` |
| Quickness and Slow | PROVEN | content value 33.33 and -50 of attribute 120; the times ArenaNet gave fit exactly: speed 1.5 and 0.67 |
| Attack speed itself | PROVEN | the server sends it, `0x1411ef7e9`; it starts at 1.0 |
| Which skills ignore the attack speed | PROVEN | a mark on the skill (ability part +0x70, bit 0x10000), 2,765 of 30,991 |
| What the clip does in the repeat and at its end | PROVEN | held at the start, let go by the first step after the repeat, `0x141154e00`, `0x1411319e0` |
| How often a repeat runs | PROVEN | the server says which step runs, `0x141298ac0` |
| Trigger flags 1 and 2 | PROVEN | 1 = the attacker freezes for 0.2 s on a hit, 2 = no freeze, `0x1411535c0` |
| Clip property types and names | PROVEN | the program's own message "%s anim property value must have a %s type" |
| Emote start offset | PROVEN; our viewer left it out, fixed | ms into the clip where it starts, `0x141153cd0` |
| `modelReference` in old banks | LIKELY (95 %) not used | the newest bank layout has no such field, so nothing can read it later |
| Where a map prop's clip starts | not met here | nothing in this note's code says it |

## 1. What picks the state

Every frame the character view asks one function (`0x141155740`) for the state. It looks at the
**movement mode** of the character:

| Mode | Meaning | States |
|---|---|---|
| 0 | moving on the ground | Walk, Run, Sprint, or a slide |
| 1, 10 | standing on the ground | Idle, Alert, Kneel, Turn Left, Turn Right |
| 2, 11 | sliding | Ground Slide |
| 3, 12 | moving with own limits | mounts, transforms, limping, creatures |
| 4, 8 | falling | Air Fall, Air Fall Tumble, Glide, Mount Air Fall |
| 5, 7 | jumping | Air Jump |
| 6 / 9 | under water, still / swimming | Water Idle / Water Swim |
| 13 / 14 | on the water, still / swimming | Water Surface Idle / Water Surface Swim |

On the ground the **speed** then picks the gait:

| Speed | State |
|---|---|
| under 105 | Walk |
| 105 to 280 | Run |
| 280 and more | Sprint; Run when the machine has no Sprint |

- The direction is one of eight. Backward always plays Walk Backward. Sideways never sprints.
- For creatures the limits come from the creature: the run limit is its own field, or 0.6 of its
  run speed; the walk limit is its walk speed + 20.
- Standing: turning on the spot plays Turn Left or Turn Right; kneeling plays Kneel; in combat it
  is **Ground Alert**, else **Ground Idle**.
- A fidget comes after a random 5 to 20 seconds of Idle or Alert.
- A big hit (Ground Hit Large) plays only when standing, at most once in 750 ms. Else a small hit
  is laid on top, at most once in 500 ms.
- Mounts in the air play pitch up when the pitch is over 40 degrees up, pitch down when over 10
  degrees down.

### Named transitions

A machine can hold a clip for "from this state to that one", with a name. The names are a table
in the program (`0x1425db898`), and only six exist:

| Name | When |
|---|---|
| Land | landing after a fall of 32 to 400 inches |
| Land Hard | landing after a fall of 400 inches or more. A machine without one uses "Land" |
| Lightweight | the last state is less than 2 seconds old and no other name is set |
| Turn 180 | a quick turn backward |
| Turn 90 Left, Turn 90 Right | a quick turn to that side |

400 is a content value (type 150, `ZnY31.E0rRG`). No landing plays in water, while gliding, or
under 32 inches. When a machine has no clip under the name, the unnamed transition plays.

OPEN: who sends the quick turn. It comes as a call with a direction. Watching a mount turn in the
game would show it.

## 2. The parameters of the blend trees

A tree does not see the parameter's value but its **share of the range**: (value - low) / (top -
low), kept between 0 and 1. So a limit of 50 on "speed forward" means half of *that mount's* top
speed. The top values come from the mount's movement settings.

`2a`, `37` and so on are the numbers in the file, in base 16.

| Number | Meaning | Top of the range |
|---|---|---|
| 00 | speed over the ground | 02 |
| 01 | speed the keys ask for | 02 |
| 02 | top speed, all directions | setting |
| 03, 04, 06, 08, 09 | speeding up now: all, forward, back, left, right (inches/s per s) | 02's kin: 05, 07, 0a |
| 05, 07, 0a | how fast it can speed up: forward, back, sideways | setting |
| 10 | Air Friction Multiplier: how strong friction is in the air. We had "braking on its own": WRONG. A mount brakes by 36 (stopping force) and friction | setting |
| 11, 12, 13 | turning now: any way, left, right (degrees a second) | 14 |
| 14 | top turning speed (120 is the most common, up to 360) | setting |
| 15, 16 | nose going up, going down (degrees a second) | 14 |
| 19, 1a | body pitched up, down (degrees) | 1b, 1c |
| 1b, 1c | most pitch up, down (80 is the most common) | setting |
| 1d, 1e | slope asked for, up, down (degrees), only when pitch control is on | setting |
| 1f, 20 | slope along the way it goes, up, down (degrees). No tree uses them, but movement modifiers do | setting |
| 22, 26, 27, 28, 29 | top speed: forward, back, sideways, up, down | setting |
| 2a, 2b | speed forward, back | 22, 26 |
| 2c, 2d, 2e | speed sideways: any side, left, right | 27 |
| 2f, 30, 31 | speed up or down, up, down | 28, 29 |
| 32, 33, 34, 35 | speed the keys ask for: forward, back, left, right | 22, 26, 27, 27 |
| 37, 38, 39, 3a | key held: forward, back, left, right | 1 |
| 3b | how many of these four are held | |
| 3c, 3d, 3e | key held: turn left, turn right, any turn | 1 |
| 3f to 46 | the same eight again, from the raw keys (PROVEN by their names) | 1 |
| 47 | Terminal Velocity: the fastest fall (1024 is the most common). We had "gravity": WRONG | setting |
| 48 | gravity (1300 is the most common) | setting |
| 49, 4a | share of gravity along the ground, and across it. We had "up and down": WRONG | setting |
| 4b | Enable Pitch Control: the pitch follows the camera (over 0.5 = yes). We had "flies freely": WRONG, but 11 settings have it, all for flying or diving | setting |
| 4e | hover height | setting |
| 4d | hover height now | setting |
| 4f | Hover Spring Height Limit: over this height the spring lets go. We had "most height": WRONG | setting |
| 5d | walk is switched on (1 = walking, 0 = running) | 1 |
| 6d | angle between the way it looks and the way it goes (degrees) | |
| 77 | speed up (+) or down (-) | |
| 78 to 7b | four energies of the mount (PROVEN by their names) | |
| 7d | Z Position: the place up or down, less one height of the map. LIKELY (90 %) the water's surface, and more means deeper | |

The trees use only these: 00, 11, 12, 13, 19, 1a, 2a to 2e, 30 to 33, 37 to 3a, 3d, 3e, 47, 48, 4b,
4e and 5d. Each of them is proven. The numbers not in the table are
used by no tree. All 135 have a name now: [gw2-movement-numbers.md](gw2-movement-numbers.md), section 6.

How the sides and the meaning of 5d were checked: the trees themselves. This is what they play:

| Test | No | Yes |
|---|---|---|
| 12 against 13 (24 trees) | `ummleansptla` (left) | `ummleansptra` (right) |
| 2e against 2d (6) | `ummlean l` | `ummlean r` |
| 19 against 1a (3) | `ummterrainb`, `ummrunup f` | `ummterrainf`, `ummrundownf` |
| 5d over 50 % (4) | `ummrun f`, `ummsprint f` | `ummwalk f` |
| 3d over 0 (5) | `ummturn l` | `ummturn r` |
| 39 against 3a (5) | `ummstrfgldla` | `ummstrfgldra` |
| 38 over 0 (6) | `umtidlerunf` | `umtidlewlkb` |

Note: a step with two parameters (kind 15) plays the first child when the **first** parameter is
the larger one. So moving to the right (2e) plays the lean to the **left**, and moving to the left
plays the lean to the right. All eight trees agree: six name 2e first with the left clip, two name
2d first with the right clip. LIKELY (85 %) on purpose: the body hangs behind the way it moves. That
2d is left is sure from other steps (`ummstrfgldla`). A look at a leaning mount settles it.

### Where the ranges are stored

PROVEN. The program copies them out of the settings object (type 305) from `0x14143b324` on. All
64 objects give sensible values at these places (floats, from the object's start):

| Place | Parameter | Place | Parameter |
|---|---|---|---|
| +0x28 | 02 top speed | +0x6c | 28 up |
| +0x30 | 22 forward | +0x74 | 29 down |
| +0x38 | 05 speeding up, forward | +0x88 | 14 turning |
| +0x44 | 26 back | +0xf8 | 1b pitch up |
| +0x4c | 07 speeding up, back | +0x104 | 1c pitch down |
| +0x58 | 27 sideways | +0x140 | 10 air friction multiplier (not braking) |
| +0x60 | 0a speeding up, sideways | | |

The full table, with the lowest and highest of each value, is in
[gw2-movement-numbers.md](gw2-movement-numbers.md), section 5.

**Which settings a mount has** (PROVEN, by the pointers in the content): the mount skin (type 302)
names its model (a file slot at +64) and its mount (298). The mount names a set of settings (304).
The pointer at +0x28 of the set is the plain one; more follow in a list (pointer at +0x48,
count at +0x50), 0x28 bytes each: conditions, settings, modifiers. The first one whose conditions are true wins.
The raptor (model file 1749836) gets forward 600, back 180, sideways 100, turning 160. Some skins
lead to a mount without a set. The viewer then takes the values of another skin with the same
animation machine, and says so.

## 3. The blend steps

| Kind | Uses | What it does |
|---|---|---|
| 0 | 462 | plays a clip |
| 1 | 437 | plays a clip a random number of times (least and most are stored) |
| 2 | 3 | plays a clip of a second list, by an alias |
| 4 | 244 | plays both children together |
| 6, 7 | 39, 1 | picks one child by chance, by weight; a child can rest for a set time first. 7 does not pick again |
| 8 | 7 | mixes two children by the parameter, between a low and a high percent, with both clips kept in step |
| 10 | 129 | on start: child B when the parameter is over the limit, else A. Then it stays |
| 11 | 11 | the child's strength is the parameter |
| 12 | 189 | as 10, but tested all the time; swaps with a blend time |
| 13 | 4 | three children (left, middle, right): first when parameter one is over the limit, last when parameter two is, else the middle one; goes one child at a time |
| 15 | 44 | two parameters, the larger one plays its child, as strong as the parameter; fades to nothing before it swaps sides |
| 16, 17 | 61, 7 | child B while a movement modifier is on; 17 tests on start only |
| 18 | 11 | fades its child in and out |
| 19 | 227 | plays nothing: tilts the body to the ground, within the stored angles |
| 20 | 106 | ends the tree when a parameter is =, >, >=, < or <= a percent, after a least time, with a fade-out |
| 21 | 36 | plays nothing |
| 22 | 2 | as 12 with four children: off, on, the clip from on to off, the clip from off to on. Example: `ummrun f`, `ummsprint f`, `umtsprintrun`, `umtrunsprint` |
| 23 | 6 | as 22, on a movement modifier |
| 25, 26 | 8, 4 | as 16 and 23, on a skill |

Percents are stored as 0 to 100, times in ms.

**A real tree, run by hand.** `T0xy2.Rnqiz`, the landing of a mount (23 steps):

| Input | Clip that comes out |
|---|---|
| no key | `ummlandb s` (land, standing) |
| forward held | `ummlandb fs` (land, running on) |
| forward held, walk on | `ummlandwlk` |
| back held | `ummland bs` |

The same tree ends the standing landing after 300 ms as soon as forward is held. That is why a
mount runs off at once when the key is down.

## 4. Which clip plays

1. The name in the machine has empty letters. Place 0 gets the weapon stance. In skills, place 1
   gets `g` (ground) or `w` (water). No other place is ever filled.
2. The game looks for that exact name: the empty letters count, so `gamjump` is not
   `gamjump   f`. It asks the banks named by the caller first, then every
   bank of the model, in order.
3. Not there? It takes the names the `fall` list gives for it, **in the order of the list**, and
   looks for each one in the same way. The first hit plays.
4. Nothing? The state plays no clip.

The game never tries "the same clip of another weapon" on its own: that is what the `fall` list is
for. We guessed there ("unarmed, then any"). The viewer and the Unity export now follow the list
first, with one function (`match_clip`).

How much that changed, on the human female (each stance with each name its machine asks for in a
state, without the mount states): 345 names have a stand-in in the list. In 93 of them our guess was
another clip than the game's: running with stance `c` played `ugmrun f`, the game plays `wgmrun f`.
In 252 it was the same one. For 389 more the list gives nothing. The game plays no clip there; we
still show our guess, so that you see something. The export marks each guess
([gw2-anim-blend-trees.md](gw2-anim-blend-trees.md), "Stand-ins in the export").

Two mistakes of ours went with it (2026-12-29):

- **Longer names.** We took the first clip that has all the letters asked for, so the unarmed jump
  `uamjump` played `uamjump   f`, the jump forward, although `uamjump` is there. Now the clip of
  exactly the name comes first.
- **Names in parts.** `wamfall` is stored as `wamfall04` (start) and `wamfall08` (loop). The bank has
  a record that joins them under the plain name (`compoundAnimations`): for five player races, all but
  2 of the 219 to 249 names that exist only in parts have one. So such a name counts as there, also
  when the list names it. The viewer skipped those stand-ins.

Avatars that were exported before keep their old clips until they are exported again.

- Blend times of a machine are seconds. A blend time under 0 on a tree means the tree's own.
- `SetAnimationOptions` changes the next clip only; `SetRotation` too.
- Flag 8 of a clip: start at the place the old clip had reached. Flag 1 of `SetAnimationOptions`
  asks the same for the next clip.
- An **additive** clip (`isAdditive`) holds a change to a pose: the turn is multiplied on the right
  of the bone's own turn (`q' = q * dq`), the shift is turned by the bone's own turn first. Checked
  on the raptor's lean clips: with this order the unmoved bones stay within 0.1 of a unit, with the
  other order they are off by more than 50.
- A name can stand for three clips in a row (`compoundAnimations`: start, loop, end). `ummfall` and
  `uamfall` are such names: the bank has no curves under them, only under the parts.

## 5. Sequences (`seqn`)

A sequence is a **skill's animation**. A skill (type 64) names the sequence and the variant; the
game says so itself: "GetSkillAbilityAnimationData could not find animation with token '%s'
variant '%s'".

- Step type 0 is an action, 1 a move. The program knows no other type.
- **Speed**: while a step runs, the clip plays at the step's speed (times the attack speed of the
  character, so Quickness makes it faster). `0x141154e00`.
- Flag 16 starts and flag 32 ends the part that **repeats** (a charged or channelled skill).
  Both are on 2,184 steps, the same number.
- Triggers are ms from the start, divided by the attack speed.
- Trigger 0 is the end of the cast: what comes after is the part you can cancel. At most one per
  variant (2,960 of 2,960).
- Triggers 3, 4 and 5 go through one path, with a "this was the last one" mark, and they carry
  nearly all the hit flags: LIKELY the hits, in three kinds.

**Count on the human female (file 29193):** 1,540 variants have a step speed other than 1 and a
clip of the same name. Time x speed is the clip's length (within 50 ms) for 772 of them; time alone
for 103. So the marks of a sequence must be moved by the speed to sit right on the clip. Our
viewer placed them by time alone; that was wrong and is fixed. The rest are variants that use only
a part of the clip.

### Skill speed

**Quickness is 1.5, Slow is 0.67.** The program does not hold the number: the server sends each
character's attack speed (character +0x250; `0x1411ef7e9`, `0x1411f3730`; read by `0x1411e9a00`).
The content database does. Quickness (skill 1187) has one modifier: attribute 120, 33.3333. Slow
(26766) has -50 on the same attribute. ArenaNet's own table for a cast of 10 s
([notes of 2016-04-19](https://wiki.guildwars2.com/wiki/Game_updates/2016-04-19)):

| | Time given | 10 s x (1 - value / 100) |
|---|---|---|
| Quickness | 6.66 s | 6.667 s |
| Slow | 15 s | 15 s |
| both | 11.66 s | 11.667 s |

So the time is cut by a third, and the speed is 1 / (2/3) = 1.5.

**Some skills ignore it.** Bit 0x10000 at +0x70 of a skill's ability part makes the getter give
1.0. 2,765 of the 30,991 abilities with an animation have it. The sequence does not say so, so the
viewer cannot tell.

**The clip.** Each step sets the clip's rate to step speed x attack speed (`0x141154e00`,
`0x141134560`). The program adds up step time x step speed to place marks on the clip
(`0x141134310`), as our viewer does.

**Triggers.** A step owns the triggers from its start up to its end; one right on the border
belongs to the next step (`0x1412ab860`). The program starts that list again with each step
(`0x141296df0`), so a trigger in the repeat fires on **every pass**.

**The repeat.** The server says which step runs next (`0x141298ac0`), so it also decides how often
the part repeats. A skill with a repeat starts its clip held:

- A clip in three parts (start, loop, end) plays the start, then the loop part over and over. When
  the first step after the repeat starts, it goes to the end part **at once** (`0x140d55c50`).
  The file has no clip of the whole name: the bank's `compoundAnimations` lists the three. Our
  viewer looked for a whole one and said "no clip named ..."; that was wrong and is fixed.
- A clip without parts starts again at its end while it is held. After that it runs to its end and
  stops (`0x140d549d0`).
- Between two passes the clip is **not** set back. It just runs on.

**Count on the human female (file 29193):** 8,864 variants. 2,182 repeat a part; 1,282 of those
have a clip, 1,128 of them one in three parts. 1,630 have a move step. None has a step of speed 0.

**Still a guess:** the player lets go at the end of a pass. The server decides that, so the program
does not show it.

## 6. Clip properties

The five value types, as the program names them: 0 `bool`, 1 `float`, 2 `token64`, 3 `int`,
4 `string`.

| Name | Type | What it does |
|---|---|---|
| `aimikpreset` | token64 | picks an aiming setup of the `cnfg` list |
| `footik` | bool | feet reach for the ground, on or off |
| `footikee1..4` | token64 | the ankle bone of each foot; without it `anklel`, `ankler` |
| `footikax1..4` | token64 | no bone name: the axis the knee hinges on, `xplus` to `zminus` (corrected 2026-12-30, [gw2-engine-legs-and-collision.md](gw2-engine-legs-and-collision.md) 2.2) |
| `ikchaingroup` | token64 | picks a bone chain group of `cnfg` |
| `ikenabled` | bool | bone reaching on or off |
| `ikspinec` | bool | spine follows; its bones are `ikspinec1..3` |
| `torient` | bool | the body tilts with the ground |
| `torientfw`, `torientbk`, `torientsd` | float | the most tilt forward, back, sideways, in degrees |
| `animcustlod`, `animlodtol`, `lodpercent1..2` | bool, float, float | how much detail far clips keep |

Read at `0x140d3a520` and `0x140d3abb0`. A clip's property wins over the one of
the rig's own model file (chunk `PRPS`, corrected 2026-12-30).

## 7. Emotes

`StartOffset` is ms: the clip starts there. 43 of 1,484 timings have one, nearly all 200 to 800 ms: for
example waving and shrugging, on every player race. Our viewer played those from the very start; it now
starts them where the game does. With no timing for a model the blends are 0.25 s. An
emote with no set time holds until something ends it.

## The owner can settle these

| Question | What to do in the game |
|---|---|
| Do trigger 3, 4 and 5 fall on the hits? | cast a slow attack on a target golem and compare the hit with the mark in our viewer |
| Which way does a mount lean when it goes sideways (2e / 2d)? | strafe left on a mount and look |
| What sends "Turn 180"? | on a mount, run, then press back once |

## How it was read

The state names are a table of 197 names at `0x1425db270`. Parameters are records of 0x48 bytes
from +0x28 of the mover: low +0, top +4, value +8. The builder of the trees resolves a child
through a pointer to a pointer. The scripts are not kept; every address above is enough to
repeat a step with any disassembler.
