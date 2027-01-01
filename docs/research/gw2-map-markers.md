---
id: gw2-map-markers
type: research
title: The world map's markers in the archive
topics:
  - archive-structures
  - terrain-world
confidence: high
validation: validated
provenance:
  - Gw2.dat bytes read with Castlemist, archive patched 2026-12-20, measured 2026-12-29
  - The public Guild Wars 2 web API (v2/continents, v2/maps), fetched once on 2026-12-29 and compared offline
implementation:
  - src/format/map_markers.cpp
  - src/world/map_markers.cpp
  - src/ui/map_window_markers.cpp
  - src/render/world_markers.cpp
samples:
  - fileId:1282830
  - fileId:192711
  - fileId:191000
---

# The world map's markers in the archive

Waypoints, vistas, landmarks, hearts, hero points, mastery points and named areas are not
in a map's file. They are objects of the content packs (`cntc`), with their places in the
map's own space (up is -Z, see [gw2-world-frame.md](gw2-world-frame.md)). Reading them needs
nothing online and no index: the 32 packs have the file ids from 1282830 on, one after the
other. All of them read in 0.9 s on six threads.

`gw2dat_cli map-markers --dat <Gw2.dat> [--map-id N | --file-id N]` prints them.

The packs also hold the ways of the guide arrows in cities: [gw2-map-routes.md](gw2-map-routes.md).
How the game draws all this on its map (names by zoom, floors, sizes, states): [gw2-engine-world-map.md](gw2-engine-world-map.md).

## From a map to its markers

Numbers in **bold** are content types; `+N` is the byte offset in the object. An array is
`{pointer, u32 count}`, and its entries lie in the object's own bytes.

| Type | Is | Fields |
| --- | --- | --- |
| **275** | a floor of the world map | +40 array of 276, +56 floor id, +60 and +64 the continent's size |
| **276** | a region on a floor | +40 array of 277, +56 the region (60) |
| **277** | a map on a floor | +40 array of 278, +56 array of 279, +72 the map (45), +80 text id |
| **283** | that map's page | +40 its 277, the lists below, +176 its rectangle on the continent, +192 its rectangle in map space (4 floats each) |
| **45** | the map | +40 map id, +44 type, +104 map file, +360 name (see [gw2-map-names.md](gw2-map-names.md)) |

There are 1,852 pages, one for each map and floor; 44 of the 1,896 objects of type 277 have none.

The lists of a page:

| At | Entries | Place | Leads to |
| --- | --- | --- | --- |
| +112 | **288** points | +76, 3 floats | +48 the point (52) |
| +96 | **287** hearts | +48 | +40 the heart (72); +64 the outline, 2 floats a corner |
| +144 | **290** hero points | +64 | +40 the area (63); +48 a GUID that a type 317 object has |
| +208 | **292** mastery points | +56 | +40 the area (63); +48 the point (76) |
| +48 | **285** adventures | +56 | +72 the area (63) |
| +128 | **289** area outlines | +48 the outline | +40 a 279, whose +40 is the area (63) |
| +160 | **291** | +56 | +40 a GUID that a type 341 object has: a story step (134 of 134). Not shown |
| +80 | **286** | +68, a rectangle | the picture of a building's inside, see [gw2-engine-world-map.md](gw2-engine-world-map.md), section 4 |
| +64 | **284** | | five waypoints of maps 51, 62 and 65 at the temples of Orr, with a text for "contested" and one for "free" |

What they lead to:

- **52**, a point: +40 its id, +56 its map, +64 its name, +68 its kind, +88 a **293** with its own
  icon (+88) and a text (+112). The id is the one in the game's chat link (`[&BO8AAAA=]` is point 239,
  Shaemoor Waypoint) and in the web API.
- **72**, a heart: +40 its id, +48 its text, +64 its level.
- **63**, an area: +40 its id, +48 its name, +64 its level.
- **76**, a mastery point: +40 its id, +48 its track (74), whose first file is the region's icon.

The kind at +68 of a point: 0 landmark, 1 waypoint, 3 vista. **2** is a place the map shows
only once a player has unlocked it: the ways into dungeons, raids and fractals, places of mounts,
Asura gates, and some old hidden waypoints. Castlemist calls it a special place. 23 of these 64 have
neither a name nor an icon; they are left out.

A vista does not say which film it plays. The film is a cinematic file, and its camera path passes by the vista:
[gw2-engine-cameras.md](gw2-engine-cameras.md), section 6.

## How many

Over all 1,066 maps that have any. "On maps" counts a marker once for each map that shows it.

| Kind | Objects | On maps |
| --- | --- | --- |
| Waypoints | 985 | 1,164 |
| Vistas | 553 | 553 |
| Landmarks | 2,237 | 3,990 |
| Special places | 41 | 41 |
| Hearts | 404 | 404 |
| Hero points | 343 | 343 |
| Mastery points | 307 | 317 |
| Adventures | 12 | 12 |
| Areas | 1,889 | 5,743 |

All names but one are plain text. The one locked name is point 1822 on map 18.

Some objects are shared. A story or an instance often uses a public map's file, and its page lists
the same objects. 142 map files serve more than one map; in 111 of them the public map's own set holds
everything the others show. Three hearts are there more than once at the same spot, each time with another
outline: heart 379 on map 1195, hearts 388 and 389 on map 1248.

## Compared with the web API

The API's answers were fetched once and compared outside the repository. The program does not use them.

- **The first continent's main floor**, 780 maps: every point (3,908), heart (360), mastery point
  (203), hero point (301) and area (3,922) of the API is on the same map here, within 30 map units. The names and the
  chat links are the same. One area name differs by a line break.
- **Other floors**: the 48 Path of Fire and Season 4 maps of floor 49, seven more floors (14 maps), and all floors of the
  second continent, the Mists (69 maps): the same.
- No point of the API answers fetched is missing here.
- The outline of an area is the API's `bounds`. The API's `coord` of an area is the mean of its corners
  (3,813 of 3,922); Castlemist uses the middle of the surface instead. The game writes the name at that mean plus a
  shift of its own ([gw2-engine-world-map.md](gw2-engine-world-map.md), section 1).

**What is here and not in the API**: 331 points. They are on instances, story and test maps and other maps that
the API does not list, and the special places without a picture.

## What a map's markers are tied by

By the map object, not by the map file: page → 277 → 45. An instance has its own map object and its own
page, so its markers are its own even when it shares the file with a public map. The points say the same a second
time: 52 has its map at +56.

An area's id is no chat link: 1,730 of the 1,889 area ids are also the id of a point, so such a
link would name the other place. The game's own links are for points only.

## After a patch

The field offsets are measured, not read from the client. `known_marker_anchors()` lists 15 markers of nine kinds
with their id, text id and place. A kind of which none is where it was is left out. When most are gone, nothing is shown.

## Not proven

- Adventures: 12 objects on maps 1043, 1045 and 1052. The API gives 7, at places that look mirrored and rough, so
  only the number per map could be compared, and that differs (5, 3 and 4 here; 5, 0 and 2 there).
- What is behind a story step (291) at its place.
- The 44 maps on floors without a page.
