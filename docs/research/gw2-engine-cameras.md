---
id: gw2-engine-cameras
type: research
title: "The game's cameras: the player's camera as a recipe, mounts, vistas, previews, spectator, shake"
topics:
  - terrain-world
  - animation
  - visual-effects
confidence: high
validation: partially-validated
provenance:
  - "2026-12-30 reading of the 64-bit client's text: WvCamera, WvCameraTweaker, WvContext, DynamicCamera*, DCCamera*, CinCli*, HdPaperDoll, CaPaperDoll, ScnCharCreate"
  - "2026-12-30 counts over the archive: content types 7, 52, 136, 180, 181, 183, 257, 298 and 334, and the tracks of 1,405 cinematic files"
implementation:
  - src/ui/map_window.cpp
  - src/ui/map_window_live.cpp
  - src/ui/map_window_flight.cpp
  - src/format/vista_flights.cpp
  - src/render/world_camera.cpp
  - src/world/follow_camera.cpp
  - src/ripper/travel_figure.cpp
  - src/ui/map_window_body.cpp
  - src/extract/cinematic_play.cpp
  - src/ui/cinematic_player.cpp
  - src/render/gw2bgfx_view.cpp
  - src/world/live_place.cpp
samples:
  - fileId:338843
  - fileId:155504
---

# The game's cameras

Lengths are game units (about an inch). In the game **z grows downwards**; "up" and "above" below mean
what they always mean. `dt` is the time of a frame in seconds, `clamp(a)` is a kept between 0 and 1.
Addresses are of the client read on 2026-12-30; names of parts are our own labels unless in quotes.

Grades: **PROVEN** (read in the client, and counted in the archive where there is something to count),
**LIKELY**, **OPEN**. A line without a grade is read in the client.

The short answers:

- The player's camera is a small set of rules with fixed numbers. Section 2 is the whole recipe.
- Mounts use another, newer camera system, with one camera object each (section 4).
- **A vista's flight is an ordinary cinematic file.** The archive has them, and place alone tells which
  flight belongs to which vista (section 6).
- The preview windows and the character creation screen each have fixed numbers per race (section 7).

## 1. How it is built

One camera manager (0x1426a0568) holds two camera states, the normal one and one for debugging, and 19
small **controllers**. One controller is active at a time. Each frame it says what is *wanted* (distance,
angles, look-at point); the state then moves towards that (0x140994d80). Over it sits a newer system,
"dynamic cameras" (content type 180). Its default object `BqzV0.Gmo8P` just passes the old camera on.

Parts of the game raise and drop numbered flags (0x140992440). The first raised flag in the order of this
table wins (0x1409a5300):

| Flag | Update | When | What it does |
| --- | --- | --- | --- |
| 3 | 0x140996370 and two more | debugging | not reached in play |
| 1 | none | OPEN: one event of the game screen (0x1402abb40) | the camera stands still |
| 16 | 0x140999660 | spectator, free | 650 units/s, 1,200 more with the fast key, up and down × 0.75, ease rate 1.75 |
| 14 | 0x1409992f0 | spectator, fixed place | section 8 |
| 13 | 0x140998cc0 | spectator, follows a player | goes to another player in 1 s |
| 15 | 0x140998850 | some leaps and shadowsteps (0x141296df0, 0x141297000) | keeps the view calm while the body jumps |
| 8 | 0x140998210 | the world map opens | distance to 1,000, pitch to −90°, rate 5 |
| 11 | 0x1409985a0 | you man a turret of your own | |
| 2 | 0x1409960a0 | defeated | after 5 s it circles by 0.04 rad/s, distance 150 to 700, pitch −15 to −45° |
| 4 | 0x1409976e0 | downed | rate 1.2, tilts 6° to a random side |
| 10 | 0x1409984a0 | no caller in this build | |
| 12 | 0x140998710 | no caller in this build | a close view: distance 30 to 150, start 85, field of view 50° |
| 9 | 0x140998350 | a mouse button is held to turn | |
| 5 | 0x1409977d0 | a locked target (0x141436590) | looks at both; behind a feature switch |
| 6 | 0x140997e50 | the body turns (0x14142fae0) | goes behind the character |
| 7 | 0x140998100 | the game turned the body itself, and 0.5 s after | follows the facing, rate 8 |
| none | 0x140997650 | else | the normal follow camera, rate 1.5 |

- **Swimming and gliding have no camera of their own.** No flag and no type 180 object was found for them.
  Swimming only adds the water rule of 2.8.
- **Talking has no camera of its own.** No part of the dialog code calls the camera. Story talks with
  camera cuts are cinematics (content type 41, "limited cinematic").
- **Action camera:** LIKELY no other camera, only the mouse kept in turning mode (flag 9). OPEN: its key
  was not followed through the input code.
- Skiffs, siege weapons with seats and mounts are "riding" objects and use section 4.

## 2. The player's camera: the recipe

Everything needed to build it is here. The order is the order of a frame.

### 2.1 What is kept

Wanted: yaw, pitch, roll, distance, field of view. Now: the same five. Two points, each wanted and
smoothed: **look-at** and **eye**. The time since the last turn by hand. Start: pitch −13°, distance as the
player left it. Forward is `(cos yaw · cos pitch, sin yaw · cos pitch, −sin pitch)`; a **negative pitch looks
down**, so the camera is above the character.

### 2.2 Turning

| What | Value |
| --- | --- |
| Mouse | 0.12° for each mouse step × "Rotation Speed" (50 to 200 %, default 100) |
| Keys or stick | yaw 90°/s, pitch 60°/s, both × (stick value)² |
| Pitch limits | −72° to +72° |
| "Invert Camera Y-Axis" | off |

A turn by hand counts at once. When the game turns the camera (behind the character) the angle goes the
short way round by `clamp(rate · dt)` of what is left, rate 1.5. The camera follows the character's facing
only when at least 0.25 s have passed since the last turn by hand, and never with "Use Free Camera" on.

### 2.3 Distance

- 100 to 600. One wheel click = `83.333 / (7 − "Zoom Sensitivity")`. The slider is 0 to 6, default 6, so
  a click is 83.3 units: six clicks from one end to the other.
- **The wheel works at once** (0x1409a5b00). Changes the game makes ease in by `clamp(1.5 · dt)`.
- One more click in at the shortest distance is **first person** ("Enable First-Person Camera", on):
  distance 5, the body hidden. One click out leaves it.
- A map can bring other limits, see 2.9.

### 2.4 The look-at point

    up   = max(40, 0.8 · height)                               height of the body's collision shape, 40 at least
         + 30 · near / 40                                      "Vertical Position Near", 0..40, default 24: +18
         + 0.25 · (far / 40) · max · (d / max)³                "Vertical Position Far",  0..40, default 20: +75 at 600
    side = −40 · side / 20                                     "Horizontal Position", −20..20, default 0

`d` is the distance now and `max` the longest one. The server sends the height of the collision
shape with each character, so its number is not in the archive. **Use 53** (LIKELY, 75 %): the preview's body heights
of section 7.1 divided by the race factors below give 52, 53, 54 for Asura, Human and Norn (Charr, who stoop, 46). It is
then the same for every race, and the point is 42 + 18 = 60 above the feet when near and 135 at 600.

With **"Adjust Camera to Character Height" on** (it is off) the real body counts: the height is multiplied by the
size of the body and by 0.71 Asura, 1.6 Charr, 1.32 / 1.25 Human and Sylvari, 1.77 / 1.62 Norn (male / female). The
second line becomes `30 · (near / 40 − 0.6)` × the same factor, so the slider adds nothing at its default.

In first person (nearer than the shortest distance) neither slider counts: the point is the first line alone.

A downed character has half the first line (LIKELY: the switch for it is not named). When something is in the way
and the camera comes nearer, the part above the base point shrinks with it: × (distance now / distance wanted).

Looking up or down moves the point along the flat view direction:

- down by more than 0.4 of the limit: forward, growing with the square, to `max(50, 0.2 · d)` at the limit;
- up by more than 0.25 of the limit: back in the same way, to `max(50, 0.25 · d)`.

Jumps and falls (0x14099c970), with `h` the height of the feet over the ground:

- `h` under 300: the point is lowered by `0.5 · h · (1 − h / 300)`, 37.5 at most. So the camera goes up
  about half as fast as the jump at first. Over 300 it goes along fully.
- After a landing at more than 500 units/s the point dips by `0.07 · speed`: down during the first 20 %
  of 1.2 s, back during the rest.

Slopes need no rule: the camera never tilts with the ground, and the smoothing of 2.5 rounds the steps.

### 2.5 The eye, and smoothing

    eye = lookAt − forward · d

Look-at and eye then each move by `clamp(20 · dt)` of the way that is left. They **jump** instead when the
way is longer than 5,000 units, or 150 with "Enable Camera Teleportation" on (it is off). So a shadowstep
is a quick glide of the camera, not a cut.

### 2.6 Walls and ground (0x14099e020, 0x14099dd30, 0x14099dae0)

1. The point the character stands for (the base point) is first swept **up** to the look-at height, so a low
   ceiling lowers it.
2. A **sphere** is swept from there to the eye. Its radius is that of the circle round the corners of the
   near plane, + 1, at most 22. Ground, walls and props with collision stop it; your own mount does not.
3. On a hit the distance is cut **at once** to the hit less 0.0125.
4. When the way is free again it grows back by `clamp(1.5 · dt)` of the rest: about half a second for half
   the way.

"Collision Sensitivity" (0 to 9, default 1) makes the camera ignore thin things. 0 is the plain sphere. From 1
on, 15 lines run beside the middle one: 5 across at −88, −44, 0, 44, 88 and 3 up at 0, 44, 88, the outer
columns starting 16.5 and 44 units further ahead. The camera comes nearer only when the middle is blocked
**and** at least `slider + 6` of the 15 are blocked too.

**What becomes see-through:** only your own character. Full from 45 units on, `(d − 10) / 35` between,
hidden under 10 (0x140995ea0). No wall or tree fades in this code.

### 2.7 Field of view, near and far

- "Field of View" is **vertical**, 25° to 70°, default 50°. On foot nothing changes it: not speed, not zoom.
  A change of the slider or by a map eases by `clamp(4 · dt)`.
- far = the draw distance of the map (0x140cde3a0).
- near = `far · 0.000596 · 50° / fov`, at most 25.

### 2.8 Water

Eye and look-at stay on the **same side** of the surface: both are kept `2 · sphere radius` away from it
(0x14099cea0, 0x14099d5f0). Over a depth of about 5 units the camera changes from one side to the other, so it
never shows the line of the surface across the picture.

### 2.9 Camera settings of a map or a fight (type 136)

The server can hand over a type 136 object (0x1412664b0): shortest and longest distance, field of view in degrees
and a time in ms. The place between shortest and longest is kept in share, and the change is a critically damped
spring with `w = 2 / time`. The archive has 64 of them; no content object names one, so only the server knows
where they are used. Common: 200 / 900 / 61.9° / 1.5 s. The widest reaches 5,000 units (`tB+kk.jKmtG`).
The server can also hold side, height, pitch, distance and zoom at a value (0x141266520), or push the view aside
for a while (0x141260320).

### 2.10 The recipe in one block

    turn yaw, pitch by hand, or ease them by 1.5·dt
    d_want = clamp(wheel, min, max);  first person: 5
    d      = wheel moved ? d_want : d + (d_want − d)·clamp(1.5·dt)
    look   = feet + up(d) + side(d) + lead(pitch, d) − jump(h) − dip(landing)
    look   = swept up from the feet by the sphere
    d      = min(d, sphere sweep from look towards the eye)          // in at once, out through the line above
    eye    = look − forward(yaw, pitch)·d
    look, eye move by clamp(20·dt); further than 5000: jump
    fov moves by clamp(4·dt);  near, far from 2.7
    body alpha = clamp((d − 10)/35)

For **VR** use only 2.4's base height, 2.6 and 2.8: no eased turns, no lead, no dip and no shake.

## 3. Shake

| Kind | Where it comes from | What it does |
| --- | --- | --- |
| jolt | 6 fixed strengths (0x142162400): 5, 10, 10, 0, 10, 25 units; hold 0.1 or 0.2 s; fade 0.1 to 0.3 s | a new random offset each frame, fading with the square; used when characters are hit (0x1411472d0) |
| rattle | effects: type 183 objects of kind 8 | the strengths of all that go on are added and given to the jolt. See below |
| **spring** | effects: type 183 objects of kind 9 (0x141368f80), 75 in the archive | the view is pushed and swings back |

A spring: `a = −k·x − c·v`, in steps of 1/60 s at most, over when it is under one unit and slow. All 75 read:

| Field | Meaning | Range | Middle one |
| --- | --- | --- | --- |
| +0x00 | damping c | 3 to 60 | 20 |
| +0x04, +0x08 | direction, side and up | −1 to 1 | |
| +0x0c | 1 random direction, 2 weaker with distance as `1 − r²/R²` | | |
| +0x10 | start speed | 6 to 3,500 | 400 |
| +0x14 | reach R; nothing beyond it. Measured from the player, not the camera | 90 to 20,000 | 600 |
| +0x18 | stiffness k | 75 to 2,625 | 600 |

**A rattle in full** (corrected 2026-12-30: we had a smooth line through random points here; effects do not use that).
The strength goes to its peak, falls to the level it holds, holds, and dies out, each in its own time and each eased (a
spring that does not swing over). Every frame the eye gets a new random offset to the side and up, from -0.5 to 0.5 x
the strength, x 1.2 x (camera distance / 600, the farthest zoom). The point it looks at stays. Beyond the reach there is
none, measured from the player. READ, 0x1413587a0, 0x141358ab0, 0x14099b400, 0x140999b10, 0x14099d860. A spring's push is
not made smaller by the camera distance.

The middle spring moves the view by about 10 units and is hardly seen after half a second. "Enable Camera Shake" turns all of it
off, "Disable Player Camera Shake" (on) turns off what players and their pets cause.

**Who shakes, counted 2026-12-30.** 264 effects hold a shake, their own or in a group (129 rattles, 75 springs as last
children), and 3,050 skills use them. Map files name none of them, and the client starts none by itself for what a walker
does, with one exception: the program of the **siege turtle** (`tbPUM.LlF7+`) starts `tbPUM.VxOWz` as the turtle lands after
its hop, as it gets into more than 65 units of water, and as it comes back to 50 or less. That is one spring: damping 20,
stiffness 800, speed 400 upward, reach 200, weaker with the distance. Everything else is started by the server. PROVEN from the content.

## 4. The newer cameras: mounts, seats, some skills (type 180)

95 objects, all read. A camera has **values** with a lowest and a highest setting, **states**, **behaviours**
and **springs**. The names are the client's own.

- Values: FOV, Zoom Distance, Mouse Sensitivity, Eye Horizontal Offset and its Adjust, Eye Vertical Offset with
  Near and Far, the same five for Look At, Motion Blur, Subject Opacity.
- States of nearly all: "Mouse Look", "Turning Mouse Look", "Stationary Keyboard Turn Follow", "Default" (it
  moves), "Fall Back". They only say who turns whom.
- Mouse 0.12° a step, pitch −70° to 70°. **One wheel click is 10 % of the range.**
- Springs with `damping = 2 · zeta · √(k·m)`, steps of 0.001 s: turning k 700 while moving and 925 standing, mouse
  look 10,000, position 1,000, zoom 100, FOV 150 (zeta 1.1), offsets 25, motion blur 150.
- Height: the eye's offset goes from its low to its high value with the **square** of the zoom.
- Speed: motion blur, and on some FOV, grow with the forward speed as a share of the fastest.
- Walls: the same 15 lines as in 2.6 and the same slider (0x141347ba0).

| Who | Camera | Zoom | Eye height | FOV |
| --- | --- | --- | --- | --- |
| Raptor and three more | `yONlx.MlXLm` | 150 to 800 | 20 to 60 | player's |
| Griffon | `nYWex.lZywZ` | 150 to 800 | 10 to 50 | player's |
| Skyscale | `soUQE.GILTI` | 150 to 800 | 10 to 50 | player's |
| Jackal | `+ILhx.ou1Hd` | 150 to 800 | 35 to 75 | player's |
| Warclaw | `C3dJ5.eikVI` | 150 to 800 | 10 to 50 | player's |
| Roller beetle | `Tgce8.9HEpI` | 180 to 800 | 30 to 100 | player's |
| Siege turtle, driver | `tbPUM.8eG4Q` | 150 to 800 | 80 | player's |
| Boosts (skills, type 158) | `L3J6E.0fy4k`, `tbPUM.M+Gfq`, `tbPUM.UtKJp` | up to 850 | | 80 to 100, 100 to 120, 150 to 180 |

A dash or "player's" means the camera leaves the value alone. Who uses them: riding objects (type 298) at +376, +600, +824, +1048 and +1272, one for each seat; skills (158) and items (64).
The mount names are LIKELY: from the skins that share the object. "Mount: Enable Camera Roll" switches the tilt.
Type 181 (22 objects) says how to change from one camera to another; `yONlx.02seE` is the usual one.

## 5. Cinematics

A cinematic is a type 7 object: +48 its file, +56 flags, +64 the texts. There are 1,490 with 1,405 different files.
Tracks and angles are in [gw2-cinematic-tracks.md](gw2-cinematic-tracks.md). Flags of the object: 1 keeps the map's sound,
16 another sound mode, 0x80 stays on the last picture, 32, 2, 8 and 0x100 are OPEN. Skip and cancel buttons
come when the mouse moves and go after 2 s.

## 6. Vistas

**PROVEN.** A vista on the map (type 52, kind 3; 553 of them) holds no link to its flight. The server sends the
number of a type 7 cinematic (0x1412c3670), and the client plays that file over the open map.

The flights are in the archive. How to find them (`format/vista_flights.h`, `world/vista_flights.h`):

1. Type 7 objects whose flags hold 16 and nothing above it (16, 17, 24 or 25): **561** files.
2. The file names its map as text (`Map\...\name.amap2`); the map object (type 45) has the same name at +176, the
   folder at +272 and its file at +104. Maps that were changed later have a name with something added
   (`WvWCenter`, now `WvWCenterWallChange10_19`; `ValleyArchMega`, now `ValleyArch`), so one name may begin the other.
3. On one map, each vista belongs to the flight whose camera path comes nearest to it, each flight to one place. The
   nearest pairs go first; maps of the same name before those of a kin's, and what is left over last, by folder.

| Check | Result |
| --- | --- |
| Vistas | 553 |
| with a flight that is **sure**: the name fits, it is under 5,000 units away, and the next flight or vista is 1.5 times as far | 520 |
| with one that is our **guess** | 31 |
| without | 2 (1424 and 1443, one place on a World versus World border map) |
| Against the first list, made with exact names only | 440 of 475 the same; the other 35 rows gave one flight to several vistas |
| Maps whose vista and file numbers run in the same order | 24, with 178 pairs; 9 out of order, all of them far nearer than the next |
| Nearest point of the path is in its first sixth | 390 of 478: a flight starts at its vista |
| Vistas under 500 units with x and y swapped (a test that must fail) | 66 instead of 236 |

Reading and pairing them all takes about half a second on one thread, so nothing of it is kept in the index: the Map
Window does it once for an archive, after the markers are on show.

A flight has one camera (35 have 2 to 4, with a cut list), one sound and one colour fade of 1.5 to 3 s in and out. It is
16 to 21 s long (20 s: 275, 18 s: 157). The camera path has 2 to 12 points, mostly 3 to 7, and is 8,900 units long in the
middle case. The field of view moves in 291 of 491, is fixed at 75° in 109 and at 45° in 45. 50 use roll.

**The fade is white.** The client lays the colour filter over the finished picture as one plain colour (0x140a66b80):
tracks 9, 8 and 7 are red, green and blue, track 22 how much of it. Property 7 picks another way to mix, which no flight
uses. In 539 flights the colour is white, in 10 black, in 6 another; most other cutscenes fade from black.

Two flights blur what is far away (screen effect, 1632388 and 1726342), and 28 have an image group without keys.

Example: file **338843**, vista 1386 on map 15 (its neighbours 338838 to 338846 are the other eight vistas of that
map, one for one).

OPEN: which flight the server really names for the 31 guesses. One look at each in the game would settle it.

## 7. Previews and character creation

### 7.1 Hero panel, equipment preview, change appearance

The window has its own small scene (0x140577b90, 0x140579040; change appearance 0x14040a260, 0x140408cb0). The camera
stands **level, straight in front**, and never tilts. It looks at the body's axis.

- Field of view: **0.3 rad (17.2°) across the diagonal** of the window. Half the height at distance d is
  `tan(0.15) · d / √(aspect² + 1)`, half the width is that × aspect.
- far 5,000, near far / 512 = 9.8.
- The body is moved down by 0.85 × its offset: the eye is that high above the feet. The **anchor** says where the eye's
  height lies in the window, counted **from the bottom** (0.5 is the centre). The window coordinates of the client run
  upwards; its code for the clip box turns them over. Read this way every race has 13 to 17 units free under its feet.
  Read from the top, the feet would be cut off.
- The Equipment Preview's window is 494 × 670 (set at 0x1406c0b45), so its shape is 0.737.

| Race | Distance, item preview | Distance, hero panel and makeover | Anchor, item preview | Anchor, other two | Offset |
| --- | --- | --- | --- | --- | --- |
| Asura | 310 | 310 | 0.52 | 0.46 | 37 |
| Charr | 580 | 510 | 0.54 | 0.51 | 73 |
| Human | 435 | 360 | 0.69 | 0.69 | 70 |
| Norn | 555 | 510 | 0.73 | 0.67 | 96 |
| Sylvari | 435 | 360 | 0.62 | 0.62 | 64 |

Tables at 0x141b2b0e0, 0x141b2b120 and 0x141aff008; the order of races is proved by a switch with a named error in the same
code. Dragging turns the body by 0.003 rad a pixel at once, and it spins on a little when you let go. Turns by a button ease
over 0.2 s. Dragging up and down only matters for gliders. No zoom by the wheel was found in the doll's code.

### 7.2 The character creation screen

It is **not** the preview camera. It is a cinematic (0x14029a9c0): one file for each profession (one has two), painted layers with the real
body among them. All ten have the same camera (**PROVEN**, 10 of 10 files, for example 155504):

- Eye at (−170, −35, −75.5), yaw 0 (looks along +x), pitch −10°, field of view 55° vertical. Nine have a roll of 1°.
- The body stands at (0, 0, 0). Its yaw starts at −80° and is the player's turn.
- The program sets these values of the scene each frame: `dollax`, `dollay`, `dollaz`, `dollayaw`,
  `dollapitch`, `dollascale`, and on the race page `posx`, `posy` from the mouse, which move the painted layers.
- **All races are made about equally tall:** scale 1.4 Asura, 0.9 Charr, 1 Human, 0.75 Norn, 1 Sylvari, times the
  scale of the chosen height. Charr stand 10 lower.
- On the **face page** the body comes to the camera instead of the camera to the body, and the height no longer counts:

| Race | x | y | z (down) |
| --- | --- | --- | --- |
| Asura | −60 | −10 | −2 |
| Charr | −50 | −6 | 14 |
| Human | −115 | −22 | 2 |
| Norn | −115 | −22 | 2 |
| Sylvari | −115 | −24 | 4 |

  Every move is a critically damped glide of 0.5 s (`w = 2 / 0.5`).

## 8. Spectator cameras of PvP (type 334)

128 objects. +0x28 is the place of the eye and +0x30 the place it looks at, each a type 257 object with its points
at +0x48. All 128 read well: the eye is 420 to 950 units above what it looks at, 960 to 1,950 away, and looks down
by 18° to 42° (from the second to the ninth tenth). No content object names one; the server gives the number.
The player may turn the view freely; a move into a player's own view takes 1 s.

**The maps, found 2026-12-30.** The 128 lie in 17 content folders, the part of the name before the dot, and a folder
holds one arena. The places of a folder were tried on the ground and props of every PvP map: does the point it looks at lie
close over something one can stand on, and is the way from the eye to it free? For each folder one map fits far better than
all others, and pictures from the places show the arena well. PROVEN for 127 this way.

| Map | Folder |
| --- | --- |
| 549 Battle of Kyhlo | `xD7fp` |
| 554 Forest of Niflhel | `azIDe` |
| 795 Legacy of the Foefire | `NRwvu` |
| 875 Temple of the Silent Storm | `bEw7/` |
| 894 Spirit Watch | `TfTD0` |
| 900 Skyhammer | `VzRwB` |
| 984 Courtyard | `8jo9f`, `cvwAF` (the same five again) |
| 1011 Battle of Champion's Dusk | `lAGe9` |
| 1163 Revenge of the Capricorn | `13Mrf` |
| 1171 Eternal Coliseum | `QXyrQ` |
| 1200 Hall of the Mists | `D9m+X` |
| 1201 Asura Arena | `rAilT` |
| 1305 Djinn's Dominion | `Xw/1f` |
| 1328 Auric Span | `eZeFu` |
| 1561 Sunjiang Backstreets | `lJDv2` |

Left out: the only view of folder `6YQDF`. It is a copy of the first one of Sunjiang Backstreets, and nothing says that a map
of its own goes with it. So 122 different places are left.

## 9. Castlemist beside the game

| Ours | In the game | Where |
| --- | --- | --- |
| Map Window: field of view 1.15 rad = 65.9° | 50° by default. Ours makes everything look 1.4 × farther | `src/ui/map_window.cpp:368` |
| Look: 0.0032 rad = 0.18° a pixel, in Fly and Walk | 0.12° | `src/ui/map_window.cpp:57` |
| Walk, with a body: the camera of chapter 12. Without one: first person only | 2.3 to 2.6 | `src/world/follow_camera.cpp` |
| Walk: the eye is 120 above the ground | the look-at point is 0.8 × the body's height, and 42 to 75; first person sits there | `include/castlemist/world/walk.h` (`WalkParams`) |
| Walk: pitch to 85° | 72° | `src/ui/map_window.cpp:161` |
| Walk: the wheel changes the distance with a body on show, else how fast Shift is | the distance | `src/ui/map_window.cpp` |
| Walk: the eye follows a step or landing at once | eases by 20 · dt, dips after a fall | `src/world/walk.cpp:257` |
| near = far × 0.00005, 0.05 to 20: 2 at far 40,000 | far × 0.000596, at most 25: 23.8 | `src/render/world_camera.cpp:12`. Ours is right for flying close to things; its depth is coarser far away |
| "Follow me", through my camera: the game's own eye, direction and field of view | the same. Its zoom and wall rule come along for free | `src/ui/map_window_live.cpp:192` |
| "Follow me", move along: a fixed offset; goes through walls; looks 60 over the feet | 2.4 and 2.6 | `src/ui/map_window_live.cpp:196`, `:205` |
| "Follow me", start: far enough for a ball of 220 round the head | 100 to 600 behind | `src/ui/map_window.cpp:698` |
| Cutscene player: position, angles, vertical field of view and curves | the same | `src/extract/cinematic_play.cpp:155` |
| Cutscene player: cameras that follow a target only move along their path (five in the archive) | they turn to the target | `src/ui/cinematic_player.cpp:183` |
| Cutscene player: far plane 60,000 on a map | the map's own draw distance | `src/ui/cinematic_player.cpp:48` |
| Vistas: a marker only | the flight plays | `src/ui/map_window_markers.cpp` |
| Character Creation and Game 1:1: 60° vertical, 3 × the radius away, a little from above and from the side | 17° across the diagonal, level, from the front, by race | `src/render/gw2bgfx_view.cpp:3566`, `:1423`, `:3106` |
| Model view: 0.9 rad = 51.6° | the same 17° | `src/render/detail/state.h:740` |

A wide view close to a face makes the nose big and the ears small. That is why a face in our creation view does not look
like in the game, even with the same numbers in the face.

## 10. What Castlemist could do with it, best first

1. **Play a vista from its marker.** Done: click a vista on the map and press **Play the flight** (Queensdale, vista 1386,
   file 338843). Not played: the flight's own sound and the two blurs.
2. **Walk like in the game.** Done 2026-12-31, see chapter 12.
3. **Game framing for characters.** A "Preview view" with 17° and the race numbers, and "Creation view" with a face button.
   Try a Charr and an Asura: both fill the window. Size: small.
4. **Small fixes to Walk:** 50° field of view as a choice, eye height by the body, 72° limit, 0.12° a pixel, smooth steps.
   Size: small.
5. **"Follow me" that stops at walls**, with the look-at rule of 2.4. Size: small.
6. **Mount view:** while walking pick a mount; zoom, height, wide view and blur at speed. Size: medium, after 2.
7. **Effects that shake the view.** Done 2026-12-30, a switch each, off at first: the Skill preview, the effect viewer (all
   264 effects) and Walk in the Map window (the siege turtle: the only one there, chapter 3).
8. **PvP spectator places** as ready views of the arenas. Done 2026-12-30: "View 1", "View 2"... among the markers of the 15
   maps of chapter 8.

## 11. What was read

| Part of the client | Functions | Read |
| --- | --- | --- |
| WvCamera | 241 | all |
| WvCameraTweaker, WvCameraSettings | 119 | all; most only hand back a number |
| WvContext | about 80 | nearly all |
| DynamicCameraManagerAdapter | 121 | about 50; the rest are lists and clean-up |
| DynamicCameraUtils | 62 | all |
| DCCamera, DCCameraManager, DCCameraState | 101 | about 70; the rest are lists and clean-up |
| GrCamera, CpCamera | 24 | all; no rule of the camera in them |
| CinCameraMgr, ScnCinema | 8 | all |
| CinCli parts | 107 | in outline |
| PoiCliContext | 25 | all |
| ScnCharCreate | 44 | the 8 that place the body |
| HdPaperDoll, CaPaperDoll | 212 | about 38: view, zoom and turning |
| Options page | 2 large ones | the camera part |

### Still open

- Which event raises flag 1, and how the action camera key works.
- The 31 guesses among the vistas (section 6); one of the 128 spectator places (section 8).
- The option number at +0x144 (default 30) has no slider; its use was not found.
- The height of the collision shape (2.4). One look at the running game's live place settles it: camera level, distance
  known, then eye height less feet height is the first two lines.
- Names of the mounts were not checked in the game. Nothing here was measured in the running game: a video of a zoom and a
  jump would settle 2.3 and 2.4 by eye.

## 12. The camera and the body of the Map Window

Since 2026-12-31 a body walks the map: nobody, a saved look, or a plain character. **Nobody compared it with the running
game.** The numbers of the camera are those of chapter 2; the moves are those of the walker, which this did not change.

### 12.1 The camera (`src/world/follow_camera.cpp`)

From the game: the distances and the click (2.3; on a mount 150 to 800, the beetle 180, a tenth a click), the look-at point
with both sliders at their defaults, the lead when you look up or down, the lowering in a jump, the dip after a hard landing
(2.4), the 20 a second it follows with (2.5), the ball of 22 swept up and then back, the 1.5 a second it goes back out with
(2.6), the fading body (2.6), and the two balls it stays away from the water's surface (2.8).

Ours:

| What | Ours | Why |
| --- | --- | --- |
| Through the water's surface | 8 a second | the game's change over 5 units of depth is a jump of 88 in a picture or two |
| How high a rider sits | 60 for every mount | the game takes it from the seat |
| Thin things in the way | they stop the ball too | the 15 lines of "Collision Sensitivity" are not there |
| The wheel | eases by 20 a second | the game's is at once |
| Out of the eyes, when a body is first there | goes back at the same 20 a second | there is no such moment in the game |
| In first person and on a mount | not lowered in a jump | the walker's own eye has it for the first; not read for the second |

Tests with made-up walls, slopes, a low roof and water: the eye is never nearer than the ball to anything, never under the
ground, and makes no jump while the body moves (`tests/test_world_follow_camera.cpp`).

### 12.2 What the body plays (`src/ripper/travel_figure.cpp`)

The states and blends are the game's animation machine of the race or the mount. What each asks for is picked here from what
the walker does. The clip is the one that counts most, on flat ground, at a wall and in the sea, human male. "Own": the
machine has no state for it, the server starts the clip in the game; so the state is ours and the clip the one with the
fitting name.

| Way | Doing | State | Clip |
| --- | --- | --- | --- |
| On foot | standing | Ground Idle | `ugmidle` |
| | moving | Ground Walk, Run or Sprint, and the way it goes | `ugmwalk f`, `ugmrun l`, `ugmsprint f` |
| | jumping | Air Jump, and the way | `uamjump`, `uamjump f` |
| | falling, then landing | Air Fall, then the change "Land" | `uamfall`, `uamland s` |
| | gliding | Air Glide, and the way | `uamgfall f`, `uamgfall l` |
| | swimming on the water | Water Surface Idle, Water Surface Swim | `uwmidle`, `uwmswim s` |
| | swimming under it | Water Idle, Water Swim, up, down and the way | `uwmidle`, `uwmswim f`; up `wwmbreach`, down `wwmdive` (no clip for bare hands) |
| Raptor | leaping | Own | `umaleap` |
| Springer | charging; high jump | Own; Mount Air Jump, then Fall | `ummability`; `ummjump`, `ummfall` |
| Skimmer | hovering; on and under water | Own; Mount Water Surface, Mount Water | `ummability`; `ummsprint f` |
| Jackal | blinking | Own | `ummdash` |
| Griffon | flying, flapping, swooping | Own | `ummglide f`, `ummgflap f`, `ummgdive f` |
| Roller beetle | boosting, drifting | Own | `ummability`, `ummslide` |
| Warclaw | dodging, pouncing | Own | `ummevade f`, `ummjumpb f` |
| Skyscale | flying, flapping, diving, climbing, dashing | Own | `ummglide f`, `ummgflap f`, `ummgdive f`, `ummwall`, `ummgldrollr` |
| Siege turtle | hovering | Own | `ugmhover` |
| Skiff | moving, boosting | Mount Water Surface Moving; Own | `ummrun f`, `ummsprint f` when fast; backward `ummwalk b` |
| Every mount | standing, moving, jumping, falling | Mount Ground Idle, Ground Moving, Air Jump, Air Fall | `ummidle`, `ummrun f` or `ummsprint f`, `ummjump`, `ummfall` |

- Steps 16, 17 and 23 of a blend tree wait for a movement modifier. They hear now which ones the mount wears. That gives
  the turtle its `ugmhover` (`tbPUM.ABB7X`) and the skiff all its clips: ahead behind `UvQS8.l2rB4`, backward behind
  `UvQS8.0m88E`. Those two change no number. The game's server puts them on; ours goes by the way it moves (LIKELY).
- The skiff's origin floats on the water (LIKELY). Its bow and rudder points and the foam of its wake are at that height,
  its deck 30 over it. Its gravity curve rests at a depth of 42, so that depth must count from a point further down.
- The griffon and the skyscale have no `ummjump` and `ummfall`: `ummjumpb f` and `ummfallb f` stand in.
- The machine of the usual jackal (model 1768278) is not in the list of file 184788. The one of model 1749707 is used: its
  skeleton has the same 126 bones.
- The rider plays the clip with the name of the mount's, as in gw2-engine-riding-and-gear.md.
- The lean in the water and on a flying mount is the walker's own way up or down. The middle it turns about is ours: 40 over
  the feet, 60 on a mount.

### 12.3 The rest

- The round shadow is a formula, not the game's picture 157438: radius 34 on foot and 75 on a mount, half dark, gone 400 over
  the ground, none in water. The radii are ours.
- Mounts and the glider wear the last skin clicked in Mounts and more, with its dyes (`src/ui/ride_picks.cpp`); without a
  click the first one of each. The list of machines in 184788 names only some skins: 9 of 83 raptors, 1 of 38 roller
  beetles, 1 of 61 warclaws. A skin it leaves out gets the machine of a listed one of the same mount. With it all 556 skins
  of the ten mounts have clips for standing, running and jumping, and a seat (PROVEN from the files; that the client takes
  the machine the same way is LIKELY).
- The first glider is the Basic Glider (model 958811, unlock 2) on the bone `cholsterback`. It has no clip: it is there in
  0.2 s (ours) and stands as it was made. Another skin hangs on the bone its effect names.
- Steps sound by the ground under the feet: the kinds of the map's hulls, put to the 19 words of the step sounds. Terrain
  that names no kind sounds like dirt. A kind of the terrain counts too.
- Dust, prints and splashes come from the same marks of the clips, by the ground 20 over to 20 under the feet
  (`src/ui/map_window_steps.cpp`). Water over the feet, up to 0.35 of the body's height, counts as shallow, more as wading.
  A kind that no word names leaves nothing. A print lies on the slope and stays where it was left. The footprints
  of legendary weapons are left out.
- A mount leaves what its animation listener says (gw2-engine-character-effects.md, "What each mount leaves"): steps of all
  its feet, dust or spray by the ground as it goes, and the effects of its moves (`src/extract/ride_trail.cpp`).
  Its steps take 0.001 to 0.006 ms of a frame, up to 0.4 ms at the moment something starts. A mount's list and models are
  read once, on a thread, in 0.2 to 1.1 s.
- The dust of feet and mounts fades where it meets the ground, as the preset particles do: it is drawn after the solid
  things and reads their depth. At 1920 x 1080 that measured no slower (0.8 to 0.9 ms
  a picture with it, 0.9 to 1.1 without: the runs differ more than the two ways do).
- Hips, knees and soles go to the ground of the map (gw2-engine-legs-and-collision.md 2.12), with one ray for each foot.
  They let go at once in water, in the air and on a mount, and come back from zero.
- Cost for the processor on a picture, the median in Queensdale and Crystal Oasis: feet 0.006 ms, dust and prints 0.04 to
  0.09 ms, standing or running.
- Plants before the camera: no code was found that fades or hides them for the camera (2.6). Tall corals and grass can stand
  before the body here too. OPEN: whether the game hides them another way.
- Right after a dive the machine shows `wwmalert` (the guard with a weapon) until the idle clip takes over, less than a second.
- What it costs, In-game, the card's time for a picture, with and without in turns, other builds running beside it: a body on
  the hill of Queensdale 0.2 to 0.5 ms, on a raptor 0.2 to 1.0 ms. In Divinity's Reach (17 to 27 ms) the difference is lost
  in the noise. With nobody on show the renderer does none of this.
- A saved look carries the weapon of its set on the back, also on a mount.
