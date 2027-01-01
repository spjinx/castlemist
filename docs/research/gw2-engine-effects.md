---
id: gw2-engine-effects
type: research
title: "How the game plays effects and shots"
topics:
  - professions-skills
  - visual-effects
  - particles
confidence: medium
validation: partially-validated
provenance:
  - "Gw2-64.exe of 2026-12-20, 43,203,976 bytes, read as a file on 2026-12-30: never run, never changed"
  - "Content packs of the same build: 46,623 effect objects and all skills"
  - "12 arcdps fight logs: 72 shots of 6 skills, for speed, path type and end time"
implementation: []
samples:
  - "skill 9089 Zealot's Fire: ground path, named speed 1200, starts at the torch"
  - "skill 9081 Whirling Wrath: seven shots per cast, speed 900, starts at the greatsword"
  - "skill 9147 Binding Blade: straight path, speed 900, starts at the right hand"
  - "skill 5491 Fireball: starts at the left hand, no speed in the data"
name: gw2-engine-effects
description: "What the effect player does with an effect object, the full rule of a shot (start point, path, speed, end, hit), and a recipe with numbers for a skill preview"
---

# How the game plays effects and shots

Addresses are for the program file named above (base 0x140000000). Function labels are ours.
Lengths are game units (inches). In the game's own agent space **z grows downward**.

Verdicts: PROVEN (read in the program and seen in the data or a log), READ (read in the program only),
LIKELY (with a chance), OPEN.

## In short

- An effect is one of 12 kinds: model, sound, group, beam, streak, ground picture, material change, shake
  and so on. Each has its own data, and we can now read nearly all of it.
- A skill's entry says **when** (+28), **where** (+24, +16) and, for beams, **to whom** (+8). Castlemist
  does not read these yet.
- A shot's start point is in the file. Its path and speed come from the server; some skills name them,
  and fight logs show them.
- A group of kind 11 has one list for friends and one for foes. Castlemist mixes them.
- The game leaves effects out when there are too many in one place, and by flags and options.

## What a skill preview needs from here

A recipe for one caster, one dummy and the shots between them. Follow the steps in order.

### 1. Pick the effects

A skill has a list of effect entries, 32 bytes each: effect at +0, place mode +24, **moment at +28**,
point on the body at +16 (a 5-bit name), end of a beam at +8.

| Moment (+28) | What it is | Entries |
| --- | --- | ---: |
| 0x2000 | the shot itself while it flies | 11,084 |
| 0x100 | on the target, normal hit | 8,660 |
| 0x200 | on the target, critical hit | 8,584 |
| 0x400 | on the attacker, when it hits | 2,710 |
| 0x4000 | where a shot hits the world | 677 |

**The weapon skin goes first.** A skin has the same kind of list (weapon part +0x28, count +0x30). If
it has an entry for the moment, it replaces the skill's entry. Skills with ability flag 0x200 (file +56)
keep their own; 168 skills with a shot do. READ, 0x14116fa10.

**No hit effect on the skill or the skin?** Then the game takes one by damage type (READ, table
0x1425db900). The skill's named value "Damage Type" holds the same number.

| Damage type | Model | Sound script |
| --- | --- | --- |
| 0 physical | 819396 | 819395 |
| 2 fire | 52719 | 52718 |
| 3 cold | 52744 | 52741 |
| 4 lightning | 52773 | 52770 |
| all others | 52823 | none |

The normal and the critical hit have their own effect object, but both use the same model and sound here.

A preview should show the normal hit. The Skill preview has a switch for the critical one since 2026-12-30: then only the
entries with 0x200 play, and a skill without one gets the hit of its damage type, as the table above. It is there only when
the two differ. Earthshaker adds model 216430 to its critical hit, Maul 218548.

**The size of an effect** is one rule in three places since 2026-12-30 (`skillfx/effect_size.h`): the preview, the effect list
of the Particle Browser and the skill effect export. Its own size x the middle of its random range, held between its two
limits (0.001 and 100 where it names none); on a body that x the body's size, held between the same limits, unless flag 0x10
or a streak; with flag 0x2 x (distance / 350), 0.5 to 2. The export writes the middle, the least and the most.

### 2. Find the start point

Ability part **+0x78** points to {point name, model number}. 7,887 skills have it. PROVEN.

| Number | The point is on | Skills |
| ---: | --- | ---: |
| 0 | the body model | 6,029 |
| 1 | the main-hand weapon | 1,706 |
| 2 | the off-hand weapon | 125 |
| 3 | the mount or carried object | 15 |
| 4 | unknown; use the body | 12 |

The most used points are `righthand` (1,548) and `lefthand` (1,346) on the body, and `fxtip` on the
main-hand weapon (1,535).

If the model has no such point, or the skill names none: use the caster's position, raised by half its
height times its scale. A turret or other object uses its point `launchpoint`. READ, 0x14116f200.

### 3. When the shot leaves

The server decides; the file does not say it. LIKELY (85 %): at the hit marks 3, 4 and 5 of the skill's
animation sequence, divided by the attack speed. Zealot's Fire has its mark at 633 ms and its shot left
634 ms after the cast began.

- One mark: one shot at that mark. No mark: use 45 % of the clip as a stand-in (our guess).
- Several shots per cast have a named count ("Num Missiles", "Missile Count") and gap
  ("TimeBetweenLaunches") on some skills. Whirling Wrath sends seven, about 150 to 250 ms apart.
- Read the start point **at that moment** from the posed skeleton. The shot does not follow the hand.

### 4. The path

The path type is a number the server sends. Some skills name it ("MissileType"): of 157 named ones, 106
say 1, 37 say 4, 8 say 32 and 6 say 2.

| Type | Path | How it moves |
| ---: | --- | --- |
| 1 | arc | level speed stays the same; falls at 385.8 units/s² |
| 4 | straight line | full speed in 3D |
| 2 | along the ground, 39 above it | level speed stays the same |
| 8 | along the ground, 24 above it | same |
| 32 | along the ground, 57.5 above it | same |
| 16 | circle round the caster, 45 above | radius given, or the distance to the target |
| 64 | the same circle, but it moves to the target's height | |

With start S, aim A, speed v, level distance d, and heights measured **upward**:

- **Arc:** T = d / v. Position at t: S + (A − S)·t/T on the level; height = Sz + (Az − Sz)·t/T +
  192.9·t·(T − t). A level shot rises 48.2·T² at its top: 21 units for 600 units at speed 900.
- **Straight:** T = 3D distance / v; S + (A − S)·t/T.
- **Ground:** as straight on the level; height = ground under the shot + 39 (24, 57.5). It also stays
  that far above water. On a flat preview floor this is a level line; the jump from the hand to 39 comes
  in the first 0.12 s.
- **Circle:** angle speed = v / radius.

PROVEN by the logs: Whirling Wrath (type 2, speed 900) needs 666 to 686 ms for 600 units.

**Type not known?** Use the arc. It is the most named one, and a fast shot looks almost straight.

### 5. The speed

Look for a named value called Velocity, Missile Velocity, Missile Speed, Projectile Velocity, Projectile
Speed or Speed. 2,814 of the 11,057 skills with a shot have one between 50 and 6,000. Zealot's Fire
names 1200, and the logs show 1200. PROVEN for that skill.

**Not named?** Then only the server knows. Use these middle values and mark the result as an estimate:

| Start point | Middle | Half of the skills lie in |
| --- | ---: | --- |
| main-hand weapon | 1500 | 900 to 2000 |
| off-hand weapon | 1800 | 800 to 2000 |
| body | 800 | 600 to 1200 |
| none | 700 | 400 to 1000 |

### 6. The aim, and when it arrives

- Aim at about **80 % of the dummy's height**. The game takes the target's place and moves it by
  height × (0.8 − 0.5). Nine skills name another point on the target (ability +0x1D0). The numbers are
  READ (0x141423020); that the place it starts from is the middle of the body is LIKELY (80 %).
- With a target the server ends the shot. In the logs that is **45 to 95 units before the target's
  centre**, which is its body radius. For a dummy as big as a player use 45.
- Shot with no target: it flies to the point on the ground and ends there.
- **Moving target:** the game works out once where the target will be when the shot gets there (at most
  10 s ahead), and flies there. It does not turn on the way.
- **Homing** (flag 2): it turns to the target at each step, until one step before it.

### 7. Draw the shot

- Play the 0x2000 effect at scale 1, without an end time, from launch to arrival.
- Turn it each frame: the model's **−Y axis points along the flight**, its up side stays up. The player
  adds no spin. A spinning axe has the spin in its own clip. READ, 0x1411245d0.
- On arrival stop it. The model fades out over **0.5 s** where it stands; it does not vanish. Kind 6
  only.
- At the same time play the 0x100 effect on the dummy (step 1), and 0x400 on the caster.
- If the shot meets the ground or a wall: play 0x4000 there, turned along the flight.
- 87 shot effects are fixed to a point called `projectile`; most name no point.

### 8. Beams

A beam is effect kind 4: one model stretched between two places.

- The skill's entry says at **+8 where the beam ends**: 1 the caster's own body, 2 the target. PROVEN:
  of the skills' beam entries, 517 say 2 and 43 say 1.
- The beam starts at the caster's point named in its data +0x10 (`aura` 162 times, `fxtip` 40).
- Its data has a list, one row for each particle system of the model (by name: `mainsystem`, `fillsys`,
  `coresys` ...). A row holds pairs {point on the character at the far end, node in the beam model}, for
  example `aura` and `nodetarget`. Each frame the node is put on that point.
- A point that the character does not have becomes its `root`.
- When the character at the far end goes, the beam stops.

Test with Solar Beam 31710, Spatial Surge 10219 or Arc Lightning 5526.

### Examples to test with

| Skill | Start | Path | Speed | 900 units take |
| --- | --- | --- | ---: | ---: |
| 9089 Zealot's Fire | off-hand `fxtip` | 2, ground | 1200 (named) | 0.75 s |
| 9081 Whirling Wrath | main hand `fxtip` | 2, ground | 900 (log) | 1.0 s |
| 9147 Binding Blade | body `righthand` | 4, straight | 900 (log) | 1.0 s |
| 5491 Fireball | body `lefthand` | not known: arc | not known: 800 | 1.1 s |

## How much was read

| Part | Functions | Read |
| --- | ---: | ---: |
| Effect player: the ten source files of the client's effect folder | 206 | 206 |
| Effect player: small helpers in the same place that name no file | 78 | 78 |
| Shots: the shot objects, their motion, their messages, the character's side of a shot | 71 | 71 |
| Next to them: outline and ring of the selected character, reticle | 15 | 15 |
| Aiming circle on the ground (another area) | 55 | the main ones; 4 long ones only in part |

Not read: the engine's decal grid, the build-placement reticle (8), the settings screen.

## The effect object (type 183)

46,623 objects. They all have the same head; a second part depends on the kind.

| Place | What | Verdict |
| --- | --- | --- |
| +0x28 | kind | PROVEN |
| +0x30 | the kind's own data | PROVEN |
| +0x38 | flags, next table | see there |
| +0x3c | cost for the effect limiter. Middle 3, highest 20 | PROVEN |
| +0x40, +0x44 | smallest and largest size. 992 objects set them; 0 means 0.001 and 100 | READ |
| +0x48 | stand-in: another effect to play instead | READ |
| +0x50 | target mode: 0 on 41,422, 1 on 4,997, 2 on 204 | OPEN |
| +0x58 | 1: may be swapped through a table (125 objects) | READ |

| Kind | Objects | What it is |
| ---: | ---: | --- |
| 6 | 30,849 | a model |
| 0 | 6,213 | a sound |
| 1 | 5,420 | a group: all children start together |
| 5 | 2,290 | a change of the character's own materials |
| 11 | 939 | a group with one list for friends and one for foes |
| 4 | 428 | a beam |
| 10 | 155 | a streak behind a weapon |
| 8 | 129 | camera shake |
| 9 | 75 | camera push (a spring) |
| 7 | 65 | full-screen effect |
| 3 | 33 | a repeater: starts its child again and again |
| 2 | 27 | a picture on the ground (decal) |

### The flags

| Flag | Objects | What the game does | Verdict |
| --- | ---: | --- | --- |
| 0x1 | 759 | not started when user option 0x25 is on | READ; option's name OPEN |
| 0x2 | 2,007 | stays where it started; does not follow | READ |
| 0x10 | 23 | draws a flat picture of the target into itself; ignores the target's size | READ |
| 0x20 | 8,338 | the limiter may make it simpler, never drop it | READ |
| 0x80 | 11 | the flash on a character that is hit (1,366 skill entries). Not on characters that fail a check | READ; the check OPEN |
| 0x100, 0x200, 0x400 | 1,523 / 1,583 / 97 | with graphics setting 4 on: stand-in or nothing when it comes from others. 0x100 in competitive maps, 0x400 one kind of relation, 0x200 the rest | READ; setting 4 is "Effect LOD": LIKELY 85 % |
| 0x800 | 410 | only the player who made it sees it | READ; fits: Deadeye's Mark 43390 and Necromancer skills such as Gorge 71871 |
| 0x2000 | 685 | does not turn with the owner | READ; fits: Symbol of Luminance 73132 and Warrior shouts |
| 0x4000 | 74 (48 models, 26 groups) | plays the clips its owner plays, by name: some legendary weapons and gliders ([gw2-engine-model-parts](gw2-engine-model-parts.md), chapter 4) | PROVEN |
| 0x8000 | 5,240 | runs in real time, also when the owner's clip runs faster | READ |
| 0x10000 | 17 | the "ally effects" filter does not touch it | READ |
| 0x4, 0x8, 0x40, 0x1000 | 2,468 / 166 / 1,076 / 12 | not found out | OPEN |

## When an effect is not shown

The game checks these in this order each time it starts an effect (0x141358e20):

1. Stand-in for effects of others (flags 0x100, 0x200, 0x400).
2. Swap tables: a skin or an event may replace one effect by another.
3. Flag 0x800: somebody else's private effect.
4. Flag 0x1 and option 0x25.
5. Flag 0x80 and the check on the character.
6. **Ally effects filter.** It has four steps, 0 to 3: all shown, two steps that keep the own group, all
   hidden. It only touches other friendly players, not creatures and objects.
7. Camera shake and push are skipped when option 0x49 is on (LIKELY 90 %: "disable camera shake"),
   unless the source is not a player.

A sound effect has its own limit: farther away than its distance (30, 40 or 60 metres) it does not start.

**Far or many effects: the limiter** (0x141369440, 0x141369cb0). It works only for models, beams and
streaks. READ; the numbers are from the start-up code.

- The world is cut into cells of 900 units. In each cell the costs (+0x3c) are added up, the most
  important effects first.
- The allowed sums are **20, 50 and 100**. They get smaller with distance: full up to 1,250 units, a tenth
  from 3,000 units.
- Over 20: simpler (level 1). Over 50: simpler still (level 2). Over 100: gone (level 3).
- The player's own effects never go past level 1. Those of the group and the target stop at level 2, and
  so does cost 0. Important creatures are never limited.

For a viewer with one character none of this matters. For a map with many characters it is the rule.

## The life of an effect

**Start.** An effect gets a place, an owner or none, a second character for beams, a time in ms (−1: no
end), a size and a playing speed. Kinds 2, 5, 6, 8 have a delay of their own.

**Length.** A time that was given wins, multiplied by the speed. With none, the model's clip decides: when
the clip ends the effect ends. The particles that are in the air then finish their life.

**Loops.** The clip decides. A looping clip runs until somebody stops the effect. Buffs do that.

**Stop.** Two ways, both READ (0x141365e70 and its neighbours):

- *Normal:* the clip goes to its end part. Without one the present loop plays to its end. Then the game
  waits as long as the longest particle lives.
- *At once:* the model fades out over 0.5 s.

**The owner turns.** Entries on the body turn with it. Flag 0x2000 stops that, and so do place modes 8,
0x10, 0x40, 0x80 and 0x100.

**The owner's model goes away** (dead and removed, or out of sight): its effects stop. Those that have let
go before stay to their end.

**Letting go.** 269 model effects have a time (+0x30) after which they stay where they are.

**The owner dies, or its clip is stopped.** The effect player has no rule for either. The character's
side must tell it to stop, and which effects it stops is not covered here.

## Place, turn and size

A skill's entry has the **place mode at +24**. Older notes read it as a bit for "when"; the moment is at
+28.

| Mode | Entries | Turns with the owner | Grows with the owner |
| ---: | ---: | --- | --- |
| 1 | 46,476 | yes | yes |
| 2 | 629 | turns with it, but does not go along (LIKELY 70 %) | yes |
| 4 | 4,042 | yes | no |
| 8 | 9,120 | no; not tied to the owner at all, put down once | no |
| 0x10 | 1,015 | no | yes |
| 0x40 | 1,167 | no | yes |
| 0x80 | 1,926 | no | yes |
| 0x100 | 118 | no | no |

"Owner" is the character the entry plays on; for a hit that is the target. READ in 0x14113a590,
0x141140fc0 and 0x14113bd80. What sets 0x10, 0x40 and 0x80
apart: the direction (own, the line to the other one, the slope). The full table is in
[gw2-engine-character-effects.md](gw2-engine-character-effects.md), part 3.

All modes but 2 and 8 go along with their point, also those that do not turn (0x10, 0x40, 0x80, 0x100, 0x200).

**Point.** The effect's own point (+0x00 of kind 6) is where it sits. The point named by the entry (+16) is only for
the far end, on the body that +8 chooses; with +8 = 0 it does nothing. (Corrected 2026-12-30: we had let +16 win.
161 effects of the player skills have such a name without a body.) No name: the owner's place. A point the model does
not have becomes `root`.

**Size** = size given × size in the effect × random size × the owner's `masterscale`, kept between the
smallest and largest size (+0x40, +0x44). `masterscale` is a value in the owner's model, so a Norn's effects are
larger than an Asura's. The skill does not scale the effect; for areas the server sends the size.
The effect's own size and the owner's are each kept between the limits, then multiplied. Effect flag 0x10: the owner's
size does not count. Model flag 0x2: also × the distance to the camera / 350, between 0.5 and 2. The offset is added
after the size, in plain inches along the point's axes; an effect with flag 0x2 (put down once) does not use it.

`masterscale`, read from the rig files: human and sylvari 1, norn 1.5, charr 1.33, asura 0.75.

**Colour.** The effect gets the owner's dye colours and speed. The materials of the effect decide what
they do with them.

## The kinds, field by field

Places are inside the kind's data (+0x30). Castlemist's object places are 96 higher for kind 6.

### Model (6)

| Place | What | Objects that use it |
| --- | --- | ---: |
| +0 | point on the owner: `root` 11,036, `aura` 3,141, `projectile` 1,790, `righthand` 897; no name 6,230 | 24,619 |
| +8 | sound script | |
| +0x18 | the model | all |
| +0x20 | size | about 1,900 are not 1.0 |
| +0x28 | clip: `areas` 4,328, `castc` 3,280, `impacts` 2,934, `bufft` 2,790, `projectiles` 2,660 | |
| +0x30 | lets go of the owner after so many ms | 269 |
| +0x38, +0x3c | random size, from and to | |
| +0x40 | flags, below | |
| +0x44 | clip speed | about 2,400 are not 1 |
| +0x48 | delay in ms | 270 |
| +0x50, count +0x58 | other effects that start with it | 23 |
| +0x60 bit 0 | plays no sound script | 2,645 |
| +0x68 | the effect's own point that is put on the owner's point (default `arenaexport`) | |
| +0x78 | variant of the model, such as `ghost` | |
| +0x80 to +0x88 | offset. The first two numbers change their sign | 1,334 |

Flags at +0x40: 0x2 size by camera distance (distance / 350, between 0.5 and 2; 48 objects); 0x4 the clip starts at its
beginning even when the effect starts late (79); 0x8 stand on the ground, looked for up to +0x70 below
(334, mostly 200); 0x10 and 0x20 draw earlier or later than others (39, 106). 0x1 (822) and 0x40 (1,297)
are passed on to the drawing and the joining; what they change is OPEN.

### Beam (4)

+0x18 model, +0x20 clip, +0x10 start point, +0/+8 the list described in the preview chapter. The far end
can be a character's point, a fixed place, the mouse on the ground, or the place the player looks at
(2,000 units ahead when nothing is there, with limits on the angle). Skills have 580 beam entries.

Added 2026-12-30. The list at +0 has a row (24 bytes) for each of the model's bolt systems: pairs of a point on the far
body and a node of the bolt (16 bytes each), their count, the system's name. Each named node is put on its point
(0x140d413b0). Names count with their number (`system01`, `system02`), and the first one of a name is taken. A name the
model does not have does nothing. A point the far body does not have becomes its root (0x141367be0). **With +8 = 0 there is no far body**: the nodes stay where the beam's own
model has them (Wrathful Grasp 9193, Pull 9226). Player skills: 34 entries, 18 models.

**The joint `obstacle`.** Any effect with a model (beam, model, streak) and a far body also has this second way
(0x141364c20, 0x141367fc0): the model's own joint `obstacle` goes to the point the entry names at +16, with all that hangs
on it. The far body must have that point: there is no stand-in. Some beams reach over by this alone: the list of Ice Beam
73061 asks for `system01`, its model has `glosys` and `eyesys`, but the ends of its bolts hang on `obstacle`. Plasma Beam
43576, Split Surge 44241, Endless Night 63128 and Jade Laser Shot 67480 have the joint too. A model effect without it does
not show a far end in the game either. No mesh hangs on it in any player skill, only bolts and emitters.

**Materials that dissolve.** Many beams use AMAT 25666 for a bolt (Ice Beam too), 150 models of the player skills in all. Its
pixel shader takes the bolt's alpha as a threshold: with c its constant `step` (0.75 and 0.5 there), only what is brighter than
1 - alpha in the picture stays, over a soft edge of (1 - c) / c, and the color counts twice. Until 2026-12-31 we drew picture x
color, once. Now bolts and streaks follow the shader's own rule, as particles do: gw2-particle-system.md, amendment 2026-12-31.

**The strip of Ice Beam that looked empty.** Two of its bolts ask for the strip 0 to 0.25 of picture 1676191. That strip has no
alpha at all, but its colors hold a bright white band, the core of the beam. The shader writes light(rgb) where the alpha is 0
and blends One, InvSrcAlpha: the band is added to what is behind it and covers nothing. So the strip was right, and only our
"picture x alpha" made it empty. The strips are read the right way up: those with odd limits (0.2869 to 0.4574 of 757172, 0.3849
to 0.6111 of 1009460) lie just on their bright bands.

### Streak (10)

+0 name of the streak in the model, +8 model, +0x10 clip, +0x18/+0x20 one or two points on the weapon or
hand (`rgriphand` 48, `fxtip` 24). The band is pulled between those points as they move. READ.

Added 2026-12-30: that pull asks for a streak with exactly the name at +0. **None of the 51 models of the player skills
has one**, so the points at +0x18 do nothing there. The model hangs on the owner's root, with the owner's whole size (no
`masterscale`, no size of its own), and the streak runs between the model's own anchors. For a weapon's moment the owner
is the weapon. How a band is made: [gw2-particle-system.md](gw2-particle-system.md), "streaks in full".

### Sound (0)

| Place | What |
| --- | --- |
| +8 | longest time in seconds (0, 3, 4, 5, 6, 10) |
| +0x10 | sound script |
| +0x18, count +0x20 | list of triggers, 56 bytes each |
| +0x28 | 1: own script (4,490); 2: a sound shared by the group (895); 0: a trigger on the owner's running sound (828) |
| +0x2c | farthest distance in metres (30, 40, 60) |

The script can ask for: own player or not, race, sex, profession, creature type, skill slot, ground, weapon.

### Groups (1 and 11)

Kind 1 starts all its children at the same moment, usually two. Kind 11 has **two lists: +0 for friends,
+0x10 for foes**. That is how a circle is white for one side and red for the other. 156 have no friend
list and 98 no foe list: the other side sees nothing.

### Ground picture (2)

+0x10 to +0x18 size of the box (260 for example), +0x20 material, +0x28/+0x30 atlas, +0x38 delay ms, +0x40
life ms (1,500 to 15,000). It is dropped on the ground once and then lives by itself. Whether +0x10 is the whole width of
the box or half of it was not traced; we take the whole. Player skills have three (Tail Swipe 41575, Tail Lash 46386).
The material says how the picture mixes with the ground. All skills use two: 54485 multiplies the ground by twice the
picture (middle grey leaves it as it is, dark grey is a crack), 1676968 mixes by the picture's alpha.

### Repeater (3)

Every +0 ms (500, 2000 ...) it starts the child at +8, at a random place in a box (+0x10, +0x18, +0x20:
from and to on each axis), with a random turn.

### Material change (5)

| Place | What |
| --- | --- |
| +0, +8 | fade in and out, ms |
| +0x10, +0x18 | delay and length, ms |
| +0x20 bit 0 | weapons and other attached parts too |
| +0x24 | 0 add, 1 blend, 2 other material (1,952 of 2,290), 3 darken, 5 light on the rim, 6 see-through |
| +0x28, +0x30 | material, colour |
| +0x34 | when two want the same mesh, the higher number wins |
| +0x48, +0x50 | materials with lists of meshes that take part or stay out |
| +0x58, +0x5c | how much is **missing** at its begin and when it is all there. Strength = 1 - that |
| +0x60, +0x68 | colour over time |

Added 2026-12-30. The three ways that only change the lit colour: *add* puts colour x strength on top; *blend* lays the
colour over by alpha x strength; *darken* (3) is really times two: lit x 2 x (from a half to the colour, by the strength),
so white makes the body twice as bright. **The flash of a hit is that**: white, 50 ms, no fades; 110 player skills have it
and nearly no other glow. Way 2 (another material: Path of Gluttony 71791) is not drawn. That the colour's bytes lie as
blue, green, red, alpha is taken over from the other stored colours: LIKELY, all that matter here are white.

### Full screen (7), shake (8), push (9)

- **Full screen:** +0 in, +0x20 hold, +0x18 out, all ms; +8 and +0xc strengths that look like blur and glow
  (LIKELY 70 %); +0x28 fog with colours and distances. Only the player it belongs to sees it.
- **Full screen is not in any skill that is played.** All its uses are of boons and conditions while they are on (54).
- **Shake:** +4 radius (720, 5000), +8 peak, +0xc strength while it holds; +0x10 delay, +0x18 rise, +0x20 fall,
  +0x28 hold, +0x30 out, all ms. +0 bit 0: for everybody near, not only its owner.
- **Push:** +4/+8 direction, +0xc bit 0 random direction, bit 1 weaker with distance, +0x10 power, +0x14 radius,
  +0x18 speed.

### Picture in picture

23 effects show a flat picture of the character itself. The game draws the character into a corner of a
512 × 512 picture and hands it to the effect's texture `effecttarget`. Points in the effect's model tell
the size (`halfwidth`, `halfheight`), turn it to the camera (`effcamalign`) and hide the real character
(`effhidetrgt`). READ, 0x141364ec0 and 0x14136aa60.

## How effects start other effects

1. A group starts its children (6,359 groups).
2. A model starts up to a few companions (23 models).
3. A repeater starts its child again and again (33).
4. The server names an effect by number, with place, size and time (0x141359910).

An animation clip *inside* an effect does not start further effect objects; we saw no such call in the
player. A clip's particles start by its bone and value tracks, see the particle notes.

## The rule of a shot in full

The server sends five things: *make* (number, owner, skill, weapon skin, place), *launch*, *add or
remove an effect*, *it hit the world*, *remove*.

*Launch* holds the path type, the start time, the target, the point, the speed, flags, the start point and
sometimes a radius. **Only the start point is in the skill's own data.** Some skills also
name a speed or a path ("Velocity", "MissileType"). So for most shots path and speed can only come from a fight log.

| Flag | What it does |
| --- | --- |
| 0x2 | homing: turns to the target at each step |
| 0x40 | with path 4: stays level |
| 0x2000 | fine steps: 0.12 s instead of 0.48 s |
| 0x10000 | circles the other way round |
| 0x40000 | removes itself when it arrives |

- **Steps.** The game works out the path in steps: arc and straight 0.48 s, ground 0.12 s, circle 0.12 s
  or 45 degrees at most.
- **Ground paths** look for the ground from 0.7 step above to 1.42 steps below. They climb over obstacles
  and stay above water.
- **Start and aim nearly the same place** (less than 1 unit): the aim is moved by up to 2 units.
- **No target:** the shot ends after distance / speed, at most 600 s.
- **With its own start point** and a ground path, not homing: the client flies 1,000 units past the
  target along the server's line, until the server says stop (0x14141f400).
- **Other effects on a shot** can be tethers: a beam from the shot to its owner (0x14116fbf0).
- **Wind.** A shot pushes grass and leaves within 20 units; the strength is 5 × speed / 1500.
- **Other players' weapon skins** do not change their shots in competitive maps when standard models are on.
- **Spin.** None in the program.

Data: 11,057 skills have a shot effect. 9,868 of the effects are models, 1,157 groups. 635 skills name a world hit.
Of 65 skills that name their flags, 34 have homing.

**Logs.** Path type and speed of six skills as the server sent them: Whirling Wrath 2/900, Binding Blade 4/900,
Light Whirl Combo 1/900, Seed Turret 1/400, Shield of the Avenger 4/900, Zealot's Fire
2/1200. The last one also names its speed, and it is the same.

## Circles on the ground

**While aiming** (own player only). The numbers are in the skill's ability part:

| Place | What | Skills |
| --- | --- | ---: |
| +0x58 | **radius**. 240 is most common (965), then 120, 360, 180 | 4,831 |
| +0xa0, +0xa4 | nearest and farthest distance | 32,763 |
| +0x60, +0x68 | pictures of the ring, when not the usual ones | |
| +0xc8 | a model that shows the area instead of a ring | 79 |
| +0xd0 | flags: 0x2 a line from the caster, 0x4 no ring, 0x10 placing a building | |
| +0xd4 | which way the area points, 0 to 8 | |
| +0x140, +0x150 | other radius and distance for a profession | |

Checked: Meteor Shower 5501 has 360 and 1200, as in the game. The ring's colour changes when the place is
not allowed.

**After the cast** the circle is an ordinary effect, a model or a friend/foe group. The server gives its
size and time. The file does not hold the time; a log does (Castlemist already reads both).

**Under the selected character:** ring as wide as its body / 36, coloured by friend or foe, with an outline
on the model.

## Castlemist next to the game

| What | Game | Castlemist | Where |
| --- | --- | --- | --- |
| Friends and foes | shows one list of a kind-11 group | puts both lists together, so both circles would show | `src/skillfx/effects.cpp:50` |
| When | each entry has a moment | only the entry's field number is kept | `src/skillfx/effects.cpp:165`, `src/skillfx/export.cpp:172` |
| Where | entry's point, place mode, beam end | not read; only the effect's own point | `src/skillfx/effects.cpp:119` |
| Model effect | size, random size, speed, delay, let-go time, own point, offset, on the ground, companions | only point, clip, model and sound | `src/skillfx/effects.cpp:118` |
| Beam and streak | points at both ends | model only | `src/skillfx/effects.cpp:118` |
| Material, screen, shake, push, repeater, decal | played | listed by class, no numbers | `src/skillfx/effects.cpp:63` |
| Shots | fly | never fly. The log reader does not read a log's shot events | `include/castlemist/skillfx/evtc.h:49` |
| Skill sequence | clip with effects and shots | clip with sounds and triggers | `src/ui/shell_anim_skill.cpp:138` |
| Speed | flag 0x8000 effects stay in real time | one speed for all effects | `src/ui/shell_anim_skill.cpp:138` |
| Particle player | plays the effect's clip, which opens and closes its emitters | shows the rest pose; bursts fire once | `src/fxsim/sim.cpp:195` |
| End of an effect | end part of the clip, then the last particles | starts again after 0.5 s | `src/ui/particle_preview.cpp:1023` |
| Streaks | drawn as bands | counted and exported, never drawn | `src/fxsim/features.cpp:19`, `src/render/world_fx.h:14` |
| Aiming circle | radius, distance, own model | not shown | none |

What we do right: groups are opened down to the last child, points and clips of model effects are read at the
right place, area size and time come from the log.

## What Castlemist could show, best first

| # | What you would see | Example | Work |
| ---: | --- | --- | --- |
| 1 | **Each effect at its right moment and point**: cast, flight, hit, critical hit. The export and the effect list say so too | Whirling Wrath 9081 has nine: swing, seven shots, hits, shake | small |
| 2 | **Shots that fly** from hand or weapon to a dummy, with the right path, and a hit at the end | Whirling Wrath 9081, Zealot's Fire 9089 | medium |
| 3 | **Right size, speed, delay and offset** of each effect | Whirling Wrath 9081 (its main effect is twice as large as we show it), Arcane Wave 5638 (1.5 × as fast) | small |
| 4 | **A friend / foe switch.** Today both versions lie on top of each other | Shield of Absorption 9224 | small |
| 5 | **The circle on the ground** with true radius and range | Meteor Shower 5501 | small |
| 6 | **Beams** between caster and dummy | Solar Beam 31710, Spatial Surge 10219 | medium |
| 7 | **Glow and changed skin** on the character: the flash when it is hit, frozen, see-through | the hit of Blurred Frenzy 10334 or Rocket Kick 5983 | medium |
| 8 | **Weapon streaks**, the bands behind a blade | Flame Leap 5719, Burning Retreat 5680 | medium |
| 9 | **Real path and speed from fight logs** for skills that do not name them | any of your logs | medium |
| 10 | **Effects that end properly**: end part of the clip, last particles, 0.5 s fade | any buff | small |
| 11 | **Camera shake and push**, off at first | Whirling Wrath 9081, Gale 5562 | small |
| 12 | Decals, repeaters, screen effects, picture in picture | creature skills | medium, little to see: 148 objects |

Done in the Skill preview since 2026-12-30: 1 to 8, 10, 11, and the pictures on the ground of 12. The export and the old
effect list have the size, the speed, the delay and the measures of a decal too. Neither says the moment or the point yet.

Small: one reader or one switch. Medium: new drawing or a new view as well. Numbers 1, 3, 4 and 5 belong
together: one reader for the skill's entries and one for the model effect.

## The owner can settle these

Each needs the game running. None blocks the work above.

| Question | What to do | What it settles |
| --- | --- | --- |
| Does "Effect LOD" change other players' effects? | Stand by another player at an event. Switch the option and look for simpler or missing effects | flags 0x100 to 0x400 |
| When does a shot leave? | Record Fireball and an axe throw in slow motion, without quickness | the launch at the hit marks (now 85 %) |
| Where does a shot hit? | Shoot a large golem from the side. Does the shot fly at the chest or the head? | the 80 % of the height |

## Still open

| What | What would settle it | Work |
| --- | --- | --- |
| Name of user option 0x25 | read the settings screen's table | small |
| Flags 0x4, 0x8, 0x40, 0x1000 | read the character's side; compare effects with and without | medium |
| The check behind flag 0x80 | find the character function in slot 0x4c0 | small |
| Target mode +0x50 | the mode of 40 known skills against how they look | small |
| Place modes 0x10, 0x40, 0x80 and 2 | same, with the reader of the character's side | medium |
| Start point type 4 (12 skills) | the 12 skills' names and models | small |
| Beam end +8 on 1,726 plain model entries | follow the second character through the model effect | small |
| Model effect flags 0x1 and 0x40 | read the drawing side | small |
| Exact launch time | more logs, or the slow-motion test above | small |

## How it was read

The program file was read as a file with the function map of the same build. Numbers in the tables were
counted in the content packs with small scripts. Shots were compared with fight logs, without names of
players. Nothing was run.
