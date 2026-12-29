---
id: gw2-skeleton
type: research
title: "gw2-skeleton"
topics:
  - skeletons-rigs
  - animation
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation: []
samples: []
name: gw2-skeleton
description: GW2 model skeleton (bind pose) + embedded-animation extraction and the castlemist skeleton overlay
metadata: 
  node_type: memory
  type: project
  originSessionId: 47e51c6f-31f3-480e-a546-008fa6fc0b77
---

MODL skeleton and embedded animation, and how castlemist poses and skins with them. Validated 2026-07 on the springer
mount idx 562804 (148 bones, `bone:root` / `bone:COG` / `bone:Spine01..`, right parent chain, positions on the mesh).

## Skeleton

**Chunk chain** (by template, version resolved through findChunk): `SKEL` → `ModelFileSkeletonV0/V1` →
`.skeletonData` → `ModelSkeletonDataV62` (v0) / `V63` (v1) → `.grannyModel` → `ModelGrannyModelV0/V1` → `.Skeleton` →
`ModelGrannySkeletonV1` → `.Bones` → `ModelBoneData` { `Name`, `ParentIndex` dword (< 0 or out of range = root),
`LocalTransform` (Position float3, Orientation quat xyzw, ScaleShear 3×float3), `InverseWorld4x4` (16 floats,
row-major, translation in row 3) }. `ModelFileSkeletonV*.fileReference` = the external rig's fileId when bones are
NOT inline (weapons: idx 471720 → rig 771710).

**Bind position of a joint** = translation of inverse(InverseWorld): R = the top-left 3×3, t = (IW12, IW13, IW14),
worldPos = −t·R⁻¹ (row vector). It is the matrix the mesh is skinned with, so it lands in mesh space without adding up
the hierarchy. Fallback: compose local translations down the parents.

**Bone name → token64** (from the engine: IDA `sub_140E3B5E0`, ModelBones.cpp via `sub_140CE7C10` → `sub_140CF7420`,
a binary search over a sorted {token, idx} table). NOT a hash but a pack: strip `"bone:"`, then **5 bits per letter**
(a-z / A-Z → 1..26, LSB first, ≤ 12 letters / 60 bits; non-letters pack as 0); a name **ending in two decimal digits**
puts that number (mod 16) in the **top nibble** (`v6 = lastByte + 10*secByte; token |= v6<<60`). In code:
`castlemist::model::tokenizeBoneName()`, `Extractor::resolveBoneBindings`. 53/53 (+9/9/7/7/34/34) bindings resolve on
562804; weapons such as 471720 resolve 0 because their rig is external (loading it was still TODO).

- **Two rigs in one file (2026-07-11, fileId 904350, Marjory & Kasmeer):** one skeleton of 294 bones, one character
  as `bone:COG`, the other as `Rig1:bone:BCOG` (114 Rig1 + 92 `bone:` + actionpoint: / SwordMistFX: / plain FX
  names). Stripping only a LEADING `bone:` resolved **0/76** of the Rig1 meshes (0-7), which froze. Strip up to the
  LAST `bone:` (the engine uses the leaf only, by observation): **76/76**, model total 347/350 (3 left = FX meshes
  15-20). The two characters stand ~2 body heights apart with a thin `SwordMistFX` streak because the SCENE is
  authored so.

## Embedded animation

MODL `ANIM` chunk: v0/1 = `ModelFileAnimationV0/1` (`.animations` directly); v2..23 = `ModelFileAnimationBankV*`
(`.animations`); **v24/25 wrap the list in a `.bank` pointer** → `ModelFileAnimationBankV*.animations`. Nearly all real
models are v25. A clip = `ModelAnimationDataV*` { `token` token64 = the name, `moveSpeed`, `data` =
`PackGrannyAnimationType` }. Banks of other files: [[gw2-animation-banks]].

**The blob** is a serialized `granny_animation` with blob-relative offsets (0 = null); the `pointers` fixup table is
not needed. The layout here is the 32-bit one; newer content is 64-bit ([[gw2-granny-64bit]]):
`granny_animation` {Name 0, Duration 4, TimeStep 8, Oversampling 12, TrackGroupCount 16, TrackGroups 20} →
`granny_track_group` {Name 0, VectorTrackCount 4, VectorTracks 8, TransformTrackCount 12, TransformTracks 16} →
`granny_transform_track` **stride 32** {Name 0, Flags 4, OrientationCurve 8, PositionCurve 16, ScaleShearCurve 24} →
`granny_curve2` {TypeDef 0, Object 4} → header {Format u8, Degree u8}. Group 0 "(merged)" holds the skeleton's
tracks; group 1 "ArenaExport" = 70 vector tracks (ignored).

**Curve formats** (CurveTypeTable order): 0 DaKeyframes32f, 1 DaK32fC32f, 2 DaIdentity, 3 DaConstant32f {cnt i32 @4,
ptr @8}, 4 D3Constant32f {float3 @4}, 5 D4Constant32f {float4 @4, quat xyzw}, 6 DaK16uC16u, 7 DaK8uC8u,
8 D4nK16uC15u, 9 D4nK8uC7u, 10 D3K16uC16u, 11 D3K8uC8u, 12 D9I1K16uC16u, 13 D9I3K16uC16u, 14 D9I1K8uC8u,
15 D9I3K8uC8u, 16 D3I1K32fC32f, 17 D3I1K16uC16u, 18 D3I1K8uC8u. GW2's motion clips use DaK32fC32f (most),
D4nK16uC15u (rotation), D9I1K8uC8u (scale), D3I1K16uC16u (position), all **degree 2**.

- Every curve is dequantized at parse into float knots + controls (= DaK32fC32f), then sampled by one degree-d
  B-spline. Knot = `(1/bitcast_float(OneOverKnotScaleTrunc<<16)) * raw`; control = `Offset[d] + Scale[d]*raw`; D4n
  rebuilds the dropped quaternion part with `sqrt(1-Σsq)` + a 16-entry `QuaternionCurveScaleOffsetTable` (scaled by
  OneOverSqrt2); D9I1 → diag(uniform), D9I3 → diag(s0,s1,s2), D3I1 → `Off[d]+Sc[d]*param`.
- `include/castlemist/native/granny_anim.hpp` follows Granny **2.9**'s runtime sampling (`ProductMinorVersion==9`):
  `granny_curve.cpp` / `granny_curve_fast.cpp`, `granny_bspline*`, `granny_bspline_buffers.cpp`,
  `granny_find_knot.cpp` (upper_bound + clamp), `granny_math.cpp` `EnsureQuaternionContinuity`.
- Checked: the zeropose decodes 756 knots and gives the bind pose (rms 2e-5); clip `dgaOvrHead` 9802 knots; 327
  tracks × 40 times = **0 bad quaternions**, smooth, and q(0) ≈ q(duration).

**Which models move.** Mounts and props checked embed only a static `zeropose` (~0.033 s, constant / identity curves).
**Character, boss and weapon models embed MANY real clips:** Balthazar 556048 has **28** (CounterStanceWalk etc., 40-209
KB each). *Wrong before:* "embedded clips have ZERO keyframes, there is no motion data in the model file"; the first
decoder had turned every quantized curve into identity. (A synthetic "Wobble" clip, made to test skinning, was removed
when real clips played.) A weapon apart from its body at Reset is EXPECTED: the zeropose is authored so and the game
never shows it raw.

A clip counts as motion only if a curve's controls **vary** by > 1e-4 (the zeropose has 5 D9I1 scale curves with 2
near-constant knots) and, for the auto-pick, if it lasts > 0.15 s.

## Pose and skinning

**Pose:** v' = pos + R(quat)·(ScaleShear·v); L = R*SS, composed down the parents (parent index < child). The zeropose
gives the InverseWorld bind positions with **RMS 1.6e-5** on a ~330 unit rig (148/148 tracks matched).

**Skinning:** the vertex has **BlendWeights (FVF bit 0x2, 4×u8 norm) + BlendIndices (bit 0x4, 4×u8)**; an index points
into the mesh's **`boneBindings`** (ModelMeshDataV66, token64[]), each token → a bone. Per bone
`SkinMat_row = InverseWorld_row · AnimatedWorld_row` (linear = lin^T, translation row = pos); at bind it is the
identity (rms 5e-6).

- **Any rig size:** GW2 rigs pass 256 bones (fileId 1634661 = idx 146006, the 6-armed boss Deimos, **302**), and a
  256-entry palette left the mesh still while the skeleton moved. The palette is now a StructuredBuffer (VS `t2`, 4
  float4 rows a bone) of the rig's size.
- **Rigid pieces** (blade, armor plate: no blend weights, `boneBindingCount` 1) follow their one bound bone. They were
  pinned to **bone 0**, so blades drifted off; fixed 2026-07, verified on 556048.
- Clips play in Full (GPU skin) and Shader mode (CPU pre-skin). Verified on 556048 and 146006: frames differ by 6-14 %,
  no exploding vertices.

**Skeleton overlay:** a line parent → child + a small cross per joint, drawn without depth test, re-posed each frame.

## Tools and traps

- `gw2dat_cli skel --index N --template …`: bones, clips, `poseValidation` {clipName, duration, trackCount,
  tracksMatchingBones, rmsError, maxError}, `skinIdentityRms`, `keyframedCurves` / `totalKnots`; `--clip N`;
  `--anim-out f.bin` (the raw blob + `.fixups`).
- **Index:** a model sits at the PHYSICAL MFT index = its fileId's baseId − 1 (904350 → base 480330 → **480329**).
  `skel` / `model` do base_id − 1 themselves, so use `--index` for a raw index. `gw2_resolve` names 1634661 a 3DCX
  texture (raw base 146007); `gw2_sniff` / extract apply the −1 and find the MODL.
- `GW2_AUTOLOAD=<idx>` + `castlemist::render::save_screenshot(path)` check a render headlessly. A "the mesh does not
  move" report was once just an **old exe**.
