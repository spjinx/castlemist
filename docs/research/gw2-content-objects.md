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
  - Word model over the open game texts, model labels and proven names (2026-12-29)
  - Client assertions and variable names in Gw2-64.exe, parameter labels in the packs (2026-12-29)
  - Links, lists and open texts of all 990,226 objects, for the kinds that had no name (2026-12-30)
implementation:
  - src/format/content_objects.cpp
  - src/format/content_object_store.cpp
  - src/format/content_object_table.cpp
  - src/format/content_type_names.cpp
  - src/format/content_fields.cpp
  - tools/object_names/recover.py
  - tools/object_names/search.cpp
  - tools/object_names/grow.py
  - tools/object_names/grammar.cpp
  - tools/object_names/families.cpp
  - tools/object_names/read_words.cpp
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

42,703 names, on 42,708 of the 611,363 named objects (7.0%). Without the two navigation types,
whose names are all alike, that is 13,791 objects; it was 790.

| Search | Names | Wrong names to expect |
|---|---:|---:|
| Word lists (`recover.py`, the first section below) | 29,614 | 0.77 |
| Word model (`grow.py objects`, checked by `check`) | 8,043 | 1.3 |
| Names in sets (`grow.py sets`, `sets-deep`) | 5,046 | under 1 (no set of decoys was found) |

### Word lists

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

### Word model

A working name follows a pattern of its folder and type: `Skin <set> <weapon>`, `Eye Charr
<colour>`, `MONSTER ONLY <creature> <weapon>`, `Progress Achievement Slayer <creature>`. The API
has only the display name, so a list of display names hits next to nothing.

- `grammar.cpp` learns which word follows which, from the proven names of the same folder, its
  parents, the type and all types, then from general text: 209,023 open game texts, the pack
  strings, API names, model labels, asset paths. It makes every name with a probability of at
  least 1e-6 for a folder, the likeliest first: 8.7 thousand million names a round.
- An object is also asked for names made of its own words: its display name, and the names of
  the objects it points at or that point at it. This cracked the first patterns.
- A name with probability P that fits a code is P x 2^30 times likelier to be right than chance.
  The share of a folder's objects such names reach comes from all its hits together, so one hit
  among 400 objects counts for nothing. A name is taken at 999 to 1.
- The wrong names are counted, not only worked out: each code is also searched with 8 fixed bit
  patterns laid over it. No object has those codes, so every one that would be taken is a wrong
  name. That gives 1.3 for the whole set in the last run; the model's own sum says 0.3.
- `check` takes out a tenth of the names at a time and asks for them again. A name the rest no
  longer supports is dropped (302 times in three checks; most looked right).
- Rounds feed each other: new names teach the next round, new folder names give new places.
  The last round added 85 objects and 4 folders, so more rounds of the same bring little.

**Sets.** `families.cpp` tries one base with many endings (numbers, weapons, armour parts,
races, colours). Three members must lie close together in one folder and type.

100 random new names were read next to their folder, type, game text and tied objects. All
fit; about 15 of them have no text or tie of their own, only their folder and siblings.

| Type | Label | Stored names | Before | Now |
|---:|---|---:|---:|---:|
| 306 | (NavigationLinkDef) | 17,213 | 17,213 | 17,213 |
| 307 | (NavigationNodeDef) | 11,813 | 11,613 | 11,704 |
| 35 | Item | 110,383 | 41 | 3,256 |
| 66 | Skin | 14,279 | 0 | 1,482 |
| 64 | Skill | 81,362 | 14 | 1,136 |
| 9 | (colour) | 1,493 | 0 | 1,090 |
| 106 | (sound place) | 42,671 | 140 | 699 |
| 65 | (skill set) | 7,770 | 13 | 662 |
| 277 | (map floor part) | 1,896 | 24 | 377 |
| 67 | (creature) | 23,692 | 48 | 370 |
| 108 | (effect place) | 44,029 | 216 | 355 |
| 53 | (progress) | 24,737 | 1 | 300 |
| 45 | Map | 1,560 | 6 | 289 |
| 0 | Achievement | 10,112 | 0 | 266 |
| 276 | (map floor) | 367 | 4 | 194 |
| 48 | Minipet | 1,043 | 22 | 187 |
| 76 | (training point) | 958 | 0 | 160 |
| 353 | (reward track) | 529 | 0 | 142 |
| 414 | | 3,524 | 0 | 142 |
| 257 | | 527 | 0 | 135 |
| 183 | (effect) | 46,623 | 0 | 133 |
| 77 | (trait) | 2,425 | 12 | 127 |
| 29 | (hint) | 1,028 | 9 | 117 |
| 293 | | 3,733 | 10 | 116 |
| 73 | (title) | 658 | 22 | 103 |
| 192 | (family) | 228 | 27 | 102 |
| other types | | 156,710 | 181 | 1,851 |
| **All** | | **611,363** | **29,616** | **42,708** |

Labels in brackets are read off the recovered names, not from the client.
`gw2dat_cli content --objects` prints the whole table (the `types` array).

## What stays unknown

- 568,655 stored names (93.0%). Most are working names with words no source holds. Some big
  folders gave no pattern at all: weapons (`Gw2.Common.Item.Weapon`), core armour, crafting
  recipes. 230 likely words in every mix of three or four hit them no more than chance.
- The 378,863 objects that store no name. 145,056 have a uid and are shown as `#uid`.
  233,807 have neither (types 141, 175, 176, 257 and others: parts of a parent object) and
  get an empty name: show them by type only.
- 720,121 game texts are locked and were not used beyond the keys at hand; 209,023 are open.
- The 193 credits objects (type 173). 148 of them match people's names from the pack
  strings. They are left out of the table on purpose: it would be a list of people.
- 83 of the 324 types (2,133 objects). They have no name in the program and read "Type 417".
  What we think they are: [kinds without a proven name](#kinds-without-a-proven-name).

## What the types are

The type table has 486 rows. Rows 433 to 484 are plain values (a number, a time, a text), never
objects. 324 types have objects. 241 of them have a name in the program, with 988,093 of the
990,226 objects (first list: 65 types, 347,467 objects). `content_type_names.cpp` is the
one list, for the viewers, the object tree and `gw2dat_cli`.

A name is **proven** when one of these holds:

- The client names the type itself, in an assertion (`content->type == CONTENT_TYPE_...`).
- The web API lists the same objects: the ids or GUIDs match, and values agree.
- A skill, item or progress parameter with that label points to this type every time, 20 times or
  more ("Creature", "Sector", "DataTag"), or the label is the type's own name (`InstrumentDef`).
- Two findings that do not depend on each other agree: a client variable, a label, the objects'
  own texts or proven names, their folder, or a link every object of the type has.

Anything less is our best reading. The program marks it "(?)", `gw2dat_cli` prints
`"type_name_proven": false`.

| Type | Name | Objects | Proven | How it was checked |
|---:|---|---:|:---:|---|
| 141 | Chatter Line | 181,723 | yes | 181,723 of 181,723 are parts of a 140 and hold one text |
| 35 | Item | 110,383 | yes | the client says so in an assertion; parameter label, 8,751 uses |
| 64 | Skill | 81,362 | yes | parameter label, 10,776 uses; ids and values equal the web API's |
| 175 | Dialog Player Speaker | 51,659 | yes | every one is a part of a 174 and points to a 140 |
| 183 | Effect | 46,623 | yes | the client says so in an assertion; parameter label, 6,347 uses |
| 108 | Prop Sound | 44,029 | yes | 44,029 of 44,029 hold a sound script (+40); the map-sounds work |
| 257 | Location | 43,203 | yes | parameter label, 6 uses; the client reads it into a variable of this name |
| 106 | Ambient Sound | 42,671 | yes | the client reads it into a variable of this name |
| 176 | Dialog Speaker | 42,065 | yes | parameter label, 25 uses; every one is a part of a 174 and points to a 140; has the speaker's name |
| 317 | Progress Step | 34,597 | yes | every one is a part of a 53 (Progress) |
| 174 | Dialog | 29,529 | yes | parameter label, 44 uses; the client reads it into a variable of this name |
| 53 | Progress | 24,737 | yes | parameter label, 2,830 uses; the client reads it into a variable of this name |
| 67 | Creature | 23,692 | yes | parameter label, 292 uses |
| 306 | Navigation Link | 17,213 | yes | the objects' names are proven by hash (NavigationLinkDef) |
| 12 | Crafting Recipe | 15,625 | yes | parameter label, 99 uses; ids and values equal the web API's |
| 140 | Chatter | 15,510 | yes | every dialog speaker points here; it holds the list of 141 |
| 66 | Skin | 14,279 | yes | the client says so in an assertion; parameter label, 4,200 uses; ids and values equal the web API's |
| 307 | Navigation Node | 11,813 | yes | the client reads it into a variable of this name |
| 0 | Achievement | 10,112 | yes | ids and values equal the web API's |
| 107 | Effect Sound | 8,315 | yes | every effect of the sound kinds points here (+120) |
| 343 | Quest Goal | 8,098 | yes | 341 holds the list; quest texts |
| 65 | Skill Bar | 7,770 | yes | the client's skill bar lists; skills point here. How a choice is made: [content rules](gw2-content-rules.md) |
| 160 | Data Tag | 7,124 | yes | parameter label, 621 uses |
| 240 | Container Contents | 5,799 | yes | containers point here |
| 199 | Gadget | 4,324 | yes | parameter label, 520 uses |
| 52 | Point of Interest | 4,244 | yes | the web API's points of interest |
| 288 | Point Marker | 3,839 | yes | the map markers, checked with the web API (gw2-map-markers.md) |
| 265 | Map Audio | 3,777 | no | a map points here and it points to a 204 |
| 293 | Map Marker | 3,733 | yes | the client says so in an assertion; parameter label, 67 uses |
| 414 | Transformation | 3,524 | yes | parameter label, 499 uses; the client reads it into a variable of this name |
| 200 | Gem Store Item | 3,162 | yes | 3,162 of 3,162 point to an item, with the shop's text |
| 77 | Trait | 2,425 | yes | ids and values equal the web API's |
| 278 | Point on a Floor | 2,335 | yes | the map markers, checked with the web API (gw2-map-markers.md) |
| 203 | Gem Store Package Part | 2,325 | yes | every one is a part of a 202 |
| 63 | Map Area | 2,208 | yes | parameter label, 1,232 uses |
| 420 | Voice Role | 2,111 | no | a chatter points here; race and sex numbers |
| 286 | Map Page Picture | 2,092 | no | the inside of a building seen from above; all 2,092 match an area of a map file ([gw2-engine-world-map.md](gw2-engine-world-map.md)) |
| 235 | Intelligence | 2,058 | yes | parameter label, 28 uses |
| 279 | Area on a Floor | 2,049 | yes | the map markers, checked with the web API (gw2-map-markers.md) |
| 406 | Time Span | 1,967 | yes | parameter label, 5 uses |
| 277 | Map on a Floor | 1,896 | yes | the map markers, checked with the web API (gw2-map-markers.md) |
| 289 | Area Outline | 1,889 | yes | the map markers, checked with the web API (gw2-map-markers.md) |
| 102 | Message | 1,881 | yes | parameter label, 2 uses |
| 283 | Map Page | 1,852 | yes | the map markers, checked with the web API (gw2-map-markers.md) |
| 236 | Intelligence Skills | 1,779 | no | 235 points here |
| 37 | Item Stats | 1,719 | yes | ids and values equal the web API's |
| 27 | Guild Upgrade | 1,621 | yes | parameter label, 14 uses; ids and values equal the web API's |
| 45 | Map | 1,560 | yes | parameter label, 665 uses; ids and values equal the web API's |
| 350 | Reward | 1,539 | yes | the client says so in an assertion |
| 9 | Color | 1,493 | yes | ids and values equal the web API's |
| 341 | Quest Step | 1,492 | yes | every one is a part of a 57 and points to a map; the texts are locked |
| 7 | Cinematic | 1,490 | yes | the client reads it into a variable of this name |
| 390 | Summoned Creature | 1,483 | yes | parameter label, 422 uses |
| 19 | Emote | 1,354 | yes | the texts are what the game says for an emote. Its clip's name at +0x38, its effects at +0x40: [gw2-engine-character-effects.md](gw2-engine-character-effects.md) |
| 256 | Animation | 1,352 | yes | 1,352 of 1,352 are one model with one animation |
| 30 | Homestead Decoration | 1,310 | yes | ids and values equal the web API's |
| 34 | Instance Entry | 1,254 | yes | each points to a map; the texts ask which version to enter |
| 41 | Limited Cinematic | 1,238 | no | the client reads it into a variable of this name |
| 43 | Mail | 1,205 | yes | parameter label, 24 uses |
| 378 | Skin Group | 1,201 | no | a list of 2 to 9 skins |
| 133 | Buff List | 1,069 | yes | parameter label, 240 uses |
| 150 | Configuration | 1,068 | yes | the client says so in an assertion |
| 131 | Book | 1,047 | yes | parameter label, 14 uses |
| 48 | Minipet | 1,043 | yes | the client says so in an assertion; parameter label, 358 uses; ids and values equal the web API's |
| 29 | Hint | 1,028 | yes | parameter label, 23 uses |
| 76 | Mastery Point | 958 | yes | the client reads it into a variable of this name |
| 302 | Mount Skin | 869 | yes | the client says so in an assertion; ids and values equal the web API's |
| 259 | Lurk | 860 | yes | creatures point here (+176, +184) |
| 169 | Creature Decision List | 845 | yes | every one of the 2,058 intelligences links to one (+40) and it holds only 170. Our word ([gw2-creature-skills.md](gw2-creature-skills.md)) |
| 170 | Creature Decision | 845 | yes | only 169 links here; its labels say what the creature does ("Run home", "Do not abort orders") |
| 132 | Break Bar | 837 | yes | parameter label, 17 uses |
| 407 | Repeating Time | 800 | yes | time spans point here; "lasts" is never longer than "repeats every" (800 of 800) |
| 267 | Map Cinematic | 778 | yes | parameter label, 2 uses; the client reads it into a variable of this name |
| 171 | Intelligence Skill Rule | 774 | no | links from 235 and 236 |
| 57 | Quest | 767 | yes | parameter label, 561 uses; the client reads it into a variable of this name; ids and values equal the web API's |
| 139 | Character Template | 764 | no | shape of the object only |
| 158 | Content Function | 758 | yes | small programs for mounts ([gw2-content-rules.md](gw2-content-rules.md) §1) |
| 97 | Affinity | 720 | yes | creatures and teams point here for friend or foe |
| 401 | Team | 690 | yes | parameter label, 51 uses; the client reads it into a variable of this name |
| 202 | Gem Store Package | 669 | yes | the client reads it into a variable of this name |
| 73 | Title | 658 | yes | ids and values equal the web API's |
| 419 | Vendor | 535 | yes | each has a merchant's title and a currency or item |
| 353 | Reward Track | 529 | yes | the client says so in an assertion |
| 298 | Mount | 509 | yes | parameter label, 332 uses; the client reads it into a variable of this name |
| 1 | Achievement Category | 498 | yes | ids and values equal the web API's |
| 272 | Map Layer Effect | 496 | yes | shows, hides or plays the layer of a map; 492 hold the layer's Data Tag ([content rules](gw2-content-rules.md) §8) |
| 72 | Renown Heart | 466 | yes | the client reads it into a variable of this name |
| 13 | Cross-Product Objective | 430 | yes | parameter label, 371 uses |
| 62 | Wizard's Vault Objective | 405 | yes | the client reads it into a variable of this name; ids and values equal the web API's |
| 287 | Heart Marker | 404 | yes | the map markers, checked with the web API (gw2-map-markers.md) |
| 410 | Novelty | 389 | yes | the client reads it into a variable of this name; ids and values equal the web API's |
| 101 | Animation Blend Tree | 378 | no | the client reads it into a variable of this name |
| 143 | Visibility Channel | 369 | yes | parameter label, 53 uses |
| 276 | Region on a Floor | 367 | yes | the map markers, checked with the web API (gw2-map-markers.md) |
| 282 | Region Page | 359 | yes | the map markers, checked with the web API (gw2-map-markers.md) |
| 290 | Hero Point Marker | 343 | yes | the map markers, checked with the web API (gw2-map-markers.md) |
| 303 | Movement Modifiers | 324 | yes | parameter label, 43 uses; the client reads it into a variable of this name |
| 292 | Mastery Point Marker | 307 | yes | the map markers, checked with the web API (gw2-map-markers.md) |
| 238 | Item Upgrade Bonuses | 299 | yes | item upgrades point here; list of skills with texts |
| 244 | Leaderboard | 287 | no | folder and texts |
| 24 | Guild Mission Goal | 286 | yes | the texts are the goals ("Earn 300 Personal Score"); each points to a map |
| 373 | Home World | 258 | yes | ids and values equal the web API's |
| 33 | Key Binding | 241 | no | folder only |
| 109 | Army | 241 | no | folder only |
| 192 | Creature Family | 228 | yes | parameter label, 385 uses |
| 40 | Legendary Armory Item | 206 | yes | ids and values equal the web API's |
| 17 | Dungeon Rewards | 203 | yes | parameter label, 255 uses |
| 411 | Mastery Level | 201 | yes | parameter label, 59 uses |
| 246 | Leaderboard Rules | 197 | yes | all 287 leaderboards link here (+48); times of the board (Daily, Lifetime) and which medal at which place |
| 377 | Skill Fact | 194 | yes | 174 of 194 hold the word a tooltip line starts with (Radius, Pierces) |
| 173 | Credits Entry | 193 | yes | a list of people: names are not used here |
| 275 | World Map Floor | 185 | yes | the map markers, checked with the web API (gw2-map-markers.md) |
| 281 | World Map Page | 185 | yes | the map markers, checked with the web API (gw2-map-markers.md) |
| 375 | Skill Category | 179 | yes | parameter label, 79 uses |
| 68 | Story | 174 | yes | ids and values equal the web API's |
| 273 | Map Layer Switch | 159 | yes | a list of 272, one of them is on (same place) |
| 23 | Glider | 155 | yes | the client says so in an assertion; ids and values equal the web API's |
| 51 | Outfit | 139 | yes | the client says so in an assertion; ids and values equal the web API's |
| 336 | PvP Stat | 138 | yes | parameter label, 2 uses |
| 387 | Creature Strength | 136 | yes | all 23,692 creatures link here (+72). See [below](#how-strong-a-creature-is) |
| 291 | Quest Marker | 134 | no | the map markers, checked with the web API (gw2-map-markers.md) |
| 82 | WvW Objective | 131 | yes | the client reads it into a variable of this name |
| 334 | PvP Spectator Camera | 128 | no | folder and shape |
| 3 | Achievement Point Reward | 121 | yes | ids and values equal the web API's |
| 179 | Special Event | 118 | yes | the texts are the steps of the "Return to" events |
| 204 | Global Audio | 112 | yes | 112 of 112 are one sound script |
| 85 | WvW Rank | 105 | yes | the client says so in an assertion; ids and values equal the web API's |
| 180 | Camera | 95 | yes | parameter label, 4 uses; the client reads it into a variable of this name |
| 367 | PvP Season | 88 | yes | parameter label, 120 uses; the client reads it into a variable of this name; ids and values equal the web API's |
| 14 | Currency | 84 | yes | ids and values equal the web API's |
| 386 | Specialization | 81 | yes | the client reads it into a variable of this name; ids and values equal the web API's |
| 147 | Color Palette | 78 | yes | the color palettes, long known |
| 178 | Special Event List | 76 | no | a list of 179 |
| 10 | Ranger Pet | 74 | yes | the client reads it into a variable of this name; ids and values equal the web API's |
| 201 | Gem Store Story Episode | 74 | yes | 74 of 74 point to a story; packages have it as a part ([gw2-gem-store.md](gw2-gem-store.md)) |
| 242 | Item Stats Choice | 74 | yes | 5,879 items link here; all 74 hold only Item Stats: the stats you may pick |
| 55 | Finisher | 71 | yes | parameter label, 106 uses; ids and values equal the web API's |
| 164 | Counter | 70 | yes | parameter label, 8 uses |
| 413 | Trait Unlock | 65 | no | the texts say what to do to open a trait |
| 136 | Camera Settings | 64 | yes | shortest and longest distance, view angle ([gw2-engine-cameras.md](gw2-engine-cameras.md) §2.9) |
| 305 | Movement Settings | 64 | no | the client reads it into a variable of this name |
| 105 | Combo | 63 | no | the client reads it into a variable of this name |
| 155 | Word in a List | 63 | yes | the words of the three lists of type 154: 11 + 37 + 15 = 63. The words themselves are not in the files |
| 60 | Region | 58 | yes | parameter label, 157 uses |
| 209 | WvW Objective Upgrades | 58 | yes | 54 WvW objectives link here; texts "Tier I" to "Tier III", "Tactics (Active)" |
| 402 | Step Effect List | 56 | yes | only animation listeners link here (929 links): ground number and effect ([gw2-engine-character-effects.md](gw2-engine-character-effects.md)) |
| 54 | PvP Amulet | 54 | yes | ids and values equal the web API's |
| 26 | Guild Progress | 53 | yes | folder; links from guild upgrades |
| 8 | Collection Category | 51 | yes | categories of the collection achievements (links) |
| 215 | Guild Mission Option | 51 | no | the client reads it into a variable of this name |
| 75 | Mastery | 48 | yes | parameter label, 27 uses; the client reads it into a variable of this name; ids and values equal the web API's |
| 25 | Guild Permission | 47 | yes | the web API's guild permissions by order and count (47) |
| 193 | Creature Family Group | 47 | yes | parameter label, 48 uses |
| 261 | Mad Lib Phrase | 45 | yes | 44 of 45 hold a sentence with a gap or a word for it; all links come from the Mad Lib and its parts |
| 218 | Guild Hall Character | 43 | yes | folder Guild; all 43 hold a creature and its Intelligence; one links the marker "Guild Armorer" and the upgrade "Guild Armorer 1" |
| 157 | Content Function Key | 41 | yes | all 41 hold one key binding (33) and one content function (158) |
| 214 | Guild Mission Goal List | 41 | yes | all 51 guild mission options link here; all 41 hold only Guild Mission Goals |
| 326 | PvP Stat List | 41 | yes | 27 of them are linked by maps; 40 hold only PvP Stats: the columns of the score table |
| 372 | PvP Season Reward | 40 | yes | all 40 hold a Reward; PvP season objects (243) link here; folder Pvp |
| 103 | Message Icon | 39 | no | 39 pictures used by messages |
| 338 | Capture Notice | 38 | no | the texts say who took a point |
| 300 | Splash Screen | 33 | no | parameter label, 3 uses |
| 332 | PvP Score Event | 33 | yes | folder Pvp; picture, points and a text ("Player Kill" 10 points) |
| 403 | Footprint List | 33 | yes | only animation listeners link here (1,083 links): ground number, picture, size, depth, time |
| 86 | WvW Statistic | 29 | yes | folder Wvw; every one has a text ("Camps Captured") |
| 325 | PvP Build | 29 | yes | folder Pvp; all 29 hold a character template; texts "High Sustain", "High Physical Damage" |
| 2 | Achievement Group | 28 | yes | ids and values equal the web API's |
| 21 | Expedition Card | 28 | yes | parameter label, 28 uses |
| 100 | Animation Listener | 28 | yes | the client reads it into a variable of this name. What to do at which frame of a clip: steps, effects, see-through ([gw2-engine-character-effects.md](gw2-engine-character-effects.md)) |
| 212 | Guild Guide Step | 27 | yes | folder Guild.Guide; every one has a title and a text ("Begin Restoring Your War Room") |
| 81 | WvW Ability | 26 | yes | ids and values equal the web API's |
| 227 | Fractal | 26 | yes | texts are the fractals' names ("Twilight Oasis"); each holds an instance entry |
| 83 | WvW Objective Bonus | 24 | yes | folder WvwObjective.Bonuses; guild upgrades link here; each has a text and most a skill |
| 217 | Guild Mission Place | 24 | yes | folder Guild.Portal; 286 links from mission goals; holds a waypoint (19) or a map (5) |
| 304 | Movement Package | 23 | no | the client reads it into a variable of this name |
| 39 | Match Notice | 22 | no | the texts of a PvP match |
| 70 | Survey | 22 | yes | the texts are survey questions |
| 181 | Camera Change | 22 | yes | camera objects link here 355 times ([gw2-engine-cameras.md](gw2-engine-cameras.md)) |
| 195 | Fishing Settings | 22 | no | folder and shape |
| 485 | Story Chapter | 22 | yes | parts of a story; the names are the web API's chapters ([gw2-stories.md](gw2-stories.md)) |
| 5 | Birthday | 20 | yes | the objects' folder and names |
| 56 | Mist Champion Skin | 20 | yes | 20 objects with the champions' names and pictures |
| 156 | Content Function Events | 19 | yes | 281 links from mounts; what happens → which content function starts |
| 36 | Gathering Glyph | 18 | yes | only the glyphs for gathering tools link here, 18 of 18; all share the glyphs' folder |
| 49 | Minipet Order | 18 | yes | 870 minipets link here; each holds one skill of the folder Skill.Mini Pet.Orders |
| 144 | Commander Icon | 18 | yes | parameter label, 7 uses; the client reads it into a variable of this name |
| 213 | Guild Mission | 18 | yes | the texts name the guild missions (Bounty Hunt, Guild Rush ...) |
| 351 | Reward Coordinator | 18 | yes | parameter label, 5 uses; the client reads it into a variable of this name |
| 370 | Wizard's Vault Objective List | 18 | yes | every one holds only Wizard's Vault objectives; 368 (the season) links here |
| 44 | Mail Carrier | 17 | yes | parameter label, 16 uses; ids and values equal the web API's |
| 94 | Activity | 17 | yes | folder and texts |
| 331 | PvP Event | 17 | no | the texts name PvP events |
| 84 | WvW Upgrade Line | 14 | no | the client reads it into a variable of this name |
| 369 | Wizard's Vault Shop | 14 | yes | 13 seasons link here; item, count, price, picture |
| 368 | Wizard's Vault Season | 13 | yes | the client reads it into a variable of this name |
| 389 | Story Season | 13 | yes | ids and values equal the web API's |
| 112 | Instrument | 12 | yes | parameter label, 16 uses |
| 152 | Content Access | 12 | yes | the client says so in an assertion |
| 285 | Adventure Marker | 12 | yes | the map markers, checked with the web API (gw2-map-markers.md) |
| 299 | Mount Action | 12 | yes | the client reads it into a variable of this name |
| 349 | Unlock List | 12 | yes | texts "This item will unlock one ..."; lists of skins, dyes, minipets; 10 items link here |
| 113 | PvP Badge | 11 | no | folder only |
| 153 | Content Access Group | 11 | yes | the client says so in an assertion |
| 333 | PvP Season Event | 11 | yes | the client reads it into a variable of this name |
| 358 | Scenario | 11 | no | folder only |
| 22 | Gem Store Account Upgrade | 10 | yes | the client says "gemstore account upgrade" when one is missing; the texts are character slots and deluxe upgrades |
| 137 | Character Creator Options | 10 | yes | one per race and sex; texts "Body Features:", "Head Options:" ([gw2-face-morphs.md](gw2-face-morphs.md)) |
| 330 | PvP Rank | 10 | yes | ten ranks with the web API's names |
| 340 | Match Role | 10 | no | the texts are the roles (Defender, Archer ...) |
| 74 | Mastery Region | 9 | no | the client reads it into a variable of this name |
| 248 | Leaderboard Medal | 9 | yes | names Bronze, Silver, Gold, a colour and a picture; 1,238 links from the parts of 246 |
| 315 | Profession | 9 | yes | nine, one per profession |
| 32 | Decoration Category (doubtful) | 8 | yes | its ids are in the web API's list, but that has 27; each object points to type 53 and to maps |
| 59 | Game Edition | 8 | no | 8 objects, one per edition |
| 266 | Environment Sound | 8 | yes | a word for the sound of a place and its sound script ([gw2-map-audio.md](gw2-map-audio.md)) |
| 42 | Magic Door Skin | 7 | yes | the client says so in an assertion |
| 111 | Song | 7 | yes | folder Audio; song titles (one is by Bach) and lists of notes |
| 159 | Guide Tree | 7 | yes | what the game's guide shows next ([content rules](gw2-content-rules.md) §9) |
| 371 | PvP Divisions | 7 | yes | 83 of 88 PvP seasons link here; "Bronze" to "Platinum" and more, with the badge of each |
| 38 | Jade Bot Skin | 6 | yes | the client says so in an assertion; ids and values equal the web API's |
| 166 | Credits | 5 | no | the client reads it into a variable of this name |
| 284 | Temple Waypoint | 5 | yes | names of the Orr temples, each with its waypoint ([gw2-engine-world-map.md](gw2-engine-world-map.md)) |
| 344 | Race | 5 | yes | five objects with the race names |
| 92 | Festival Dailies | 4 | yes | folder Achievement.Festival; texts name the festivals; each holds achievements |
| 328 | Mist Champion | 4 | yes | ids and values equal the web API's |
| 397 | Target Call | 4 | yes | text "%str1% has targeted %str2% for attacking" and the effect on the target |
| 18 | Guild Emblem Pictures | 3 | yes | the two lists the web API shows, and one more ([gw2-guild-emblems.md](gw2-guild-emblems.md)) |
| 89 | A/B Test | 3 | yes | the objects' own words start with "ABTestExperiment"; folder Configuration |
| 154 | Word List | 3 | yes | three lists of words: for chatter lines, for creature skills, for the mind of creatures. Count +48 fits all three |
| 404 | PvP Tournament | 3 | yes | folder Pvp; texts "Daily Tournament", "Monthly Tournament", "2v2 Arena" |
| 431 | WvW Statistic Group | 3 | yes | folder Wvw; "Objectives", "Player Combat", "Non-Player Combat"; hold only type 86 |
| 11 | Continent | 2 | yes | two objects; maps and floors point here |
| 31 | Homestead Map | 2 | yes | folder Homestead; each holds its map and the entry to it |
| 168 | Day and Night Cycle | 2 | yes | the client says so in an assertion |
| 250 | Level-80 Boost Settings | 2 | yes | texts "Level-80 Boost", "Begin Trial"; character templates and city maps |
| 78 | Game World | 1 | yes | the client reads it into a variable of this name |
| 148 | Character Sound Scripts | 1 | yes | rows of race, sex, sound script ([gw2-engine-character-effects.md](gw2-engine-character-effects.md)) |
| 225 | Fractal Level List | 1 | yes | 100 rows, one per fractal level, each to a 227 |
| 255 | Group Finder Categories | 1 | yes | texts "Central Tyria—Parties", "—Squads" with a picture; holds instance entries and maps |
| 260 | Mad Lib | 1 | yes | the client says so in an assertion |
| 421 | Wallet Groups | 1 | yes | "General Currencies", "Competitive Currencies", "Map Currencies"; holds currencies |

### How strong a creature is

Type **387** holds nine numbers. Every creature has one (+72). The number at **+52** grows with the
creature's rank (rank = one bit in the word at +256 of the creature):

| Rank bit | Creatures | Middle value of +52 | Seen most |
|---|---:|---:|---|
| ambient (31) | 608 | 0.01 | 0.01 |
| none | 14,030 | 0.75 | 0.75, 0.55 |
| veteran (29) | 3,823 | 3 | 3 |
| elite (5) | 1,415 | 8 | 8, 10.8 |
| champion (1) | 2,589 | 30 | 30, 81 |
| legendary (11) | 1,227 | 70 | 70, up to 460 |

The names agree. Of 94 creatures with "Champion" in the name, 92 have the champion bit and 88 have 30.
Of 33 with "Ambient", 32 have the bit and 0.01. All 7 with "Veteran" have the bit and 3. So +52 is
LIKELY (85 %) health. What the other eight do (+48, +56 to +72, +80) is unknown: most are 1.0, and
+72 and +80 are 8, 10 or 12, and 5 or 8.

### Kinds without a proven name

83 kinds, 2,133 objects. **Likely** = shape and links fit, but only one finding says so. The
program shows these as "Type 417", with no guess.

| Type | Objects | Likely |
|---:|---:|---|
| 417 | 530 | a lock: {a thing, a Progress}. 370 achievements, 69 finishers, 39 items, 18 commander icons, 16 mail carriers, 12 amulets. 38 have a second Progress. Guess: the thing opens when the Progress is done. Nothing links here |
| 357 | 354 | groups of creatures: 1 to 5 groups, each a list {creature, count}. 1,901 creatures link here (+448); 790 of them are in their own list. What the group is for is unknown |
| 247 | 251 | one row of a leaderboard (part of 246 and 243): "Daily", 1,000 points, a medal |
| 258 | 196 | a list of items {item, from, to}: "to" is never smaller in 3,886 rows. 94 are whole weapon skin sets. Nothing links here |
| 135 | 86 | an empty mark on 657 skills. The skills of one mark look like versions of one effect (one mark holds 7 guild boosts, 8 levels of each). Guess: they replace each other |
| 211 | 61 | what a WvW guild upgrade does: 29 guild upgrades link here |
| 205, 206 | 46, 19 | a value the server keeps: id, sort of value (a row number of the type table) and when it is cleared |
| 308 | 27 | ready-made PvP characters: template, traits, skill bar, stats; 9 professions times 3 |
| 408, 409 | 24, 6 | mails sent by date: Time Span, Mail, Progress |
| 221 | 18 | marks of an Intelligence: {word of the third list 154, 0 to 5} |
| 264 | 18 | the same map for other group sizes: {20, 50, 100, 150 or 200, map} |
| 335 | 19 | PvP team clothes: skins for the red, blue and green team |
| 430, 79 | 17, 1 | WvW rules; 79 is the main one and links to one 430 |
| 134 | 16 | list of skills, each with a number |
| 268 | 16 | which guide (159) a starter zone uses |
| 398 | 16 | two pictures for a gadget |
| 337 | 15 | a PvP team: a name ("Deathpurr") and three pictures |
| 114, 316 | 14, 21 | colours |
| 424, 425 | 14, 1 | pictures with a colour on the world map, and the list of them |
| 391, 392, 393, 394, 395, 252 | 33 | tables of numbers in Configuration and Table |
| 167 | 11 | achievement category and its shared goals |
| 243 | 11 | the ranks of a PvP season; all 88 seasons link here |
| 361, 362 | 10, 3 | parts of a scenario (358): one is a fight in steps |
| 339, 322, 321 | 9, 5, 1 | PvP rules, map lists, main settings |
| 6 | 8 | the places you can pick for the login picture: "Cantha", "Castora", "Random"; all but "Random" have a cinematic |
| 91 | 8 | numbers for 120 achievement point rewards |
| 237, 249 | 8, 3 | item swaps: old item, new item; 249 is legendary weapons |
| 355 | 7 | a gem store sale: time span, percent, game editions |
| 142 | 6 | the guild upgrades of one kind of WvW objective |
| 194, 208 | 2, 5 | empty marks on 16 achievement categories and 68 guild upgrades |
| 216 | 4 | what a guild mission pays |
| 412, 294 | 4, 1 | masteries with their levels |
| 172 | 2 | homestead: a Progress shows a map layer (272) |
| 274, 280 | 2, 2 | lists of world map floors and pages |
| 254 | 1 | what opens at which level ("Weapon Skill 2 Unlocked") |
| 245, 230, 71 | 1 each | lists of raid leaderboards, instance entries, surveys |
| 16, 219, 220, 223, 347, 427, 429, 432, 80, 110, 228, 226 | 1 each | settings: decorations, guilds (two), homestead, races, WvW (four), sound, fractals (two) |

**Unknown**: 177 (64, a third kind of dialog speaker, [gw2-dialogs.md](gw2-dialogs.md)), 239 (57, only
numbers), 312 (23, two tables of an Intelligence: keys 1 to 12, values 0 to 5), 165 (15, a distance
of 50, 120 or 200 and two numbers), 146 (9, a model and three numbers), 196 (7, one number, 0 to 6),
and the single ones 58, 90, 138, 145, 241, 253 (2), 263, 323, 327, 396.

### What could be shown to the user

- **Creature**: its rank, and its strength number next to the name (387).
- **Item**: "You can pick these stats" (242), and what a wardrobe item can unlock (349).
- **Fractals**: a list by level 1 to 100 with name and text (225, 227).
- **Songs**: seven songs as notes (111). They could be played, or saved as MIDI.
- **Mounts**: each mount's own dust and footprints (402, 403).
- **Leaderboards, PvP and WvW**: medals, divisions and score words with their pictures (248, 371, 332, 86).
- **Wizard's Vault**: the shop of each season with prices (369).

## What the parts of an object mean

`content_fields.cpp` holds one table: type, offset, kind, name, unit. `read_content_fields()`
turns an object into rows. The Game content viewer and `gw2dat_cli content --fields` show them.
What the table does not know stays visible as "Not understood yet" in the viewer.

Rules the reader keeps: a list or part must fit in the object, a link must lead to the type the
table says, a date must be a date. If not, the bytes stay "not understood". So a game update that
moves a field hides its name; it does not show a wrong value.

**Every object:** GUID +0, type +16, number +20, name pointers +24 and +32. Both lead to the
name block, the last 32 bytes. Types with an id have it at +40. Parts (141, 317, 343, 341, 265,
407 and others) have no type or number there.

**How fields were checked.** Against the web API by id, on every object the API has:

| Field | Agrees |
|---|---|
| Skill +96 part: +164 range (float) | 3,126 of 3,126 |
| Skill +96 part: +144 recharge, ms | 2,735 of 2,735, with the list per game mode at +352 |
| Skill +96 part: +76 cost (initiative, energy) | 239 of 247 |
| Map +392 default floor | 1,087 of 1,087 |
| Item stats +48 {attribute, share}, 8 bytes each | 173 of 183 |
| Recipe +44 disciplines (bits), +48 ingredients, +64 result, +76 rating, +84 time in ms | 600 of 600 sampled |
| Trait +112 tier | 99.8% |
| Achievement point reward +44 points needed | 12 of 12 titles |
| Wizard's Vault objective +72 acclaim | all |

Recipe disciplines, bit 0 up: Armorsmith, Chef, Artificer, Huntsman, Jeweler, Leatherworker,
Tailor, Weaponsmith, Scribe, Homesteader, known from the start, learned from an item.
Attributes: 1 Power, 2 Precision, 3 Toughness, 4 Vitality, 5 Ferocity, 6 Healing Power,
7 Condition Damage, 8 Concentration, 9 Expertise.

**Dates** (406 Time Span, +40 start, +48 end) are 8 bytes: u16 year, then month, day, hour,
minute, in UTC (many starts are 17:00, the hour of the game's updates). 2100-01-01 stands for "never". **Repeating times** (407) hold three u64 in ms: +16 lasts,
+24 repeats every, +32 starts after (not proven).

**Texts** are the numbers of the game's strings. About two thirds of all strings are locked. A
locked one shows as "Locked".

## What a skill plays

This is what a skill preview can build on. Type 64, 81,362 objects. All places are inside the
skill's own bytes.

| Place | What | Proven |
|---|---|---|
| +88 | 0: ability (41,516), 1: buff (39,846) | yes |
| +64, count +72 | the effects it uses, 32 bytes each. 33,017 skills use 64,493 | yes |
| · +0 | link to the effect (type 183) | yes |
| · +16 | where on the body: `aura`, `root`, `righthand`, `projectile`, `head` ... Empty for 95% | seen, not compared with a model |
| · +8 | whose model the point is on; for a beam where it ends: 1 the caster, 2 the target | yes (corrected 2026-12-30) |
| · +24 | one bit: **where and how it is placed** (1 for 46,476 of them: on the body; 2, 4, 8 ... 256), not when it plays | yes, see [effects and shots](gw2-engine-effects.md) |
| · +28 | bits: **when it plays** (start, 0x2000 the shot, 0x100 a hit, 0x200 a critical hit, buff ...) | most, see [gw2-engine-character-effects.md](gw2-engine-character-effects.md) |
| +56 bit 12 | the skill is aimed at the ground | yes (344 of 344) |
| +96 | pointer to the ability or buff part | yes |

The ability part (+88 is 0):

| Place | What | Proven |
|---|---|---|
| +0 | **animation**, a token64 such as the sequence names in the animation file 528464 | yes: 30,973 of 30,991 are sequences there |
| +8 | animation in water | yes: 3,310 of 3,315 |
| +16, +24 | a second animation in water and on land | no |
| +144 | **recharge**, ms. Other game modes: list at +352 | yes |
| +164 | **range**, float, game units (inches) | yes |
| +160 | the lowest range, float. Never above +164 (2,525 of 2,525) | yes, the aiming circle uses it (2026-12-30) |
| +120 | where a shot starts: {point name, model number}. 7,887 skills | yes (2026-12-30) |
| +88 | radius, float. 353 of the 450 the API can check are in the tooltip, 324 of them as "Radius" | yes |
| +152 | a time in ms, on 9,666 skills, 289 of them in the API | not understood |
| +76 | cost in the resource of the profession: energy, initiative, adrenaline, life force | yes |
| +240, +248 | ammunition: charges, time for one charge | yes |
| +48, +184 | linked skills | yes, not what for |
| +192 | skill bar it swaps in | yes |
| +384 | data tag | yes |
| +168 | the details: +0 tooltip, +8 named values, +32 and +40 what differs in other game modes. The recharge per mode is at +352 | yes |

**Timing** is not a number of the skill. It is in the animation: each sequence of file 528464 has
its steps in ms and its triggers {number, ms}.

**Sound** is in the effects. Effect +40 is its kind (the classes are in
[skill effects](gw2-skill-effects.md)). A model effect has its model at +120 and a sound script at
+104 or +112. A sound effect points to a type 107 at +120.

The buff part (+88 is 1): +8 most stacks, +12 how it stacks (1 adds time: Fury, Quickness; 4 adds
stacks: Might, Burning), +24 group (0 boon: all 12 boons; 2 condition: all 14 conditions), +112
longest time in ms, +32 its texts and tooltip.

**The tooltip** has the description's text at +52 and lines at +32 (count +40), 104 bytes each:
+40 a type 377 with the line's words ("Radius"), +32 a trait the line needs, +72 the line's kind,
+64 its values. A value is 48 bytes: its type (a row of the type table: 439 number, 436 whole
number, 446 time in ms, 64 skill), then the value at +8. Type 450 names one of the skill's named
values instead. Checked with the API's `facts`, against the skills both have:

| Kind | Line | Values |
|---:|---|---|
| 0 | attribute, heal | base, attribute, factor, exponent, multiplier, hits |
| 2 | buff | stacks, buff, time |
| 5 | distance | units |
| 7 | number | number |
| 8, 9 | percent | percent |
| 13 | damage | flat, factor, hits |
| 14 | time | time |
| 15 | combo field | 0 Air, 1 Dark, 2 Fire, 3 Ice, 4 Light, 5 Lightning, 6 Poison, 7 Smoke, 8 Ethereal, 9 Water |
| 16 | combo finisher | chance; 0, 1 and 4 Blast, 2 Leap, 3 Projectile, 5 Projectile (20 %), 6 Whirl |
| 18 | a note without a value | |
| 19 | buff | stacks, buff, skill for the icon, time |
| 20 | recharge of another skill | skill |

**Corrected on 2026-12-30.** An older check left up to 15 % of the lines of a kind without a match. The
reasons: named values were not always filled in, and numbers per game mode were not read. With both,
20,827 of 20,828 lines fit. The API lists the lines of **all** game modes, one after the other. All kinds, the
order, the game modes and the formulas are in
[gw2-engine-skill-numbers.md](gw2-engine-skill-numbers.md).
A line says its game mode at +76 and +96, and the ability part has lists for recharge, cost and charges per
mode: [content rules](gw2-content-rules.md).

## The shipped table

`src/format/content_object_table.cpp` is written by `recover.py` or `grow.py`. It is 298 KB (it was 16):

```text
@gFof3              the folder whose namespace row has this code
Halloween           a name
Cave <TAB>2<TAB>1-8,12   a numbered run: "Cave 01" ... "Cave 08", "Cave 12"
```

Runs keep it small. A name is only a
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
With the tables of 2026-12-29 (298 KB and 382 KB of text) the index is built in 145 ms, optimised
build, when the objects are read. The main list checks only the folder table, once per archive.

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
gw2dat_cli content --dat $env:GW2_TEST_DAT --fields --type Skill --id 5491
gw2dat_cli content --dat $env:GW2_TEST_DAT --objects --type 60 --proven
gw2dat_cli content --dat $env:GW2_TEST_DAT --objects --folder Gw2.Common.Family --name bear
gw2dat_cli content --dat $env:GW2_TEST_DAT --objects --guess-names --limit 0
```

`--guess-names` tries the CLI's candidate words (the same sources as `--verify-names`) on
objects without a proven name. A hit gets `"name_guess": true` and stays
`"name_proven": false`. `name_guesses.expected_incidental_matches` is words x targets / 2^30:
18.7 for the default 32,768 words, which guess 135 names.

To make the first table again:

```powershell
gw2dat_cli cntc-dump --dat $env:GW2_TEST_DAT --index gw2_index.db --out-dir packs
python -I tools/object_names/fetch_api_names.py --cache api
g++ -O2 -static -std=c++20 -Iinclude tools/object_names/search.cpp src/format/content_names.cpp `
  src/format/content_namespace_table.cpp src/core/sha256.cpp -o obj_search.exe
python -I tools/object_names/recover.py --packs packs --search obj_search.exe --out run `
  --api api/api-names.tsv --trusted tools/namespace_names/words/devtools-yt2.txt `
  --table src/format/content_object_table.cpp
```

To grow it (build lines are in the .cpp files; the steps can be given in any order):

```powershell
python -I tools/object_names/grow.py --packs packs --words words --bin bin --run run2 `
  folders objects sets sets-deep folders objects check tables
```

It starts from the shipped tables and takes about 75 minutes with 8 threads.

The packs, the word lists, the API answers and the run folder are game data: keep them out of the
repository. The first run takes about 90 seconds; the API fetch is about 600 requests.
