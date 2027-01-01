---
id: gw2-aim-ik
type: research
title: "Aim settings and leg settings (anic cnfg)"
topics:
  - skeletons-rigs
  - animation
confidence: high
validation: partially-validated
provenance:
  - Gw2.dat, the one anic file (file ids 184788 and 3848014), all MODL files
  - Gw2-64.exe read without running it (Engine\Model\ModelIk.cpp)
implementation:
  - src/extract/aim_ik.cpp
  - src/extract/aim_pose.cpp
  - src/render/aim_view.cpp
  - tools/gw2dat_cli/main.cpp
samples:
  - 184788
name: gw2-aim-ik
description: "The anic chunk cnfg: eight aim settings (which spine, neck and head bones turn toward a target, each one's share and limit) and seven leg groups for foot placement. A clip names its setting in the property aimikpreset. What the client reads of it, its built-in limits (75/30 degrees), and what is not proven"
metadata:
  node_type: memory
  type: project
  modified: 2026-12-29
---

# Aim settings and leg settings (anic `cnfg`)

The `anic` file ([[gw2-anim-blend-trees]]) has a chunk `cnfg` with two lists: how a character
turns toward something it looks at, and which leg bones reach for the ground. Castlemist uses the
first for **Look at camera**.

Reproduce: `gw2dat_cli aimik --dat <Gw2.dat>` prints both lists. With `--template` and
`--file-id N` it says which settings a rig fits, which bones it lacks and what its clips ask for;
`--scan` counts that over the whole archive.

## The data

There is **one** `anic` file in the archive. Its `cnfg` chunk is version 0, 4088 bytes.

| Struct | Bytes (64-bit) | Fields |
|---|---|---|
| `PackAnimConfigV0` | 24 | `aimIKConfigs[]`, `chainGroups[]` |
| `PackAnimAimIKConfigV0` | 73 | `name`, `boneEye`, `boneSight`, `endEffector` (token64), `frustumHAngle`, `frustumVAngle`, `frustumLength`, `targetVelocityConstraint` (float), `bones[]`, `targets[]` (token64), `flags` (byte) |
| `PackAnimAimIKBoneV0` | 20 | bone (token64), `clampAngle`, `weight`, `smoothingWeight` |
| `PackAnimIKChainGroupV0` | 20 | `name`, `chains[]` |
| `PackAnimIKChainV0` | 50 | `name`, `smoothWeight` (float3), `hyperExtensionStart`, `hyperExtensionScale`, `bones[]` (token64), `targetRaycastInfo` {flags, direction}, `targetMode`, `chainType` |

### The eight aim settings

All look from `ikeye` to `iksight`, end at `head`, and store a frustum of 90 by 30 degrees, a
length of 1000 and a target speed of 700. Shares are of the whole turn; the limit is per bone.

| Name | Bones and shares | Limit | Flags | Targets |
|---|---|---|---|---|
| `disabled` | none | | 0 | |
| `idle` | spine03 .4, neck01 .2, head .4 | 30° | 3 | head, aura |
| `melee` | spine01 .2, spine02 .3, spine03 .5 | 40° | 5 | aura |
| `ranged` | spine01 .4, spine02 .25, spine03 .4 | 30° | 1 | aura |
| `caninehead` | neck01 .2, neck02 .2, neck03 .3, head .3 | 30° | 1 | head, aura |
| `dragonhead` | the same | 70° | 1 | head, aura |
| `mraptor` | spine01–04, neck01–04, head: .10 to .12 each | 30° to 75°, rising | 1 | head, aura |
| `livetankaim` | spine01 .5, spine02 .4 | 30° | 1 | aura |

### The seven leg groups

`karka` (4 legs), `insectchomp` (6), `trexus` (4), `mordremdrag` (4), `livingtank` (2), `raptorm`
(2), `hydra` (4). Each leg is three bones from the foot up, smoothing 0.9, one ray straight down
(0, 0, 1: a model's up is −Z) and target mode 1. That is **foot placement**: put the foot where the
ray meets the ground. It needs a ground, so Castlemist reads and prints the groups and uses none.

## Which rigs

Counted on 2026-12-29 over every MODL file (201,165 read, none failed).

| | Rigs |
|---|---|
| fit at least one aim setting | 2,033 |
| `livetankaim` / `melee` / `ranged` / `idle` | 2,019 / 2,003 / 2,003 / 1,990 |
| `caninehead` and `dragonhead` | 757 each (the same bones) |
| `mraptor` | 99 |

- Only the bones decide. Eyes (`ikeye`, `iksight`) are what most models lack: 2,036 have both.
- All eight rigs of the playable races fit `idle`, `melee`, `ranged` and `livetankaim`. So do the
  warclaw (3376226), a griffon hatchling (1925452), a plant hound (830707) and a charr boss (2313588).
- The jackal (1768278) and the springer (1750673, 1762011) fit none: they have no eye and sight bones.
  Corrected 2026-12-30: 1750673 was called the raptor here. The raptor is 1749836. It has `IKEye`,
  `IKSight`, a head and four neck bones. Its skeleton is in another file, and `aimik` reads no bones
  there, so this count does not say what the raptor fits.
- 43 rigs fit something but not `idle`, most for lack of a neck. In 25 of them the listed bones do
  not lead to the head: a shark's (23711) spine runs to its tail. Turning those would swing the
  tail, so Castlemist can use 2,008 rigs.
- At rest 1,974 of the 2,033 look along −Y. 31 look elsewhere (200513 looks along +X) and 28 have
  eye and sight in one spot, so no look at all.
- The eyes need not hang from the head: in the charr boss they move with spine03 only. The turn is
  worked out from the clip's own pose, so this does no harm.
- The listed bones run from the spine up, each below the one before. Only 5 rigs break this for
  `idle`, 4 for `mraptor` and one each for `melee` and `ranged`.
- Leg groups that fit: `livingtank` 2,463 rigs, `mordremdrag` 2,373, `hydra` 1,843, `karka` 321,
  `raptorm` 245, `trexus` 4, `insectchomp` 3. `hydra` names `elbowl` in its front right leg, so
  that leg is never one chain: a slip in the game's data.
- 3,869 clips in 496 files ask for a setting: `idle` 1,951, `melee` 968, `ranged` 742, `mount` 119,
  `disabled` 47 (lunges, lurking), `dragonhead` 36 (breath attacks), `livetankaim` 6.

## How the client uses it

Read in `Gw2-64.exe`, addresses at image base 0x140000000 (PE time stamp in
[[gw2-anim-blend-trees]]; they move with every build). Nothing was run.

- The loader (0x14118ab80) reads name, eye, sight, end, each bone's token, limit and share, the
  targets and the flags. It does **not** read the frustum, the target speed or `smoothingWeight`.
- A clip asks for a setting with its property **`aimikpreset`** (type 2, a token; always at time
  0). When the clip starts, 0x140d3abb0 adds that setting; when it ends, 0x140d3abe0 fades it out.
  Settings come in and go out at 4 a second (0x140d29bd0).
- Eye, sight, end and every bone must be in the rig, or nothing happens (0x140d2bd00).
- Its own limits stand in for the frustum (0x140d2bc80): 75.0° to each side, 30.0° up and down. A
  target further to the side is let go between 76.5° and 120°, then the character looks ahead. Six
  times the way left is turned per second.
- Models look along −Y with −Z up.
- The solver (0x140d2acd0) takes the clip's own look, eye to sight, and the wanted one, head to
  target; both are held to the limits. The rotation between them has one axis and one angle. For
  each bone in the listed order: add its share, turn it by that much but not past its limit, and
  carry what is left to the next bone.
- A target closer than 108 units also lets go (down to nothing). A camera is often that close, so
  Castlemist leaves this rule out.

## What Castlemist does

`extract/aim_ik.h` reads the chunk with bounds checks. `extract/aim_pose.h` does the turn after the
clip's pose, with the numbers above, for D3D11 and Game 1:1 alike. The target is the camera.

- The setting is the one the clip asks for. If it asks for none, or for one the rig cannot use, it
  is `idle` where that fits, since that is what clips ask for at rest, else the one that turns the
  most bones and the head with them. `disabled` turns nothing, as in the game.
- Attack clips ask for `melee` or `ranged`: then the back turns, not the head. That is the aim.
- With no clip the rig's bind pose is turned.
- The body makes 0.7 of the turn, as your own character does with nobody picked. The eyes go the rest of
  the way, up to 30 degrees to the side and 10 up and down.
- Clips, exports and pictures of the list never change.

## Settled later (2026-12-30)

In [gw2-engine-legs-and-collision.md](gw2-engine-legs-and-collision.md), 2.6 and 2.7: the bits of `flags`, what is looked at and when (`head`
and `aura` are bones of the **other** character), how strong, and `targetMode`, `chainType`,
`hyperExtension*` and `smoothWeight` of the leg groups.

## Not proven

- Who asks for `caninehead` and `mraptor`: no clip does. `mount` is asked for by 119 clips
  and is not in the list.
- The turn was compared with the client's code, not with a recording of the game.
