---
id: gw2-particle-system
type: research
title: "gw2-particle-system"
topics:
  - particles
  - visual-effects
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation:
  - src/fx/fx_math.cpp
samples: []
name: gw2-particle-system
description: "GW2 baked particle clouds + effect lights live in MODL cloudData/lightData; emitter sim semantics (RE'd) + castlemist CPU billboard renderer"
metadata: 
  node_type: memory
  type: project
  originSessionId: 6a18ea30-a78b-4f11-8166-a57bb98aa152
  modified: 2026-07-25T10:05:30.423Z
---

GW2 bakes visual effects (fire/spark/smoke/infusion shimmer, glow lights, streaks, lightning) **into the model file** — `MODL` chunk → `ModelFileDataV*` fields: `cloudData`(ptr→`ModelCloudDataV*`), `lightData`(ptr→`ModelLightDataV*`), `streakData`, `lightningData`. They run on their own spawn timers, so they animate on an **idle, un-posed** model (answers "efek api senjata tetap berkobar saat diam").

**Data model (template `gw2_packfile.json`, all versions present):**
- `ModelCloudData` = `clouds[]`(`ModelParticleCloud`) + `emitters[]`(`ModelParticleEmitter`).
- `ModelParticleCloud`: `materialIndex`(→ model's own material = real game shader/texture for the particles), `bone`(token64 attach), `acceleration`(float3 gravity), `velocity`(float3), `drag`, `flags`, `fvf`, `emitterIndices`(array<dword> → into emitters[]), `obstacleIndices`.
- `ModelParticleEmitter`: `spawnPeriod`(float sec/spawn), `spawnProbability`, `spawnGroupSize`,`spawnRadius`,`lifetime`,`colorFalloff`(float2), `spawnShape`(byte), `velocity`/`acceleration`(**array[4] float2**), `colorBegin`/`colorEnd`(**array[2] float4**), `colorPeriod`, `opacityCurve`/`scaleCurve`(ptr→`ModelParticleCurve`{curveType byte, keys array<float2>=(t,val)}), `*Preset`(dword), `transform`(ptr→`ModelMatrix43`=3×float4 rows), `bone`, `planeEmitterSettings`(ptr), `meshEmitterSettings`(ptr).
- `PlaneEmitterSettings` (billboard): `alignmentType`(byte),`alignmentDir`(float3), `rotationInitial`/`rotationChange`(float2),`rotationDrag`, `scaleInitial`/`scaleChange`(array[2] float2 = 2 axes), `texCoordRect`(float4), **`flipbook`**(ptr→`ModelParticleFlipbook`{columns,count,rows,start bytes; fps float} = animated sprite atlas).
- `MeshEmitterSettings`: `filename`(mesh-particle model fileId), alignment, rotation/scale arrays, spin.
- `ModelLightData` = `effectLights[]`(`ModelEffectLight`{bone token64, color byte[3] RGB, intensity, nearDistance, farDistance}).

**Emitter SIM semantics — RE'd from `GrCloud.cpp` (IDA, Gw2-64):**
- Spawn loop `sub_140AC5A40` (asserts @0x141c6e/f, "index < m_cloudData->emitterCapacity"): accumulator `+= dt`; while `acc >= spawnPeriod`: if `rand01 <= spawnProbability` spawn a group of `round(sample(spawnGroupSize))`; `acc -= spawnPeriod`.
- **Range helper `sub_140E12DE0(float2 r, rng) = r.x + rand01()*r.y`** → the RUNTIME emitter float2 is **{base, span}** (base + U[0,1)*span).
  **CORRECTED 2026-10-22: the FILE stores {min, max}.** The loader (GrCloud.cpp, `FUN_140ac8c40` in the 2026-09 build) copies each
  stored pair as `base = file[i]`, `span = file[i+1] - file[i]`. Data agrees: equal pairs (a constant) are the commonest form
  (914/1692 scaleInitial, 734/846 spawnGroupSize in the Firebrand export). So read the sidecar/template values as {min, max};
  a reversed pair (spawnRadius [3, 1]) is just a negative span. The rest of this note's {base,span} wording is the runtime form. `sub_140E123C0`=U[0,1), `sub_140E12270`≈U[-1,1).
- Particle init `sub_140ACA4B0`: `spawnShape` switch (**0 cylinder, 1 disc, 2 line, 3 box, 4/5 mesh-surface, 6 point**) sets pos from `spawnRadius{base,span}`; **`velocity[4]` = (dirX,dirY,dirZ,speed) each {base,span}** → normalize(dir)*speed; `acceleration[4]` same layout (dir+magnitude); then transformed by emitter `transform` (4×3) + bone world pos; `+= cloud.acceleration`(gravity). **CORRECTED 2026-10-22:** `colorBegin`/`colorEnd` are `{min RGBA, max RGBA}` like every other range (the loader: base = A, span = B - A, `FUN_140ac8c40`; the spawn samples each channel `base + rand*span`, `FUN_140e1f0c0`). The one-colour layout (V≤66) is min = max; castlemist's reader wrote 0 for its max before (read as "random down to black").
- Pixel-exact match needs runtime globals (same limit as the deferred-lighting work) — the sim is faithful, not bit-exact.

**castlemist integration (DONE, 2026-07-15):**
- `gw2model.hpp`: `CloudSystem`/`ParticleCloud`/`ParticleEmitter`/`ParticleFlipbook`/`EffectLight` structs + `parseEffects`/`parseCloudData`/`parseEmitter`/`parsePlane`/`parseLightData` (template-driven `fOff`/`rdFloat2`/`rdCurve`; resolves versioned struct names from field `target`/`element`). `Model.effects`. CLI: `gw2dat_cli model` now emits an `effects` block; **`gw2dat_cli effscan --dat --template [--offset --count --min-size --limit]`** scans MODL entries for clouds/lights (finds candidates fast).
- `entry_extractor.h`: CPU mirrors `ParticleCloudCPU`/`EmitterCPU`/`EffectLightCPU` + `ModelPreview.clouds/emitters/effectLights` + `hasEffects()`; `build_model_preview` copies them and resolves each `bone` token64→joint index via `tokenizeBoneName`.
- `model_renderer.cpp`: CPU sim `capture_effects`/`update_particles(dt)`/`render_particles(mvp)` — xorshift RNG, per-emitter accumulators, spawn from `spawnShape` (surface-spawn samples model triangles by cumulative area), integrate vel/accel/drag, color/opacity/scale curves over life, flipbook UV (fps>0 → age*fps, else spread over life), **billboard** faces camera (model-space basis = columns 0/1 of `g_rot`), additive blend (`g_blendAdd` ONE/ONE, PS outputs premultiplied), depth-test on / write off, sampled from the cloud material's real texture (`g_mats[matIdx].srv`) or a procedural soft disc. Effect lights = additive glow discs at bone pos. Cap 6000 particles. `render()` ticks the sim every frame via a dedicated QPC anchor (`g_fx_qpc_last`) — independent of anim playback. Public API `set_show_effects/show_effects/has_effects/effect_stats`. Env `GW2_EFFECTS=0` off, `GW2_FXINTENSITY=<f>` scales additive brightness (default 0.55 — additive on the 8-bit backbuffer blows the dense emission core white; no HDR tonemap on the particle pass). Opacity default = bell envelope (fade-in 15%, fade-out) when no `opacityCurve`.
- `main.cpp`: **"Effects" toggle** (ID_EFFECTS_TOGGLE 2065, 2nd model toolbar row) + keeps `TIMER_ANIM` (16ms) running whenever `has_effects()&&show_effects()` (WM_TIMER repaints for idle animation). Headless `GW2_FXTEST` (+GW2_AUTOLOAD) warms the sim over real time → `shot_fx_a/b.bmp` (Full) + `shot_fx_shader.bmp` (GameShader) + `fxtest.txt` counts.

**Test models (Steam Gw2.dat, use PHYSICAL index = baseId−1; note this dat build: fileId lookups for 553679/556048 fail, use --index):** **idx 200170** (base 200171) = 2 clouds/3 plane emitters, **flipbook 2×2 fire embers** spawnShape 4 (surface), dark-red, upward speed 20 — the ideal animated-fire test. **idx 200152** = 17 clouds/52 emitters + 1 light. Effects are pervasive (~most character/weapon MODLs in the 200k range have clouds). See [[castlemist-app]], [[gw2-shaders-dxbc]], [[gw2-skeleton]].

**TWO emitter layouts (2026-07-15, fixing sand-dog fileId 1822155 / idx 557542):** `ModelParticleEmitter` **V≤66** keeps plane/flipbook/scale/rotation/alignment + **wind** fields DIRECTLY on the emitter, and `colorBegin`/`colorEnd` = a **single float4** (no random span). **V≥67** moved them into a `planeEmitterSettings` sub-struct and made colorBegin/End `array[2] float4` ({base,span}). `parseEmitter` now handles both: detects the color field `kind` (array vs float4), and if there's no `planeEmitterSettings` field but the emitter has `scaleInitial`, calls `parsePlane(emitterType, emitterBase)` to read the inline plane fields. Model 200170 = V≥67, most creatures (1822155) = V≤66 — the old parser silently produced `hasPlane=false`/no scale/no flipbook.

**WIND (sand/dust/leaves blown by wind):** emitters carry `spawnWindSpeed`/`spawnWindEmit`(float2 {base,span}) + `windInfluence`(byte, e.g. 25) + the model has `windData`(→`ModelEffectWind`). (Corrected 2026-12-30: `windData` plays no part. The client works those winds out and then uses them for nothing; particles read the **map's** wind, see [gw2-engine-model-parts.md](gw2-engine-model-parts.md) §1.) Also **`cloud.velocity`(float3) = constant drift** (was parsed but never applied!). Sim now: at spawn adds `cloud.velocity` + `windDir*sample(spawnWindSpeed)`; per frame adds a gusting `windDir*g_fxWindGust*g_radius*(0.55+0.45*sin(t*1.9+phase))*windInfluence/255*dt` for `windInfluence>0`. `g_fxWindDir` model-space (GW2 Z-up, default ~(0.94,0.33,0.10)); env `GW2_WIND` (gust scale), `GW2_WINDDIR="x,y,z"`.

**DISTORTION/HEAT-HAZE emitters skipped:** GW2 refraction emitters (Branded shimmer, heat haze) store a **flat surface normal ~(0,0,1)→(1,0,0) as their "color"** (they perturb the framebuffer, not add light — invisible in-game). Additive rendering drew them as giant purple/blue streaks. `fxIsDistortion(e)` (begin b>0.8,r&g<0.2 AND end r>0.8,g<0.2) skips spawning them. Sand-dog 1822155: 20 emitters = 6 visible dust (grey 0.47, flipbook 2×2, scale 0.5-2, windInfluence 25) + 2 teal + **12 distortion** (blue, scale 30-80, wind speed 100) now suppressed.

**Not when the shader is known.** These colours can also be data. The dust of mounts and of many skills (AMAT 1761997,
in 1762064, 1762029 and others) has the same (0,0,1)→(1,0,1): its shader takes its colour from the material's own two and
uses green and blue as the edges of its fade. So a sprite whose material's rule is known (`spriteLaw.known`) is drawn.
The chunks of dirt beside it (AMAT 50686) have a render state without any blend: they are mixed by their alpha,
not added as a glow. The dust's picture (957890) has a slight red and green noise from its compression.

**"KEMBANG API" (fireworks) LOOK FIXED — texCoordRect UV (2026-07-25).** ROOT CAUSE: `render_particles` computed the billboard UV as the FULL texture `[0,1]` (only subdividing when a flipbook was present), **ignoring the emitter's `texCoordRect`**. GW2 particle textures are usually shared ATLASES and each emitter's `texCoordRect(u0,v0,u1,v1)` picks the ONE sprite it uses — so drawing full [0,1] showed the whole atlas (every flame/spark/glow sprite at once) per billboard, additively, on outward-moving particles = chaotic fireworks. FIX (model_renderer.cpp): base UV = `e.texCoordRect` (degenerate/empty → full [0,1]); flipbook cells now subdivide WITHIN that rect (`fw=(ru1-ru0)/columns`, etc.). **texCoordRect is (u0,v0,u1,v1) not (x,y,w,h)** — proven: Balthazar 556048 emitter0=(0.5,0.5,1,1) (bottom-right quarter; as x,y,w,h it'd overflow u>1), emitter2=(0.45,0,0.5,0.25) thin strip. `texCoordRect` was already parsed (gw2model em.texCoordRect line 1378) + copied to the CPU struct (entry_extractor.cpp:819) — only the draw ignored it. NB most Balthazar emitters have velocity mostly +Y (upward flame) + empty flipbook (static sub-rect sprite), so correct UV alone makes them read as fire, not sparks. Also earlier: particle PS got a soft-edge radial falloff (quad-local `luv` TEXCOORD1) to round hard billboard squares. Verify: parse a MODL via gw2mcp (extract by **`index=`**, its base_id is off-by-one vs mftIndex) and read emitters[].texCoordRect.

**PARTICLE SHADERS, read from the game (2026-10-22, skill-effects worktree).** `gw2dat_cli amat --file-id <AMAT> --out-dir <d> --dump-all` dumps every VS/PS of an AMAT; `AMATDBG=1` lists each technique / pass / effect with its bgfx blend. The particle vertex is **POSITION, NORMAL, COLOR, TEXCOORD0..3**; a flipbook variant (effect 7) reads uv1 as the next frame and uv2.x as the frame blend. A small set of pixel-shader families draws the Firebrand particles, each with `soft = smoothstep01(saturate((sceneZ - z) / D))` (D = `depfade` / `depdist`, else a literal 17) and `x (1 - fog)`:
- soft additive 19092 / 54360 / 25489 / 43029 (One / InvSrcColor): `a = T.a vc.a soft`, `rgb = 2 T vc a`.
- premultiplied 20760 / 53260 (One / InvSrcAlpha): `soft (2 T vc.rgb vc.a, T.a vc.a)`.
- step dissolve 19116 / 14196 / 48767: the vertex alpha dissolves the sprite through `step` (luminance and alpha both stepped), x `diffade` or x vc.r.
- alpha-test fade 1601524 (pass 0) / 19255: `a = T.a vc.a soft`, discard below AlphaRef, rgb = T (1601524 ignores the vertex colour). **1601524 has a pass 1** (SrcAlpha / One): the page's burning edge from its `add` map (`addcolr`, `stepmin` vs vc.r).
- flow 882183 / 1710790: the vertex colour carries the parameters (r: flow strength, g/b: alpha thresholds), `startcl`/`endcl` by a stepped alpha.
- fire 977200 / 1171331: as GW2Core.cginc's fire block (checked term by term against 977200 ps 34).
- flow layer 1764372: a scrolled `opacitytile` layer, distorted by a screen-space flow scaled by the camera distance.
Ported as `Castlemist/GW2 Particle` (tools/unity/Castlemist/Shaders/GW2Particle.cginc).

**texCoordRect's v runs from the image BOTTOM** (2026-10-22): on atlas 1653632 (the Tome book's `Mat_19092_2`), SpawnFlare's rect v 0.37-0.5 is the star-flare strip only when measured from the bottom; Flash (2x2 flipbook) lands on the 2x2 sparkle tile, Glow on the round glow, LightBms on the cone beam. Measured from the top they hit quarter discs and the cone's edge. The Unity import's offset is therefore `(u0, v0)`, not `(u0, 1 - v1)` (the Balthazar rect above is symmetric in v and could not tell).

**Not yet done:** mesh-particle emitters (spawnShape 4/5 with `meshEmitterSettings.filename` — currently rendered as billboards, not the referenced mesh); per-cloud blend modes (alpha vs additive from `cloud.flags`); streaks/lightning; infusion COMPOSITING (overlay another item's cloudData onto a character); dye/skin color-palette recoloring. Alignment types (velocity-aligned/axis) approximated as camera-facing.

## Amendment 2026-10-22: the client's emitter semantics (Ghidra, GrCloud.cpp, 2026-09 build)

Read in Gw2-64.exe with the `~/gw2re` Ghidra project (functions created in memory; the region
0x140ac4000-0x140ace000 had none). The Unity side (tools/unity/Castlemist/Editor/ParticleEffects.cs)
follows this.

- **File record** `ModelParticleEmitterV70` is 0x132 bytes; the loader `FUN_140ceb0b0` copies it into a
  definition, and `FUN_140ac8c40` builds the runtime emitter with `base = a, span = b - a` for every
  pair: **stored pairs are {min, max}**; `FUN_140e1f0c0` samples `base + rand * span`.
  spawnProbability x 0.01 (a percent); rotations x pi/180 (degrees); windInfluence x 100/255.
- **spawnShape** (file value, through the table at 0x141ee8e00): 0 disc (radius min..max), 1 line
  (along X, max long, min thick), 2 mesh surface, 3 flat rectangle (half-sizes max x min), 4 sphere
  (radius min..max), 5 cylinder (ring at min, up to max high), 6 mesh. `FUN_140ace900`.
- **Velocity / acceleration**: normalize(direction sample) x magnitude sample; no velocity at all
  when every direction range is 0. velocityDistRange / accelerationDistRange add a radial term.
- **Sizes** are half-sizes (bounds = position +- size); scaleInitial[0] X, [1] Y; Y = X when the
  runtime flag 0x800 is set, which is **file `flags` bit 0x10** (`FUN_140d52160` permutes the file
  bits: file 0x4 -> 0x10, 0x10 -> 0x800, 0x1000 -> 0x20). scaleChange adds per second.
- **File `flags` 0x4**: no transform at spawn, positions drawn through the cloud matrix, and sizes
  *not* multiplied by its scale; without it spawn position / velocity go to world space and every
  size is multiplied by |transform row|. 0x1000: random sign on the spin.
- **emitterFlags** (file -> runtime, `FUN_140d51e90`): 0x8 burst: one group each time the emitter's
  bone turns visible (`FUN_140acc370`), nothing else; 0x2 / 0x4: the rate goes by the wind (0x2) and by the
  emitter's own speed (0x4), from spawnWindSpeed to spawnWindEmit (made plain in 2026-12-31 (5): the loader swaps the two bits,
  and earlier notes had them the wrong way round); 0x40 / 0x80: kept only over /
  under the water's surface (made plain 2026-12-30: the test is against the water level, 0x140acb250 and 0x140acc3f0,
  and the bubbles of the weapon streaks have 0x80); 0x100 / 0x200 / 0x20: the near / mid / far distance tiers it emits in; 0x400 alone: not at
  night, 0x800 alone: only at night ([gw2-day-night.md](gw2-day-night.md)).
- **Active** = the bone's visibility bit (model instance `FUN_140cd7240`). Each clip's
  `visTrackData` holds, per bone, the times it toggles at (seconds, frame-aligned at 30 fps);
  castlemist reads them as visible at the clip's start, each key toggling: fire 1727682's `on04`
  has no keys and `off04` keys 0 alone; the comet 3560854's `Straight` keys 0, 0.33, 4.33 (a 4 s
  flight in a 66.7 s clip; `StraightB` 53.7..57.7); `zeropose` keys 0 on nearly every effect bone.
  The track holds only the bone and the times, no start state. Exported per clip in the
  sidecar's `clips`.
- **Curves** are baked to 32 bytes, values clamped 0..1 (`FUN_140acbe30`); the opacity / scale curve
  *presets* are stored raw and evaluated on the GPU: not transcribed.
- Capacity is max life / period x max group x probability: no budget cap in the client.

## Amendment 2026-10-23: colour period, offset

Read from Gw2-64.exe.
- **The emitter struct in memory** follows the schema's (alphabetical) field order:
  `FUN_140ceb0b0` copies V70's dwords in that order.
- **Runtime block:** `colorFalloff` lands at `+0x10`, `colorPeriod` at `+0x18` and `offset` at
  `+0x20` of the emitter's second block (`plVar8[1]`, filled by `FUN_140ac8c40`).
- **Colour** (`FUN_140ad3a30`, called by the vertex builder `FUN_140ad11b0`). The age `t` is the
  life fraction `1 - remaining / total`, not seconds. With `m = t mod period` and
  `n = floor(t / period)`:
  - `x = m / period` on even `n`, else `1 - m / period` (a ping-pong; `x = 0` with period 0);
  - `w = clamp((x - falloff.x) / (falloff.y - falloff.x))` (`FUN_140acf2e0`);
  - colour = `begin * (1 - w) + end * w` on all four bytes, alpha included, then alpha times
    the opacity curve.

  So `colorPeriod` 1 with falloff (0, 1) is one sweep over the life, 0.167 bounces about six
  times (the embers' flicker), and 2 only gets halfway. The sidecar key is now `colorPeriod`; it
  was `colorPeriodSec`.
- **Offset** (`FUN_140ad11b0`): the quad centre is `position + offset * normalize(position - camera)`
  in world units, unscaled. A negative value pulls the sprite toward the camera, a depth bias.
  ParticleEffects maps it to the renderer's pivot z (in particle sizes; positive is toward the
  camera, measured).
- **Particle vertices are built on the CPU.** The AMAT vertex shader only transforms them and
  passes COLOR through.
- **Velocity without file flag 0x4:** spawn (`FUN_140ace900`) multiplies position and velocity by
  the emitter's full 3x3 world matrix, scale included, with no normalisation. A prop placed at
  x64 (the orrery 3124726) throws its sparks 64 times as far.


## Amendment 2026-10-28: curve presets, flags, sprite alignment, mesh particles

Read in the `gw2re` Ghidra project, which holds the **2026-09 build**: the Gw2-64.exe now on
disk is newer and its addresses differ (the bytes at 0x1409c61c0 there are another function's
epilogue). Every address below is the project's. Coded in `castlemist::fx` (src/fx/fx_math.cpp).

**Curve presets.** `FUN_1409c61c0(id, t)` jumps through an 18-entry table at 0x14257d870
(read with tools/ghidra/ReadMem.java; the on-disk table differs). With the constants read from
0x141b90918..0x141b9096c:

| id | f(t) | function |
|---|---|---|
| 0 | 1 | 0x14029cdc0 |
| 1 | t (a bare `ret`, Ghidra names it `_guard_check_icall`) | 0x140163990 |
| 2 | A = -1.0347t + 21.174t² - 40.278t³ + 20.139t⁴ (a bump, 0 at both ends) | 0x1409c4930 |
| 3, 4, 5 | 0.75A + 0.25, 0.5A + 0.5, 0.25A + 0.75 | 0x1409c4980, 49e0, 4a40 |
| 6 | 8.0606t - 20.059t² + 16.354t³ - 4.3561t⁴ (bump) | 0x1409c4aa0 |
| 7 | 9.3333t - 30.667t² + 42.667t³ - 21.333t⁴ (bump) | 0x1409c4b30 |
| 8 | 6.3333t - 11.4t² + 5.0667t³ (bump) | 0x1409c4af0 |
| 9, 10 | t², t⁴ | 0x1409c4d50, 4be0 |
| 11 | E = -0.6t + 4.8t² - 3.2t³ (ease, ends at 1) | 0x1409c4bf0 |
| 12, 13, 14 | 0.75E + 0.25, 0.5E + 0.5, 0.25E + 0.75 | 0x1409c4c30, 4c80, 4cd0 |
| 15, 16, 17 | (1-\|2t-1\|)², ⁴, ¹ | 0x1409c4b80, 4bb0, 4d20 |

A stored curve wins over the preset: the builders take the preset only when the baked curve's
key count (`+0x42`) is 0 (`FUN_140ad3920` samples the baked curve at `(count - 1) t`).

**Emitter `flags`, file → runtime** (`FUN_140d52160`): runtime bit k = file bit
{19, 0, 1, 6, 2, 12, 8, 7, 11, 10, 9, 4, 18, 16, 17, 13, 5, 3, 20, 21}[k]; bits 22+ are dropped.
It reproduces the three mappings of 2026-10-22 (0x4 → 0x10, 0x10 → 0x800, 0x1000 → 0x20) and adds:
- file 0x80 (runtime 0x80): opacity preset becomes 1 - value (`FUN_140ad3a30`);
- file 0x400 (runtime 0x200): the scale preset runs backwards, t → 1 - t (`FUN_140acf880`);
- file 0x200 (runtime 0x400): the scale preset becomes 1 - value (`FUN_140acf880`, `FUN_140ad11b0`);
- file 0x80000 (runtime 0x1): a facing test in the sprite builder sets a per-quad flag (meaning not read);
- file 0x20 (runtime 0x10000): when **clear**, the sprite axes are transformed by the 3x4 at
  `pfVar20` (with its inverse-scale fix-up); when set they are not (which space that leaves them
  in is not read).

**File → definition copy** (`FUN_140ceb0b0`): `planeEmitterSettings` @+0x122, `meshEmitterSettings`
@+0x12a in the V70 record; a mesh emitter sets runtime flag 0x1000. Plane fields land at
definition dwords 0x45 (alignment case), 0x46..0x48 (alignmentDir, normalised by
`FUN_140ac8c40`), 0x49 rotationDrag, 0x4a/0x4b rotationInitial and 0x4c/0x4d rotationChange
(both × π/180), 0x4e..0x51 scaleInitial, 0x52..0x55 scaleChange, 0x56..0x59 texCoordRect —
the template's field order.

**Sprite alignment.** The plane's `alignmentType` byte is remapped by `FUN_140d52110` (table
0x141ee8df0): **file 0→1, 1→5, 2→4, 3→2, 4→0, 5→3** (past 5 asserts). The sprite builder
`FUN_140ad11b0` then branches on the remapped case (particle record: position +0x84, a vector
+0x90 that the cases treat as the motion direction, sizes +0xa8/+0xac clamped at 0, remaining /
total life +0xb8/+0xbc, runtime flags +0xd4):
- **case 1 (file 0, the common one): camera-facing.** Half-axes in the view plane
  u = (cos r, sin r)·sx, v = (-sin r, cos r)·sy (`FUN_140e56c60` = cos, `FUN_140e57160` = sin:
  the latter returns its argument for tiny inputs). `fx::camera_sprite_axes`.
- **case 0 (file 4): fixed plane.** Built from `alignmentDir` transformed by the matrix at
  +0x20..+0x48 of the cloud instance, with the up axis swapped when the direction is ±Z, then
  rotated by r.
- **case 2 / 3 (file 3 / 5): faces the motion direction**, `+0x90` normalised (falling back to
  the position term when it is near 0; ±Z handled as in case 0); case 3 negates it.
- **case 4 (file 2): along the motion direction on screen** — `+0x90` projected on the camera's
  first two rows, normalised (a zero projection gives the default axes).
- **case 5 (file 1): an axis billboard** along `+0x90`, turned about that axis to face the
  camera position (cross product with the eye vector).
Cases 0 and 2–5 are read as above but not yet coded (B codes each as its sim needs it).

**Mesh particles** (`FUN_140acf880`, record stride 0x80): life fraction t = 1 - remaining/total
(+0x54 / +0x58, clamped); orientation = the particle quaternion (+0x5c) times a **bank** rotation
about X when the angle between the motion direction (+0x24, + the +0x30 term) and +0x30 passes
`bankThreshold` (emitter +0x50): bank = (angle - threshold) × 0.5 × `bankScale` (emitter +0x54),
clamped; then the mesh `alignment` (`FUN_140d52030`: 0, 1, 2 pass through; others assert):
0 none, 1 yaw-then-pitch toward the velocity +0x24, 2 yaw only (velocity's XY). Scale = the
scale curve or preset (flags above) × emitter +0x1c × the particle's xyz size (+0x3c..+0x44);
`FUN_1409c8cf0` composes scale, position (+0x18) and rotation. Colour from `FUN_140ad3a30`.

## Amendment 2026-10-28 (2): the random generator, lightning

**The engine's random numbers** (`FUN_140e1e6a0`, per-thread state at TLS +0x68 or a passed
one): MINSTD — `v = 48271*s - (2^31-1)*(s / 44488)` in 32-bit arithmetic; when v > 0x7fffffff
the client adds **0x80000000** (Schrage's method adds 2^31 - 1, so the client's sequence differs
from textbook MINSTD after every negative step); v = 0 becomes 0x75bd924; u = v * 2^-31 (the
constant at 0x1420b3070). The range sampler `FUN_140e1f110` returns `base` **without drawing**
when `span` is 0, so constants do not advance the sequence. `fx::Rng`, `fx::sample`. (Which
seed each emitter starts from is not read; B seeds its own.)

**Lightning** (GrLightning.cpp, GrLightningJob.cpp):
- **Bolt creation** `FUN_140b13cf0` walks the node tree from the root, depth < 32: every child
  whose node flags bit 0 is clear and whose `probability` (node def +0x68) passes a draw
  (u <= p) is followed, so a bolt forks along every passing path; each root-to-leaf path of
  >= 2 nodes becomes one bolt instance. Its lifetime is sampled from the bolt's `lifetime`
  range, started `dt` early; a texture offset is u × (bolt +0x3c); a second sample from the
  range at +0x1c and one from {+0x54, +0x58} (as a {min, max} pair) are kept per instance
  (which bolt fields these are is not settled by this read).
- **Node points**: by node `shape` (+0x28): **0** a point on a disc, angle 2πu drawn first,
  radius sampled from `radius` (`fx::lightning_disc_offset`); **1** a random point from
  `FUN_140e1f170` with z forced to -|z| (the lower half); **2** the same without the fold
  (`FUN_140e1f170`'s distribution is not read). The point is moved by the node bone's 3x4.
- **Path** `FUN_140c08e70`: the bolt at t over its node points, **mode 0 linear, mode 1
  Catmull-Rom** (constants 0.5, 3, 2, 5) with the end points repeated, returning position and
  unit tangent; t past the last node gives the last node. `fx::bolt_path_point`. Which field
  picks the mode (the bolt's `type` is the candidate) is not proven.
- Not read: the per-segment displacement (`variance`, `noise`, `numSegments`), the strip
  build, thickness and opacity over life.

**Streaks** (GrStreak.cpp 0x14155e170..0x14155fc80, GrStreakJobCommon.cpp 0x141562eb0..):
decompiled, not yet read.

## Amendment 2026-10-28 (3): the integrator, spin drag, the live cap

Found from the call graph (tools/ghidra/FindCallers.java): the cloud update `FUN_140ac9530` calls,
per emitter with live particles, `FUN_140acb950` (sprites) or `FUN_140acac60` (mesh particles,
runtime flag 0x1000), then the spawn loop `FUN_140ac9e90`.

- **Per sprite particle** (`FUN_140acb950`, record stride 0x6c): remaining life (+0x4c) -= dt
  (a particle flag 0x8000 scales dt by a wind-rate term); expired particles are swapped out;
  sizes grow linearly, `size += scaleChange * dt`; **spin drag**: when the emitter's rotation
  drag is set, `spin' = (1 - rotationDrag * dt) * spin`, kept only if it has the same sign
  (else 0: it stops, never reverses); `rotation += spin * dt`.
- **Motion** (`FUN_140acb1d0`), in order:
  1. wind (emitter wind influence x the environment wind): `a += w*k - proj_v(w)` while the
     along-velocity component is under `k` (with no velocity, `a += w*k`); a cloud-instance flag
     8 drops the wind's z;
  2. **`pos += v dt + a dt^2 / 2`, `v += a dt`** (exact constant-acceleration step, 0.5 at
     0x141923c38), a = the particle's own acceleration;
  3. a noise field (emitter +0xdc strength, +0xec scale; `FUN_140ddfa40`) moves the position;
  4. **drag** d = cloud drag + emitter drag: `v *= 1 - d dt`; if the result's squared speed is
     under 1e-4 (0x141b87a94) the velocity keeps its direction at speed 1e-4;
  5. obstacles (`FUN_140ad3020`) when the cloud and particle flags ask; height cut-offs
     (runtime flags 0x100 / 0x200) kill particles above / below.
  `fx::integrate` is steps 2 and 4.
- **Live cap**: 0x4000 particles per cloud instance; past it the update logs "Cloud particle
  count ({} total, {} mesh, {} quad) exceeds maximum allowed ({})" and trims.

## Amendment 2026-10-28 (4): streaks, first read

`FUN_14155fc80(streak, ring, ?, dt, offset, scale)` (GrStreak.cpp), per streak per frame, dt
clamped to the constant at 0x141932f24:
- **Ring**: points of 0x4c bytes in a ring (head +0x3e, count +0x3c, capacity +0x3a, grown to a
  power-of-two byte size); points whose remaining life (+0x34) is <= 0 are retired from the tail
  first. Capacity cap 0x8000 points.
- **Anchors** (0x8c bytes each, `ModelStreakAnchor`): each frame the largest distance any anchor
  moved is measured (anchors with flag 4 kept apart from the rest); with the passed offset it is
  the frame's travel.
- **Emission**: the travel is added to an accumulator (streak +0x50); while it is positive, or a
  forced flag is set, a **row of points, one per anchor**, is emitted at the interpolated
  fraction f of this frame's move (clamped 0..1). Each point: remaining life = the anchor's
  lifetime - dt f; colour from the anchor (start/end bytes; anchor flag 4 clear zeroes two of
  them); texV and the anchor's other two values copied; the texture u = lerp(previous u, current
  u, f) unless ring flag 2. A streak flag 1 leaves the last anchor out of the row.
- Not yet read: the accumulator's decrement (the spacing, `spawnDist` the candidate), how
  `jitter` / `noise` / `wind` / `velocity` / `acceleration` move points, the strip build in
  `FUN_141562eb0`, colour over life.

## Amendment 2026-10-29: streaks, motion and spacing (FUN_14155fc80, second read)

- **Spacing**: after each row of points the travel accumulator drops by `scale x` the ring's
  spacing value (ring +0x10; `spawnDist` is the field that lands there — candidate, not traced
  through the loader); rows keep coming while the accumulator stays above a small epsilon, so a
  row is laid every spacing of anchor travel. A forced row (first frame, or a reset flag) sets
  the accumulator to 0.
- **A new point's velocity** (+0x18..+0x20): with streak flag 0x10, the anchor's own velocity
  (its position delta / dt) is added; when the streak's noise value (streak +0x68) is > 0, a
  random vector (`FUN_140e1ec30`) is low-pass smoothed per anchor (factor the constant at
  0x141932f24) and added times the noise value times a constant. Without either, points start
  still. A point emitted mid-frame copies the previous row's state where the anchor did not move.
- **Each live point, each frame**: `life -= dt` (floored at 0; the streak keeps the largest
  remaining life); `vel += dt * (acceleration + wind x windFactor)` — the streak's `acceleration`
  (+0x20..+0x28) plus the passed wind vector times the streak's wind value (+0x6c); then
  `pos += vel dt` plus the frame's origin offset.
- Points carry a flag 0x40000000 when they close a strip (the last row before a break).
- Still not read: the strip build (`FUN_141562eb0`: width, texture u along the strip, colour
  start -> end by life with `falloff`) and the `jitter` field.
- **Strip build, first read** (`FUN_141562eb0`): one vertex pair per point (point +0xc position,
  +0x24 texture u, flags +0x40). Colour: the anchor's packed `colorStart` (point +0x2c); with
  anchor flag 4, lerped byte-wise to `colorEnd` (+0x30) by a clamped fraction (by its shape the
  life fraction: not traced). Alpha is then multiplied by a fade from the point's u along the
  strip, `((u - u0) / span) / 2x`, clamped 0..1, unless ring flag 2. A point with flag
  0x40000000 ends a strip (no fade, no join to the next).

## Amendment 2026-12-21: joints, cloud space, and upstream 2551388

Upstream commit 2551388 (Ridwan Hidayatullah, MIT) changed its preview's particle sim in five
ways. Each was checked against the client reads above, the files and the game's shaders. No
upstream code was taken: its sim reads spawnShape and the flags differently from the client.

**Sample.** `gw2dat_cli fx-census --emitters`, 21 slices of 2,000 models spread evenly over the
201,165 models (41,165 models, 4,550 with effects, 55,707 emitters, 2026-12 dat). Joints are
in the bind pose, on the model's own skeleton or the external rig it names (1,137 of the
models, 32.5 % of the emitters; counted since 2026-12-22, which changed the joint rows).

| What | Emitters | Share |
|---|---|---|
| on a joint that is turned or scaled | 38,114 | 68.4 % |
| ... scaled | 7,869 | 14.1 % |
| ... scaled unevenly | 1,984 | 3.6 % |
| file flags 0x4 (cloud matrix) | 28,129 | 50.5 % |
| ... on a turned or scaled joint | 22,277 | 40.0 % |
| ... with a transform of its own | 14,729 | 26.4 % |
| emitterFlags 0x100 | 25,097 | 45.1 % |
| spawnShape 4 / 5 (sphere / cylinder) | 32,187 | 57.8 % |
| a size rate (scaleChange) | 27,659 | 49.7 % |
| a Y size rate, flags 0x10 clear (two extents) | 5,824 | 10.5 % |
| a Y size rate, flags 0x10 set (square all the same) | 3,995 | 7.2 % |
| flipbook of more than one frame | 31,728 | 57.0 % |
| ... whose pixel shader blends two frames | 1,149 | 2.1 % |
| shader with `scalep`, `scaleb` and `TexTransform3A` | 3,849 | 6.9 % |

**1. Emitters follow the joint's whole transform: taken.**
- Read (2026-10-23): spawn multiplies position and velocity by the emitter's whole 3x3.
- Measured: the Royal Flame Sword 2212721 hangs a spawn ball of radius 4 on a joint scaled
  (0.51, 3.93, 1.0), 3.93 along the blade; its second emitter's joint is turned so its X runs
  along the blade, x3.9. 84108's dust joints are scaled x5.2 to x32.6.
- Assumed then, settled since: the 3x3 the client uses includes the joint's (2026-12-31 (3)), and sprite sizes take the
  length of its first row (2026-12-31 (4); this text had the geometric mean of the three axes).
- fxsim: `EmitterIn::joint` / `jointScale` from the bind pose; shape offset, velocity and
  acceleration go through the emitter's transform, then the joint; sizes x `jointScale`
  unless flags 0x4. Without 0x4 the cloud's own velocity and acceleration stay in model axes.
- ParticleEffects.cs divided speeds and the spawn shape back by the bone's scale (2026-11-06,
  after a video of Searing Spell). That divide is gone (2026-12-22, below): Unity now does
  what the sim does. Not checked in Unity or against the game.

**2. "Local volume" emitters: taken, by another flag.** (WRONG about the cloud's pull, settled 2026-12-31 (3): the cloud pulls
along the world. Up is -Z, so the bubbles below rise and the splash falls back.)
- Upstream keys on emitterFlags 0x100 with spawnShape 4 / 5 and a joint. 0x100 is on 45 % of
  emitters (a distance tier, 2026-10-22) and shape 4 / 5 are the sphere and the cylinder here.
- Measured on the aquarium shield 1601555: the bubbles spawn in a ball of radius 23 and the
  cloud drifts at (0, 0, -40) on emitter joints scaled x0.103, while the cloud's own joint is
  unscaled; the splash's cloud acceleration (0, 0, 25) points back into the bowl only through
  the emitter's joint. Both emitters set file flags 0x4.
- fxsim: under flags 0x4 the cloud's velocity and acceleration go through the emitter's
  transform and joint with the particle's own.
- Inferred from the files, not read in the client: the 2026-10-22 note says the positions
  are "drawn through the cloud matrix" and does not say which matrix that is. The files
  above only make sense if it is the emitter's joint x the emitter's transform, and if the
  cloud's drift is in that space. Listed in `Sim::approximations()`.

**3. Size change rates: already right.** Each extent grows by its own `scaleChange` per second
and stops at 0; Y = X under file flags 0x10. Upstream reads the second size as an aspect
unless it has a rate of its own, which differs on the 7.2 % above (1601555's spray stores a Y
rate and sets 0x10). Not taken.

**4. Frame blending: true, not in the sim.** Measured: the pixel shaders of AMAT 3107322
sample the same texture at `v0.xy` and at `v0.zw` (the vertex shader packs uv0 and uv1, the
next frame, into one register) and mix them. Which shader blends is per material: 2.1 % of
emitters. The Unity export already does it (`_FrameBlend` per material, the texture sheet's
second UV and blend stream). The app's two previews draw one frame with a stand-in sprite
shader; to blend they need a per-material flag from the shader (the test in
`fx_shader_facts`, tools/gw2dat_cli/main.cpp) and a second sample. Left for its own job.
Not read: how the client fills the blend value.

**5. Noise planes: not taken.** Upstream feeds its guess (a per-particle seed and the age) to
the game's shaders that have `scalep`, `scaleb` and `TexTransform3A` (6.9 % of emitters), in
its bgfx view. Castlemist's previews do not run the game's particle shaders, and what the
client writes to uv1..uv3 is not read. The Unity shader gives those inputs per-particle
randoms (GW2Particle.cginc). Nothing in fxsim depends on it.

## Amendment 2026-12-22: review of the joint changes

Corrections after review. Commits cfa1489 and af6e74e quote the 2026-10-22 note as "the
emitter's matrix"; the note says "cloud matrix". The text above is corrected.

**Flags 0x4 keeps the emitter's transform.** The first version dropped `transform` under
0x4. 14,729 of the 28,129 sampled 0x4 emitters have one (52 %). 779344 has two emitter pairs on one bone with one transform
(offset (0, 1.14, -2.89), scale about 2); one pair sets 0x4. Both pairs now start in the
same place: over 20 seeds the 0x4 pair's spawn centre is 0.39 from the other pair's and
3.43 from the bone. The transform is always applied to offset, velocity and acceleration,
then the joint; under 0x4 the cloud's drift goes through both; 0x4 sizes stay unscaled.
Inferred from the files.

**Sizes** without 0x4 take the scale of joint x transform (its first row, 2026-12-31 (4)) (779344's plain
pair: stored 7, drawn 10.6 to 14.3). A finite zero scale gives size 0; only a scale that is
not finite falls back to 1.

**External rigs.** A model without bones of its own names another model's rig. The bone
lookup for clouds and emitters read the model's own, empty list, so those emitters sat at
the model origin with no bone name (in the previews and in `_particles.json`). It now
reads the rig in use. In the sample that is 1,137 models and 18,088 emitters (32.5 %). Test model: 34651.

**Alpha blends.** AMAT 19255 (84108's dust) blends SrcAlpha / InvSrcAlpha and its pixel
shader ends in `mul r1, sample, v1`, `add r1.xyz, r1, r1`, `o0.w = alpha`: it writes
2 x texture x colour and leaves the alpha to the blend. Both previews multiplied the
colour by alpha as well. A SrcAlpha source blend now gets the colour as it is. The x2 is
read per shader (`ModelMaterialCPU::colourTimesTwo`, exactly that instruction pattern) and
used only where it is found. Other blends are drawn as before; whether their shaders
premultiply was not checked. The vertex shader was not read: if it halves the colour, the
x2 only undoes that.

**Hidden bones at rest.** A clip's visibility keys toggle a bone; a key at 0 means hidden
from the start (the reading the Unity importer already uses). 84108's zeropose hides all
nine dust bones. The previews now apply the zeropose keys (else zeropose04) while no clip
plays: `make_input(model, Bones::AtRest)`, `fx-sim --rest-pose`. `_fxstats.json` still
counts every bone as shown, so the Unity comparison numbers do not change. The model
viewer plays the clips and shows such emitters with them. The Particle Browser plays no clip. Where
a clip hides everything an effect has, it runs all of it at once and says so (2026-12-31).

**`_particles.json`: new key `joint`** per emitter on a bone: the bone's 3x3 in the bind
pose, row-major, model = joint x local. Nothing else changed. The Unity importer turns the
emitter by joint x transform, lets the scale reach shape and speeds (the divide is gone),
keeps the cloud's drift in model axes without 0x4, and multiplies shape, speeds and drift
by the joint scale under 0x4. An animated model's emitter follows its bone's live rotation;
the cloud's drift is set in the bind pose and so turns with the bone there (GW2 keeps it in
model axes). Compiled with Unity 2022.3.22f1's compiler; not run in Unity.

**Frame blending in the previews: still not done.** The blend fraction is not read in the
client, so any value would be a guess.

## Amendment 2026-12-22: the mesh spawn shapes, counted (not taken)

Upstream castlemist (Ridwan Hidayatullah, MIT; 5028893 and later) spawns particles on
the model's own triangles, picked by area, for file spawnShape 4 and 5. Here 4 and 5
are the sphere and the cylinder (2026-10-22 read); the client's table names file
shapes **2 "mesh surface"** and **6 "mesh"**, and fxsim spawns those at the emitter.
Before writing a triangle sampler for 2 and 6, every model was read (185,893 MODL
entries, 22,582 with emitters, 285,949 emitters; `extractEffects`, scratch probe).

| File spawnShape | Emitters | Share | Models |
|---|---:|---:|---:|
| 0 disc | 95,891 | 33.5 % | 13,413 |
| 1 line | 20,562 | 7.2 % | 3,481 |
| 2 mesh surface | 1,744 | 0.61 % | 615 |
| 3 rectangle | 13,797 | 4.8 % | 2,483 |
| 4 sphere | 119,637 | 41.8 % | 15,376 |
| 5 cylinder | 34,284 | 12.0 % | 5,370 |
| 6 mesh | 34 | 0.01 % | 13 |

Then the 625 models with a shape 2 or 6 emitter were read whole:

| The 1,744 shape 2 emitters (and the 34 of shape 6) | Shape 2 | Shape 6 |
|---|---:|---:|
| **The model has no mesh at all** | **929** | **13** |
| The model has meshes, none tied to the emitter's bone | 762 | 21 |
| The emitter's bone is in a mesh's bone bindings | 53 | 0 |
| The emitter's bone is a mesh's visibility bone | 0 | 0 |
| Has a bone of its own | 1,744 | 34 |
| ... a leaf bone | 1,651 | 34 |
| A spawn radius that is not 0 | 1,393 | 27 |
| A sprite emitter (no mesh particle) | 1,744 | 34 |

295 of the 625 models hold no geometry. Example: 216674, five shape 2 emitters on
bones `bubblesaemit`, `gasemit` ..., radius 0 to 10 or 15, no mesh in the file.

**So "the model's own surface" cannot be what shape 2 means.** More than half of
these emitters have no mesh in their model to sample, and only 3 % sit on a bone that
any mesh is bound to. Whatever mesh the client uses is not in the file: most likely
the object the effect is attached to (a character, a weapon), which a single-model
view does not have. The 80 % with a radius also say the shape is not a bare surface.

**Not taken, and no sampler written.** It could not be shown to be right: there is
no surface to sample for most emitters, no client read of how shapes 2 and 6 pick a
point, and no before / after picture would mean anything. fxsim keeps spawning them at
the emitter, as `Sim::approximations()` says. It touches 0.62 % of emitters. To
settle it, read the shape 2 and 6 branches of the spawn function (`FUN_140ace900` in
the 2026-09 Ghidra project) for where the triangle list comes from.

## Amendment 2026-12-22 (2): scene distortions, the warclaw 3376226

The report: solid white flames with red rims and a red disc as wide as the model.

**Read** (fxc disassembly of the shaders `gw2dat_cli amat --out-dir` writes):
- AMAT 2329257, ps 49, two of the warclaw's three clouds (25 emitters, half-sizes 23 to 86
  growing 6 to 50 a second). It samples texture role 36, the scene behind the surface,
  three times at offset coordinates. The vertex colour (v3) is its parameters:
  `t2 x v3.xxxw` (x a brightness, w the opacity), `o0 = lerp(2 x colour x scene, colour, v3.y)`,
  offsets `x v3.z`, and `alpha = t0.r x t2.a x v3.w x sat(1 - v3.z) x soft depth x distance fade`.
  t0 (the "diffuse" role) is only the shape. The emitters store (0.5, 1, 1, 1) to
  (0.4, 0, 0.71, 0): with z from 1 to 0.71 the alpha never passes 0.29 x the rest. Blend
  SrcAlpha / One. In the game: a faint red haze.
- AMAT 1861600, ps 31, the third cloud's sparks (half-sizes 1.6 to 5.1):
  `mul r1, sample, v1`, `add r2.xyz, r1, r1`, x `sat(4 x luma(texture))`, x alpha
  (texture.a x v1.a x soft depth), written premultiplied for its One / InvSrcColor blend.
- Vertex shader 3 of both: `mov o1, v2`. The colour goes through as it is, so the x2 is real.
- AMAT 2329258, ps 30, the flames, which are a **mesh** (no vertex colour): colour = the
  dyed texture, `alpha = texture.a x ramp(|N.V|) x a uniform x soft depth`, colour x alpha out.
- Every emitter of the file sets flags 0x10 (Y = X), so its second size pair (0.10 to 0.51)
  is not used. No evidence here for upstream's aspect reading; the 2026-10-22 client read
  stands.

**Taken:**
- `ModelMaterialCPU::sceneDistortion`: the shader samples role 36 (`extract::samples_scene`).
  Such a cloud's sprites are not drawn in the three previews, and `_particles.json` sets
  `isDistortion` on its emitters, which the Unity importer already skips. The old test, a
  normal stored as the colour, stays beside it.
- The x2 pattern also counts when the sum goes to another register (1861600).
- Direct3D 11 view, effect pass: where the shader was read and takes its opacity from the
  diffuse alpha, alpha = that alpha (not max(brightness, alpha)), colour x alpha when the
  shader writes it so, and no lighting or brightening for a shader without lighting
  (`detail/effect_alpha.h`). The flames' texture is white where its alpha is 0.

**Not done:** drawing the haze itself (it needs the scene copy and the shader's own maths per
material); 1861600's `sat(4 x luma)`; the flames' view-angle ramp. Whether the client halves
the colour bytes it builds on the CPU is not read.

**The door 499261's white line at rest** is its two energy planes and its distortion plane
(meshes 8 to 10, AMAT 45571 and 47396), seen edge on. 45571 writes
`x = texmult x t1 - t0`, `rgb = x.r x sat(colhi x (1 - x) + collow x x)`: the file sets
colhi and collow to black, so the game draws nothing until a clip changes them. The
Direct3D 11 view does not run that shader and draws the texture. Not fixed.

## Amendment 2026-12-22 (3): effects follow their bone

Before, both 3D views built the sim at the bind pose and left it there, so an emitter stayed
at its rest place while a clip moved its bone.

- `Sim::set_joint(ei, origin, linear)` gives one emitter its bone's place and 3x3 in model
  space. `joint_scale` is the scale maths of `make_input`, shared by both. `reset_joints`
  goes back to the bind pose. `input()` keeps the bind pose.
- `fxsim::emitter_bones` maps each emitter to its bone by token, once per model. While a
  clip plays, the Direct3D 11 view (`compute_world`) and Game 1:1 (`g.pose`) set every
  emitter's joint before `step()`. With no clip nothing is set: same input and seed give the
  same frames as before (test `set_joint_to_the_bind_pose_changes_nothing`).
- **Live particles stay** where they are; new ones spawn at the new place.
- **File flags 0x4 is the "local to its bone" flag.** The client draws those positions
  through the cloud matrix (read 2026-10-22). So when the joint moves, the sim moves their
  live particles with it. They are simulated in the bone's space and the joint is applied
  when the frame is built, so a bone scaled to 0 and back (54444, 2117486) loses nothing. That
  the cloud matrix is the posed joint x the emitter's transform is taken, not read
  (the same assumption as the 2026-12-21 amendment).

**Seen on real data:** warclaw 3376226, clip `ummidle` at 1.0 s: 45 of 45 emitters leave
their bind place, emitter 32 by 42 units; both views agree within 0.05. Comet 3560854,
clip `CastC`: 120 to 193 units. The props tried (door 499261, tower 84108, furnace 2192199,
cart 74329, 1727682, 1601555, 1450958) do not move an emitter bone in any clip.

**Not done:** spawning along the bone's path inside one step (a fast bone spawns at its
place of that step); the Particle Browser preview and the export, which have no clip.

## Amendment 2026-12-22 (4): effect meshes in Full, after review

Direct3D 11 view, Full mode. Read = in the shader; choice = the preview's own.

- **`diffade` is an opacity, not a colour** (read: AMAT 23497 ps 30). alpha = ramp(|N.V|) x
  diffuse alpha x diffade.x, colour = diffuse x alpha. The recipe says the same for 23496,
  23507 and 21471. The old rule took any single constant as the tint, so (1,0,0,0) was "red,
  alpha 0". Now only names that are colours count (`is_tint_constant`); fades are the next
  amendment.
- The same change reaches exports: `baseColorFactor` no longer takes `speccp` and the like,
  so those materials export white, alpha 1.
- **`colhi` / `collow` both black** (AMAT 45571, the door 499261): not drawn, asked again at
  each clip time. While open, the tint is halfway between the two (choice: the shader mixes
  them by a value Full does not work out).
- **Blended distortion meshes with no diffuse** (the door's AMAT 47396): drawn by the glass pass
  when there is one (`glass_material.cpp`), else not drawn; a black colour gate hides them either
  way. Full had nothing to draw them with and drew them white.
- **No render state and `opacity` 0** (the aquarium 1601555): not drawn.
- **Solid, diffuse black all over, with a specular map**: the specular map is the base colour
  (choice: the game lights these by specular and reflection). It helps AMAT 2329259, the
  warclaw's crystal. The ice crystals on AMAT 2202288 (2202300, 2592627) stay black in Full:
  not one pixel changed. Where their colour comes from is not read.
- **Role 36 counts by its colour channels**, and only when r, g or b reaches the output colour; a
  discard, an opacity or an offset does not count. Volumes and ground decals read only its alpha.
- **Effect lights** (choice, the game draws no disc): none at strength 0, and the radius is at
  most a quarter of the model's size.

**Checked** on 406 models (367 with an effect mesh under rules 2 to 5) against c43d83b. 21 are
empty in Full at rest now. 20 of them are empty in Game 1:1 too: a mesh with `diffade` 0 or 0.001
at rest, or only haze. The other, 50104, is a flat wing: Full's first view sees it edge-on, Game
1:1 from the side.

## Amendment 2026-12-22 (5): fades and colours in Full and in exports

- **Four constants are fades** (`is_fade_constant`): `diffade`, `fadedif`, `opacity`, `firefad`.
  The shader multiplies by their x (read: AMATs 23497, 19116, 185120, 54544, 958072, 1761637,
  2351649). The recipe lists `fadedif` as kind "fade", not bound: that is not "not read".
- **Where a fade goes** follows the recipe's `feeds`: opacity, the alpha; the colour alone
  (54544, a subtractive shadow), the colour. Both, with a One source and no colour x alpha in
  our pass: both (read: 19116 writes rgba x diffade.x). A multiply blend is left alone.
- **`color`** (read: 2591868): rgb x color.rgb, all of it x color.a. 2592265's hulls set
  (0,0,0,1) and subtract nothing.
- **Rule 6**, fire shaders with a shape map (read: 2351649, 2477493): the first texture is read
  by its green alone and no texture is named diffuse. Alpha = green, colour = halfway between
  `colorl` and `colorh` (choice) x alpha. 2752518's `firefad` is 0 at rest: nothing is drawn
  until a clip lights it.
- All of these take the clip's value at the playhead, and so does "draws nothing" (`opacity` 0).
- **Exports** (`lone_constant_tint`, the glTF's `baseColorFactor`): a material's one constant,
  when it is a fade, is its alpha. A `fadedif` or `diffade` that only feeds the colour multiplies
  the RGB; at 0 its alpha is 0 too, or a viewer without the blend draws black. A `ghotint` of four
  zeros has alpha 0; its w is not an opacity otherwise (read: 16068 multiplies the diffuse by w).
- **Not done:** many lit shaders write 2 x texture x `modxcol` or `tinter`. Full and exports
  multiply once, so those are darker than in the game. Which shaders do it is not worked out, and
  `baseColorFactor` must not go over 1.
- **Limits seen:** in a clip, 2592265 still fills Full with black and 2899931 with white, as before this change.
  Game 1:1 does not. Full has no fresnel, depth fade or second texture; that this is the reason is
  not checked.

**Checked** on 676 models (16 named, 660 random) against c43d83b, at rest and halfway through the
longest clip. No shape is newly black. The models that went empty are empty in Game 1:1 too. Nine
decals and planes that were missing draw now. Exports: 198 of 1348 materials changed colour, each
one a lone constant.

## Amendment 2026-12-29: lightning in full, and how common each kind is

Read from Gw2-64.exe (GrLightning.cpp, GrLightningJob.cpp), nothing run. `fxsim::Lightning` runs it, the
Map window draws it. This settles what 2026-10-28 (2) left open.

**File to runtime.** `ModelLightningBoltV66` is 0x92 bytes. `flags` goes over unchanged. `type` is the path: 0
straight pieces, 1 Catmull-Rom. The ranges are {min, max}. `opacityPreset`, `thicknessPreset` and `variancePreset`
are ids in the table of 18 curves (`fx::curve_preset`). A ribbon has `numSegments` + 1 points, at least 2.
`texScale` is loaded but the ribbon does not use it.

**Strikes** (`FUN_140b106a0`). `frequency` times a second, for each start node (node flag 0x2):
- with a chance of `probability` percent, a number of bolts between `groupMin` and `groupMax`;
- for each, `FUN_140b13cf0` walks the tree, taking each child with the `probability` percent of the node it comes from. Each path
  from the root to an end, of 2 nodes or more, is one bolt;
- a node with flag 0x1 is never used. The loader keeps the node's flags as stored (`FUN_140b12970`) and puts a node
  with 0x2 in the list of starts (`FUN_140b12b90`); the walk skips 0x1. Bolt flag 0x40: only once, when the effect starts.

**A bolt's dice**: `lifetime`, a start in the texture (u x `texOffset`), `opacity`, a seed, `thicknessRange`.

**Its nodes** by `shape`: 0 a disc; 1 half a ball (z = -|z|); 2 a ball. The ball (`FUN_140e1f170`): with a `radius`
minimum of 0, a random point inside the maximum; else a random direction, at a distance between the two. The bone's
matrix moves the point. `updatePos` 1: it goes on with the bone; 0: it stays where it struck; between: between.

**The ribbon** (`FUN_140c09ab0`), made anew each frame from the seed. `fps` times a second the seed changes; 0: never.
At point i, t = i / segments, with a turn that starts at u x 2 pi and a = 1:
- turn += (u - 0.5) x `noise`; a += ((u x `noise` + 0.5) - a) / 2
- A = a x `variance` x variance curve(t); the point moves by A x (cos turn, sin turn, -sin turn x cos turn)
- half width = the thickness x thickness curve(t), across normalize(view x path direction)
- texture: along = `texSpeed` x age + start + the length so far / the whole length; across = `texRange`.

Flags 0x1 / 0x2 turn the variance curve's time / value round (1 - it), 0x4 / 0x8 the thickness curve's, 0x10 / 0x20
the opacity curve's.

**Its colour** (`FUN_140c08650`). Three colours lie along it, at t 0, 0.5 and 1. Each goes from `colorBegin` to
`colorEnd` by f: life share / `colorPeriod` (0: f is 0), back on each second period, then (f - `colorFalloff`[0]) /
(`colorFalloff`[1] - [0]), 0 when those are equal. The stored bytes are B, G, R, A. Alpha takes the opacity.

**Its flipbook** (`FUN_140c08c50`): the frames are rows. Row = (age x fps mod `count` + `start`) mod `rows`, and
`texRange` is taken inside it. Flag 0x100 starts at a random frame. Flag 0x400 blends into the next one (not drawn so).

**castlemist's choices**: at most 128 live bolts a model and 128 points a bolt. The view direction is one for a model.
A bolt whose own bone (else its system's) is hidden does not strike, as for emitters (not read for lightning).

**How common** (289 maps, 2026-12-29; props by placement):

| Kind | Models | Maps | Placements |
|---|---|---|---|
| clouds | 3,249 with any effect | 283 | 139,165 |
| clouds on props that play a clip | | 260 | 31,205 |
| model lights | 165 | 145 | 1,821 |
| lightning | 254 | 166 | 4,228 |
| streaks | 153 | 176 | 2,257 (774 on props that play a clip) |
| emitted meshes | 17 | 9 | 132 |
| clouds on zone plants | 234 | 60 | |

Streaks are not drawn (they are now, see 2026-12-30): a ribbon grows only behind an anchor that moves (2026-10-29), so two thirds of them never show
one, and how its points are spaced and cut is not fully read. Emitted meshes are too rare.

## Amendment 2026-12-29: what the client writes to uv1..uv3

Read in the quad writer (`0x140ad00a0`, GrCloud.cpp) and the flag conversion (`0x140d5cfa0`). This
answers the two "not read" lines of 2026-10-22 above (frame blending and noise planes):

- file `flags` 0x100000: uv1, uv2 and uv3 are random per particle, from one byte `b`:
  `uvk = (rotate-left(b, k) / 255, rotate-right(b, k) / 255)`;
- file `flags` 0x8: uv1 is the next frame of the flipbook and uv2 = (blend, 0);
- neither: uv1, uv2 and uv3 are uv0.

v grows down the sprite. The tangent is the sprite's right, the bitangent its down, the normal
leans out at the corners like a dome (`x 0.7072`) unless flag 0x200000 is set. Mesh particles keep
the mesh's own UVs. Counts: [gw2-proofs-materials.md](gw2-proofs-materials.md), section 6.

## Amendment 2026-12-30: streaks in full

Read in the point step (0x14155fc80), the strip build (0x141562eb0) and what they call. This closes the open lines of
2026-10-28 and 2026-10-29. `fxsim/streak.h` does the same; the Skill preview draws with it.

**Rows.** While it runs, a streak lays a row, one point for each anchor, every `spawnDist` x the model's size that its
farthest moving anchor has gone. A row that is due inside a frame lies on a curve through the last three places of its
anchor, so a fast swing stays round. More than 1,000 x size in one frame is a jump: the band ends and a new one starts.
A hidden bone ends the band too. The steps are at most 0.1 s long.

**Life.** Each point lives as long as its anchor's `lifetime`. It drifts with the streak's velocity and acceleration.

**The band.** Neighbour rows are joined by a quad for each pair of anchors. A band ends in alpha 0 at its oldest row.

| What | Rule |
| --- | --- |
| how much is left | (life left / lifetime) ^ `falloff` |
| colour | the first colour; with anchor flag 4 from the second to the first by what is left |
| alpha | the colour's x what is left x a fade at the head: 0 there, all after 2 x `spawnDist` of way |
| picture along the band | the way gone / (`texScale` x size); with streak flag 2 the age of the row, and no fade at the head |
| picture across | the anchor's `texV` |

| Flag | Of | Meaning |
| --- | --- | --- |
| 0x1 | streak | a ring: the last anchor lies on the first |
| 0x2 | streak | the picture goes with the age |
| 0x10 | streak | the points of a group draw together as they age |
| 0x1 | anchor | the last of its group: no quad to the next one |
| 0x2 | anchor | the pair turns to the eye, as wide as it is |
| 0x4 | anchor | two colours |

The skills use 51 models with 89 streaks. Their streak flags are 4, 8, 0x10 and 0x80; 0x1 and 0x2 come up nowhere. What
4, 8 and 0x80 change is OPEN. Not simulated: `jitter` with a velocity (6 of the 89) and `noise` (1).

The Map Window draws them behind props whose clip moves the anchors: 774 placements that name a clip and 553 that play their
rest clip. The others stand still and leave none.

**Emitters and water in the Map Window.** 21,370 placements have an emitter with flag 0x40 (only over the water) or 0x80 (only under it).
On 999 of them one is on the wrong side and is left out. The place of the emitter at rest decides, not that of each particle.

## Amendment 2026-12-30 (2): the shader's own rule for a sprite, and trails under a walk

**What a particle's pixel shader writes** is not always picture x colour x alpha. `extract/sprite_law.h` runs each material's
shader on the CPU for a few values and reads the rule off what comes out. Over 9,395 models with particles (27,891 uses of a
material): 3,454 bend the picture behind them and 1,188 do not blend, and are left as they were. Of the other 23,249, 16,971
(73 %) follow a rule the fit knows. 6,280 do not (flow maps, gradients: AMAT 882183, 1761997, 1998428, 977200 and more), and
stay picture x colour. Lightning and streaks follow since 2026-12-31 (next amendment).

**Not changed: the round dark cloud on Earthshaker's hammer** (54711, clip `ImpactS`, emitters 7 and 11, from about 1.0 s).
Its shader (AMAT 19255) reads no light: it writes twice picture x colour, fades within 17 units of the ground, and the
preview already did both. The file asks for 2 sprites each 0.005 s that live up to 2 s, at two joints that stay in one place, at most
1 unit a second fast. So up to 264 grey, half clear sprites (picture 0.18, colour 0.45) lie on each other and close to a ball. No
number here is ours. What the preview leaves out is the wind: both emitters take 19 % of the map's wind and send more sprites
in a strong one. Wind would pull the ball apart; how strong it is where the owner saw it is not known, so none is made up.

| Rule | Example | What went wrong before |
| --- | --- | --- |
| the picture is multiplied by its alpha already, the colour counts twice (state 0x6262) | Earthshaker 52711, dust, AMAT 19116 | multiplied by alpha a second time and not doubled: dark, solid clouds |
| no colour but the picture's; the particle's red is how solid it is | Maul 52699, AMAT 52696; 59040, AMAT 48767 | painted in the particle's colour, which is near black there |
| alpha eats the picture away from its thin or dark parts (constants `stepmin`, `step`) | Maul 53141, AMAT 56023 | faded evenly, so it stayed solid too long |

**Trails under a body that moves in place.** Our 3D views play a walk on the spot and let the floor pass. Particles and
streaks started at the hand of the posed body, but what they left behind stood still while the floor went by, so no trail
lay along the way. Now what is left behind goes with the ground (`extract/ground_pass.h`): on the round pad by the way the mix
has come, for a clip alone by its stored speed, the way its name says (letter 11: `ugmrun    l`; the body looks along -y with its
left at +x). Checked on a plant hound (830707) and a tank on eight legs (1759898): what stands goes back that way and that fast. The
feet of people are not as easy to read, so they are not asked. A clip without such a name (turns, landings, scenes) moves
nothing. What has file flag 0x4 stays with its bone, as in the game.

Still open there: lightning does not go with the ground (a strike is over at once); a model's own streaks are drawn in the
Skill preview, on worn parts and in the Map Window only; a hand that swings fast at few pictures a second starts its particles in clumps, one place
each step; the Unity importer keeps all particles in the space of their bone (`tools/unity`, `ParticleEffects.cs`), so what has
left the hand still follows it there; an exported character holds no particles at all.

## Amendment 2026-12-31: beams and trails by the shader's own rule

The materials of lightning and streaks are read like those of particles (`extract/sprite_law.h`), and the fit knows more
rules. READ from the shaders, each law checked against the shader itself run on the CPU.

| Rule | Constants | Example |
| --- | --- | --- |
| **Threshold.** x = saturate((p + alpha - 1) x c / (1 - c)), then smoothstep. p is the picture's alpha, its light (0.3, 0.59, 0.11), or light and alpha mixed by the picture's alpha | c = `step` or `stepmin`. The name does not say which p: AMAT 43014 has `step` and takes the alpha, 841306 has `stepmin` and takes the mix, 23538 has `stepmin` and takes the light alone | 25666 (Ice Beam 3331367), 23408, 841306 (Plasma Beam 1763920) |
| **Trail.** The particle's colour is no colour. Green and blue are the two alphas of the picture between which it comes in: smoothstep(green, blue, picture alpha) x alpha. Red is how far the flow picture shifts it | none | 849209, 904569, 1762755 |
| **Two colours.** The colour is 2 x picture x a mix of two of the material's colours, by the opacity that came out: smoothstep(`colorl`.a, `colorh`.a, opacity ^ `colorp`), or smoothstep(`stepcol`.x, `stepcol`.y, opacity) between `endcl` and `startcl` | as named | 849209 (279 uses with its like), 2759298 |
| the same by the particle's red or alpha ^ `powclr` | `startcl`, `endcl`; which of them is the start differs by shader | 904569, 1009892 |
| **Weaker.** `diffade` multiplies colour and opacity | `diffade`. 63 uses have it at 0, and a clip raises it | 217089 |

Count over the player skills' effect models with lightning or streaks: 2,202 models, 3,872 uses of a material (1,043 of
lightning, 2,835 of streaks; six are of both). Before, 0 of them had a law. **2,956 have one now (76 %).** The other 916: 211
bend the picture behind them and are not drawn, 58 do not blend, and 647 have no law. Of those, 184 are AMAT 1493002 and 103 are
831279: they multiply several moving pictures, so no rule on one picture can say what they show. 54 are 3121240, which
is lit and shines. The rest is 65 more materials. They stay picture x colour. Beams alone: 159 of 214 uses, streak effects 78 of 110.

Clips move `diffade`, and the Skill preview follows them. The other views draw such a material as strong as the strongest
clip makes it, since at rest it would not show. A clip that moves `step` itself is not followed (5 uses have it at 0 at rest).

Not every beam gets stronger. The wide blue bolt of Solar Beam (1111900, AMAT 25666, `step` 0.438) picks its alpha between 0.21
and 0.54, so the threshold takes most of it away. A thin bright line with some wisps is left. That follows from the shader and the
numbers in the file; whether the game shows it so is not checked.

Still left out in all of these: the flow picture that bends a trail or a beam, and the `mask` of a second picture. Nobody
compared these with the game side by side.

## Amendment 2026-12-31 (2): particles that leave the cloud's motion out, and smoke in the material's own colour

**File flag 0x2: the cloud's velocity and acceleration do not move the particles.** READ in the client, as a file (the build of
December 2026). The spawn at 0x140ac9f10 takes the emitter's runtime flags (+0x80) and tests bit 0x4, which is file bit 0x2 by the
table above. Set, it leaves the cloud's two vectors (cloud +0x60 and +0x6c) at 0, both for particles in the world (0x140aca7db)
and for those that stay with their bone (0x140aca038). The particle's own velocity and acceleration stay.
- The count agrees: over 11,325 models (one in eight), 28 % of the emitters under a cloud that moves have the flag (13,776 of 49,099,
  in 2,351 models), and 3.5 % of those under one that does not (3,364 of 95,311).
- Seen on Reaper's Shroud 1009838: the eyes share a cloud with the snow around the body, which falls. With the fall they lay in the
  ground.
- fxsim does it since today. The Unity importer (`ParticleEffects.cs`) does not yet.

**The same code says more, and we do not follow it yet.** Without the flag the cloud's two vectors are multiplied by the length of
the first row of the emitter's matrix. For particles that stay with their bone (file 0x4) they are then turned by the matrix at
+0x50, the one that also brings the wind from the world into the bone's space. So the cloud pulls along the axes of the world
there, not along those of the joint. That speaks against point 2 of the amendment of 2026-12-21, which was inferred from the
aquarium shield 1601555. About 22 % of the emitters under a moving cloud are of this kind (10,902 of 49,099, in 2,373 of the 11,325
models). Settled below, 2026-12-31 (3).

**Smoke in the material's own colour.** Some shaders ask nothing of the particle's colour. Harbinger Shroud 2478050, AMAT 2478033:
- `frontb`, `frnta`, `backb`, `backa` are the colours. A channel of the picture says where between two of them it lies.
- The particle's red runs from 0 to 1 over its life and picks the frame: `uvmvspd` holds the columns and rows of the picture (7 x 7).
- The shape is in the alpha of a normal map. What counts as the picture of the material is opaque.

As picture x colour that was a solid red ball. `fit_own_colour()` reads such a rule: the colour is the material's, times the picture
or by one channel of it, and `picks_frames()` checks on the shader itself that red moves the place the picture is read at.

The other pictures of such a shader stand in with their mean colour. That is only right where they are even, so the rule counts
only if it still holds with each of them brighter by its standard deviation, and with what the engine fills in at 0.6 and not 0. Without
that check two families were wrong, and stay picture x colour now: shaders that take their colour from the game's dye table
(`dyedot`; AMAT 1171330, 2179206, 2161976: we would have drawn them black), and those that multiply moving pictures of a few bright
spots (`scalep`, `scaleb`; 977200, 1171331: they would have been nearly gone).

Count over the 23,264 models of the archive that have particles, beams or streaks: they use a material 68,611 times where it blends and
does not bend what is behind it. 50,276 had a rule before and all of them keep it. **847 more have one now, in 623 models with 39
shaders** (620 of particles, 226 of streaks, one beam). 433 of these are films, 336 take their shape from another picture than the
one that counted as theirs. The biggest families: AMAT 2313833 (243 uses), 2198974 (177), 2592288 (128), 2127754 (47). 17,488 still
have none.

## Amendment 2026-12-31: a sprite's place on its picture

Read in the loader (`0x140ac8e70`), the quad writer (`0x140ad00a0`) and the flipbook step (`0x140acc740`), GrCloud.cpp. PROVEN.

- **`texCoordRect` counts v from the bottom.** The loader keeps `(u0, 1 - v1, u1, 1 - v0)`, and the quad writer puts the first v
  at the sprite's top. The 2026-10-22 note above found the same with pictures. The Unity importer had it right; castlemist's own
  views took v from the top, so every sprite whose cell is not in the middle of its picture showed another piece of it.
- **Flipbook rows count from the top of that rect** (after the turn).
- **The frame** is `(floor(age x fps) + first) mod count + start`, mod `columns x rows`. So a flipbook with `fps` 0 **stands
  still**. It does not spread over the life (the 2026-07 reading was wrong).
- **`first`** is one random byte of the particle when file flag 0x800 (runtime 0x100) is set, else 0. With `fps` 0 and that
  flag, each sprite is a random one of the frames.

Now one function for all views: `fxsim::sprite_cell` and `fxsim::sprite_frame`. The Unity importer still spreads an `fps` 0
flipbook over the life (`ParticleEffects.cs`, `Sheet`).

**Example: Twilight in a fight** (aura 218015, picture 339353). Emitter 9 asks for u 0 to 0.25, v 0.5 to 0.75: the star
with eight rays. Counted from the top that is a piece of two light streaks, which looked like small pink bubbles. The pink
is right: the file starts them at (0.88, 0.59, 0.59) and lets them go blue.

## Amendment 2026-12-31 (3): a cloud pulls along the axes of the world

Read in the client as a file (the build of December 2026), and followed by fxsim since today. It replaces point 2 of the amendment of
2026-12-21, and "stay in model axes" in its point 1.

**What the two matrices of an emitter hold. READ.** The record of a running emitter has two 3x4 matrices, a row for each axis of the
world, the place in the last column.
- `+0x20`: the bone x the emitter's own `transform`. The function at 0x140acc3f0 writes it every frame (product at 0x1409cc6b0, the
  emitter's own first). The bone comes from the animation library's world pose, turned from its 4x4 (0x140d3e6e0); that pose is built
  with the model's place in the world (instance `+0xd0`) at 0x140ce1970. Two more signs that it is the world: the same function
  compares the matrix's height with the water level of the map, and the lights that are placed from the same pose are reported when
  they are over 1,000,000 units away.
- `+0x50`: its inverse (0x1409cbf40), for particles that stay with their bone (file flag 0x4) and in the frame in which an emitter
  is on. Else no turn at all, as also for a matrix that has no inverse (determinant under 1e-16).

**What that means. READ** (spawn 0x140ac9f10 and 0x140ace960, step 0x140acb250). The cloud's velocity and acceleration are
multiplied by the length of the first **row** of `+0x20`.
- Without file flag 0x4 they are added in the world.
- With it they first go through the inverse, and the particle is drawn through `+0x20`. The two cancel: the same pull, along the axes
  of the world. It is taken at birth. A bone that turns later takes its living particles along, and their pull with them.
- So the pull is the same with the flag and without: along the world, and as strong as the emitter is large. The first row and not
  the first axis: for an uneven scale the strength depends on how the model stands.
- Up is -Z. A cloud with -Z rises, one with +Z falls, however the thing that carries it is turned.

**The aquarium shield 1601555.** Bubbles: a ball of radius 23, a pull of (0, 0, -40), on joints scaled x0.103. That is 4.1 units/s
upwards in a bowl of 12 units. The splash has an acceleration of (0, 0, 25): it falls back. The older amendment took Z for up and so
needed the joint to turn the pull round. Nothing in the file speaks against the client's rule.

**In fxsim.** `Sim::spawn` does it for both kinds. The simulation takes the space it runs in for the world. That holds wherever the
joints are put where they are: model viewer, Skill preview, creature fights, worn effects, cutscenes, Particle Browser, the numbers of
an export. The placements of a map share one run in the space of the model. There `Sim::turned` adds what a turned placement
changes: a particle carries how far a push of 1 and a pull of 1 have taken it, so this is exact for a resting model and costs no
second run. Where a clip turns a bone it uses the turn of now, not that at birth (not exact).

**How much moves.** All 201,165 models, each run for 4 seconds as it stands in its file, old rule against new, the same seed.
"Moved" is an emitter whose particles are on average more than 10 % of the cloud's longest side away from where they were.
10,795 models have a cloud that pulls, with 68,893 emitters it pulls. **2,172 emitters in 933 models** moved, 1,658 of them with
flag 0x4. 122 of the models stand on maps, 6,121 times. The ten most used there (times placed, share of the size):

| model | what it is | placed | moved by |
|---|---|---|---|
| 71313 | Divinity barrel | 1,459 | 14 % |
| 233262 | Krytan ground torch | 485 | 18 % |
| 75837 | tinted torch fire | 298 | 11 % |
| 75701 | charr fish cage | 258 | 14 % |
| 76326 | charr scrap metal pile | 236 | 15 % |
| 76370 | blue torch fire | 175 | 11 % |
| 87794 | sylvari campfire | 161 | 26 % |
| 227517 | green torch fire | 151 | 11 % |
| 3399543 | a fire, no name | 150 | 27 % |
| 75008 | charr crate | 137 | 11 % |

All but 3399543 are without the flag: the pull was too strong, as they hang on bones scaled x0.04 to x0.81. The other 811 models
are on no map (effects of skills, creatures and gear); how often those are seen is not counted. Turned placements come on top: on six
maps (192711, 191265, 1842533, 2092435, 520479, 188591) 2,334 of the 9,257 placements with particles are turned so that the pull
goes another way than in the shared run, by however little.

**Read on the way.** The sprite sizes and a share of the emitter's own speed: done, 2026-12-31 (4). Not done:
- The Unity importer (`ParticleEffects.cs`) still turns the pull with the joint under flag 0x4, and does not scale it without.
- Nobody compared the new pictures with the running game.

## Amendment 2026-12-31 (4): the size of a sprite, and the speed a particle starts with

Read in the client of December 2026 (own words, addresses only). The two numbers left over from (3).

**Size. READ** (birth 0x140ac9f10, drawing 0x140ad00a0).
- Without file flag 0x4 a sprite's start size and its growth are multiplied at birth by the length of the first **row** of the
  emitter's matrix (`+0x20`), the same number the pull takes. fxsim took the geometric mean of the three axes. For an even scale the
  two agree.
- With 0x4 nothing happens at birth. When drawn, the size is multiplied by the first row of a matrix handed to the drawing. Which
  matrix that is stays OPEN: fxsim keeps the file's size there.
- Mesh particles take no scale at all. Lights keep the distances of the file. Streaks take one number for the whole model
  (0x140cf8c70), not a row of the bone: their code stays as it was.

**Start speed. READ** (0x140ac9f10, per frame 0x140acc3f0, update 0x140ac9760, birth 0x140ace960).
- The emitter's place is the translation of bone x own transform. Its speed is the way since the last frame over the time, in the
  world. It is measured also while the emitter is off.
- A new particle gets a share of it. The share is drawn once per emitter and frame between the two values of `velocityInherit`. No
  flag turns it off. Without 0x4 it is added in the world, with 0x4 through the inverse matrix.
- The client has no guard against jumps here.

**In fxsim.**
- `make_input` and `Sim::turned` use the first row. On a map the placement turns the row, so a turned placement has a size of its own.
- `Sim::step(dt, came, over)` measures the speed of each emitter with a share. `came` says how the bones got where they are: moved,
  a clip that began again (the last speed stays for that step), or put there (speed 0). `ClipWay` tells which from the playhead.
- `over` is the ground a body covers while it walks in place, so a running creature in a viewer has the speed of its way.
- Tested at 30, 60 and 144 pictures a second: the same speeds. An emitter without a share, or at rest, keeps its old random sequence.

**OURS, not the client's:**
- More than 1,000 units in one step counts as a jump.
- A step more than three times as fast as the last (and at least 300 units/s) takes the last speed once.
- In its very first frame the client measures from the bare bone, so the emitter's own offset counts as speed. That depends on the
  picture rate. Left out.

**How much changes.** All 201,165 models: 22,582 have emitters, 285,949 in all.
- **Another size by more than 5 %: 5,271 emitters in 1,889 models.** 707 of the models stand on maps, 25,224 times.
- **A share of the speed: 29,360 emitters in 5,774 models.** 274 stand on maps, 4,340 times. 1,070 of the models have clips that move
  the emitters; the others need a body that moves.

The ten most placed of each:

| size: model | what it is | placed | emitters | new / old |
|---|---|---|---|---|
| 71313 | Krytan barrel | 1,459 | 1 of 6 | 1.28 |
| 70593 | supply pile | 1,266 | 1 of 10 | 1.28 |
| 74566 | crate | 849 | 1 of 12 | 1.28 |
| 70241 | no name | 704 | 1 of 10 | 1.28 |
| 90460 | no name | 601 | 3 of 5 | 1.10 |
| 70480 | no name | 567 | 1 of 13 | 1.28 |
| 70218 | no name | 417 | 1 of 5 | 1.28 |
| 1011509 | no name | 367 | 5 of 5 | 3.09 |
| 77439 | no name | 333 | 1 of 6 | 1.28 |
| 76900 | no name | 290 | 1 of 8 | 1.28 |

| speed: model | what it is | placed | emitters | share |
|---|---|---|---|---|
| 499631 | no name | 581 | 3 of 8 | 0.4 |
| 75887 | no name | 251 | 2 of 8 | 0.22 |
| 527533 | no name | 144 | 2 of 2 | 0.8 |
| 1999504 | no name | 121 | 1 of 7 | 0.2 |
| 89251 | no name | 119 | 1 of 7 | 0.5 |
| 2601511 | laser wall | 96 | 2 of 4 | 1 |
| 678927 | no name | 85 | 1 of 8 | 1 |
| 648085 | candy corn node | 84 | 1 of 3 | 1 |
| 3306514 | no name | 80 | 1 of 28 | 0.01 |
| 888344 | rich candy corn vein | 74 | 1 of 3 | 1 |

A count of emitters is not a count of visible changes. In the clips tried, the barrel, the supply pile and 77439 change by 1 % at
most (while they are rebuilt). 499631, 75887, 648085, 678927, 1999504, 3306514 and the laser wall do not change: their emitters do
not move. 1011509, 527533, 89251 and 90460 do. The clear changes are on weapons that swing and bodies that run: Rodgort, The Dreamer,
Bolt, Exordium, the Primal Hare.

**Up.** The game's up is -Z. The Particle Browser of the shell showed +Y up, so a flame lay on its side. The model view, the skill
preview, the game view and the Map Window had it right.

**Not done.**
- The spawn rate goes by the wind and by the emitter's own speed: done in 2026-12-31 (5), which also has the two flags right.
- The client adds one more speed to living particles (0x140ac8c80): see 2026-12-31 (5).
- The Unity importer (`ParticleEffects.cs`) still takes a mean scale for sizes and has no start speed.
- Nobody compared the new pictures with the running game.

## Amendment 2026-12-31 (5): more and fewer particles in the wind and with speed

Read in the client of December 2026, bit by bit in the machine code where it matters.

**Which flag is which.** The loader (0x140d5ccd0) moves the bits of `emitterFlags` around, and swaps these two: 0x2 in the file is
0x4 while the game runs, the **wind**; 0x4 in the file is 0x2, the emitter's **own speed**. The files agree: 87 % of the emitters
with 0x2 are also pushed by the wind (`windInfluence`), of those with 0x4 only 13 %. With 0x2 the speeds go up to 1,000 or 2,000 and
the numbers from 1 to 2, 3 or 4; with 0x4 the usual pairs are 1 to 0 (it shows only at rest) and 0 to 1 (only in motion).

**The rule** (0x140ac9f10, 0x140acf340).
- The speed: with 0x4 the way of the emitter's place in the world since the last frame, by the time of that frame; with 0x2 the
  speed of the wind; with both, the two added. Units a second.
- The factor goes in a straight line from `spawnWindEmit[0]` at `spawnWindSpeed[0]` to `spawnWindEmit[1]` at `spawnWindSpeed[1]` and is
  held beyond both ends. The pairs are plain "from" and "to", not base and span. Two equal speeds are a step: the second number above
  them, else the first.
- The factor times the time of the frame goes on the emitter's clock. So it is the **rate**. The size of a group and the chance stay.
- A burst (0x8) throws as many as ever. With a factor of 0 it waits and throws as soon as there is more.
- The place of the last frame is taken anew each frame (0x140acc3f0), also while the emitter is off: no way adds up. There is no guard
  against a body that is put elsewhere.
- The room for particles is made larger by the larger of the two numbers, if above 1 (0x140acc1b0).
- The wind is one for the whole picture: the length of the map's wind with its gust (0x142818e00, taken apart in 0x140ce2f70). A
  cutscene can set it to 0.

**What else the wind does** (done in fxsim since: amendment (6)).
- `windInfluence` (0x140acb250): the wind pushes living particles. (Corrected the same day: they do not stop at the wind's speed, see
  (6).) File `flags` 0x40 leaves out the upright part. 23,825 emitters in 5,290 models have it, 1,115 of the models stand on maps,
  61,553 times.
- File `flags` 0x2000: particles age faster by one plus the wind / 1,000. 9,159 emitters in 2,357 models.
- `windData` still plays no part.

**The added speed at 0x140ac8c80.** Each model has a vector that this function adds to the speed of all living particles of an
emitter whose bone is visible, once a frame. A function of the model adds to the vector (0x140cf6c40, one of a table, so no caller is
named), and the animation step sets it back to zero each frame (0x140ce1970). So it is a push from outside, frame by frame. Who gives
it was not found, and no file holds it.

**In fxsim.** `Sim::set_wind` tells a sim how fast the wind is, and from then on the rule runs. Without it an emitter keeps the rate
of the file: the exports' `_fxstats.json` are as before. Ours, not the client's:
- The own speed is the one measured for `velocityInherit`: a jump is no speed, a clip that begins anew goes on as before, and a walk
  in place counts as a way.
- Props that share a run have the speed in the model's space, times the mean size of its placements.
- The Map Window runs effects in before they are first seen: in the map's strongest wind, to find what shows at all and how far it
  goes, then four seconds in its usual one, so that nothing starts too thick.
- A model on its own without a clip, whose every emitter would be silent, runs at the rate of the file (`Sim::set_filled`), so that a
  preview is not empty. The Particle Browser says so.

| view | wind |
|---|---|
| Map Window | the map's at the camera, with its gusts; none with the Wind switch off |
| game view of a cutscene | the same |
| a model or character on its own | the plants' light wind; none with the switch off |
| Particle Browser, skill preview | none |

**How much changes.** Of 22,582 models with emitters, 7,426 have 0x4 (45,510 emitters) and 3,131 have 0x2 (11,714). At rest in still
air another number of particles comes from 2,858 models, but only 21 of them stand on maps (321 times): 11,896 emitters make fewer,
185 more. In a light wind (180 units a second) it is 3,318 models, 212 on maps, 27,807 placements: what the wind adds is nearly always more, not less. 143 models would show
nothing at rest in still air (9 on maps, 159 times), 120 of them have clips.

The ten most placed with 0x2; "x" is how many times the file's rate in a light wind:

| model | placed | emitters | x |
|---|---|---|---|
| 70986 | 5,806 | 7 of 9 | 1.4 for some |
| 75130 | 3,561 | 9 of 11 | 1.4 for some |
| 71947 | 1,645 | 2 of 2, hidden at rest | 1.2 |
| 71313 | 1,459 | 2 of 6, hidden at rest | 1 |
| 1999490 | 1,443 | 1 of 1, hidden at rest | 1.5 |
| 70593 | 1,266 | 2 of 10, hidden at rest | 1 |
| 740373 | 1,160 | 4 of 5 | 1.4 to 2 |
| 285754 | 1,037 | 2 of 2, hidden at rest | 1.2 |
| 74621 | 1,023 | 7 of 9 | 1.4 for some |
| 60669 | 986 | 7 of 9 | 1.4 for some |

The ten most placed with 0x4 (70986, 75130, 740373, 74621, 60669, 1836610, 72790, 740371, 70670, 48321; 693 to 5,806 times) all have one
such emitter that goes from 1 to 2 between 1 and 15 units a second. It has 0x2 as well, so any wind makes it 2.

**Not done.**
- The Unity importer (`ParticleEffects.cs`) uses the rate of the file and calls both flags wind.
- Nobody compared the new pictures with the running game.

## Amendment 2026-12-31 (6): the wind carries what flies, and the chance of a burst

Read in the decompiled client of December 2026, not in the running game.

**The push** (0x140acb250, called for sprites and for meshes with the wind of the picture: a direction of length 1 and a speed).
- Its strength k is the wind's speed with its gust, times `windInfluence` / 255. It is an **acceleration**, units a second squared.
- What is added is k x the direction, less the part of the direction that lies along the particle's own way. That part is of the
  direction, not of the wind, so it takes off one unit a second squared at most. A particle that stands gets all of it.
- When that part is as large as k or larger, nothing is added. That only stops a very weak wind.
- So there is no speed the particle comes to by itself. Only drag and its age end the push. In a wind of 200 a particle with 255
  goes 100 units in the first second and 400 in two.
- File `flags` 0x40 takes out the third part of the direction. Then comes the usual step with the velocity, the acceleration and drag.
- No wind, or a byte of 0: nothing of this happens.

**Which space.** Particles with file `flags` 0x4 are kept in the emitter's space. There the direction goes through the inverse of the
emitter's matrix and is not made one long again, and drawing through the matrix undoes both. So these too drift with the wind of the
world, however their bone is turned or sized. `flags` 0x40 then takes out the emitter's own third axis, not the world's. A matrix
without an inverse leaves the direction as it is.

**Ageing.** With file `flags` 0x2000 the life left goes down by the frame's time x (1 + the wind's speed / 1,000). Color, opacity, the size
curve and the flipbook go by the life left, so they are faster too. Growth, spin and motion go by the plain time.

**The noise field** around the step has its own numbers in the emitter. The loader clears them and no file value ever sets them, so for
emitters from files it is always off.

**The chance of a burst.** When the bone of a burst turns visible, it is thrown once: a number up to `spawnProbability` / 100 lets the
group go, else nothing comes until the bone shows again. The client also waits until the emitter's earlier particles are gone.

**How many.** Of 285,949 emitters (24,643 models with effects):

| what | emitters |
|---|---|
| pushed by the wind | 23,825 |
| of them kept in the bone's space (0x4) | 5,102 |
| of them only level (0x40) | 1,978 in the world's axes, 913 in the emitter's |
| age faster in the wind (0x2000) | 9,159 |
| bursts | 59,272 |
| bursts with a chance below 100 % | 1,013; none has 0, and no model has only such bursts |

**In fxsim.** `Sim::set_wind` takes a vector now. Without it nothing blows and every burst fires: the exports' `_fxstats.json` are as before.
- Props that share a run stand turned differently. The run keeps what the wind did apart, along the axes of the map
  (`Sim::set_shared`, `Particle::blown`), and `Sim::turned` brings it into each placement's own space when it is drawn. What is taken off for
  the particle's own way is that of a placement that is not turned: one unit a second squared at most.
- A particle with `flags` 0x4 whose bone turns later: in the client its drift turns along, as in a run of its own here. In a shared run it
  stays with the map's wind.
- The sphere by which a placement is sorted and left out follows what was blown. How far away it shows goes by the sphere without wind.
- Steps are as long as the pictures, as in the client. At 30, 60 and 144 pictures a second the way is the same within 4 %, with drag.
- The client runs a new particle for the rest of the frame it was born in. Here it starts with the next one.
- `Sim::set_luck`: exports always fire. The Map Window goes by the chance. Models on their own, the Particle Browser and the skill preview
  do too, but throw again while nothing else of the effect shows, so that a preview is not empty.

The views have the wind as in the table of (5).

**What it costs.** Processor cycles of one picture's effects in the Map Window, median, on a PC that was busy with other work too:

| place | particles | wind on / off | at most 9,000 / 6,000 at once |
|---|---|---|---|
| map 1957526, by model 242138 | 8,934 / 5,965 | 12.3 / 12.5 M | 12.0 / 8.6 M |
| map 996202, by model 905487 | 5,108 | 7.6 / 7.6 M | the same, the limit is not reached |
| map 909361, by model 905487 | 5,103 | 7.6 / 7.2 M | the same, the limit is not reached |

3.4 M cycles are about 0.7 ms. So the Map Window shows up to 9,000 at once on every Picture choice; it was 6,000.

**Not done.**
- A burst does not wait here until its earlier particles are gone.
- Streaks have a wind factor of their own (their file value `wind`): 1,734 of 12,021. They live for parts of a second.
- Nobody compared the new pictures with the running game.
