---
id: gw2-gem-store
type: research
title: The Gem Store in the content packs
topics:
  - archive-structures
  - binary-formats
confidence: high
validation: validated
provenance:
  - Retail Gw2.dat, all 32 cntc packs (2026-12-29)
  - Public GW2 API v2 items (keyless, 2026-12-30)
  - Guild Wars 2 Wiki, Gem Store data page (2026-12-30)
implementation:
  - src/format/gem_store.cpp
  - src/ui/shell_gem_store.cpp
samples:
  - fileId:1282830
---

# The Gem Store

What the archive knows about the shop: what it can sell, the shop's own words, and what is in a
package or a box. Game lists > Gem Store shows it; `gw2dat_cli gemstore` prints it.

**Not in the archive:** what is on sale today, sales, what is new, and the shop's large pictures.
They come from the game's server. The files have icons only (64 and 128 pixels). We looked for
objects that point at the shop's objects, by pointer and by GUID: only packages do, and five
finisher items (+280).

"Text" is a text number, "file" a reference of the pack's file list, "link" a pointer to another
object. A list is a pointer to its first entry and a count. Everything below holds for every
object of its type, unless it says otherwise.

## Type 200, item of the shop (3,162)

| At | What |
| --- | --- |
| +0 | GUID; a package names its parts by it |
| +40 | the shop's section, see below |
| +48 | link: the item, type 35 (all of them) |
| +56, +64 | list of 8 bytes, how many and an amount (1,675). See "Amounts" |
| +72 | text: the headline, `Raven Helm skin is now available!` (1,089 have none) |
| +76 | text: the description (347 have none) |
| +80 | which of the two shops: 0 or 1 |
| +84 | text: what it needs, `This item requires Guild Wars 2: Heart of Thorns.` |
| +88, +92, +96 | open: 1 to 3; 0, 1, 2 or 0x7FFFFFFF; bits |

A text of the form `[[1123203]]` holds the place of one that is not written yet.

| Section | Entries | What is in it |
| --- | --- | --- |
| 6 | 1,713 | looks: outfits, armor, backpacks, weapons |
| 7 | 555 | supplies, gathering tools, dyes, packs |
| 8 | 86 | services and passes |
| 9 | 471 | upgrades: gliders, mounts, finishers, contracts, slots |
| 10 | 33 | boosters |
| 11 | 304 | toys: minis, emotes, instruments |

The numbers are proven, the words are ours: the shop's tabs today are others.

## Types 201 and 22

**201 is a story episode of the shop** (74: 37 episodes, once for each shop). +64 links to the
story, type 68, which has the name (+44) and the words (+48). +80 is the shop, +84 what it needs.

**22 is an account upgrade** (10): the character slot and the deluxe upgrades of each game.
+40 name, +44 title, +48 description, +52 thanks, +60 the shop, +72 how many (50 for the slot).

## Type 202, package (669), and 203, its parts (2,325)

| At | What |
| --- | --- |
| +48, +56 | list of amounts, as type 200 |
| +64, +68, +72 | text: name, headline, description |
| +76 | the shop |
| +80 | text: what it needs |
| +88, +96 | list of parts, type 203, 40 bytes each |

A part has its own GUID at +0, the GUID of a 200 (2,283), 201 (30) or 22 (12) at +16, and how many
at +32. All 2,325 GUIDs lead to an object, and always to one of the package's own shop.

## Two shops

1,463 of the 1,699 items are there twice, once with 0 and once with 1. 214 have only 0, 22 only 1.
**The second shop is most likely the one of the game in China**: its amounts have another scale,
and it sells things only that game has. The files do not say it in words, and both shops have
their texts in all languages. We show both as one thing, with the words of the first shop.

## Amounts

Where +80 is 0, the amount for one is the price the wiki lists for 368 of 408 items that were
compared. Where it is 1, for 0 of 388. So the files hold a usual price, but it can be old, and a
sale never shows. Neither the window nor the command prints it.

## What is in an item

Item, type 35. +44 is its type, +176 the kind of a consumable.

| Item | At | What |
| --- | --- | --- |
| consumable | +248 or +264 | link: what it unlocks (skin 66, mount skin 302, glider 23, outfit 51, mini 48, finisher 55, mail carrier 44, jade bot skin 38, doorway 42, recipe 12, colour 9) |
| consumable, kind 15 | +216 | a mount license: +8 and +16 a list of 24 bytes each (title text, list, count), whose entries of 16 bytes link to a mount skin |
| container | +184, +192 | what is in it: 16 bytes each, how many and a link at +8 |
| container | +272 | a choice: +24 and +32 a list of 24 bytes each (title text, list, count), whose entries of 16 bytes link to an item, with how many at +8 |
| container | +248 | link to type 240: +40 and +48 a list of 24 bytes each, how many and a link at +8 |

A mini (+72) and a novelty (+88, +96) name their items themselves.

## Groups

The window sorts by what a thing is, not by a list of names. In this order:

1. A gathering tool or a mini by its item type.
2. What it unlocks. A skin goes by its own type (+128): armor, back, tool or weapon.
3. A mount license.
4. A recipe, or a consumable that says `You already have that content unlocked.` (text 264435;
   only those for the home have it): home.
5. Its folder: `Gw2.Common.Emote`, `Gw2.Common.Homestead`.
6. A box is what more than half of its things are.
7. Else the shop's section.

About 600 items that the wiki has in a section of their own were compared: none is in another
group.

## Beside the web API

200 sold items the API knows, picked at random: all 200 names and chat links are the same, and each kind fits its
group. 66 of the 77 skins are the same; the other 11 are gathering tools, for which the API names
no skin.
