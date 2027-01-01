---
id: gw2-proofs-maps
type: research
title: "Map proofs: water, ground, props, sky, rivers"
topics:
  - terrain-world
  - materials-shaders
confidence: high
validation: partially-validated
provenance:
  - Retail Gw2.dat of 2026-12-22, every map file (289)
  - Static reading of the game program, build of 2026-12-17 (never run, never changed)
implementation:
  - include/castlemist/world/anim.h
  - include/castlemist/world/collision.h
  - include/castlemist/world/surface_rules.h
  - include/castlemist/world/terrain_blend.h
  - tests/test_world_materials.cpp
  - tests/test_render_world_materials.cpp
samples:
  - fileId:294938
  - fileId:1682763
  - fileId:197249
---

# Map proofs: water, ground, props, sky, rivers

This note goes on from [gw2-proofs.md](gw2-proofs.md), with the same method, for maps. The verdicts:

- **PROVEN**: read in the program, or a count over the whole archive that chance cannot give.
- **WRONG**: Castlemist had it wrong. The line says what is right. The code is fixed unless it says so.
- **LIKELY**: the evidence points one way. The line says how likely, as an estimate.
- **OPEN**: not settled. The line gives the best estimate, and what would settle it.

Addresses are of the build above. Map space has up = -Z and 1 unit = 1 inch.

## Summary

| Item | Verdict | Evidence in one line |
|---|---|---|
| Water is drawn at `waterPlaneZ` | PROVEN | the draw code reads it (`0x1410e4db0`); it is 0 on all 154 maps with a `watr` chunk |
| Area of the water | PROVEN | a grid around the camera out to the far clip, bounds of ±FLT_MAX; the ground hides it |
| Maps with no `watr` chunk have no water | WRONG | the creator (`0x1410e1450`) makes a plane at 0; 135 maps, 95 with ground below 0 |
| `waterFlags` bit 0 | PROVEN, we were WRONG | 1 = there is a plane; 7 maps have it clear and we drew one |
| `waterFlags` bit 1 | PROVEN | cut chunks count as deep open water; 6 maps |
| `waterSurfaceFlags` | PROVEN | bit 1 makes the shore mesh that fades with depth; bit 0 lets the surface be the mirror (read 2026-12-30) |
| `bumpTile`, `bumpSpeed`, `bumpAngle`, `bumpAmount` | WRONG | repeats per 32 ground cells; 32 units a second; degrees; 1/1024 of the screen |
| Water colour byte order | PROVEN | B, G, R; the pattern colour is doubled |
| `depthAttenuation` | PROVEN | clamp((ground - plane) / depthAttenuation) |
| Water preset and time of day | PROVEN | 0 day, 1 night, 2 under water |
| `havk` water volumes | PROVEN | the collision scene's water height comes from them |
| Hi-res or lo-res ground material | PROVEN | hi-res within 3,072 units x 1, 2 or 3 by the terrain setting |
| `swapDistance` | PROVEN | the window of loaded chunks; it does not pick a material |
| Fader material, `trnfade` | PROVEN (no effect) | no map stores a fader; no terrain shader reads `trnfade` |
| `uvData` units | PROVEN | texture lengths per second on texture matrix 2; 3,117 chunks on 33 maps |
| How `pickerOffset` and `pickerScale` reach the shader | PROVEN by elimination | no code gives the ground a texture matrix 0, so they are in the vertices |
| Tangent sign of the ground's normal maps | LIKELY (85%) | as we have it; the vertex builder was not found |
| Texture scroll of a prop | PROVEN | a scroll of 1 is 1 texture length a second (`0x140ceea70`) |
| Other texture motion of a prop | WRONG | turning, scaling, swinging and flipbooks stood still in Castlemist |
| Clip of an animated prop | PROVEN | its own `animSequence`, else `zeropose`; 4,918 of 4,918 pairs resolve |
| Start phase of a prop's clip | PROVEN | time 0 when the prop is made; no random phase |
| Loop or once | WRONG | prop flag 0x2 = play once; 21,832 of 66,122 animated placements |
| The last pose is kept after a once clip | LIKELY (90%) | the names (open, close, demolish) make sense in no other way |
| Hulls of a placement | WRONG | the animation the placement names, not the last; 62,634 of 1,845,262 differ |
| Hull winding | PROVEN | 9,409 of 9,477 shut hulls face out as stored; chance is half |
| Prop flags for foliage or wind | PROVEN absent | all flag bits followed into the program; none says so |
| Zone layer type 1 or 2 | PROVEN | 2 = ground cover with its normal map, 1 = without |
| River chunk and its keys | PROVEN | the reader (`0x140ca1760`) names each by what it does; rivers are drawn |
| Chunk flag 0x20 | PROVEN, never used | no deep water at a cut chunk; no chunk sets it |
| Sky `k` (texture sets 2 and 3) | PROVEN | bit 0 of the sky's `flags`, blended between zones; 37 maps |
| Sun direction and colour | PROVEN | the first light of the blended light preset |
| Sky layer order | LIKELY (85%) | cube, stars, cards, clouds |
| Star twinkle phase | LIKELY (80%) | the engine clock, so no phase is stored |
| `FogColorFar` | OPEN | see §4 |
| Map object slots 56, 64, 72 | not looked at | still as in [gw2-proofs.md](gw2-proofs.md) §2.3 |

## 1. Water

**Where.** The map's water is a component of its own (table entry "Water", `0x14214e408`). It draws a
grid that follows the camera out to the far clip, at `waterPlaneZ`. Its bounds are ±FLT_MAX
(`0x1410e6810`), so it has no edge. The ground hides it where it is dry. A basin below the plane that is
cut off from the sea therefore has water too.

**No `watr` chunk.** 135 of 289 maps have none. The creator (`0x1410e1450`) sets the flags to 1 and the
height to 0 before it looks for the chunk. So these maps have water at 0. Castlemist drew none. 95 of
them have ground below 0, for example Heart of the Mists (197249), Claw Island (294938), Honor of the
Waves (276520) and Sanctum Sprint (605983).

**Flags.** `waterFlags` bit 0 says there is a plane (`0x1410e2390`). Bit 1 treats chunks that are cut out
of the map as deep open water, unless the chunk has flag 0x20. In `waterSurfaceFlags` one bit becomes
run-time mask 4: such a surface is a fine mesh whose alpha follows the depth. Without it the surface is a
flat polygon with alpha 255 (`0x1410e3530`), so it counts as deep up to the shore. The other stored bit, bit 0, says that this surface may be the one that mirrors
(`0x1410e6ee0`): the game mirrors only the nearest such surface. An earlier version of this note took it for a leftover.

**Units.**

| Field | Meaning |
|---|---|
| `bumpTile` | repeats per 32 ground cells: 3,072 units on 284 maps, 1,536 on the 5 maps with 64 vertices a side |
| `bumpSpeed` | 1 = 32 units a second |
| `bumpAngle` | degrees |
| `bumpAmount` | divided by 1,024: how far the picture behind bends, in screen widths |
| `surfaceFresnel` | the exponent of the Fresnel term |
| colours | bytes are B, G, R; the pattern colour is doubled; the alpha of the deep colour is not used |
| `depthAttenuation` | depth at which the deep colour is full: clamp((ground - plane) / depthAttenuation) |

Castlemist's waves were 3 times too fine and about 19 times too fast.

**Presets.** Preset 0 is day and 1 is night, blended by the day weight. Preset 2 is for a camera under
water: below the water height that the collision scene gives (`0x1410c7a40`). That height comes from the
`havk` chunk (`0x1410e08d0`): `flags` bit 0 is endless water at `waterSurfaceZ`, and each water volume is a
polygon with a vertical range. So the volumes are the bodies of water one can swim in.

579 zone presets and 65 map presets name no material. The program then uses one it carries itself, close
to file 187551, or 188555 under water. Its default textures are OPEN. Estimate: 80% that they are the
ones of those two files.

## 2. Ground

**Hi-res or lo-res.** The distance from the camera to the chunk's square is max(dx, dy)
(`0x140c8eda0`). The chunk takes the hi-res material when that is less than 3,072 units, times 1, 2 or 3
by the terrain setting (`0x140c8c320`, `0x140c8c2c0`, set by `0x140c89600`). Both materials use the same
textures, so Castlemist can keep the hi-res one everywhere.

**`swapDistance`** gives the window of chunks kept in memory, max(3, round(value / 3,072)). It never
reaches the choice of the material.

**Fader.** The program can draw a third material while a chunk fades in. No map stores one. The value
`trnfade` is not read by any terrain shader.

**Moving ground.** `uvData` moves texture matrix 2 (`0x140c84340`): the translation in texture lengths a
second, the scale back and forth between its two ends, the rotation by its rate. 3,117 chunks on 33 maps
use it. Castlemist now moves the translation. Scale and rotation are not
done, and Unity keeps this ground still.

**The page rectangle.** `pickerOffset` and `pickerScale` are Castlemist's names for the part of the page
that a chunk uses. The question was if the texture coordinates or a texture matrix hold it. All callers of
the function that sets a matrix (`0x140a875e0`, `0x140a87760`) were listed. The only one for the ground
sets matrix 2. So the rectangle is in the vertices.

**Tangent sign.** LIKELY, estimate 85%, as we have it: the tangent is +X and the bitangent goes the way
the texture's v grows. The code that builds the ground's vertices was not found. A look at a rock's light
and dark side in the game would settle it, see the table for the owner.

## 3. Props: clips, textures, hulls

**Clips.** The loader (`0x140c82cb0`) plays the clip named by the placement's `animSequence`, or
`zeropose`. All 4,918 pairs of model and clip in the archive resolve: 4,238 in the model, 673 as a
start, loop and end set (`0x140d550e0`), 7 in an imported file. That `zeropose` is often not still: in
about 2 of 100 placed props without a name it moves parts ([gw2-engine-gadgets.md](gw2-engine-gadgets.md) §1). The clip starts at time 0 when the prop is
made (`0x140cb8c10`), so props that load together move together.

**Once or for ever.** Prop flag 0x2 gives the clip a duration of 0, which plays it once. Without it the
duration is -1, which loops (`0x140d3eca0`). The clip names agree:

| Clip name | Placements with the flag | Without |
|---|---:|---:|
| open | 1,157 | 114 |
| close | 654 | 47 |
| demolish | 349 | 72 |
| swim | 0 | 372 |
| flight | 2 | 262 |
| idle | 8 | 127 |

So a door opens once, and does not open again and again. Castlemist looped all of them.
The manifest has `once` for such an instance. Unity does not use it yet. World effects still loop.

**Moving textures.** The formula is in `0x140ceea70`. Time is in seconds, `scroll` in texture lengths a
second.

- `scroll` alone: offset = scroll · t. With `scrollFreq`: offset = scroll · sin(scrollFreq · t).
- `scale`: 1 + scale · sin(scaleFreq · t), about the middle of the texture.
- `rotate`: radians a second, or an angle that swings with sin when the second number is set.
- Columns, rows, count and fps: a flipbook. Flag 1 starts at a random frame, flag 2 blends the frames.
- Flag 4: the offset goes back and forth in a range. `scale` holds the speeds, `scaleFreq` the range in x
  and `scrollFreq` the range in y. Flag 8 makes that motion even.

In a random sample of 6,000 of the 116,012 prop models of the maps, 534 have such entries: 275 plain
scrolls, 237 of flag 4, 156 that stand still, 3 scales, 2 flipbooks, 1 turning, 1 odd. Castlemist moved only
the plain scrolls. Now all move in the Map Window, except that flipbook frames do not blend. The map
export still carries plain scrolls only.

**Hulls.** A placement in `havk` takes the hulls of one animation of its geometry (`0x1410c84d0`,
`0x1410ce930`). A prop takes the one its `sequence` names (0 is `zeropose`), a zone plant `zoneprop`, and
an `obs` model `zeropose`. If the geometry has none of that name, the program logs "Collision missing
animation" and gives no real hull. The old rule was "the last animation". Over the archive:

| | Placements | Hulls differ |
|---|---:|---:|
| Props | 1,845,262 | 62,634 (11,083 have none in the game, 9,349 had none here) |
| Zone plants | 166,707 | 498 |
| `obs` | 12,211 | 0 |

268 maps change. The names of 2,460 props (0.13%) have no hulls.

**Winding.** Of the 27,608 different hulls of all maps, 9,477 are shut. 9,409 of those (99.3%) have their
triangles counter-clockwise from outside, as stored (up = +Z). In map space they turn round, because the
step there is a mirror. Of the open hulls 7,085 face up, 2,106 down and 6,710 neither, so exports keep
both sides.

**Prop flags.** The file's flags become the program's with a few bits moved. Read on the way:

| File bit | Records | Meaning |
|---|---:|---|
| 0x2 | 287,606 | play the clip once |
| 0x10000 | 225,200 | the placement has its own LOD distances |
| 0x80000 | 80,627 | drawn only with the setting Environment on Medium or High ([gw2-engine-map-parts.md](gw2-engine-map-parts.md) §8) |

File bit 0x4 (ANIM_ON_WATER, 120 placements) makes a prop float and tilt on the water (`0x140cb9ca0`). The
program's names for all the bits are in [gw2-engine-gadgets.md](gw2-engine-gadgets.md) §1. No bit says
foliage or wind. Wind is a matter of the material.

## 4. Sky

Nothing of this is in the code yet. The last table of this section says what could change.

**`k`.** `EnvContext+0x105c` is bit 0 of the sky's `flags`, and is blended when one walks from
zone to zone (`0x140c6d1b0`, `0x140c62fd0`). At 1 the sky cube takes its texture sets 2 (day) and 3
(night). 37 maps have such a sky for the whole map.

**Sun.** `0x140c71bc0` writes the sun's colour (`+0x4e4`) and direction (`+0x4f0`) from the FIRST light of
the blended light preset: colour times intensity, and the angles of that light. The change from the day
to the night light comes at a day weight of 0.5 (`0x140c71220`). The strongest light is not looked for.

**Layer order.** LIKELY, estimate 85%: cube, stars, cards, then clouds. `0x140c4fde0` hands them in per
environment, the map's own first, then the zones'. The sort numbers in the materials are 3, 3, 3 and 10.
What the sorter does with equal numbers was not read.

**Twinkle.** The phase is a random value per star (seed 1337) plus the engine's `Time`. No file stores a
phase. LIKELY, estimate 80%, that `Time` starts with the program, so any start is as good as ours.

**`FogColorFar`.** OPEN. Estimate: 75% that it is the haze colour at the far end, as
[gw2-sky.md](gw2-sky.md) A.2 has it. The code that writes this shader value would settle it. The
program finds such values by hash, so a search by name does not help.

| Proposed change | Gain |
|---|---|
| Take texture sets 2 and 3 when bit 0 of the sky's `flags` is set | 37 maps show the right sky pictures |
| Take the first light as the sun, not the strongest | right sun on maps with a strong fill light |
| Change the sun's light at a day weight of 0.5 | dusk as in the game |

## 5. Rivers, zones and chunks

**Rivers are drawn.** `0x140ca1760` reads a river. `0x140c9fcc0` builds a ribbon of water along it, 10
points across, that turns to its reach's angle. 621 rivers with 4,172 reaches are stored. The Map Window draws
them since 2026-12-30.

| River key | Default | Meaning |
|---|---|---|
| 1513445702 | built in | material file |
| 1406692444, 2540474339, 922324174 | built in | first, second and third texture |
| 3024587102 | 0 | how the textures are given: 0 and 2 = those three and the reach's, 1 = first two and the reach's, 3 = the list below |
| 3606461710 | | one texture of the list, one entry each |
| 1217373924 | | a shader value: this entry its name, the next 4 its numbers (kind 3 only) |
| 2473653175 | 64 | length of a step along the river, units |
| 3754497599, 3162354043 | 512, 512 | texture size across and along, units |
| 932142943 and 906397571 | 0, -0.1 | scroll of UV set 0, texture lengths a second (x, y) |
| 1080178832 and 1054433460 | 0, -0.15 | the same for set 1 |
| 1228214721 and 1202469349 | 0, -0.1 | the same for set 2 |
| 3549653987 | white | tint |
| 2319168776, 1105461858, 1368853074 | 0.9, 0.8, 0 | how much it mirrors, opacity, how much tint |
| 3015437252 | | kind 3: the place in the list, counted from 1, that the reach's own texture takes |
| 2406211494, 1653998886 | | stored, no reader found: OPEN |

| Reach key | Default | Meaning |
|---|---|---|
| 3491751234 | 100 | full width, units |
| 3852563619 | 1 | speed: the texture is stretched by it, so it runs faster |
| 3561224804 | 16 | depth at which the edge is fully opaque, units |
| 2214885419 | 0 | roll, degrees; 90 for a waterfall |
| 1775279542 | 10,000 | the depth in units where the depth picture is full red (corrected 2026-12-30; it is no view distance) |
| 1961373807 | | its own picture: the depth of the water, seen from above |

The proof of the last two, and the count of rivers of each kind, are in [gw2-engine-map-parts.md](gw2-engine-map-parts.md) §3.

**Zone layers.** The program turns `type` 1, 2 and 3 into 0, 1 and 2 (`0x140c91370`). 0 and 1 are ground
cover, 2 is single plants. The one use of the difference between 0 and 1 sets a bit (`0x140cc71c0`) that
gives the ground cover its normal map (`0x140cc3a40`, where the program's own message calls it "Normal").

**Chunk flag 0x20** says "no deep water here" for a cut chunk on a map with `waterFlags` bit 1. No chunk
of the 289 maps sets it.

## The owner can settle these

| What to do in the game | What it means |
|---|---|
| Stand by a cliff in low sun where the ground is stony. Look if the small stones are bright on the side of the sun. | Yes: the ground's normal maps are as we have them. If the bright side is wrong in Castlemist from north or south only, the tangent sign is wrong. |
| Go to the Heart of the Mists and look down over the edges for the sea. | Sea: the rule for maps without a `watr` chunk holds, as read. No sea: something else on such maps turns it off. |
| Find a gate that opens by itself when the map loads, and wait a minute. | It stays open: the last pose is kept. It snaps shut: it is not. |

## New items met

| Item | State |
|---|---|
| Rivers can be drawn from the keys above | built in the Map Window; Unity has kind 3 only |
| Ground scale and rotation in `uvData` | known, not applied |
| Unity: `once` clips, moving ground, all texture motions | known, not applied |
| World effects play a once clip in a loop | known, not fixed |
| Props with file flag 0x80000 show only with graphics option 13 on | solved: the setting Environment on Medium or High |
| A model flag (bit 42) plays its clip at a random speed (`0x141ef5700`) | who sets it: OPEN |
| `distortAmount` of water | OPEN |
