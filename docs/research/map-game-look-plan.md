---
id: map-game-look-plan
type: plan
title: "Map window: the In-game shading mode (plan)"
topics:
  - materials-shaders
  - terrain-world
status: active
---

# Map window: the "In-game" shading mode (plan)

Design note, written 2026-12-17 before the code.
The owner's choice: **"Whole scene, game look"**: terrain, water, foliage and
animated props drawn on the game's own shaders, with the map's lighting, fog
and sky, and no distance or count cap.

Evidence labels as in the research notes: **PROVEN** (the game's DXBC or
client code says so), **derived** (static code, one link inferred),
**UNPROVEN** (castlemist's choice or guess).

## 0. Where we start

`WorldView` (`src/render/world_view.cpp`) shades three ways. Shader
(`WorldShading::Shader`) draws only **static props within
`WorldMaterialSettings::shaderRange` = 6000 units, at most
`shaderMaxInstances` = 1500**, with their own DXBC (`src/render/world_game.*`):
one draw per instance and submesh, LOD0 only, a light pre-pass over just those
props (`WorldGamePass::light_prepass`: a world-normal G-buffer, then
`kLightAccum` off the env rig's SH uniforms). Everything else (terrain, water,
foliage, animated props, far props) is the Materials look. The game shaders'
fog uniforms are all zero (`game_base_uniforms`, `game_material.cpp:513`), so
game-drawn props are never fogged while the Materials look around them is.

## 1. What each part needs, and what the research pins down

| part | the game draws it with | what we know | what is unknown |
|---|---|---|---|
| **Props, static** | their MODL material's AMAT, opaque then blended effect | PROVEN, already drawn (`world_game.cpp`, `scene.cpp render_scene_game`) | per-placement `color`/`constants` (`gw2-world-materials.md` §3) |
| **Terrain** | the chunk's `loResMaterial` / `hiResMaterial` AMAT (187795 / 187794 on Queensdale and Lion's Arch), slots by `texIndexArray` position | PS 48 transcribed (`gw2-world-materials.md` §1.2); UV routing PROVEN per AMAT (§1.5): TEXCOORD0 = page UV, TEXCOORD1 = ground UV; page sub-rect PROVEN (`gw2-world-frame.md` §4.3); lo-res PS needs only the light buffer (slot 14) | binding by position (consistent, UNPROVEN in client code, §1.1); the TexTransform values (UNPROVEN, §1.6; the ground repeats are `tiling[1]`, PROVEN); hi- vs lo-res switch (`swapDistance` is the candidate, UNPROVEN); `pickerSolid` channel order (settled since: the file stores B, G, R, A, castlemist keeps R, G, B, A; `gw2-world-frame.md` §4.2) |
| **Water** | env water preset's AMAT (187551 on Queensdale), PS 3 | its slots (`gw2-world-materials.md` §6): pattern, churn, bump, a runtime **reflection** target, **scene depth** (role 35), env cube, **scene colour copy** (role 36), shadow map | `wtrprm*` (the VS's bump UVs) are stored zero and filled by the client from the preset (UNPROVEN mapping); the water's outline (`gw2-world-frame.md` §6.2); AMAT 188555's role |
| **Foliage** | the zone model's own MODL material AMAT (zone models are ordinary MODL files in `WorldScene::models`) | the same path as props; the shader pool already traces every scene model | the client's distance fade for game-drawn foliage (castlemist dithers its own; the game's stipple uniform is not traced); wind uniforms |
| **Animated props** | the MODL material AMAT, skinned VS (a bone palette in the vertex cbuffer) | clips and poses are decoded (`WorldView`'s skinned Materials pass) | the game VS's palette uniform layout for props (the main window's single-model path is the reference); not wired into `WorldGamePass` |
| **Sky** | sky dome, cards, clouds (`gw2-sky.md`) | baked equirect, drawn first (`set_sky`); approximate bake labels its inputs (§A.8) | camera-dependent parts (cloud scroll, `location` cards) |
| **Fog** | `VSCalculateFog` in every game VS | formula **derived** from the HLSL text in Gw2-64.exe (`gw2-sky.md` §A.2): `FogParam0 = (1/(d1-d0), -d0/(d1-d0), 1/(h1-h0), -h0/(h1-h0))`, `FogColorNearMinusFar = near - far`, `FogColorFar = far`, `FogColorHeight = height`, `FogDepthCue = depthCue`, from the env haze slot (0 day, 1 night) | the register store link (derived); which env block a camera sees (zone blend by position, `gw2-sky.md` §A.7) |
| **Lighting** | deferred light buffer (slot 14) from a normal G-buffer + SH rig + sun | `gw2-frame-pass-order.md`, `gw2-engine-uniform-values.md`: ScreenDims order, LightBuffer vector, SH rig; castlemist's reconstruction already used by Shader mode | SSAO term (not reconstructed); local lights (`LightCount` = 0 offline); shadows (white shadow map = fully lit) |

## 2. Frame order (`gw2-frame-pass-order.md`)

The game: normal G-buffer prepass of every drawn opaque surface; linearize
depth; SSAO + light accumulation into the light buffer; material pass (each
model again, its own shader, × light buffer, vertex fog); post; UI.

In-game mode keeps that order:

1. sky (castlemist's bake, as now; the game draws it inside the scene);
2. **light pre-pass over everything the game shaders will draw this frame**:
   terrain chunks, props, foliage (today: only the near props);
3. light accumulation (`kLightAccum`, SH rig; no SSAO: labelled);
4. material pass: terrain, opaque props, opaque foliage, then the Materials
   fallbacks, water, then blended submeshes back to front;
5. the colour filter (`effect[]`: glow, tint, saturation, colour table; gw2-colour-filter.md, added later).

## 3. Removing the caps without stalls

- **No range, no instance cap.** Every placed prop and zone instance inside the
  view's own far plane and frustum is a game-shader candidate.
- **LOD.** `WorldGamePass` keeps per-LOD index ranges (the MODL's
  `lodIndices`), picked per instance by the props' screen-size rule
  (`world_draw.cpp screen_lod`), so distant instances cost few triangles.
- **No draw budget** (the owner, 2026-12-17: "Frame budget doesn't matter
  for a viewer like this"). Every candidate draws on its game shader every
  frame. The first version had an adaptive draw budget (`GameDrawBudget`, a
  16 ms CPU target that sent the farthest instances past it to the Materials
  look for a frame); it is removed, with its setting (`inGameTargetMs`), its
  hook (`GW2_MAPWIN_INGAME_TARGET_MS`) and its "over budget" counts. Frame
  times before and after are in §6.
- **Streaming builds.** Game materials are traced on the shader pool (as now,
  queue sorted around the camera) and built on the UI thread under the
  existing 4 ms per-frame budget, nearest model first, with no range limit.
  Terrain AMATs are traced once per distinct AMAT on their own worker; each
  chunk's GPU state is built under the same budget.
- **Memory.** Game vertex buffers use the 148-byte `GVertex`; the status
  line and the headless stats report their size (`shaderMB`).

## 4. Fallbacks, labelled

Anything not on a game shader draws in the Materials look and is named in the
status line ("to Materials: …") and in `warnings()`:

- terrain chunk whose AMAT trace failed or whose textures are pending → its
  Materials terrain;
- hi-res terrain material: not drawn (lo-res everywhere; the switch is UNPROVEN);
- ground repeats per chunk: `tiling[1]`, as the game (`groundRepeatsPerChunk` only for a
  chunk that stores none), as Materials. TexTransform0/1 identity:
  **UNPROVEN**;
- water: the Materials preset water (the game's water shader needs a
  reflection target, a scene colour copy and `wtrprm*`; follow-up);
- animated props whose model cannot skin on its game shaders (the skinned VS
  failed to build, or a vertex indexes a bone past the pose or the palette):
  the Materials skinned pass (§8);
- fog: dataGlobal's haze slot for the sky time; zone-blended hazes UNPROVEN.
  The map window's Fog toggle (on by default) turns every look's fog off for
  inspection: game-shader fog uniforms zeroed, no Materials distance fog;
- no SSAO, no post-process, no local lights, no shadows.

## 5. Stages

a. `WorldShading::InGame` + map window button; Shader pass unlimited
   (LOD, streaming; the draw budget it first had is removed, §3).
b. Terrain on its lo-res game material.
c. Water (done, §7).
d. Foliage on game shaders.
e. Animated props on their game skinned shaders (done, §8).
f. Fog uniforms from the haze, light pre-pass over all game-drawn surfaces,
   frame order of §2.

Each stage leaves Geometry, Materials and Shader as they are.

## 6. Status after implementation (2026-12-17)

Done: all stages, a to f (water §7; animated props §8, 2026-12-17). The
draw budget is removed (§3) and the map window has a Fog toggle.

| part | In-game draws it with | evidence | approximated or castlemist's choice |
|---|---|---|---|
| static props | their AMAT's DXBC, LOD by screen size, no range, cap or draw budget | PROVEN (as Shader) | ModelColor 0.5 |
| animated props | their AMAT's DXBC: smooth-skinned meshes on the skinned VS (variant 1) with the pose as `grbones`, rigid attaches on the plain VS with the bone folded into `World` (§8) | `grbones` layout and BLENDINDICES / BLENDWEIGHT maths PROVEN from the DXBC; variant choice and rigid rule from the client (§8) | the pose is castlemist's clip playback (every placement at phase 0, looping: UNPROVEN); a model that cannot skin falls back to the Materials skinned pass, counted |
| terrain | each chunk's lo-res AMAT (187795 on both test maps), positional textures, TEXCOORD0 page UV / TEXCOORD1-2 ground UV | UV routing and page rect PROVEN | lo-res everywhere (hi-res switch UNPROVEN); binding by position UNPROVEN in client code; TexTransform identity; ground repeats = `tiling[1]`; normals read back at 8 bits per axis |
| foliage | the zone model's AMAT, same pass as props | as props | up to the middle of the fade band, none beyond (the game's stipple fade is not traced); no wind |
| fog | `FogParam0`, `FogColor*`, `FogDepthCue` per frame from the env haze (slot 0 day, 1 night) | derived (gw2-sky.md §A.2) | the block covering most of the map (§A.7, UNPROVEN per camera); the Materials fallbacks fog to the same `FogColorFar` on a linear ramp through the game's half-way distance; the Fog toggle (castlemist's, for inspection; the game always fogs) zeroes the uniforms and the ramp |
| lighting | light pre-pass over every game-drawn surface (terrain, props, foliage), then `kLightAccum` | frame order PROVEN | no SSAO, no local lights, no shadows (white shadow map) |
| water | the light preset's water preset AMAT (187551 on both test maps, VS 0 / PS 3) over a grid at the plane, after the opaque passes and before the blended ones, with a scene colour copy (role 36), the depth resolved to view depth / far (role 35) and a planar reflection (role 46) | shader inputs, sampler roles, frame position, the reflection's upside-down sampling and ScreenDims = (1/w, 1/h, near, far) from the DXBC; shore and specular constants through the AMAT's constant tokens | the client-filled `wtrprm*` / `wtrclr*` / `BlurryWater` and the vertex depth weight (UNPROVEN readings of the preset, §7); reflection without foliage, animated props or game shaders; no shadow map, env cube unused, shore-churn stencil id 0 |
| sky | castlemist's baked sky, drawn first | as before | — |
| post | the env chunk's `effect[]`: glow, tint, saturation, colour table (gw2-colour-filter.md) | formulas read in the client's shaders | no blur by distance, light rays, corner shadow or edge smoothing |

Fog seen from far away: the default overview camera of a whole map sits
tens of thousands of units out, past `distRange`, so the game's formula
hazes the whole map. That is the formula, not a bug; fly in. Use the Fog
toggle to look at the map without it.

### How a picture is drawn (2026-12-31)

The card does its part of an In-game picture in 3 to 6 ms; the rest was the
processor's. So the work is split like this:
- `GameList` (`world_game.h`) holds what to draw as plain data: the draw calls
  in their order and all their constants. It never touches Direct3D.
- `FrameWorkers` keeps up to five more threads. They choose the props, work out
  the poses and fill the lists while the main thread draws what comes first.
- `FrameConsts` sends the constants of a whole pass in one buffer. Each draw
  only says where its own begin (Direct3D 11.1; without it, small buffers).
- Only what differs from the draw before is set.
- The order of the draws is the same as one by one, so the picture is too.
- The picture in the water is only drawn when some water is in view.

### Frame times without the draw budget (2026-12-17)

Setup for all rows:
- Headless (`GW2_MAPWIN_SHADING=ingame`, `GW2_MAPWIN_BENCH=30`), debug
  build, 1280x720, the same machine.
- CPU / GPU ms are the medians of the 30 bench frames. Where there are two
  values, the run was repeated.
- "before" is `50c169a` (adaptive budget, 16 ms target). "after" is this
  branch (no budget, animated props on game shaders).
- The overview is the start camera (`frame_all`); props is
  `GW2_MAPWIN_FOCUS=props`.

| view | before: game inst / draws (over budget) | before CPU / GPU ms | after: game inst / draws | after CPU / GPU ms |
|---|---|---|---|---|
| Queensdale overview | 1151 / 2423 (7019) | 21.9, 22.6 / 17.8, 18.7 | 8354 / 18488 | 59.6, 55.5 / 52.0, 48.1 |
| Queensdale props | 1155 / 3008 (817) | 14.7 / 13.0 | 2021 / 5346 | 14.9 / 12.4 |
| Lion's Arch overview | 843 / 2190 (14354) | 18.1, 21.1 / 11.4, 14.4 | 15473 / 32567 | 63.9, 68.1 / 56.6, 60.2 |
| Lion's Arch props | 1904 / 3920 (0) | 10.8 / 9.4 | 1955 / 4089 | 13.2 / 12.2 |

The two changes measured apart:
- **Removing the budget, static props.** `50c169a` with the budget off
  (`GW2_MAPWIN_INGAME_TARGET_MS=0`) on the Queensdale overview: 8170
  instances, 44.6 / 40.6 ms.
- **The animated props.** The rest of the after column is the 184 (overview)
  or 51 (Lion's Arch props) animated placements that now draw on game
  shaders. That is about 11-15 ms on the Queensdale overview and 2.4 ms CPU
  for the 51.
  - Each one is a separate draw.
  - Each draw uploads the full skinned cbuffer (about 16.7 KB with the
    255-entry palette).
  - Each one also gets a 16 KB pre-pass palette.

**Bright far props.** Some far props show nearly white through the haze on
their game shaders: Lion's Arch's sails, and about 40 pixels of specks on
the Queensdale overview.
- This is not new. `50c169a` with its budget off draws the same pixels.
  With its budget on, those props were over budget and drew in the
  Materials look.
- Not investigated yet. Candidates are a blended or unlit effect that the
  fog weighs differently, or a material colour the game sets per placement.

## 7. Water on its game shader (stage c): done 2026-12-17, and what remains

The env water preset the light preset picks (`environment.water[light.presetIndex]`,
pairing UNPROVEN as before) names AMAT 187551 on Queensdale and Lion's Arch.
Its colour effect, disassembled from the current dat, is VS 0 / PS 3 (render
state 0, pass flags 0x4000: opaque, depth written). What it reads:

- **VS 0**: POSITION, NORMAL, COLOR (only `.w`, squared, as a depth weight
  `w`); the `World` rotation only; bump UVs `xy * wtrprmv.xxyy + wtrprmd` (two
  layers, axis-aligned: the shader cannot rotate a bump UV, so a stored angle
  can only steer the scroll); pattern UV `xy * wtrprme.x + wtrprmv.zw`; shore
  churn UVs from `Time` and `ShoreChurnLowA` / `ShoreChurnHighA`; fog as
  `VSCalculateFog`.
- **PS 3** samplers: t0 bump (texture 2), t1 pattern (3), t2 / t3 churn low /
  high (0, 1), t10 reflection (engine role 46, new), t12 scene depth (35), t13
  env cube (33), t14 scene colour copy (36), t15 shadow map (37).
- **PS 3** maths: refraction at `screenUV + N.xy * wtrprmp.z * w`, kept only
  where the scene behind is farther (`ScreenDims.z / (ScreenDims.w - d (w - z))`
  against the depth texture: with `zw = (near, far)` that is view depth / far,
  so the depth texture holds view depth / far); reflection at
  `(u - N.x k, 1 - v - N.y k)`: upside down, i.e. a planar reflection drawn
  from the mirrored camera; tint `lerp(1, lerp(wtrclrs, wtrclrd, N.V), w)`;
  fresnel `pow(1 - |N.V|, wtrprmp.w)`; shore fade
  `smoothstep((depth * far - near - clip z) / (ShoreDepth.x / |cos|))`; the
  pattern; a VSM shadow; shore churn foam where the scene copy's alpha (a
  stencil id) passes; sun specular from `SpecularCp`; fog.

What castlemist does (`world_ingame.h`'s water block, `WorldGamePass::build_water`
/ `draw_water`, `WorldView`'s `draw_water_reflection` / `draw_game_water`):

1. **Trace** (`trace_water_game_material`): positional like terrain (a
   sampler's `gameTex` is the position in the preset's `textureFilenames`);
   engine samplers keep their role (`GameSamplerCPU::engineRole`). The
   preset's constants bind by name, then through the shaders' own constant
   tokens (one per non-sampler uniform, in order): that is how `spclr`,
   `shrclr`, `wtrshr`, `shrcl`, `shrclb`, `shrch`, `shrchb` reach
   `SpecularCp`, `ShoreColor`, `ShoreDepth`, `ShoreChurn*` (pairing by
   position, checked on both maps: `SpecularCp.w` = 2048).
2. **Mesh**: the terrain height grid coarsened to at most 256 cells a side,
   the cells with any sample under the plane or without terrain, plus quads
   out to the map bounds (open sea); COLOR.w = depth / depthAttenuation.
3. **Reflection**: before the main pass, from the mirrored camera (up negated,
   so the image is upside down as PS 3 samples it), with Lengyel's oblique
   near plane at the water (2 units under it), into a half-size target: sky,
   Materials terrain, Materials static props less NO_REFLECTION (prop flags
   bit 12).
4. **After the opaque passes**: the back buffer's alpha is cleared to 0 and
   the frame copied (role 36); the depth buffer, now typeless, is resolved to
   view depth / far into an R32F target (role 35); the water draws with
   `ScreenDims = (1/w, 1/h, near, far)` and the client uniforms below.
5. **Client uniforms** (castlemist's reading, UNPROVEN): tiling
   `bumpTile / waterTileUnit` and `patternTile / waterTileUnit`; scroll
   `speed * t * (cos, sin)(angle in degrees)`, frac'd; `wtrprmp =
   (bumpScale0, bumpScale1, distortAmount, surfaceFresnel)`; `wtrclr*` the
   preset colours as B, G, R, A; `BlurryWater = 0` (the reflection alone).
6. **Fallbacks**: until the material and its textures are ready, or when it
   fails, the Materials preset water draws (status line "water pending" /
   "water to Materials (failed)", a warnings line). The `inGameWater` setting
   (`GW2_MAPWIN_WATER=materials`) turns it off for comparisons.

Measured (headless, 1280x720, debug build, `GW2_MAPWIN_FOCUS=water`, 30
bench frames, median CPU / GPU ms): Lion's Arch 4.00 / 1.62 with water,
3.42 / 1.29 with the Water layer off, 3.46 / 1.46 with the Materials water;
Queensdale 12.13 / 11.62 with water, 12.81 / 11.03 off (noisy, max 14.0 /
12.4), 13.95 / 11.73 with the Materials water. GPU memory: 0.24-0.39 MB of
mesh plus 9.2 MB of targets at 1280x720 (scene copy, resolved depth,
half-size reflection and its depth).

Remaining:

- Trace the client's writer of `wtrprm*`, `wtrclr*` and `BlurryWater` (the
  strings and `Engine\Map\Water\Water.cpp` are in Gw2-64.exe) to replace the
  readings in 5, and what it writes into COLOR.w.
- Where the game draws water: `watr` surfaces and rivers (none on the test
  maps) are not drawn; `gw2-world-frame.md` §6.2's outline question stands.
  The grid's shoreline is only 1/256 of the map fine.
- The reflection's content (foliage, animated props, game shaders) and size;
  `waterReflectionParams` in the exe may say what the game puts there.
- The scene copy's alpha (the stencil id), the env cube (role 33), the shadow
  map (37) and `WorldToShadow*` for the VSM term.
- ScreenDims for the other game shaders: they read only `xy`; whether the game
  sets `zw = (near, far)` for every shader is not checked.

Tests: `material_edit.water_constants_pair_with_their_uniforms_through_the_shader_tokens`,
the `world_ingame.water_*` maths, `world_game.ingame_water_binds_scene_copy_depth_and_reflection`
(a synthetic AMAT reading roles 35, 36 and 46 on a device),
`world_game.ingame_real_water_amat_traces_and_builds` (187551 on both maps),
`map_window.ingame_status_text`; shots in `build/shots/` (not committed).

## 8. Animated props on game skinned shaders (stage e): done 2026-12-17

Queensdale has 280 `propAnimArray` placements on 83 models. The most-placed
ones cover each case:
- 71947, a torch: rigid only.
- 81068, a gate: smooth, AMAT 75863.
- 85106, a tree: mixed.
- 70828 and 79896, salmon: smooth, AMAT 22906.

### What the game does

- **Variant choice (PROVEN, client code, `gw2-animation-banks.md` "Rigid
  attach", `gw2-amat-draw-state.md`).** `BgfxDraw_MeshDrawLoop`
  (`0x140AB2CA0`) asks for vertex-shader variant 1 only when the mesh flags
  carry both blend weights (`0x2`) and blend indices (`0x4`). Without a
  variant 1 in the effect, `BgfxShader_FindVsVariant` falls back to
  variant 0.
- **Rigid attaches (PROVEN, same notes).** A mesh with a bone binding and no
  weights is drawn with variant 0. The bone's animated world matrix is
  already folded into the surface transform, so it lands in `World`.
- **The skinned VS (PROVEN, DXBC of AMATs 75863 VS 9, 22906 VS 10, 85101 and
  14084).**
  - It declares `mat4 grbones[255]` (bgfx type 4, 1020 registers) after its
    TexTransforms: byte 368 in 75863's VS, 304 in 22906's. castlemist takes
    the offset from each shader's uniform table.
  - It reads `BLENDINDICES` as `uint4` and shifts each index left by 2.
  - It dots rows 0..2 of each palette entry with `(POSITION, 1)`, weights
    them by `BLENDWEIGHT` (a float4, not renormalised) and sums them into the
    world position. It then fogs and projects that position with
    `ViewProjection`.
  - It declares `View` where the plain VS has `World`. It declares `NORMAL`
    but does not read it.

### What castlemist does

`world_ingame.h`'s animated-props block, `WorldGamePass::can_animate` /
`draw_animated`, and `WorldView::select_game` / `game_pose`:

1. **Extraction.** `AmatSet::skinVsIndex` is the `vertexShaderVariants`
   entry with variant id 1 whose shader reads bones (the blended effect's own
   entry for blended materials). `GameMaterial::vsSkinDXBC` /
   `vsSkinUniforms` / `vsSkinConsts` hold that VS beside the plain one.
   `game_input_layout` lays `BLENDINDICES` / `BLENDWEIGHT` out over
   `GVertex::bidx` / `bwt` in the type the DXBC declares.
2. **Mesh kind.** `game_mesh_skin_kind` follows the client's flag test.
   - Smooth (skin and both flags): the skinned VS.
   - Rigid (skin without both flags): the plain VS with
     `World = pose[bone] * instance` (`game_rigid_world`).
   - Static: the plain VS.
3. **Palette.** `grbones[b] = transpose(pose[b] * instance World)`
   (`game_bone_palette`), the bgfx layout `World` is written in, as
   `gw2bgfx_view.cpp` does for the single-model view. It goes into the
   skinned VS's cbuffer at the traced offset, together with that shader's own
   dynamic uniforms (fog, `ViewProjection`, `View`) and constants.
   - Bones are indexed by skeleton index: `ModelPreview` already maps each
     mesh's binding slots to skeleton joints. This equals the client's
     per-mesh binding palette as long as every vertex's joint is below 255
     (derived).
   - A model whose vertices index past the pose or the shader's palette is
     not drawn on game shaders (`can_animate`).
4. **Pose.** The pose is the existing map-prop playback: `pose_palette` per
   (model, clip) at the material clock, shared with the Materials skinned
   pass. Every placement starts at phase 0 and loops (**UNPROVEN**: the
   game's per-placement phase and rate are not traced). With Motion off it
   freezes, as the Materials pass does.
5. **Light pre-pass.** Smooth meshes join the G-buffer through a skinned
   variant of castlemist's normal VS (`kNormalGBufferSkin`, same palette as
   row-vector matrices). This is castlemist's shader; the game's skinned
   pre-pass VS is not traced. Rigid meshes use the rigid `World`.
6. **Builds.** `prepare_game` now also builds the models of animated
   placements under In-game. Before this change, a model placed only as
   animated never built.

### Fallbacks, labelled in the status line and `warnings()`

- A model whose skinned VS fails to build, or that indexes a bone past the
  palette, draws its animated placements on the Materials skinned pass.
  - They are counted in "to Materials: … N animated".
  - `shaderSkinModelsFailed` in the stats.
  - A warnings line.
- A smooth mesh whose AMAT has no variant 1 draws unskinned in bind pose with
  the plain VS, as the client's fallback does.
  - `shaderSkinModelsUnskinned` in the stats.
  - A warnings line.
- Shader mode is unchanged: animated placements stay on the Materials
  skinned pass there.

### Measured

Headless, debug build, 1280x720 (§6 for the frame times):

- **Queensdale.**
  - 184 animated placements draw on their game shaders in the overview, 49 in
    the props view, 191 with `GW2_MAPWIN_FOCUS=animatedclear`.
  - None fall back: 0 to Materials, 0 skinned VS failed, 0 unskinned.
- **Lion's Arch.**
  - 276 in the overview, 51 in the props view, 263 with `animatedclear`.
  - None fall back.
  - The airship near the start camera draws on its game shaders and moves:
    109 pixels change inside its screen rectangle between
    `GW2_MAPWIN_TIME=0.3` and `0.9`.
  - Before this change (`50c169a`, same camera) the same rectangle differs
    in 16582 pixels, because the airship was on the Materials skinned pass.
- **Queensdale's nearest animated placement.** It sits inside a mine
  scaffold whose poles have no collision, so no heading gives a clear shot
  of it.
- **The real shaders.** `grbones` is at 368 in the gate's skinned VS (AMAT
  75863) and at 304 in the salmon's (AMAT 22906). Both take uint4
  BLENDINDICES (`world_game.ingame_real_animated_props_carry_their_skinned_vs`).

Shots, in `build/shots/`, not committed:
- `la_animclear_grid.png`: before, after at t=0.3, after at t=0.9, after
  with fog off.
- `la_animated_base_head_t2.png`.
- `qd_head_props_fog_on_off.png` and `la_head_props_fog_on_off.png`.

### Tests

- `world_ingame.mesh_skin_kind_follows_the_fvf`
- `world_ingame.bone_palette_blends_like_the_skinned_vs` (two bones, against
  `p * pose_b * World`)
- `world_ingame.bone_palette_rejects_bad_poses_and_clamps_to_the_slots`
- `world_ingame.rigid_world_folds_the_bone_into_the_instance`
- `world_materials.ingame_animated_prop_draws_on_its_skinned_game_shader`: a
  synthetic skinned VS with the real layout on a device. The smooth half and
  the rigid half are each drawn in bind pose and gone after the clip's jump.
- `world_materials.ingame_animated_prop_fallbacks`: a VS that fails to build
  goes to Materials and still draws; with no variant 1, the mesh draws
  unskinned.
- `world_game.ingame_real_animated_props_carry_their_skinned_vs`: 81068 and
  70828 carry their skinned VS, `grbones` at 368 / 304, uint4 indices; 71947
  is rigid only.

### Remaining

- The game's per-placement animation phase and rate (`propAnimArray` fields).
- The game's skinned pre-pass VS.
- Models with more than 255 joints used by vertices (none seen on the test
  maps).
