---
id: gw2-achievements
type: research
title: Achievements, their categories, titles and masteries in the content packs
topics:
  - archive-structures
  - binary-formats
confidence: high
validation: validated
provenance:
  - Retail Gw2.dat, all 32 cntc packs (2026-12-29)
  - Gw2-64.exe read statically for the order of a category's list (2026-12-30)
  - Public GW2 API v2 achievements (all ids, 200 of them in full), groups, categories, titles and masteries (keyless, 2026-12-30)
implementation:
  - src/format/achievements.cpp
  - src/ui/shell_achievements.cpp
samples:
  - fileId:1282830
---

# Achievements

What an achievement holds, how groups and categories list them, and where titles, masteries and
mastery points hang on them. Game lists > Achievements shows them; `gw2dat_cli achievements` prints them.

An object's number (+40) is the web API's id. "Text" is a text number, "file" a reference of the
pack's file list, "link" a pointer to another object. A list is a pointer to its first entry and
a count.

## Type 0, achievement

| At | What |
| --- | --- |
| +48 | icon file. Only 1,523 have one; for the rest we show the picture of their category |
| +60 | flags, see below |
| +64 | link: the achievement that must be done first (726) |
| +72 | link: what is counted, type 53 |
| +80 | link: a second type 53 (231). Those that repeat have it. +88 is then the most points it gives; 0 is no limit |
| +96, +184 | link: the item it gives, and how many |
| +104 | text: name |
| +108 | text: words around it (the API's `description`) |
| +112 | text: the line that counts, `%num1%/%num2% Games Played` (the API's `requirement`) |
| +116 | text: what to do, `Participate in %num2% rounds.` The API does not have it |
| +120, +128 | list of tiers, 32 bytes each: +0 count, +4 points, +16 link to an item, +24 how many of it. The API does not have the tiers' items |
| +136 | link: the title it gives, type 73 |
| +144, +152 | list of type 267, one every 8 bytes: suggested places. Not read by us |
| +160 | 1 where the API says `ItemSet` (789) |
| +192, +200 | link: an item from the daily bonus list, only on daily ones (654). The API does not have it |
| +208 | link: the mastery point it gives, type 76 (918) |
| +216 | text: what shows until it is unlocked (the API's `locked_text`) |
| +224 | link to a pointer and a count: the texts of the steps, 8 bytes each: text, number of the step |
| +232 | coins, in copper (24) |
| +240 | link to the game edition it needs, type 152 or 153 (23) |
| +248 | its place in its category: higher comes first |
| +256 | a list with a link to type 160 or 0 in it (510). Not understood |

In all three texts `%num1%` is what is done and `%num2%` is the goal.

### Flags

| Bit | Means | How many |
| --- | --- | --- |
| 0 | the API's `Pvp`; many collections have it too, so the window does not show it | 2,794 |
| 1 | hidden until it is done | 873 |
| 2 | shown as the summary of its category | 255 |
| 3 | on top of its category | 632 |
| 4 | never listed as nearly done | 983 |
| 5 | counted again at login | 1,691 |

These six match the API's flags `Pvp`, `Hidden`, `CategoryDisplay`, `MoveToTop`,
`IgnoreNearlyComplete` and `RepairOnLogin` in 200 of 200 achievements. Bits 6, 7 and 9 to 13 are
set in 2 to 709 achievements; what they do is not known. No bit was found for the API's
`RequiresUnlock`.

## Type 53, what is counted

| At | What |
| --- | --- |
| +44 | 0 one deed, 1 steps, 2 a number, 3 other (77) |
| +64 | how often it starts again: 256 never (8,382), 32 daily (1,491), 64 weekly (101). 16 (96), 128 (39) and 512 (3) are not proven |
| +112 | steps: how many are needed |
| +120, +128 | steps: the first and how many. For a number, +128 is the goal and there is no list |

A step is an object of type 317, 80 bytes, one after the other. Its wishes are a list at +32, count
at +40, 64 bytes each, with a link at +24. The link goes to:

| To | Steps |
| --- | --- |
| item (35) | 7,090 |
| another achievement (0) | 5,829 |
| skin (66) | 4,009 |
| type 53 again | 2,161 |
| map area (63) | 1,205 |
| mini (48) | 325 |
| other types | 1,948 |

No step has more than one wish today. 6,996 have none; most of those have a text.

## Type 1, category, and type 2, group

A category: +48 icon file, +64 order, +68 text name, +72 text about, +80 link to its group, +120
link to a group shown at one time of the year. Its achievements are stored in one of three ways, by
the number at +88:

| +88 | Categories | How |
| --- | --- | --- |
| 0 | 420 | list +152, count +160, a link every 8 bytes |
| 1 | 77 | days: list +152, count +160, 24 bytes each: pointer, count +8, day +16. Pools: list +200, count +208, 16 bytes each: pointer, count +8. In both an entry has 32 bytes: link, 1, lowest level +8, highest level +12 |
| 2 | 1 | seasons: list +152, count +160, 24 bytes each: link to the season, pointer +8, count +16, then a link every 8 bytes |

A group: +64 kind, +68 order, +72 text name, +76 text about. Its GUID is the API's group id. The
API has 20 of the 28. Kind 1 (six groups: Activities, WvW, Special Event, Regions, WvW Tournament
and Bosses) is not in the API, and kind 2 is "Historical".

A category without a group at +80 is in the one at +120: that is where the API has its 30 bonus
event and daily categories. 111 categories have neither, and none of them is in the API.

**Order.** Categories by +64, the same as the API's `order` in 366 of 366. Inside a category the
client puts first those with flag bit 2, then those with bit 3 or 13, then it looks at what the
player has done, then the higher +248 (read in the program, not seen running). The API sorts its
list by id, so it cannot tell.

## Titles and masteries

| Type | What | Fields |
| --- | --- | --- |
| 73 | title | text name +44 |
| 75 | mastery | link region +56; levels: list +64, count +72; text name +80; picture file +96; order +104; text need +108 |
| 411 | mastery level, 128 bytes, one after the other | points +40 and experience +44, each together with all levels before it; texts name +56, about +60, how +64, icon file +72 |
| 74 | mastery region | texts: name +44, about +48, experience +52, unlock +56, points +60; picture of its mastery points: file +64; order +176 |
| 76 | mastery point | link region +48 |
| 292 | a mastery point's place | link area +40 (type 63), link point +48, position +56 (three floats, up is -Z) |

A place does not name its map. A map page does: type 283 has the list of its places at +208, count
+216, one every 8 bytes, and at +40 a link to type 277, which links the map (type 45) at +72. The
places were compared with the web API in [gw2-map-markers.md](gw2-map-markers.md). Ten are on more
than one map; we take the open-world one.

Of the 958 mastery points 894 are given by an achievement, and 307 of those have a place. 64 have
neither.

## Checked against the web API

| Check | Result |
| --- | --- |
| The API's 8,629 achievement ids are in the archive | all |
| Tiers of 200 achievements | 200 the same |
| Rewards of 200 (item and count, title, mastery point) | 200 the same, apart from what the API leaves out: 12 daily bonus items and one with coins |
| Item, skin and mini steps of the 27 with steps | all 215 the same, and every one of the 77 text steps has a text |
| Achievements the API lists in a category | 7,272 of 7,272 found there |
| Points and experience of all levels of the API's 40 masteries | 40 of 40 the same, after taking off the level before |
| 513 titles | 511 names the same (colour marks taken off), 1 locked here, 1 empty in both |
| Names of 7,272 entries' categories | the same, apart from 3 that are locked here |

1,483 achievements are only in the archive. 1,523 are in no category; the API has 700 of those, so
being in none does not mean that an achievement is not in the game.

## Names

| What | All | Open | Locked | None |
| --- | --- | --- | --- | --- |
| Achievements | 10,112 | 794 | 9,199 | 119 |
| Titles | 658 | 622 | 1 | 35 |
| Groups | 28 | 27 | 0 | 1 |
| Categories | 498 | 475 | 3 | 20 |
| Masteries | 48 | 44 | 0 | 4 |
| Items, skins and minis they give or ask for | 18,278 | 12,767 | 5,102 | 409 |

29 of the titles without a name hold only spaces in a colour. The command counts the 119 empty
achievement names as locked, as the other lists do: an empty text can carry the lock mark too.

The other texts of achievements are locked as often. The names of regions, masteries and their
levels are open.
