---
id: gw2-collision-manifest
type: research
title: Guild Wars 2 collision model manifest
topics:
  - archive-structures
  - binary-formats
  - asset-dependencies
confidence: high
validation: validated
provenance:
  - Castlemist struct template and indexed Gw2.dat bytes, 2026-12-16
  - Public Guild Wars 2 API English names, 2026-12-16
implementation:
  - src/format/collision_manifest.cpp
  - src/db/index_builder.cpp
  - src/db/index_db.cpp
  - tools/gw2dat_cli/main.cpp
samples:
  - fileId:198320
  - fileId:3851410
---

# Guild Wars 2 collision model manifest

The `cmaC` packfile links developer model paths and model fileIds to collision fileIds.
In the 2026-12-16 archive, the index had one packfile carrying a lowercase `main` v1
chunk. The packfile's baseId is **816197**, its zero-based MFT row is **816196**, and
fileIds **198320** and **3851410** both resolve to it. The reader found **9,252 entries**,
each with a distinct path, model fileId and collision fileId. All model references resolve
to `MODL` and all collision references resolve to `hvkC` in the index. Every scale array
in this build was empty.

## Layout and discovery

Enumerate packfiles in the index with chunk `main`, version 1. Confirm the `cmaC` PF
container in the decompressed bytes. The reader follows the template's
`fileTypes["main"]["main"]["1"]` to the root fields and the root's `files` element
type to the entry fields. It also accepts the actual template container key `cmaC`.
The type keys are template references and their hexadecimal suffixes vary across builds.

The root is `files: array_ptr<entry>`. Entries are packed and occupy 36 bytes with
64-bit pointers or 20 bytes with 32-bit pointers. The PF header's version bit 2
selects the width.

| Field | Encoding |
| --- | --- |
| `modelFileStr` | Pointer to a NUL-terminated UTF-16LE asset path |
| `modelFile` | Pointer to the model's packed ArenaNet file reference |
| `collisionFile` | Pointer to the collision file's packed ArenaNet file reference |
| `scales` | Count and pointer to contiguous little-endian floats |

An array stores a 32-bit count followed by the pointer. Each signed pointer is relative
to the address of its own field. File references use the two 16-bit words decoded by
`core::decode_fileref`. The reader bounds the chunk, pointer targets, string terminators
and array spans and caps the total rows, path bytes and scale values. A path that is not
valid UTF-16 or is longer than 1,024 units is dropped from its row alone: the row keeps
its references with an empty path, and the command line reports the count as
`droppedPaths`. A bad pointer, or a path that reaches the end of the chunk before its terminator or
that limit, still makes the whole manifest malformed. This archive has no dropped paths. See
[collision_manifest.cpp](../../src/format/collision_manifest.cpp).

## Browser and command line

A rebuild with the struct template populates `manifest_models` via the index's clue
reader. Clue revision 3 applies to this data. The browser uses a model's API name first,
then the manifest asset path, then its `~` guess. It can show the asset path while the API
request is pending, and the selected model's information panel labels the source.
The index path lookup uses the model baseId for browser rows. Collision lookup takes a
model fileId. It prefers rows that list that fileId and otherwise uses rows that list
another fileId of the same model: 7,827 of the 9,252 manifest models have a second
fileId, and the manifest lists the lowest one. Where several rows supply a path or a
nonzero link, the first by manifest baseId and row order wins for that lookup.

The first build after upgrading an index stamped with clue revision 1 or 2 re-reads
every model and map as well as the manifest: 201,455 entries, about 140 s with a debug
build and 8 threads. Until the shipped index is rebuilt, the browser shows no asset
paths. See
[index_db.h](../../include/castlemist/db/index_db.h) and
[mft_listview.cpp](../../src/ui/mft_listview.cpp).

Opening the manifest in the browser shows it as a table: asset path, model, type and
collision, searched and sorted in place. A file id opens that entry. The table uses the
same reader as the command below. See
[shell_tables.cpp](../../src/ui/shell_tables.cpp).

```powershell
gw2dat_cli collision-manifest --dat Gw2.dat --index gw2_index.db --template gw2_packfile.json
```

The command reads a matching index and dumps JSON to standard output. Each manifest
reports `fileId`, all aliases in `fileIds`, `baseId`, `mftIndex` and `entryCount`.
Each manifest also reports `droppedPaths`. Each row reports `modelFileId`,
`collisionFileId`, `path` and `scales`. Indexes built
before clue revision 3 can still locate the raw manifest for this command.

## API name overlap

For this archive, 785 manifest models had content-map references that the browser
could send to a public API endpoint. Querying the English names on 2026-12-16 yielded
a name for **370 model rows**, using the browser's fileId alias and content-reference
order. **16 of 370** first API names matched the path basename after dropping the
extension, folding case and removing non-alphanumeric characters. The count was also
16 when checking any API name for a model. For example, `Improvisedlongbow.amdl2`
matches “Improvised Longbow.” `Axebandit.amdl2` yields “Bandit Cleaver,” a different
string for the same asset. The measurement covers names available through the public
API and this archive's content map. The owner's local name cache was outside this
measurement. See [the browser's API name lookup](../../src/ui/content_names.cpp) and
[the public skin endpoint](https://api.guildwars2.com/v2/skins).

## Sample paths

| Model fileId | Collision fileId | Asset path |
| --- | --- | --- |
| 2586563 | 2586537 | `Cinema\Cinematics\Expansion03\Expac3_080_theonlyone\Animations\Expac3_080_theonlyone_da_hee.amdl2` |
| 2586609 | 2586567 | `Cinema\Cinematics\Expansion03\Expac3_080_theonlyone\Animations\Expac3_080_theonlyone_part01_soowon.amdl2` |
| 3762079 | 3762077 | `Creature\8bitfish\8bitcavefish_yellow\8bitcavefish_yellow.amdl2` |
| 3705521 | 3744242 | `Creature\Animal\Crab\Crab.amdl2` |
| 1820437 | 1997215 | `Creature\Balthazar\Balthazargiant\Anim\Balthazargiant_aureneenergy.amdl2` |
| 2586679 | 2586731 | `Creature\Bipedasurafemale\Npcankka\Npcankka.amdl2` |
| 3592196 | 3592190 | `Creature\Bipedcharrmale\Prrytlock_1\Prrytlock.amdl2` |
| 1891814 | 2139630 | `Creature\Dragon\Brandedwyvern\Brandedwyvern.amdl2` |
| 1821425 | 3121227 | `Effect\Event\Expansion02\Desertriver\Dopplegangerbubble.amdl2` |
| 1946745 | 1946737 | `Effect\Event\Livingworld\Season4\Ep2\Common\Inquestcubeexplosion.amdl2` |
| 241768 | 242419 | `Effect\Prop\Fire\Flamebreathfx.amdl2` |
| 62516 | 1633880 | `Item\Bundle\Twohand\Valley\Stoneblock.amdl2` |
| 3429210 | 3429200 | `Item\Mtx\Weapon\Mysticalanimal\Dagger\Daggermysticalanimal.amdl2` |
| 3710879 | 3710877 | `Prop\Architecture\Homestead\Magic\Column\Homesteadmagiccolumncorner_30x480x30.amdl2` |
| 76685 | 107745 | `Prop\Architecture\Regrown\Charrstructure\Charrgiantgeargate.amdl2` |
| 91409 | 2602698 | `Prop\Architecture\Valley\Divinitystands\Breadbasket2.amdl2` |
| 1823080 | 1823072 | `Prop\Effect\Eventkormirstormfx.amdl2` |
| 905459 | 905607 | `Prop\Setdressing\Arid\Pactelevator\Pactelevatortop.amdl2` |
| 2248115 | 2248094 | `Prop\Setdressing\Livingworld\S5e2\Icehole\Iceholegadget.amdl2` |
| 1228155 | 1228149 | `Prop\Setdressing\Wvw\Wvwlever.amdl2` |

## Follow-up

Investigate how per-model Havok collision shapes align with rendered models and how
a populated scale array affects that alignment before using the lookup in VRChat
exports or world collision.
