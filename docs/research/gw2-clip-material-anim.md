---
id: gw2-clip-material-anim
type: research
title: "Clip-driven material animation: uvAnimData and matConstAnim"
topics:
  - animation
  - materials-shaders
confidence: medium
validation: partially-validated
provenance:
  - "gw2dat_cli scananim --uv-census over every 8th MODL with ANIM + GEOM chunks (23,237 models), 2026-12-15"
  - "gw2dat_cli clips --material-anims on MODL 2155705, 499261's MODL and 1018796 (hall)"
  - "headless renders (GW2_CLIPSHOT) of mft 564426, 123744 and 187849 in Shader and Game 1:1"
implementation:
  - include/castlemist/extract/clip_material_anim.h
  - src/extract/clip_material_anim.cpp
  - src/render/game_material.cpp
  - src/render/model_renderer.cpp
  - src/render/gw2bgfx_view.cpp
samples: []
name: gw2-clip-material-anim
description: "What a MODL clip's uvAnimData and matConstAnim do and how castlemist applies them: the uvAnim type census, type 3 = U and 4 = V translation (with the evidence), the rest rule (zeropose's initial, then file order) and how often clips disagree on it, UV-set conflicts, and the follow-ups (types 0/1/2, the map path)."
---

# Clip-driven material animation

A MODL clip (`ModelAnimationData`) carries more than bone tracks: `uvAnimData`
moves texture UVs and `matConstAnim` moves material constants, each through a
vector track of the clip's own Granny blob plus an `initialValue`. Until
2026-12-15 only the VRChat exporter read them (`vrchat_export.cpp`); the model
view and "Game 1:1" now apply them too (`clip_material_anim.h`). This note
records what the fields were found to mean and how sure that is.

## The data

- `ModelUVAnimationV25 { uvAnimId, uvTransformData: ModelTrackTypeDataV25[] }`;
  each `ModelTrackTypeData { type, trackGroupIndex, vectorTrackIndex, initialValue }`.
  The template gives `type` no enum.
- A texture opts in with `MatTexture::uvAnimId` (nonzero). Its UV set is
  `MatTexture::uvIndex` (ModelTextureDataV65's `uvPSInputIndex`).
- `ModelMatConstAnimV25 { materialId, constToken, trackGroupIndex, vectorTrackIndex, initialValue }`.
  `materialId` is `ModelMaterialData::materialId`, not a material index;
  `constToken` is a token32 name, bound to a uniform the way MODL constants
  are (`decodeToken23` against `canonicalTokenName23` of the uniform).

## Census of uvAnim types

`gw2dat_cli scananim --uv-census` over every 8th of the 185,893 MODLs that have
ANIM and GEOM chunks (23,237 models scanned, 3,405 with clips). The id list came
from a scratch copy of `dumps/index/gw2_index.db` (the file of 2026-12-15 12:20),
one MFT index per line, where MFT index = `base_id - 1`:

```sql
SELECT base_id - 1 FROM entries
 WHERE base_id IN (SELECT base_id FROM chunks WHERE fourcc = 'ANIM')
   AND base_id IN (SELECT base_id FROM chunks WHERE fourcc = 'GEOM')
 ORDER BY base_id;
```

`fourcc` matches case-sensitively (the index also holds lowercase `anim`, which
is not counted). The sample is rows 0, 8, 16, ... of that ordered list (Python
`ids[::8]`), passed as `scananim --ids <file> --uv-census`. Rebuilt on 2026-12-16
from the same index file, both lists matched the ones the census used, line for
line. A later index (a new game build) can give a different list.

| type | entries | models | `initial` range |
| ---- | ------- | ------ | --------------- |
| 0 | 16 | 4 | 0 .. 5.585 |
| 1 | 45 | 2 | 0.01 .. 1.0 |
| 2 | 207 | 18 | 0.333 .. 2.009 |
| 3 | 750 | 71 | -50 .. 14 |
| 4 | 1815 | 141 | -131 .. 51 |

No other value occurs. 183 models carry uvAnims, 1,109 carry matConstAnims.

## Type 3 = U translation, type 4 = V translation

castlemist adds the track's x (component 0) to the UV set's translation
(`TexTransform<uvIndex>A.z` for 3, `B.z` for 4; `u' = dot((u, v, 1, 1), A)`).
The offset is not wrapped: the sampler's address mode decides what 1.0 means.

Evidence:

1. **The tentacle mask, MODL 2155705 (mft 564426).** Material 2's mask (texture
   2149820) is white in G for U < ~0.4 and black for U > ~0.6, uniform along V.
   Its UV2 spans u 0.511..0.994 at rest: all black, and the tentacles are
   hidden (the PS discards where the mask is low). SandL's uvAnim (id 71,
   type 3) runs 0 -> 0.5 in ~0.08 s, holds, and reaches 1.0 at the end: a U
   shift of 0.5 moves UV2 onto the white half, 1.0 moves it back to black.
   Only the U axis does that; a V shift would change nothing.
   Renders: the tentacles are hidden at 0 and 1.0 s and out at 0.1..0.75 s,
   in both views.
2. **The hall, MODL 1018796 (mft 187849).** Every uvAnim is type 3, on UV2 /
   UV3 of 9 materials. `Demolish` holds 0 (ids 4/21/23) and ~0.006; `Rebuild`
   (23 s) ramps them to 0.5 / 0.55. Rendered: Demolish is rubble, Rebuild at
   12 s has the walls up and no roof, Rebuild's end is the finished hall. A
   staged build from a U shift per material.
3. **Haunted door 499261 (mft 123744).** Type 4 on id 28 (UV0 of material 7):
   0 in zeropose, -0.5 in Open / Close, 0 -> -0.5 over Unlurk. Rendered, the
   vines appear over Unlurk. The note in `gw2model.hpp` and the Unity importer
   read 3 = U and 4 = V too.

**The sign is a hypothesis.** `u' = u + x` makes the tentacle tips appear
first and retract first, which looks right, but the states at 0, 0.5 and 1.0
are the same under `u - x`, and the renders above do not separate the two.
The proof would be the client code that writes `TexTransform*` per draw.

**Types 0, 1 and 2 are not applied.** Their ranges read like a rotation in
radians (0) and U / V scales (1, 2), the order of `ModelMaterialTexTransform`'s
rotate / scale / scroll, but that is unproven. They are left at identity and
counted (`ClipMaterialFrame::unknownTypes`).

## The rest state

`initialValue` is per clip, and clips disagree: 149 of the 183 uv models and
1,026 of the 1,109 const models have a target whose `initial` differs between
clips. On 499261 it is the door's state (0 in zeropose, -0.5 in the clips that
leave it open). castlemist's rest (no clip selected) is:

1. the `initial` of the clip named `zeropose` (any case) when it lists the target;
2. else the `initial` of the first clip in file order that lists it.

A selected clip then overwrites the targets it lists, with its track at t or
its own `initial` when it has no track. A track is read at t clamped to its last
knot (`sample_clip_track`): the sampler holds before the first knot but runs a
spline on past the last, and a track can end before its clip (hall 1018796's
Rebuild clips, where `clips --material-anims` read 0.22932 at the clip's end
before it used the same clamp, 0.22917 after). Each view resolves this per
material once, when the model loads (`build_clip_material_plan`), and samples
only the selected clip's entries when the playhead moves. A target no clip lists is untouched.
Clip values win over the material's own constants and over a live edit, in
both views.

**Consequence: the hall's rest changed.** Before, no clip state was applied,
so the hall drew with offset 0 on every set: exactly its Demolish state (the
old rest and the new Demolish render are pixel-identical in Game 1:1 and
within run-to-run noise in Shader). Its zeropose holds 0.5 on ids 4/21/23, so
the rest is now the finished building. Whether a placed hall rests in
zeropose is not known; "apply nothing when no clip is selected" would keep the
old look, and would still hide 564426's tentacles and 499261's vines (their
zeropose `initial` is 0). Owner decision 2026-12-16: keep the zeropose rest.

The file-order fallback is the weakest part: on a model without zeropose the
rest comes from whichever clip is listed first.

## UV sets and conflicts

One UV set has one `TexTransform`. A material's textures are walked in order;
the first texture with an animated id claims its set, and a later texture on
the same set with a different animated id is counted
(`ClipMaterialFrame::uvConflicts`) and ignored. One id on several sets moves
all of them; two textures with the same id on one set (499261 material 7) are
not a conflict. A static `texTransforms` scroll on the same set adds to the
clip offset (the scroll wrapped, the clip offset not).

## Follow-ups

- Types 0, 1, 2 (rotation / scale): unapplied.
- The VRChat exporter (`vrchat_export.cpp` `const_anims_json` / `uv_anims_json`)
  samples the tracks over the whole clip without the last-knot clamp, so its
  keys past a track's end are extrapolated where the views hold.
- WorldView evaluates it for decorations, for models a map state can switch, for the rest clip of map props
  (`world_rest.h`; in Materials only a diffuse picture that slides) and, since 2026-12-31, for the clip a prop names itself
  (29,452 placements).
- Game 1:1 does not apply the static `texTransforms` scroll, and its engine
  uniforms give identity only to `TexTransform0..4` (`kEngineUniforms`): a
  clip offset on UV5..7 is written, but an undriven `TexTransform5..7` is not.
- A rigged model with no clips no longer shows the clip combo (it showed
  only "Bind pose").
