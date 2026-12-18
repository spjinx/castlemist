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

Design note for branch `cm/map-game-look`, written 2026-12-17 before the code.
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
| **Terrain** | the chunk's `loResMaterial` / `hiResMaterial` AMAT (187795 / 187794 on Queensdale and Lion's Arch), slots by `texIndexArray` position | PS 48 transcribed (`gw2-world-materials.md` §1.2); UV routing PROVEN per AMAT (§1.5): TEXCOORD0 = page UV, TEXCOORD1 = ground UV; page sub-rect PROVEN (`gw2-world-frame.md` §4.3); lo-res PS needs only the light buffer (slot 14) | binding by position (consistent, UNPROVEN in client code, §1.1); ground repeats per chunk and the TexTransform values (UNPROVEN, §1.6); hi- vs lo-res switch (`swapDistance` is the candidate, UNPROVEN); `pickerSolid` channel order |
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
5. no post-process (`effect[]` tint/saturation/CLUT are not applied: labelled).

## 3. Removing the caps without stalls

- **No range, no instance cap.** Every placed prop and zone instance inside the
  view's own far plane and frustum is a game-shader candidate.
- **LOD.** `WorldGamePass` keeps per-LOD index ranges (the MODL's
  `lodIndices`), picked per instance by the props' screen-size rule
  (`world_draw.cpp screen_lod`), so distant instances cost few triangles.
- **Adaptive draw budget, not a cap.** A pure controller (`GameDrawBudget`)
  sets the frame's game draw-call allowance from the last frames' CPU time
  against a target (16 ms): it shrinks when frames run long and grows back to
  unlimited when they are short. Candidates are taken nearest first; past the
  allowance they draw in the Materials look that frame and are counted ("over
  budget"), so nothing vanishes and the UI keeps its frame rate.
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
- ground repeats per chunk: `groundRepeatsPerChunk` (castlemist's value, as
  Materials), TexTransform0/1 identity: **UNPROVEN**;
- water: the Materials preset water (the game's water shader needs a
  reflection target, a scene colour copy and `wtrprm*`; follow-up);
- animated props: the Materials skinned pass (follow-up: game skinned VS);
- foliage beyond the draw budget, and its distance dither: Materials look;
- fog: dataGlobal's haze slot for the sky time; zone-blended hazes UNPROVEN;
- no SSAO, no post-process, no local lights, no shadows.

## 5. Stages

a. `WorldShading::InGame` + map window button; Shader pass unlimited
   (LOD, adaptive budget, streaming).
b. Terrain on its lo-res game material.
c. Water — expected follow-up (see §1).
d. Foliage on game shaders.
e. Animated props — expected follow-up (see §1).
f. Fog uniforms from the haze, light pre-pass over all game-drawn surfaces,
   frame order of §2.

Each stage leaves Geometry, Materials and Shader as they are.

## 6. Status after implementation (2026-12-17)

Done: stages a, b, d and f. Water (c) and animated props (e) keep their
labelled Materials fallbacks; their plans are §7 and §8.

| part | In-game draws it with | evidence | approximated or castlemist's choice |
|---|---|---|---|
| static props | their AMAT's DXBC, LOD by screen size, no range or cap | PROVEN (as Shader) | ModelColor 0.5; adaptive budget (16 ms CPU target) sends the farthest past it to Materials that frame |
| terrain | each chunk's lo-res AMAT (187795 on both test maps), positional textures, TEXCOORD0 page UV / TEXCOORD1-2 ground UV | UV routing and page rect PROVEN | lo-res everywhere (hi-res switch UNPROVEN); binding by position UNPROVEN in client code; TexTransform identity; ground repeats = `groundRepeatsPerChunk`; normals read back at 8 bits per axis |
| foliage | the zone model's AMAT, same pass and budget as props, nearest first | as props | only instances fully faded in; the fade band keeps castlemist's dither (the game's stipple fade is not traced); no wind |
| fog | `FogParam0`, `FogColor*`, `FogDepthCue` per frame from the env haze (slot 0 day, 1 night) | derived (gw2-sky.md §A.2) | the block covering most of the map (§A.7, UNPROVEN per camera); the Materials fallbacks fog to the same `FogColorFar` on a linear ramp through the game's half-way distance |
| lighting | light pre-pass over every game-drawn surface (terrain, props, foliage), then `kLightAccum` | frame order PROVEN | no SSAO, no local lights, no shadows (white shadow map) |
| sky | castlemist's baked sky, drawn first | as before | — |
| post | none | — | `effect[]` tint, saturation, CLUT not applied |

Fog seen from far away: the default overview camera of a whole map sits
tens of thousands of units out, past `distRange`, so the game's formula
hazes the whole map. That is the formula, not a bug; fly in.

## 7. Follow-up: water on its game shader (stage c)

The env water preset's AMAT (187551 on Queensdale), PS 3, samples a runtime
reflection, the scene depth (role 35) and a copy of the scene colour
(role 36) (`gw2-world-materials.md` §6). Steps:

1. **Scene colour copy**: after the opaque passes, copy the back buffer
   into a sampled texture (non-MSAA target), bound at role 36.
2. **Scene depth**: create the depth buffer typeless (R24G8 / R32) so it
   can be read as an SRV, or write the linear depth the frame order already
   names into an R32F target; bind at role 35.
3. **Reflection**: a mirrored pass about the water plane (sky, terrain,
   opaque props) into a half-resolution target; until then the env cube or
   the baked sky as a labelled stand-in.
4. **`wtrprm*`**: stored zero in the AMAT and filled by the client from the
   preset. Trace the client's writer before using any preset field; until
   then UNPROVEN values, labelled.
5. Draw it after the opaque passes and before the blended ones, with the
   view's existing water quad (the water outline is still
   `gw2-world-frame.md` §6.2's open question).

Tests: a synthetic AMAT reading roles 35 and 36 checks the bindings on a
device; a real-data trace of 187551 checks its slots; shots of Queensdale's
river and Lion's Arch's harbour.

## 8. Follow-up: animated props on game skinned shaders (stage e)

1. Trace the bone-palette uniform layout the game's skinned VS reads for a
   prop (the main window's single-model game path is the reference).
2. Give `GameModelWorld` the skinned vertex stream (GVertex's bone indices
   and weights) and a skinned input layout.
3. Per instance, write the pose palette the Materials skinned pass already
   computes (`pose_skinned`) into the VS cbuffer at the traced offset.
4. `select_game` stops sending `clip >= 0` instances to Materials when their
   model's VS is skinned.
5. A skinned variant of the light pre-pass VS so they join the G-buffer.

Tests: a synthetic skinned VS with a two-bone palette on a device; a
real-data clip (door 499261, or a Queensdale windmill) drawn in place.
