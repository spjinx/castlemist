---
id: gw2-movement-numbers
type: research
title: "The numbers behind movement: speed, jump, gravity, mounts (2026-12-30)"
topics:
  - animation
  - terrain-world
confidence: high
validation: partially-validated
provenance:
  - Static reading of the game program (Gw2-64.exe read as a file; never run, never changed). Addresses are of that file, image base 0x140000000
  - The archive of 2026-12 - all 324 movement modifiers (content type 303), all 23 packages (304), all 64 movement settings (305), all 23,692 creatures (67), the configuration values (150)
  - The public wiki pages Movement Speed, Damage, Roller Beetle, Warclaw and Siege Turtle, read 2026-12-30, and the public web API's list of mount skins
implementation:
  - src/world/mover.cpp
  - src/world/travel.cpp
  - src/world/travel_numbers.h
  - src/world/map_walker.cpp
  - src/ripper/mount_package.cpp
  - src/ripper/move_state.cpp
  - src/ripper/move_tree.cpp
  - src/ripper/move_data.cpp
samples:
  - baseId:820612
---

# The numbers behind movement: speed, jump, gravity, mounts (2026-12-30)

This note gives every number you need to walk, jump, fall, swim, glide and ride as in the game. It
is meant for walking on real maps. What plays on the body is in
[gw2-proofs-movement.md](gw2-proofs-movement.md). The verdicts are the ones of
[gw2-proofs.md](gw2-proofs.md): **PROVEN**, **WRONG**, **LIKELY** (how likely), **OPEN**.

Units: 1 unit = 1 inch. Speeds are inches a second (in/s), pulls are inches a second per second
(in/s²). The physics part of the program counts in meters, with 1 m = 32 inches.

## Summary

| Topic | Verdict | Value |
|---|---|---|
| Gravity | PROVEN | 1300 in/s², on foot and for most mounts |
| Fastest fall, on foot | PROVEN | 1024 in/s |
| Jump height, on foot | PROVEN | 56 inches: start speed 382 in/s, 0.29 s up |
| Backward and sideways, on foot | PROVEN | at most 105 and 180 in/s, fixed in the program |
| Run speed 294, in combat 210 | LIKELY (99 %) | the server sends one speed per character; players measured these two |
| Walking 80 | LIKELY (95 %) | measured by players; 18,241 of 23,692 creatures walk at 80 too |
| Steepest slope you can walk | PROVEN | 50 degrees; 55 for the other characters around you |
| Speeding up and stopping, on foot | PROVEN | up to 1600 in/s²: full speed in about 0.2 s |
| Steering in the air | WRONG before, now PROVEN | the same rule as on the ground: full steering, and letting go stops you in about 0.2 s. "2 x your speed, no braking" holds only over `icesliding` ground ([gw2-engine-legs-and-collision.md](gw2-engine-legs-and-collision.md) 1.5) |
| Height, width and step height of a character | PROVEN | player 70, radius 24, step 24, for every race; a creature by its entry ([gw2-engine-legs-and-collision.md](gw2-engine-legs-and-collision.md) 1.1) |
| Gliding | PROVEN | 294 forward, 390 leaning forward, 80 leaning back, 110 down |
| What every field of types 303, 304 and 305 means | PROVEN | ArenaNet's own names for all 135 parameters are in the program |
| Speeds of all nine mounts | PROVEN | 37 of 41 speeds on the wiki come out of the data |

## 1. On foot

The body is a Havok character with its own moves for ground, air, slope and water. It runs in steps
of 0.04 s, 25 a second. The numbers below are in the code of those moves.

| What | Value | Where |
|---|---|---|
| Gravity | 40.625 m/s² = 1300 in/s² | `0x1410aabc0` |
| Fastest speed while falling or sliding | 32 m/s = 1024 in/s (the wiki says 1024 too) | `0x1410d5000` |
| Jump | 1.75 m = 56 in. Start speed = square root of (2 x gravity x height) = 382 in/s | `0x1410d7fc0` |
| Jump time | 0.294 s up, 0.587 s until back on flat ground. At 294 in/s that is a jump of 173 in | from the two above |
| Sideways | at most 5.625 m/s = 180 in/s | `0x1410d5750`, `0x1410d7af0` |
| Backward | at most 3.28125 m/s = 105 in/s | same |
| On the ground | the speed goes toward the wanted one: 95 % of the gap in each step, but at most 50 m/s² = 1600 in/s² (64 in/s a step) | `0x1410d81e0` |
| In the air | the same rule as on the ground (corrected 2026-12-30) | `0x1410d7af0` |
| In the air over `icesliding` ground | a key adds at most 2 x the wanted speed each second and nothing slows you | same |
| On `icesliding` ground (not: on a too steep slope, corrected 2026-12-30) | gravity pulls you down; a key adds at most (wanted speed + 224) in/s² | `0x1410d8230` |
| On a slope that is too steep | it does not carry you: after 0.16 s you fall along it | [gw2-engine-legs-and-collision.md](gw2-engine-legs-and-collision.md) 1.4 |
| Swimming | 75 % of the gap each step, at most 20 m/s² = 640 in/s² | `0x1410d8a20` |
| Swimming starts, ends | the body's middle about 46 in under the surface, about 40 in (moved by a value sent with the character) | `0x1410d73a0` |
| Too steep to walk | over 50 degrees; 55 for the simple shape of other characters | `0x141034f10` |

**Forward, sideways or backward?** The program compares the way you look with the way you go:

| Angle | Counts as |
|---|---|
| under 60 degrees | forward, full speed |
| 60 to 112.5 degrees | sideways, at most 180 |
| over 112.5 degrees | backward, at most 105 |

**Two keys at once do not make 45 degrees.** Forward and left goes 40 degrees to the left. Back and
left goes 40 degrees off straight back (`0x14128d9f0`). So forward + left is full speed, and back +
left is 105, as the wiki says.

**Run speed.** The program holds no 294 and no 210 for the player. Each character has one speed, and
the server sends it. It is already changed by combat, Swiftness and so on. The wiki has 294 out of
combat, 210 in combat, and never more than 400. The clips agree: at 280 in/s and more a character plays Sprint,
under it Run. So you sprint out of combat (294) and run in combat (210).

**Creatures** do have speeds in the data (type 67): run at +364, a second run speed at +368, walk at
+372. The usual ones are 240, 240 and 80. 1,199 creatures have 294 at +364. LIKELY (75 %): +364 is out of
combat and +368 in combat.

**Dodge.** When the server gave no other value, the order for a fast move uses 367 in/s for 0.8 s,
which is 294 inches. LIKELY (85 %) the dodge.

**Turning with the keys.** The camera turns by 2 x 120 degrees a second: 240. LIKELY (75 %): another
place could halve it again.

### Falling

| Fall | What happens | Verdict |
|---|---|---|
| 32 inches | under it no landing clip | PROVEN |
| 400 | "Land Hard" from here | PROVEN (content value) |
| 800 | the client starts its handling of a big fall | PROVEN that it is read, OPEN what you see |
| 1200 | no damage under it | LIKELY (85 %): the content value next to it is 1200, and the wiki says "around 1200" |

The damage itself is made by the server. A fall into water does none.

## 2. Gliding

The configuration has a folder "Gliding" (type 150) with these speeds. All agree with the wiki.

| Glide | Data | Wiki |
|---|---|---|
| no key | 294 | 294 |
| leaning forward | 390 | 390 |
| leaning back | 80 | 80 |
| down | 110 | about 113 |

Four more values are 2.0, 1.5, 1.0 and 1.0. LIKELY (60 %) how fast the glider changes between the
speeds. Only 110 has a reader in the client. The rest is the server's.

Ours, because no number was found: how fast the glider turns (120 degrees a second), how a side key
steers (40 degrees to the side) and how fast the fall turns into the 110 down (4 x the gap a second).

**Updrafts.** The rule is read, the places and strengths come from the server, and seven map files show some
of them as props: [gw2-updrafts.md](gw2-updrafts.md). The glider's folder has no number for them.

## 3. The size of a character

PROVEN: each character comes with a block of sizes, and the program builds its collision shape from
them (`0x141034f10`): radius and height, and a step height.

**Settled on 2026-12-30** ([gw2-engine-legs-and-collision.md](gw2-engine-legs-and-collision.md) 1.1): radius **24**, step **24**, height **70** for a
player of any race. The guesses below are kept only to show what was wrong:

| Value | Take | Range | Rests on |
|---|---|---|---|
| radius | 18 in | 16 to 24 | field +296 of a creature is 18 in 9,845 of 23,692, the most common value. LIKELY (65 %) its radius |
| step height | 16 in | 10 to 21 | seven of nine mounts snap to ground 16 in below. A step higher than radius x 1.19 is treated apart (LIKELY 80 %), and that is 21 for a radius of 18 |
| height | 53 in | 46 to 54 | LIKELY (75 %): worked out from the game's previews, see section 2.4 of the camera note (gw2-engine-cameras) |

## 4. Mounts

### How a mount moves

Mounts do not use the body of section 1. They have their own mover (`0x1414440e0`). In each step it
does this:

1. Read the keys. Set every parameter to its setting, then apply the modifiers.
2. Turn: speed up the turning by 17 (Turn Acceleration), up to 14 (Turn Speed Limit).
3. Add gravity x time. On a slope it is split into a part along the ground and a part across it.
4. Hover, if the mount has a hover spring.
5. Add acceleration x key x time. Two opposite keys cancel.
6. Take off friction: friction x gravity x time on flat ground, or friction x "Air Friction
   Multiplier" x time in the air. "Forward" is here the way the keys push (`0x141439bf0`): what goes
   that way takes the forward friction, what goes against it the backward friction, what goes across
   it the sideways friction. So a raptor that runs brakes hard when you press back (friction 1), but
   it can still walk backward at 180.
7. If 82 is on: the keys push it forward no faster than 83. The skimmer has 550 there, its forward
   limit is 1000.
8. No key: also take off "Stopping Force" x time.
9. Cut the speed to the limits: forward, back, sideways, up, down, all.

A jump starts with the square root of (2 x gravity x jump height) (`0x14143a360`).

So a raptor speeds up with 600 - 0.05 x 1300 = 535 in/s², and stops with 800 + 65 = 865.

**The proof.** The roller beetle has no fixed run speed in the data. Its acceleration falls on a
curve and its friction rises. The speed where the two are equal comes out as **610.9**, and **61.1**
when walking. The wiki has 610 and 61. Backward it comes out as **64.8**, and the wiki has 65. Gravity,
friction, the curves and the order of the steps must all be right for that.

### The table

On the ground, all masteries off. Turn is degrees a second, first standing, then at full speed.
"Sideways" is only a limit: on the ground **no mount can speed up sideways** (parameter 0a is 0 for all
nine). LIKELY (80 %) a side key turns the mount that way and it runs forward.

| Mount | Forward | Back | Sideways | Walk | Speeds up (in/s²) | Full speed after | Stops in | Turn | Jump setting |
|---|---|---|---|---|---|---|---|---|---|
| Raptor | 600 | 180 | 100 | 120 | 600 | 1.1 s | 0.7 s, 207 in | 200 to 160 | 110 |
| Springer | 575 | 180 | 100 | 126 | 150 to 900 | 1.0 s | 0.7 s, 190 in | 140 to 250 | 200 |
| Skimmer | 550 | 200 | 450 | 250 | 650 to 790 | 0.8 s | 1.2 s, 332 in | 150 to 210 | 80 |
| Jackal | 625 | 140 | 100 | 125 | 600 | 1.2 s | 0.7 s, 224 in | 120 to 160 | 110 |
| Griffon | 500 | 130 | 100 | 125 | 1000 to 500 | 0.8 s | 0.75 s, 187 in | 100 to 170 | 180 |
| Roller beetle | 611 (limit 1800) | 65 | 1800 | 61 | 500 to 198 | 4.8 s | 0.9 s, 279 in | 149 to 116 | 80 to 32 |
| Warclaw | 687.5 | 130 | 100 | 172 | 1250 to 400 | 1.2 s | 0.65 s, 220 in | 100 to 170 | 90 |
| Skyscale | 500 | 130 | 100 | 125 | 1000 to 500 | 0.8 s | 0.75 s, 187 in | 100 to 170 | 120 |
| Siege turtle | 400 | 56 | 400 | 28 | 300 to 88 | 3 s | 1.3 s, 253 in | 60 to 120 | none |

The times come from running the rules above with 240 steps a second. The springer starts slowly: its
acceleration follows the speed the keys ask for, and that grows from 0. The jump setting is the
parameter; a jump skill can ask for a share of it or have its own push. So LIKELY (75 %) for a plain
tap on the jump key.

Gravity is 1300 for all but the skimmer (600). On the ground the pull downhill is capped at 120 in/s
with a key held, and at 0 with none: a mount does not slide while it stands.

### In the air and in water

| Mount | What changes |
|---|---|
| Raptor, springer, jackal, warclaw | sideways up to 300; fall up to 1024; friction force 1300 (raptor, springer) or 1000 |
| Griffon | forward limit 600 in level flight, 1310 in a steep dive, 2000 at the very most; accelerates 700; up to 750 up; turns 120; pitch follows the camera |
| Skyscale, flying | forward 600, back and sideways 350, up 300, down 650, no gravity; without flight power it falls up to 800 |
| Skimmer on water | 850 (550 x 1.545) |
| Skimmer under water | 800, or 880 with the mastery; walking 220 |
| Turtle under water | 200, back 10 |
| Roller beetle | acceleration in the air at most 200, turning at most 100 |

Water, land and air are not states of the mount but variants of its package (section 5). The masteries that
change movement are there too: landing safely makes the fall distances 1.6 times as long.

### Check with the wiki

| Speed | Same in the data | Not the same |
|---|---|---|
| forward | 8 of 9 | turtle: 400 in the data, 382 measured |
| back | 9 of 9 | |
| walk | 9 of 9 | |
| other: skimmer on water 850, under water 880 (walking 220), land with masteries 600; skyscale 600 / 300 / 650; griffon 2000; warclaw in WvW 440 (687.5 x 0.64); turtle under water 200, back 10 | 11 of 14 | skimmer under water without mastery: 800, 550 measured. Griffon in level flight: 600, 624 measured. First griffon dive: 1310, 1200 measured |

"Same" is within 1 %. The wiki has a player's doubt about the 1200: "seems to be 1310 to me". The data
gives 2000 x (0.3 + 0.355) = 1310. The turtle's faster gears and Overdrive were not worked out.

### The moves

A mount's moves are small programs in the archive (content type 158). A program puts modifiers (section 5)
on and takes them off, gives pushes, waits and uses energy. The settings and the modifiers give the
speeds, so a move needs only a few numbers of its own. They stand in one file of our code,
`src/world/travel_numbers.h`.

**What the steps of a program do**

| Step | What it does | Verdict |
|---|---|---|
| impulse (`0x141439e80`) | adds a speed at once. It can drop the fall speed first | PROVEN |
| impulse by speed (`0x141307c40`) | the speed over the ground becomes "speed, held between two numbers, + a number", and the speed up at least a third number. It may go over the limit | PROVEN. On the ground the extra shrinks as fast as the mount stops: our guess |
| force (`0x141305190`, `0x141441b20`) | adds its number to the speed every 0.04 s, for as long as the key is down, but at most for its time. So 50 is 1250 in/s². It can use energy meanwhile | PROVEN; the 0.04 s LIKELY (95 %) |
| jump by charge (`0x141307060`) | start speed = a number + a factor x the energy used while the key was down | PROVEN; how long it takes to charge LIKELY (75 %) |
| scale by energy (`0x141307720`) | the push is a factor x the energy that is left | PROVEN |

**Energy.** A full bar is 100, LIKELY (95 %): programs ask for 95 and use 100 at most. Each second it gets
back the number at +0x88 of the mount (type 298): raptor 10, springer 50, skimmer 20, jackal 10, griffon 75,
beetle 8, warclaw 10, skyscale 25, skiff 5. PROVEN by the programs of the griffon and the warclaw, which
name the same numbers. The turtle has none there; 10 is our guess. The time does not stop while a move uses energy: a
move that uses 30 a second on a mount with 10 costs 20.

| Move | Numbers | Program | Verdict |
|---|---|---|---|
| Raptor, long leap | up 500, ahead 1000 (400 at full speed), then 50 ahead and 20 up each step for up to 0.4 + 0.6 s; costs 20 + 30 a second | `L3J6E.sJ6W/` | PROVEN |
| Springer, high jump | up 800 + 9.3 x energy used; charging uses 200 a second; ahead 300 | `EbrNG.bdUM4`, `EbrNG.jjHcm` | PROVEN, the 200 LIKELY (75 %) |
| Skimmer, float higher | 3 x its 90 inches; costs 45 a second | `6Hmw8.diK2d` | PROVEN; how quickly it rises: our guess |
| Skimmer, dive | plunges for up to 1 s, swims at 800 or 880, comes out with a leap from 200 deep | `6Hmw8.txjR6`, `6Hmw8.IQfdS` | PROVEN |
| Jackal, blink | 2500 in/s for 0.24 s, costs 33, hangs 0.2 s in the air | `+ILhx./Eg5J` | PROVEN. It is a very fast run and no jump through space, so walls stop it |
| Griffon, flap | needs 95 (75 for the first in the air), uses all; up by its jump height x the energy, 150 ahead | `nYWex.njaWs`, `nYWex.d2hnT` | PROVEN |
| Griffon, dive and climb | from 1000 in/s a flap in a dive adds 3 x energy; nose up it adds 2 x or 1 x energy that way | `nYWex.t+dG6`, `nYWex.zfdsF` | PROVEN |
| Griffon, wings | they open with a key, or after 0.4 s of falling | | our guess |
| Beetle, boost | 2 s with the limit at 1800, costs 100 in the first 0.6 s | `Tgce8.TmnQu` | PROVEN |
| Beetle, drift | from 1000 in/s in a turn, until 800; gives energy back | `Tgce8.kehSg` | PROVEN; how long it straightens after it (2 s): our guess |
| Warclaw, dodge | 1450 in/s for 0.24 s, 400 up, costs 33 | `C3dJ5.bFBLF` | PROVEN |
| Warclaw, pounce in the air | speed (up to 900) + 1200 ahead, at least 600 up, costs 33 | `C3dJ5.PvkKQ` | PROVEN |
| Skyscale, take off | 650 up, flies after 0.5 s | `soUQE.jDobV`, `soUQE.MQrO7` | PROVEN |
| Skyscale, rise and sink | 40 up or 50 down each step. It may rise 1350 over the place it took off from, weaker in the last 450 | `soUQE.do6gO`, `soUQE.2hMve` | PROVEN numbers, LIKELY (70 %) meant so |
| Skyscale, dash | 0.8 s, costs 50 | `soUQE.eXfeT` | PROVEN |
| Skyscale, at a wall | holds on; a leap of 1600 up along it after 0.5 s, costs 50 and fills the height again | `soUQE.Fo/Vq`, `soUQE.idgSR` | PROVEN |
| Turtle, hop | 200 high, then 20 up each step while the key is down, costs 40 a second. In deep water 13 | `tbPUM.LlF7+` | PROVEN |
| Skiff | three gears; a boost of 5 s that costs 100 | `UvQS8.0TNNw` | PROVEN; that it needs 30 inches of water: our guess |

**What comes out** on flat ground with these numbers and the settings of the archive (a test keeps it so):

| Mount | Plain jump | Its move |
|---|---|---|
| Raptor | 110 high | leaps 1708 far and 157 high, up to 1560 in/s |
| Springer | | 1151 high |
| Skimmer | | floats 270 high; 850 in/s on water |
| Jackal | 110 | one blink goes about 690 with the slide after it |
| Griffon | 177 | a flap from the ground reaches 474; dives at up to 2000 in/s; from a dive of 4300 it climbs back about 2400 |
| Roller beetle | 80 | 1800 in/s with the boost |
| Warclaw | 90 | the dodge goes 766; jump and pounce 2146 |
| Skyscale | 120 | tops out at 1589; dashes at 1500 in/s |
| Siege turtle | 76 | 642 high with the key down |
| Skiff | | 1000 in/s with the boost |

**A speed that is kept.** From the speed in parameter 23 on, a mount keeps what it has, also over its limit,
and a turn costs nothing (`0x1414440e0`). It is 10000, so never, for most. For the griffon in the air it is
650, so a dive gives speed to climb with. PROVEN.

**Mounts in water.** LIKELY: only the skimmer, the skiff and the turtle go on in deep water; from the others the
rider gets off and swims. The turtle walks on the ground under the water.

**Not found.** The skyscale's fireball is a skill of the server; no program here gives height for it. How the
griffon's "height buffer" (57 to 5b) works in full was not read, so it is left out.

### Fall damage on mounts

Damage starts at a fall of 600 and is full at 1500 (springer 1000 and 2000). With the mastery: 960
and 2400. The turtle in the air: 300 and 900.

## 5. The three content types

### Movement Settings (type 305, 64 objects)

One float per value. Most parameters have three: lowest, highest and the value itself.

| Place | Parameter | Place | Parameter |
|---|---|---|---|
| +0x28 | 02 speed limit | +0xd4, +0xd8, **+0xdc** | 36 stopping force |
| +0x2c, **+0x30** | 22 forward limit | +0xe0, +0xe8, **+0xe4** | 23 speed that is kept |
| +0x34, +0x3c, **+0x38** | 05 forward acceleration | +0xec, +0xf0 | 24, 25 |
| +0x40, **+0x44** | 26 backward limit | +0xf4, +0xfc, **+0xf8** | 1b slope up |
| +0x48, +0x50, **+0x4c** | 07 backward acceleration | +0x100, +0x108, **+0x104** | 1c slope down |
| +0x54, **+0x58** | 27 sideways limit | +0x10c, +0x114, **+0x110** | 47 fastest fall |
| +0x5c, +0x64, **+0x60** | 0a sideways acceleration | +0x118, +0x120, **+0x11c** | 48 gravity |
| +0x68, **+0x6c** | 28 up limit | +0x124, +0x12c, **+0x128** | 49 gravity share along |
| +0x70, **+0x74** | 29 down limit | +0x130, +0x138, **+0x134** | 4a gravity share across |
| +0x78, +0x80, **+0x7c** | 17 turn acceleration | +0x13c, +0x144, **+0x140** | 10 air friction multiplier |
| +0x84, +0x8c, **+0x88** | 14 turn limit | +0x148, +0x150, **+0x14c** | 69 ground snap |
| +0x90, +0x98, **+0x94** | 18 turn slowing | +0x154, +0x15c, **+0x158** | 85 share of speed-ups |
| **+0x9c**, +0xa0 | 0b forward friction | +0x160, +0x168, **+0x164** | 86 share of slow-downs |
| **+0xa4**, +0xa8 | 0c backward friction | +0x170 | pointer: height buffer, 57 to 5b |
| **+0xac**, +0xb0 | 0d sideways friction | +0x178 | pointer: height change, 80 and 81 |
| **+0xb4**, +0xb8 | 0e up friction | +0x180 | pointer: hover, 4e to 52 |
| **+0xbc**, +0xc0 | 0f down friction | +0x188 | pointer: fall damage, 53 to 55 |
| +0xc8, +0xcc, **+0xc4** | 21 jump height | +0x190 to +0x1a8 | pointers: switches, side speed turned into forward speed, energy, 82 and 83 (82, then lowest, value and highest of 83) |

The value itself is in bold; the lowest comes first. PROVEN: the loader is `0x14143b290`, and in all 64
objects every value lies between its lowest and highest, with 9 exceptions. The program
cuts a value to that range. Example: the raptor's jump height is stored as 56 with a lowest of 110,
so it is 110.

Boons that make you faster do nothing on a mount: parameter 85 is 0 in 64 of 64.

### Movement Package (type 304, 23 objects)

A mount (type 298) names its package at +56. The package has:

| Place | What |
|---|---|
| +0x28 | the plain settings (305) |
| +0x30, count +0x38 | the modifiers (303) that are always on |
| +0x40 | flags: 4 = air friction also on the ground, 8 = drops the fall speed at a change |
| +0x48, count +0x50 | variants, 0x28 bytes each: conditions, settings, modifiers |

The **first** variant whose conditions are all true wins. Kinds of condition: 0 place (0 on the ground,
1 jumping, 2 falling, 3 on the water, 4 under water; which of 1 and 2 is which, LIKELY 70 %), 3 walking is on, 4
depth under the water against a number (LIKELY 85 %), 5 and 6 progress, 7 an effect is on, 8 a mastery is trained,
9 a modifier is on, 10 and, 11 or.

| Package | Who uses it |
|---|---|
| 20, 16, 4, 1, 19, 11, 3, 24, 26 (uid) | raptor, springer, skimmer, jackal, griffon, roller beetle, warclaw, skyscale, siege turtle. PROVEN by the skins of the web API |
| 12 (`UvQS8.p9wu/`) | the skiff, LIKELY (90 %): limit 600 (wiki: 600 at Moderate Clip), turns 40 degrees a second, five modifiers of 1.1 to 1.3 |
| 7 | an engineer skill |
| 2, 9, 13 | transformations of the newer expansions, one in the homestead |
| 25 (`Mounts.Player`) | named after the player, limit 850. No mount points to it |
| 6, 8, 14, 17, 21, 22, 27, 28 | a sea skill, a story, a strike mission and older mount versions. OPEN |

**Players on foot, creatures and gliders use none of these.** They move by section 1 and by speeds
from the server.

### Movement Modifiers (type 303, 324 objects)

| Place | What |
|---|---|
| +0x28, count +0x30 | curves that **set** a parameter, 0x2c bytes each |
| +0x38, count +0x40 | curves that **multiply** a parameter |
| +0x48, count +0x50 | plain factors, 12 bytes: parameter, factor, flag |
| +0x58 | group: a new modifier of the same group takes the place of the old one |

A curve holds: kind, input parameter, output parameter, from and to (share of the input's range),
scale, shift x, shift y, steepness, weight, flags. With s = share - shift x:

| Kind | Result, before x scale + shift y |
|---|---|
| 0 straight | s |
| 1 S-curve | 1 / (1 + e^((6 - 12 s) x steepness)) |
| 3 power | s^steepness |
| 5 bell | e^(-(s - 0.5)² / (0.05 x steepness)) |

Kinds 2 (its inverse S) and 4 (sine) exist but nothing uses them. A curve that sets gives lowest +
(highest - lowest) x result. Several curves for one parameter give their weighted middle, which takes
the place of the plain value. A weight under 0 wins alone. Factors with flag 1 multiply it before the
value is cut to its range. The other factors, and the curves that multiply, come after the cut.

Who names a modifier (pointers): parts of effects and abilities 633, packages 122, type 100 122, blend trees 74, skills
43, others 44. Most are in the folder `Mounts`. Examples: walking is a factor on the
forward limit (raptor 0.2, springer 0.22, warclaw 0.25, turtle 0.07); the raptor's leap is LIKELY (85 %) the 1.5, with
the mastery 2.6; the warclaw in WvW is 0.64, its jump 0.66.

## 6. All parameters

ArenaNet's own names, from a table in the program (`0x1412fa890`). PROVEN. The numbers are in base 16.

| Numbers | Names |
|---|---|
| 00 to 05 | Speed, Desired Speed, Speed Limit, Acceleration, Forward Acceleration, the same Desired |
| 06 to 0a | Backward Acceleration, Desired, Lateral Left, Lateral Right, Lateral Desired |
| 0b to 10 | Friction: Forward, Backward, Lateral, Vertical Up, Vertical Down; Air Friction Multiplier |
| 11 to 18 | Turn Speed, Left, Right, Limit; Pitch Speed Up, Down; Turn Acceleration, Turn Deceleration |
| 19 to 20 | Slope Upward, Downward; their Limits; Desired; Movement Aligned |
| 21 | Jump Height |
| 22 to 25 | Forward Speed Limit; Maintain Threshold, Allow Acceleration, Set Limit To Current Speed |
| 26 to 29 | Limits: Backward, Lateral, Vertical Up, Vertical Down |
| 2a to 31 | Speed: Forward, Backward, Lateral, Left, Right, Vertical, Up, Down |
| 32 to 36 | Desired Speed: Forward, Backward, Left, Right; Stopping Force |
| 37 to 3e | Input: Forward, Backward, Left, Right, Movement, Turn Left, Turn Right, Turn |
| 3f to 46 | the same eight as Raw Input |
| 47 to 4c | **Terminal Velocity, Gravity**, Gravity Multiplier Aligned, Perpendicular, **Enable Pitch Control**, Enable Air Jump |
| 4d to 52 | Hover Height, Desired, Spring Height Limit, Spring Constant, Force Limit, Drag |
| 53 to 55 | Fall Damage Distance Min, Max, Splat |
| 56 to 5b | Altitude Buffer, Limit, Forward Speed Min, Decay Rate, Pitch Down Min, Forward Speed Min to fill it |
| 5c to 63 | Altitude Change, Walk Mode, Terrain Orient, No Collision Rotate, Pitch Speed Limits, Roll Limit, Roll Speed Limit |
| 64 to 69 | Always Face Camera, Max Facing Angle, three for the action camera, Ground Snap Distance |
| 6a to 6d | Speed Conversion To Forward: Rate, Ratio, Value Max; Angle Between Facing And Direction |
| 6e to 72 | Underwater Walk, Water Walk, Disable Swimming Deep, Ground Collision Feedback, Idle Transition Speed Max |
| 73 to 7b | Energy gains, Worldspace Vertical Speed (77), four energies (78 to 7b) |
| 7c to 81 | Ground Distance, Z Position, Z Position Max, Altitude Change Effective, Gain Rate, Reset Height |
| 82 to 86 | Forward acceleration has its own limit, that limit, mouse-look pitch, share of speed-ups, share of slow-downs |

## 7. What Castlemist uses now

One mover (`src/world/mover.cpp`) moves the "Movement" player and the walk mode of the Map Window. It
has no window, and it moves in fixed steps, so 30, 60 and 144 pictures a second give the same way. The
numbers of a mount are read from its package (types 298, 304, 305, 303). Only what stands in the program
itself is a constant in our code.

| What | Before | Now |
|---|---|---|
| sideways on foot | at most 280 | 180 |
| two keys on foot | 45 degrees | 40 degrees |
| a jump on foot | rises for 0.35 s | 0.294 s, 56 inches high |
| a jump on a mount | the same 0.35 s | from its jump height and gravity |
| fastest fall | none | 1024, or the mount's own |
| start speed on foot | 105 | 294, or 210 in combat |
| full speed on foot | at once | in 0.2 s, by the rule of section 1 |
| a mount stops by | a wrong setting, or a guess | stopping force and friction |
| a mount speeds up by | one plain setting | the setting with its curves, less friction |
| top speed of the skimmer, the roller beetle | 1000, 1800 | 550, 610.9 |
| a mount walks at | 0.16 x forward | its own factor |
| a mount turns | the same at every speed, after 0.25 s | by speed, with its own turn acceleration |
| a side key on a mount | moves it sideways | turns it, and it runs that way (LIKELY, 80 %) |
| pitch control and hover height in the trees | count as 0 | read from the settings |
| a mount on a hill | tilts at 90 degrees a second, never to a side | follows as a spring with the numbers of its blend tree (step 19: most forward, back and sideways, and the stiffness) |
| a fidget | every 10 s | by chance, after 5 to 20 s |
| walking on a map | 300, in every direction | 294, 180, 105, or 80 with Ctrl |
| gravity, jump, fastest fall on a map | 2800, 145 inches, none | 1300, 56 inches, 1024 |
| steepest slope on a map | no rule | over 50 degrees it does not carry you, and you fall along it |
| the body on a map | no body: three rays from the eyes, 18 away from walls | a capsule 70 high, radius 24, 1.6 away from everything |
| the highest step on a map | 12 | 24, if the same prop has nothing higher near it |
| steering in the air on a map | in every direction at once | the same rule as on the ground |
| eyes on a map | 120 over the ground | 56: 0.8 x the body's height, at least 40. Before the height of 70 was known the camera note had 42.4, from 53 |
| steps and landings on a map | the eye jumps | it eases by 20 x time, and dips after a landing at over 500 |
| water on a map | none | you swim: feet at most 41.6 inches under the surface, and falling in leaves 35 % of the fall speed ([gw2-engine-legs-and-collision.md](gw2-engine-legs-and-collision.md) 1.7) |
| gliding on a map | none | 294, 390, 80 and 110 down |
| mounts on a map | none | all ten with their moves |
| looking around on foot | 0.18 degrees a pixel, up to 85 | 0.12, up to 72 |
| field of view on foot | 65.9 degrees | the same, or the game's 50 as a choice |

The tests run the rule for all nine mounts of the archive and compare them with the table of section 4.

**What is still ours, not the game's**

| Value | Ours | Why |
|---|---|---|
| how the capsule finds what it touches and gets off it | our own geometry | the game leaves that to a physics library |
| sliding down a slope that is too steep | what the slope takes from the speed is gone. With no key down the rule of the air also brakes, so it starts slowly: 280 inches in 1.6 s at 55 degrees | OPEN: if the game keeps the full speed of the fall, it slides faster |
| up a step | the round bottom rolls over the edge, half as fast ahead | the game puts a ramp of 45 degrees there |
| back to the last safe place | after 1 s over no ground, or with the ground over you and nothing under you | the program has no rule for it |
| moving platforms, sliding ice | left out | the rules are known ([gw2-engine-legs-and-collision.md](gw2-engine-legs-and-collision.md) 1.5 to 1.9) |
| the border of a map | the map's box, 128 inches in | the game's rule; that a ground square is 128 there is LIKELY |
| put into a place too narrow for the body | out on the near side, or up when a wall is in between | the physics library does it in the game |
| the top speed of a swimmer | the run speed, 294 | the server sends it |
| the body of a mount on a map | the player's capsule | the size of a mount's body was not read |
| the eye of a rider on a map | 36 inches higher than on foot | the game never looks through a rider's eyes |
| a mount you get on | has a full bar | simple |
| the other guesses about moves | marked "guess" in `src/world/travel_numbers.h` and in "The moves" of section 4 | |
| "fast" walking on a map | 1800, the wheel changes it; it is set down over dips | only to get around |
| steps of a mount | 240 a second | the game's own step for mounts was not read |
| the speed of a mount on a slope | the hill neither pulls nor brakes it | how the two parts of gravity act there is OPEN |
| masteries, skills and effects | in the "Movement" player they count as off. In the walk mode of the Map Window what a mastery adds to a move is on | nobody has them in a viewer; on a map you want the whole move |

**What this would change in exports.** Nothing was changed there. In meters, with 1 inch = 0.0254 m:

| Place | Now | The game |
|---|---|---|
| `GW2Animator.cs`, place of a gliding clip that has no speed of its own | 3 m/s | 7.47 forward (294), 9.91 leaning forward (390), 2.03 leaning back (80) |
| `GW2Animator.cs`, "this is a jump" and "this is a fall" | 0.6 and -2 m/s | a jump starts with 9.7 m/s (382). The two are switches for VRChat's own jump, so they can stay |
| `GW2Mount.cs`, speeds of the warclaw's walk, run and sprint clips | 1.5, 3.5, 6 m/s | it walks at 4.37 (172) and runs at 17.46 (687.5). Ours fit VRChat's own speeds |
| `GW2Mount.cs`, speed of a run to a place | 5.5 m/s | 17.46 |
| a VRChat or Unity world | we write no player speeds | run 7.47, sideways 4.57, walk 2.03 m/s; gravity 33 m/s², 3.37 x Unity's; jump 9.7 m/s |
| Blender | clips only, with their own speed | nothing changes |

## The owner can settle these

| Question | What to do in the game |
|---|---|
| How fast do the turn keys turn you? | on foot, hold "turn left" and time one full turn. 1.5 s means 240 degrees a second, 3 s means 120 |
| How high is a step you can walk up? | walk without jumping against boxes and stairs of different heights. The highest you still climb is the step height; about half a human's knee is our guess (16 inches) |
| How wide is a character? | walk through ever smaller gaps next to a ruler of known width (a guild hall decoration). The smallest that lets you through is 2 x the radius; we expect about 36 inches |
| Is a small race as wide as a big one? | the same gap with an asura and a charr. If both pass, the size is the same for all |
| Fall damage from 1200? | jump down from ever higher places on foot. No damage under about 1200 inches (4 human dodges long) means we are right |
| What does a plain mount jump reach? | tap jump on a raptor next to a wall, then on foot. Twice as high means the raptor's 110 is right |

## How it was read

The settings, packages and modifiers were read from the content packs with small scripts, and the
program's loader told what each place is. The rule of section 4 was then run for each mount. The
scripts are not kept; the addresses and places above are enough to repeat it.
