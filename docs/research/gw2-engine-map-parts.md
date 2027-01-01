---
id: gw2-engine-map-parts
type: research
title: "Seven map parts of the game program: moving grass, blocks, rivers, reflections, obstacles, sound shapes, hidden things (2026-12-30)"
topics:
  - terrain-world
  - materials-shaders
  - audio
confidence: high
validation: partially-validated
provenance:
  - Static reading of the game program Gw2-64.exe, build of 2026-12-17 (never run, never changed)
  - Retail Gw2.dat of 2026-12-22, every map file (289), 1,995 zone models, 2,865 materials
implementation:
  - src/render/world_mirror.cpp
samples:
  - fileId:1833034
  - fileId:1902235
  - fileId:192711
  - fileId:1261910
---

# Seven map parts of the game program (2026-12-30)

The program has a folder of map code (`Engine\Map`). Seven of its parts had never been looked at. This note
says what each one does, what data feeds it, and whether you can see or hear it.

**PROVEN** = read in the program and checked against the data. **LIKELY** = one good sign. **OPEN** = not
settled. Numbers like `cd5770` are places in the program (add 0x140000000). Nothing here was tried in the
running game.

## In short

| Part | What it does | Maps with data | Can you see or hear it? | Verdict |
|---|---|---:|---|---|
| MorphRegion | grass moves away and ripples when someone walks through it | no map data; 253 maps list such grass | **see** | PROVEN |
| River | ribbons of moving water, shore waves, falls, clouds | 98 | **see** | PROVEN |
| CubeMap | small pictures of the surroundings that shiny things mirror | 286 | **see** | PROVEN |
| Audio (Region, Tunnel) | the shapes of sound areas | 0 in the map file; the areas are content objects | hear; known already | PROVEN |
| Occlusion | leaves out what a wall hides, to save time | 270 | no | PROVEN |
| Block | would cut a huge map into squares, one file each | **0** | no | PROVEN unused |
| Obstacle | would hold shapes that block the way | **0** | no | PROVEN empty |

How it was counted: every map file was opened and its chunks listed. The 289 maps have 20 kinds of chunk
between them. `bloc`, `obs` and `occ` are not among them.

## 1. MorphRegion: grass that feels you walk

A square of 6,144 units goes with the camera. It holds one picture of 512 × 512 points: red = how far the grass
is pushed, green = how fast that changes.

- **Who pushes:** characters (`1139860`), arrows and other shots (`116e4a0`), and some moving objects. Each
  stamps a small round picture where it is. A faster walk pushes harder. A character counts only within 1,000
  units and only when not hidden.
- **What happens then** (`cd5770`, each frame): the push spreads to the points beside it like a ring in water,
  and is gone after about a second.
- **Who reads it:** the vertex shader of 8 grass materials (77876, 77598, 189570, 195627, 188708, 190650,
  184994, 1263939, and their twins). The push is times 3, times a wave, times the vertex's alpha, times 60 units.
- **Where:** 715 of the 1,995 plant models use these materials. The most kinds are listed in Gendarran Fields (120),
  Caledon Forest (108), Grothmar Valley (102) and Queensdale (94).
- **When:** the graphics setting *Shaders* must be Medium or High (`1387df0`). Far plants use a simpler shader.

**With nobody near, the picture is all zero.** Then the grass only leans softly in the wind. It does not shake.
An older note called this picture "the engine's noise texture". That was wrong. Unity's grass shader puts a
made-up noise there (`_VegNoiseAmount`), so its grass shakes all the time where the game's does not.

Other places: made `cd40c0`, set up `cd51f0`, stamps `cd4640` and `cd4960`. The two small shaders and the stamp
picture lie in the program itself (`1e5b7a0`, `1e5adf0`, `1e5aaf0`).

## 2. Block: not used

It would cut a map into squares of 12,288 units with one file each (chunk `bloc`: size, and a list of file
names). The program reads it only if bit 0x20 of the map's `parm` flags is set (`c3efc0`).

No map has the chunk and no map has the bit. The program still makes an empty list and asks it while it loads the
ground, so the code runs, but finds nothing. The parts of a block file (`blkr`, `blkc`, `blks`, `ngbr`) are
nowhere in the archive either.

## 3. Rivers

The basics are in [gw2-proofs-maps.md](gw2-proofs-maps.md) §5. New here:

**All kinds are drawn.** `ca2080` makes every river in the chunk. Key 3024587102 (0 to 3) only says where the
textures come from (`ca13c0`). It does not say "river" or "not a river".

| Kind | Rivers | Reaches |
|---:|---:|---:|
| 0 | 161 | 1,154 |
| 1 | 30 | 182 |
| 2 | 253 | 1,386 |
| 3 | 177 | 1,450 |

Castlemist's Unity package builds kind 3 only, so 444 of the 621 rivers are left out, and all of them on 75 of
the 98 maps. The Map Window draws all four kinds (see "In Castlemist" below).

**The depth picture.** A reach can have a picture of its own (key 1961373807). It is a picture of the water's depth
seen from above, laid over the box around the reach. Key 1775279542 is the depth in units where the picture is
full red. An older note guessed "a view distance". That was wrong.

- depth = red × that number. Opacity at the bank = depth / edge depth (key 3561224804), at most 1.
- 1,451 reaches on 41 maps have a picture (1,186 different ones). **All** have a real depth: the middle value is
  35 units, the highest 1,024. Of the 2,721 without a picture, 2,682 have the default 10,000.
- Ten pictures of Desert Highlands were looked at. Each shows the bent shape of its river piece, dark at the banks.
- Without a picture, the depth comes from the height of the ground.

**The other keys.** The names come from the shader of material 980466.

| River key | Shader name | Meaning | Verdict |
|---|---|---|---|
| 2319168776 (0.9) | `rvrrefl` | how much the water mirrors | PROVEN |
| 1105461858 (0.8) | `rvropac` | opacity | PROVEN |
| 1368853074 (0) | `rvrtntd` | how much tint | PROVEN |
| 3549653987 | `rvrtint` | the tint | PROVEN |
| 3015437252 | | kind 3: which place in the texture list, counted from 1, the reach's own picture takes (`c9fae0`) | PROVEN |
| 2406211494, 1653998886 | | stored; nothing in the river code reads them | OPEN |

**The ribbon** (`c9fcc0`, `c9fae0`; PROVEN):

- A river needs three points. 14 of the 621 have only two, so the game makes no water for them.
- Each step has 10 points across: the two banks, and between them the quarter, half and three quarter points on the
  straight line from bank to bank.
- `u` runs from bank to bank, by the real distance between them. `v` adds up along the river. Each step is divided by
  the speed, so a fast reach has a stretched picture that runs past quicker.
- Without a picture the two outer rows are clear, and the inner ones follow the ground below: depth / edge depth.
- With a picture every point is opaque, the picture is read for each pixel, and the edge depth travels in the
  blue of the vertex color.

**The shaders** (read from the compiled shaders in the archive):

| Material | What it draws |
|---|---|
| 980466, 3686244 | color of the first texture, plus the foam in the alpha of the third, times light and tint |
| 996093 | no light: first texture, brightened by the second, times the tint |
| 1261910, 1842422, 228144 | clear water: bends what is behind it, colored by depth |
| 1261907, 1498505, 1794482, 3194051 | glowing: lava and magic, opaque |

**Kind 2 with a list (LIKELY).** The program reads the texture list for kind 3 only. But 177 rivers of kind 2 have
a material that needs a list, and they store a full list and its values, while their three own textures are empty
or untouched defaults. 90 of them stand on a second version of the same map as kind 3, with the same material and the
same list (New Kaineng City 2642769 and 2641850: 35). So Castlemist uses the list for them. Nobody compared one with
the game yet.

**In Castlemist:** `src/world/water_shape.cpp` makes the shapes and `src/render/world_rivers.cpp` draws them. Not
drawn: the waves. The export writes the numbers of all rivers, and no surface.

**Swimming.** The river code holds nothing about it. The water a player swims in comes from the `havk` chunk alone, and
Castlemist's walk mode already uses that. 146 of the 150 extra surfaces lie on such water (within 32 units), but only 5
of the 607 rivers do at their middle. So you can swim in the small lakes, and you walk through a river, as far as read.

**The most:** Xunlai Jade Junkyard and The Echovald Wilds (37 rivers each), Domain of Istan (34 rivers, 127
reaches, all kind 2), Dragon's Stand (25, 182 reaches), Desert Highlands (18, 136), Bitterfrost Frontier (13, 116).
A "river" need not be a stream. One in Desert Highlands (`MEGA`) is a flat sheet 10,000 units wide, and two there are
named after the sky (`Sky02`, `SkyHighway01`).

## 4. CubeMap: what shiny things mirror

A map stores points. Each has a small picture of what you see from there in all six directions: 64 × 64 points a
side, one for day and one for night (chunk `cube` v4, plain DDS files, not packed: 130,688 bytes, with the sizes 64,
32, 16 and 8; 6 of the 13,392 files have only the size 64).

- 286 maps have points: 6,749 points and 13,392 different files. Only three maps have none.
- The most: Desert Highlands 383, The Desolation 284, Crystal Oasis 275, Elon Riverlands 194, Domain of Vabbi 157,
  Wayfarer Foothills 155. Queensdale has 98, Lion's Arch 41.
- **Which one is used** (`c52bf0`, `c534d0`): the point nearest to the camera (`c3aa00`), in 3D. It must have both
  files; 6,730 points do. The program sorts the points into squares of 9,216 units and takes the squares that 10,000
  units around the camera touch (`c54590`). When there is no point in them, **all** points of the map count. So a map
  with points always has a picture: there is no "outside". (An older text here said "at most 10,000 units off".)
- 49 points belong to one environment zone (`envID`, the `guid` of a zone of the `env` chunk: 49 of 49 found). They
  count only in that zone, and there they win. The zone is the one with the most weight there, at least 0.5
  (`c4fde0`); the program weighs the zones at the point looked at, not at the camera.
- **Changing over:** a new point fades in over 10 seconds, in a straight line (`c531a0`). A change that began is
  finished before the next. The first picture shows at once, also when the player arrives (`c3aa00` adds 10 s to the
  first step). While a file is still being read the old picture stays.
- **Day and night** are mixed by the day weight, the one number the light uses too (`c7e9f0`, `c4f050`).
- **Nothing else is done to it.** The four pictures are mixed byte by byte, in every size, and go to the graphics card
  as they are (`c7d730`, `c7e510`): no brightness, no blur, no turn. The shader does the rest: it picks a smaller size
  for a dull surface, and it takes (color / alpha)² as the light, so a bright sky has an alpha below 255.
- **The sides** are +x, -x, +y, -y, +z, -z of the map, and z points down: the fifth picture shows the ground, the sixth
  the sky. Checked by eye on 5 points of Lion's Arch and Desert Highlands, and by drawing a stored picture of
  Lion's Arch (3731085) into the camera of the Map Window at its point, in four directions: the towers, doors and flags
  lie on top of each other.
- **No usable point** (Lake Doric 193081, 1513556 and 197562, which store none): the program binds one color, FF83F52C, a
  neon green (`c52030`). It looks like a test color. Nobody looked at Lake Doric in the game for it.
- There is one picture for the whole view, not one for each object.
- **Who mirrors it:** 830 of the 2,865 materials, and rivers. It is engine texture 33 in the shader files, a cube
  in all 12 shaders that were checked.
- 7 points have a third pair of files that a script can ask for.
- 183 points have 512 × 512 files too. The switch for them is read once and never set (`28179d0`), so they are
  LIKELY never used.
- The second list in the chunk (`paramsArray`: brightness, contrast, blur) is empty on every map.

**In Castlemist:** the Map Window and a cutscene on a map do this in the Shader and In-game looks
(`src/render/world_mirror.cpp`), for props, plants, ground, figures and rivers. Over all maps, 579,067 of the 2,431,027 placed props have a material that mirrors
(315 of the 1,192 shaders on them, 13,401 of the 116,012 models). What is not the same:

- the zone is weighed at the camera, as Castlemist does for light and haze;
- a camera that is put more than 10,000 units away changes the picture at once (our choice), and so does every cut of a
  cutscene, however short (in 1,083 scenes on a map: 495 changes of camera, 13 of them further than 10,000 units, and
  38 jumps inside one camera's keys; two scenes fly at up to 33,000 units a second, which is no cut);
- where the program shows its green, Castlemist keeps the plain grey: 143 shiny props on two of the three maps.

The other viewers (a single model, a character, a cinematic without a map) keep the plain grey: they stand in no place.

**What an export for reflection probes would need.** The Unity export already writes the points and the files
(`cubemaps` in the manifest, `environment/cubemaps/cube_<fileId>.dds`), and nothing uses them yet. To use them:

1. turn the sides into Unity's axes (its y is up) and take (color / alpha)² as the light, into an HDR format;
2. make the sizes below 8 × 8: Unity wants all of them down to 1 × 1, and it blurs each one for its roughness;
3. pick a box for each point. The game has none, it takes the nearest point for the whole view. A cell of the nearest
   points, cut to the room, comes closest;
4. pick day or night when the scene is built: a baked probe holds one picture. 6,730 points are too many files, so take
   the points next to shiny props first.

## 5. Obstacle: empty

It would read shapes with a bottom, a top, a name and a kind of ground (chunk `obs` v2, `c60630`). No map has the
chunk. No code was found that asks for this part. What `havk` calls "obs" models is something else.

## 6. Audio: Region and Tunnel

The map's own sound chunk (`audi` v8) has no regions and no sound places on any map. It has 81 rows, and each only names
a sound bank.

The code gets its shapes from content objects: the areas of [gw2-sound-areas.md](gw2-sound-areas.md). MapAudioTunnel
(`cd18a0`) is the "tube" shape there, a bent pipe such as a brook. 4,812 sources use it and no region does. MapAudioRegion
(`ccff40`) is the background kind. The Map Window plays both already. Nothing new.

## 7. Occlusion: leaving out what is hidden

This is Umbra, a bought library. Chunk `octm` holds a ready-made table of which places see which (the "tome") and a
list that ties its numbers to the map's props.

- 270 of 289 maps have it and all have it switched on. Without it the program works things out another way.
- It is half of all map data: 2,937 of 5,746 MB.
- Check: 400 of 400 props of Wayfarer Foothills taken from the list are in the map's prop chunk.
- The older chunk `occ` is on no map, and nothing reads it.

There is nothing to see. The game shows the same picture, faster. Castlemist does not need it.

## 8. A side find: props that need a setting

80,627 placed props have file flag 0x80000. An older note had "graphics option 13" for it. It is the game's setting
**Environment**: they show on Medium and High, not on Low (`c39200`, `1387390`, `cba710`). PROVEN.

## 9. What Castlemist could do with this

Best first. The mirror pictures of the Map Window are built (chapter 4), the rest is not.

| What | Where to see it | Work |
|---|---|---|
| Unity: the rivers of kinds 0, 1 and 2 | shores of Domain of Istan; Bitterfrost Frontier | small to medium |
| Unity: no shaking grass | any meadow of Queensdale | very small |
| Unity: mirror pictures from the same files | the same | medium |
| Unity: grass that moves when you walk | Queensdale, Gendarran Fields | medium |

## 10. Open

- The two river keys without a reader.
- Whether the 512 × 512 mirror files are ever used.
- Nothing was checked by eye in the game. Easy to do: walk through high grass in Queensdale with *Shaders* on High,
  then on Low. On Low it should not move away.
