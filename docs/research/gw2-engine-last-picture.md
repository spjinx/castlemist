---
id: gw2-engine-last-picture
type: research
title: "The last picture steps, the light pass and the portraits: the picture chain of a map and a portrait like the game's, as recipes"
topics:
  - terrain-world
  - visual-effects
  - materials-shaders
confidence: high
validation: partially-validated
provenance:
  - "2026-12-30 reading of the 64-bit client's text: PostProc, PostProcManager, LightingRenderPass, WinShadow, the render graph's passes, EnvContext (the last steps' part), PortraitManager, PortraitCacheEntry, IpvDialog, IpvPreviewSlot and the portrait widgets"
  - "2026-12-30 the client's own built-in shaders, taken apart with fxc: sun, point, spot, volume and plane lights, corner shadow, glow, blurs, light rays, light adjustment, outline, combine, FXAA, SMAA"
  - "2026-12-30 counts over the archive: the env chunk of all 289 maps, and 3,000 model files with a skeleton (random, seed 5)"
implementation:
  - src/render/world_view.cpp
  - src/render/world_filter.cpp
  - src/render/world_shadows.cpp
  - src/render/world_live_shadows.cpp
  - src/render/world_shadow_casters.cpp
  - src/render/world_lights.cpp
  - src/render/world_lamp_shadows.cpp
  - src/render/world_picture_numbers.cpp
  - src/render/world_game_light.cpp
  - src/render/world_last_steps.cpp
  - src/render/detail/shaders.h
  - src/render/detail/preview_rig.h
  - src/render/photo.cpp
  - src/ripper/thumbnail.cpp
  - src/extract/portrait_camera.cpp
  - src/render/portrait_view.cpp
samples:
  - fileId:156120
  - fileId:156548
  - fileId:2014472
  - fileId:3628514
---

# The last picture steps and the portraits

Lengths are game units (about an inch), z grows downwards. `sat(a)` keeps a between 0 and 1, `lum` is a brightness.
Addresses are of the client read on 2026-12-30. Names of parts are our own labels unless in quotes; the names of map
fields are the ones of our template, and they fit what the program does with them.

Grades: **PROVEN** (read in the client or its shaders, and counted in the archive where there is something to count),
**WRONG** (an older note or our code said something else), **LIKELY**, **OPEN**. A line without a grade is read in the
client. **Nothing here was measured in the running game.**

The short answers:

- Every step works on the 8-bit picture as shown. There is **no HDR picture and no real tone mapping**. There is one
  optional step like it: the picture gets lighter in dark places and is held back in bright ones. Every map has its own
  numbers for it.
- The client has **no motion blur and no sharpening**. Brightness (gamma) is set on the screen itself, after everything.
- What our Map Window misses most: **soft shadows in corners**, the **lift of dark places** that goes with them, **sharp
  shadows near the camera** and the **shine from the material's own gloss**.
- A portrait is a small 3D picture made once and kept. **The model file itself holds the camera**: points named
  `PortraitCamL`, `PortraitAimL`, `PortraitCamR`, `PortraitAimR`. 39 % of the models with a skeleton have them.
- Item pictures are not drawn in 3D. They are ordinary pictures in the archive.

## 1. The surfaces

Made at 0x140d726a0 from a table at 0x1425b2e60; sizes at 0x140d6e7d0.

| Surface | Size | What |
| --- | --- | --- |
| Picture, last picture, two spares | full | 8 bits a colour |
| Normals | full | direction in rgb, **gloss in alpha** |
| Light buffer | full | light in rgb, shine in alpha, all × 0.25 |
| Mirror | **full** | the water's mirror picture |
| Linear depth | full, half, quarter | distance ÷ far |
| Corner shadow | half to work, full for the result | |
| Glow | quarter, two of them | |
| Light adjustment | 1/16, two of them, and two of 1 × 1 | the 1 × 1 ones are the eye's memory |
| Live shadows | cascades side by side: count × size wide, size tall | 24-bit depth |
| Spot-light shadows | 512 × 512 | |
| Back-light shadows | 1024 × 1024 | |
| Window on the baked shadow | 512, 1024 or 2048 | two numbers a point |

**Render sampling** (0x140d71a30): "subsample" is 0.7 of each side (never under 800 wide), native 1, "supersample" 1.5
(never over 2,880 wide). The copy to the screen is a plain linear one, and the interface is drawn after it.

## 2. The chain, in order

The order is built at 0x140d7a740 (a render graph, on by default) and, for the last steps, at 0x140d6a0d0. A second
light path with physically based shading exists at 0x140d7b720; its switch is 0 and no setting was found that sets it.

| # | Step | On when | Changes the picture | Cost |
| --- | --- | --- | --- | --- |
| 1 | live shadows, 1 to 3 cascades | shadows medium and up | a lot, near the camera | high: draws the near map 2 to 3 times more |
| 2 | mirror picture | reflections not off, water in view | a lot, at water | high: draws the map again, full size |
| 3 | normals and depth | always | needed by the next | medium |
| 4 | corner shadow (SSAO) | setting "ambient occlusion" | **a lot, everywhere** | low to medium: half size, 12 looks a point |
| 5 | light pass | always | everything | medium |
| 6 | solid things, then see-through things | always | everything | high |
| 7 | light adjustment | its own setting | some; dark places a lot | low |
| 8 | blur by distance | setting "depth blur" | little: under one pixel | low |
| 9 | depth of field | cutscenes only | a lot | medium |
| 10 | light rays | post processing high, and the map has a ray card | some, looking at the sun | low |
| 11 | selection outline | medium, high | the selected thing only | low |
| 12 | glow | medium, high | a lot on most maps | low |
| 13 | combine: under-water waves, outline, saturation, tint, glow, colour table | medium, high; tint and saturation **high only** | a lot on many maps | low |
| 14 | edge smoothing | none, FXAA, SMAA low, SMAA high | some | low |
| 15 | copy to the screen, interface, gamma | always | | |

**Settings** (0x141387490; post processing table 0x14226b188). Low turns off steps 7 and 9 to 13.
Medium has glow, colour table, waves and outline. High adds tint, saturation and light rays. **PROVEN** for the table's
bits. The automatic choice turns the light adjustment on only together with post processing high.

So a player with post processing on medium sees a map without its tint. Our "Game look" is the high one.

## 3. Shadows

Client part "WinShadow"; the presets at 0x140c39480.

| Preset | Live cascades | Size of each | Baked window |
| --- | --- | --- | --- |
| off | none | | none |
| low | none, baked only | | 1024 |
| medium | 2 | 1024 | 1024 |
| high | 2 | 2048 | 1024 |
| ultra | **3** | 2048 | 2048 |

- Reach 5,000 in every preset; by hand 400 to 10,000. Three cascades are the most: a fourth stops the program. **WRONG:**
  "1 to 4 cascades" in [gw2-map-shadows.md](gw2-map-shadows.md).
- **Drawn again every frame.** Nothing is kept from the frame before.
- Splits (0x140c5d210): halfway between even steps and logarithmic steps, from near to the lesser of far and the reach.
- Each cascade is a ball round its slice of the view, moved in whole points so edges do not crawl. The sun camera stands
  15,000 back in a box 20,000 deep.
- Which cascade: the first whose radius R holds the place. From 0.5 R to R it changes smoothly into the next one, and
  the last one into the baked picture. R is measured beside the line through the ball's middle toward the sun. On the
  camera's side of the middle there is no change, the cascade counts whole.
- **18 looks** in a disc of 1.723 points, turned by a random angle for each place, each about 0.056 of the whole.
- Bias: slope 1.5 (3 for some), and 0.00025 × this cascade's far / the first one's far. Where one cascade goes over into the next, the client reads the
  next one with the bias of the first: up to 5 % of false shadow on slopes. Ours takes each one's own.
- Baked: compare with 0.000005 added, then (p − 0.4) × 1.66667. Ours does the same.

**Contact shadows** (own setting, only with live shadows): from each place 10 steps of 8.75 pixels towards the light over
the depth picture. A hit at step k leaves k / 10 of the light. A thing counts as 0.07 to 1 thick near by and 0.6 to 10
far off, changing between 700 and 1,000 from the eye. Works for sun, point and spot lights. For the sun the darker of the
two counts, live shadow or contact shadow, before the hour's strength of shadows is taken off; surfaces turned away from
the eye have none. The first step starts at 0.8 to 1 of its length, by a random number for each place.

**At night** nothing is switched off: only the light and the strength of its shadows change.

**A spot light's own shadow** (0x140d81de0): one 512 × 512 picture, only for lights that ask for it and with the setting
on. All of it is in [gw2-map-lighting.md](gw2-map-lighting.md), "Shadows of spot lamps". A bias of 0.0000305 is handed to
the shader, which does not use it.

## 4. The corner shadow (SSAO)

Half size, then smoothed, then brought to full size. 0x140d83b40 and its shaders. **PROVEN.**

For a place with normal N and distance d from the eye:

1. R = the size in the world of 3 % of the picture's height at that distance.
2. 12 looks on a spiral, from one pixel to that radius, in even steps. For each, v is the vector to what is there:
   `sat(dot(v̂, N) − 0.4) × sat(1 − v²/R²) × smoothstep(sat(5 v²/R²))²`. Add them and divide by 3. That is **all**.
3. The same sum with each look also times how much it points **up**: that is **up**.
4. Both fade in between 20 and 60 from the eye.
5. Each becomes 1 − sum ^ `ssaoContrast`.
6. result = up + (0.25 + 0.75 × facing²) × (all − up). facing is how squarely the surface faces the eye.
7. **Smooth**, across then down: 0.153170 in the middle, 0.267542 at ±1.458429, 0.155872 at ±3.404, each times
   1 − smoothstep(|Δdepth| / (0.0001 + 0.0099 × depth)).
8. **To full size**: 4 looks at 0.9 of a point, times 1 − smoothstep(|Δdepth| / (0.00005 + 0.00095 × depth)).

How the light pass uses it, with a the result:

- surrounding light first: `ambient = lerp(ambient, √ambient, ssaoBrighten)`. This **lifts dark places**, on every map;
- surrounding light × (1 + (a − 1) × `ssaoAmount`), at least 0;
- sun and shine × (1 + (a − 1) × `ssaoAmount` × `ssaoSunScale`), at least 0.

| Map field | Kept within | By day, 289 maps | Default |
| --- | --- | --- | --- |
| `ssaoAmount` | 0 to 5 | 3 on 262; 2.28 to 5 | 3 |
| `ssaoBrighten` | 0 to 1 | 0.2 on 264 | 0.2 |
| `ssaoContrast` | 0.5 to 1.5 | 1 on 264; 0.5 to 1.25 | 1 |
| `ssaoSunScale` | 0 to 1 | 0.5 on all | 0.5 |

3,340 of 3,590 zones with an effect hold the same four defaults. **So one set of numbers is right for nine maps of ten.**
Maps that differ: Fraenir of Jormag, Wildfire, Cold War, The Crystal Blooms, A Shattered Nation.

## 5. The light pass

0x140d800a0. It adds into the light buffer in this order: sun and surrounding light over the whole picture, light grids,
point lights, spots with a shadow, more point lights, plane lights.

**What is stored:** rgb = light × 0.25, alpha = shine × 0.25, 8 bits. So light over 4 is cut off.

**Sun and surrounding light** (built-in shader 0x142037750):

```
ambient = SH(N)                                  one dot product a colour, kept at least 0
sun     = sat(SHsun(N)) * sunColour * shadow     shadow: w >= 0 ? lit*(1-w) : 1-(1-lit)*(1+w)
shine   = 0.5 * max(N.H, 0.0001) ^ (gloss * 128) * max(shadow, 0.5)
```

then the corner shadow as in section 4. H is the middle between the eye and the sun. gloss is the alpha of the normal
picture. **PROVEN.** In deep shadow half the shine stays.

**Where gloss comes from:** the material's own pass for the normal picture (the effect with the token 0x6584D816C9EE in
its AMAT). It writes the direction with the normal map in it, and in alpha the shine power / 128: from a texture, from a
number of the material, or both. A material without that pass is not in the normal picture and gets no shine. **PROVEN.**

**Point light:** `sat((far − d) × w) × sat(N·L) × colour`, no shine, times the contact shadow. **w = 1 / (far − near)**,
or 1 when they are equal: set at 0x140c11100 and 0x140d812e0. This settles what
[gw2-map-lighting.md](gw2-map-lighting.md) left open.

**Spot light:** as a point light, × `sat(cos × x + y)`, × `sat(d × z + w)`, × the light's **picture**, and it does have
shine: 0.5 × N·H ^ (gloss × 128). A light with a negative colour takes light away.

**Light grid** (0x140d829d0): a box in the map with a 3D table of light. It gives surrounding light by place and normal.

**Plane light** (0x140d81790): a grey that grows with the distance from a plane.

**How many:** the light pass has no limit of its own; each light is a ball or cone, or the whole picture when the eye is
inside it. The light cache (0x140b0fc50) hands it the best 63 ([gw2-engine-map-drawing.md](gw2-engine-map-drawing.md)
§5). For the lights of one model the game shows up to 27 ([gw2-map-lighting.md](gw2-map-lighting.md)).

## 6. The last steps in numbers

**Light adjustment** (0x140d70e50, 0x140d70bb0; own setting). **PROVEN** in program, shaders and maps.

1. Picture to a quarter, then a sixteenth. L = the brightness of the mean of 11 × 11 looks, weights 0.2126, 0.7152,
   0.0722.
2. The memory M moves towards L by at most 0.5 / time × dt: up in `brightTime`, down in `dimTime` seconds. After 10 s
   without a picture it jumps.
3. dark = sat((darkMax − M) / (darkMax − darkMin)). With b = max(brightMax, 0.2): bright = sat((M − b) / (b − brightMin)).
   mid = 1 − dark − bright, at least 0.
4. Square the colour, split off its brightness Y, then
   Y' = dark × darkCoeff × Y ^ darkExp + bright × min(Y, (4Y)² / 6) + mid × Y. Back, square root, ± 0.5 / 255 of noise.

The numbers are the map's block `ext`: 288 of 289 maps have it, and all 5,141 zones.

| brightTime | dimTime | darkCoeff | darkExp | darkMin | darkMax | brightMin | brightMax | Maps |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 2.5 | 5 | 1.2 | 0.8 | 0.1 | 0.3 | 0.3 | 0.5 | 270 |

18 maps differ, for example Crystal Oasis (2.03 and 1.4), Desert Highlands (2.29 and 1.4), Thunderhead Peaks, Spirit
Vale. `brightScale` and `darkScale` are 1 on all 288.

**Blur by distance:** r = sat((depth − `focalDepth`) / `focalRange`), not on the sky. Eight looks at most one pixel away,
plain mean. A slight softening far off, not a photographer's blur. By day 6,000 / 4,000 on the largest group of maps
(6,000 on 133, 4,000 on 146); Queensdale 2,500 / 1,500, Lion's Arch 6,177 / 587.

**Depth of field:** cutscenes only (0x140a67690). A six-sided blur in two passes; start values 1000, 500, 5.

**Light rays:** quarter size. The mask is what is drawn with the sun card's mark: 1 where the card's color times its
alpha is at least 0.6 on average and nothing stands before the sky, then the mean of 5 looks. **PROVEN** (the mark's shader). 32 steps towards the sun, each × 0.91,
weight 0.3, over 0.82 of the way. On when the sun is in the picture or up to 0.135 outside. **125 maps** have a card with
the mark (`flags` bit 1), Queensdale, Lion's Arch, Harathi Hinterlands and Frostgorge Sound among them. 195 of 2,093 cards
hold junk in `flags` and were left out.

**Glow and colours:** as in [gw2-colour-filter.md](gw2-colour-filter.md); the shaders agree with it line by line. In
short: quarter size, `sat(a × lum(a) − glowLevel)`, four blurs × (1 + glowAmplify), then 2 × glow × blurred.

**Under-water waves:** the picture is drawn over a grid whose corners swing: amount × 0.25 × sin(2π × (time + place)),
fading over the outer 10 % of the picture. The wave moves with the turn of the view, so it looks fixed in the water. Also
used by some effects and by cutscenes. **OPEN:** the `amount`, how many corners the grid has and how long a wave is (the
"place" in the sum). Without them the step cannot be made like the game's, so ours has none.

**Selection outline:** two kinds of marks, four looks at the corners 1.2 pixels away.

**Full-screen looks** laid over the map's numbers (0x140d694c0, they glide in and out): downed state (0x1402c01b0), the
player's world view (0x1409a8720), character effects (0x1411479a0), effect scripts (0x141368650), cutscenes (0x140a67880).

**Edge smoothing.** FXAA 3.11, the quality kind, steps 1, 1.5, 2, 4, 12; brightness is the green; 0.166, 0.0833, 0.75.
SMAA: edge 0.1, by brightness on low, by colour on high. Both run on the finished 8-bit picture.

**Gamma:** 0.5 to 3.5, a table of the screen, not a shader.

## 7. Recipe: the picture chain of a map

For one frame, high settings, native size:

1. Shadows: 2 cascades of 2048, reach 5,000 (section 3). Without them: the baked picture everywhere.
2. Mirror: the map again from under the water, full size, cut at the surface.
3. Normals with gloss in alpha, and depth, of everything solid.
4. Corner shadow (section 4) with the map's four numbers, default 3, 0.2, 1, 0.5.
5. Light pass (section 5): surrounding light with the square-root lift, sun with shadow, shine with gloss; then the
   lights. Store × 0.25, 8 bits.
6. Draw the solid things with their own shaders; they read the light buffer × 4. Then sky and see-through things.
7. Light adjustment, if its setting is on, with the map's `ext`.
8. Blur by distance, with the map's `focalDepth` and `focalRange`.
9. Light rays, if a card with the mark is near the picture.
10. Glow at quarter size.
11. Combine: waves under water, saturation, tint, glow, colour table.
12. SMAA or FXAA.
13. Show. No other curve.

Map fields are mixed by hour, water and zone first ([gw2-colour-filter.md](gw2-colour-filter.md), "Which numbers count").
The same rule holds for the corner shadow, the blur and `ext`.

## 8. Portraits

### 8.1 Who draws what

| Place | Size | Camera | Mask |
| --- | --- | --- | --- |
| NPC talk (0x140490ac0), and the same in cutscene talk (0x1402d7c90) | 256 | **R** | picture 156120, a brushed square |
| Your own side of the talk (0x14048ed20) | 64 | L | none |
| Party, target, squad (0x1403ba150) | 64; 32 and 128 by style | L; R with one style flag | picture 156548 or a like one, round |
| PvP (0x1407d1db0) | 64 or 32 | L | a frame picture |
| Items, outfits (0x140451970, 0x140453070) | 64, frame 5 | **not 3D: the icon in the archive** | |
| Pets | | not made by this part | |

A talk that names a fixed picture shows it instead. So does an NPC with a picture of its own in the target frame. Gadgets
show their icon. The use of 156548 is **LIKELY** (one of two ways the program can mask); 156120 is **PROVEN**.

### 8.2 How it is made (PortraitManager, 0x1402f6fd0)

- **When:** on first need. Kept 60 s after the last use. Made again when the gear or look changes. It waits until the
  model and its effects are ready; until then an empty place holder shows.
- **Picture:** sizes up to 128 share one picture of 512 × 512 on a grid of 32; larger ones use one of 256 × 256. The
  ground is clear, not a colour. If the model has no portrait points it is half-black.
- **Model:** its own copy, with gear and gear effects.
- **Pose:** clip `zeropose` for a body that is built up from parts (**LIKELY**: players and dressed NPCs), else
  `ugmidle`, the unarmed idle. Always at **time 0**, and it does not move.
- **Camera:** eye at `PortraitCamL`, looking along the line to `PortraitAimL` (or the two R points). Up is up.
  **Field of view 0.497419 rad = 28.5° across the diagonal.** near 1.22, far 5,000. Without points: eye 250 in front of
  the origin, looking at it.
- **Field of view of its own:** the program asks the model for a value `camlfov` or `camrfov`. **None of 1,181 models
  has it.** So 28.5° is always right.
- **Light:** the same 8-light rig as the hero panel, number for number (table 0x141adb1a0). **WRONG:**
  [gw2-preview-render.md](gw2-preview-render.md) said the portraits use another layout. One difference: the back light
  turns **with the camera** (30° and 40° in the camera's own axes), where the hero panel's stands still. It points to
  cos 30° × cos 40° right, sin 30° up and cos 30° × sin 40° away from the eye: (0.663, 0.500, 0.557). The other lights
  stand still about the body, whichever side the portrait is taken from.
- No shadows, no corner shadow, no glow, no colour filter.

### 8.3 What the models hold

3,000 of the 8,431 model files with a skeleton over 8 KB, picked at random:

- **1,181 (39 %)** have portrait points. All four in 1,044; 112 also have `PortraitCam` and `PortraitAim` without a letter;
  a few have second sets with 01, 02 (several looks in one file).
- The points are bones, `actionpoint:PortraitCamL` and so on, and hang on the head, `bone:Head`: they go where it goes.
  The aim lies **one unit** in front of the eye, so only the direction counts.
- L looks from about 24° to one side, R from 24° to the other (first to ninth tenth: 7° to 36°), nearly
  level: 4° down in the middle. Measured on 239 models.
- The line passes the head bone at about 3 % of the distance, so the head is in the middle.
- The picture shows a square of 17 % to 54 % of the body's height at the head, 32 % in the middle: **head and shoulders**.

Example: file 2014472 (base id 617912), the skeleton that body parts such as file 2014473 use. 98 tall, head at
(0, 2, −90). `PortraitCamL` (−35, −51, −96), `PortraitCamR` (35, −51, −96). The eye is about 64 away, so the picture is 23
wide at the head, and the head a tenth of that off the middle.

### 8.4 The preview window

0x1406bfa80, 494 × 670. It holds the same body view as the hero panel. Three buttons: as is (`ugmidle`), weapon drawn (the
ready clip of that weapon), and a third for the off hand or under water. Four dye slots. Its camera is section 7 of
[gw2-engine-cameras.md](gw2-engine-cameras.md), its light [gw2-preview-render.md](gw2-preview-render.md).

## 9. Recipe: a portrait like the game's

1. Load the model with its gear, dyes and effects. Hide what the game hides on the body.
2. Pose it: `zeropose` for a dressed character, else `ugmidle`; if neither is there, the first idle. Time 0.
3. Take the world place of the bones `PortraitCamL` and `PortraitAimL` in **that pose**. For a talk picture use R.
4. Camera at the first, looking to the second, up = up. Square picture, vertical field of view
   2 × atan(tan(0.497419 / 2) / √2) = **20.4°**. near 1.22, far 5,000.
5. No points (61 % of models with a skeleton): the game's own way out is poor. Ours: if there is a head bone, stand 24° to
   the side, level, looking at the head, so far off that the picture is 0.32 of the body's height wide. This copies the
   middle of what the models do. For anything else keep today's view.
6. Light: `preview_rig.h` as it is, with the back light turned with the camera: direction 30°, 40° in camera axes.
7. Clear ground. Lay the mask 156120 (talk) or 156548 (round) over it if wanted.
8. Draw at 256, or larger and scaled down. The game does no smoothing here; ours may.

## 10. Castlemist beside the game

The **Picture** button of the Map Window (In-game look) has three choices. Low has none of the steps below. Medium has the
corner shadow, the lift, the shine and the smooth edges, and with **Shadows** on the live and the contact shadows. High
adds the light rays and the light adjustment. Unlike the game's own medium, ours keeps the tint: the **Filter** button has
that.

Ours in the live shadows: always 2 cascades of 2048, as the game's high. While the camera or the clock runs, the far
cascade is drawn every other frame and stays where it is in between; it knows what it covers, so nothing slides. A moving
thing's shadow far off is then one frame late. A picture that is kept has both drawn. What is smaller than one point of a
cascade is left out of it. A thing whose file says "no shadows" (`flags` bit 11) casts none, and see-through parts cast
none. An hour whose strength is -1, or whose sun has no light, has none.

Cost at 1920 x 1080 with both cascades drawn, the quickest of 15 turns with and without, on a busy PC with an RTX 4090 and
a debug build: 1.0 to 3.6 ms of the processor and up to 0.7 ms on the graphics card (Lion's Arch, Queensdale). Of it 2 to
3 ms are the list and the draw calls where 5,900 to 9,900 things cast; a frame in which the far cascade rests takes 0.6 to 1.

In a cutscene (In-game look) it is the same code, and all of its steps are there: the Picture choice counts there too, Medium
where nobody chose. Which of them a scene of the game has: [gw2-cinematic-tracks.md](gw2-cinematic-tracks.md), amendment
on the picture steps. Actors stand in the map's light buffer with their own normals, so corners, shine and lamps go over from
one to the other. One that fades gets a buffer of its own, so there is no corner shadow between it and the ground.
Both cascades are drawn in every picture and the eye is always at rest, so a cut leaves nothing of the
last shot. The shadows' light: the amendment on shadows there. Shadows alone, measured at 1920x1080 in a debug
build, best of 20 pictures with and without: 0.8 ms more in a city scene (878 casters), 1.1 ms in a jungle (2,084).

The whole picture of a scene, until it is back in memory, in ms (1920x1080, best of 20 taken in turns, on a PC that was busy with other work):

| Scene | Low | Shadows only | Medium | High |
| --- | --- | --- | --- | --- |
| 611301, outside | 36.2 | 36.0 | 39.6 | 40.8 |
| 423710, inside | 21.0 | 21.1 | 24.3 | 25.4 |
| 548248, night | 11.6 | 13.1 | 12.4 | 12.9 |
| 474653, many lamps | 35.2 | 37.7 | 40.2 | 43.1 |
| 430269, its map is not in the archive | 6.2 | 6.4 | 6.7 | 6.7 |

So Medium costs up to 3.6 ms more than shadows alone, and High up to 3 ms more than Medium.

**Things a bone moves** need care with their normals. The game's skinned vertex shaders unpack the normal and both tangents from
bytes, last one first (`2 * v.zyx - 1`); the shaders for still things read them as they are. Our vertices hold floats, so every skinned
shader of the Map Window and of cutscenes is edited to read them so (`dxbc_patch::with_float_frame`, in the one place where they are
made, `WorldGamePass::build_mat`): the normal pass of the shine and the color pass alike. Before, the normals of a moving thing were 75
degrees off in the middle: it got dark in the shine, and mirrored the wrong side in the color pass.

What the color pass does with them, counted over the archive (2026-12-31: all 201,165 models, 47,684 of them with a mesh on several
bones, 1,815 pairs of material and token there; what the pixel shader reads was followed through its code):

| The color pass of a material with a skinned shader | Materials | Models | Of these with clips of their own |
| --- | --- | --- | --- |
| The skinned shader reads no normal: nothing to edit | 343 | 3,640 | 2,777 |
| It unpacks the normal from bytes: edited | 1,472 | 46,318 where the picture uses it | 8,400 |
| ... mirrors by it | 949 | 44,202 | 6,990 |
| ... is lit by it from behind (`BacklightDirection`) | 603 | 40,290 | 3,776 |
| ... is lit by it from the sun (`shSun`, `shSunData`) | 424 | 18,771 | 2,680 |
| ... has the light from all sides by it (`shRed`, `shGreen`, `shBlue`) | 122 | 13,925 | 864 |
| ... looks up a flat picture by it | 498 | 6,930 | 2,970 |
| ... only asks for the angle to the eye (rim, glow) | 100 | 886 | 443 |
| ... moves the vertex by it (plants in the wind) | 34 | 59 | 58 |
| It unpacks it and also reads it in another way: refused | 0 | 0 | 0 |

A material can be in several rows. On the 287 maps 66,122 placed things play a clip. 13,732 of them, of 943 models, have such a
material, and 9,952 mirror by it. Things that rest use the other shader. The 1,472 have 367 different skinned shaders. No
shader for still things unpacks anything, so none of those changes.

People and creatures (cutscenes, the character on a map) got no mirror picture of the place at all, but a plain grey. They get the
same one as the map now (`src/render/world_view.cpp`).

The archive has 99,188 such meshes. 93,204 store the three in bytes, 5,984 (6%) as floats. For those the model viewer does what the
draw loop of the game does by its code: it gives the floats to the same shader that unpacks bytes. OPEN: whether the game turns
them into bytes when it loads them. The Map Window and cutscenes show them right either way.

Ours in the light adjustment: the memory is kept by the program, not on the graphics card. The card measures the picture,
the number comes back a frame or two later. A picture that is saved, and every picture made without a window, has the
value at which the eye comes to rest, so it does not hang on time.

| Ours | The game | Where | How much it shows |
| --- | --- | --- | --- |
| Corner shadow, lift, shine from the material's gloss (Medium and High) | the same maths; the light of lamps is added after the corner shadow in both | `src/render/world_game_light.cpp` | none |
| A solid surface whose material has no normal pass takes part with its plain direction and a gloss of 32 / 128, if its shader reads the light | it is not in the normal picture | `src/render/world_game.cpp` | little |
| In the Map Window, characters on the map have the shadows of the sun, but no corner shadow, lift or shine. In a cutscene they have all of it | the same as the rest | `src/render/world_actors.cpp` | some, near them |
| Live shadows to 5,000, baked behind (Medium and High) | the same numbers; every cascade each frame | `src/render/world_live_shadows.cpp` | none, but for the far cascade's one frame |
| Contact shadows of the sun only (Medium and High); for 90 lamps it would be up to 900 looks in a pixel | the sun, point and spot lights | `src/render/world_game_light.cpp` | little, near lamps |
| Surfaces whose shader does its own light, such as water, read the baked shadow only | the darker of the two | `src/render/world_shadows.cpp` | little |
| Light buffer × 1, 16 bit | × 0.25, 8 bit, cut at 4 | `src/render/detail/state.h:368` | none, but for light over 4. Ours is the cleaner |
| Shadows of the 3 best spot lights (Medium and High), without the 43 ready-made pictures of the map files | the same numbers | `src/render/world_lamp_shadows.cpp` | little |
| Light grids without the corner shadow | times it | `src/render/world_volume_lights.cpp` | little |
| No plane lights | drawn | none in ours | little |
| Mirror half size: sky, ground, still props | full size, the same drawing | `src/render/world_view.cpp:2095` | some |
| Glow, tint, saturation, table | the same maths | `src/render/world_filter.cpp:98` | none |
| Shine only on things more than 12 pixels from middle to edge; smaller ones get plain normals | every thing its own normal map | `src/render/world_game_list.cpp` | very little, far away |
| Light adjustment (High) | the same numbers and maths | `src/render/world_last_steps.cpp` | none |
| No blur by distance | under one pixel | `src/render/world_view.cpp:3806` | little |
| Light rays (High) | the same | `src/render/world_last_steps.cpp` | none |
| No waves under water | section 6; three numbers are missing | none in ours | some, under water |
| Smooth edges by the FXAA method with the game's settings (Medium and High) | FXAA or SMAA | `src/render/world_last_steps.cpp` | little |
| Photo mode takes the mean of up to 64 pictures | none like it | `src/render/photo.cpp:256` | ours is better |
| Game 1:1: the model's own shaders and the exact rig | the same | `src/render/detail/preview_rig.h` | none |
| Thumbnails with portrait points: the model's own camera, plain light. The rest: 45° round, 35° down, no perspective | the portrait camera and light | `src/ripper/thumbnail.cpp` (`render_portrait`) | little |
| The Portrait button: the game's points, pose, lens and light; without points a camera made up from the head; no mask | section 8 | `src/extract/portrait_camera.cpp`, `src/render/portrait_view.cpp` | none in Game 1:1, but for the mask |

## 11. For the owner, best first

1. **Corner shadows and the lift of dark places in Game look**: done, with the map's own numbers. Look at: Queensdale, under
   the roofs of Shaemoor.
2. **Portraits like the game's**: done, as the **Portrait** button in the model viewer and as thumbnails where the model
   has the points. Example: file 3628514. Not done: the brushed and the round mask.
3. **Shine from the material** in Game look: done. Wet stone, metal and ice glint as in the game.
4. **Sharp shadows near the camera**, also from things that move: done, with the **Shadows** button. Look at: Lion's Arch by
   day, and the trees of Queensdale in the wind.
5. **Edge smoothing** in the Map Window: done.
6. **Light rays** at the sun: done. Look at: Lion's Arch and Frostgorge Sound, towards the sun.
7. **"Like the game's settings" switch**: post processing low, medium, high. Medium has no tint. It may explain
   why a map looks different from the owner's own screen. Size: small.
8. **Light adjustment**: done, in High. Walk from a cave into the sun. Look at: Crystal Oasis.
9. **Waves and softness under water.** Size: small, but three numbers of the waves have to be found first (section 6).
10. **Spot-light pictures and shadows**, for rooms: done. Contact shadows of the sun: done, of lamps: not. The maths would be the
    same 10 steps toward each lamp.

## 12. What was read

| Part | Functions | Read |
| --- | --- | --- |
| 13. last steps and light pass | 171, and 51 more that only the folder names | all 222 |
| 23. portraits and preview | 111, and 30 more that only the folder names | 141; four large ones of the preview slots (0x1406c3f50, 0x1406c4680, 0x1406c4cd0, 0x1406c5300) only their first part: slot frames and icons |
| Outside the two areas | about 60 | the render graph's passes, WinShadow, the presets, part of EnvContext, eight portrait widgets |

### Still open

- The under-water waves' `amount`, grid and wave length (section 6): the code that fills the grid's constants was not read; it should have them.
- How `EnvContext` hands the ten numbers of `ext` over was read in outline. Names, order and default values fit one to
  one; which of the two times goes up and which down follows from their names in map and shader.
- What the two tests for `zeropose` ask. A portrait of a dressed NPC in the game settles it: arms a little out is
  `zeropose`.
- Which mask each party frame style uses.
- The hero panel's own light table (near 0x141ae4c08) was not compared again.
- Costs in section 2 are judged from the work done, not measured.
- Nothing was measured in the running game. Two pictures from one place in Queensdale, ambient occlusion on and off, would
  settle section 4 by eye.
