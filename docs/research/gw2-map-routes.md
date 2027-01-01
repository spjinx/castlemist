---
id: gw2-map-routes
type: research
title: The routes of the guide arrows
topics:
  - archive-structures
  - terrain-world
confidence: high
validation: validated
provenance:
  - Gw2.dat bytes read with Castlemist, archive patched 2026-12-20, measured 2026-12-29
  - Gw2-64.exe (43,203,976 bytes), read without running it, 2026-12-29
  - The official wiki's page Map, read 2026-12-29
implementation:
  - src/format/map_routes.cpp
  - src/ui/map_window_routes.cpp
samples:
  - fileId:1282830
  - fileId:191265
  - fileId:197122
---

# The routes of the guide arrows

The content packs (`cntc`) hold a net of points and links on the streets of the cities. The game finds the
way to a player's chosen destination on it and draws it as arrows on the world map and the compass. The
wiki says of them: "The star shows your next destination, the arrows indicate a path you could take to
reach this destination" (https://wiki.guildwars2.com/wiki/Map).

`gw2dat_cli map-markers --dat <Gw2.dat> --map-id 18 --routes` prints them. The Map Window shows them with **Routes**.

## How it is known

The client reads the two types in `MlCliNavigation.cpp` and `MlCliNavigationPath.cpp` (`Game\MapLayout\Cli`) and in
`WmmNavigation.cpp` (`Game\WorldMapModel`). Its checks name the parts: `linkDef->GetNode1()`,
`linkDef->GetType()`, `m_navigationLinks`, `m_destinationNavNode`, "Node is not in link". The code there:

1. takes all loaded objects of type 306 (0x140ad50),
2. finds the link nearest to a place, then that link's nearer point (0x140a680, 0x140a720),
3. searches the cheapest way with Dijkstra (0x1411830, the cost of a link at 0x1411260),
4. draws that way as a smooth curve.

The addresses are offsets in the file named above. The game was not run.

## Fields

`+N` is the byte offset in the object. Places are in map space (up is -Z, see [gw2-world-frame.md](gw2-world-frame.md)).

**307, a point** (96 bytes)

| At | Is |
| --- | --- |
| +20 | uid |
| +40 | floor of the world map, 0 to 3 (1,217 / 7,817 / 580 / 2,199 points) |
| +44 | place, 3 floats |
| +56 | kind, 0 to 2 (8,570 / 3,031 / 212 points) |
| +64 | its code name |

**306, a link**

| At | Is |
| --- | --- |
| +40, +48 | point 1 and point 2 (307) |
| +56 | pointer to `{pointer, u32 count}`: the line between them, 3 floats a corner |
| +64 | direction: 0 both ways (17,157), 1 only from 1 to 2 (48), 2 only from 2 to 1 (8) |

The line is the middle of the way only: it starts about 500 units after point 1 and stops as far before point 2
(median). 179 links have no line.

**What a link costs**: length from point 1 along the line to point 2, times a factor for each end's kind: 1.0 for kind 0,
0.5 for kinds 1 and 2. So the arrows prefer ways between points of kind 1. Between two points of kind 2 the game
draws nothing.

**What is not there**: a stored length, a condition, a kind for walking, jumping, flying or mounts, and a link to another map.

## From a map to its routes

No field of a point or a link names a map. The folder does. The map object (45) has at +216 the code of its folder in the
packs' folder table, and the client loads a map's content by that code (0x12f9100). The points and links lie in that folder or
in one below, like `Gw2.World.Tyria.Valley.Divinity.Navigation`. 1,172 map codes match exactly one folder, none matches two, 44 match none.

## How many

11,813 points and 17,213 links in 76 folders. Many folders are copies for an instance of the same city: 2,421 places of points differ.

76 maps have routes. They use 12 map files. Links that join a point to itself are not counted here:

| Map file | Map | Points | Links |
| --- | --- | --- | --- |
| 191265 | Divinity's Reach (18) | 350 | 501 |
| 191000 | Lion's Arch (50) | 188 | 251 |
| 198076 | The Grove (91) | 144 | 228 |
| 198272 | Rata Sum (139) | 238 | 347 |
| 196585 | Black Citadel (218) | 218 | 275 |
| 197122 | Hoelbrak (326) | 315 | 477 |
| 2771534 | Memory of Old Lion's Arch (1483) | 406 | 566 |

The other five are old Lion's Arch and story versions (2770873, 1019669, 293307) and two small story maps with 4 points each
(277587, 289176). No open-world map has any.

Several maps can share a file and have other points. The Map Window shows them together and takes points within 100
units of each other as one: 411 points for Divinity's Reach, 350 of its own, 13 of map 77 and 48 of map 226.

## Checked

| Check | Result |
| --- | --- |
| Both ends of a link are points in the same pack and folder | 17,213 of 17,213 |
| 1,859 points of the seven cities against ground and collision | median 0.1 units off, 98.4% within 50 |
| The same points moved 700 units aside | median 29.6 units off, 58.5% within 50 |
| 6,934 corners of the lines against ground and collision | median 0.1 units off, 98.9% within 50 |
| The line starts nearer point 1 and ends nearer point 2 | 16,860 of 16,924 |
| One-way links go down | 42 of 42 in the folders of maps (14 different heights), by 110 to 782 units |
| Links between two points of kind 2 have no line | 54 of 54 |
| Links of other kinds have no line | 113 of 17,037 |
| Way from a city waypoint to the nearest point | median about 600 units; up to 4,701 in Lion's Arch |

So a **one-way** link is a drop: you can jump down there but not climb back. Only maps of old Lion's Arch have them. Links between two points of **kind 2** join
places 650 to 5,651 units apart in height, 50 of them over 2,300, like the upper and lower city of Divinity's Reach. That fits lifts and gates, and it
fits that the game draws no way there.

## Colours in Castlemist

These names are ours. They follow from the numbers above.

| Shown as | Rule |
| --- | --- |
| Main way (green) | both ends of kind 1 or 2, not both 2 |
| Side way (blue) | any other link that goes both ways |
| One-way drop (orange, with an arrow) | direction 1 or 2 |
| Lift or gate (pink) | both ends of kind 2 |

## After a patch

The offsets are measured. Castlemist checks that each point has a known kind and a sane place, and that each line leads from point 1 to
point 2. If fewer than 90% pass, it shows no routes.

## Not proven

- What the game's makers call kinds 1 and 2. "Main way" is read from the cost alone.
- 14 points in Rata Sum say floor 3 while the nearest place of the world map is on floors 0 to 2.
- Folders 35960 and 35963 hold routes of old Lion's Arch that belong to no map.
- 122 links join a point to itself, and 207 pairs are linked more than once. No use for either was found.
- Whether the game shows a map the routes of its own folder only. That was read in the client, not seen in the running game.
