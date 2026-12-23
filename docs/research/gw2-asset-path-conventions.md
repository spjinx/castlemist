---
id: gw2-asset-path-conventions
type: research
title: Asset path and naming conventions
topics:
  - archive-structures
  - asset-dependencies
  - animation
confidence: medium
validation: partially-validated
provenance:
  - "The 9,252 model paths of the collision manifest (cmaC), read from Gw2.dat, 2026-12-22"
  - "The models those paths name: bones, clips, sound scripts, sizes (2026-12-22 probe)"
  - "Developer-tool screenshots (2026-12-20): used for patterns only"
implementation:
  - src/format/collision_manifest.cpp
  - include/castlemist/native/gw2model.hpp
samples:
  - "fileId:198320"
  - "fileId:3592200"
  - "fileId:1820437"
---

# Asset path and naming conventions

2026-12-22 · Archive revision
`cmrev1:823656:1129292:38e3a3ad91429d8f813903aff156363bf9be686a9c3ed30a38adb61f44b54ef0`

What the files themselves prove about how ArenaNet names and files its assets, and
what is only seen in developer-tool screenshots. Every count below was measured on
the archive above. Each rule says which kind it is:

- **Proven**: read from the archive.
- **Seen**: from a screenshot only. The archive does not hold it.

The archive stores almost no names. The one large set of real paths is the collision
manifest (`cmaC`, see [gw2-collision-manifest](gw2-collision-manifest.md)): 9,252 model
paths with their file ids. Everything "proven" here is about those 9,252 models.

## 1. Model paths (proven)

A path is `<Top>\<folders...>\<File>.amdl2`. All 9,252 end in `.amdl2`. Each segment
is stored with one capital letter and the rest lower case, so the original word
breaks are lost (`Bipedhumanmale`, `Mursaatmirrorgadget`).

| Top folder | Paths | What is under it |
|---|---:|---|
| `Prop` | 7,514 | `Prop\<Kind>\<Region or set>\<Name>\<Name>.amdl2` |
| `Effect` | 797 | `Effect\{Event,Prop,Skill}\...`; skills as `Effect\Skill\{Player,Creature}\<Profession or family>\...` |
| `Item` | 775 | `Item\<Weapon type or Bundle, Container, Crafting, Mtx, Reward>\...` |
| `Creature` | 140 | `Creature\<Rig family>\<Model>\<Model>.amdl2` |
| `Groundcover` | 12 | grass, rocks, small fish |
| `Cinema` | 5 | cutscene animation files, see below |
| `Player` | 4 | `Player\<Race><Gender>\Clothing\<Set>\<Piece>.amdl2` |
| `Mount` | 4 | `Mount\<Rig family>\<Model>\...` |
| `Ui` | 1 | a login-screen effect |

**The file is named after its folder.** `Creature\Animal\Crab\Crab.amdl2`,
`Creature\Bipedasuramale\Npcsnaff\Npcsnaff.amdl2`. A variant adds a suffix to the same
name in the same folder: `Slime.amdl2` and `Slime_yellow.amdl2`.

**The second `Creature` folder is the rig family, not the species.** 67 families occur.
Two-legged ones start with `Biped` and name race and gender where there is one:
`Bipedhumanmale`, `Bipedhumanfemale`, `Bipedasuramale`, `Bipedasurafemale`,
`Bipedcharrmale`, `Bipednornmale`, `Bipedsylvarifemale`. A suffix marks a cut-down rig:
`...pedestrian` (town crowds) and `...mini` (miniatures). Four-legged families start with
`Quad` (`Quadbovine`, `Quadcanine`, `Quadfeline`, `Quadgriffon`, `Quadporcine`). Players
use the plain `<Race><Gender>` form (`Player\Humanmale`).

## 2. Animation folders (proven for 8 paths, seen for the rest)

Eight manifest paths sit in an animation folder. The folder name comes in three
spellings:

| Path | File id |
|---|---:|
| `Creature\Balthazar\Balthazargiant\Anim\Balthazargiant_aureneenergy.amdl2` | 1820437 |
| `Creature\Balthazar\Balthazargiant\Anim\Balthazargiant_storm.amdl2` | 1820461 |
| `Creature\Bipedhumanmale\Anims\Greatswordinvisiman\Greatswordinvisiman_anims.amdl2` | 3592200 |
| `Cinema\Cinematics\Expansion03\Expac3_080_theonlyone\Animations\Expac3_080_theonlyone_da_hee.amdl2` | 2586563 |
| ... four more `Expac3_080_theonlyone_part0N_<actor>.amdl2` | 2586566, 2586609, 2586612, 2586615 |

So the shipped paths show:

- `<Model folder>\Anim\<Model>_<set>.amdl2`: extra animation sets beside the model.
- `<Rig family>\Anims\<Set>\<Set>_anims.amdl2`: a set in a folder of its own name.
- `Cinema\Cinematics\<Release>\<Scene>\Animations\<Scene>_<part>_<actor>.amdl2`: one
  animation file per actor of a cutscene.

**Seen, not in the archive:** a Maya title bar shows the source of a player set as
`{Player or Creature}\<Race><Gender>\Anim\<Set>\<Set>.mb`, with a set named for the
weapon and stance (a sword ground-combat set). That matches the second row above:
the set has its own folder and gives the file its name. The archive cannot say how
many sets exist or what they are called: an animation-only file has no name of its
own (clips are stored as 64-bit name tokens, see
[gw2-animation-banks](gw2-animation-banks.md)). Set names are still good guesses for
clip and namespace words.

## 3. The `ignore` prefix (proven to exist, meaning seen)

**Proven:** 66 bones in 16 of the 9,165 rigged manifest models are named
`ignore:<Name>`. They are end joints and helpers: `ignore:ThumbL04`, `ignore:IndexR04`,
`ignore:ToeL`, `ignore:Pelvis`, `ignore:Tailtip`, `ignore:TongueTip`,
`ignore:Omni_Spine02`. No mesh name starts with `ignore`.

**Seen:** in the rig files, helper nodes carry an `ignore` prefix
(`ignore NoExportGroup`, `ignore_...`) and the exporter leaves them out.

Put together: the prefix means "do not export", and the 66 are ones that slipped
through. Castlemist can treat an `ignore:` bone as a helper (no skin weights expected,
no need to show it). That reading is inferred, not read from the client.

## 4. A model and its sound script (proven)

A model names its sound script by file reference (`ModelFileData.soundScript`), not by
a shared file name.

| Measured over the 9,252 manifest models | Count |
|---|---:|
| Models that name a sound script | 1,668 |
| ... whose script is an `AMSP` packfile | 1,668 |
| Different scripts among them | 1,665 |
| Models whose script has trigger keys | 1,283 |
| ... where at least one key is the name of a clip of that model | 1,274 |
| Trigger keys in all | 4,000 |
| ... that are the name of a clip of that model | 3,965 (99.1 %) |

So the pairing is one script per model (only 3 of 1,668 share one), and the script's
trigger keys are the model's clip names: when the clip plays, its markers play the
script's sounds. By top folder: `Prop` 1,468, `Effect` 164, `Item` 29, `Creature` 7.

**Seen:** in the tools the script has the same name as its model. The archive holds no
name for either file, so this cannot be checked; the file reference above is the link
that works.

## 5. `footType` and footstep sounds (seen; one naming match proven)

**Seen:** a script inspector shows script code that switches on a `footType` value and
plays a named meta-sound for it, so a footstep is chosen from the foot type, the ground
and the armour.

**Proven:** the scripts in the archive hold compiled byte code and name tokens, no
text. None of the 1,665 scripts contains the letters `footType`. What can be checked is
the sound names: 25 of the 5,880 meta-sounds in those scripts have `foot` in the name
(`footl`, `footr`, `footlhvy`, `footrhvy`, `footsoft01`, `footfallfl`, `footfallbr`,
`folcrtfoot01`, `folcrtfoot02`, `wtrfootspsh`). `folcrtfoot..` follows the same
`crtfoot` pattern as the name in the screenshot.

Castlemist does not decode the byte code, so it cannot pick the footstep a script
would pick. It plays the sounds a clip's markers name.

## 6. One unit is one inch (seen; sizes agree)

**Seen:** a tool readout gives the same distance as 115.25 m and 4,537.54 units. That
is 39.37 units to the metre, which is the inch (1 m = 39.3701 in).

**Proven:** model sizes fit. Height of the standing model (up is -Z; the feet are at 0):

| Rig family | Models | Height in units | As inches |
|---|---:|---|---|
| `Bipedasuramale`, `Bipedasurafemale` | 3 | 49.6 to 52.7 | about 4 ft 3 in |
| `Bipedhumanfemale` (+ pedestrian) | 5 | 76.6 to 77.4 | about 6 ft 5 in |
| `Bipedhumanmale` (+ mini, pedestrian; plain clothes and light armour) | 9 | 78.3 to 80.1 | about 6 ft 7 in |
| `Bipedsylvarifemale` | 1 | 80.1 | 6 ft 8 in |
| `Bipednornfemale...` | 2 | 99.0 to 100.5 | about 8 ft 4 in |
| `Bipednornmale` (+ pedestrian) | 13 | 106.8 to 135.2 | 8 ft 11 in and up, with helmets and horns |
| `Bipedcharrmale` | 2 | 116.5 to 121.4 | about 9 ft 10 in to the horn tips |

Read as metres or centimetres these make no sense; read as inches they are heroic but
sane people. Heights include hair, helmets and horns. The character exports already
scale by 0.0254 (inches to metres).

## What this is good for

- **Name guesses.** A model whose rig is a known family can be given that family's
  folder words; `<Model>_<variant>` and `<Model>\Anim\<Model>_<set>` tell how siblings
  are named.
- **Namespace recovery.** Folder and set words are candidates for hashed names (see
  [gw2-content-namespaces](gw2-content-namespaces.md)).
- **Sound.** Use `soundScript`, then match trigger keys to clip names. Do not look for
  a script by name.
- **Rigs.** `ignore:` marks helper bones.

## Limits

- Only 9,252 of about 186,000 models have a path. Players, most creatures and all
  textures have none, so rules for `Player` rest on 4 paths.
- Segment capitals are normalised in the manifest. Real word breaks are unknown.
- Rules marked "seen" come from a few screenshots of tools from different years.
  Drive letters, user names and full private paths from them are left out on purpose.
- The probes were scratch programs and are not in the repository. The path counts
  can be redone from the index: `SELECT asset_path, model_file_id FROM manifest_models`.
