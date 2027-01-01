---
id: gw2-plant-wind
type: research
title: "Plants in the wind: which wind blows where, the two formulas, and what the Map Window does"
topics:
  - terrain-world
  - materials-shaders
confidence: high
validation: partially-validated
provenance:
  - "Gw2-64.exe read as a file, never run (image base 0x140000000, file size 43,203,976 bytes)"
  - "The plants' vertex shaders in the live Gw2.dat, 2026-12-30: 66 AMAT files"
  - "Every map of the live Gw2.dat, 2026-12-30: 289 mapc files"
implementation:
  - include/castlemist/world/map_wind.h
  - src/render/world_place.h
  - src/render/world_plants.h
  - tests/plant_wind_places.h
  - src/render/plant_view.cpp
samples:
  - fileId:506570
  - fileId:193286
  - fileId:506592
name: gw2-plant-wind
description: "How the wind of a map reaches its plants: the client mixes seven numbers over zones and day and night into one wind per picture, 66 materials bend by one of two formulas (grass, tree); the vertex colours, the grvegp constant, and how the Map Window draws it"
metadata:
  node_type: memory
  type: project
  modified: 2026-12-30
---

# Plants in the wind

The bytes of a wind and their scales are in [gw2-engine-model-parts.md](gw2-engine-model-parts.md) §1. This note
says which wind counts where, how a plant bends in it, and what our Map Window makes of it. PROVEN means: seen in
the program or the shader **and** it fits the data. LIKELY means one of the two is missing.

## 1. One wind for the whole picture (PROVEN)

The wind is worked out once a frame, for the place of the camera (0x140c72f00, then 0x140c72fd0). A far tree in
another zone moves in the camera's wind.

1. Each environment block at the camera counts with its weight: the zones there and the map's own for the rest,
   the same weights as for light and haze.
2. A zone uses its own wind when it has one (flag 0x1000), else the map's.
3. A second block that the game lays over a zone brings its own wind with its own weight.
4. Each block gives its day slot (0) and its night slot (1), by how much of each it is. The third slot is the
   **alternate** one: the same switch picks it that picks the third haze.
5. All seven **numbers** are added by weight and divided by the sum of the weights. The two angles are mixed as
   plain degrees. Only then the frame's wind is made from them, with its wobble and its gust.

So between two zones the wind turns and grows. It is never two winds at once.

Data: 230 of the 289 maps have a wind of their own by day, and in 16 more only a zone has one. 187 maps have zones
whose wind is not the map's: 1,786 zones, many of them indoors with none at all. In 148 maps the night's numbers are
not those of the day.

## 2. How a plant bends (PROVEN)

66 AMAT files read `VegPara`. 8 hold the grass formula and 58 the tree formula. Only the tree's code has the
number 1.975 in it, which tells the two apart.

What feeds them:

| Value | What it is |
| --- | --- |
| `Wind` | the wind, units a second; w is its length |
| `WindGust` | the gust on top of it, the same way; w is its length |
| `Time.x` | seconds |
| `VegPara` | the material's constant `grvegp`: how far the leaf edges and the branches swing, and how fast each does |
| `World` | the plant's place gives it a start of its own: `frac((x + y + z) * 0.01) * 100` |
| vertex colour | in the file's byte order: branch weight, phase, leaf edge weight, main bend |

The constant's name is not the uniform's. A binding by name alone leaves `VegPara` at 0, and then no leaf flutters.

- **Grass** leans sideways with the wind, by the main bend. A soft wave of up to 10 percent runs through it.
- **A tree** does three things. Its leaf edges flutter along their normals and its branches go up and down, both by
  `min((Wind.w + WindGust.w) * 0.0005, 1)`, so 2,000 units a second is all there is. Then the whole plant leans with
  the wind, and is brought back to the length it had: it bends and does not grow.

The grass also reads a picture of who walks through it. It is empty with nobody near.

## 3. What the Map Window does

- **Shader** and **In-game** hand `Wind`, `WindGust` and `VegPara` to the game's own shaders. The light pass before
  them moves the same corners, so the light stays on its leaf.
- **Materials** has the two formulas in its own vertex shaders. They are used only for a plant's parts, and only
  while the wind blows; so with no wind, or with the switch off, the picture is the same as before, pixel for pixel.
- Geometry, and a plant part whose picture is not loaded yet, stand still. So does a plant that plays a clip in
  Materials: it follows its bones alone. (castlemist's choice)
- The client steps the wobble and the gust with random numbers. Here both come from the clock, with the client's mean,
  spread and pace, so a moment always looks the same. The gusts go on without a jump when the wind changes.
- Bones that hang and swing get the same wind. Off stops them being blown too.
- Picking, walking and what is drawn at all go by the plant's still shape.
- The baked shadows on the ground do not move: they are a picture that comes with the map.

Speed, wind against no wind in short turns of one run (1280x720, other builds running beside it; the
median of three runs or more of `bench_wind_ms` / `bench_nowind_ms`, whole frame):

| Map and view | Plant parts moved | In-game | Materials |
|---|---|---|---|
| 187611, snowy pines and grass | 75 | -0.6 % | +2.8 % |
| 3721199, jungle from above | 601 | +0.5 % | +0.8 % (35 million triangles) |
| 294938, beach with palms | 52 | -3.6 % | -2.1 % |
| 3316196, meadow | 13 | +1.6 % | -0.6 % |

A single run is off by up to 10 % either way in Materials, where a frame takes 2 to 15 ms. The jungle's part on
the graphics card alone grew by about 0.2 ms there (+6 %).

## 4. A plant opened by itself

The model view (Materials, Shader, Game 1:1) and the windows that use it have no map, so they take one light wind
for every plant (`kLightWind`, render/plant_view.h). It is the middle one of the game's own: of the first wind slot of
each of the 289 maps' ordinary weather, those that blow (230), and of these the median of each number by itself:

| Number | Byte | Value | A quarter of the maps have less, a quarter more than |
|---|---|---|---|
| speed | 16 | 125 units a second (3.2 m/s) | 8, 24 |
| gust | 22 | 172 units a second at most, on top (4.4 m/s) | 8, 43 |
| gust frequency | 55 | 2.15 of 10 | 19, 104 |
| gust speed | 128 | 1 | 64, 128 |
| noise | 36 | 0.14 | 20, 57 |
| elevation | 0 | level | -1, 11 |

The way it blows is ours: across the view a model opens in. (castlemist's choice)

- The wind blows in the model's space. Turning the view is the camera going round it, so the bend stays.
- The shaders take a plant's own moment from its place in the world. Here that is always `kPlantPlace`, or the plant
  would jump while the view turns.
- It has a clock of its own, which stops while the effects or the clip on show are paused.
- The picture is drawn again only while a part that sways is on show, the switch is on and nothing is paused.
- Pictures that are saved or listed, exports, bounds and clicks have the plant as it is stored.
- The leaf shaders draw their picture times twice `ModelColor`. The Shader look gives it the neutral 0.5, as the
  Map Window does; it had none, and leaves were black.
- In Game 1:1 a part with several bones stands still while its rig is posed: it follows its bones alone.

2,746 models have such a material (2026-12-31), 54 of them with parts on several bones. No back item has
one, and one single piece of the character file does (1508161: two of its six parts). Of the 8,934 weapon skins 24 do:
23 bundles (branches, flowers, plants to carry) and the greatsword 13008. Worn or held, they stand still here.
Opened alone, they sway.

## 5. Open

- Who switches to the third slot, and when. It is the haze's question too.
- Grass does not yet give way to somebody who walks through it.
- Rain, dust and other ambient particles do not take the map's wind yet.
