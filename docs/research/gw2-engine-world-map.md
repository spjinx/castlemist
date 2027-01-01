---
id: gw2-engine-world-map
type: research
title: "How the game draws its world map: names, floors, tiles, building insides, markers and the compass (2026-12-30)"
topics:
  - terrain-world
  - archive-structures
  - binary-formats
confidence: high
validation: partially-validated
provenance:
  - Static reading of the game program Gw2-64.exe, build of 2026-12-17 (never run, never changed)
  - Retail Gw2.dat of 2026-12-22, all objects of content types 45, 52, 275 to 279, 283, 284, 286, 288, 289 and 293
  - The area chunk of all 288 real map files, and the page tables of all 3,024 world map pictures
  - The pixel and vertex shader of material 157370, disassembled
implementation:
  - include/castlemist/format/world_map.h
  - include/castlemist/world/world_paint.h
  - src/ui/shell_world_map.cpp
samples:
  - fileId:1282830
  - fileId:93526
  - fileId:96113
  - fileId:100139
  - fileId:99660
  - fileId:191265
  - fileId:157370
---

# How the game draws its world map (2026-12-30)

This note says what the big map (key M) and the compass draw, when, and from which data. The places of the
markers are in [gw2-map-markers.md](gw2-map-markers.md); this note does not repeat them.

**PROVEN** = read in the program and checked against the data where the data can show it. **LIKELY** = good
signs. **OPEN** = not settled. Numbers like `97ea00` are places in the program (add 0x140000000; seven digits
starting with `1` add 0x140000000 as well). `+N` is the byte offset in a content object, in decimal. Nothing here
was tried in the running game.

Related: [gw2-map-markers.md](gw2-map-markers.md) (places of the markers), [filetypes.md](filetypes.md) (the PIMG file),
[gw2-map-audio.md](gw2-map-audio.md) (the other chunks of a map file), [gw2-map-names.md](gw2-map-names.md),
[gw2-map-routes.md](gw2-map-routes.md) (guide arrows), [gw2-program-map.md](gw2-program-map.md) (area 12).

## In short

| Question | Answer | Verdict |
|---|---|---|
| Which name shows at which zoom? | Every name carries four strengths, one for each zoom step. No rule in the program picks by kind | PROVEN |
| What decides when two names overlap? | Nothing. The game has no overlap test. The people who made the map set the places | PROVEN |
| Which picture belongs to which floor and zoom? | A floor object names its 11 pictures. All 185 floors fit | PROVEN |
| What is the see-through part of the map pictures? | **How deep the water is**, not holes. The game paints water with it. Castlemist treats it as see-through and so hides the land | PROVEN, with the full recipe |
| How does the game know the floor you are on? | From the `area` chunk in the map's own file | PROVEN |
| Are there pictures of building insides? | Yes, **2,092**. Each belongs to one area of a map file. All 2,092 match | PROVEN |
| When is an area outline lit? | Only when the server says so. Nothing in the archive says when | PROVEN |
| How far can you zoom? | 0 (near) to 3 (far): 1, 3, 12 and 20 map units a pixel | PROVEN |

A "unit" below is a unit of the world map, called a continent unit in the web API. One is 24 units of a map's own space.

## 1. Names

**Five kinds** (`97cd10`): floor of the world, map, point of interest, region, area.

**Four strengths.** Each named object points to a small record: x, y, and four numbers from 0 to 1. They stand in
the file from far to near: zoom 3, 2, 1, 0. Between two steps the game blends. Below 0.01 it draws nothing.

| Kind | Type | Record at | Text at | Zoom 0 | 1 | 2 | 3 | How many are like this |
|---|---|---|---|---:|---:|---:|---:|---:|
| World ("Tyria (Surface)") | 275 | +72 | +68 | 0 | 0 | 0 | 1 | 110 of 170 |
| Region | 276 | +72 | +64 | 0 | 0 | 1 | 0.5 | 270 of 367 |
| Map | 277 | +88 | +80 | 0 | 1 | 1 | 1 | 1,762 of 1,878 |
| Area | 279 | +56 | +48 | 1 | 0 | 0 | 0 | 2,020 of 2,049 |
| Point of interest | 278 | +56 | +48 | 1 | 0 | 0 | 0 | 2,327 of 2,335 |

So on the main map: areas and landmarks up close, map names from one step out, region names from two steps out, and
the world's name only at the end. The rest are mostly the Mists and small maps, where names show at every zoom.

**Number form.** x and y are whole numbers (int32), the four strengths are floats.

**The place.** For the world, a region and a map, x and y are the spot itself. For an area and a point they are a
**shift**: right and down, in world map units, from the mean of the area's corners or from the point.
912 of 2,049 areas have a shift. Checked: with the shift, 5,329 of 5,372 names lie inside their area; without it
5,134; with the shift turned up 4,939.

**When a name is there at all** (`WmmContext`):

- An area only after you explored it, a point only after you found it.
- A map by its type (+44): 5, 9 to 12 and 14 to 19 yes. Type 2 only for some missions. Type 4, a story or
  instance (1,080 of 1,560 maps), only while you are in it. A map whose file is the empty map 184799 (307 maps)
  is hidden, unless flag 0x400 is set (6 maps).
- Of the map entries on all floors, 478 show by their type and 1,665 are type 4.

**Look.** World, region and map names are gold (`e0c170`), areas and the text of points white. Level lines are
coloured by your level. A name keeps its size on screen until the map is so far out that it would look too big:
20 units a pixel for world and region, 4 for a map, 1.4 for an area, 1 for a point. After that it shrinks with
the map. The text style is `WORLD_MAP_LABEL`. In cities (flag 0x80 of the map: Divinity's Reach, Lion's Arch and 164
more) areas and points use `HEADING_C_EM`. OPEN: the size of both in pixels.

**A floor you are not on** hides all names but the points of interest.

## 2. Area outlines

PROVEN (`989250`): the outline is a **band 30 units wide outside the border**, from the same corners as in
type 289. Sharp corners get one more point. Its picture is 1692707, a thin strip that fades out.

It starts invisible. The server sends a colour, for one area or for all areas of the map. So on a normal map you see
none. It is made for the maps where areas change hands, not for the types 9 to 12, 14 and 18. There is a setting that
turns it off.

**Grey or bright land** is another thing: a mask drawn from the outlines of the areas you explored. It picks between the
two sets of pictures of section 3.

The red stripes around an instance are picture 157340, repeated every 32 pixels.

## 3. The pictures (tiles)

**A floor object (type 275) names all its pictures.** PROVEN: for all 185 floors, every page of every picture lies
inside the world's size. All pages are 512 pixels.

| At | Is | One pixel is | Floors that have it |
|---|---|---:|---:|
| +184 | explored, zoom 0 | 1 unit | 185 |
| +160 | explored, zoom 1 | 2 | 185 |
| +176 | explored, zoom 2 | 4 | 185 |
| +144 | explored, zoom 3 | 8 | 185 |
| +104 | explored, under everything | 32 | 185 |
| +152 | not explored, zoom 0 and 1 | 2 | 131 |
| +168 | not explored, zoom 2 | 4 | 130 |
| +136 | not explored, zoom 3 | 8 | 131 |
| +112 | not explored, under everything | 32 | 132 |
| +120, +128 | two cloud pictures | | 116 |
| +192 | a plain picture used in place of the "not explored" set | | 128 |

Also there: +56 floor number, +60 and +64 size of the world, +68 name, +80 to +92 the rectangle you may look at (whole numbers: left, top, right, bottom).
The world is 81,920 x 114,688 for Tyria (119 floors), 16,384 x 16,384 for the Mists (55) and 49,152 x 49,152 (11).

- **Which set:** the whole number nearest to the zoom. While a finer page loads, the coarse one stays.
- **Fading:** a new page fades in within 0.3 s. A page nobody looks at goes after 2 s.
- **Missing page:** black, alpha 0. **No "not explored" set, or a floor below zero** (60 floors): the plain picture at +192, repeated. All 60 have one.
- **Edge of the world:** you cannot scroll past the rectangle.
- **Clouds** (+120, +128) drift over the unexplored land, at different speeds, and grow stronger as you zoom out: (zoom + 0.25) / 3.25.
  The 69 floors without own clouds use 157365 and 157366 (LIKELY, 95%: they are the program's defaults).
- The "not explored" pictures are the same few files for all floors: a painted world map without see-through parts (96113, 97460).

### How the game draws a page (the alpha is water)

PROVEN: read in the game's own map shader (material 157370) and in the code that feeds it (`14eca60`, `14ecef0`).
The alpha of the explored pictures is **how deep the water is**: 0 is land, 1 is deep. It is never used as "see-through". Land has its full
colours at alpha 0. In 200 random pages of 100139, 87% of all pixels have alpha 0.

The recipe, for each pixel, colours from 0 to 1:

1. Take the explored picture's colour `c` and its alpha `a`. Ignore `a` for now: the page is solid.
2. Water colour `w` = (0.392, 0.561, 0.420) - `a` x (0.345, 0.314, 0.212). So light green at the shore, dark green where it is deep.
3. `c` = mix(`c`, `w`, min(1, `a` x 3.33)). From `a` = 0.3 on, the water is one flat colour and the ground below is gone.
4. Lay the building inside of section 4 over it, with its own alpha.
5. Mix with the "not explored" picture by the mask of explored areas. A noise picture makes that edge ragged.

We drew five pages this way: land is whole, lakes and coasts are smooth green. Not yet compared with a screenshot of the game.

**A soft circle around you** changes three things. It is 400 units wide on the big map and 200 on the compass:

| When | Inside the circle | Outside |
|---|---|---|
| You are under water (LIKELY, 90%: the state is read, its name is ours) | water colour only a quarter as strong, so the ground of the lake shows | as in step 3 |
| The shown floor is below zero | the normal picture | 65% of the "not explored" picture, which is here the plain picture at +192 |
| Area flag 0x80 (section 4) | the building inside shows | it does not |

**Old parts.** On floor 1, 2,392 of the 5,483 finest pages lie under no map. A large part is an older copy of Tyria, 32,768 units
to the left and 16,384 up. LIKELY: it stayed when the world was made bigger.

**Every PIMG file is now explained.** The archive has 3,313: 289 terrain pictures, 932 floor pictures of this
section, and the 2,092 of the next. 289 + 932 + 2,092 = 3,313.

## 4. Floors and building insides

**The four main floors** are named in the game: 0 "Tyria (Underground)", 1 "Tyria (Surface)", 2 "Tyria (Upper Level)", 3
"Tyria (Depths)". Other numbers, also below zero, are extra floors for one map or a few.

**A map says** (type 45): +168 and +172 its lowest and highest level, +392 its usual floor (1 on 1,205 of 1,560 maps), +400 the list of floors for the
floor buttons. 1,155 maps have no list and use 0, 1, 2. 59 have 3, 0, 1, 2; another 59 have 1, 2. Flag 0x4000 hides the
buttons (81 maps).

### The `area` chunk says where a floor is

PROVEN (`c43f90`, `140d540`, `140d380`). Older notes called its meaning unproven. The chunk of a map file is a list of areas:

| Field | Is |
|---|---|
| `token` | the area's own number |
| `type` | 0: a shape with corners and a height. 1: a box with doors. All 3,737 areas are type 0 |
| `floor` | the floor of the world map, may be below zero |
| `flags` | bits, see below |
| `polygon` | corners (x, y, z) and a height. The area goes **up** from the corners |

The game takes the first area that holds your feet and uses its floor. No area: the map's usual floor.

Checked with the points of interest, waypoints and vistas, which carry their own floor (type 52, +48). 3,671 of 3,833 points come
out on the right floor. Of the 118 points that are on another floor than usual *and* inside an area, 91 come out right.
Read the other way (height going down) it is much worse. 212 maps have such areas; 53 maps have areas on two or more floors.

| Flag | Areas | Does |
|---|---:|---|
| 0x1 | 149 | your own position looks for another area first |
| 0x4, 0x8 | 307, 161 | your own position skips one of the two, by a state of the character. OPEN: which |
| 0x10 | 2,296 | the map around the building **loses half its colour** (it goes greyer, not darker). Full at zoom 0 and 1, none at 3 |
| 0x80 | 813 | the building's inside shows only in the circle around you, not whole |
| 0x100 | 104 | use the map's usual floor, not the one written here |
| 0x2, 0x20, 0x40 | | OPEN |

### Building insides

PROVEN. The list at +80 of a map's page (type 283) holds objects of type **286**. Each is the **picture of a
building's inside**, seen from above. While you stand in its area, the game lays it over the map, as long as
the map shows the floor you are on.

| Field of 286 | Is | Checked |
|---|---|---|
| +40 | the picture (PIMG) | 2,092 different files |
| +48 | its floor | same as the area's on 1,916 of 2,092 |
| +56 | the `token` of the area in the map file | found for **2,092 of 2,092** |
| +64 | pixels for one unit: 1 or 2 | page size 512 on all 1,456 with 1, and 1,024 on all 636 with 2 |
| +68 | the rectangle in map space | inside the pages on 2,056 |

A page covers 512 units and stands at its place on the world map (page number x 512). Divinity's Reach (map 18) has 63:
taverns, houses, the palace and the big halls between the districts, 54 on floor 1 and 9 on floor 2. Queensdale
and Kessex Hills have 64 each, and even small houses have one.
Example: 99660.

### Changing floors

- Shift and the wheel, or the buttons. The map goes black in 0.1 s, changes and comes back.
- A marker on another floor is drawn at 0.4 of its strength.
- An arrow says "above" or "below" when the height difference is over 100 and more than 0.75 of the distance. A map
  could change that at +464, but none of the 1,560 does.
- The game finds the way over stairs with a shortest-path search over "floor changers". There are five kinds, each
  with a picture for up and down. Their places come from the server.

## 5. Markers

**A marker's look is an object of type 293** (3,733 of them; 2,963 have a picture).

| At | Is |
|---|---|
| +64, +68 | its size, when flag 0x1 or 0x20000 is set. Else 32 x 32 |
| +88 | picture |
| +120 | second picture for the lit state (13 have one) |
| +144 | picture when chosen or followed (38) |
| +136 | shown only when you are this near. 0: always (3,686) |
| +96 | filter button: 0 Commerce, 1 Crafting, 2 Map Bonuses, 3 Navigation, 4 Services, 5 Vendor, 6 World Completion, 7 Guild Members, 8 none (3,267) |
| +100 | flags |

**Which zoom hides it** is in the flags: 0x10000 hides at zoom 0, 0x4 at 1, 0x8000 at 2, 0x8 at 3.

| Shown at zoom | Marker kinds |
|---|---:|
| 0, 1, 2, 3 | 1,705 |
| 0, 1 | 1,396 |
| 0 only | 426 |
| 0, 1, 2 | 121 |
| never (compass and lists only) | 57 |
| other mixes | 28 |

Other flags: 0x2 same size at every zoom, 0x40000 hidden until something turns it on (2,116), 0x80000 ignores floors
(1,934), 0x1000000 stays at the edge of the compass (83). All kinds of the filter buttons 6 and 7 start hidden.

**Size by zoom.** From zoom 1 on, full size. Between 1 and 0 it follows the map's scale. Waypoints are 64 x 64 with
a picture of 0.65 of that at zoom 0. Landmarks are 32 x 32.

A marker without its own object of type 293 shows at every zoom: that is how waypoints work.

**A waypoint's picture** (`9887e0`):

| State | Picture |
|---|---|
| can be used | 157353 |
| pointed at | 157354 |
| closed (contested, or a guild hall you do not have) | 102349, with crossed swords |
| not found yet | none |

A waypoint could name its own three pictures. None of the 1,163 does. Type **284** is the five waypoints at the temples of Orr,
with a text for "contested" and one for "free".

**Order**, from below to above: strokes you draw, area outlines, names, normal markers, waypoints, your group, your
own arrow, the ping. A marker smaller than 4 pixels is not drawn.

**The small dots:** friend 157336, foe 102538, neutral 157337, merchant 157339, group member 102537, plant 157332, wood 157333, ore
157334, fishing hole 2630974.

## 6. Moving around

| | Big map | Compass |
|---|---|---|
| Zoom range | 0 to 3 | 0 to 1.125 |
| One notch of the wheel | 0.375 | 0.1 |
| Buttons + and - | 0.25, held 4 units a second | whole steps |
| The point under the mouse stays | yes | no, it follows you |

- **Scale:** 1, 3, 12 and 20 units a pixel at zoom 0, 1, 2, 3, straight lines between. On a very large screen it is
  squeezed, so that never more than 32,768 units show.
- **Easing:** a spring without swinging, with a time of 0.35 s, or 0.25 s when following. Mouse drags glide on.
- **Opening** takes 0.6 s: the map comes in from far to near and gets solid. Closing goes back to you first.
- **Eight region buttons** around "back to me" jump to a place at zoom 2.
- Shift and a click can write a spot's coordinates to the clipboard.

## 7. The compass

It is the same drawing code in a picture of 512 x 512. What differs:

- 170 to 362 pixels wide. The height goes from 170 up to 362 on screens 1,000 pixels high.
- Names: only points of interest of the map you are in. No area, map or region names. The area's name is a text line above it.
- Waypoints: only of the map you are in.
- With turning on, it follows the camera. Far quest markers stay at the edge.
- It shows more living things: dots for people, group, plants and ore, pings.

## 8. Compared with Castlemist

| Castlemist | The game | Where |
|---|---|---|
| Fixed 2026-12-30. The atlas viewer hid the land of the explored maps: it took alpha as see-through | alpha is water; land has 0. The page is solid | `paint_map_water` in `src/format/map_pictures.cpp` |
| Fixed 2026-12-30. Every picture was on its own, "World map atlas" was all it said. Now its name says floor, zoom and set | the floor object says so | `src/format/map_pictures.cpp`, `src/world/map_pictures.cpp` |
| Lower sizes "may be other versions of the map" | they are the zoom steps of one floor | [filetypes.md](filetypes.md), corrected |
| An area's name stands in the middle of its surface | mean of the corners plus the shift | `src/format/map_markers.cpp:202` |
| Names give way to each other, the nearest first | no overlap test, strength by zoom | `src/render/world_markers.cpp:69`, `:107` |
| Points on all floors look the same | faint on other floors, arrow up or down | `src/ui/map_window_markers.cpp:165` |
| Markers without floor. Exports keep the `area` chunk and still write "UNPROVEN" beside it; the comment in the code is right now | see section 4 | `src/exportgltf/world_manifest.cpp:520` |
| Waypoint picture 157353 | the same | `src/format/map_markers.cpp:235` |

The names giving way is right for a 3D view. The game's rule only works on its flat map.

## 9. For the owner, best first

| # | What Castlemist could show | Open this to see it | Size of the work |
|---|---|---|---|
| 1 | Done 2026-12-30: world map pictures are solid, with the game's own water (steps 1 to 3 of section 3) | 100139 (Tyria, finest), 100054 (small) | done |
| 2 | Done 2026-12-30, in the World map window. **Building insides on the map**: a list per map, each drawn at its place, with its floor | map 18, picture 99660 is a small room of map 54 | middle |
| 3 | Done 2026-12-30, **World > World map**. **A real world map**: pick a floor, zoom from the whole world to a street, with the game's names at the game's zoom, markers, and a click that opens the map in 3D | floor 1 | large, but all data is known |
| 4 | Done 2026-12-30: the name says what a picture is: "Tyria (Surface), floor 1, explored, zoom 1" or "Inside a building, Divinity's Reach, floor 2" | any PIMG | done |
| 5 | In the Map Window: the floor of a point, and a button per floor | map 18, map 191265 has 71 areas | small to middle |
| 6 | Show the `area` shapes in the 3D map, coloured by floor | 191265 | small |
| 7 | All 3,733 marker kinds as a list with picture and filter button | 931416 | small |
| 8 | Unexplored and explored side by side, or a slider between them | 96113 and 93526 | small once 3 is there |

### The owner can settle these

| Question | How |
|---|---|
| Does the lake's ground show in a circle around you when you dive? | dive in any deep lake, open M |
| How big are the names? | screenshot at a known interface size |
| Does the map get greyer around you inside a house? | stand in a tavern in Divinity's Reach, open M |
| Do two names ever overlap? | zoom to step 1 over the small Heart of Maguuma maps |

## 10. How much was read

The area is wider than the 540 functions of [gw2-program-map.md](gw2-program-map.md): 62 source files, 1,250 functions.

| | Functions |
|---|---:|
| Read from start to end | 932 |
| Looked at for one question (living things, World versus World objectives, guide arrows, strokes, path over stairs, marker buttons of the compass) | 192 |
| Not read: other compass buttons (41), guide paths (11), map films (34), map completion window (40) | 126 |

**Not found:** who sends the colour of an area outline and when. It is a server message.
