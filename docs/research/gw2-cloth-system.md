---
id: gw2-cloth-system
type: research
title: "gw2-cloth-system"
topics:
  - character-assembly
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation: []
samples: []
name: gw2-cloth-system
description: "GW2 GrCloth.cpp runtime = Verlet/PBD cloth solver (gravity+wind+inertia, distance+weld constraints, sphere/capsule collision); RE'd + C++ reconstruction"
metadata: 
  node_type: memory
  type: reference
  originSessionId: c331bd49-83ea-4fa3-b2de-06b600e176ce
  modified: 2026-07-24T23:02:12.384Z
---

> Tidied 2026-12-29. Function addresses are from the July 2026 IDA database (imagebase 0x140000000).

GW2 cloth physics is `Arena\Engine\Gr\GrCloth.cpp` (not the MODL cloudData/lightData effects of [[gw2-particle-system]]):
a classic Verlet / Position-Based-Dynamics solver with a fixed 30 Hz step.

## Key functions

- `sub_140A8FE50` = GrCloth::Simulate: adds forces (gravity 384 + wind + character-motion inertia), Verlet-integrates the
  free verts, then runs `m_numIterations` (a1+532) relax passes; locked verts follow the skeleton first. dt=1/30
  (0.033333335), dt²=0.0011111113. drag = 0.99999899 − windResistance·0.7.
- `sub_140A90F30` / `sub_140A91210` = distance-constraint solvers (clamped vs max-stretch). Edge = 4×u16
  [idxA, idxB, flags, restLenHalf]; restLen is a **half-float** decoded inline. flags bit0 clear → asymmetric split by weld
  blend, set → 50/50. dist>restLen picks stretch or compress stiffness. Both end with a **weld pass** copying pos
  vert→vert (GR_CLOTH_CONSTRAINT_RELATIONSHIP_WELD).
- `sub_140A922A0` = sphere obstacle (type 0), `sub_140A91950` = capsule (type 1, swept-sphere/segment, asserts
  GR_OBSTACLE_TYPE_CAPSULE). Obstacles ride skeleton bones (world = bone·local per frame).
- `sub_140A92A50` = GrCloth::Finalize: lerp between physics frames + skin to the output vertex buffer; rebuilds
  normals/tangents/bitangents (sub_140A98DD0/97CB0).
- `sub_140A97CB0` = that rebuild: per output vert a weighted sum of the adjacent per-face tangent frames + affine apply.
  m_vertGroups (a1+896, 16B stride [count,ptr]) holds the baked adjacency; facelist = 8B [faceIdx u32, weight f32];
  faceFrames = 48B/face (3×vec4 = N/T/B rows), computed by sub_140A97450 during Simulate.

## File format

ModelClothData in the MODL packfile; the family is ModelClothData/Constraint/MeshGroup/BoneWeight, Obstacle, SoftLock,
GroupBinding. The template `gw2_packfile.json` **defines all of it**: V19–V66, Obstacle V29+, SoftLock V52+;
`ModelFileDataV*.clothData` = array_ptr<ModelClothDataV*>. (The disassembly work covered V19–V33.) The first
`m_numLockedVerts` (a1+672) verts are anchors driven by the skeleton. ArenaNet's reflection typeinfo: 32-byte field records
`[name,subtype,size,typecode]` @0x141ee9500../0x141f08130..; the type-code enum is NOT decoded: take field names and order
from there, sizes from the header row (field 0xDE=222 etc).

**The layout differs per version.** V19: `ModelClothConstraint{vertIndexA word, vertIndexB word, distance float}` and
`ModelClothData{materialIndex,flags,gravity,weight,wind,rigidness,mesh,indices,lockCount,groups,softLocks,lod0Constraints,
lod1Constraints,…}`. V65 fields: materialIndex, drag, gravity, compressibility, slack, stretchiness, weight, wind, indices,
groups, groupBindings, softLocks, lod0/lod1Constraints, lockCount, lockedNormals/Tangents/Bitangents, flags, rigidness,
translateWeight, visBone.

**V33, byte-exact from the disassembly:**
- `ModelClothConstraint` = **8 B**, proven by loader `sub_140A95430` (reads from base+6 backwards): `@0 distance`(half rest
  length), `@2 relationship`(0=asym,1=sym,2=WELD), `@4 vertIndexA`, `@6 vertIndexB`. Welds are the run at the tail (assert
  `!weldsHit`). Rest positions come from the mesh geoData, NOT the cloth chunk.
- `ModelClothObstacle` = **50 B** (sub_140CE1FF0): `@0 affinity`, `@4 bone`(u64 token), `@12 type`(u8 sphere0/capsule1),
  `@13 response`, `@14 flags`, `@26` 16B transform, `@42 length`, `@46 width`(radius=width/2).
- `ModelClothData` = **222 B** (0xDE): `@0 geoData`, `@32 fvf`, `@60 vertexCount`, `@64` boneWeightGroups ptr (12B group
  `{u32 count; ptr@+4}` → 9B entries `{u64 bone; u8 w/255}`), `@84/88` softLockCount/ptr (3B `{u8 w; u16 idx}`), `@96/100`
  constraints0(LOD0), `@108/112` constraints1(LOD1), `@156/160` obstacleIndexCount/ptr, `@208 flags2`, `@214 rootBone`.
  Chunk root: `@20/24` obstacleCount/arr, `@48/52` clothCount/arr(222 stride).

**Sim parameters of `ModelClothData`** (floats @4..@31 and @0xD0.., proven from the setter call 0x140ce27b4 →
sub_140A97120, which clamps and stores):

| file | runtime | meaning, clamp |
|---|---|---|
| `@4 rigidness` | +512 | windResistance [0,1] |
| `@8 gravityCoef` | +516 | gravityScale [-2,2] |
| `@0xC` | +524 | stretchStiffness, 1-x, [0,1] |
| `@0x10` | +536 | weldBlend [0,1] |
| `@0x14` | +528 | compressStiffness, 1-x, [0.3,1] |
| `@0x18` | +520 | inertiaMass [1,10] |
| `@0x1C dragCoef` | +544 | windCoef [-2,2] |
| `@0xD0 flags` | +576 | bit6 → maxDistSolver; bit7 seen, no meaning noted |
| `@0xD1 iterations` (u8) | +532 | [1,8] |
| `@0xD2` | +540 | motionFollow [0,1] |

Constructor sub_140A8E510 seeds iter=1, windCoef=0.5, others 1.0/0.0. Stiffness use proven at call site 0x140a90849
(xmm1/2/3 ← obj+0x20C/0x210/0x218 = +524/+528/+536): stretch when dist>restLen, else compress, weldBlend for the asymmetric
split. Inertia (sub_140A8FE50 @0x140a903a0): accum += dir·(-speed)/+520·(1.0-+540) into +234/238/23C (1.0f @0x14191FBDC);
higher mass/follow → the cloth follows the body rigidly.

## Real models (2026-07)

`scancloth` (CLI, `--ids` list of MFT indices) over the 800 largest MODL chunks: **all of the 20 largest MODLs carry
cloth**. Test subjects (fileId): **2213170** (mftIdx 610497, v65, **9 pieces**), 2213253 (8), 2213194 (6), 2213227 (5).
2213170 cloth[0]: materialIndex 20, lod0Constraints **705**, lockCount **220**, groups 572, softLocks 352, drag=0.6,
gravity=1.2, wind=0.5, rigidness=5, translateWeight=0.7.

**Cloth is a mesh of its own.** `ModelClothDataV65.mesh` = inline `PackVertexType` (own vertex buffer, decoded like
render geometry) plus own `indices`(word), `lod0Constraints`, `lockCount`. The render submesh of the same materialIndex
does NOT match it (mat20 = 26062 verts across 3 meshes, the cloth has 572).

Verified headless on 2213170: 9 pieces parse exactly (piece0 mat20/572v/705edges/220lock); **705 rest lengths match the
decoded vertex distances, meanErr=0.0002, 0% mismatch**; the sim holds the 220 locked verts (move 0.0), 309 free verts
drape, finite/stable.

**Every piece is a drawn surface (2026-12-29).** Until 0.6.2 castlemist split the pieces in "direct" ones and coarse "cages"
that would drive a mesh of the same material (a 216-vertex piece beside a 20k-vertex body). No such cage exists.
`gw2dat_cli cloth-census --parts 1` over all 201,165 MODL entries (8,406 models with cloth, 9,210 pieces, 5,424,090 vertices):

- 2,567 pieces in 2,213 models use a material no plain mesh has; 700 models are cloth alone (32725, 544751).
- Of the 3,968 pieces the old rule called cages, 3,783 have less than a tenth of their free vertices on a mesh of their
  material: they are the flap beside the body, not a copy over it.
- Nothing in the file ties a piece to another mesh. `barycentricCoords` / `barycentricIndices` / `lod1VertexCount` are the
  piece's own second level of detail: in all 1,629 pieces that have them, coords = vertices - lod1VertexCount and
  indices = 3 x coords.
- All but 4 pieces (1761159 twice, 3673445, 3768751) have UVs. None has vertex colours.
- Three models hold a piece's very surface as a plain mesh too (3845803, 3712468, 3712471).
- 21 pieces have no constraints: every vertex is pinned (3255311, 84921).

**`visBone` shows and hides a piece**, as it does a mesh: 1,779 pieces name one, and the clips' visibility keys toggle it. A net
and the same net ripped (2598319: `mesh01`, `ripped01`), a banner's looks and a back item's variants lie in one place, one
shown at a time. 214 pieces in 123 models are hidden at rest.

**Cloth has no normals in its vertices** (all 9,210 pieces of 8,406 models, 2026-12-29: FVF position and UV, no 0x8 or
0x80). The client makes them from the faces each frame (the winding faces out). The vertices pinned to the skeleton have
their frame apart: `lockedNormals`, `lockedTangents` (`lockedTanegents` in some versions, the client's own spelling) and
`lockedBitangents`, one dword each, packed as in a mesh (bytes z, y, x, unsigned). The first `n` vertices have them:
1,408,580 of 1,410,913 pinned vertices a normal, 1,227,574 a tangent and a bitangent. They equal the frame of the plain mesh
at the seam (human female hair 8: mean cosine 1.000; the normal from the faces 0.977), so the light runs on over it.
`Extractor::clothFrames` does both. Until then every vertex had (0, 0, 1), and hanging hair was light where the fixed hair
beside it was dark.

## In castlemist

- `GrCloth.h/.cpp` (`src/sim`, first in `minieditor/`): own C++/glm CPU port. Validated: drapes under gravity, edge lengths
  kept, wind push, locked anchors held, no penetration of a sphere. `halfToFloat` is the bit-exact port of the inline half
  decoder. `init()` takes a triangle **index buffer** + optional **UVs**: normals area-weighted from faces, tangents by
  Lengyel's method (Gram-Schmidt + handedness); without indices an edge-graph normal estimate.
- `ModelClothData.h/.cpp`: reader of the V33 layout with offset-exact accessors (never guesses padding);
  `loadClothParams()` fills ClothParams with the clamps and the 1-x inversion. Validated: half-decode, weld split, locked
  count, capsule radius.
- `gw2model.hpp` `Extractor::parseCloth()` → `ClothPiece`; `ClothSim::buildFromPieces` joins the pieces, pinned verts first.
- `extract/cloth_mesh.h` makes the pieces meshes in the shape the file stores, on the file's own bone weights: one place
  for the model view, Game 1:1, maps, cutscenes and every export. A piece is a part like any mesh (part number
  `kClothPart` + k). "Cloth" in the model view moves those meshes and nothing else. In a map or a Unity world a piece has no
  bones: Unity hangs it on the nearest one and moves it by the wave mask.
- Without file cloth, the whole-mesh demo: `buildFromMesh` pins the top band (the lowest 12% of Z: a model's up is -Z,
  [[gw2-world-frame]]) and makes edges from the unique LOD0 triangle edges.
- **Up is -Z (fixed 2026-12-29).** The port pulled along -Z and every cape rose. Gravity is +Z; 0 in a file is kept.
- **Welds:** `vertIndexA` is the double on a seam and goes where `vertIndexB` goes. Counted: 28,825 welds in 100 models,
  A never has a link of its own. The port did it the other way round, so doubles fell off the seams.
- **Passes:** ten are too few for cloth of more than ten rows (up to 1.6x its length on average, single links 8x).
  `relax_passes` takes four per row, 10 to 80: 107 of 110 pieces stay within 5%.
- Seen working on fileId 2245424 (winged cape droops and ripples) and 2213170. A runtime GUI check on a real cloth model was
  still pending in July. See [[castlemist-app]].
