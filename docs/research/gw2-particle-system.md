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

**WIND (sand/dust/leaves blown by wind):** emitters carry `spawnWindSpeed`/`spawnWindEmit`(float2 {base,span}) + `windInfluence`(byte, e.g. 25) + the model has `windData`(→`ModelEffectWind`). Also **`cloud.velocity`(float3) = constant drift** (was parsed but never applied!). Sim now: at spawn adds `cloud.velocity` + `windDir*sample(spawnWindSpeed)`; per frame adds a gusting `windDir*g_fxWindGust*g_radius*(0.55+0.45*sin(t*1.9+phase))*windInfluence/255*dt` for `windInfluence>0`. `g_fxWindDir` model-space (GW2 Z-up, default ~(0.94,0.33,0.10)); env `GW2_WIND` (gust scale), `GW2_WINDDIR="x,y,z"`.

**DISTORTION/HEAT-HAZE emitters skipped:** GW2 refraction emitters (Branded shimmer, heat haze) store a **flat surface normal ~(0,0,1)→(1,0,0) as their "color"** (they perturb the framebuffer, not add light — invisible in-game). Additive rendering drew them as giant purple/blue streaks. `fxIsDistortion(e)` (begin b>0.8,r&g<0.2 AND end r>0.8,g<0.2) skips spawning them. Sand-dog 1822155: 20 emitters = 6 visible dust (grey 0.47, flipbook 2×2, scale 0.5-2, windInfluence 25) + 2 teal + **12 distortion** (blue, scale 30-80, wind speed 100) now suppressed.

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
  bone turns visible (`FUN_140acc370`), nothing else; 0x4 / 0x2: the rate scales with the wind,
  remapped from spawnWindSpeed to spawnWindEmit (`FUN_140acf2e0`); 0x40 / 0x80: kept only below /
  above a height; 0x100 / 0x200 / 0x20: the near / mid / far distance tiers it emits in.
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
- Assumed: the 3x3 the client uses includes the joint's (not re-read in the binary); sprite
  sizes take the geometric mean of the three axis lengths of joint x transform (the read says
  "|transform row|", which row is not known; they agree for an even scale).
- fxsim: `EmitterIn::joint` / `jointScale` from the bind pose; shape offset, velocity and
  acceleration go through the emitter's transform, then the joint; sizes x `jointScale`
  unless flags 0x4. Without 0x4 the cloud's own velocity and acceleration stay in model axes.
- ParticleEffects.cs divided speeds and the spawn shape back by the bone's scale (2026-11-06,
  after a video of Searing Spell). That divide is gone (2026-12-22, below): Unity now does
  what the sim does. Not checked in Unity or against the game.

**2. "Local volume" emitters: taken, by another flag.**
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

**Sizes** without 0x4 take the geometric mean scale of joint x transform (779344's plain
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
counts every bone as shown, so the Unity comparison numbers do not change. The previews
do not play clips, so such emitters cannot be seen there yet.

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

Streaks are not drawn: a ribbon grows only behind an anchor that moves (2026-10-29), so two thirds of them never show
one, and how its points are spaced and cut is not fully read. Emitted meshes are too rare.
