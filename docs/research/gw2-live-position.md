---
id: gw2-live-position
type: research
title: Where the player's character is, from the running game
topics:
  - terrain-world
  - tooling
confidence: high
validation: validated
provenance:
  - Gw2-64.exe on disk (43,203,976 bytes, patched 2026-12-20), read without running it, 2026-12-29
  - Gw2.dat bytes read with Castlemist, archive patched 2026-12-20
  - Two public marker packs whose places players recorded in the game (TehsTrails, Nexploration), fetched once on 2026-12-29 and compared outside the repository
  - The Guild Wars 2 wiki, API:MumbleLink, read 2026-12-29
implementation:
  - src/world/live_place.cpp
  - src/ui/map_window_live.cpp
samples:
  - fileId:192711
---

# Where the player's character is, from the running game

The game writes the place of the character and of the camera into a small named piece of shared
memory, the MumbleLink block, for other programs to read. The Map Window's **Follow me** reads it.
Nothing else of the game's process is opened, read or changed.

"Program" below: read in the program file on disk. "Wiki": from the public documentation.
**No live game was read for this note.** Nobody has yet stood in the game and looked at the Map
Window: that is the one check left.

## Who makes the block: the reader

Proved in the program (addresses with imagebase `0x140000000`).

- The game only **opens** it: `OpenFileMappingW` at `0x140a163b8`, then `MapViewOfFile` of `0x1554` = 5,460
  bytes at `0x140a163e1`, which is the size of the documented structure. There is no `CreateFileMapping` for it.
- It tries once at the start and then every 5,000 ms (`0x140a16250`) until it has one. So after Follow me goes on, a
  game that runs already can take up to five seconds.
- Once it has the block it keeps it until it ends. A reader that closes and comes back finds the same block.
- It asks for all access (`0xf001f`), so the reader has to make the block writable. Castlemist maps its own
  view of it for reading only.

## Several games at once: -mumble

- The name comes from the program's option `-mumble` (setter `0x140a16180`). An empty one means `MumbleLink`; one that
  starts with `0` means the game never opens a block.
- Without the option, every game that runs writes into the same block, one after the other. The block says who
  wrote last: the process id at context +80. Castlemist keeps to one of them, and changes to the one whose window has the
  keyboard (bit 3 of `uiState`).
- With `-mumble <name>`, start Castlemist with `CASTLEMIST_MUMBLE_LINK=<name>`.

## What is in it

All read in the function that fills it, `0x1411b78a0`, except where it says "wiki".

| At | Field | What the game writes |
| --- | --- | --- |
| +0 | version | 2 |
| +4 | uiTick | one more at each write, **before** the rest of it |
| +8 | avatar position | x, −z, y of the game's own vector, each divided by 39.37 |
| +20 | avatar front | x, **0**, y: level, no pitch |
| +32 | avatar top | not written in this function |
| +44 | name | "Guild Wars 2" |
| +556 | camera position | as the avatar's |
| +568 | camera front | x, −z, y, one long: from the camera to what it looks at |
| +580 | camera top | not written in this function |
| +592 | identity | JSON with the **character's name**, profession, race, map, field of view (below) |
| +1104 | context length | 48 |
| +1108 | context | the **server's address** (28 bytes), then |
| +1136 | map id | the game's map id (15: Queensdale), also in the identity |
| +1156 | uiState | bit 3: the window has the keyboard (wiki; the bit is seen here) |
| +1188 | process id | of the game that wrote (wiki; the copy is seen here) |

Castlemist copies the tick, the name of the game, the two places and directions, the map id, uiState and
the process id. Of the identity it takes one number, the field of view. It never copies the name or the server's address,
so neither can end up in a file, a log or a picture.

**Field of view.** The program holds the identity's pattern as text: the name comes first and `"fov":%.3f,"uisz":%u}` last. So
the text is searched from its end, and only the digits are taken. The wiki calls it the vertical field of view, which is what the Map
Window's camera has too. It is in radians: the program takes it from its camera, whose default is stored as 0.872665, the
option's 50 degrees ([gw2-engine-cameras.md](gw2-engine-cameras.md)). A number outside 0.2 to 2.5 is left out, and the view
keeps its own.

## The way into map space

Map space is left-handed, +X east, +Y north, up = −Z, one unit an inch ([gw2-world-frame.md](gw2-world-frame.md)).

```
map x = 39.37 * block x      map y = 39.37 * block z      map z = -39.37 * block y
```

**From the program.** The divisor is the float `0x421d7ae1`, 39.37, at `0x141ef9bbc`, and the sign of the
game's third number is turned by an `xor` with `0x80000000` (`0x1411b7c37` to `0x1411b7cf5`). So the block has its own
x, up and north, and the way back is the one above. This is also the writer that `gw2-world-frame.md` §1.3 did not find.

**Against places.** That the game's vector is the space of the map files needs places known in both. Players record
places for marker packs by standing there in the game, with a program that saves the block's own numbers. The vistas
of two public packs, against the vistas in the content packs ([gw2-map-markers.md](gw2-map-markers.md)):

| The recorded vista, taken as | Vistas on 41 maps | Nearest vista in the files, on the ground | Its height differs by |
| --- | --- | --- | --- |
| x, z, −y times 39.37 | 282 | **282 within 300 units**; half within 30, 90 % within 70 | 2 in the middle, 80 % from −9 to 19 |
| north turned round | 282 | 5 within 300 | |
| east turned round | 282 | 4 within 300 | |
| east and north changed | 282 | 1 within 300 | |
| up turned round | 282 | 265 within 300 | 4,936 in the middle |

In three dimensions the middle distance is 32 units (0.8 m) and the largest 176 (4.5 m). The best straight line
through the 282 gives 39.371, 39.364 and 39.383 units to the metre east, north and up, and starts less than 4 units off zero.

## When nothing comes

- Proved: the function that writes returns before the tick when one of three things is missing: its state is another one, the camera is not
  ready (as the calls read), or there is no map. So `uiTick` stands still then, and the block keeps the old place.
- Castlemist calls the game gone or loading after one second without a new tick. The first reading alone proves
  nothing: a block can be left behind by another reader. Only a tick that changes counts.
- Wiki, not proved here: a write with every frame; the character's place is an estimate that is brought up to date
  25 times a second.
- Not known: whether a minimised game goes on writing. The code has no test of the keyboard or the window before it
  writes; it only notes them in uiState.
- In competitive modes the numbers of the small map are zero (proved), the two places are not.

## Reading while the game writes

There is no lock, and the tick goes up at the start of a write, so the same tick twice does not mean a whole write. Castlemist
reads until two readings in a row are the same. `live_place.a_reading_is_never_half_of_two_writes` runs this against a
thread that writes without a pause.

## Between two places

The view is drawn more often than the place changes. What is shown is 0.08 s behind and lies between two known
places. A place that comes twice is left out, so 25 places a second at 60 frames a second give even steps
(`live_track.even_steps_between_the_games_places`). More than 4,000 units from one place to the next is a waypoint: no
slide.
