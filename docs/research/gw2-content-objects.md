---
id: gw2-content-objects
type: research
title: GW2 content object names
topics:
  - archive-structures
  - binary-formats
confidence: high
validation: validated
provenance:
  - Retail Gw2.dat, all 32 cntc packs, 36,743 namespace rows (2026-12-22)
  - Public GW2 API v2 names with ids, 107,338 rows (keyless, 2026-12-22)
  - Hash search over pack strings, proven folder names, API names and numbered names
implementation:
  - src/format/content_objects.cpp
  - src/format/content_object_store.cpp
  - src/format/content_object_table.cpp
  - tools/object_names/recover.py
  - tools/object_names/search.cpp
  - tools/object_names/fetch_api_names.py
  - tools/gw2dat_cli/main.cpp
samples:
  - fileId:1282830
---

# GW2 content object names

A content object is a leaf of the content tree: an item, a skill, a map, a spawn. ArenaNet's
tools show it as "Type Name" inside a dotted folder path. The folders are the namespaces of
[GW2 content namespace names](gw2-content-namespaces.md). This note is about the objects.

## Where an object's name is stored

The type table (array 0 of the root pack) gives each type a `nameOffset`. At that offset the
object holds a pointer (a local fixup, array 4) to a slot. The slot is marked by the pack's
string fixups (array 7) and holds an index into the string table (array 9). The string is
`<folder code>.<object code>`, for example `gFof3.dO9Px`.

| Objects in the 32 packs | Count |
|---|---:|
| All objects, 324 types | 990,226 |
| Type has no name field (21 types) | 233,807 |
| Name field present, name is null | 145,056 |
| **Stored name** (303 types) | **611,363** |
| Distinct folder + code pairs | 611,292 |
| Distinct object codes | 522,274 |
| Folders that hold a named object | 30,561 |
| Named objects in a folder whose name is proven | 138,671 |

The first half of every stored name is the code of the object's own namespace row.

**The slot is often not inside the object.** For 99,928 of the 611,363 names the slot lies
after another object, in that object's byte range: type 106 keeps its name after its type-257
child (42,671 times), types 174 and 140 after their 176, 175 and 141 children. A reader that
searches an object's own bytes for a slug gives those names to the wrong object.
`read_content_objects()` follows the pointer.

### One reader

The readers in `content_store.cpp`, `content_map.cpp`, `cntc_pack.cpp` and
`tools/namespace_names/read_packs.py` used to search the object's bytes. They now all take the
name from `read_content_objects()` (Python: `pack_objects()` in `read_packs.py`, the same
rule). What the old rule got wrong, measured on the same archive:

| | Objects |
|---|---|
| Same name under both rules | 578,488 |
| Had no name, has its own now (the slot lies after a part) | 99,928 |
| Got another object's name by another route | 2 |
| Parts that showed their top object's name as if it were their own | 99,928 |

**Parts.** An index row's last field is the row of the top object the object is a part of
(0xFFFFFFFF for a top object). 378,328 objects are parts. An object with no name of its own
is a part (all but 535 are): `content_code_name()` gives it the name of its top object and
says so (`from_root`). The browser shows "part of <code>"; a file that only a part uses still
gets the top object's folder.

| Where the code name comes from | Objects | Of them with files |
|---|---|---|
| The object's own name field | 611,363 | 299,426 |
| Top object's name: the type has no name field | 233,272 | 4 |
| Top object's name: the name is null | 145,056 | 42,730 |
| No name at all (type without a name field, no top object) | 535 | 14 |

**Without the type table.** Code that holds one pack and not the root pack (the pack
preview, `cntc::parse_pack`) uses `read_content_objects_untyped()`: every type with a name
keeps it 24 bytes in, and a local fixup (array 4) marks the field. It finds the same name as
the type table for all 990,226 objects; a test checks this on the real archive. The content
map reads the root pack's tables first and uses the type table for every pack (the untyped
rule only when the root pack is not among the packs it is given).

**Effect on files.** The content map names 89,866 files (87,586 before): 2,280 gain a
folder, none lose one, 430 move to another folder and 208 keep the folder with another
object code. Most are map files: `Gw2.Common.Map` objects keep their name after a part.
5,886 skill effects (type 183) had no code name in the skill-effect export and have one now.

## The hash rule

The object code is the same hash as a folder's code (SHA-256 of the UTF-16LE text, folded
and cut to five base64 characters, 30 bits), but over the **bare name**: no folder in front
and no type word.

Proof on names known from another source, the public API, matched by id:

| API | Object | Stored code | Hash of the API name |
|---|---|---|---|
| title 11 "Master Crafter" | type 73, data id 11 | `HErqQ` | `HErqQ` |
| mini 293 "Mini Chickenado" | type 48, data id 293 | `iI4XA` | `iI4XA` |

62 objects match the API name of their own data id, out of 2.2 million id pairs compared.
Chance would give 0.002. Also: all 9 profession names hit one object each in
`Gw2.Common.Profession.<name>`, all 5 race names hit type 192, and 30 of the 58 type-60
objects in `Gw2.Common.Region` match region words such as `Alpine`, `Jade` and `Regrown`,
which are also proven `Gw2.World.Tyria.<region>` folders. An earlier run hashed the same kind of words
as `<folder>.<word>` and got 4 hits against 1.9 expected by chance.

The names in ArenaNet's tool screenshots ("Spawn X06 Ch01B Voyage Prep Crew" and the others) cannot be
checked: their folder `...X06 Story.Ch01B.Spawns` is not in the client's data. Spawns,
locations and scripts stay on the server. "EnvZone Halloween" fits the rule: `Halloween`
is the code of a type-60 object in `Gw2.Common.Region`.

## What was recovered

29,614 names, on 29,616 of the 611,363 named objects (4.8%).

| Rule | Names | Expected chance matches |
|---|---:|---:|
| `id`: the API name of the object's own data id or uid | 62 | 0.002 |
| `path`: a segment of the object's own proven folder path, or two joined | 19 | 0.003 |
| `cluster`: two or more words of one list match in one small folder | 375 | 0.39 |
| `frequent`: a pack string matches a code that ten or more folders carry | 19 | 0.02 |
| `series`: three or more numbered names of one base in one folder | 29,133 | 0.29 |
| `series+`: a numbered name of a proven base, same type, small type | 6 | 0.06 |
| **All** | **29,614** | **0.77** |

How the chance numbers are made. The hash is 30 bits wide. There are 611,292 targets
(folder + code pairs), so one tried name hits some object once in 1,756 tries.

- 190,172 plain words were tried (1,255 proven folder words and screenshot words, 14,853
  with the pack strings, 85,422 with the API names, the rest are their spellings), and
  863 million numbered names (each word with `""`, `" "`, `_`, `-` and a number 0 to 999,
  also zero-padded). One match of a plain word is expected 108 times by chance, so a single
  match is never accepted.
- `cluster` takes a folder only when the word list is expected to hit it at most 0.02 times
  (list size x folder's codes / 2^30) and two words hit it. The 0.39 is the sum over the
  accepted folders plus the chance of two false hits in a folder with no real one.
- `series` needs three members, so three chance hits of one base in one folder:
  the sum over folders of (1,110 x codes / 2^30)^3 / 6, times bases and separators.
  Once a series is accepted, its other numbers are accepted too, so a number far from the
  rest (more than 100 away from the next one) is left out: it is as likely to be chance.
  `Jungle Roots 111`, beside 0 to 3, was one.
- 358 single matches are left as guesses and are not shipped.

28,826 of the names are default names of two navigation types:
`NavigationLinkDef`, `NavigationLinkDef 02` ... (type 306, all 17,213 objects) and
`NavigationNodeDef` ... (type 307, 11,613 of 11,813). The second object is `02`; numbers
are padded to two digits. About 790 names are real words: regions, creature families,
professions, weapon types, hints, emotes, some minis, titles and items, and numbered audio
names such as `Cave 03`, `Torch 12`, `Campfire 02`.

| Type | Label | Objects | Stored names | Proven |
|---:|---|---:|---:|---:|
| 306 | (NavigationLinkDef) | 17,213 | 17,213 | 17,213 |
| 307 | (NavigationNodeDef) | 11,813 | 11,813 | 11,613 |
| 108 | | 44,029 | 44,029 | 216 |
| 106 | | 42,671 | 42,671 | 140 |
| 67 | | 23,692 | 23,692 | 48 |
| 35 | Item | 110,383 | 110,383 | 41 |
| 60 | (region) | 58 | 58 | 30 |
| 192 | (family) | 228 | 228 | 27 |
| 375 | | 179 | 179 | 26 |
| 277 | | 1,896 | 1,896 | 25 |
| 334 | | 128 | 128 | 25 |
| 48 | Minipet | 1,043 | 1,043 | 22 |
| 73 | (title) | 658 | 658 | 22 |
| 140 | | 15,510 | 15,510 | 19 |
| 64 | Skill | 81,362 | 81,362 | 14 |
| 65 | | 7,770 | 7,770 | 13 |
| 77 | | 2,425 | 2,425 | 12 |
| 137 | | 10 | 10 | 10 |
| 293 | | 3,733 | 3,733 | 10 |
| 315 | (profession) | 9 | 9 | 9 |
| 54 | | 54 | 54 | 9 |
| 29 | | 1,028 | 1,028 | 9 |
| 160 | | 7,124 | 7,124 | 9 |
| 45 | Map | 1,560 | 1,560 | 6 |
| 183 | | 46,623 | 46,623 | 0 |
| 174 | | 29,529 | 29,529 | 4 |
| 53 | | 24,737 | 24,737 | 1 |
| 12 | Crafting Recipe | 15,625 | 15,625 | 0 |
| 66 | Skin | 14,279 | 14,279 | 0 |
| 0 | Achievement | 10,112 | 10,112 | 0 |
| other 273 types with names | | 138,558 | 95,882 | 44 |

Labels in brackets are read off the recovered names, not from the client.
`gw2dat_cli content --objects` prints the whole table (the `types` array).

## What stays unknown

- 581,746 stored names (95.2%). Most are working names that no public list holds, such as
  "X06 Ch01B Voyage Prep Crew". The API's display names are rarely the working names: 62
  of 107,338 matched.
- The 378,863 objects that store no name. 145,056 have a uid and are shown as `#uid`.
  233,807 have neither (types 141, 175, 176, 257 and others: parts of a parent object) and
  get an empty name: show them by type only.
- The game's text files (strs) were not used. They hold the same display names the API has.
- The 193 credits objects (type 173). 148 of them match people's names from the pack
  strings. They are left out of the table on purpose: it would be a list of people.
- Type labels. Only 13 of the 324 types have a label in the program (`known_content_type_name`,
  the one table for the program and the command line; the rest read "Type 106").

## The shipped table

`src/format/content_object_table.cpp` is written by `recover.py`. It is 16 KB:

```text
@gFof3              the folder whose namespace row has this code
Halloween           a name
Cave <TAB>2<TAB>1-8,12   a numbered run: "Cave 01" ... "Cave 08", "Cave 12"
```

Runs keep it small: the 29,614 names would be about 650 KB as plain lines. A name is only a
claim. At load each name is hashed, and it is filed under its folder's code and its own
hash, which is what an object stores. So a name can only ever label an object whose stored
code is its hash. A table with a bad line is refused whole.

## The lookup

`castlemist::cschema` (format layer, no UI types):

```cpp
const auto metadata = parse_content_metadata(root_pack);            // types and namespaces
const auto objects = read_content_objects(pack, *metadata->type_infos, *metadata->namespaces);
const ContentObjectIndex index(*metadata->namespaces);              // once
const ContentObjectLabel label = index.label((*objects)[i]);
// label.type, label.folder ("Gw2.Common.Region"; an unproven segment is "~" + its code),
// label.folder_proven, label.name ("Halloween", or "~dO9Px", or "#34"), label.name_proven
```

Measured on the real archive, Debug build: all 32 packs decompressed and their 990,226
objects read in 2.7 s, the index built in 0.2 s, every object labelled and filtered in 1.0 s.
Nothing is cached and the content map cache is not touched.

**The store.** `load_content_objects` (`content_object_store.h`) reads every pack once into a
`ContentObjectStore`: folders with their folders and objects in display order, parts under
their top object, the files each object uses and the way back from a file, and one lower-case
text of all names to search in. An object's lasting id is its pack's file id and its offset
(`1282831:0x300748`); no two objects share one. `walk_content_packs` is the one loop over the
packs. The program's object tree (`shell_content_tree.h`) filters the store.

Measured on the real archive, Debug build: the store is read in 4.7 s and holds about 59 MB
(990,226 objects, 378,328 of them parts, 36,743 folders, 465,666 uses of a file). A filter by
type, name or both takes 10 to 40 ms.

## Commands

```powershell
gw2dat_cli content --dat $env:GW2_TEST_DAT --objects --type 60 --proven
gw2dat_cli content --dat $env:GW2_TEST_DAT --objects --folder Gw2.Common.Family --name bear
gw2dat_cli content --dat $env:GW2_TEST_DAT --objects --guess-names --limit 0
```

`--guess-names` tries the CLI's candidate words (the same sources as `--verify-names`) on
objects without a proven name. A hit gets `"name_guess": true` and stays
`"name_proven": false`. `name_guesses.expected_incidental_matches` is words x targets / 2^30:
18.7 for the default 32,768 words, which guess 135 names.

To make the table again:

```powershell
gw2dat_cli cntc-dump --dat $env:GW2_TEST_DAT --index gw2_index.db --out-dir packs
python -I tools/object_names/fetch_api_names.py --cache api
g++ -O2 -static -std=c++20 -Iinclude tools/object_names/search.cpp src/format/content_names.cpp `
  src/format/content_namespace_table.cpp src/core/sha256.cpp -o obj_search.exe
python -I tools/object_names/recover.py --packs packs --search obj_search.exe --out run `
  --api api/api-names.tsv --trusted tools/namespace_names/words/devtools-yt2.txt `
  --table src/format/content_object_table.cpp
```

The packs, the API answers and the run folder are game data: keep them out of the
repository. The run takes about 90 seconds; the API fetch is about 600 requests.
