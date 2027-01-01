---
id: gw2-proofs-materials
type: research
title: "What the game puts into its materials (2026-12-29)"
topics:
  - materials-shaders
  - character-assembly
  - particles
confidence: high
validation: partially-validated
provenance:
  - Static reading of the game program, build of 2026-12-20 (never run, never changed)
  - Retail Gw2.dat of 2026-12-22, all 2,865 material files, 489 mount models with 30,782 clips
  - The game's own pixel shaders run on a software graphics device, beside the Unity ports, on the same inputs
  - "2026-12-31: the pixel shaders of the five materials below with a second picture, read line for line"
  - "2026-12-31: every material of 7,391 weapon models and 508 back items drawn alone in Shader, Full and Game 1:1"
implementation:
  - src/render/detail/sampler_wrap.h
  - src/render/glass_material.cpp
  - src/ripper/assemble.cpp
  - src/exportgltf/vrchat_maps.cpp
  - include/castlemist/native/gw2model.hpp
  - tools/unity/Castlemist/Shaders
samples:
  - fileId:46230
  - fileId:904035
  - fileId:1749831
  - fileId:1964311
  - fileId:2419094
---

# What the game puts into its materials (2026-12-29)

The shader notes guessed at many values that the game sets itself: dyes, lights, glow, textures.
This note takes those guesses one by one. It follows [gw2-proofs.md](gw2-proofs.md).

- **PROVEN**: read in the game program or in the shader code, or counted over the whole archive.
- **WRONG**: we had it wrong. The line says what is right.
- **LIKELY** and **OPEN**: not settled. The line says what is missing.

No picture was used as proof.

## Summary

| Topic | Verdict | Evidence in one line |
|---|---|---|
| The game overwrites the stored dye rows | PROVEN | one function writes three rows per dye channel to every material of the model, child models too |
| Dyes reach particles | PROVEN | particle clouds draw with the same materials; only a material that declares the rows takes them |
| Dye row order | PROVEN | red row first; an offset is the colour / 255 |
| Which dye form is which | PROVEN | 135 of 135 and 228 of 229 shaders, run with one channel at a time |
| Sun, sky light, backlight: who sets them | PROVEN | one light record, copied into the shader values by one switch |
| Backlight in the hero panel | PROVEN | colour 1.5, direction (0.663, 0.383, -0.643) |
| `blint` and `envcp` | PROVEN | plain numbers in the model file; the engine never writes them |
| `TimeOfDay` | PROVEN | 1 = day, 0 = night |
| Glow and fog | PROVEN | fog is the last step in all shaders that have it, so it covers the glow |
| Colour space of glow | PROVEN | the shader adds and writes screen (gamma) values |
| `glowsc` and `glowsca` | PROVEN | the same value: a trailing `a` is a zero digit |
| Flow scale 0.15 and its phase | PROVEN | written in the shader: two phases half a turn apart |
| Values that clips drive on mounts | PROVEN: none | 0 tracks for material values in 32,404 clips |
| Bare coats that pulse white | WRONG, fixed | their colour is the skin atlas; alpha 0.5 means no glow |
| Texture clamping | WRONG, fixed | each material stores repeat or clamp; the viewer always repeated |
| Highlight size (`speccp.w`, x 128, x 256) | PROVEN | power read from the 2,839 shaders |
| Smoothness in exports | WRONG, fixed | the power has to be turned into Unity's smoothness |
| Metallic | PROVEN: 0 | the highlight colour does not depend on the base colour |
| Texture direction in Unity | PROVEN for 122 shaders | the same colours as the game's shader on the same inputs |
| Unity's clock and dyes in some effects | WRONG, fixed | found by the same comparison |
| Blend of effects marked as guesses | PROVEN | the stored blend word of each material |
| AMAT 46230 "has no colour pass" | WRONG, fixed | it paints one flat colour; our picker wanted a texture |
| Constant alpha means solid | WRONG, fixed | 4 materials write 0 to add light, 8 fade by their own value |
| `hideFlags` bit 15 | PROVEN | hides the ears |
| `hideFlags` bits 2 and 5 | PROVEN | leave out the boot shaft and the glove cuff |
| Boots and gloves on mixed layouts | PROVEN | the later piece paints over the earlier one |

## 1. Dyes

**Who writes them.** `0x141124ac0` turns each dye colour into three rows (`0x1412ea210`, matrix
`0x140b865a0`) and calls the model's "set value" three times per channel. The setter
(`0x140d43260`, `0x140d43470`) gets material number -1, which means every material, and goes into
child models. Our own rows (`dye_matrix`) are the same. A channel without a colour gets colour
0x171, Dye Remover.

**Particles.** A cloud has no material list of its own. It draws with the model's, so the same
values reach it.

**Other dye rows.** `hsarmr` (four writers, armor) and `hsgldr` (two writers, guild colours) are set
the same way. `dyedot`, `dyedotb`, `testdye`, `blndcol`, `glowdy`, `glodif`, `stepmin` and `ripanim`
have no code that names them: the file's number stays.

**The two forms.** The order in which a shader declares its rows tells the form.

| Declared as | Form | Shaders that agree |
|---|---|---|
| a b c, d e f, ... | one after the other: channel 2 works on what channel 1 left | 135 of 135 |
| a d g l, b e h m, ... | averaged by the mask | 228 of 229 |

399 of 2,663 different pixel shaders have dye rows. 21 use a channel in another place too and 14
gave no answer. In the first form channel 4 starts from the colour after channel 2.

## 2. Light values

The engine keeps one light record per view (set by `0x140b05830`). The first directional light is
the sun. Later ones are added to the sky light. `0x140ab83a0` hands the parts to the shaders.

| Value | What it holds |
|---|---|
| `shRed`, `shGreen`, `shBlue` | sky light, four numbers per colour |
| `shSun` | the sun as sky light; its `w` is 0 in the standard mode |
| `shSunColor` | sun colour x strength; `w` = strength |
| `shSunData` | direction **to** the sun in world axes (z down), and one more number |
| `BacklightColor` | 1.5 in the hero panel and in films. On maps it is set per model (`0x141167c50`): up to 1.5, less with distance, and only above a graphics setting |
| `BacklightDirection` | fixed in the panel (0.663, 0.383, -0.643). On maps it follows the camera each frame (`0x140c4fde0`) |

`blint` and `envcp` come from the model file. On mounts `blint` is mostly 1.3 (then 0.4 and 1.0).
`envcp` is (1, 1, 1, 1) in 645 of 1,721 materials.

## 3. Glow, fog and time

- 2,839 material shaders were read. About 1,810 end with `colour x (1 - fog) + fog colour`, about 680
  with `colour x (1 - fog)` for light that is added, and 195 have no fog. In the rest it has another
  form. Nothing comes after it. So a glow fades in fog like the rest.
- The picture has 8 bits per colour and is copied to the screen as it is. The shader's sums are in
  gamma space.
- `glowsc` on 169 mount materials: 1.0 in 50, 0.284 in 32, 0.5 in 16. `glowscb` is another value.
- `Time.x` is seconds. Unity used another clock in some effects: fixed.
- Flow (AMAT 1964311): `p0 = frac(Time.x flowspd)`, `p1 = frac(Time.x flowspd - 0.5)`, each shift is
  `flow x 0.15 x phase`, and the two pictures are mixed by `|2 p0 - 1|`.

## 4. Clips and textures set at run time

- 489 mount models hold 30,782 clips, and 40 animation files they import hold 1,622 more. None moves
  a material value or a texture. The same reader finds such tracks in model 2155705.
- `blndcol` is not always 0: (0, 0, 0, 1) in 143 mount materials, (0.5, 0, 0, 0) in 46,
  (0, 0, 1, 0) in 23, 0 in 15.
- One mount texture has file id 0: AMAT 2261384 in model 2261401.

**Bare coats.** Coats 904035, 1751187 and 1751447 turned white at the top of their pulse. The error
was ours. Their colour and normal textures have file id 0: the game puts the character's own atlas
there. In that atlas alpha below 0.5 glows, above 0.5 shines, and 0.5 does neither. Our stand-in had
full glow. It is now grey with alpha 0.5.

## 5. Shine

The highlight is `pow(N.H, n)`. The power `n` differs by shader:

| Power | Materials |
|---|---:|
| 128 x spec alpha, at least 1 | 153 (and variants) |
| `speccp.w` | 32 |
| mask green x `speccp.w` | 31 |
| 256 x spec alpha | 16 |
| spec alpha x `spcamt.x` | 6 |
| 64 x spec alpha | 4 |
| spec alpha x `speccp.w` | 3 |

Unity's own rule is `power = 2 / roughness^4 - 2`. Turned around:

`smoothness = 1 - (2 / (n + 2))^(1/4)`: 0.51 for 32, 0.58 for 64, 0.65 for 128.

We used to write the spec alpha itself, so a full 1.0 became a mirror. Exports now use the rule
above. Metallic stays 0. The game's reflections are sharper than Unity's at this smoothness, since
they do not use the power at all.

## 6. Texture direction, by running both shaders

The game's compiled shader and the Unity port ran on the same positions, textures and values, on
Windows' software device. The Unity side got the flipped texture coordinates that our exports have.

- 122 shaders in 79 effect modes match: scrolls, view shifts, blend ramps, triplanar maps and
  screen maps. So the v flip is right in them.
- 42 shaders still differ. Four show a step we knew we leave out (fade at the map's zero height,
  distance fog, mixing two frames of a flipbook). Four draw twice the game's
  brightness if the model colour rests at 0.5 (see the open items). In others the material clamps a
  texture and Unity repeats it. The rest was not taken apart. On mounts only 2485852 differs, by at
  most 0.018.
- Found this way and fixed: dye rows in effect modes 500, 503 and 504, the wrong clock, and some
  ramps.

**Particles.** The game fills the second, third and fourth texture coordinate of a sprite like this
(`0x140ad00a0`):

| File `flags` | uv1, uv2, uv3 | Mount emitters |
|---|---|---:|
| neither | the same as uv0 | 7,847 |
| 0x100000 | random per particle, from one byte `b`: `(rotl(b, k) / 255, rotr(b, k) / 255)` | 4,023 |
| 0x8 | uv1 = the next frame, uv2 = (mix, 0) | 64 |

No mount material mixes the first two kinds. v grows down the sprite. The normal is a dome (the
corners lean out) unless flag 0x200000 is set.

**Clamping.** The low four bits of a material's stored sampler state are repeat or clamp for u and
v. The client hands them on unchanged (`0x140ab6310`). Each texture of a shader names its own state (`stateIndex`). Until 2026-12-30
only Game 1:1 read that number; the other views gave every texture the first state. Now all use it.

## 7. Blends and passes

**Blends.** The importer already uses the blend each material stores. The marks in the shader
comments were old; they now give the stored blend.

### Materials without a pass

Our picker wanted a shader with a texture in slot 0. 26 of 2,865 materials had none. The game does
not ask for that: it takes the default effect.

- 22 of them have a default effect that paints. **46230** is light x one colour (`dcolor`) and has no
  texture. It is on helper shapes: the "placement" shells of fish schools, and a small sphere on
  mount 3796590. 2343765 blends One / InvSrcColor, 2467787 One / InvSrcAlpha, and 2502883 darkens.
- 4 write no colour at all (53360, 157435, 958178, 1465535). 1465535 is an invisible hull.

**Constant alpha.** We drew a blended material as solid when its alpha was a constant. That is right
for an id and for 1. But 2261285, 2419094, 2565267 and 2678630 write 0, so they only add light. And
157369, 157370, 48416, 2314865, 2598281, 1946706, 3172275 and 104626 fade by a value of their own.
All of them now blend as stored.

### What stood black in the Shader view

PROVEN, 2026-12-31. 17,072 materials of 7,391 weapon models and 1,317 of 508 back items were drawn alone in
Shader and in Game 1:1. All that were black only in Shader had one of three causes, and the fault was ours:

| Cause | Weapons | Back items |
|---|---|---|
| The material has a cube texture of its own for its reflection (Sunrise, 543946). We gave the shader a flat picture there. It reads 0, and most of these metals multiply by it. | 217 | 0 |
| The shader reads `ModelColor`. We left it at 0. The neutral value is 0.5, as the shaders double it. | 14 | 7 |
| The material writes no colour at all (1465535, 53360). We drew its mesh with our own simple shader, as a hull over the weapon. | 224 models | not counted |

So a shader's cube slot now gets the material's own cube, else a grey one. `ModelColor` is 0.5. A material that
paints nothing in the game paints nothing here, in every view and in the .glb files.

Counted again with the fix: none of the 18,389 materials is black only in Shader, and Game 1:1 gave the same
numbers for every one. The Shader view still draws one effect of a material, and Game 1:1 all of them. So a few
stay different: 61 materials are not there, 37 of them AMAT 1764087, whose first effect drops every pixel, and 71
are darker by about half, mostly because the Shader view has no sky to mirror.

**On a character** (Shader, a weapon in the hands) every material of the weapon was drawn with the shader of the one
before it, because the character's painted material has no game shader and the two lists slipped by one. Fixed.

**The Full view** has its own simple shader. The blades of Sunrise, Twilight and Eternity (AMAT 221571) show nothing
but their cube, along the line of sight, and their "diffuse" only bends that line by 0.03. Full painted them with
that dark picture; now it draws the cube the same way. 14 other materials were black in Full only, on small parts
and on the bubble around 2191264.

**A second picture.** Five of these material files have a black "diffuse" on purpose: the colour is in a second
picture over it. PROVEN, read off their pixel shaders. Full now draws that picture over the surface (`build_layer`):

| Material file | What its shader does | Weapon and back models that use it |
|---|---|---|
| 511755 | + 2 x `glow` x `glofade` | 1,364 |
| 561567 | + 2 x `glow` x `glofade` x `glowmask` | 749 |
| 1601802 | `decal` x 2 x `mod` where the green of `mask` is low, else the diffuse | 369 |
| 56852 | `decal` where its alpha is low, else the diffuse, + 2 x `decal` x `glowcol` there | 61 |
| 24474 | `decal` where its alpha is high (sat(2a)), else the diffuse | 11 |

So 3,061 materials of 2,471 models have their glow or their decal in Full, not only the black ones. Not drawn: the small
moves of these pictures (`glowperturb`, `decalperturb`, `pardist`), the `glow` of 1601802 that shines through its
`subsurface`, and a glow that a clip turns up.

Still dark in Full, OPEN:

- **740364**, small planes of fire. The picture is only the shape of the flame. The colour goes from `colorl` to
  `colorh`, the shape moves by two flow pictures, and a second picture (`firedetail`) cuts it. Full draws the first shape
  alone and still. It needs the game's shader: Shader and Game 1:1 show it.
- **2191173**, the bubble. Its shader shows the diffuse as it is, without light, moved by a normal picture. A
  `mask` on another UV set cuts holes that grow with `diffade`. Full has no such holes.
- **2672262**: on none of the weapons does its diffuse read black at the corners of its mesh. Not looked at further.
- The drum and the ribbons of 2328706 are near black in Full and light in Shader (AMAT 1729747 or 60319). Seen on a
  picture only.

**Empty in Full.** (2026-12-31) Full bakes a see-through surface by running the game's shaders once
(`see_through.cpp`). Four things made that picture, or the model, empty. The first three are read from the
shaders, the last from the effect's pass flags. "Models" is for all 185,893 of the archive, reckoned from the
materials of about 102,600 of them.

| Cause | AMATs | Models | What Full does now |
|---|---|---|---|
| The pixel shader fades by world height, `sat((abs(z) - 1) / 23)`. The bake stood at `z = 0`. | 543769, 19939, 16068, 1831685, 591744 | about 240: holographic weapons, ghosts | Stands the surface where Shader does, 10,000 units up, but only when 0 fades it and two heights far up agree |
| It fades in with the distance to the camera (`faded`, `fadede`). The bake looked from 60 units. | 189639, 288244, 288250 | about 530: map rocks, leaves, haze | When the picture is empty, bakes again from 10,000 units |
| All of it is multiplied by the sun's colour. The bake had no sun. | 87345 | about 1,240: light on sea beds | When it is still empty, bakes again in the sun |
| Heat haze left its depth, so the glow inside it was hidden. The game's effect has pass flag `0x40`: no depth write. | 26 of 27 kinds of scene glass looked at | 42 of 160 with haze and a glow | A pane with `0x40` leaves no depth |

Of 1,726 models drawn before and after, 57 changed, all with one of these causes. Shader did not change.

Left in Full, OPEN:

- 595536 and 185229 only mirror or bend the scene; 3135427 and 2298448 only glint. Nothing to bake.
- 965703, fire with a colour ramp: `fadedif` is 0 until a clip turns it on.
- 157432 and 54485 multiply what is behind them. Full draws a pale square.
- 1450950: AMAT 49807 lets nothing through while `stepmin` is 1, and a clip lowers it. Full does not
  read `stepmin` and shows the red rays all the time.

**All effects of a material in Shader.** A material file can hold several colour effects for one surface, and the
game draws each: Game 1:1 lists them all for the surface's pass and draws the mesh once per effect. Shader
draws one, the opaque effect that the material's token names. To do the same there:

1. `AmatSet` has to give the list of colour effects of the pass, not one index. The reader sees them all already.
2. `GameMaterial` needs one record per effect: shaders, constants, blend and pass flags. The extra normal pass
   (`normalPass`) shows how: it is filled by the same function (`fill_shaders`).
3. `build_game_materials` makes a set of shaders and buffers for each, and the draw loop draws a mesh again for each
   effect after its first, with that effect's blend, depth and colour mask.
4. The clips, dyes, the light step, the soft edges, the scenes and the material editor all count on one record per
   material. Each has to learn about the others.

That is no small change (step 4 alone is in about ten files), and it was not made. It would bring back the 61 missing
materials, 37 of them AMAT 1764087. Most of the 71 darker ones lack a sky to mirror, which another effect does not bring.

## 8. Armor

Read in the code that dresses a character (`0x1412e92e0`, `0x1412edb00`, painter `0x1412e9a90`).

- **Bit 15** of `hideFlags` hides the ears' mesh. 2,999 of 4,941 helms have it, always with the hair
  bit. We drew the ears: fixed.
- **Bits 2 and 5** leave out the boot shaft's and the glove cuff's mesh, and their paint. 1,423
  pieces have bit 2 and 1,924 coats have bit 5. Fixed.
- The flags of a piece that is itself hidden do not count.
- The whole path (layers, seams, sockets, dyes) is in [gw2-engine-body-and-gear.md](gw2-engine-body-and-gear.md).
- **Mixed layouts.** A character has one texture set. Each piece paints into it with its own layout,
  in this order: skins, face, hair, ears, beard, boots, coat, gloves, helm, shoulders, aquatic helm,
  leggings. So where two pieces share a place, the later one wins, and the game shows that mix. The
  extra pages in Castlemist are our own choice: every piece keeps its texture.

## Marks

Lines with the word UNPROVEN (the families note has 94 such words on 92 lines):

| Where | Before | After |
|---|---:|---:|
| gw2-mount-shader-families.md | 92 | 81 |
| GW2Core.cginc | 44 | 17 |
| GW2Particle.cginc | 44 | 22 |
| The other shader files | 159 | 97 |
| gw2-mount-shaders.md | 6 | 3 |
| gw2-armor-atlas.md | 1 | 0 |
| Unity editor scripts | 200 | 192 |

The rest are mostly readings of one single material. They stay until someone checks that material.

## New open items

| Item | Why it is open |
|---|---|
| Second pass of an effect | 128 materials paint twice (often: darken or multiply, then glow). The Game 1:1 view draws both; the other views, the exports and Unity draw one |
| Clamped textures in Unity | the textures repeat there; 96 uses are clamped in the game |
| Second texture coordinate of particles in Unity | fixed per effect today; the emitter's flag decides. The export already has the flag |
| Dome normal of lit particles in Unity | we use a flat one |
| Rest value of `ModelColor` on effects | 0.5 fits the shaders that double it. If it is 0.5 everywhere, 1999173, 2140704, 2247724 and 2709084 are twice too bright in Unity |
| 42 effect shaders that still differ | see section 6. 33 more gave too few painted pixels or could not be run |
| `shSunData.w` and the source of the environment cube | the code that uses them was not found |
| `hsarmr` rows on armor | the game sets them; Castlemist does not |
| Placement shells (46230) | whether the client hides them |
| 35 dye shaders without a clear form | see section 1 |

## The owner can settle these

1. **Fish schools:** is there ever a plain blue ball or egg around a school of fish? If not, the
   client hides the placement shells.
2. **Mixed layouts:** wear heavy boots with a high shaft and light gloves (or the other way round).
   Does a piece of the glove texture show on the boot shaft? The code says it should.
3. **Bare coats:** does coat 1751187 stay dark grey between its glowing lines at the top of the
   pulse? The code says so.
4. **Night glow:** in thick fog, does a mount's glow fade with the mount? The code says so.
