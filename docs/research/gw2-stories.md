---
id: gw2-stories
type: research
title: "Stories, quests and what belongs to them (2026-12-30)"
topics:
  - archive-structures
  - binary-formats
confidence: high
validation: partially-validated
provenance:
  - The archive of 2026-12-29 - all 13 seasons (content type 389), 174 stories (68), 767 quests (57) and the steps, goals, maps, letters, scenes and cutscenes they lead to
  - Static reading of the game program (Gw2-64.exe read as a file; never run, never changed)
  - The public web API (stories, seasons, quests) and pages of the public Guild Wars 2 wiki
implementation:
  - include/castlemist/format/stories.h
  - src/format/stories.cpp
  - src/ui/shell_stories.cpp
samples:
  - fileId:1282830
---

# Stories, quests and what belongs to them (2026-12-30)

The game's stories lie in the content packs as a chain: a season names its first story, a story its
first quest, a quest the quests after it. So the whole order can be read without the web. **What the
files do not say is which way a player goes**: where a story splits, the game's servers choose.

Game lists > Stories and `gw2dat_cli stories` show them. The words are those of
[gw2-proofs.md](gw2-proofs.md): **PROVEN**, **LIKELY**, **OPEN**. How types, packs and pointers work
is in [gw2-content-objects.md](gw2-content-objects.md).

## Summary

| Question | Verdict | In one line |
|---|---|---|
| Which stories and quests are there, in which order? | PROVEN | all 13 seasons, 148 stories and 586 quests of the web API are there with the same values, and none is out of the chain |
| Who may play a quest? | PROVEN | the story has a race; an order or a people helped comes from a progress number |
| What comes before and after? | PROVEN | up to nine quests after one; the servers pick |
| Where is it? | PROVEN | each step names a map; 736 of 767 quests have one, 570 an instance of their own |
| What is it called? | partly locked | 60 have a readable name; the others are called after their story or map, right for about 94 % |
| Which talk scenes, cutscenes and lines belong to it? | PROVEN for the map | they lie in the map's folder; the map belongs to one quest in 705 of 732 cases |
| Which cutscenes belong to a story? | LIKELY 85 % | the folder has the same season and episode |
| What do the steps say? | locked | 1 of 1,320 step texts and 6 of 7,319 goals can be read |

## The objects

Offsets are from the start of the object. "API" means that the value equals the web API's on every
object the API has.

### Season (389)

| Offset | What | Verdict |
|---|---|---|
| GUID | the API's season id | PROVEN, 13 of 13 |
| +44 | name | PROVEN, API |
| +52 | order | PROVEN, API |
| +56 | a wide picture | PROVEN, seen |
| +72 | its first story | PROVEN |
| +80 | the next season | PROVEN |

### Story (68)

| Offset | What | Verdict |
|---|---|---|
| +40 | number | PROVEN, API |
| +44, +48 | name, what it is about | PROVEN, API |
| +52 | level | PROVEN, API |
| +56 | season; 26 stories have none | PROVEN, API |
| +64 | race: 0 asura, 1 charr, 2 human, 3 norn, 4 sylvari, 5 everyone | PROVEN, API |
| +72, +96, +104 | progress (type 53). With one at +96 the story must be unlocked | PROVEN for +96, API; the others OPEN |
| +80 | what one must have to play it, as text | PROVEN, read |
| +88 | first quest | PROVEN |
| +112, +120 | chapters (type 485, 20 bytes each, name at +16) and how many | PROVEN, API |
| +128 | the next story | PROVEN |
| +136 | its achievement category | PROVEN, a pointer |
| +144 | order in the season | PROVEN, API |
| +152 | picture | PROVEN, seen |
| +168 | a letter (type 43) | PROVEN, a pointer |
| +192 | when it takes place, "1325 AE" | PROVEN, API |

### Quest (57)

| Offset | What | Verdict |
|---|---|---|
| +40 | number | PROVEN, API |
| +44 | name | PROVEN, API for the 30 that can be read |
| +48 | flags | OPEN |
| +56, +64 | story, chapter | PROVEN, API |
| +72 | picture; one in eight has one | PROVEN, seen |
| +80 | level | PROVEN, API |
| +104, +112 | rewards, 40 bytes each, and how many | LIKELY 80 % |
| +120, +128 | the quests after it, 24 bytes each, and how many | PROVEN, wiki on ten quests |
| +152, +160 | the progress it needs and the progress it gives | PROVEN, wiki |
| +168, +176 | steps and how many | PROVEN, API: the same number of goals |

Each link to a next quest has room for a condition. It is empty in all of them: only the servers know
which way a player goes.

Eight progress numbers stand for a choice. The wiki names the quest that gives each one.

| Progress | Choice |
|---|---|
| 671, 673, 674 | Vigil, Order of Whispers, Durmand Priory |
| 675 to 679 | helped the grawl, hylek, ogres, quaggans, skritt |

A quest that only quests of one choice lead to is of that choice too. That gives 40 quests.

### Step (341), goal (343) and the instance entry (34)

A step has 112 bytes: order (+16), instance entries (+24, +32), map (+40), the journal's text now
(+64) and when done (+68), another text (+72), goals (+80, +88) and an item (+96). A goal has 96:
number (+20), kind (+40), area (+56), achievement (+64), text (+72), items (+80, +88). An instance
entry names its map at +48 and the map one enters from at +64.

Do not read on past a step: its +112 is the next step of the list, not a field.

### Letter (43)

The quest at +72, the letter at +112, who it is from at +116, its title at +120. 115 quests have one,
and 148 of 151 letters can be read.

## What lies in a map's folder

A map (45) has a type at +44 (4 is an instance), its file at +104, its loading picture at +120, a
text of five letters at +216 and its name at +360. **The five letters are a folder of the content
tree**, the map's own. What the makers put into it is of this map:

| In the folder | How it is read | In maps of quests |
|---|---|---|
| talk scenes (41): people in front of a picture | the lines at +56 (96 bytes each), the people at +72 (72 bytes each) | 1,060, of 313 quests |
| cutscenes (7) | the file at +48, the lines' texts at +64 | 128, of 37 quests |
| script lines (175, 176) | pairs of a line and its speaker, 24 bytes apart | 56,444, of 227 quests |

- An instance that one quest alone uses has only this quest's things: 705 maps.
- 27 instances are used by several quests. There the window says so.
- An open map belongs to everyone, so nothing in its folder is given to a quest.

## Cutscenes of an episode

Many cutscenes lie in a folder for cutscenes, not in a map's. Some of those folders end in the same
"Season 03 / Episode 01" as the folder of a story's quests. 141 cutscenes go to 25 stories that way.
This is a likeness of names, so it is LIKELY and not proven, and the window shows them at the story
and not at a quest.

210 more lie in one folder, `Gw2.Common.Cinematic.Quest`. Nothing says which quest they are of: OPEN.
A list in the scripts of the servers would settle it.

## Names

| Where the name comes from | Quests | Checked with the API |
|---|---|---|
| its own text | 60 | 30 of 30 the same |
| its story, when it is the only quest of it | 81 | 43 the same, 19 nearly, 2 other |
| its map, when no other quest has a map of this name | 414 | 369 the same, 7 nearly, 23 other |
| none can be read | 212 | |

"Nearly" is a word like "The". An example of another name: the map is "Priory Library" and the quest
is "On Red Alert". The window says when a name is its map's.

## What stays locked

| Text | All | Can be read |
|---|---|---|
| chapter names | 22 | 21 |
| steps | 1,320 | 1 |
| steps, once done | 1,200 | 0 |
| goals | 7,319 | 6 |
| areas of the goals | 1,955 | 1,955 |
| letters | 151 | 148 |
| lines of talk scenes | 6,969 | 0 |
| names in talk scenes | 2,012 people | 0 |

The servers send the keys while one plays ([gw2-voice-speakers.md](gw2-voice-speakers.md) has more on
the lines). But the voices are there:
54,313 of the 56,198 script lines and 4,522 of the 6,969 scene lines have one, and 507 quests have at
least one line that can be heard.

## How it was checked

`gw2dat_cli stories --count` prints the numbers of this note. The test group `stories_dat` reads the
real archive and asks for the seasons in order, for quests whose way the wiki tells, and that every
link points at something. The three lists of the command were compared with all of the API's stories,
seasons and quests: story, level, race, chapters, number of steps and order are the same for all.
