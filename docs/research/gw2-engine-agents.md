---
id: gw2-engine-agents
type: research
title: "Characters and creatures in the world: how they move, how many are shown, shadows, rings, names, picking (2026-12-30)"
topics:
  - animation
  - character-assembly
  - terrain-world
  - audio
confidence: high
validation: partially-validated
provenance:
  - "Static reading of the game program Gw2-64.exe of 2026-12-20 (never run, never changed): all 840 functions of Engine/Agent, 940 of Game/AgentView, and parts of the target picking, name plates, map completion and sound filters"
  - "Retail Gw2.dat of 2026-12-20: all objects of content types 45, 52, 67 and 146, nine stand-in models, two pictures, the sound filter file and all 21,201 sound scripts"
  - "Castlemist's own source, for the comparison"
implementation:
  - src/world/mover.cpp
  - src/world/map_walker.cpp
  - src/ripper/move_state.cpp
  - src/ui/map_window.cpp
  - src/extract/sound_code.cpp
  - src/world/path_follower.cpp
  - src/ripper/path_figure.cpp
  - src/ui/map_window_paths.cpp
samples:
  - fileId:533049
  - fileId:527140
  - fileId:157441
  - fileId:157438
  - fileId:968318
  - fileId:968305
  - fileId:1492469
---

# Characters and creatures in the world (2026-12-30)

The game calls everything that acts an **agent**: you, a wolf, a chest, a moving platform, a flying arrow.
This note says how an agent is kept, moved, shown and picked.

Lengths are game units (1 unit = 1 inch). z grows downwards. Numbers like `0x14116b110` are places in the program.
Names of parts are ours, unless they are in `code` letters and called the game's.
**PROVEN** = read in the program; "counted" = also checked in the game files. **LIKELY** = good signs, with how
sure. **OPEN** = not settled. A line without a mark is PROVEN. Nothing here was tried in the running game.

## In short

| Question | Answer |
|---|---|
| How often is a body moved? | 25 times a second, a step of 0.04 s. The picture goes smoothly between two steps |
| How does a creature turn? | at an even rate, the short way round, so that it is done at the time the server gives |
| How many characters are shown? | 30, 60, 100, 200 or 300, by an option. The nearest and most important first |
| What stands in for the others? | nine grey figures, one for each body group and armor weight. They are in the archive |
| How does a body appear? | it fades in, in about 0.4 s |
| What is under its feet? | far away, or with shadows low: a soft round spot. Near: a real shadow |
| What is the ring under a target? | one flat picture that turns once in 8 s, in a colour for friend or foe |
| How far do names show? | full up to 3,200 units, gone at 3,500 |
| How does the mouse find a target? | by its distance on the screen to a line through the body, not by the exact shape |
| New about sound | a file with nine sound filters (968318): old film, hologram, echo in space |

## 1. What an agent is

| Kind | Examples | Moves by |
|---|---|---|
| 0, character | players, creatures, pets, mounts | the walk rules and the server's orders |
| 1, thrown | arrows, balls, some shots | a flight path |
| 2, on rails | chests, doors, platforms, props of an event | a clip or a fixed path |

**Life.** Made → enters the world (now it can be touched) → is shown. It leaves the other way round. It is
deleted at the end of the step, never in the middle. Things that are not in the world, are switched off or are being
deleted can not be found, hit or picked (`0x141042b90`).

**Size.**

| Thing | Size | Where |
|---|---|---|
| Middle of a body | half its height above the feet | `0x14104f7e0` and its neighbours |
| How near you must be to use it | 6.4 units from its edge, unless it says otherwise | |
| Thing on rails | height at least 16, radius at least 8 | |
| Steepest ground | you 50°, others 55° | also in [the collision note](gw2-engine-legs-and-collision.md) |

A platform holds you only while it stays "level enough": size 0.75 to 1.75, tilted at most 15° one way and 30° the
other.

## 2. How a body moves between two orders

The server gives orders: go there, turn, jump, stop. Each has a time. There are about 52 kinds; the program has
no names for them, so the list is ours.

| Group | What it does |
|---|---|
| Walk | in a direction, to a point, along a list of points |
| Turn | at once, within a time, or at an even rate for ever |
| Leave the ground | several jumps, a leap to a place, a dodge |
| Speed | sets the speed, the turning rate and two heights |
| Place | teleport, small correction, tie to a platform |
| On rails | go to a place and a turn within a time, change size |

**Smoothing the net.** An order is played a little late, so that late ones still fit. The wait starts at 120 ms, is
400 ms at most, and is changed by one step at a time (`0x1410403f0`). More is not said here: it comes from the server.

**Turning** (`0x14103a950`, `0x14103aa40`): take the shortest way round, divide it by the time, turn at that even
rate, and set the exact angle at the end. No soft start, no soft end. A second form turns at so many degrees a
second until told to stop (`0x141035d20`).

**Speed.** A new speed counts at once. The old one is remembered for 5 steps (0.2 s), so that a body that just got
slower is not put back.

**A dodge** without its own numbers: 367 units a second for 0.8 s, about 294 units.

**What a body does now** (`0x14103e150`, looked at each step). The animation takes its state from this:

| Number | It is | Number | It is |
|---:|---|---:|---|
| 0 | nothing | 7, 8 | falls, jumps under water |
| 1 | stands | 9 | swims under water |
| 2 | on ground it can not hold | 10, 11, 12 | stands, slides, walks on the sea floor |
| 3 | goes | 13 | floats at the surface |
| 4, 5 | rises, falls | 14 | swims at the surface |
| 6 | floats under water | | |

- "Stands" means: the wanted speed is under 0.01.
- A fall counts only from **280 units a second** downwards. So a small step down is not a fall (`0x14103dd90`).
- Lands and falls again within 0.25 s: that is the same fall. Its height is counted on.
- Walking on the sea floor is only for bodies with a flag for it. They must be 40 units deeper than they float.

**Ground under a point** (`0x14103bde0`): look from 48 above the place to one body height + 48 below it, take the nearest ground
within 48, and go up if there is no room for the body.

**Something that flies after a target** (`0x1410510c0`) aims at a quarter of the target's height above its feet. It
remembers the target's last 480 ms, one place each 80 ms. It gives up when the target moves more than twice as fast as the shot can.

## 3. How many characters are shown

One rule for all characters, worked out anew for each picture (`0x14116b110`, `0x14116a550`, `0x14116a6b0`).
Each is in one of three states: **full** (its own model and gear), **simple** (a stand-in figure) or **hidden**.

Two options with five steps. LIKELY (90 %) "Character Model Limit" and "Character Model Quality" on the options screen.

| Step | Shown in all | Of them full | Kept for the nearest friends, and for the nearest foes |
|---|---:|---:|---:|
| 1 (lowest) | 30 | 0 | 10 each |
| 2 | 60 | 30 | 15 each |
| 3 (the usual) | 100 | 60 | 30 each |
| 4 | 200 | 100 | 30 each |
| 5 (highest) | 300 | 300 | 30 each |

**Who comes first:** your target; you, and those that must stay; two kinds with a mark; your party; the nearest friends
and foes; then by a score. The lowest score wins:

| Part of the score | Value |
|---|---|
| Distance | near ones (under 500 units) count as almost the same |
| Height | up to 3 times as far when it is more than 800 to 1,000 above or below you |
| Marked ones | × 0.5, or × 1.2 for another mark |
| What it is now | full × 0.8, simple × 0.9. So nothing flickers at the border |
| Size | × 0.8 for the big, × 1.1 for the small |

Per picture at most **2** go up to full and **5** to simple. Going down happens at once.

A creature without a stand-in stays full. 13 of the 23,692 creatures carry a flag that can refuse "hidden"
(content type 67, 0x2 in +0x220; counted).

### The nine stand-in figures

They are objects of content type **146** (counted: exactly nine), each with one model. They are loaded when
you log in (`0x141120200`) and picked by body, sex and class (`0x141120110`).

| Model | Bodies | Armor weight | Triangles |
|---|---|---|---:|
| 533050 | Human, Norn, Sylvari | medium | 5,038 |
| 533049 | Human, Norn, Sylvari | light | 4,622 |
| 527140 | Human, Norn, Sylvari | heavy | 7,316 |
| 533056 | Asura | medium | 6,200 |
| 533055 | Asura | light | 4,762 |
| 533057 | Asura | heavy | 5,396 |
| 533060 | Charr | medium | 6,502 |
| 533059 | Charr | light | 5,374 |
| 533061 | Charr | heavy | 6,592 |

- One mesh, one shader (527132), one picture (533044). Women and men have the same figure.
- Fields: +40 the model, +48 the bodies (1 Asura, 2 Charr, 0x1c the other three), +52 the sexes, +56 the classes.
- A Norn is the Human figure at **1.4** times its size (`0x141178320`).
- The same figure is shown while your real model still loads, when an option is on. In PvP it takes the team's colour.

## 4. How a body appears, and how fine it is

- **Fades in** (`0x14117d500`): from 0, it closes on 1 with a softness of 0.1 s. At 0.995 it is simply full. A stand-in that
  turns into the real model fades in again.
- What you see is several values multiplied: this one, a "see-through" skill, a mount, the camera too close.
- **Fine motion by distance to the camera** (`0x141179510`): up to 1,250 units everything (if the option is above low), up to 2,500 a part,
  beyond that none of it. LIKELY (70 %) this is legs on the ground, loose bones and cloth. Which part is which: OPEN.
- **Bouncy options.** The program has switches for springy bones, stretchy bones, googly eyes on effects, capes, and
  hiding weapons on the back.
- **Out of your way** (`0x14111e800`): a creature may carry a radius. If it stands still between you and the
  camera, nearer than that to the line, it goes to 25 % and back within half a second. Counted: only **one** of
  23,692 has it (number 23556, 350 units).

## 5. Shadow and ring

### The round shadow

(`0x141169230`, `0x141168220`)

| | |
|---|---|
| Picture | 157438: a soft dark spot, 64 × 64 (157439 is the same at 128) |
| Size | the radius of the body |
| Strength | half; it comes and goes softly (0.2 s) |
| How many | the 16 nearest, within 3,072 units |
| When | shadows on the lowest step: always. Higher: only from about 0.89 of the reach of the real shadows on. Shadows off: none |

At one middle step of the shadow option the nearest 1 or 4 characters get a sharp shadow of their own instead. LIKELY (75 %).

### The ring under a target

One flat picture (**157441**, a brush stroke in a circle, 512 × 512; 1,024 in 1689292) with its own shader (157440). It turns once in **8 s**
at a radius of 36. A bigger ring turns slower, so its edge moves at the same speed. With your attack on it, it beats
once a second towards dark red (LIKELY, 75 %).

| Who (colour of ring and outline) | Red, green, blue |
|---|---|
| no side | 240, 240, 240 |
| your party | 32, 153, 242 |
| your squad or guild (LIKELY, 60 %) | 6, 217, 174 |
| friend | outline 80, 224, 80; ring 40, 184, 40 |
| foe | outline 233, 80, 80; ring 229, 38, 38 |
| can be attacked, does nothing yet | outline 240, 240, 80; ring 241, 241, 26 |
| others | orange 255, 187, 102; violet 167, 82, 220; pink 255, 0, 255 |

The tables stand at `0x1425dc320` (outline) and `0x1425dc3c0` (ring). The names of the sides are LIKELY (80 %), from their
order. In PvP the teams' colours win.

**The outline** is there only while the mouse is over something (strength 0.56), and weaker (0.38) for a marked or second target. A target without the
mouse has the ring alone. The body also gets brighter inside, 1.55 times.

## 6. Names over heads

(`0x1403ad0d0` and its neighbours; place `0x141118a10`)

- **Place:** the model's own point `infobar`. Without it: one body height above the feet. For players: half way between
  the point at the feet (`arenaexport`) and that one.
- A plate exists only up to 5,000 units.

| Name of | Full up to | Gone at |
|---|---:|---:|
| your target, and what the mouse is on | always | |
| people and creatures, if the option for that kind is on | 3,200 | 3,500 |
| the same on some kinds of maps (LIKELY the large fights) | 4,700 | 5,000 |
| a bag on the ground | 500, at 70 % | 575 |
| some gadgets | 500 | 575 |

The life bar of a hurt foe shows up to 1,800 units, at 75 %.

## 7. How the mouse picks

(`0x14110b1d0`, `0x14110d710`)

1. Take all within 4,000 units of you.
2. For each, draw a line on the screen from the middle of the body to its feet. People have a point `aura` for the upper end.
3. Measure from the mouse to that line. A direct hit on the shape always counts.
4. How near you must be: a tenth of the screen for what stands at the camera, less and less with distance, a
   two-hundredth at 4,000. More for bodies higher than 128 units.
5. The nearest on the screen wins. A foe counts more than a friend. What you had a moment ago counts up to
   double, and this wears off in 0.25 s. So the pick does not jump.

**"Next target" key** (`0x141110ab0`): up to 3,000 units, on the screen, with a free line of sight. 70 % counts how near it is to
the middle of the screen, 30 % how near it is to you, and important ones get more on top. It remembers who
you had and goes on to the next.

**Without the mouse** the game takes what is within 168 units, or what stands within 60° of where you look, up to 1,800.

## 8. Smaller things

- **A bag on the ground** (`0x141165170`): put on the ground by a look 36 units up and down, turned to the
  slope. It plays the clip `unlurk` as it comes.
- **Sylvari glow.** Without a chosen colour a creature takes one of ten fixed colours, by its number, at strength 1.2.
- **Order within one picture:** motion, animation, state, sound, model, gear, effects, shadow, gadgets.
- **Map completion** (`0x1413fffd0`, `0x1414013e0`) counts five things: hearts, hero points, points of interest, waypoints, vistas. What is
  done comes from the server. What there is comes from the files. A map takes part if its object (type 45) has 0x200 in +0x98:
  **77 of 1,560** (counted). Kinds of points (type 52, +0x44; counted): 0 interest 2,371, 1 waypoint 1,163, 3 vista 615.
  Kind 2 (95 points that open something) does **not** count.

## 9. Sound filters: a file nobody had read

File **968318** is a small text (JSON) with nine filters (`0x1411ba320` reads it). Each sits on an output of the
sound engine ([gw2-engine-sound.md](gw2-engine-sound.md)): on `master` (everything) or `world` (the sounds of the world).

| Name | Kind | On | At rest |
|---|---|---|---|
| `lpfsimple` | takes high tones away | master | from 22,000 Hz: nothing |
| `hpfsimple` | takes low tones away | master | from 10 Hz: nothing |
| `distortion` | rough, like a bad speaker | master | 0 |
| `wecho01` | repeats | world | each 500 ms, half as loud each time, mixed in at 60 % |
| `wecho02` | repeats | world | each 1,000 ms, 70 % as loud each time, mixed in at 70 % |
| `wflange01`, `wflange02` | metal, whirling | world | 0 |
| `wchorus01` | many voices | world | 0 |
| `wtremolo01` | trembles | world | 0 |

They do nothing until a sound script turns them on. All 21,201 scripts were searched. Six use them:

| Script | What it does | Sounds like |
|---|---|---|
| **968305** | in 3 s: only 800 to 3,000 Hz are left, distortion 0.7. Back in 3 s | **an old film** |
| **1492469** | an echo that glides from 600 to 25 ms, then wanders between 18 and 35 ms at 35 to 50 %; with a flanger at 30 % | **inside a hologram** |
| 1726211 | the same echo from 700 ms on, without the flanger | LIKELY (60 %) a place of the stars (its handlers begin with `cosmc`) |
| 2137887 | an echo of 300 to 600 ms at 22 to 42 %, and a slow trembling, 0.25 to 0.55 times a second | near Kralkatorrik (its handlers begin with `kralk`) |
| 3803243 | the same, weaker (15 to 25 %), and it takes 20 s to go | OPEN where |
| 1492468 | turns them all off (its handlers for turning one on ask for names the file does not have) | |

The program knows 16 kinds of filter in all. Nine have no entry in the file: compressor, delay, two finer
filters for high and low tones, reverb, tone control, pitch shift, evening out of loudness, and a test tone.

The rays for the echo of a place are read again: the numbers in [gw2-sound-echo.md](gw2-sound-echo.md) hold.

## 10. Castlemist beside the game

| Thing | The game | Castlemist | Where |
|---|---|---|---|
| Step of a walking body | 0.04 s | the same | `include/castlemist/world/mover.h:44` |
| Steepest ground | 50° | the same | `include/castlemist/world/mover.h:54` |
| When a drop is a fall | for the body: 4 steps without ground. For the animation: from 280 units a second on | the first the same; the Map Window shows no body, so the second is not needed yet | `src/world/map_walker.cpp:20` |
| Idle twitch | 5 to 20 s | the same | `src/ripper/move_state.cpp:23` |
| Round shadow under a body | yes | none | - |
| Ring under a target | 157441, turning, coloured | none; a picked prop is tinted | `src/ui/map_window.cpp:1178` |
| Picking | near on the screen is enough | the ray must hit the prop | `src/ui/map_window.cpp:1847` |
| New model | fades in | is simply there | - |
| Many bodies | full, simple, hidden | all full | - |
| Sound filters | nine | the script window shows the commands but does not play them | `src/extract/sound_code.cpp:65` |

## 11. What Castlemist could do with this

Best first.

| # | What | Try it with | Size |
|---:|---|---|---|
| 1 | **"Sounds like" button** for sounds and music: old film, hologram, stars, Kralkatorrik | 968305, 1492469, 2137887 | small to medium: four filters |
| 2 | **Round shadow under a figure** in the viewers without a ground shadow, and in the Map Window under figures | 157438 | small |
| 3 | **Easy picking** in the Map Window: a click near a small prop takes it, thinner the farther away it is | a lamp or a flower in Divinity's Reach | small |
| 4 | **"Show the target ring"** in the model viewer: the game's ring, in friend or foe colour, turning, at the creature's radius | 157441; a creature with a large radius | small |
| 5 | **Body group figures** as a size guide: put the grey Human, Asura or Charr next to a creature or prop | 533049, 533056, 533060 | small |
| 6 | **Soft entry**: figures and props fade in over 0.4 s | any map | small |
| 7 | **Creatures that walk a path** on a map: even speed, turn at an even rate, the 280 rule for falls. Built, see [below](#creatures-on-a-path) | a wolf, along a path you draw | done |
| 8 | **Completion list**: how many hearts, vistas and so on a map has, for the 77 that count | Queensdale | small |
| 9 | **A crowd** that stays fast: nearest 60 full, the next 40 as stand-ins | a town full of figures | large |

### Creatures on a path

Map Window, **Tools**, **Paths** (`src/world/path_follower.cpp`, `src/ripper/path_figure.cpp`, `src/ui/map_window_paths.cpp`). In the game the
server says where a creature goes. So the way itself is ours; how the body moves on it is the game's where we know it.
Nobody has compared it with the running game yet.

| Thing | From the game | Ours |
|---|---|---|
| Step | 0.04 s; pictures between two steps are mixed | |
| Speed | even, along the ground. The creature's own walk and run from its object; 80 and 240 for a model without one | |
| Turning | the shortest way, even, no soft start or end | 240 degrees a second; at a corner it turns while it goes on |
| Ground | looked for from 48 over a point; steepest 55 degrees for others than you | looked at each 8 units of the way |
| Step up | | 24 at most, as for you. Higher is a wall |
| Walls | | two rays ahead: just over a step, and at half its height (60 at most) |
| Drop | pull 1,300, at most 1,024 a second. A fall from 280 a second on. Within 0.25 s it is the same fall | more than a step down lets it drop |
| Water | swims with its feet 41.6 under the surface where it is deeper than 40 | |
| Tilt with the ground | only models that say so, their own limits, 90 % in half a second | |
| Which clip plays | its animation machine | without one: its clips named idle, walk and run |
| Round shadow | the 16 nearest within 3,072, half dark | the radius: a quarter of the model's length and width together |
| A new path | jumped to when it starts more than 64 away | |
| At its end | | it rests 2 s, turns and goes back. No way back (a cliff): it starts again at the first point |
| A point it can not reach | | said in words. No search for a way around |
| Heard | | the nearest three |

## 12. The owner can settle these

| Question | How |
|---|---|
| Is "Character Model Limit" the table of section 3? | stand in a full town, set it to Lowest, count roughly: about 30 people |
| Do Norn stand-ins look like big humans? | same place, Character Model Quality on Lowest, look for a Norn: grey figure, very tall |
| Does the ring turn once in 8 s? | pick a creature your size and time one turn |
| Which names go at 5,000 instead of 3,500? | in World vs. World, walk away from a friend and watch the name |
| Does the round shadow exist? | Shadows on Low, look under your feet |
| Where is the hologram sound? | any place with a holographic room: do steps echo in a metal way? |

## 13. How much was read

| Part | Functions | Read |
|---|---:|---|
| `Gw2\Engine\Agent` | 840 | all. The many small ones that only make, copy or delete an order were read as families |
| `Gw2\Game\AgentView` | 1,516 | 940 here; the other 576 (sounds, effects, motion, gear, gadgets) belong to older notes and were not read again |
| `Gw2\Game\AgentSelection` | 123 | about 100; not the code of the windows around it |
| Name plates (`AsInfoBarFloating` and its manager) | 51 | all |
| `Gw2\Game\MapCompletion` | 30 | all |
| Sound filters, their file, echo of a place | 141, and the one that reads the file | about 100 |
| Dye window (`DmLayout`, `DyeManager`) | 95 | the second in full, the first in part: nothing new. The rules are in [gw2-engine-body-and-gear.md](gw2-engine-body-and-gear.md) |
| Portraits | - | not read again, complete in [gw2-engine-last-picture.md](gw2-engine-last-picture.md) |

### Still open

- Which fine motion stops at 1,250 and which at 2,500 units. The model's own function for these three bits would settle it.
- Which option of the screen belongs to which number in the program. A saved settings file before and after one change would.
- What the two marks in the score of section 3 are, and who has the violet, orange and pink rings.
- Circles for aiming on the ground (`GpGroundTargeting`, 55 functions) are not read.
- Who starts the script 968305. It is not named by a content object, so the program or a cutscene does it.
