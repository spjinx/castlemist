---
id: asset-names
type: research
title: "Names from the game's own text"
topics:
  - archive-structures
  - tooling
confidence: unassessed
validation: unassessed
provenance:
  - "names read from Gw2.dat content and text files; first version by Ridwan Hidayatullah (R-Hidayatullah/castlemist, MIT)"
implementation:
  - include/castlemist/format/content_text_names.h
samples: []
name: asset-names
description: "How Castlemist names items, skills, skins and other content from the game's own text, without the web API."
---

# Names from the game's own text

How Castlemist names items, skills, skins and other content without the web
API. The code is `include/castlemist/format/content_text_names.h`.

**Credit:** Ridwan Hidayatullah found the name field of the first 20 types and
wrote the first version of this note and its tool (`tools/asset_names`,
`src/core/content_pack.cpp` in
[R-Hidayatullah/castlemist](https://github.com/R-Hidayatullah/castlemist), MIT).
The lookup steps and the offsets below are that work, carried over. The checks,
the guard against a moved field and the later sections are ours.

## How the lookup works

1. Read the content packs (`cntc`, file ids 1282830 to 1282861). The object
   list gives each object's type and first byte.
2. Read the text number at the offset for that type, from the object's first
   byte. The pack's `stringIndices` point at internal names, so they cannot
   supply this number.
3. Read the English file list (language 0) of the text manifest (`txtm`, file
   id 110865). Divide the text number by the texts per file (1,024): the
   quotient is the file, the remainder the place in that `strs` file.
4. A text stored as plain UTF-16 is the name. The others are locked with a key
   that only the running game has; they give no name.

For example, skin 11120 holds text 1045964 at +104. That is file 1021, place
460: **Divine Conqueror Outfit**.

## The offsets

| Type | Offset | What | Objects | With a plain text |
| ---: | ---: | --- | ---: | ---: |
| 0 | 104 | Achievement | 10,112 | 794 |
| 1 | 68 | Achievement category | 498 | 485 |
| 9 | 72 | Color | 1,493 | 1,472 |
| 14 | 64 | Currency | 84 | 82 |
| 23 | 44 | Glider | 155 | 153 |
| 27 | 48 | Guild upgrade | 1,621 | 1,613 |
| 30 | 144 | Homestead decoration | 1,310 | 1,306 |
| 35 | 128 | Item | 110,383 | 56,552 |
| 44 | 88 | Mail carrier | 17 | 17 |
| 45 | 360 | Map | 1,560 | 1,404 |
| 51 | 60 | Outfit | 139 | 137 |
| 54 | 64 | PvP amulet | 54 | 52 |
| 64 | 52 | Skill | 81,362 | 21,036 |
| 66 | 104 | Skin | 14,279 | 10,806 |
| 75 | 80 | Mastery | 48 | 45 |
| 77 | 100 | Trait | 2,425 | 1,253 |
| 81 | 56 | WvW ability | 26 | 26 |
| 302 | 76 | Mount skin | 869 | 796 |
| 386 | 44 | Specialization | 81 | 81 |
| 410 | 44 | Novelty | 389 | 289 |

Counted on the Gw2.dat patched 2026-12-20. Maps are read by
[another reader](gw2-map-names.md).

The packs also hold names for smaller things. These are ours (2026-12-22):

| Type | Offset | What | Objects | With a plain text |
| ---: | ---: | --- | ---: | ---: |
| 199 | 240 | Gadget | 4,324 | 2,711 |
| 67 | 404 | Creature | 23,692 | 963 |
| 293 | 112 | Map marker | 3,733 | 2,063 |
| 29 | 48 | Tip | 1,028 | 755 |
| 353 | 44 | Reward or training track | 529 | 524 |
| 24 | 48 | Activity goal | 286 | 286 |
| 411 | 56 | Mastery level | 201 | 201 |
| 336 | 40 | Match score | 138 | 138 |
| 338 | 48 | Capture notice | 38 | 38 |
| 300 | 64 | Mount unlock | 33 | 33 |
| 39 | 44 | Match notice | 22 | 22 |
| 56 | 56 | Mist champion skin | 20 | 20 |
| 213 | 80 | Guild mission | 18 | 18 |
| 331 | 48 | PvP event | 17 | 17 |
| 368 | 40 | Wizard's Vault season | 13 | 13 |
| 389 | 44 | Story season | 13 | 13 |
| 299 | 80 | Mount action | 12 | 12 |
| 330 | 88 | PvP rank | 10 | 10 |
| 340 | 52 | Match role | 10 | 10 |
| 74 | 44 | Expansion | 9 | 8 |
| 59 | 60 | Game edition | 8 | 8 |
| 42 | 44 | Doorway | 7 | 7 |
| 38 | 128 | Jade bot skin | 6 | 6 |
| 328 | 56 | Mist champion | 4 | 4 |

Eleven more came from upstream on 2026-12-29 (Ridwan Hidayatullah, commit
072e3ef), counted on game build 211934:

| Type | Offset | What | Objects | With a plain text |
| ---: | ---: | --- | ---: | ---: |
| 52 | 64 | Point of interest | 4,244 | 3,590 |
| 63 | 48 | Map area | 2,208 | 2,135 |
| 73 | 44 | Title | 658 | 651 |
| 62 | 44 | Wizard's Vault objective | 405 | 405 |
| 68 | 44 | Story | 174 | 167 |
| 82 | 64 | WvW objective | 131 | 131 |
| 57 | 44 | Quest | 767 | 60 |
| 60 | 96 | Region | 58 | 55 |
| 25 | 56 | Guild permission | 47 | 46 |
| 8 | 80 | Collection category | 51 | 45 |
| 11 | 44 | Continent | 2 | 2 |

The web API lists most of these types nowhere, so there is nothing to compare
them with. The field was taken only where every object's number is a text and
the texts read as names of one kind. The words under "What" are ours. Type 43
(mail) is left out: it would call 712 icons "Weapons Ready", after one letter.

**Checked** (the first table) against the web API on 2026-12-22, by id: no name differs, except
193 items. The API adds their upgrade ("Trident of Force"); the game's text is
"Trident". So the API's name is shown first when it is there. 26,749 items have
no text of their own.

## Icon and main model

The same upstream commit maps where 28 types keep their icon and their main
model: `asset_ref_label()` in `src/format/content_schema.cpp` holds the table.
Checked on build 211934: at these offsets all 181,175 icon links are textures and
all 67,878 model links are models with geometry. A skin's extra models are 32-byte
entries: +56 points to the first (always +216), +64 is their number, and each has
its file 8 bytes in. All 5,497 sit there and nothing else of a skin does. A file
at any other offset is shown without a meaning.

## When the game moves a field

A patch can move a field, and most numbers are some text's number. A moved
field would then give wrong names. So `content_text_anchors.inc` holds five
objects of each type, by GUID, with the text number each had. Every time the
content map is built, at least two of them, and half of those met, must still
hold theirs. If not, that type gets no names and a warning goes to the console.
The test `content_text_names_dat` reads the real file with every offset four
bytes off, both ways: no type gives a name.

To add the new offsets after such a patch, find the offset at which objects
with a known name hold that name's text number, then write new anchors.

## Marks in the texts

The game fills in or picks parts of a text when it shows it. A list leaves
them out:

| Stored | Shown |
| --- | --- |
| `Gift[s] of Blades` | Gift of Blades |
| `Trophy[pl:"Trophies"]` | Trophy |
| `%str1%%str2%Primitive Mantle%str3%` | Primitive Mantle |
| `<c=#A594F7>Legendary Conqueror</c>` | Legendary Conqueror |
| `Trading Post<br>Buy and sell.` | Trading Post |
| `((1203710))`, `[null]` | nothing: there is no text yet |

## Which name a file gets

Many objects can use one file. The first of these that has a name wins:

1. an object the web API names (only when its names were downloaded);
2. an object's own text, when the API was not asked or never lists its type;
3. the text of an object the API does not list. Players never see those
   ("Omega Test Heavy Helm");
4. the text of a type of the second table. When several objects use the file,
   the name most of them have.

## Professions

The packs hold nine objects of type 315, one per profession, each in the
content folder `Gw2.Common.Profession.<name>`. `content_professions.h` follows
their pointers:

- to specializations (386), traits (77), skills (64) and training tracks (353);
- from specializations to traits, from traits and tracks to skills.

A skill that none of these points at goes by its folder, when one part of the
folder's name is a profession.

**Checked** against the web API on 2026-12-22:

| | API has a profession | Same here | Not found here | Wrong |
| --- | ---: | ---: | ---: | ---: |
| Specializations | 81 | 81 | 0 | 0 |
| Traits | 999 | 999 | 0 | 0 |
| Skills | 2,318 | 1,844 | 433 | 0 |

The other 41 skills belong to more professions in the API than here; 40 of
them to all nine.

A specialization has its icon at +136 and its background at +144: in all 81,
these are the API's `icon` and `background`. The 36 elite ones also have
`profession_icon_big` at +176 and `profession_icon` at +184. If one
specialization ever lacks the first two, or has a picture elsewhere, no picture
is called icon or background. For other types this is not known, so nothing is
said.

## What only the web API has

Checked on 2026-12-23, by the picture's file number in the API's addresses:

- **Mastery levels:** all 193 pictures have the same name in type 411, and all 40
  backgrounds in type 75. The download does not ask for them.
- **Professions:** the 18 pictures of the professions themselves have no object
  that says whose they are. They come from `/v2/professions`.
- **Pets (10), finishers (55), minis (48):** their names are locked. The number
  at +40 is the API's id: 67 of 67, 70 of 70 and 995 of 995 ids are there, each
  with the API's icon among its files.

## Limits

An object that uses no file is not in the main list. A file no object names can
still be used by the game. Ids alone cannot bring back the original file names.
