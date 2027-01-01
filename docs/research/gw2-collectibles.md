---
id: gw2-collectibles
type: research
title: Mount skins, minis, novelties, gliders and outfits in the content packs
topics:
  - archive-structures
  - binary-formats
confidence: high
validation: validated
provenance:
  - Retail Gw2.dat, all 32 cntc packs (2026-12-29)
  - Public GW2 API v2 lists mounts/skins, skiffs, minis, novelties, gliders and outfits (keyless, 2026-12-30)
implementation:
  - src/format/collectibles.cpp
  - src/ui/collectible_model.cpp
  - src/ui/shell_collectibles.cpp
samples:
  - fileId:1282830
---

# Collectibles

How to get from a mount skin, mini, novelty, glider or outfit to its name, picture, model and
dyes. Game lists > Collectibles shows them; `gw2dat_cli collectibles` prints them.

That a novelty's model hangs on effects of type 183 was first seen by Ridwan Hidayatullah in the
upstream project (type 410 at +112 and +120, type 183 at +120, and as a group with +40 = 1 at +96
and +104). The offsets were checked here; the code is our own.

## The objects

An object's number (+40) is the web API's id. "Text" is a text number, "file" a reference of the
pack's file list, "link" a pointer to another object. A list is a pointer to its first entry and
a count.

| Type | What | Text: name, about | Icon | Model | More |
| --- | --- | --- | --- | --- | --- |
| 302 | mount skin | +76, +72 | file +56 | file +64 | mount: link +48 (type 298). Dyes: links +80, +88, +96, +104 (type 9); the material of each: +116, +120, +124, +128 (0 cloth, 1 leather, 2 metal, 3 fur). Sound script: file +184 |
| 48 | mini | from its item | file +64 | its creature's | creature: link +48 (type 67). Item: link +72 |
| 410 | novelty | +44, +48 | file +56 | its effects' | slot: +72 (0 chair, 1 music, 2 held item, 3 other, 4 tonic). Items: list +88, count +96, one every 8 bytes. Effects: list +112, count +120, one every 24 bytes |
| 23 | glider | +44, +48 | file +56 | its effects' | effects: links +64 and +72. Dyes: links +120, +128, +136, +144 |
| 51 | outfit | +60, +64 | file +48 | none: it is worn | skins (type 66): list +72, count +80, one every 8 bytes |

What they point at:

| Type | What | Fields used |
| --- | --- | --- |
| 183 | effect | kind +40. Kind 6 is a model: file +120. Kind 1 is a group: list +96, count +104, one every 8 bytes. Other kinds (sounds, lights) have no model |
| 67 | creature | name text +404, body model file +240. Without a body model it is dressed from its look, as an NPC is |
| 298 | mount | default skin: link +160, creature: link +64 |
| 35 | item | name text +128. What it unlocks: link +264 (mount skins, gliders and outfits are named by their items this way) |

## Which mount a skin is for

A mount is known by its default skin. Some mounts have other default skins (a seat for a second
player, a mount of a story) but the same creature, so the creature is the second key. All 490
mount skins and 21 skiffs of the web API land on the mount the API gives. 313 skins are on other
mounts: most are chairs, which the game makes as mounts that cannot move.

A chair is told by two fields of its mount object (type 298): the kind at +96 is 10 (none of the ten
mounts), and the flags at +72 have bit 0x8000. 257 of the 275 skins of kind 10 have that bit, and no
skin of a real mount has it. All that lie in a folder called `Items.Rewards.Chair` are among the 257.
The 18 without it are an engineer's machines, a Branded griffon, a jackal and things of story scenes.

## The counts

Archive of 2026-12-29.

| Kind | All | Model | Icon | Open name | Locked name | No name | In the public list |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Mount skins | 869 | 868 | 825 | 788 | 8 | 73 | 510 |
| Minis | 1,043 | 995, and 48 dressed | 1,041 | 999 | 44 | 0 | 995 |
| Novelties | 389 | 388 | 293 | 289 | 0 | 100 | 281 |
| Gliders | 155 | 155 | 155 | 152 | 0 | 3 | 148 |
| Outfits | 139 | worn | 138 | 137 | 0 | 2 | 137 |

Naming a model is not the same as having one to show. Every one was loaded once:

| Kind | Shows a shape | Has a clip | Does not show |
| --- | --- | --- | --- |
| Mount skins | 867 of 869 | 850 | 201 (effects only), 511 (names no model) |
| Minis | 1,039 of 1,043 | 1,038 | 73, 74, 189, 191 |
| Novelties | 377 of 389 | 333 | 19, 27, 33, 71, 89, 112, 156, 166, 170, 306, 308 (effects or sound only), 334 (names no effect) |
| Gliders | 152 of 155 | 150 | 16, 39, 135 (effects only) |
| Outfits | 138 of 139 on a human female | 138 | 96, which is not made for that body |

Novelty 166 has four models; one of the other three has a shape.

Why the rest have none:

- One mount skin names no model, and one novelty names no effect. Both also have no name.
- The 48 dressed minis have a creature without a body model. 44 of them can be dressed from its look.
  Two (73, 74) name no look, and two (189, 191) have a race whose skeleton is not found.
- An object without an icon holds no file at the icon's place. The window draws its model instead.
- Every icon and every open name was compared with the web API: all icons are the same, and all names but
  34 of minis, where the API has a gap or an older name.

"Not in the public list" is only that. Nothing in the data says whether such a thing was ever
meant for players: 100 of the 108 novelties and 73 of the 359 mount skins have no name at all.
