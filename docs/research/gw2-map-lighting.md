---
id: gw2-map-lighting
type: research
title: "gw2-map-lighting"
topics:
  - materials-shaders
  - terrain-world
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation:
  - tools/world/castlemist-world.schema.json
samples: []
name: gw2-map-lighting
description: GW2 per-map env lighting layout (warm sun + cool fills) + castlemist reconstruction-shader fix that stopped models blowing out to flat white
metadata: 
  node_type: memory
  type: project
  originSessionId: 2f6f1674-8f99-4cd3-88f9-9dd7abdb5770
  modified: 2026-07-25T10:05:48.882Z
---

**GW2 per-map environment lighting (mapc `env` chunk, PackMapEnvDataGlobalV75).** Sun/ambient live in `env`, NOT `lght` (lght here had only point/spot/volume lights, all count 0). Path: `env → dataGlobal → dataGlobal*(V75) → lighting[3]` (time-of-day presets: day/dusk/night) → each `PackMapEnvDataLightingV75{ lights: ptr_array_ptr<PackMapEnvDataLightV75>, shadowInfluence float, backlightColor byte3, backlightIntensity float }`. **`PackMapEnvDataLightV75` is byte-packed (no field alignment), 24-byte stride:** `color` byte3 @+0, `intensity` float @+3 (**unaligned**), `direction` float3 @+7 (unaligned, normalized). Verified map 182587: light0 = warm SUN color(255,233,192) intensity **1.3** dir(0.707,0,0.707); lights1-7 = dim COOL sky fills (intensity 0.1–0.3, e.g. blue (124,172,248)). So the real rig is ONE dominant warm sun + several weak coloured fills — energy-sane. `env` also carries `effect[3]` post-processing (ssaoAmount, glow, focalDepth/Range, saturation, tint) → these filter the finished 8-bit picture; there is no HDR picture and no tone mapping (gw2-colour-filter.md).

**White-model bug fixed (2026-07-17).** `model_renderer.cpp` `kHLSL` reconstruction shader (Full mode, used by single-model AND `render_scene` map props) `envLight()` summed three near-white lights (0.85+0.45+0.30) on a bright ambient → peak radiance ~2.1, so any albedo > ~0.48 clipped **flat white** after `saturate()` before gamma (the user's "putih" props). Fix, calibrated to the env rig above: one bright warm key (`kSun` 1.00,0.91,0.75, mostly Lambert), weak cool fill (`kSky`) + rim, hemisphere ambient with a non-trivial floor (`lerp(0.21..,0.34..)` so shadow-side steep cliffs keep detail, not black), ambient NOT scaled by exposure. Added `tonemapGamma()` = `1-exp(-c*1.05)` then `pow(.,1/2.2)` — exponential highlight rolloff asymptotes to 1 (no flat-white clip); replaces the hard `saturate()` in the terrain + main-model albedo paths. Note: dark rock cliffs SHOULD read near-black.

**REAL per-map env lighting NOW WIRED into the GameShader path (2026-07-25).** `castlemist::model::Extractor::parseMapEnv(preset=-1)` (gw2model.hpp) template-navigates `env → dataGlobal(ptr) → resolveVariant("PackMapEnvDataGlobal",ver) → lighting[] (array_ptr, 3 time-of-day presets) → [preset].lights[] (ptr_array_ptr) → PackMapEnvDataLightV*{color byte3, intensity float, direction float3}`. `preset=-1` (default) AUTO-selects the BRIGHTEST preset (its dominant light's intensity is highest = daytime) — needed because the day rig is NOT always index 0 (map 181140: idx0=cool 1.2 sun, idx1=warm 1.3 sun). Dominant (max-intensity) light = sun; the rest are intensity-weighted-averaged into a fill/sky ambient colour+summed intensity. Helpers added: `rd8`, `resolveVariant(base,ver)` (nearest ≤ existing variant — template omits e.g. GlobalV77). Output `MapEnvLight{sunDir,sunColor,sunIntensity,fillColor,fillIntensity}` → copied to `MapScene.env` (`MapEnvRig` in entry_extractor.h) in `build_map_scene`. Renderer: `castlemist::render::set_environment_rig(MapEnvRig)`/`clear_environment_rig()` (model_renderer.h) store `g_env_rig`; `apply_env_uniforms()` (split out of `setup_game_uniforms`) derives shSun/shSunData/shSunColor(=color·clamp(intensity)·0.62·GW2_LIGHT)/shRed/shGreen/shBlue(DC=fill·clamp(fillI·0.30,0.12,0.55), +0.30·DC on .y sky gradient)/SunDirection from it. main.cpp calls `set_environment_rig(ms.env)` on map load and `clear_environment_rig()` on single-model load (skins fall back to the baked GW2-daylight default = MapEnvRig in-class defaults). **VERIFIED byte-exact vs the real dat**: standalone harness on mapc baseId 181140 (mftIndex 181140, `env` v75) → parseMapEnv auto-picked preset1, sun=(1.000,0.914,0.753)=(255,233,192) i=1.300 dir(0.707,0,0.707), fill=(0.683,0.834,0.958) i=1.150 — matches the gw2_parse_packfile tree. NB gw2mcp tools: extract maps by `index=` (their `base_id` is off-by-one vs mftIndex). The reconstruction `envLight` (Full mode) is still the calibrated static stand-in (not yet driven by g_env_rig).

**CAMERA-FOLLOWING HEADLIGHT + angle slider (2026-07-25).** Fixes "kamera diubah jadi gelap": the camera is fixed and the MODEL rotates (g_rot), but lights were world-fixed, so orbiting showed the dark side. Now single-model view has a headlight: key light comes from a camera-relative dir so the viewer-facing side stays lit under any orbit. `model_renderer.cpp`: `g_light_follow`(default true)+`g_light_angle`(0..1, default 0.22); `headlight_toward()` = norm(0, sin a, -cos a) with a=0.14+angle·1.70 (~8°..105°; camera looks +Z so 0°=(0,0,-1) straight at the front, larger tilts up-and-over → front darkens); `recon_light_dir()` = -toward (travel dir) when following. CB got a `lightMode` field (reused a `_cbpad` slot, no size change; HLSL `float uExposure; float uLightMode; float2 _cbpad`); `envLight()` branches: mode1 = headlight key from `-uLightDir`, else the old fixed multi-light. Single-model `render()` sets L=recon_light_dir()+lightMode; scene/map/inset stay lightMode 0 (fixed) so maps keep their env look. GameShader: `apply_env_uniforms` overrides shSun with headlight_toward when `g_light_follow && !g_scene_mode` (skins in Shader mode follow too; maps keep real env sun). API `set_light_follow/light_follow/set_light_angle/light_angle`. UI (main.cpp, single-model row): "Follow cam" push-toggle (ID_LIGHT_FOLLOW 2091) + angle trackbar (ID_LIGHT_ANGLE 2090, 0..100) next to the existing "Light" intensity slider. See [[castlemist-app]] [[gw2-shaders-dxbc]] [[gw2-terrain-heightmap]].

**World export `environment` block (2026-10-22).** manifest.json gains `environment` (contract: lights / haze / effect / zones, schema `tools/world/castlemist-world.schema.json`). `parseMapEnv` now also keeps every light of the preset in stored order (`MapEnvLight::lights`), `shadowInfluence` and `backlightColor`/`backlightIntensity` (byte3 read B,G,R like the lights; backlight order UNPROVEN). `parseMapSky` reads `dataGlobal->effect[]` (ptr_array_ptr of PackMapEnvDataEffectV*, `MapSky::effect`, `has` bits per field: V29 has glow, tintColor, saturation, tintAmount, glowLevel, glowAmplify; V50 adds tintTargetColor, tintFocus, focalDepth, focalRange; V76 the ssao*, flags, clutTexturePath). Effect byte4 colours read B,G,R,A like haze (UNPROVEN for effect). Light colours: since c8e3791 (2026-10-14) parseMapEnv already reads byte 2 as red, as the client does; the gw2-sky.md §A.3 sentence "reads them in stored order" predates that fix and is stale (sky_export.cpp copies sunColor unswapped, correctly). **CLUTs:** a scan of all 287 mapc files found 24 distinct `clutTexturePath` files; every one is a plain uncompressed DDS, 256 x 16, BGRA8 (pf flags 0x41 or 0x40), no depth, no mips: a 16-slice strip of 16 x 16 — red along x within a slice, green down the rows (row 0 = green 0), blue = slice index. Most are near-identity. Slot 2 (alternate) never has one; e.g. Mists vault 3560860 has 3560857 in slots 0/1 only, Queensdale 192711 has none. The export writes `environment/clut_<id>.png` flipped vertically (green 0 on the bottom row: Unity LUT-strip convention) and says so in `clutLayout.greenZero`. How the client mixes and samples the CLUT: gw2-colour-filter.md. Height: map z maps to the GW2_<id> root's local y as y = -z, no offset (cells sit at map_to_unity(origin)), so `heightRangeUnity` = sorted (-h0, -h1).

**World export `mapLights`: every `lght` field (WP07, 2026-11-19).** Template PackMapLights_4E620 (lght v19, the version of the test maps); read by field name in `Extractor::parseMapLights`, written by `world_manifest.cpp` `map_lights_json` / `map_lights_extra_json`. Everything is as stored; meanings beyond the field names are UNPROVEN unless said.
- Per light (`mapLights.lights[]`, point and spot): `unity` (map_to_unity(position), map units), `color` (bytes 2, 1, 0 as R, G, B: "The light maths" below) and `colorBytes` (file order), `intensity` (one less than the strength: "The light maths"), `near` / `far` (nearDistance / farDistance, map units), `flags` (raw; values 4, 5, 8, 9, 40, 72, 73 seen, meaning UNPROVEN), `spot`, `layers` (laye ids of the light's group), `curve` (the group's first flicker curve: gust, gustFreq, noise, phase, offset, amplitude, type). WP07 adds `group` (the group's guid as a decimal string: laye lights[] names groups by it) and `groupIndex` (into `data.groups`). Spots also have `unityDirection`, `innerAngle` / `outerAngle` (radians, read as half angles, UNPROVEN) and, from WP07, `unityUp` (map_to_unity(upDirection); all zero on Syntri's spots), `texture` (textureName fileId or null: a projected cookie, inference), `shadowTexture` (shadowData->shadowFilename or null) and `lods` (lodData[2] inline: distance, flags, lightFlags, colorBytes, intensity, near, far, innerAngle, outerAngle).
- `mapLights.data` (WP07): `groups[]` {guid, spot, broadId, lights, curves[] (every curve of the group, not just the first)} in reading order (point groups, then spot groups); `portals[]` {guid, broadId, points (x,y,z map), data[] {fadeCamera, fadeLight, lighten, darken}}; `volumes[]` {guid, name, position (map) + unity, extents, rotation, intensities[2], pack[4], flags, broadId, floodPoints, images[] {file, dims, format, bytes}} (the image pixels are not exported); `maxBroadId`, `maxLightVsConstants`.
- Counts on the WP07 re-exports: Lowland Shore 1048 lights in 524 groups, 1 portal light, 0 volume lights; Janthir Syntri 326 lights in 163 groups, 0 portal, 0 volume.
- Portal and volume lights, spot LODs, the flags and what moves a light between its two states: read on 2026-12-30, see [gw2-engine-map-drawing.md](gw2-engine-map-drawing.md) §5. Still open: broadId.

## The light maths

2026-12-29. Read from Gw2-64.exe and its built-in shaders, nothing run. `world_lights.cpp` and `map_light.h` do it.

**A point light** (pixel shader 1586), per pixel:

    amount = saturate((far - distance) * w) * saturate(N . L) * colour

The falloff is a straight line: full up to `nearDistance`, 0 at `farDistance`. w = 1 / (far - near), or 1 when they
are equal; the client sets it at 0x140c11100 and 0x140d812e0 (2026-12-30). The sum goes into the light buffer x 0.25, with no shine. The game's
forward shader (vertex shader 1435) does the same sum.

**A spot light** (pixel shader 1592) takes that x saturate(cos(angle) * x + y), full inside `innerAngle` and 0 at
`outerAngle` (`FUN_140afca50`: half angles, radians). It also has shine, 0.5 x (N . H) ^ (gloss x 128), and a picture
on 65% of them (at most 12 different ones on a map). The picture fills the cone's square; its alpha is for the shine.

**Two records are one light** (`FUN_140c8ea60`, `FUN_140c8d050`). Each `lght` group is exactly two records, the two
states of one light, and one curve. The client mixes them by the day weight of the sky (PROVEN 2026-12-30,
[gw2-engine-map-drawing.md](gw2-engine-map-drawing.md) §5): the first is day, the second night. Over all maps
1,657 lights are off in the first and on in the second, 38 the other way round, and 110,068 are on in both. That
fits.

**Strength.** `intensity` is stored one lower than it is: -1 is off, 0 is 1. Below -1 the lamp **takes light away**:
3,708 points and 36 spots on 170 maps.

    strength = (curve(t) + intensity) * amplitude        flag 0x2: intensity + 1, no curve

**The flicker curve**: `phase` is the period in seconds, `offset` a shift, `curveType` one bit of 18, the same shapes as
the effects' (`fx::curve_preset`). `noise` adds sin(2a) cos(a + 0.7) noise / 2, with a = pi x the share of the period.
`gust` and `gustFreq` add a slow wander. Type 0x40000 is another kind, a random walk between waves (`FUN_140e1e3c0`):
`gust` is its speed, `phase` how even it is, and strength = value x amplitude + intensity. Fires use it.

**Colour bytes** are B, G, R, in `lght` and in a model's `lightData` (`FUN_140cde5c0`; castlemist read the model lights
the wrong way round before). The mean of all placed lights is then 163, 149, 118: warm, as fire is.

**A model's lights** sit on a bone, colour x `intensity`, reach not scaled by the prop's size. The game shows up to 27 at
once, picked by brightness, reach and distance; `light_score` is its sum.

**Counts** (289 maps): 113,262 placed lights on 280 maps, 9,138 of them spots; the median map has 224, the most 2,409.
Strength median 0.39 + 1, reach median 600. 227 model lights, 96 of them off.

**castlemist's choices**: as many as the game at its best setting: 63 of the map and 27 of its props. Which ones, and how
they come and go: [gw2-engine-map-drawing.md](gw2-engine-map-drawing.md) §5. A picture that is saved never waits for a fade
and shows a flickering lamp at its mean. The two lower qualities of a spot (43 of 7,292 records name one) are
left out. The place looked at is 750 units ahead, or as far as the camera is over the ground.

## Shadows of spot lamps

2026-12-31. Read from Gw2-64.exe (`LiLight.cpp` 0x140c9ab00, `LightingRenderPass.cpp` 0x140d81de0, 0x140d819e0 and
0x140d80cf0, `0x140b0fc50`), its built-in spot shader and the spots of all 289 maps; nothing run. **PROVEN** where not said
otherwise. `world_lamp_shadows.cpp` draws them.

**Which lamps.** Only spots, by their flag in the map file:

| Flag | Spots | What the game does |
| --- | --- | --- |
| 0x20 | 1,358 | draws its shadow live, when the shadow setting is at its best. 41 also have a ready-made picture, laid over it |
| 0x40 | 306 | only lays its ready-made picture over. 304 of them have none: **they throw no shadow** |

Those that also have flag 0x2 (147) are not drawn live, so they throw none either. A ready-made picture is a map file of
512 x 512 depths; there are 43 in all.

**How many.** 3 of those in view, by the same rank as the 63 lamps. A shadow comes and goes in 5 seconds. A lamp with 0x40 and
no picture still takes one of the 3 places.

**The picture**, 512 x 512:

- It looks from the lamp along its light, as wide as the light's outer angle: the same view as the picture in its light.
- It starts at the greater of 10 units and reach / 1024, and ends where the light ends.
- **The lamp's own body** has no rule of its own. It throws no shadow because it is nearer than that start.
- All that throws a shadow of the sun is in it, still or moving.

**The look up:** 18 places in the disc the sun's shadow uses (1.723 points, turned by place). Both ends of the view count
0.3 % farther, so a place is a little nearer to the lamp than it is and does not darken itself:

    depth = far / (far - near) * (1 - 1.003 * near / z)
    light = light * (1 + fade * (lit - 1))               also the shine

**castlemist's choices:** a picture is drawn again only when something in it changed, and while plants and props move only one
of the three is looked at each frame. How often the game draws them is OPEN. The 2 spots with
0x40 and a ready-made picture get a live shadow; the ready-made pictures are not read. A body counts as 300 units wide when
Castlemist looks whether it is in a lamp's light. In-game look only.

**Maps with many** (spots with 0x20 or 0x40): 275474 (71), 2641850 (63), 3598092 (47), 289176 (46), 2773298 (46), 2647516
(37), 2164993 (37), 197122 (37), 189364 (27, all live).

## Volume lights

2026-12-31. Read from Gw2-64.exe (`0x140c99bd0`, `0x140d829d0`), its built-in shaders and all maps; nothing run.
`world_volume_lights.cpp` draws them.

A box that holds the light of many lamps, worked out ahead of time. **Those lamps have flag 0x2**: 7,641 of the 7,732 are
on maps with such a box, 7,164 inside one. The game does not draw them itself. 548 boxes on 101 maps; most: 635960 (46),
635555 (45), 189364 (25), 2469960 (18).

**The box** is position ± extents, at most 9,216 a side. `pack` is width, height, N, 7. Along its longest side it has N - 2
cells, whole units each, with one cell more all around. The layers lie in the pictures from left to right, then down.

**Four files:**

| File | Holds |
| --- | --- |
| 0 | the colour, times alpha x 4. DXT5 (383) or BC7 (165) |
| 1 | red, green, blue: the way the light comes from, x 2 - 1. Alpha: light from everywhere |
| 2 | for each brick of 7 x 7 cells, how many bricks to the right (red) and down (green) it is kept, going around |
| 3 | for each brick, whether it has light at all (over 0.5) |

A kept brick is 8 x 8 points, so it can be sampled smoothly. Two layers are mixed.

    light = colour * alpha * 4 * max(0, way . N + everywhere) * strength

It fades out over the two outer cells. Strength is mixed between day and night like a lamp's. The game draws it into the
light buffer after the sun and before the lamps, without shine, and times the corner shadow; ours leaves the corner shadow out.

**castlemist's choices**: In-game only. The Materials and Shader looks have no light buffer, so there the lamps with flag
0x2 shine as steady lamps and no room is dark. A box is read when it is within reach of the place looked at (one at a
time, nearest first) and comes in within a second. A saved picture waits for it.

## Portal lights

2026-12-31. Read from Gw2-64.exe (`0x140c98ee0`, `0x140c9b6a0`), its built-in shaders and all maps; nothing run.
`world_portal_lights.cpp` draws them.

A flat pane in a door or window. What you see through it gets brighter or darker, as when your eyes are used to the
place you stand in. 2,047 panes on 171 maps; most: 2641850 (125), 3135285 (97), 3598092 (66), 1263739 (53).

    side = lighten seen from the front, darken from the back (both at least 0.025; 0.5 = no change)
    k    = ease(your distance / fadeCamera) * ease(room behind the pane / fadeLight) * (1 - 1.4 * fog)
    what is there * 2 * mix(0.5, side, k)

ease(x) = x x (3 - 2x), between 0 and 1. The front is where -(e1 x e2) of its corners points. The day's and the night's
numbers are mixed. That the pane is multiplied over the picture, twice, follows from 0.5 = no change: LIKELY (90%).
In-game only.

**Unity** (2026-12-29, `GW2Lights.cs`): one Light per pair, in its day state (the night state on the maps that start at
night), with `strength` as its intensity. Baked as before, or VRC Light Volumes point lights as before. The flicker runs
only there, in `GW2LightFlicker` (Udon), with the curves above; a baked light holds its mean. An export without `strength`
imports as before. A model's light still has its reach scaled by the prop's size, unlike the game.
