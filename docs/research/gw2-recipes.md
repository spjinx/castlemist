---
id: gw2-recipes
type: research
title: Crafting recipes in the content packs
topics:
  - archive-structures
  - binary-formats
confidence: high
validation: validated
provenance:
  - Retail Gw2.dat, all cntc packs (2026-12-30)
  - Public GW2 API v2 recipes (keyless, 2026-12-30)
implementation:
  - src/format/recipes.cpp
  - src/ui/shell_recipes.cpp
samples:
  - fileId:1282830
---

# Recipes

How to get from a crafting recipe to what it makes, what goes in and how it is learned. Game lists >
Recipes shows them; `gw2dat_cli recipes` prints them.

The archive has 15,625 recipes (content type 12). The web API has 13,217 of them, and all of those
agree with the archive in crafts, rating, time, result, count, ingredients (items, currencies and
guild upgrades), how they are learned and chat link. The API does not have the other 2,408; what is
said of those rests on the same fields.

The API keeps 214 recipes back from readers that ask for no version. With `X-Schema-Version: latest`
it lists 13,431, so 2,194 of the archive's are in neither list. Game lists > Recipes asks that way.

## The recipe

An object's number (+40) is the web API's id. "Text" is a text number, "link" a pointer to another
object. A list is a pointer to its first entry and a count.

| At | What |
| --- | --- |
| +44 | bits: 0 to 9 the crafts, 10 learned by itself, 11 learned from an item. No other bit is used |
| +48 | list of what goes in, count +56, 24 bytes each |
| +64, +72 | link to the item it makes, and how many |
| +76 | rating |
| +80 | text: a name of the recipe's own (699 have one) |
| +84 | time to make, ms |
| +88 | group at the crafting station, see below |
| +96 | link to a progress object (type 53) that has to be done first (58 recipes, most for legendary parts) |
| +104 | link to a guild upgrade it gives too (type 27, 922 recipes) |
| +120 | list of guild upgrades that go in, count +128, 16 bytes each: count +0, link +8 |
| +136 | link to the item that teaches it (365 recipes), always one of those that name the recipe |
| +144 | link to a content access (type 152): the expansion it needs |
| +168 | link to a homestead decoration (type 30, 1,297 recipes): that is what it makes |

An entry of the first list: count +0, kind +4 (0 item, 1 currency), item link +8 (type 35), currency
link +16 (type 14). 539 recipes ask for a currency.

The crafts, bit 0 up: Armorsmith, Chef, Artificer, Huntsman, Jeweler, Leatherworker, Tailor,
Weaponsmith, Scribe, Homesteader. 685 recipes name none. One with neither bit 10 nor bit 11 is found
by trying things out.

The name at +80 is often a working name: "Boltcaster (Level 37)" for the item Handcrafted
Boltcaster, "Recipe: Rattling Cage (Level 20)" for Ragamuffin Pads. It is the only name of 31 items
that have none themselves ("Mighty Chain Gauntlets (Simple)").

Of a decoration's recipe the item at +64 is mostly a stand-in: 1,290 recipes name item 102447 there.

The expansions (the number of the type 152 object): 1 Path of Fire, 2 End of Dragons, 3 Secrets of
the Obscure, 4 Janthir Wilds, 5 Visions of Eternity.

### The groups at +88

The number stands for the API's `type`. 12 and 18 are not used.

| Numbers | Types |
| --- | --- |
| 0 to 11 | Amulet, Backpack, Bag, Boots, Bulk, Coat, Component, Consumable, Dessert, Dye, Earring, Feast |
| 13 to 17 | Gloves, Helm, IngredientCooking, Inscription, Insignia |
| 19 to 31 | LegendaryComponent, Leggings, Meal, Potion, Refinement, RefinementEctoplasm, RefinementObsidian, Ring, Seasoning, Shoulders, Snack, Soup, UpgradeComponent |
| 32 to 50 | Axe, LongBow, ShortBow, Dagger, Focus, Greatsword, Hammer, Harpoon, Mace, Pistol, Rifle, Scepter, Shield, Speargun, Staff, Sword, Torch, Trident, Warhorn |
| 51 to 53 | GuildConsumable, GuildDecoration, GuildConsumableWvw |
| 54 to 60 | homestead decorations; the API has none of them |

## What teaches it

A recipe does not list the items that teach it; the items do. An item (type 35) whose unlock kind at
+252 is 2 teaches the recipe linked at +264, and those of the list at +272 (count +280, one link
every 8 bytes). 6,304 items teach 6,433 recipes this way.

## Names and pictures of what it names

| Type | What | Text: name, about | Icon |
| --- | --- | --- | --- |
| 35 | item | +128, +132 | file +64, else file +88 of the skin linked at +176 (670 items; the file at +48 of a skin is its model). Type +44, rarity +96, level +116 |
| 14 | currency | +64, +68 | file +72 |
| 27 | guild upgrade | +48, +52 | file +64 |
| 30 | homestead decoration | +144, +148 | file +152. File +64 is its model |

9,035 recipes have an open name for what they make without the public names, 31 of them from +80.
The other texts are locked.

## The tree

13,906 different items are made, 296 by more than one recipe. A tree has at most 445 rows (recipe
10268, each part made with its first recipe). One recipe (10802) leads back to what it makes, so a
reader has to watch for circles.

Mystic Forge recipes are not among these objects.

## Not known

- What the 15 recipes are for that the API has without a craft.
- Which of the 2,194 recipes that are not in the API a player can learn.
